#include "raid.h"
#include <algorithm>
#include <cmath>
#include <map>
#include "bombs.h"
#include "building.h"
#include "components.h"
#include "factions.h"
#include "inventory.h"
#include "props.h"
#include "stuck.h"
#include "systems_internal.h"

using namespace systems_detail;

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

// Where a bomb for this piece goes: a free spot on the ground beside one of its tiles, the one nearest where the raiders are
bool bombSpotFor(World& w, const Terrain& t, ObjectId piece, Vec2 from, Vec2& out) {
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    pieceTiles(w, piece, x0, z0, x1, z1);
    float best = 1e9f;
    bool found = false;
    for (int z = z0 - 1; z <= z1 + 1; ++z) {
        for (int x = x0 - 1; x <= x1 + 1; ++x) {
            const bool inX = x >= x0 && x <= x1, inZ = z >= z0 && z <= z1;
            if (inX == inZ) continue;   // beside a side: not inside it, not at a corner
            const float cx = (float)x + 0.5f, cz = (float)z + 0.5f;
            // On open ground outside: not on a building's floor, which may be inside its walls, out of the raiders' reach
            if (foundationAt(w, x, z) != NO_OBJECT || !bombSpotOk(w, t, cx, cz, 0)) continue;
            const float d = std::hypot(cx - from.x, cz - from.z);
            if (d < best) {
                best = d;
                out = Vec2{ cx, cz };
                found = true;
            }
        }
    }
    return found;
}
}

void raidSystem(World& w, Terrain& t, float dt) {
    RaidState& rs = w.resource<RaidState>();
    if ((rs.left -= dt) > 0.0f) return;
    rs.left = RAID_LOOK_SECONDS;
    // The NPC units carrying Bombs, by faction
    std::map<int, std::vector<ObjectId>> carriers;
    int withBombs = 0;
    for (ObjectId u : w.view<Entity, Inventory, Transform>()) {
        if (w.has<Mob>(u) || w.has<Commandable>(u) || outCold(w, u) || bombsOn(w, u) <= 0) continue;
        ++withBombs;
        const int f = factionOf(w, u);
        if (f == FACTION_PLAYER || !factionRunsItself(f)) continue;
        carriers[f].push_back(u);
    }
    rs.last = std::to_string(withBombs) + " carrying bombs, " + std::to_string(carriers.size()) + " raiding factions";
    std::vector<RaidState::Target> next;
    for (auto& [f, list] : carriers) {
        Vec2 mid{ 0.0f, 0.0f };
        int bombs = 0;
        for (ObjectId u : list) {
            const Transform* tr = w.get<Transform>(u);
            mid.x += tr->x / (float)list.size();
            mid.z += tr->z / (float)list.size();
            bombs += bombsOn(w, u);
        }
        // The piece to break: the one kept from the last look while it stands, else the cheapest in reach
        ObjectId target = NO_OBJECT;
        for (const RaidState::Target& r : rs.raids) {
            if (r.faction == f && raidable(w, r.target) && factionsHostile(w, f, w.get<Owner>(r.target)->faction)) target = r.target;
        }
        int pieces = 0, theirs = 0, near = 0;
        if (target == NO_OBJECT) {
            double best = 1e18;
            for (ObjectId e : w.view<Prop, Owner, Transform>()) {
                if (!raidable(w, e)) continue;
                ++pieces;
                const int owner = w.get<Owner>(e)->faction;
                if (owner == f || !factionsHostile(w, f, owner)) continue;
                ++theirs;
                const Transform* tr = w.get<Transform>(e);
                const float d = std::hypot(tr->x - mid.x, tr->z - mid.z);
                const int need = bombsToBreak(w, e);
                if (d > RAID_REACH || need > RAID_MOST_BOMBS || need > bombs) continue;
                ++near;
                const double score = need * 1000.0 + d;
                if (score < best) {
                    best = score;
                    target = e;
                }
            }
        }
        if (target == NO_OBJECT) {
            rs.last += "; no target (" + std::to_string(pieces) + " pieces, " + std::to_string(theirs) + " hostile, " + std::to_string(near) + " in reach)";
            continue;
        }
        Vec2 spot{ 0.0f, 0.0f };
        if (!bombSpotFor(w, t, target, mid, spot)) {
            rs.last += "; no spot by the target";
            continue;
        }
        rs.last += "; target " + std::to_string(target) + " needs " + std::to_string(bombsToBreak(w, target));
        next.push_back(RaidState::Target{ f, target, spot.x, spot.z });
        // One bomb at a time: none lit by the piece, and nobody of this faction on the way to plant one
        bool busy = false;
        for (ObjectId b : w.view<Fuse, Transform>()) {
            const Transform* bt = w.get<Transform>(b);
            if (std::hypot(bt->x - spot.x, bt->z - spot.z) < 3.0f) busy = true;
        }
        for (ObjectId u : list) busy = busy || w.has<PlantBomb>(u);
        if (busy) continue;
        ObjectId go = NO_OBJECT;
        float nearest = 1e9f;
        for (ObjectId u : list) {
            if (w.has<BombDodge>(u)) continue;
            const Transform* tr = w.get<Transform>(u);
            const float d = std::hypot(tr->x - spot.x, tr->z - spot.z);
            if (d < nearest) {
                nearest = d;
                go = u;
            }
        }
        if (go != NO_OBJECT) orderPlantBomb(w, go, spot.x, spot.z, 0);
    }
    rs.raids = next;
}
