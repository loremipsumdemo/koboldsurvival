#include "bombs.h"
#include "raid.h"
#include <algorithm>
#include <cmath>
#include "build.h"
#include "calendar.h"
#include "claims.h"
#include "components.h"
#include "game_log.h"
#include "hostility.h"
#include "inventory.h"
#include "items.h"
#include "language.h"
#include "diplomats.h"
#include "factions.h"
#include "prop_index.h"
#include "spatial.h"
#include "stuck.h"
#include "combat.h"
#include "systems.h"
#include "sounds.h"
#include "systems_internal.h"
#include "world_labels.h"

using namespace systems_detail;

namespace {
// A bomb spot shut in behind the piece it is for (bombSpotsReaching): the locked doors this near the piece count as shut, and a pocket
// of more ground than SHUT_IN_MOST tiles round the spot counts as open (a big walled yard, say; a great hall is under 400)
constexpr float SHUT_IN_LOOK = 30.0f;
constexpr int SHUT_IN_MOST = 512;

// A Bomb goes on a free spot, as a placed prop does (nothing's footprint in the way), on open ground or a finished floor, and
// never on a tile with a bomb already
bool bombSpotFree(World& w, const Terrain& t, float x, float z, int storey) {
    const int tx = tileOf(x), tz = tileOf(z);
    if (storey <= 0) {
        if (!t.walkable(tx, tz)) return false;
    } else {
        const ObjectId f = upperFloorAt(w, tx, tz, storey);
        if (f == NO_OBJECT || w.has<Blueprint>(f)) return false;
    }
    if (bombOnTile(w, x, z, storey)) return false;
    std::vector<ObjectId> near;
    propsNear(w, x, z, 3.0f, near);
    for (ObjectId e : near) {
        const Prop* p = w.get<Prop>(e);
        const PropInfo* pi = p ? &propInfo(p->kind) : nullptr;
        // A wall, door or Perimeter piece is in the way only on its own tiles: a Bomb goes right up against it (a Perimeter Gate's
        // footprint reaches past its tiles, which left only its corners, where raiders could hardly get)
        if (pi && (pi->perimeter || pi->wallRule || pi->door)) {
            if (storeyOf(w, e) != storey) continue;
            int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
            pieceTiles(w, e, x0, z0, x1, z1);
            if (tx >= x0 && tx <= x1 && tz >= z0 && tz <= z1) return false;
            continue;
        }
        if (propInTheWay(w, bombKind(), x, z, 0.0f, storey, e)) return false;
    }
    return true;
}

// A floor tile's health, given it the first time it is struck (floors were built without one): a foundation tile a wall's, an
// upper floor tile a door's, times its material's toughness
Health* pieceHealth(World& w, ObjectId e) {
    if (Health* h = w.get<Health>(e)) return h;
    const PropInfo& info = propInfo(w.get<Prop>(e)->kind);
    const double hp = info.foundation ? WALL_HEALTH * materialToughness(materialOf(w, e))
                      : info.upperFloor ? DOOR_HEALTH * materialToughness(materialOf(w, e))
                                        : pieceDefaultHealth(w, e);
    w.add(e, Health{ hp, hp });
    return w.get<Health>(e);
}
}

namespace {
// The props with a bomb flag, weakest first, and the item each is planted from
struct BombKinds {
    std::vector<int> items;
    std::vector<PropKind> kinds;
};
const BombKinds& bombKinds() {
    static const BombKinds out = [] {
        std::vector<std::pair<int, int>> order;   // power, prop
        for (int k = 0; k < propKindCount(); ++k) {
            if (propInfo((PropKind)k).bomb) order.push_back({ propInfo((PropKind)k).bombPower, k });
        }
        std::stable_sort(order.begin(), order.end());
        BombKinds b;
        for (const auto& [power, k] : order) {
            b.items.push_back(propInfo((PropKind)k).bombItemId);
            b.kinds.push_back((PropKind)k);
        }
        return b;
    }();
    return out;
}
}

int bombItem() {
    static const int out = itemTagged("bomb");
    return out;
}

const std::vector<int>& bombItems() { return bombKinds().items; }

bool isBombItem(int item) {
    if (item <= 0) return false;
    for (int b : bombItems()) {
        if (b == item) return true;
    }
    return false;
}

PropKind bombKindOf(int item) {
    const BombKinds& b = bombKinds();
    for (int want : { item, bombItem() }) {
        for (size_t i = 0; i < b.items.size(); ++i) {
            if (b.items[i] == want) return b.kinds[i];
        }
    }
    return b.kinds.empty() ? PropKind::Wagon : b.kinds.front();
}

PropKind bombKind() { return bombKindOf(bombItem()); }

int bombsIn(const Inventory& inv) {
    int n = 0;
    for (int b : bombItems()) n += countInSlots(inv.slots.data(), INVENTORY_SLOTS, b);
    return n;
}

int strongestBombIn(const Inventory& inv) {
    const std::vector<int>& items = bombItems();
    for (auto it = items.rbegin(); it != items.rend(); ++it) {
        if (countInSlots(inv.slots.data(), INVENTORY_SLOTS, *it) > 0) return *it;
    }
    return 0;
}

bool blastReaches(World& w, ObjectId piece, int tx, int tz, int storey, float reach) {
    const Prop* p = w.get<Prop>(piece);
    if (!p) return false;
    const PropInfo& info = propInfo(p->kind);
    const int s = storeyOf(w, piece);
    // The floor it stands on and the one over its head; the walls, doors and the rest on its floor and the floors below and above
    bool layer = false;
    if (info.foundation) layer = storey == 0;
    else if (info.upperFloor) layer = s == storey || s == storey + 1;
    else layer = s >= storey - 1 && s <= storey + 1;
    if (!layer) return false;
    // Within reach: its tile nearest the Bomb's
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    pieceTiles(w, piece, x0, z0, x1, z1);
    const int dx = std::clamp(tx, x0, x1) - tx, dz = std::clamp(tz, z0, z1) - tz;
    return (float)(dx * dx + dz * dz) <= reach * reach;
}

std::vector<ObjectId> blastPieces(World& w, int tx, int tz, int storey, float reach) {
    std::vector<ObjectId> out;
    std::vector<ObjectId> near;
    propsNear(w, (float)tx + 0.5f, (float)tz + 0.5f, 4.0f + reach, near);
    for (ObjectId e : near) {
        const Prop* p = w.get<Prop>(e);
        if (!p || w.has<Blueprint>(e)) continue;
        const PropInfo& info = propInfo(p->kind);
        // Building pieces, towers, and Perimeter Walls and Gates (they stand on the ground, not on a foundation: ten times as strong)
        if (!isBuildingPiece(p->kind) && !info.tower && !info.perimeter) continue;
        if (blastReaches(w, e, tx, tz, storey, reach)) out.push_back(e);
    }
    return out;
}

int blastBomb(World& w, ObjectId bomb) {
    const Transform* tr = w.get<Transform>(bomb);
    if (!tr) return 0;
    const Transform at = *tr;
    const int storey = storeyOf(w, bomb);
    const int owner = w.has<Owner>(bomb) ? w.get<Owner>(bomb)->faction : -1;
    // Its kind's power and reach (a Mega or Omega Bomb blows harder and further, with a bigger fireball and smoke)
    const Prop* bp = w.get<Prop>(bomb);
    const PropInfo* kind = bp && propInfo(bp->kind).bomb ? &propInfo(bp->kind) : nullptr;
    const int power = kind ? kind->bombPower : 1;
    const float reach = kind ? kind->bombReach : BOMB_REACH;
    const float size = reach / BOMB_REACH;
    // The explosion sounds of what the blast hits most: wood, stone, iron or Dragon Crystal (wood when it hits nothing built); both
    // of that material's booms at once for a Mega or Omega Bomb
    const std::vector<ObjectId> hit = blastPieces(w, tileOf(at.x), tileOf(at.z), storey, reach);
    int byMaterial[4] = { 0, 0, 0, 0 };   // wood, stone, metal, crystal
    for (ObjectId e : hit) {
        const Sfx s = pieceHitSound(w, e);
        ++byMaterial[s == Sfx::HitStone ? 1 : s == Sfx::HitMetal ? 2 : s == Sfx::HitCrystal ? 3 : 0];
    }
    int most = 0;
    for (int m = 1; m < 4; ++m)
        if (byMaterial[m] > byMaterial[most]) most = m;
    static const Sfx BOOMS[4] = { Sfx::ExplosionWoodA, Sfx::ExplosionStoneA, Sfx::ExplosionMetalA, Sfx::ExplosionCrystalA };
    static const Sfx BIG_BOOMS[4] = { Sfx::ExplosionWoodB, Sfx::ExplosionStoneB, Sfx::ExplosionMetalB, Sfx::ExplosionCrystalB };
    queueSoundFrom(w, BOOMS[most], bomb);
    if (kind && kind->bombPower > 1) queueSoundFrom(w, BIG_BOOMS[most], bomb);
    releasePropLinks(w, bomb);
    w.destroy(bomb);
    queuePuff(w, at.x, at.y, at.z, PuffKind::Blast, size);
    std::vector<ObjectId> broken;
    std::vector<Sfx> sounded;   // one hit sound for each material the blast reaches
    for (ObjectId e : hit) {
        Health* h = pieceHealth(w, e);
        if (!h) continue;
        if (const Sfx s = pieceHitSound(w, e); std::find(sounded.begin(), sounded.end(), s) == sounded.end()) {
            sounded.push_back(s);
            queueSoundFrom(w, s, e);
        }
        h->value -= BOMB_DAMAGE * power;
        if (BombStruck* bs = w.get<BombStruck>(e)) bs->hours = BOMB_NO_MEND_HOURS;
        else w.add(e, BombStruck{});
        queueHitSmoke(w, e, size);
        if (const Owner* o = w.get<Owner>(e); o && owner >= 0 && o->faction != owner) {
            diplomatEvent(w, DiplomatEvent::Damage, owner, o->faction);
            w.resource<BombedAt>().seconds[o->faction] = w.resource<WorldClock>().seconds;
        }
        if (h->value <= 0.0) broken.push_back(e);
    }
    // Foundations last: one takes what stands on it, which may be on the list too
    std::stable_partition(broken.begin(), broken.end(), [&](ObjectId e) { return !propInfo(w.get<Prop>(e)->kind).foundation; });
    int count = 0;
    for (ObjectId e : broken) {
        if (!w.has<Prop>(e)) continue;
        breakBuilding(w, e);
        ++count;
    }
    // Living things in the blast: hurt, whoever they are
    for (ObjectId u : w.view<Entity, Needs, Transform>()) {
        const Transform* ut = w.get<Transform>(u);
        const int dx = tileOf(ut->x) - tileOf(at.x), dz = tileOf(ut->z) - tileOf(at.z);
        if ((float)(dx * dx + dz * dz) > reach * reach) continue;
        if (std::abs(storeyOf(w, u) - storey) > 1 || w.has<Corpse>(u)) continue;
        Needs* n = w.get<Needs>(u);
        const int before = n->hp;
        n->hp = std::max(0, before - BOMB_UNIT_DAMAGE * power);
        if (n->hp == before) continue;
        n->changed |= NEEDS_HP_CHANGED;
        queueFloatingNumber(w, FloatingNumber{ ut->x, ut->y, ut->z, before - n->hp, Tint::Red, 0.0f });
        queueLog(w, langf("MISC_LOG_DAMAGE", { nameOf(w, u), std::to_string(before - n->hp) }), LogKind::Damage, LogWho(!w.has<Commandable>(u), u));
        if (n->hp == 0) queueLog(w, langf("MISC_IS_DOWN", { nameOf(w, u) }), LogKind::Damage, LogWho(!w.has<Commandable>(u), u));
    }
    if (count > 0) collapseCheck(w);
    queueLog(w, langf("MISC_BOMB_BLAST", { lang(kind ? kind->nameKey : std::string("PROP_BOMB")) }), LogKind::Seen);
    return count;
}

ObjectId placeBomb(World& w, const Terrain& t, int faction, float x, float z, int storey, PropKind kind) {
    if (!bombSpotFree(w, t, x, z, storey)) return NO_OBJECT;
    if (!propInfo(kind).bomb) kind = bombKind();
    const ObjectId e = placeBuiltProp(w, t, kind, x, z, 0.0f, std::max(faction, 0), storey);
    if (e == NO_OBJECT) return e;
    if (faction >= 0) w.add(e, Owner{ faction });
    w.add(e, Fuse{});
    return e;
}

ObjectId plantBomb(World& w, const Terrain& t, ObjectId unit, float x, float z, int storey, int item, bool lit) {
    Inventory* inv = w.get<Inventory>(unit);
    if (!inv) return NO_OBJECT;
    if (!isBombItem(item)) item = strongestBombIn(*inv);
    if (item <= 0 || countInSlots(inv->slots.data(), INVENTORY_SLOTS, item) <= 0) return NO_OBJECT;
    const ObjectId e = placeBomb(w, t, factionOf(w, unit), x, z, storey, bombKindOf(item));
    if (e == NO_OBJECT) return e;
    if (!lit) {
        w.remove<Fuse>(e);
        w.add(e, BombLaid{ unit });
    }
    takeFromSlots(inv->slots.data(), INVENTORY_SLOTS, item, 1);
    queueItemMove(w, unit, NO_OBJECT, item, 1);
    queueLog(w, langf("MISC_BOMB_PLANTED", { nameOf(w, unit), itemNameOf(item) }), LogKind::Seen, LogWho(!w.has<Commandable>(unit), unit));
    return e;
}

bool bombOnTile(World& w, float x, float z, int storey) {
    const int tx = tileOf(x), tz = tileOf(z);
    std::vector<ObjectId> near;
    propsNear(w, (float)tx + 0.5f, (float)tz + 0.5f, 1.5f, near);
    for (ObjectId e : near) {
        const Prop* p = w.get<Prop>(e);
        const Transform* bt = w.get<Transform>(e);
        if (p && bt && propInfo(p->kind).bomb && storeyOf(w, e) == storey && tileOf(bt->x) == tx && tileOf(bt->z) == tz) return true;
    }
    return false;
}

std::vector<Vec2> bombSpotsReaching(World& w, const Terrain& t, ObjectId piece, float reach, Vec2 from, int most, bool ordered,
                                    const std::function<float(Vec2)>& score, int faction) {
    std::vector<Vec2> out;
    if (!w.has<Prop>(piece) || most <= 0) return out;
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    pieceTiles(w, piece, x0, z0, x1, z1);
    const int storey = storeyOf(w, piece), r = (int)std::floor(reach);
    // The ground behind the piece (inside the house whose door it is) is no spot: walking there means going through the piece itself,
    // or through a door that stays locked to the planter, however much open ground is round the planter
    std::vector<std::pair<int, int>> shut;
    if (storey == 0) {
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) shut.push_back({ x, z });
        }
        const float cx = 0.5f * (float)(x0 + x1 + 1), cz = 0.5f * (float)(z0 + z1 + 1);
        for (ObjectId d : w.view<Lock, Transform>()) {
            const Lock* l = w.get<Lock>(d);
            const Transform* dt = w.get<Transform>(d);
            if (d == piece || !l->locked || w.has<Blueprint>(d) || std::hypot(dt->x - cx, dt->z - cz) > SHUT_IN_LOOK) continue;
            if (faction >= 0 && (l->faction == faction || factionsAllied(w, faction, l->faction))) continue;
            int dx0 = 0, dz0 = 0, dx1 = 0, dz1 = 0;
            pieceTiles(w, d, dx0, dz0, dx1, dz1);
            for (int z = dz0; z <= dz1; ++z) {
                for (int x = dx0; x <= dx1; ++x) shut.push_back({ x, z });
            }
        }
    }
    std::vector<std::pair<float, Vec2>> spots;
    for (int z = z0 - r; z <= z1 + r; ++z) {
        for (int x = x0 - r; x <= x1 + r; ++x) {
            if (x >= x0 && x <= x1 && z >= z0 && z <= z1) continue;   // its own tiles
            if (!blastReaches(w, piece, x, z, storey, reach)) continue;
            const float cx = (float)x + 0.5f, cz = (float)z + 0.5f;
            if (!bombSpotOk(w, t, cx, cz, storey) || (!ordered && bombSpotOrdered(w, cx, cz, storey))) continue;
            // Straight beside it first, then slantwise (half a tile further, as it were), then further out
            const int dx = std::clamp(x, x0, x1) - x, dz = std::clamp(z, z0, z1) - z;
            float s = std::hypot(cx - from.x, cz - from.z) + 0.5f * (float)(dx * dx + dz * dz - 1);
            if (score) s += score(Vec2{ cx, cz });
            spots.push_back({ s, Vec2{ cx, cz } });
        }
    }
    std::stable_sort(spots.begin(), spots.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    // Walked from the open ground nearest `from` (a home point by a barrel, a unit brushing a wall). walkOverGround asks the navigation
    // regions, where a map has them, rather than searching the ground for every spot
    const Vec2 start = storey == 0 && !spots.empty() ? t.snap(from) : from;
    for (const auto& [d, s] : spots) {
        if ((int)out.size() >= most) break;
        if (storey == 0 && (stuckShutIn(w, t, s, start, shut, SHUT_IN_MOST) || !walkOverGround(w, t, start, s))) continue;
        out.push_back(s);
    }
    return out;
}

double bombDamageComing(World& w, ObjectId piece) {
    const Transform* pt = w.get<Transform>(piece);
    if (!pt || !w.has<Prop>(piece)) return 0.0;
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    pieceTiles(w, piece, x0, z0, x1, z1);
    const float cx = 0.5f * (float)(x0 + x1 + 1), cz = 0.5f * (float)(z0 + z1 + 1);
    const float within = 0.5f * std::hypot((float)(x1 - x0 + 1), (float)(z1 - z0 + 1)) + 3.5f;   // past the furthest reach
    double d = 0.0;
    // Bombs down (lit or laid)
    std::vector<ObjectId> near;
    propsNear(w, cx, cz, within, near);
    for (ObjectId e : near) {
        const Prop* p = w.get<Prop>(e);
        const Transform* bt = w.get<Transform>(e);
        if (!p || !bt || !propInfo(p->kind).bomb) continue;
        const PropInfo& kind = propInfo(p->kind);
        if (blastReaches(w, piece, tileOf(bt->x), tileOf(bt->z), storeyOf(w, e), kind.bombReach)) d += BOMB_DAMAGE * kind.bombPower;
    }
    // Spots units are on their way to
    for (ObjectId u : w.view<PlantBomb>()) {
        const Inventory* inv = w.get<Inventory>(u);
        for (const BombSpot& s : w.get<PlantBomb>(u)->spots) {
            if (std::hypot(s.x - cx, s.z - cz) > within) continue;
            const int item = s.item > 0 ? s.item : inv ? strongestBombIn(*inv) : 0;
            const PropInfo& kind = propInfo(bombKindOf(item));
            if (blastReaches(w, piece, tileOf(s.x), tileOf(s.z), s.storey, kind.bombReach)) d += BOMB_DAMAGE * kind.bombPower;
        }
    }
    return d;
}

bool bombSpotOrdered(World& w, float x, float z, int storey) {
    const int tx = tileOf(x), tz = tileOf(z);
    for (ObjectId u : w.view<PlantBomb>()) {
        for (const BombSpot& s : w.get<PlantBomb>(u)->spots) {
            if (s.storey == storey && tileOf(s.x) == tx && tileOf(s.z) == tz) return true;
        }
    }
    return false;
}

int bombSpotsOrdered(World& w, ObjectId unit, int item) {
    const PlantBomb* o = w.get<PlantBomb>(unit);
    int n = 0;
    if (o) {
        for (const BombSpot& s : o->spots) n += item <= 0 || s.item == item ? 1 : 0;
    }
    return n;
}

bool orderPlantBomb(World& w, ObjectId unit, float x, float z, int storey, int item, bool more) {
    if (bombSpotOrdered(w, x, z, storey)) return false;   // one bomb to a tile
    item = isBombItem(item) ? item : 0;
    // Never more spots than it carries bombs for, of that kind and in all, as a player's clicks stop there
    const Inventory* inv = w.get<Inventory>(unit);
    PlantBomb* had = more ? w.get<PlantBomb>(unit) : nullptr;
    const int all = had ? (int)had->spots.size() : 0, ofKind = had && item > 0 ? bombSpotsOrdered(w, unit, item) : 0;
    if (!inv || bombsIn(*inv) <= all || (item > 0 && countInSlots(inv->slots.data(), INVENTORY_SLOTS, item) <= ofKind)) return false;
    const BombSpot spot{ x, z, storey, item };
    if (had) {
        if ((int)had->spots.size() >= BOMB_ORDER_SPOTS) return false;
        had->spots.push_back(spot);
        return true;
    }
    clearOrders(w, unit);
    PlantBomb o;
    o.spots.push_back(spot);
    w.add(unit, o);
    return true;
}

bool bombSpotOk(World& w, const Terrain& t, float x, float z, int storey) { return bombSpotFree(w, t, x, z, storey); }

namespace {
// The bombs this planter laid unlit: lit now, all at once
void lightLaid(World& w, ObjectId planter) {
    for (ObjectId b : w.view<BombLaid>()) {
        if (w.get<BombLaid>(b)->planter != planter) continue;
        w.remove<BombLaid>(b);
        if (w.has<Prop>(b)) w.add(b, Fuse{});
    }
}
}

void bombSystem(World& w, Terrain& t, float dt) {
    // Carriers on their way to plant: one bomb at each spot of the order in turn, laid unlit, and all of them lit once the last is
    // down (or the order ends otherwise), so they go off together
    for (ObjectId u : w.view<PlantBomb, Transform>()) {
        PlantBomb& o = *w.get<PlantBomb>(u);
        const Inventory* inv = w.get<Inventory>(u);
        auto carries = [&](int item) {
            return inv && (item > 0 ? countInSlots(inv->slots.data(), INVENTORY_SLOTS, item) : bombsIn(*inv)) > 0;
        };
        while (!o.spots.empty() && !carries(o.spots.front().item)) o.spots.erase(o.spots.begin());   // none of that kind left
        if (o.spots.empty() || outCold(w, u)) {
            w.remove<PlantBomb>(u);
            lightLaid(w, u);
            continue;
        }
        if (w.has<BombDodge>(u)) continue;   // running from a lit one: on once it has gone off
        if (w.has<AttackOrder>(u) && w.has<RaidUnit>(u)) continue;   // a raider fighting back (raid.cpp): on once the fight is over
        const BombSpot s = o.spots.front();
        const Transform* tr = w.get<Transform>(u);
        bool done = false;
        if (storeyOf(w, u) == s.storey && std::hypot(tr->x - s.x, tr->z - s.z) <= BOMB_PLANT_REACH) {
            w.remove<SoloMove>(u);
            const bool ok = plantBomb(w, t, u, s.x, s.z, s.storey, s.item, false) != NO_OBJECT;
            ++w.resource<BombTally>().byUnit[u][ok ? 0 : 1];
            done = true;
        } else if (walkingNow(w, u)) {
            continue;
        } else if (o.sent && (o.waited += dt) > BOMB_GIVE_UP_SECONDS) {
            ++w.resource<BombTally>().byUnit[u][2];
            done = true;
        }
        if (done) {
            o.spots.erase(o.spots.begin());
            o.waited = 0.0f;
            o.sent = false;
            if (o.spots.empty()) {
                w.remove<PlantBomb>(u);
                lightLaid(w, u);
            }
            continue;
        }
        walkSoloTo(w, t, u, Vec2{ s.x, s.z }, s.storey);
        o.sent = true;
    }
    // Planted Bombs: the fuse burns down, then it blows
    // (A Bomb from a save has no Fuse, and one laid by a planter no longer under its order is unlit: once a second, any such is lit)
    BombScan& scan = w.resource<BombScan>();
    if ((scan.left -= dt) <= 0.0f) {
        scan.left = 1.0f;
        for (ObjectId e : w.view<Prop>()) {
            if (!propInfo(w.get<Prop>(e)->kind).bomb || w.has<Fuse>(e)) continue;
            if (const BombLaid* l = w.get<BombLaid>(e); l && w.has<PlantBomb>(l->planter) && !outCold(w, l->planter)) continue;
            w.remove<BombLaid>(e);
            w.add(e, Fuse{});
        }
    }
    std::vector<ObjectId> blow;
    for (ObjectId e : w.view<Fuse>()) {
        if (!w.has<Prop>(e)) {
            w.remove<Fuse>(e);
            continue;
        }
        Fuse& f = *w.get<Fuse>(e);
        const float before = f.left;
        f.left -= dt;
        if (std::ceil(f.left) < std::ceil(before) && f.left > 0.0f) queueSoundFrom(w, Sfx::Fuse, e);   // it sizzles each second it burns
        if (f.left <= 0.0f) blow.push_back(e);
    }
    for (ObjectId e : blow) blastBomb(w, e);
    // Anyone near a lit Bomb runs clear of every lit one that could reach it and waits there; once the nearest has gone off they go
    // back to what they were at (still near another, they run again)
    for (ObjectId u : w.view<BombDodge>()) {
        const ObjectId b = w.get<BombDodge>(u)->bomb;
        if (!w.has<Fuse>(b) || !w.has<Prop>(b)) w.remove<BombDodge>(u);
    }
    struct Lit {
        ObjectId e;
        Vec2 at;
        int storey;
        float reach, within;   // a Mega or Omega Bomb reaches further, so it is run from further
    };
    std::vector<Lit> lit;
    for (ObjectId b : w.view<Fuse, Transform>()) {
        const Transform* bt = w.get<Transform>(b);
        const Prop* bp = w.get<Prop>(b);
        const float reach = bp && propInfo(bp->kind).bomb ? propInfo(bp->kind).bombReach : BOMB_REACH;
        lit.push_back(Lit{ b, Vec2{ bt->x, bt->z }, storeyOf(w, b), reach, BOMB_DODGE_RADIUS + std::max(0.0f, reach - BOMB_REACH) });
    }
    if (lit.empty()) return;
    for (ObjectId u : w.view<Entity, Transform>()) {
        const Transform* ut = w.get<Transform>(u);
        if (!ut || outCold(w, u) || w.has<Carried>(u) || w.has<Corpse>(u)) continue;
        // Everyone runs, yours too, whatever their orders: standing in a lit bomb's reach is never what was meant (the order goes on
        // once the bomb has gone off)
        const int us = storeyOf(w, u);
        const auto onFloors = [&](const Lit& b) { return std::abs(us - b.storey) <= 1; };
        // Already running: again only if a bomb lit since reaches the spot it runs to (then from that one too)
        const BombDodge* was = w.get<BombDodge>(u);
        bool threatened = false;
        if (was) {
            for (const Lit& b : lit) threatened = threatened || (onFloors(b) && std::hypot(was->to.x - b.at.x, was->to.z - b.at.z) < b.reach + 1.0f);
            if (!threatened) continue;
        }
        // The lit bombs it is near (or that reach where it was running to), the nearest, and the way away from them all (the
        // nearer one, the more it counts)
        std::vector<const Lit*> near;
        const Lit* nearest = nullptr;
        float nearestD = 1e9f, ax = 0.0f, az = 0.0f, run = BOMB_DODGE_RUN;
        // Where it is walking to: one whose walk ends within a lit bomb's reach turns away now, not once it is there (sent to plant at
        // the same door, or to a store by it, it walked into the blast just as the fuse ran out)
        const SoloMove* walk = w.get<SoloMove>(u);
        const bool walking = !was && walk && walk->next < walk->waypoints.size();
        for (const Lit& b : lit) {
            const float d = std::hypot(ut->x - b.at.x, ut->z - b.at.z);
            const bool reachesTo = was && std::hypot(was->to.x - b.at.x, was->to.z - b.at.z) < b.reach + 1.0f;
            const bool goingInto = walking && d < b.within + BOMB_DODGE_RUN &&
                                   std::hypot(walk->waypoints.back().x - b.at.x, walk->waypoints.back().z - b.at.z) < b.reach + 1.0f;
            if (!onFloors(b) || (d > b.within && !reachesTo && !goingInto)) continue;
            near.push_back(&b);
            ax += (ut->x - b.at.x) / std::max(d * d, 0.05f);
            az += (ut->z - b.at.z) / std::max(d * d, 0.05f);
            run = std::max(run, BOMB_DODGE_RUN + b.reach - BOMB_REACH);
            if (d < nearestD) {
                nearestD = d;
                nearest = &b;
            }
        }
        if (!nearest) continue;
        const float away = std::hypot(ax, az) > 1e-4f ? std::atan2(az, ax) : std::atan2(ut->z - nearest->at.z, ut->x - nearest->at.x);
        // RUN from the nearest, straight away from them all and then turning further: the first open spot a tile clear of every lit
        // one's reach, else the open one clearest of them
        static const float TURNS[] = { 0.0f, 0.6f, -0.6f, 1.2f, -1.2f, 2.0f, -2.0f, 3.14159f };
        bool any = false;
        Vec2 to{ 0.0f, 0.0f };
        float bestClear = -1e9f;
        // Only a spot it can get to at once. First one in a straight line with no wall, door or closed ground between: a spot past
        // the door being bombed is "walkable" by a way through that door (which stops it) or round the whole house (too long for the
        // fuse), and the unit stood in the blast. Failing all of those, any it can walk to at all. The usual distance first, then
        // further, then nearer
        const Vec2 from{ ut->x, ut->z };
        auto straight = [&](Vec2 c) {
            const float len = std::hypot(c.x - from.x, c.z - from.z);
            const int steps = std::max(1, (int)(len / 0.25f));
            for (int k = 1; k <= steps; ++k) {
                const float px = from.x + (c.x - from.x) * (float)k / (float)steps, pz = from.z + (c.z - from.z) * (float)k / (float)steps;
                if (!t.isFree(px, pz) || groundPieceAt(w, tileOf(px), tileOf(pz), 0) != NO_OBJECT) return false;
            }
            return true;
        };
        for (int pass = 0; pass < 2 && !any; ++pass) {
            bool clearFound = false;
            for (float far : { 1.0f, 1.6f, 0.7f, 2.2f }) {
                for (float turn : TURNS) {
                    const float x = nearest->at.x + std::cos(away + turn) * run * far, z = nearest->at.z + std::sin(away + turn) * run * far;
                    if (!openTile(t, x, z)) continue;
                    const Vec2 c{ std::floor(x) + 0.5f, std::floor(z) + 0.5f };
                    if (us == 0 && (pass == 0 ? !straight(c) : !walkOverGround(w, t, from, c))) continue;
                    float clear = 1e9f;
                    for (const Lit& b : lit) {
                        if (onFloors(b)) clear = std::min(clear, std::hypot(c.x - b.at.x, c.z - b.at.z) - b.reach);
                    }
                    if (clear > bestClear) {
                        bestClear = clear;
                        to = c;
                        any = true;
                    }
                    if (clear >= 1.0f) {
                        clearFound = true;
                        break;
                    }
                }
                if (clearFound) break;
            }
        }
        if (!any) continue;
        if (was) {
            // Only for a spot clearer than the one it runs to (none clear anywhere: it keeps going)
            float wasClear = 1e9f;
            for (const Lit& b : lit) {
                if (onFloors(b)) wasClear = std::min(wasClear, std::hypot(was->to.x - b.at.x, was->to.z - b.at.z) - b.reach);
            }
            if (bestClear <= wasClear + 0.5f) continue;
        }
        if (Behaviors* bh = w.get<Behaviors>(u); bh && bh->busy) stopAutoStep(w, u, *bh);
        if (Combat* c = w.get<Combat>(u)) c->target = NO_OBJECT;
        w.remove<AttackOrder>(u);
        walkSoloTo(w, t, u, to, us);
        w.add(u, BombDodge{ nearest->e, to });
    }
}
