#include "raid.h"
#include <cstring>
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
    return inv ? countInSlots(inv->slots.data(), INVENTORY_SLOTS, bombItem()) : 0;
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

// The spots a bomb for this piece may go: free spots beside one of its tiles (on the ground) that the raider can walk to from
// where it is, the nearest first (or, for two in one, those whose blast hits two pieces first)
std::vector<Vec2> bombSpotsFor(World& w, const Terrain& t, ObjectId piece, Vec2 from, int f, int target, bool twoInOne, int most) {
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    pieceTiles(w, piece, x0, z0, x1, z1);
    std::vector<std::pair<float, Vec2>> spots;
    for (int z = z0 - 1; z <= z1 + 1; ++z) {
        for (int x = x0 - 1; x <= x1 + 1; ++x) {
            const bool inX = x >= x0 && x <= x1, inZ = z >= z0 && z <= z1;
            if (inX && inZ) continue;
            const float cx = (float)x + 0.5f, cz = (float)z + 0.5f;
            if (!bombSpotOk(w, t, cx, cz, 0)) continue;
            float score = std::hypot(cx - from.x, cz - from.z);
            if (inX == inZ) score += 0.5f;   // a corner, beside it only slantwise: the last choice
            if (twoInOne && piecesInBlast(w, f, target, cx, cz) >= 2) score -= 1000.0f;
            spots.push_back({ score, Vec2{ cx, cz } });
        }
    }
    std::sort(spots.begin(), spots.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<Vec2> out;
    for (const auto& [d, s] : spots) {
        if ((int)out.size() >= most) break;
        if (!stuckReachable(w, t, from, s)) continue;
        out.push_back(s);
    }
    return out;
}

bool isStockpile(PropKind k) {
    return k == PropKind::WoodStockpile || k == PropKind::StoneStockpile || k == PropKind::IronStockpile || k == PropKind::OreStockpile;
}

bool hasLoot(World& w, ObjectId e) {
    const PropKind k = w.get<Prop>(e)->kind;
    if (k == PropKind::Barrel) return true;
    const Storage* st = w.get<Storage>(e);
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
    for (ObjectId e : w.view<Prop, Transform>()) {
        if (e == except) continue;
        const PropInfo& info = propInfo(w.get<Prop>(e)->kind);
        if (info.foundation || info.upperFloor || info.trap) continue;
        const Transform* tr = w.get<Transform>(e);
        if (tileOf(tr->x) == x && tileOf(tr->z) == z && storeyOf(w, e) == level) return true;
    }
    return false;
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
    if (w.get<Prop>(store)->kind == PropKind::Barrel) {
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
    // Raiders on their way to a store: there, they take its loot
    for (ObjectId u : w.view<RaidSteal, Transform>()) {
        RaidSteal& o = *w.get<RaidSteal>(u);
        const Transform* st = w.get<Transform>(o.store);
        if (!st || outCold(w, u) || w.has<TrapHeld>(u) || !hasLoot(w, o.store)) {
            w.remove<RaidSteal>(u);
            continue;
        }
        const Transform* ut = w.get<Transform>(u);
        if (std::hypot(ut->x - st->x, ut->z - st->z) <= RAID_STEAL_REACH && storeyOf(w, u) == storeyOf(w, o.store)) {
            w.remove<SoloMove>(u);
            w.remove<RaidSteal>(u);
            takeFrom(w, u, o.store);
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
    // Raiders carrying loot: home with it; one downed drops it
    for (ObjectId u : w.view<RaidCarry, Transform>()) {
        if (outCold(w, u) || w.has<Carried>(u)) {
            dropRaidLoot(w, t, u);
            continue;
        }
        Vec2 home{ 0.0f, 0.0f };
        if (!homeOf(w, u, home)) continue;
        const Transform* ut = w.get<Transform>(u);
        if (std::hypot(ut->x - home.x, ut->z - home.z) <= RAID_HOME_REACH && storeyOf(w, u) == 0) {
            const RaidCarry c = *w.get<RaidCarry>(u);
            RaidState::Haul& h = rs.hauls[c.from];
            h.barrels += c.barrels;
            h.items += c.count;
            w.remove<RaidCarry>(u);
            continue;
        }
        if (!walkingNow(w, u) && !w.has<TrapHeld>(u) && !w.has<BombDodge>(u)) walkSoloTo(w, t, u, home, 0);
    }
    if ((rs.left -= dt) > 0.0f) return;
    rs.left = RAID_LOOK_SECONDS;
    // The raiders: NPC units carrying Bombs, and those sent raiding (RaidUnit), by band
    std::map<int, std::vector<ObjectId>> bands;
    for (ObjectId u : w.view<Entity, Inventory, Transform>()) {
        if (w.has<Mob>(u) || w.has<Commandable>(u) || outCold(w, u)) continue;
        if (bombsOn(w, u) <= 0 && !w.has<RaidUnit>(u)) continue;
        const int f = factionOf(w, u);
        if (f == FACTION_PLAYER || !factionRunsItself(f)) continue;
        bands[bandOf(w, u)].push_back(u);
    }
    rs.last.clear();
    std::vector<RaidState::Target> next;
    // Waves: a band of RaidUnits stays home until all are ready (and it is not on hold), then all go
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
                if (!outCold(w, u) && atHome && bombsOn(w, u) > 0) ++ready;
                if (!outCold(w, u) && !atHome && hasHome && !walkingNow(w, u) && !w.has<RaidSteal>(u) && !w.has<PlantBomb>(u) &&
                    !w.has<TrapHeld>(u) && !w.has<BombDodge>(u) && !w.has<RaidCarry>(u)) {
                    walkSoloTo(w, t, u, home, 0);
                }
            }
            if (!held && ready == (int)all.size()) {
                out = true;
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
            return !w.has<PlantBomb>(u) && !w.has<RaidSteal>(u) && !w.has<BombDodge>(u) && !w.has<TrapHeld>(u) && !w.has<RaidCarry>(u);
        };
        int bombs = 0;
        Vec2 mid{ 0.0f, 0.0f };
        for (ObjectId u : list) {
            const Transform* tr = w.get<Transform>(u);
            mid.x += tr->x / (float)list.size();
            mid.z += tr->z / (float)list.size();
            bombs += bombsOn(w, u);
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
                for (ObjectId u : w.view<RaidSteal>()) taken.push_back(w.get<RaidSteal>(u)->store);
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
                    if (!free(u)) continue;
                    const Transform* tr = w.get<Transform>(u);
                    const ObjectId s = lootNear(w, f, target, Vec2{ tr->x, tr->z }, taken, plan.storesFirst);
                    if (s == NO_OBJECT) break;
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
                if (!bombSpotsFor(w, t, cands[k].second, from, f, target, false, 1).empty()) target_ = cands[k].second;
            }
            if (target_ != NO_OBJECT && shutOut) rs.last += who + ": no way to the loot, siege; ";
        }
        if (target_ == NO_OBJECT || bombs <= 0) {
            rs.last += who + ": nothing to bomb" + (bombs <= 0 ? " (no bombs)" : "") + "; ";
            continue;
        }
        const int need = bombsToBreak(w, target_);
        const std::vector<Vec2> spots = bombSpotsFor(w, t, target_, from, f, target, plan.twoInOne, plan.together ? need : 1);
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
        // One bomb (or, together, one volley) at a time: none lit by the piece, and nobody of the band on the way to plant one
        bool busy = false;
        for (ObjectId b : w.view<Fuse, Transform>()) {
            const Transform* bt = w.get<Transform>(b);
            if (std::hypot(bt->x - spots[0].x, bt->z - spots[0].z) < 3.0f) busy = true;
        }
        for (ObjectId u : list) busy = busy || w.has<PlantBomb>(u);
        if (busy) continue;
        std::vector<ObjectId> bombers;
        for (ObjectId u : list) {
            if (free(u) && bombsOn(w, u) > 0) bombers.push_back(u);
        }
        size_t k = 0;
        for (const Vec2& s : spots) {
            if (bombers.empty()) break;
            auto nearest = std::min_element(bombers.begin(), bombers.end(), [&](ObjectId a, ObjectId b) {
                const Transform* ta = w.get<Transform>(a);
                const Transform* tb = w.get<Transform>(b);
                return std::hypot(ta->x - s.x, ta->z - s.z) < std::hypot(tb->x - s.x, tb->z - s.z);
            });
            orderPlantBomb(w, *nearest, s.x, s.z, 0);
            bombers.erase(nearest);
            if (++k >= (size_t)(plan.together ? need : 1)) break;
        }
    }
    rs.raids = next;
}
