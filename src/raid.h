#pragma once
#include "ecs.h"
#include "terrain.h"
#include <string>
#include <vector>

// Raiding with Bombs (bombs.h; docs/bombs-and-raiding.md, stage 2). Every RAID_LOOK_SECONDS, an NPC faction whose units carry Bombs
// picks what to break into: of the finished walls, doors, Gates and Perimeter pieces of the factions hostile to it, within RAID_REACH
// tiles of its carriers, the one that takes the fewest Bombs (its health over BOMB_DAMAGE: a wooden door 4, a wall 8, a Perimeter
// piece ten times that), the nearer first among equals. Its carriers then plant at it one at a time: a spot beside it on the side
// they come from, the nearest carrier sent, the next once the last has gone off; the planters run clear (BombDodge) and come back.
// Once the piece is down the next look picks another. Units of yours never raid by themselves.
inline constexpr float RAID_LOOK_SECONDS = 3.0f;
inline constexpr float RAID_REACH = 80.0f;
inline constexpr int RAID_MOST_BOMBS = 40;   // pieces that take more than this are not worth raiding

// The raid a faction is on: the piece it is breaking and where its bombs go. Not saved (picked again at the next look).
struct RaidState {
    float left = 0.0f;
    struct Target {
        int faction = -1;
        unsigned target = 0;   // ObjectId
        float x = 0.0f, z = 0.0f;
    };
    std::vector<Target> raids;
    std::string last;   // what the last look found, for the Debug Room's tests
};
// Bombs it would take to break this piece now
int bombsToBreak(World& w, ObjectId piece);
void raidSystem(World& w, Terrain& t, float dt);
