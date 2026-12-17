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
#include "game_log.h"
#include "language.h"
#include "sounds.h"
#include "claims.h"
#include "combat.h"
#include "trap.h"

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

// Where a bomb for this piece goes: a free spot beside one of its tiles (on the ground or a building's floor) that the raider can
// walk to from where it is, the nearest to it
bool bombSpotFor(World& w, const Terrain& t, ObjectId piece, Vec2 from, Vec2& out) {
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    pieceTiles(w, piece, x0, z0, x1, z1);
    std::vector<std::pair<float, Vec2>> spots;
    for (int z = z0 - 1; z <= z1 + 1; ++z) {
        for (int x = x0 - 1; x <= x1 + 1; ++x) {
            const bool inX = x >= x0 && x <= x1, inZ = z >= z0 && z <= z1;
            if (inX == inZ) continue;   // beside a side: not inside it, not at a corner
            const float cx = (float)x + 0.5f, cz = (float)z + 0.5f;
            if (!bombSpotOk(w, t, cx, cz, 0)) continue;
            spots.push_back({ std::hypot(cx - from.x, cz - from.z), Vec2{ cx, cz } });
        }
    }
    std::sort(spots.begin(), spots.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [d, s] : spots) {
        if (!stuckReachable(w, t, from, s)) continue;
        out = s;
        return true;
    }
    return false;
}

// A store of a faction hostile to f, with loot in it, nearest to `from` within RAID_REACH and not in `taken`
ObjectId lootNear(World& w, int f, Vec2 from, const std::vector<ObjectId>& taken) {
    ObjectId best = NO_OBJECT;
    float bestD = RAID_REACH;
    for (ObjectId e : w.view<Prop, Owner, Transform>()) {
        if (!hasStorage(propInfo(w.get<Prop>(e)->kind)) || w.has<Blueprint>(e)) continue;
        if (std::find(taken.begin(), taken.end(), e) != taken.end()) continue;
        const int owner = w.get<Owner>(e)->faction;
        if (owner == f || !factionsHostile(w, f, owner)) continue;
        const Transform* tr = w.get<Transform>(e);
        const float d = std::hypot(tr->x - from.x, tr->z - from.z);
        if (d < bestD) {
            bestD = d;
            best = e;
        }
    }
    return best;
}

// An open tile beside a store, the nearest to `from`
Vec2 besideStore(World& w, const Terrain& t, ObjectId store, Vec2 from) {
    const Transform* tr = w.get<Transform>(store);
    Vec2 best{ tr->x, tr->z };
    float bestD = 1e9f;
    const int sx = tileOf(tr->x), sz = tileOf(tr->z);
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dz == 0) continue;
            const float cx = (float)(sx + dx) + 0.5f, cz = (float)(sz + dz) + 0.5f;
            if (!t.isFree(cx, cz)) continue;
            const float d = std::hypot(cx - from.x, cz - from.z);
            if (d < bestD) {
                bestD = d;
                best = Vec2{ cx, cz };
            }
        }
    }
    return best;
}

void stealFrom(World& w, ObjectId u, ObjectId store) {
    w.resource<RaidState>().stolen += 1;
    queueLog(w, langf("MISC_RAID_STOLEN", { nameOf(w, u) }), LogKind::Seen, LogWho(!w.has<Commandable>(u), u));
    queueSoundFrom(w, Sfx::PutDown, store);
    releasePropLinks(w, store);
    w.destroy(store);
}
}

void raidSystem(World& w, Terrain& t, float dt) {
    RaidState& rs = w.resource<RaidState>();
    // Raiders on their way to a store: there, they carry its loot off
    for (ObjectId u : w.view<RaidSteal, Transform>()) {
        RaidSteal& o = *w.get<RaidSteal>(u);
        const Transform* st = w.get<Transform>(o.store);
        if (!st || outCold(w, u) || w.has<TrapHeld>(u)) {
            w.remove<RaidSteal>(u);
            continue;
        }
        const Transform* ut = w.get<Transform>(u);
        if (std::hypot(ut->x - st->x, ut->z - st->z) <= RAID_STEAL_REACH) {
            w.remove<SoloMove>(u);
            stealFrom(w, u, o.store);
            w.remove<RaidSteal>(u);
            continue;
        }
        if (walkingNow(w, u)) continue;
        if (o.sent && (o.waited += dt) > BOMB_GIVE_UP_SECONDS) {
            w.remove<RaidSteal>(u);
            continue;
        }
        walkSoloTo(w, t, u, besideStore(w, t, o.store, Vec2{ ut->x, ut->z }), 0);
        o.sent = true;
    }
    if ((rs.left -= dt) > 0.0f) return;
    rs.left = RAID_LOOK_SECONDS;
    // The raiders: NPC units carrying Bombs, and those sent raiding (RaidUnit), by faction
    std::map<int, std::vector<ObjectId>> raiders;
    for (ObjectId u : w.view<Entity, Inventory, Transform>()) {
        if (w.has<Mob>(u) || w.has<Commandable>(u) || outCold(w, u)) continue;
        if (bombsOn(w, u) <= 0 && !w.has<RaidUnit>(u)) continue;
        const int f = factionOf(w, u);
        if (f == FACTION_PLAYER || !factionRunsItself(f)) continue;
        raiders[f].push_back(u);
    }
    rs.last.clear();
    std::vector<RaidState::Target> next;
    // Waves: a faction with RaidUnits keeps them home until all are ready, then sends them all
    for (auto& [f, list] : raiders) {
        std::vector<ObjectId> all;
        for (ObjectId u : w.view<RaidUnit, Entity>()) {
            if (factionOf(w, u) == f) all.push_back(u);
        }
        if (all.empty()) continue;
        Vec2 home{ 0.0f, 0.0f };
        bool hasHome = false;
        for (const Claim& c : cachedClaims(w)) {
            if (c.owner == f && !hasHome) {
                home = Vec2{ c.x, c.z };
                hasHome = true;
            }
        }
        bool& out = rs.waveOut[f];
        for (ObjectId u : all) {
            if (outCold(w, u)) w.get<RaidUnit>(u)->inWave = false;
        }
        if (out) {
            bool going = false;
            for (ObjectId u : all) {
                going = going || (w.get<RaidUnit>(u)->inWave && !outCold(w, u) && (bombsOn(w, u) > 0 || w.has<RaidSteal>(u)));
            }
            if (!going) out = false;
            // Those not in this wave (back from being downed) wait at home; the rest raid
            list.erase(std::remove_if(list.begin(), list.end(), [&](ObjectId u) { return !w.get<RaidUnit>(u)->inWave; }), list.end());
        }
        if (!out) {
            int ready = 0;
            for (ObjectId u : all) {
                const Transform* tr = w.get<Transform>(u);
                const bool atHome = !hasHome || std::hypot(tr->x - home.x, tr->z - home.z) <= RAID_HOME_REACH;
                if (!outCold(w, u) && atHome && bombsOn(w, u) > 0) ++ready;
                if (!outCold(w, u) && !atHome && hasHome && !walkingNow(w, u) && !w.has<RaidSteal>(u) && !w.has<PlantBomb>(u) &&
                    !w.has<TrapHeld>(u) && !w.has<BombDodge>(u)) {
                    walkSoloTo(w, t, u, home, 0);
                }
            }
            if (ready == (int)all.size()) {
                out = true;
                ++rs.waves;
                for (ObjectId u : all) w.get<RaidUnit>(u)->inWave = true;
            } else {
                rs.last += "faction " + std::to_string(f) + ": gathering " + std::to_string(ready) + " of " + std::to_string(all.size()) + "; ";
                list.clear();
            }
        }
    }
    for (auto& [f, list] : raiders) {
        if (list.empty()) continue;
        auto free = [&](ObjectId u) {
            return !w.has<PlantBomb>(u) && !w.has<RaidSteal>(u) && !w.has<BombDodge>(u) && !w.has<TrapHeld>(u);
        };
        int bombs = 0;
        Vec2 mid{ 0.0f, 0.0f };
        for (ObjectId u : list) {
            const Transform* tr = w.get<Transform>(u);
            mid.x += tr->x / (float)list.size();
            mid.z += tr->z / (float)list.size();
            bombs += bombsOn(w, u);
        }
        // The loot nearest them, and the raider nearest it; the piece on the cheapest way there from that raider
        ObjectId target = NO_OBJECT;
        Vec2 from = mid;
        const ObjectId loot = lootNear(w, f, mid, {});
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
            target = stuckBlocker(w, t, from, Vec2{ lt->x, lt->z });
            if (target == NO_OBJECT) {
                // The way is open: every free raider to a store of its own
                std::vector<ObjectId> taken;
                for (ObjectId u : w.view<RaidSteal>()) taken.push_back(w.get<RaidSteal>(u)->store);
                int sent = 0;
                for (ObjectId u : list) {
                    if (!free(u)) continue;
                    const Transform* tr = w.get<Transform>(u);
                    const ObjectId s = lootNear(w, f, Vec2{ tr->x, tr->z }, taken);
                    if (s == NO_OBJECT) break;
                    clearOrders(w, u);
                    w.add(u, RaidSteal{ s, 0.0f, false });
                    taken.push_back(s);
                    ++sent;
                }
                rs.last += "faction " + std::to_string(f) + ": way open, " + std::to_string(sent) + " sent to steal; ";
                continue;
            }
            if (!raidable(w, target)) target = NO_OBJECT;
        }
        if (target == NO_OBJECT) {
            // No loot in reach (or what blocks it cannot be bombed): the cheapest hostile piece near them
            double best = 1e18;
            for (ObjectId e : w.view<Prop, Owner, Transform>()) {
                if (!raidable(w, e)) continue;
                const int owner = w.get<Owner>(e)->faction;
                if (owner == f || !factionsHostile(w, f, owner)) continue;
                const Transform* tr = w.get<Transform>(e);
                const float d = std::hypot(tr->x - mid.x, tr->z - mid.z);
                const int need = bombsToBreak(w, e);
                if (d > RAID_REACH || need > RAID_MOST_BOMBS || need > bombs) continue;
                const double score = need * 1000.0 + d;
                if (score < best) {
                    best = score;
                    target = e;
                }
            }
        }
        if (target == NO_OBJECT || bombs <= 0) {
            rs.last += "faction " + std::to_string(f) + ": nothing to bomb" + (bombs <= 0 ? " (no bombs)" : "") + "; ";
            continue;
        }
        Vec2 spot{ 0.0f, 0.0f };
        if (!bombSpotFor(w, t, target, from, spot)) {
            rs.last += "faction " + std::to_string(f) + ": no spot by piece " + std::to_string(target) + "; ";
            continue;
        }
        rs.last += "faction " + std::to_string(f) + ": bombing piece " + std::to_string(target) + " (" + std::to_string(bombsToBreak(w, target)) +
                   " to break); ";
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
            if (!free(u) || bombsOn(w, u) <= 0) continue;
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