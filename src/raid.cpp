#include "profile.h"
#include "prop_index.h"
#include "raid.h"
#include "raid_mode.h"
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <map>
#include "bombs.h"
#include "build.h"
#include "building.h"
#include "components.h"
#include "factions.h"
#include "inventory.h"
#include "props.h"
#include "spatial.h"
#include "stuck.h"
#include "systems_internal.h"
#include "game_log.h"
#include "language.h"
#include "sounds.h"
#include "claims.h"
#include "combat.h"
#include "trap.h"
#include "wheelbarrow.h"

using namespace systems_detail;

const std::vector<AttackStrategy>& attackStrategies() {
    // name, straight, stores first, together, two in one, probe traps
    static const std::vector<AttackStrategy> all = {
        { "cheapest", false, false, false, false, false },
        { "straight", true, false, false, false, false },
        { "together", false, false, true, false, false },
        { "two_in_one", false, false, false, true, false },
        { "stores_first", false, true, false, false, false },
        { "probe_traps", false, false, false, false, true },
        { "together_two", false, false, true, true, false },
        { "all_tricks", false, false, true, true, true },
        { "stores_together", false, true, true, false, false },   // the stores first, bombs in volleys
        { "probe_two", false, false, false, true, true },         // trap probes, two pieces a bomb
    };
    return all;
}

int bombsToBreak(World& w, ObjectId piece) {
    const Health* h = w.get<Health>(piece);
    const double hp = h ? h->value : pieceDefaultHealth(w, piece);
    return std::max(1, (int)std::ceil(hp / BOMB_DAMAGE - 1e-9));
}

namespace {
bool raidable(World& w, ObjectId e) {
    const Prop* p = w.get<Prop>(e);
    if (!p || w.has<Blueprint>(e) || !w.has<Owner>(e)) return false;
    const PropInfo& info = propInfo(p->kind);
    return info.wallRule || info.door || info.perimeter;
}

int bombsOn(World& w, ObjectId u) {
    const Inventory* inv = w.get<Inventory>(u);
    return inv ? bombsIn(*inv) : 0;
}

// Whether a band may raid this faction's things
bool raids(World& w, int f, int target, int owner) {
    if (owner == f || !factionsHostile(w, f, owner)) return false;
    return target < 0 || owner == target;
}

// The hostile raidable pieces (of the band's target) in a blast's 3x3 round this spot, on the ground floor
int piecesInBlast(World& w, int f, int target, float x, float z) {
    int n = 0;
    const int sx = tileOf(x), sz = tileOf(z);
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const ObjectId p = groundPieceAt(w, sx + dx, sz + dz, 0);
            if (p != NO_OBJECT && raidable(w, p) && raids(w, f, target, w.get<Owner>(p)->faction)) ++n;
        }
    }
    return n;
}

// The spots a raider's bombs of this reach may go to blast this piece, picked as a player picks them (bombSpotsReaching): free
// tiles whose blast reaches it, one bomb to a tile, none another raider is already sent to (unless `ordered`: a spot to bomb it
// from at all), that the raider can walk to from where it is; the nearest first, a tile straight beside it before a slantwise one
// (or, for two in one, those whose blast hits two pieces first)
std::vector<Vec2> bombSpotsFor(World& w, const Terrain& t, ObjectId piece, Vec2 from, int f, int target, bool twoInOne, int most,
                               float reach = BOMB_REACH, bool ordered = false) {
    if (!twoInOne) return bombSpotsReaching(w, t, piece, reach, from, most, ordered, nullptr, f);
    return bombSpotsReaching(w, t, piece, reach, from, most, ordered,
                             [&](Vec2 s) { return piecesInBlast(w, f, target, s.x, s.z) >= 2 ? -1000.0f : 0.0f; }, f);
}

// What is left of a piece to break once what is already on its way to it has gone off (bombs down by it, and spots raiders are sent to)
double healthLeft(World& w, ObjectId piece) {
    const Health* h = w.get<Health>(piece);
    return (h ? h->value : pieceDefaultHealth(w, piece)) - bombDamageComing(w, piece);
}

// The kind of bomb a raider plants at a piece, `left` to break: of the kinds it carries, the weakest that breaks it within two
// volleys of its own (it carries enough, and enough tiles round the piece that this kind's blast reaches it from, taken by another
// raider or not), so a wooden door gets Bombs and the bigger kinds are kept for the doors too tough for them; when none can, the one
// that takes off most in a volley (the stronger of equals). 0 when it carries none.
int bombKindFor(World& w, const Terrain& t, ObjectId u, ObjectId piece, int f, int target, bool twoInOne, double left) {
    const Inventory* inv = w.get<Inventory>(u);
    const Transform* tr = w.get<Transform>(u);
    if (!inv || !tr) return 0;
    int best = 0;
    double bestVolley = -1.0;
    for (int item : bombItems()) {   // the weakest first
        const int have = countInSlots(inv->slots.data(), INVENTORY_SLOTS, item);
        if (have <= 0) continue;
        const PropInfo& kind = propInfo(bombKindOf(item));
        const double hit = BOMB_DAMAGE * kind.bombPower;
        const int need = std::max(1, (int)std::ceil(left / hit - 1e-9));
        // The tiles for it, as many as it takes to tell: half what it needs, or as many as one volley of it can use
        const int look = std::min(BOMB_ORDER_SPOTS, std::max((need + 1) / 2, std::min(have, need)));
        const int tiles = (int)bombSpotsFor(w, t, piece, Vec2{ tr->x, tr->z }, f, target, twoInOne, look, kind.bombReach, true).size();
        if (tiles <= 0) continue;
        if (need <= have && need <= 2 * tiles) return item;
        const double volley = hit * (double)std::min({ have, tiles, need });
        if (volley >= bestVolley) {
            bestVolley = volley;
            best = item;
        }
    }
    return best;
}

// Sends a raider to plant bombs round the piece, of the kind bombKindFor picks: with `together` as many as the piece still needs (as
// many as it carries, and the free tiles that kind's blast reaches it from allow), else one; one to a tile, laid together and lit once
// the last is down, as a player's clicks would. How many.
int sendToBomb(World& w, const Terrain& t, ObjectId u, ObjectId piece, int f, int target, bool twoInOne, bool together) {
    const Inventory* inv = w.get<Inventory>(u);
    const Transform* tr = w.get<Transform>(u);
    const double left = healthLeft(w, piece);
    if (!inv || !tr || left <= 0.0) return 0;
    const int item = bombKindFor(w, t, u, piece, f, target, twoInOne, left);
    if (item <= 0) return 0;
    const PropInfo& kind = propInfo(bombKindOf(item));
    const int need = (int)std::ceil(left / (BOMB_DAMAGE * kind.bombPower) - 1e-9);
    const int most = together ? std::min(need, countInSlots(inv->slots.data(), INVENTORY_SLOTS, item)) : 1;
    int n = 0;
    for (const Vec2& s : bombSpotsFor(w, t, piece, Vec2{ tr->x, tr->z }, f, target, twoInOne, most, kind.bombReach)) {
        if (!orderPlantBomb(w, u, s.x, s.z, 0, item, n > 0)) break;
        ++n;
    }
    return n;
}

bool isStockpile(PropKind k) {
    return k == PropKind::WoodStockpile || k == PropKind::StoneStockpile || k == PropKind::IronStockpile || k == PropKind::OreStockpile;
}

bool hasLoot(World& w, ObjectId e) {
    const PropKind k = w.get<Prop>(e)->kind;
    const Storage* st = w.get<Storage>(e);
    if (k == PropKind::Barrel) return (st && storedCount(*st) > 0) || !w.has<RaidEmptied>(e);
    return st && isStockpile(k) && storedCount(*st) > 0;
}

// A store of a faction the band raids, with loot in it, nearest to `from` within RAID_REACH and not in `taken`; stockpiles first
// for a band that goes for them first
ObjectId lootNear(World& w, int f, int target, Vec2 from, const std::vector<ObjectId>& taken, bool storesFirst) {
    ObjectId best = NO_OBJECT;
    float bestD = 1e9f;
    for (ObjectId e : w.view<Prop, Owner, Transform>()) {
        const PropKind k = w.get<Prop>(e)->kind;
        if ((k != PropKind::Barrel && !isStockpile(k)) || w.has<Blueprint>(e) || !hasLoot(w, e)) continue;
        if (std::find(taken.begin(), taken.end(), e) != taken.end()) continue;
        if (!raids(w, f, target, w.get<Owner>(e)->faction)) continue;
        const Transform* tr = w.get<Transform>(e);
        float d = std::hypot(tr->x - from.x, tr->z - from.z);
        if (d > RAID_REACH) continue;
        if (storesFirst && !isStockpile(k)) d += 1000.0f;
        if (d < bestD) {
            bestD = d;
            best = e;
        }
    }
    return best;
}

bool propOnTile(World& w, int x, int z, int level, ObjectId except) {
    // Only the props the index has near the tile: looking through all of them (a town has over 20,000) for every tile round a store,
    // each step, for each raider on its way, was most of a raid's time
    static std::vector<ObjectId> near;
    near.clear();
    propsNear(w, (float)x + 0.5f, (float)z + 0.5f, 1.0f, near);
    for (ObjectId e : near) {
        if (e == except || !w.has<Prop>(e) || !w.has<Transform>(e)) continue;
        const PropInfo& info = propInfo(w.get<Prop>(e)->kind);
        if (info.foundation || info.upperFloor || info.trap) continue;
        const Transform* tr = w.get<Transform>(e);
        if (tileOf(tr->x) == x && tileOf(tr->z) == z && storeyOf(w, e) == level) return true;
    }
    return false;
}

// Stores with loot of the factions the band raids, nearest `from` first, any distance, at most `most`, none in `taken`
std::vector<ObjectId> lootByDistance(World& w, int f, int target, Vec2 from, const std::vector<ObjectId>& taken, size_t most) {
    std::vector<std::pair<float, ObjectId>> all;
    for (ObjectId e : w.view<Prop, Owner, Transform>()) {
        const PropKind k = w.get<Prop>(e)->kind;
        if ((k != PropKind::Barrel && !isStockpile(k)) || w.has<Blueprint>(e) || !hasLoot(w, e)) continue;
        if (std::find(taken.begin(), taken.end(), e) != taken.end()) continue;
        if (!raids(w, f, target, w.get<Owner>(e)->faction)) continue;
        const Transform* tr = w.get<Transform>(e);
        all.push_back({ std::hypot(tr->x - from.x, tr->z - from.z), e });
    }
    const size_t n = std::min(most, all.size());
    std::partial_sort(all.begin(), all.begin() + (long)n, all.end());
    std::vector<ObjectId> out;
    for (size_t i = 0; i < n; ++i) out.push_back(all[i].second);
    return out;
}

// An open tile beside a store, on its floor, the nearest to `from`
Vec2 besideStore(World& w, const Terrain& t, ObjectId store, Vec2 from) {
    const Transform* tr = w.get<Transform>(store);
    const int level = storeyOf(w, store);
    Vec2 best{ tr->x, tr->z };
    float bestD = 1e9f;
    const int sx = tileOf(tr->x), sz = tileOf(tr->z);
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dz == 0) continue;
            const float cx = (float)(sx + dx) + 0.5f, cz = (float)(sz + dz) + 0.5f;
            if (level == 0 && !t.isFree(cx, cz)) continue;
            if (groundPieceAt(w, sx + dx, sz + dz, level) != NO_OBJECT || propOnTile(w, sx + dx, sz + dz, level, store)) continue;
            const float d = std::hypot(cx - from.x, cz - from.z);
            if (d < bestD) {
                bestD = d;
                best = Vec2{ cx, cz };
            }
        }
    }
    return best;
}

// Open ground nearest a spot, off any building's foundation (where a Wagon is left)
Vec2 openNear(World& w, const Terrain& t, Vec2 at) {
    const int sx = tileOf(at.x), sz = tileOf(at.z);
    for (int r = 0; r <= 16; ++r) {
        Vec2 best{ 0.0f, 0.0f };
        float bestD = 1e9f;
        for (int dz = -r; dz <= r; ++dz) {
            for (int dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                const float cx = (float)(sx + dx) + 0.5f, cz = (float)(sz + dz) + 0.5f;
                if (!t.isFree(cx, cz) || foundationAt(w, sx + dx, sz + dz) != NO_OBJECT) continue;
                const float d = std::hypot(cx - at.x, cz - at.z);
                if (d < bestD) bestD = d, best = Vec2{ cx, cz };
            }
        }
        if (bestD < 1e8f) return best;
    }
    return at;
}

// Where on the ground the way to a store ends: beside it, or for one upstairs the nearest ladder of its owner's under it
Vec2 groundGoal(World& w, const Terrain& t, ObjectId store, Vec2 from) {
    const int level = storeyOf(w, store);
    if (level == 0) return besideStore(w, t, store, from);
    const Transform* st = w.get<Transform>(store);
    const int owner = w.has<Owner>(store) ? w.get<Owner>(store)->faction : -1;
    Vec2 best{ st->x, st->z };
    float bestD = 1e9f;
    for (ObjectId e : w.view<Prop, Transform>()) {
        if (!propInfo(w.get<Prop>(e)->kind).ladder || storeyOf(w, e) != 0) continue;
        if (!w.has<Owner>(e) || w.get<Owner>(e)->faction != owner) continue;
        const Transform* tr = w.get<Transform>(e);
        const float d = std::hypot(tr->x - st->x, tr->z - st->z);
        if (d < bestD) {
            bestD = d;
            best = Vec2{ tr->x, tr->z };
        }
    }
    return best;
}

void takeFrom(World& w, ObjectId u, ObjectId store) {
    RaidState& rs = w.resource<RaidState>();
    RaidCarry carry;
    carry.from = w.has<Owner>(store) ? w.get<Owner>(store)->faction : -1;
    const Storage* held = w.get<Storage>(store);
    if (w.get<Prop>(store)->kind == PropKind::Barrel && (!held || storedCount(*held) <= 0)) {
        carry.barrels = 1;
        releasePropLinks(w, store);
        w.destroy(store);
    } else if (Storage* st = w.get<Storage>(store)) {
        for (ItemStack& s : st->slots) {
            if (s.count <= 0 || s.item <= 0) continue;
            if (carry.item != 0 && s.item != carry.item) continue;
            carry.item = s.item;
            const int n = std::min(s.count, RAID_CARRY_ITEMS - carry.count);
            carry.count += n;
            s.count -= n;
            if (s.count <= 0) s = ItemStack{};
            if (carry.count >= RAID_CARRY_ITEMS) break;
        }
        if (w.get<Prop>(store)->kind == PropKind::Barrel && storedCount(*st) <= 0 && !w.has<RaidEmptied>(store)) w.add(store, RaidEmptied{});
    }
    ++rs.stolen;
    queueLog(w, langf("MISC_RAID_STOLEN", { nameOf(w, u) }), LogKind::Seen, LogWho(!w.has<Commandable>(u), u));
    queueSoundFrom(w, Sfx::PutDown, u);
    w.add(u, carry);
}

int bandOf(World& w, ObjectId u) {
    const RaidUnit* r = w.get<RaidUnit>(u);
    return r && r->band >= 0 ? r->band : 100000 + factionOf(w, u);
}

// DEMO play: a bomber (not a carrier) home with no bombs takes a load from the barrel of spare bombs, as an NPC raider's band is
// stocked at its camp. Without it the bombers stood home for good once their first load was spent, and the wave never went again
void demoRestock(World& w, ObjectId u) {
    const RaidDemoPlay& d = w.resource<RaidDemoPlay>();
    const RaidUnit* ru = w.get<RaidUnit>(u);
    Inventory* inv = w.get<Inventory>(u);
    Storage* st = w.get<Storage>(d.bombs);
    if (!ru || ru->carrier || !inv || !st || bombsIn(*inv) > 0) return;
    bool took = false;
    for (const auto& [item, n] : d.load) {
        const int got = takeFromSlots(st->slots.data(), (int)st->slots.size(), item, n);
        if (got <= 0) continue;
        const int left = addToInventory(*inv, item, got);   // what did not fit
        if (left > 0) addToSlots(st->slots.data(), (int)st->slots.size(), item, left);
        took = true;
    }
    if (took) propStorageChanged(w, d.bombs);
}

// DEMO play: loot brought home goes into the Raider Barrel, marked stolen from where it came (Raid Mode scores it and takes it out)
void demoDeposit(World& w, int item, int count, int from) {
    const RaidDemoPlay& d = w.resource<RaidDemoPlay>();
    Storage* st = d.on ? w.get<Storage>(d.barrel) : nullptr;
    if (!st || item <= 0 || count <= 0) return;
    const int id = from >= 0 ? markStolen(item, from) : item;
    for (ItemStack& s : st->slots) {
        if (count <= 0) break;
        if (s.count > 0 && s.item != id) continue;
        const int n = std::min(count, stackLimit(id) - std::max(0, s.count));
        if (n <= 0) continue;
        s = ItemStack{ id, std::max(0, s.count) + n };
        count -= n;
    }
    propStorageChanged(w, d.barrel);
}

bool homeOf(World& w, ObjectId u, Vec2& home) {
    if (const RaidUnit* r = w.get<RaidUnit>(u); r && r->hasHome) {
        home = Vec2{ r->homeX, r->homeZ };
        return true;
    }
    const int f = factionOf(w, u);
    for (const Claim& c : cachedClaims(w)) {
        if (c.owner == f) {
            home = Vec2{ c.x, c.z };
            return true;
        }
    }
    return false;
}
}

void dropRaidLoot(World& w, Terrain& t, ObjectId u) {
    (void)t;
    const RaidCarry* c = w.get<RaidCarry>(u);
    const Transform* tr = w.get<Transform>(u);
    if (!c || !tr) {
        w.remove<RaidCarry>(u);
        return;
    }
    RaidState::Haul& h = w.resource<RaidState>().hauls[c->from];
    if (c->barrels > 0) {
        for (int i = 0; i < c->barrels; ++i) {
            const ObjectId b = makeProp(w, PropKind::Barrel, *tr);
            if (b != NO_OBJECT && c->from >= 0) w.add(b, Owner{ c->from });
        }
        h.dropped += c->barrels;
    }
    if (c->count > 0) spawnGroundItem(w, *tr, c->item, c->count, storeyOf(w, u));
    w.remove<RaidCarry>(u);
}

void raidSystem(World& w, Terrain& t, float dt) {
    RaidState& rs = w.resource<RaidState>();
    PROFILE_LAPS(lap);
    PROFILE_LAP(lap, "raid: fight back");
    // A raider being attacked fights back: it lets go of its Wagon, drops its walk and goes for the one hitting it (an AttackOrder),
    // and its raid task (a store, its loot, a bomb to plant) waits until the fight is over. Before, the raid kept walking it on,
    // pulling the Wagon slowly or going back to raid with a foe at its back. Not one that is fleeing (Fleeing), running from a lit
    // bomb, or held by a Trap; and not after a foe that has fallen back out of RAID_FIGHT_REACH (it goes back to its raid)
    for (ObjectId a : w.view<Combat, Transform>()) {
        const ObjectId u = w.get<Combat>(a)->target;
        if (u == NO_OBJECT || outCold(w, a) || !w.has<Transform>(u)) continue;
        if (!w.has<RaidUnit>(u) && !w.has<RaidSteal>(u) && !w.has<RaidCarry>(u) && !w.has<RaidWagonHome>(u)) continue;
        if (outCold(w, u) || w.has<Fleeing>(u) || w.has<BombDodge>(u) || w.has<TrapHeld>(u) || w.has<AttackOrder>(u)) continue;
        const Transform* at = w.get<Transform>(a);
        const Transform* ut = w.get<Transform>(u);
        if (std::hypot(at->x - ut->x, at->z - ut->z) > RAID_FIGHT_REACH || w.has<RaidAfraid>(u)) continue;
        if (barrowOf(w, u) != NO_OBJECT) stopPushing(w, u);
        w.remove<SoloMove>(u);
        w.remove<PathGoal>(u);
        const Needs* nd = w.get<Needs>(u);
        Vec2 home{ 0.0f, 0.0f };
        if (nd && nd->maxHp > 0 && (float)nd->hp < RAID_AFRAID_HEALTH * (float)nd->maxHp && homeOf(w, u, home)) {
            // Too hurt to fight: it drops its store or bomb (loot it carries goes home with it) and runs
            w.remove<RaidSteal>(u);
            w.remove<PlantBomb>(u);
            w.add(u, RaidAfraid{});
            walkSoloTo(w, t, u, home, 0);
            continue;
        }
        w.add(u, AttackOrder{ a });
    }
    for (ObjectId u : w.view<RaidAfraid, Transform>()) {
        const Transform* ut = w.get<Transform>(u);
        Vec2 home{ 0.0f, 0.0f };
        const bool hasHome = homeOf(w, u, home);
        if ((w.get<RaidAfraid>(u)->left -= dt) <= 0.0f || outCold(w, u) || !hasHome || std::hypot(ut->x - home.x, ut->z - home.z) <= RAID_HOME_REACH) {
            w.remove<RaidAfraid>(u);
            continue;
        }
        if (!walkingNow(w, u) && !w.has<BombDodge>(u) && !w.has<TrapHeld>(u)) walkSoloTo(w, t, u, home, 0);
    }
    for (ObjectId u : w.view<AttackOrder, RaidUnit, Transform>()) {
        const Transform* ft = w.get<Transform>(w.get<AttackOrder>(u)->target);
        const Transform* ut = w.get<Transform>(u);
        if (!ft || std::hypot(ft->x - ut->x, ft->z - ut->z) > RAID_FIGHT_REACH + 2.0f) w.remove<AttackOrder>(u);
    }
    PROFILE_LAP(lap, "raid: steal");
    // Raiders on their way to a store: there, they take its loot
    for (ObjectId u : w.view<RaidSteal, Transform>()) {
        RaidSteal& o = *w.get<RaidSteal>(u);
        const Transform* st = w.get<Transform>(o.store);
        if (!st || outCold(w, u) || w.has<TrapHeld>(u) || !hasLoot(w, o.store)) {
            w.remove<RaidSteal>(u);
            continue;
        }
        // Clear of a lit bomb first: nothing sends it back into the blast while it runs or waits out the fuse (bombs.h, BombDodge)
        if (w.has<BombDodge>(u) || w.has<AttackOrder>(u)) continue;   // and fighting back comes first
        const Transform* ut = w.get<Transform>(u);
        // A Wagon far from the store: pulled to the open ground nearest it first, and left there
        const RaidUnit* ru = w.get<RaidUnit>(u);
        if (const Transform* wt = ru && ru->wagon != NO_OBJECT ? w.get<Transform>(ru->wagon) : nullptr) {
            const ObjectId wagon = ru->wagon;
            if (std::hypot(wt->x - st->x, wt->z - st->z) > RAID_WAGON_PARK) {
                if (barrowOf(w, u) != wagon) {
                    if (std::hypot(ut->x - wt->x, ut->z - wt->z) > 2.0f) {
                        if (!walkingNow(w, u)) walkSoloTo(w, t, u, Vec2{ wt->x, wt->z }, 0);
                        continue;
                    }
                    w.remove<SoloMove>(u);
                    if (!startPushing(w, u, wagon)) {
                        w.remove<RaidSteal>(u);
                        continue;
                    }
                }
                if (!walkingNow(w, u)) walkSoloTo(w, t, u, openNear(w, t, Vec2{ st->x, st->z }), 0);
                continue;
            }
            if (barrowOf(w, u) == wagon) stopPushing(w, u);
        }
        if (std::hypot(ut->x - st->x, ut->z - st->z) <= RAID_STEAL_REACH && storeyOf(w, u) == storeyOf(w, o.store)) {
            w.remove<SoloMove>(u);
            w.remove<RaidSteal>(u);
            takeFrom(w, u, o.store);
            continue;
        }
        if (const float d = std::hypot(ut->x - st->x, ut->z - st->z); d < o.nearest - 0.5f) {
            o.nearest = d;
            o.stale = 0.0f;
        } else if (o.sent && (o.stale += dt) > RAID_STALE_SECONDS) {
            rs.outOfReach[(unsigned)o.store] = RAID_OUT_OF_REACH_SECONDS;
            w.remove<SoloMove>(u);
            w.remove<RaidSteal>(u);
            continue;
        }
        if (walkingNow(w, u)) continue;
        if (o.sent && (o.waited += dt) > BOMB_GIVE_UP_SECONDS) {
            w.remove<RaidSteal>(u);
            continue;
        }
        walkSoloTo(w, t, u, besideStore(w, t, o.store, Vec2{ ut->x, ut->z }), storeyOf(w, o.store));
        o.sent = true;
    }
    for (ObjectId wg : w.view<RaidWagonLoad>()) w.get<RaidWagonLoad>(wg)->loading += dt;
    PROFILE_LAP(lap, "raid: carry");
    // Raiders carrying loot: home with it; one downed drops it
    for (ObjectId u : w.view<RaidCarry, Transform>()) {
        if (outCold(w, u) || w.has<Carried>(u)) {
            dropRaidLoot(w, t, u);
            continue;
        }
        if (w.has<AttackOrder>(u) || (w.has<RaidAfraid>(u) && w.has<SoloMove>(u))) continue;   // fighting back first; running home already
        Vec2 home{ 0.0f, 0.0f };
        if (!homeOf(w, u, home)) continue;
        const Transform* ut = w.get<Transform>(u);
        // Items, with a Wagon: into it; full, it goes home
        const RaidUnit* ru = w.get<RaidUnit>(u);
        const RaidCarry& rc = *w.get<RaidCarry>(u);
        if (const Transform* wt = ru && ru->wagon != NO_OBJECT && rc.count > 0 && !w.has<RaidWagonHome>(u) ? w.get<Transform>(ru->wagon) : nullptr) {
            if (std::hypot(ut->x - wt->x, ut->z - wt->z) <= 2.2f && storeyOf(w, u) == 0) {
                Storage* ws = w.get<Storage>(ru->wagon);
                RaidCarry left = rc;
                std::vector<ItemStack> none;
                for (ItemStack& s : ws ? ws->slots : none) {
                    if (left.count <= 0) break;
                    if (s.count > 0 && s.item != left.item) continue;
                    const int n = std::min(left.count, stackLimit(left.item) - std::max(0, s.count));
                    if (n <= 0) continue;
                    s = ItemStack{ left.item, std::max(0, s.count) + n };
                    left.count -= n;
                }
                if (!w.has<RaidWagonLoad>(ru->wagon)) w.add(ru->wagon, RaidWagonLoad{});
                w.get<RaidWagonLoad>(ru->wagon)->from = rc.from;
                const ObjectId wagon = ru->wagon;
                if (left.count > 0) *w.get<RaidCarry>(u) = left;   // what didn't fit goes home on foot
                else w.remove<RaidCarry>(u);
                if (left.count > 0 || (ws && storedCount(*ws) >= RAID_WAGON_LOAD) || w.get<RaidWagonLoad>(wagon)->loading >= RAID_WAGON_MOST_SECONDS) {
                    w.add(u, RaidWagonHome{});
                    if (!startPushing(w, u, wagon)) w.remove<RaidWagonHome>(u);
                }
                continue;
            }
            if (!walkingNow(w, u) && !w.has<TrapHeld>(u) && !w.has<BombDodge>(u)) walkSoloTo(w, t, u, Vec2{ wt->x, wt->z }, 0);
            continue;
        }
        if (std::hypot(ut->x - home.x, ut->z - home.z) <= RAID_HOME_REACH && storeyOf(w, u) == 0) {
            const RaidCarry c = *w.get<RaidCarry>(u);
            RaidState::Haul& h = rs.hauls[c.from];
            h.barrels += c.barrels;
            h.items += c.count;
            demoDeposit(w, c.item, c.count, c.from);
            w.remove<RaidCarry>(u);
            continue;
        }
        if (!walkingNow(w, u) && !w.has<TrapHeld>(u) && !w.has<BombDodge>(u)) walkSoloTo(w, t, u, home, 0);
    }
    PROFILE_LAP(lap, "raid: wagonHome");
    // Full Wagons pulled home: there the load is theirs, and the carrier is free again
    for (ObjectId u : w.view<RaidWagonHome, Transform>()) {
        const RaidUnit* ru = w.get<RaidUnit>(u);
        Vec2 home{ 0.0f, 0.0f };
        if (!ru || !w.has<Prop>(ru->wagon) || outCold(w, u) || !homeOf(w, u, home)) {
            w.remove<RaidWagonHome>(u);
            continue;
        }
        if (w.has<RaidCarry>(u) || w.has<AttackOrder>(u) || w.has<RaidAfraid>(u)) continue;   // what didn't fit goes home on foot first; fighting back first
        const Transform* ut = w.get<Transform>(u);
        if (barrowOf(w, u) != ru->wagon) {
            const Transform* wt = w.get<Transform>(ru->wagon);
            if (std::hypot(ut->x - wt->x, ut->z - wt->z) > 2.0f) {
                if (!walkingNow(w, u)) walkSoloTo(w, t, u, Vec2{ wt->x, wt->z }, 0);
                continue;
            }
            w.remove<SoloMove>(u);
            if (!startPushing(w, u, ru->wagon)) continue;
        }
        if (std::hypot(ut->x - home.x, ut->z - home.z) <= RAID_HOME_REACH) {
            Storage* ws = w.get<Storage>(ru->wagon);
            const int from = w.has<RaidWagonLoad>(ru->wagon) ? w.get<RaidWagonLoad>(ru->wagon)->from : -1;
            if (ws) {
                rs.hauls[from].items += storedCount(*ws);
                for (ItemStack& s : ws->slots) {
                    if (s.count > 0) demoDeposit(w, s.item, s.count, from);
                    s = ItemStack{};
                }
            }
            ++rs.wagonLoads;
            w.remove<RaidWagonLoad>(ru->wagon);   // the next load times from its own first item
            stopPushing(w, u);
            w.remove<SoloMove>(u);
            w.remove<RaidWagonHome>(u);
            continue;
        }
        if (!walkingNow(w, u) && !w.has<TrapHeld>(u) && !w.has<BombDodge>(u)) walkSoloTo(w, t, u, home, 0);
    }
    if ((rs.left -= dt) > 0.0f) return;
    rs.left = RAID_LOOK_SECONDS;
    for (auto it = rs.outOfReach.begin(); it != rs.outOfReach.end();) {
        if ((it->second -= RAID_LOOK_SECONDS) <= 0.0f || !w.has<Prop>((ObjectId)it->first)) it = rs.outOfReach.erase(it);
        else ++it;
    }
    PROFILE_LAP(lap, "raid: look");
    // The raiders: NPC units carrying Bombs, and those sent raiding (RaidUnit), by band
    std::map<int, std::vector<ObjectId>> bands;
    const bool demo = w.resource<RaidDemoPlay>().on;
    // In a Raid Mode raid the town only defends: its folk never go raiding (one holding Bombs went for your home barrel, a fight
    // broke out at home, the haulers let go of their Wagons and your spare Bombs were carried off)
    const RaidModeState& mode = w.resource<RaidModeState>();
    const int defendingTown = mode.on && !mode.over ? mode.town : -1;
    for (ObjectId u : w.view<Entity, Inventory, Transform>()) {
        // Yours only in a DEMO play, and only those given RaidUnit
        const bool demoRaider = demo && w.has<RaidUnit>(u);
        if (w.has<Mob>(u) || (w.has<Commandable>(u) && !demoRaider) || outCold(w, u)) continue;
        if (bombsOn(w, u) <= 0 && !w.has<RaidUnit>(u)) continue;
        const int f = factionOf(w, u);
        if ((f == FACTION_PLAYER || !factionRunsItself(f)) && !demoRaider) continue;
        if (f == defendingTown) continue;
        bands[bandOf(w, u)].push_back(u);
    }
    rs.last.clear();
    std::vector<RaidState::Target> next;
    // Waves: a band of RaidUnits stays home until all are ready (and it is not on hold), then all go. A big band never has every
    // one home at once (they crowd the spot, a few are still walking back), so it goes once three quarters are ready and it has
    // gathered 10 s (a third of a game hour), or after 30 s with anyone ready; the rest catch up
    for (auto& [band, list] : bands) {
        std::vector<ObjectId> all;
        for (ObjectId u : w.view<RaidUnit, Entity>()) {
            if (bandOf(w, u) == band) all.push_back(u);
        }
        if (all.empty()) continue;
        bool& out = rs.waveOut[band];
        const bool held = rs.hold[band];
        for (ObjectId u : all) {
            if (outCold(w, u)) w.get<RaidUnit>(u)->inWave = false;
        }
        if (held) out = false;
        if (out) {
            // One back on its feet (knocked out when the wave went, or since) joins the wave that is out at once: it has its bombs
            // or its Wagon still, and one out of bombs is sent home for more with the rest. Left out, it stood idle till every other
            // raider was spent, which a band with carriers taking loot never is
            for (ObjectId u : all) {
                if (!outCold(w, u)) w.get<RaidUnit>(u)->inWave = true;
            }
            bool going = false;
            for (ObjectId u : all) {
                going = going || (w.get<RaidUnit>(u)->inWave && !outCold(w, u) && (bombsOn(w, u) > 0 || w.has<RaidSteal>(u)));
            }
            if (!going) out = false;
            list.erase(std::remove_if(list.begin(), list.end(), [&](ObjectId u) { return !w.get<RaidUnit>(u)->inWave; }), list.end());
        }
        if (!out) {
            int ready = 0;
            for (ObjectId u : all) {
                Vec2 home{ 0.0f, 0.0f };
                const bool hasHome = homeOf(w, u, home);
                const Transform* tr = w.get<Transform>(u);
                const bool atHome = !hasHome || std::hypot(tr->x - home.x, tr->z - home.z) <= RAID_HOME_REACH;
                const bool wagoner = w.get<RaidUnit>(u)->wagon != NO_OBJECT;   // comes and goes with its Wagon, never holds a wave
                if (demo && atHome && !outCold(w, u)) demoRestock(w, u);
                if (!outCold(w, u) && ((atHome && bombsOn(w, u) > 0) || (atHome && w.get<RaidUnit>(u)->carrier) || wagoner)) ++ready;
                if (!wagoner && !outCold(w, u) && !atHome && hasHome && !walkingNow(w, u) && !w.has<RaidSteal>(u) && !w.has<PlantBomb>(u) &&
                    !w.has<TrapHeld>(u) && !w.has<BombDodge>(u) && !w.has<RaidCarry>(u) && !w.has<AttackOrder>(u)) {
                    walkSoloTo(w, t, u, home, 0);
                }
            }
            float& gathered = rs.gathering[band];
            gathered = held ? 0.0f : gathered + RAID_LOOK_SECONDS;   // (this runs once a look, not each step)
            const int n = (int)all.size();
            if (!held && ready > 0 && (ready == n || (ready * 4 >= n * 3 && gathered >= 10.0f) || gathered >= 30.0f)) {
                out = true;
                gathered = 0.0f;
                ++rs.waves;
                rs.probe.erase(band);
                for (ObjectId u : all) w.get<RaidUnit>(u)->inWave = true;
            } else {
                rs.last += "band " + std::to_string(band) + (held ? ": home (hold); " : ": gathering " + std::to_string(ready) + " of " +
                                                                                       std::to_string(all.size()) + "; ");
                list.clear();
            }
        }
    }
    for (auto& [band, list] : bands) {
        if (list.empty()) continue;
        const int f = factionOf(w, list[0]);
        const RaidUnit* ru = w.get<RaidUnit>(list[0]);
        const int target = ru ? ru->target : -1;
        const AttackStrategy& plan = attackStrategies()[std::clamp(ru ? ru->strategy : 0, 0, (int)attackStrategies().size() - 1)];
        const std::string who = "band " + std::to_string(band) + " (" + plan.name + ")";
        auto free = [&](ObjectId u) {
            return !w.has<PlantBomb>(u) && !w.has<RaidSteal>(u) && !w.has<BombDodge>(u) && !w.has<TrapHeld>(u) && !w.has<RaidCarry>(u) && !w.has<AttackOrder>(u) && !w.has<RaidAfraid>(u) &&
                   !w.has<RaidWagonHome>(u);
        };
        int bombs = 0;
        Vec2 mid{ 0.0f, 0.0f };
        for (ObjectId u : list) {
            const Transform* tr = w.get<Transform>(u);
            mid.x += tr->x / (float)list.size();
            mid.z += tr->z / (float)list.size();
            bombs += bombsOn(w, u);
        }
        // A band with carriers: they steal and the rest break in. Each free carrier goes for the nearest store it can walk to (doors
        // open or broken), whatever the band is breaking
        bool hasCarriers = false;
        for (ObjectId u : list) hasCarriers = hasCarriers || (w.get<RaidUnit>(u) && w.get<RaidUnit>(u)->carrier);
        if (hasCarriers) {
            std::vector<ObjectId> taken;
            for (ObjectId u : w.view<RaidSteal>()) taken.push_back(w.get<RaidSteal>(u)->store); for (const auto& [store, left] : rs.outOfReach) taken.push_back((ObjectId)store);
            for (ObjectId u : list) {
                const RaidUnit* ru = w.get<RaidUnit>(u);
                if (!ru || !ru->carrier || !free(u)) continue;
                const Transform* tr = w.get<Transform>(u);
                const Vec2 at{ tr->x, tr->z };
                bool sent = false;
                for (ObjectId s : lootByDistance(w, f, target, at, taken, 6)) {
                    if (!stuckReachable(w, t, at, groundGoal(w, t, s, at))) continue;
                    clearOrders(w, u);
                    w.add(u, RaidSteal{ s, 0.0f, false });
                    taken.push_back(s);
                    sent = true;
                    break;
                }
                // No store to go to: what its Wagon holds goes home now, rather than wait for a load that never comes
                const Storage* ws = ru->wagon != NO_OBJECT ? w.get<Storage>(ru->wagon) : nullptr;
                if (!sent && ws && storedCount(*ws) > 0) w.add(u, RaidWagonHome{});
            }
            // The bombers don't wait on one door for the whole band: each free one takes the nearest store still shut away from it
            // and bombs what is in the way (with what the door still needs, of the kind it calls for), so many doors go at once and
            // the carriers always have more to fetch. One out of Bombs goes home for more.
            // The doors to break, found once a look: every standing ground-floor door of the raided faction with loot within 12 tiles
            // of it (behind it, or near), each with a spot to bomb it from. (Not by the way to each store: from open ground, stuckBlocker
            // and stuckReachable give up looking and see no door.)
            struct Shut {
                Vec2 at;
                ObjectId piece;
                Vec2 spot;
            };
            std::vector<Shut> shut;
            Vec2 bandHome{ 0.0f, 0.0f };
            bool anyBomber = false;
            for (ObjectId u : list) {
                const RaidUnit* ru = w.get<RaidUnit>(u);
                if (ru && !ru->carrier && bombsOn(w, u) > 0 && free(u) && !walkingNow(w, u)) anyBomber = true;
            }
            if (anyBomber && homeOf(w, list[0], bandHome)) {
                for (ObjectId d : w.view<Prop, Owner, Transform>()) {
                    if (w.get<Owner>(d)->faction != target || !propInfo(w.get<Prop>(d)->kind).door || storeyOf(w, d) != 0 || !raidable(w, d)) continue;
                    const Transform* dt_ = w.get<Transform>(d);
                    const Vec2 dp{ dt_->x, dt_->z };
                    const std::vector<ObjectId> near = lootByDistance(w, f, target, dp, {}, 1);
                    if (near.empty()) continue;
                    const Transform* st = w.get<Transform>(near[0]);
                    if (!st || std::hypot(st->x - dp.x, st->z - dp.z) > 12.0f) continue;
                    const std::vector<Vec2> spots = bombSpotsFor(w, t, d, bandHome, f, target, false, 1, BOMB_REACH, true);
                    if (!spots.empty()) shut.push_back(Shut{ dp, d, spots[0] });
                }
            }
            for (ObjectId u : list) {
                const RaidUnit* ru = w.get<RaidUnit>(u);
                if (!ru || ru->carrier || !free(u) || walkingNow(w, u)) continue;
                const Transform* tr = w.get<Transform>(u);
                const Vec2 at{ tr->x, tr->z };
                if (bombsOn(w, u) <= 0) {
                    Vec2 home{ 0.0f, 0.0f };
                    if (homeOf(w, u, home) && std::hypot(at.x - home.x, at.z - home.z) > RAID_HOME_REACH) walkSoloTo(w, t, u, home, 0);
                    continue;
                }
                // The nearest shut store this bomber can still help open: a door that needs more than is already on its way to it,
                // with free tiles round it that its bombs reach. It plants as many as the door still needs there (as many as it
                // carries and the tiles allow), one to a tile, lit together
                std::vector<const Shut*> byNear;
                for (const Shut& s : shut) byNear.push_back(&s);
                std::sort(byNear.begin(), byNear.end(), [&](const Shut* a, const Shut* b) {
                    return std::hypot(a->spot.x - at.x, a->spot.z - at.z) < std::hypot(b->spot.x - at.x, b->spot.z - at.z);
                });
                for (const Shut* s : byNear) {
                    if (sendToBomb(w, t, u, s->piece, f, target, false, true) > 0) break;
                }
            }
            int bombersFree = 0, bombersWalking = 0, bombersBusy = 0, sentNow = 0;
            for (ObjectId u : list) {
                const RaidUnit* ru = w.get<RaidUnit>(u);
                if (!ru || ru->carrier) continue;
                if (w.has<PlantBomb>(u)) ++sentNow;
                else if (!free(u)) ++bombersBusy;
                else if (walkingNow(w, u)) ++bombersWalking;
                else ++bombersFree;
            }
            rs.last += "bombers: " + std::to_string(sentNow) + " planting, " + std::to_string(bombersFree) + " free, " + std::to_string(bombersWalking) +
                       " walking, " + std::to_string(bombersBusy) + " busy; doors to bomb " + std::to_string(shut.size()) + (anyBomber ? "" : " (none free)") + "; ";
        }
        // The loot nearest them, and the free raider nearest it; the piece in the way from that raider
        ObjectId target_ = NO_OBJECT;
        Vec2 from = mid;
        bool shutOut = false;   // no way to the loot, nor a piece on one to break: a siege of the cheapest piece they can get at
        const ObjectId loot = lootNear(w, f, target, mid, {}, plan.storesFirst);
        if (loot != NO_OBJECT) {
            const Transform* lt = w.get<Transform>(loot);
            float nd = 1e9f;
            for (ObjectId u : list) {
                const Transform* tr = w.get<Transform>(u);
                const float d = std::hypot(tr->x - lt->x, tr->z - lt->z);
                if (free(u) && d < nd) {
                    nd = d;
                    from = Vec2{ tr->x, tr->z };
                }
            }
            const Vec2 goal = groundGoal(w, t, loot, from);
            target_ = stuckBlocker(w, t, from, goal);
            if (target_ != NO_OBJECT && plan.straight) {
                // The plan: the piece nearest the straight line to the loot, the nearest along it
                float bestS = 1e9f;
                const float lx = goal.x - from.x, lz = goal.z - from.z, len = std::max(0.01f, std::hypot(lx, lz));
                for (ObjectId e : w.view<Prop, Owner, Transform>()) {
                    if (!raidable(w, e) || !raids(w, f, target, w.get<Owner>(e)->faction) || storeyOf(w, e) != 0) continue;
                    const Transform* tr = w.get<Transform>(e);
                    const float along = ((tr->x - from.x) * lx + (tr->z - from.z) * lz) / len;
                    if (along < 0.0f || along > len) continue;
                    const float off = std::abs((tr->x - from.x) * lz - (tr->z - from.z) * lx) / len;
                    if (off > 0.9f) continue;
                    if (along < bestS) {
                        bestS = along;
                        target_ = e;
                    }
                }
            }
            if (target_ == NO_OBJECT && !stuckReachable(w, t, from, goal)) shutOut = true;
            else if (target_ == NO_OBJECT) {
                // The way is open: free raiders to a store each (with the plan, one first, the rest once it is through)
                std::vector<ObjectId> taken;
                for (ObjectId u : w.view<RaidSteal>()) taken.push_back(w.get<RaidSteal>(u)->store); for (const auto& [store, left] : rs.outOfReach) taken.push_back((ObjectId)store);
                int sent = 0, most = (int)list.size();
                if (plan.probeTraps) {
                    auto it = rs.probe.find(band);
                    if (it == rs.probe.end()) {
                        most = 1;
                        rs.probe[band] = 0.0f;
                    } else if ((it->second += RAID_LOOK_SECONDS) < RAID_PROBE_SECONDS) {
                        most = 0;
                    }
                }
                for (ObjectId u : list) {
                    if (sent >= most) break;
                    if (!free(u) || (hasCarriers && !w.get<RaidUnit>(u)->carrier)) continue;
                    const Transform* tr = w.get<Transform>(u);
                    // The store nearest it; one far from all of them (home, past a big base) goes for those near the band's
                    ObjectId s = lootNear(w, f, target, Vec2{ tr->x, tr->z }, taken, plan.storesFirst);
                    if (s == NO_OBJECT) s = lootNear(w, f, target, goal, taken, plan.storesFirst);
                    if (s == NO_OBJECT) continue;
                    clearOrders(w, u);
                    w.add(u, RaidSteal{ s, 0.0f, false });
                    taken.push_back(s);
                    ++sent;
                }
                // What its raiders are at: on the way to a store (the nearest one's distance from it), carrying loot home, held by a Trap
                int stealing = 0, carrying = 0, held = 0;
                float nearest = 1e9f;
                for (ObjectId u : list) {
                    if (const RaidSteal* st = w.get<RaidSteal>(u)) {
                        ++stealing;
                        const Transform* a = w.get<Transform>(u);
                        const Transform* b = w.get<Transform>(st->store);
                        if (a && b) nearest = std::min(nearest, std::hypot(a->x - b->x, a->z - b->z));
                    }
                    carrying += w.has<RaidCarry>(u) ? 1 : 0;
                    held += w.has<TrapHeld>(u) ? 1 : 0;
                }
                char state[160];
                std::snprintf(state, sizeof state, " (of %d: %d on the way to a store, nearest %.1f from it, %d carrying home, %d held by Traps)", (int)list.size(),
                              stealing, stealing ? nearest : 0.0f, carrying, held);
                rs.last += who + ": way open, " + std::to_string(sent) + " sent" + state + "; ";
                continue;
            }
            if (!raidable(w, target_)) target_ = NO_OBJECT;
        }
        if (target_ == NO_OBJECT) {
            // No loot in reach (or what blocks it cannot be bombed, or no way to it): the cheapest hostile piece near them that they can
            // get beside, even one that takes more Bombs than they carry: a siege, wave after wave (a piece mends a tenth of its health
            // an hour, about 4 Bombs of a wooden Gate's 40, which a band out-bombs)
            std::vector<std::pair<double, ObjectId>> cands;
            for (ObjectId e : w.view<Prop, Owner, Transform>()) {
                if (!raidable(w, e) || !raids(w, f, target, w.get<Owner>(e)->faction) || storeyOf(w, e) != 0) continue;
                const Transform* tr = w.get<Transform>(e);
                const float d = std::hypot(tr->x - mid.x, tr->z - mid.z);
                const int need = bombsToBreak(w, e);
                if (d > RAID_REACH || need > RAID_MOST_BOMBS) continue;
                cands.push_back({ need * 1000.0 + d, e });
            }
            std::sort(cands.begin(), cands.end());
            // The cheapest with a spot beside it they can walk to (one behind a wall they can't reach would hold them forever)
            for (size_t k = 0; k < cands.size() && k < 24 && target_ == NO_OBJECT; ++k) {
                if (!bombSpotsFor(w, t, cands[k].second, from, f, target, false, 1, BOMB_REACH, true).empty()) target_ = cands[k].second;
            }
            if (target_ != NO_OBJECT && shutOut) rs.last += who + ": no way to the loot, siege; ";
        }
        if (target_ == NO_OBJECT || bombs <= 0) {
            rs.last += who + ": nothing to bomb" + (bombs <= 0 ? " (no bombs)" : "") + "; ";
            continue;
        }
        const int need = bombsToBreak(w, target_);
        // The spot the band bombs it from (for the report; each bomber's own come from sendToBomb)
        const std::vector<Vec2> spots = bombSpotsFor(w, t, target_, from, f, target, plan.twoInOne, 1, BOMB_REACH, true);
        if (spots.empty()) {
            rs.last += who + ": no spot by piece " + std::to_string(target_) + "; ";
            continue;
        }
        int planting = 0, lit = 0;
        for (ObjectId u : list) planting += w.has<PlantBomb>(u) ? 1 : 0;
        for (ObjectId b : w.view<Fuse, Transform>()) {
            const Transform* bt = w.get<Transform>(b);
            if (std::hypot(bt->x - spots[0].x, bt->z - spots[0].z) < 3.0f) ++lit;
        }
        const Transform* pt = w.get<Transform>(target_);
        char state[320];
        std::snprintf(state, sizeof state, " (%d to break, %s at %.0f %.0f; the band carries %d, %d on the way to plant, %d lit; spot %.0f %.0f)", need,
                      propInfo(w.get<Prop>(target_)->kind).perimeter ? "Perimeter" : "piece", pt ? pt->x : 0.0f, pt ? pt->z : 0.0f, bombs, planting, lit, spots[0].x, spots[0].z);
        {
            // So far, by this band's carriers: planted, spot taken on arrival, given up on the way
            std::array<int, 3> n{ 0, 0, 0 };
            const BombTally& tally = w.resource<BombTally>();
            for (ObjectId u : list) {
                const auto it = tally.byUnit.find(u);
                if (it != tally.byUnit.end()) for (size_t k = 0; k < 3; ++k) n[k] += it->second[k];
            }
            std::snprintf(state + std::strlen(state) - 1, sizeof state - std::strlen(state) + 1, ", so far planted %d, spot taken %d, gave up %d)", n[0], n[1], n[2]);
        }
        rs.last += who + ": bombing piece " + std::to_string(target_) + state + "; ";
        if (propInfo(w.get<Prop>(target_)->kind).perimeter) {
            // Why each tile round it is or isn't a spot: W not walkable, P a prop in the way, R not reachable, ok
            int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
            pieceTiles(w, target_, x0, z0, x1, z1);
            std::string why = "  tiles " + std::to_string(x0) + "-" + std::to_string(x1) + " x " + std::to_string(z0) + "-" + std::to_string(z1) + ":";
            for (int z = z0 - 1; z <= z1 + 1; ++z) {
                for (int x = x0 - 1; x <= x1 + 1; ++x) {
                    if (x >= x0 && x <= x1 && z >= z0 && z <= z1) continue;
                    const float cx = (float)x + 0.5f, cz = (float)z + 0.5f;
                    const char* r = !t.walkable(x, z) ? "W" : !bombSpotOk(w, t, cx, cz, 0) ? "P" : !stuckReachable(w, t, from, Vec2{ cx, cz }) ? "R" : "ok";
                    why += " " + std::to_string(x) + "," + std::to_string(z) + "=" + r;
                }
            }
            rs.last += why + "; ";
        }
        next.push_back(RaidState::Target{ band, target_, spots[0].x, spots[0].z });
        // One bomb (or, together, one volley) at a time: none lit whose blast reaches the piece, and nobody of the band on the way to
        // plant one
        bool busy = false;
        for (ObjectId b : w.view<Fuse, Transform>()) {
            const Transform* bt = w.get<Transform>(b);
            const Prop* bp = w.get<Prop>(b);
            const float reach = bp && propInfo(bp->kind).bomb ? propInfo(bp->kind).bombReach : BOMB_REACH;
            if (blastReaches(w, target_, tileOf(bt->x), tileOf(bt->z), storeyOf(w, b), reach)) busy = true;
        }
        for (ObjectId u : list) busy = busy || w.has<PlantBomb>(u);
        if (busy) continue;
        // The volley: the free bombers, the nearest first, each sent to plant on tiles of its own round the piece that its bombs
        // reach, one bomb to a tile (as a player plants them), of the kind the piece calls for (bombKindFor): together, as many as
        // the piece still needs between them (each as many as it carries); otherwise one bomb
        std::vector<ObjectId> bombers;
        for (ObjectId u : list) {
            if (free(u) && bombsOn(w, u) > 0) bombers.push_back(u);
        }
        std::sort(bombers.begin(), bombers.end(), [&](ObjectId a, ObjectId b) {
            const Transform* ta = w.get<Transform>(a);
            const Transform* tb = w.get<Transform>(b);
            return std::hypot(ta->x - spots[0].x, ta->z - spots[0].z) < std::hypot(tb->x - spots[0].x, tb->z - spots[0].z);
        });
        for (ObjectId u : bombers) {
            if (healthLeft(w, target_) <= 0.0) break;
            if (sendToBomb(w, t, u, target_, f, target, plan.twoInOne, plan.together) > 0 && !plan.together) break;
        }
    }
    rs.raids = next;
}
