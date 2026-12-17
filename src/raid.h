#pragma once
#include "ecs.h"
#include "terrain.h"
#include <map>
#include <string>
#include <vector>

// Raiding with Bombs (bombs.h; docs/bombs-and-raiding.md, stage 2). Every RAID_LOOK_SECONDS, an NPC faction whose units carry Bombs
// picks what to break into: of the finished walls, doors, Gates and Perimeter pieces of the factions hostile to it, within RAID_REACH
// tiles of its carriers, the one that takes the fewest Bombs (its health over BOMB_DAMAGE: a wooden door 4, a wall 8, a Perimeter
// piece ten times that), the nearer first among equals. Its carriers then plant at it one at a time: a spot beside it on the side
// they come from, the nearest carrier sent, the next once the last has gone off; the planters run clear (BombDodge) and come back.
// Once the piece is down the next look picks another. Units of yours never raid by themselves.
// With loot in reach (a store of a hostile faction), the piece is the one on the cheapest way to it from the raider nearest it
// (stuckBlocker: by health, so doors first), and the bomb goes on a spot that raider can walk to; once the way is open, every free
// raider goes for a store of its own and carries it off (RaidSteal).
inline constexpr float RAID_LOOK_SECONDS = 3.0f;
inline constexpr float RAID_REACH = 80.0f;
inline constexpr int RAID_MOST_BOMBS = 40;   // pieces that take more than this are not worth raiding (with no loot to reach)
inline constexpr float RAID_STEAL_REACH = 1.7f;

// A unit sent raiding (it raids with or without Bombs on it: once a way is open it goes for the loot). Not saved.
// They go in waves: they gather at their faction's Altar until every one is up, home (within RAID_HOME_REACH) and carrying Bombs, then
// go together; the wave is over when none of them is up with Bombs or on the way to a store, and they gather again.
// One downed leaves its wave (inWave false): up again, it waits at home for the next.
struct RaidUnit {
    bool inWave = false;
};
inline constexpr float RAID_HOME_REACH = 8.0f;
// An order: walk to a store of a hostile faction and carry its loot off (the store goes with it). Not saved.
struct RaidSteal {
    ObjectId store = NO_OBJECT;
    float waited = 0.0f;
    bool sent = false;
};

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
    int stolen = 0;     // stores carried off
    std::map<int, bool> waveOut;   // by faction: its raiders (RaidUnit) are out on a wave, not gathering at home
    int waves = 0;      // waves sent
};
// Bombs it would take to break this piece now
int bombsToBreak(World& w, ObjectId piece);
void raidSystem(World& w, Terrain& t, float dt);
