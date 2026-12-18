#include "bombs.h"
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
// A Bomb goes on a free spot, as a placed prop does (nothing's footprint in the way), on open ground or a finished floor
bool bombSpotFree(World& w, const Terrain& t, float x, float z, int storey) {
    const int tx = tileOf(x), tz = tileOf(z);
    if (storey <= 0) {
        if (!t.walkable(tx, tz)) return false;
    } else {
        const ObjectId f = upperFloorAt(w, tx, tz, storey);
        if (f == NO_OBJECT || w.has<Blueprint>(f)) return false;
    }
    std::vector<ObjectId> near;
    propsNear(w, x, z, 3.0f, near);
    for (ObjectId e : near) {
        // A wall, door or Perimeter piece is in the way only on its own tiles: a Bomb goes right up against it (a Perimeter Gate's
        // footprint reaches past its tiles, which left only its corners, where raiders could hardly get)
        const Prop* p = w.get<Prop>(e);
        const PropInfo* pi = p ? &propInfo(p->kind) : nullptr;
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
        const int s = storeyOf(w, e);
        // The floor it stands on and the one over its head; the walls, doors and the rest on its floor and the floors below and above
        bool layer = false;
        if (info.foundation) layer = storey == 0;
        else if (info.upperFloor) layer = s == storey || s == storey + 1;
        else layer = s >= storey - 1 && s <= storey + 1;
        if (!layer) continue;
        // Within reach: its tile nearest the Bomb's
        int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
        pieceTiles(w, e, x0, z0, x1, z1);
        const int dx = std::clamp(tx, x0, x1) - tx, dz = std::clamp(tz, z0, z1) - tz;
        if ((float)(dx * dx + dz * dz) > reach * reach) continue;
        out.push_back(e);
    }
    return out;
}

int blastBomb(World& w, ObjectId bomb) {
    const Transform* tr = w.get<Transform>(bomb);
    if (!tr) return 0;
    const Transform at = *tr;
    const int storey = storeyOf(w, bomb);
    const int owner = w.has<Owner>(bomb) ? w.get<Owner>(bomb)->faction : -1;
    const int charges = w.has<BombCharges>(bomb) ? std::max(1, w.get<BombCharges>(bomb)->n) : 1;   // a bundle blows as that many
    // Its kind's power and reach (a Mega or Omega Bomb blows harder and further, with a bigger fireball and smoke)
    const Prop* bp = w.get<Prop>(bomb);
    const PropInfo* kind = bp && propInfo(bp->kind).bomb ? &propInfo(bp->kind) : nullptr;
    const int power = (kind ? kind->bombPower : 1) * charges;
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
    const ObjectId e = placeBuiltProp(w, t, kind, x, z, 0.0f, faction, storey);
    if (e == NO_OBJECT) return e;
    w.add(e, Owner{ faction });
    w.add(e, Fuse{});
    return e;
}

ObjectId plantBomb(World& w, const Terrain& t, ObjectId unit, float x, float z, int storey, int count, int item) {
    Inventory* inv = w.get<Inventory>(unit);
    if (!inv) return NO_OBJECT;
    if (!isBombItem(item)) item = strongestBombIn(*inv);
    const int carried = item > 0 ? countInSlots(inv->slots.data(), INVENTORY_SLOTS, item) : 0;
    if (carried <= 0) return NO_OBJECT;
    const int n = std::clamp(count, 1, carried);
    const ObjectId e = placeBomb(w, t, factionOf(w, unit), x, z, storey, bombKindOf(item));
    if (e == NO_OBJECT) return e;
    if (n > 1) w.add(e, BombCharges{ n });
    takeFromSlots(inv->slots.data(), INVENTORY_SLOTS, item, n);
    queueItemMove(w, unit, NO_OBJECT, item, n);
    const std::string name = itemNameOf(item);
    queueLog(w, n > 1 ? langf("MISC_BOMBS_PLANTED", { nameOf(w, unit), std::to_string(n), name }) : langf("MISC_BOMB_PLANTED", { nameOf(w, unit), name }),
             LogKind::Seen, LogWho(!w.has<Commandable>(unit), unit));
    return e;
}

void orderPlantBomb(World& w, ObjectId unit, float x, float z, int storey, int count, int item) {
    clearOrders(w, unit);
    PlantBomb o;
    o.x = x;
    o.z = z;
    o.storey = storey;
    o.count = std::max(1, count);
    o.item = isBombItem(item) ? item : 0;
    w.add(unit, o);
}

bool bombSpotOk(World& w, const Terrain& t, float x, float z, int storey) { return bombSpotFree(w, t, x, z, storey); }

void bombSystem(World& w, Terrain& t, float dt) {
    // Carriers on their way to plant
    for (ObjectId u : w.view<PlantBomb, Transform>()) {
        PlantBomb& o = *w.get<PlantBomb>(u);
        const Inventory* inv = w.get<Inventory>(u);
        const int carried = !inv ? 0 : o.item > 0 ? countInSlots(inv->slots.data(), INVENTORY_SLOTS, o.item) : bombsIn(*inv);
        if (carried <= 0 || outCold(w, u)) {
            w.remove<PlantBomb>(u);
            continue;
        }
        const Transform* tr = w.get<Transform>(u);
        if (storeyOf(w, u) == o.storey && std::hypot(tr->x - o.x, tr->z - o.z) <= BOMB_PLANT_REACH) {
            w.remove<SoloMove>(u);
            const bool ok = plantBomb(w, t, u, o.x, o.z, o.storey, o.count, o.item) != NO_OBJECT;
            ++w.resource<BombTally>().byUnit[u][ok ? 0 : 1];
            w.remove<PlantBomb>(u);
            continue;
        }
        if (walkingNow(w, u)) continue;
        if (o.sent && (o.waited += dt) > BOMB_GIVE_UP_SECONDS) {
            ++w.resource<BombTally>().byUnit[u][2];
            w.remove<PlantBomb>(u);
            continue;
        }
        walkSoloTo(w, t, u, Vec2{ o.x, o.z }, o.storey);
        o.sent = true;
    }
    // Planted Bombs: the fuse burns down, then it blows
    // (A Bomb from a save has no Fuse: once a second, any found without one is lit)
    BombScan& scan = w.resource<BombScan>();
    if ((scan.left -= dt) <= 0.0f) {
        scan.left = 1.0f;
        for (ObjectId e : w.view<Prop>()) {
            if (propInfo(w.get<Prop>(e)->kind).bomb && !w.has<Fuse>(e)) w.add(e, Fuse{});
        }
    }
    std::vector<ObjectId> blow;
    for (ObjectId e : w.view<Fuse>()) {
        if (!w.has<Prop>(e)) {
            w.remove<Fuse>(e);
            continue;
        }
        Fuse& f = *w.get<Fuse>(e);
        f.left -= dt;
        if (f.left <= 0.0f) blow.push_back(e);
    }
    for (ObjectId e : blow) blastBomb(w, e);
    // Anyone near a lit Bomb runs clear of it and waits there; once it has gone off they go back to what they were at
    for (ObjectId u : w.view<BombDodge>()) {
        const ObjectId b = w.get<BombDodge>(u)->bomb;
        if (!w.has<Fuse>(b) || !w.has<Prop>(b)) w.remove<BombDodge>(u);
    }
    for (ObjectId b : w.view<Fuse, Transform>()) {
        const Transform bt = *w.get<Transform>(b);
        const int bs = storeyOf(w, b);
        // A Mega or Omega Bomb reaches further, so it is run from further
        const Prop* bp = w.get<Prop>(b);
        const float more = bp && propInfo(bp->kind).bomb ? std::max(0.0f, propInfo(bp->kind).bombReach - BOMB_REACH) : 0.0f;
        const float within = BOMB_DODGE_RADIUS + more, run = BOMB_DODGE_RUN + more;
        for (ObjectId u : w.view<Entity, Transform>()) {
            const Transform* ut = w.get<Transform>(u);
            if (!ut || w.has<BombDodge>(u) || outCold(w, u) || w.has<Carried>(u) || w.has<Corpse>(u)) continue;
            if (std::abs(storeyOf(w, u) - bs) > 1 || std::hypot(ut->x - bt.x, ut->z - bt.z) > within) continue;
            if (w.has<Commandable>(u) && hasPlayerOrder(w, u)) continue;
            const float away = std::atan2(ut->z - bt.z, ut->x - bt.x);
            static const float TURNS[] = { 0.0f, 0.6f, -0.6f, 1.2f, -1.2f, 2.0f, -2.0f, 3.14159f };
            for (float turn : TURNS) {
                const float x = bt.x + std::cos(away + turn) * run, z = bt.z + std::sin(away + turn) * run;
                if (!openTile(t, x, z)) continue;
                if (Behaviors* bh = w.get<Behaviors>(u); bh && bh->busy) stopAutoStep(w, u, *bh);
                if (Combat* c = w.get<Combat>(u)) c->target = NO_OBJECT;
                w.remove<AttackOrder>(u);
                walkSoloTo(w, t, u, Vec2{ std::floor(x) + 0.5f, std::floor(z) + 0.5f }, storeyOf(w, u));
                w.add(u, BombDodge{ b });
                break;
            }
        }
    }
}
