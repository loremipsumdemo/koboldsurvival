#pragma once
#include <map>
#include <set>
#include <utility>
#include <vector>
#include "base_design.h"
#include "ecs.h"
#include "rng.h"
#include "terrain.h"

// Raid Mode (docs/npc-bases-raid-mode-plan.md, part 4): the raid tests' town (raid.city), raided by hand against the clock.
//  - The town: designCityBase(seed) on ground of its own, RAID_TOWN_WORLD tiles each way, its roads painted and its Boulders and Trees
//    standing, built finished, each building of its own material (wood, stone, iron or Dragon Crystal, by what it is for:
//    townMaterial); every barrel holds RAID_TOWN_BARREL_INGOTS iron ingots for each time its building is tougher than wood (4, 8, 10,
//    12: what takes more bombs pays more) and every stockpile is full. The same seed always makes the same town, so scores compare.
//    The raid test lays the same town with raidTownLayout and placeRaidTown.
//  - Your raiders start at home, RAID_HOME_SOUTH tiles south of the town's way in: RAID_MODE_BOMBERS bombers with RAID_MODE_BOMBS
//    Bombs each and RAID_MODE_HAULERS haulers, each beside a Wagon; a barrel at home holds RAID_MODE_SPARE_BOMBS more, and the Raider
//    Barrel stands beside it. Locks are not picked in a raid (NoLockpicking): the way in is blown open, or broken.
//  - Loot is what is taken from the town (items marked stolen from it, items.h). Loot put in the Raider Barrel is scored at once, by
//    each item's value (valueOf: what traders pay), and taken out, so the barrel never fills; anything else put in it stays there.
//    Loot anywhere else counts nothing.
//  - The raid lasts its game hours, from an hour before dark, on the game clock (pausing or speeding up changes nothing about what
//    fits in it). When they are up the raid is over: the score is final and the world stops.
//  - Defenders: Empty (nobody home), Watch (RAID_TOWN_GUARDS guards at posts along the roads, who fight what comes near them) or Town
//    awake (the guards, and a citizen in each of up to RAID_TOWN_CITIZENS buildings; once a Bomb goes off in the town the whole town
//    is their village for the alarm (alarm.h): the guards come for you wherever you are in it and the citizens hide). The town's
//    units never sleep or go hungry during a raid.
inline constexpr int RAID_TOWN_WORLD = 512;           // the town's ground, tiles each way
inline constexpr int RAID_TOWN_Z = 40;                // the plan's north edge (it is set in the middle east to west)
inline constexpr int RAID_TOWN_BARREL_INGOTS = 4;     // each barrel of the town: iron ingots (in a wooden building; times its toughness)
inline constexpr float RAID_HOME_SOUTH = 30.0f;       // the raiders' home: this far south of the town's way in
inline constexpr unsigned RAID_TOWN_TEST_SEED = 7;    // the town of the raid test (raid.city)
inline constexpr int RAID_MODE_BOMBERS = 4, RAID_MODE_HAULERS = 4;
inline constexpr int RAID_MODE_BOMBS = 8;             // each bomber's Bombs...
inline constexpr int RAID_MODE_BIG_BOMBS = 4;         // ...and Mega Bombs, and Omega Bombs
inline constexpr int RAID_MODE_SPARE_BOMBS = 32;      // in the barrel at home: Bombs...
inline constexpr int RAID_MODE_SPARE_BIG_BOMBS = 8;   // ...and Mega Bombs, and Omega Bombs
inline constexpr int RAID_TOWN_GUARDS = 12;
inline constexpr float RAID_GUARD_SPACING = 28.0f;    // guard posts at least this far apart...
inline constexpr float RAID_GUARD_FROM_HOME = 30.0f;  // ...and this far from the way in
inline constexpr int RAID_TOWN_CITIZENS = 24;
inline constexpr int RAID_MODE_HOURS[3] = { 12, 24, 48 };
inline constexpr double RAID_START_HOUR = 17.0;       // an hour before dark (calendar.h NIGHT_START_HOUR)

enum class RaidDefenders { Empty, Watch, Awake };

// Where the town goes and what its ground is, for a seed
struct RaidTownLayout {
    unsigned seed = 0;
    BaseDesign design;
    std::vector<std::pair<int, int>> roads, boulders, trees;   // in the plan's tiles (designCityBase)
    int x = 0, z = 0;                 // the plan's corner on the ground
    std::vector<uint8_t> ground;      // for zonedFlatSource(RAID_TOWN_WORLD, ground): 1 ground, 2 road, 3 a boulder's rock
    float inX = 0.0f, inZ = 0.0f;     // the way in: the road tile furthest south
    float homeX = 0.0f, homeZ = 0.0f; // the raiders' home
};
RaidTownLayout raidTownLayout(unsigned seed);

// What a base's stores hold once stocked
struct RaidTownStock {
    int barrels = 0, stock = 0, piles = 0, missed = 0;   // missed: the plan's pieces that could not be put down
};
// Every barrel of the faction gets barrelIngots iron ingots times its building's toughness (materialToughness; none: left empty) and
// every Wood and Stone stockpile a full load
RaidTownStock stockRaidBase(World& w, int faction, int barrelIngots);
// Puts the town down on its ground (the terrain opened from layout.ground first): its Trees and Boulders, the town finished for the
// faction (each building of its own material), and its stores stocked
RaidTownStock placeRaidTown(World& w, Terrain& t, const RaidTownLayout& layout, int faction);

// A world resource: the raid under way, if any. Not saved (a raid is never saved).
struct RaidModeState {
    bool on = false;
    bool over = false;                // time is up: the score is final
    unsigned seed = 0;
    RaidDefenders defenders = RaidDefenders::Watch;
    int hours = 12;
    int town = -1;                    // the town's faction
    double endClock = 0.0;            // the game clock (WorldClock seconds) at which it is over
    ObjectId barrel = NO_OBJECT;      // the Raider Barrel
    ObjectId bombBarrel = NO_OBJECT;  // the barrel of spare Bombs at home
    float x0 = 0.0f, z0 = 0.0f, x1 = 0.0f, z1 = 0.0f;   // the town's box
    long long score = 0;
    std::map<int, int> taken;         // scored, by item (without its stolen mark)
    int bombsStart = 0;
    std::set<ObjectId> raidersDowned, defendersDowned;   // units of each side that were down (out cold or dead) at any time
};

// Sets a raid out on a town already put down (placeRaidTown) for the faction `town`: everyone at war, your raiders, their Wagons and
// the two barrels at home, the defenders, and the clock (now is the game clock, the raid's start)
void startRaid(World& w, Terrain& t, Rng& rng, const RaidTownLayout& layout, int town, RaidDefenders defenders, int hours, double now);
// Each step of a raid: the Raider Barrel's loot scored and taken out, who is down counted, the town's units kept awake and fed, the town
// alarmed by a Bomb (Town awake), and the end
void raidModeSystem(World& w, double clock);
// The Bombs yours still have: carried, and in your stores (the barrel at home, a Wagon)
int raidBombsLeft(World& w);
