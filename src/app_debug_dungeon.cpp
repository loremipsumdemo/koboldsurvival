// The Debug Room's Dungeon scene: the dungeon generator's own pieces (makeDungeonPieces in dungeon.cpp) set out side by side, a unit at
// the start of each walk through them. Start sends every unit on its walk, using the game's own orders and way-finding; each that
// gets there within DUNGEON_WALK_SECONDS passes. A piece whose walker never arrives, or walks in circles, is one the generator must
// not make: fix it in dungeon.cpp, so real dungeons get the fix.
#include "app.h"
#include <algorithm>
#include <cmath>
#include "dungeon.h"
#include "bombs.h"
#include "building.h"
#include "inventory.h"
#include "items.h"
#include "systems.h"
#include "systems_internal.h"

namespace {
constexpr double DUNGEON_WALK_SECONDS = 120.0;   // game seconds a walk may take
constexpr float DUNGEON_WALK_THERE = 1.6f;       // tiles from the end that count as there
float flatDistSq(float ax, float az, float bx, float bz) { return (ax - bx) * (ax - bx) + (az - bz) * (az - bz); }
}

void App::buildDungeonPiecesScene(int variant) {
    std::vector<DungeonWalk> walks;
    auto plan = std::make_shared<DungeonPlan>(makeDungeonPieces((DungeonPieceSet)std::clamp(variant, 0, 2), 7001u + (uint32_t)variant, walks));
    terrain.open(dungeonChunkSource(plan));
    renderer.uploadTerrain(terrain);
    terrain.prepareNav();
    debugRoom.zoned = true;   // the next scene opens the flat room again
    placeDungeonThings(*plan, true);   // locked, as in a run: the walkers open them with their keys
    piecesPlan = plan;
    pieceWalkers.clear();
    std::map<long long, int> atSpot;   // several walks from one room start a little apart
    for (const DungeonWalk& w : walks) {
        const long long key = (long long)std::floor(w.fromX) * 100000 + (long long)std::floor(w.fromZ);
        const int k = atSpot[key]++;
        const float x = w.fromX + (float)(k % 3 - 1) * 0.8f, z = w.fromZ + (float)(k / 3) * 0.8f;
        PieceWalker pw;
        pw.unit = spawnUnit(world, terrain, rng, FACTION_PLAYER, x, z);
        pw.walk = w;
        pw.lastX = x;
        pw.lastZ = z;
        if (pw.unit == NO_OBJECT) continue;
        // Enough to get across: a key for every door near its way (any key opens any door), and a run's Bombs besides
        int doors = 0;
        const float x0 = std::min(w.fromX, w.toX) - 24.0f, x1 = std::max(w.fromX, w.toX) + 24.0f;
        const float z0 = std::min(w.fromZ, w.toZ) - 24.0f, z1 = std::max(w.fromZ, w.toZ) + 24.0f;
        for (const DungeonDoor& d : plan->doors) doors += d.x >= x0 && d.x <= x1 && d.z >= z0 && d.z <= z1 ? 1 : 0;
        if (Inventory* inv = world.get<Inventory>(pw.unit)) {
            if (const int key = itemTagged(ITEM_TAG_DUNGEON_KEY); key > 0 && doors > 0) addToInventory(*inv, key, doors + 1);
            if (!bombItems().empty()) addToInventory(*inv, bombItems().front(), DUNGEON_BOMBS);
        }
        pieceWalkers.push_back(pw);
    }
    rebuildBlocking(world, terrain);
    const float mid = (float)DUNGEON_PIECES_SIZE * 0.5f;
    debugRoom.spots.push_back(DebugRoom::Spot{ "all", mid, mid, 260.0f });
    for (size_t i = 0; i < pieceWalkers.size() && debugRoom.spots.size() < 12; i += std::max<size_t>(1, pieceWalkers.size() / 10)) {
        const DungeonWalk& w = pieceWalkers[i].walk;
        debugRoom.spots.push_back(DebugRoom::Spot{ w.what, (w.fromX + w.toX) * 0.5f, (w.fromZ + w.toZ) * 0.5f, 30.0f });
    }
}

void App::startPieceWalks() {
    for (PieceWalker& pw : pieceWalkers) {
        if (!world.has<Entity>(pw.unit)) continue;
        issueMoveOrder(world, terrain, { pw.unit }, Vec2{ pw.walk.toX, pw.walk.toZ });
    }
}

// Each step: who has got there, how near each has come, how far each has gone; one that stopped short is sent again
void App::pieceWalksStep() {
    const double now = debugRoom.liveSeconds;
    static double before = 0.0;   // game seconds since the last step (the room may step several times a frame, or not at all)
    const float dt = (float)std::clamp(now - before, 0.0, 1.0);
    before = now;
    std::vector<ObjectId> walking;
    for (const PieceWalker& pw : pieceWalkers) {
        if (pw.arrived < 0.0) walking.push_back(pw.unit);
    }
    keysOpenDoors(walking);   // a locked door on the way opens with a key, as in a run
    for (PieceWalker& pw : pieceWalkers) {
        if (pw.arrived >= 0.0) continue;
        const Transform* t = world.get<Transform>(pw.unit);
        if (!t) continue;
        pw.travelled += std::sqrt(flatDistSq(t->x, t->z, pw.lastX, pw.lastZ));
        pw.lastX = t->x;
        pw.lastZ = t->z;
        const float left = std::sqrt(flatDistSq(t->x, t->z, pw.walk.toX, pw.walk.toZ));
        if (left < pw.best - 0.5f) {
            pw.best = left;
            pw.bestAt = now;
        }
        const DungeonStuckKind sk = pw.stuck.step(t->x, t->z, pw.walk.toX, pw.walk.toZ, dt);
        if (sk != DungeonStuckKind::None && piecesPlan) {
            pw.stuckSeen = true;
            pw.stuckText = noticeStuck(*piecesPlan, pw.unit, Vec2{ pw.walk.toX, pw.walk.toZ }, "piece " + std::to_string(pw.walk.piece) + " " + pw.walk.what, sk, pw.stuck);
        }
        if (left <= DUNGEON_WALK_THERE) {
            pw.arrived = now;
            systems_detail::clearOrders(world, pw.unit);
            continue;
        }
        // Standing with no order and not there: sent again, as a player would click again
        if (!world.has<SoloMove>(pw.unit) && now - pw.bestAt > 3.0) {
            issueMoveOrder(world, terrain, { pw.unit }, Vec2{ pw.walk.toX, pw.walk.toZ });
            pw.bestAt = now;
        }
    }
}

std::string App::dungeonWalksReport(bool all) {
    if (pieceWalkers.empty()) return "no walks: open the Dungeon scene first (room dungeon pairs|crossings|special)";
    int there = 0, going = 0, failed = 0, stuck = 0;
    for (const PieceWalker& pw : pieceWalkers) stuck += pw.stuckSeen ? 1 : 0;
    std::string lines;
    const double now = debugRoom.liveSeconds;
    for (const PieceWalker& pw : pieceWalkers) {
        const Transform* t = world.get<Transform>(pw.unit);
        const float straight = std::sqrt(flatDistSq(pw.walk.fromX, pw.walk.fromZ, pw.walk.toX, pw.walk.toZ));
        const bool late = pw.arrived < 0.0 && now >= DUNGEON_WALK_SECONDS;
        if (pw.arrived >= 0.0) ++there;
        else if (late) ++failed;
        else ++going;
        const bool circles = pw.travelled > straight * 4.0f + 40.0f;
        if (!all && !late && !pw.stuckSeen && !(circles && pw.arrived < 0.0)) continue;
        char b[400];
        std::snprintf(b, sizeof b, "\n  piece %d %s: %s, from (%.0f, %.0f) to (%.0f, %.0f), now at (%.1f, %.1f), nearest %.1f (%.0f s ago), walked %.0f of %.0f straight%s",
                      pw.walk.piece, pw.walk.what.c_str(), pw.arrived >= 0.0 ? "THERE" : late ? "FAILED" : "going", pw.walk.fromX, pw.walk.fromZ,
                      pw.walk.toX, pw.walk.toZ, t ? t->x : -1.0f, t ? t->z : -1.0f, pw.best, now - pw.bestAt, pw.travelled, straight,
                      circles ? ", IN CIRCLES" : "");
        if (lines.size() < 6000) lines += b;
        if (pw.stuckSeen && lines.size() < 6000) lines += "\n    " + pw.stuckText;
    }
    char head[200];
    std::snprintf(head, sizeof head, "%d walks at %.0f s: %d there, %d still going, %d failed, %d stuck on the way (limit %.0f s)", (int)pieceWalkers.size(), now, there, going,
                  failed, stuck, DUNGEON_WALK_SECONDS);
    return head + lines;
}
