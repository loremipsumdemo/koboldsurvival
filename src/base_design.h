#pragma once
#include <string>
#include <vector>
#include "build_plan.h"
#include "ecs.h"
#include "terrain.h"

// Bases designed against raids with Bombs (docs/raid-defense.md): building plans made in code, not read from MAP/BLUEPRINT.
//  - A core room for what is kept, walled, with `rings` more walls round it, BASE_CORRIDOR tiles apart, so that a bomb against one
//    wall never reaches the next (a blast reaches 1 tile).
//  - Doors: one in each wall, each on the side opposite the last (no two in one blast, and raiders walk round each corridor); or two
//    opposite each other, or one on every side (quicker for the faction, more weak points).
//  - The loot (barrels) on the core's ground floor, or up on its upper floors (vertical: a ladder from the ground floor, the core's
//    walls standing on every floor), which keeps the base's footprint small inside its Altar's claim and puts the loot out of reach
//    of a bomb on the ground (a blast reaches one floor up and down).
//  - The faction's building stock in stockpiles on the core's ground floor: what it rebuilds with is kept behind its walls too.
//  - A Trap on the tile just inside each door.
// The kinds trade safety for use: every wall and door the raiders pass is one the faction's own units pass too.
inline constexpr int BASE_CORRIDOR = 2;
inline constexpr int BASE_MAX_INSIDE = 8;   // the most tiles across a core with upper floors (FLOOR_SPAN each way from its walls)

// A way of defending: a layout and conditional rules for keeping it up (keptBaseSystem)
struct DefenseStrategy {
    const char* name = "";
    int rings = 1;               // walls round the core
    int doors = 1;               // doors in each wall: 1 (offset round the rings), 2 (opposite sides) or 4 (every side)
    int lootFloors = 1;          // floors the loot is spread over
    int lootFrom = 0;            // the lowest of them (0 the ground floor)
    BuildMaterial material = BuildMaterial::Wood;
    bool traps = true;
    // Rules, looked at while the faction may build:
    bool hardenBreaches = false;   // a piece found broken is rebuilt one material tougher (wood, stone, iron), while its stock lasts
    bool doorsFirst = true;        // broken doors are rebuilt before broken walls
    bool trapBreaches = false;     // a wall or door found broken gets a Trap on the tile inside it, once
    // The shape: RINGS (walls round a core, the fields above), or one of small rooms each behind its own door (base_design.cpp;
    // rings, doors and loot floors then unused)
    // COMPOUND: rooms with their uses (a great hall, kitchen, forge, barracks, bedrooms, a bath, storerooms) round a courtyard that the
    // Altar stands in, a gatehouse the way in (base_design.cpp)
    enum Shape { RINGS, HALLS, COURTYARD, COURTYARD_LOW, MAZE, COMPOUND };
    int shape = RINGS;
    bool perimeter = false;   // a ring of Perimeter Walls round the base and its Altar, a Perimeter Gate on the raiders' side
};
const std::vector<DefenseStrategy>& defenseStrategies();

struct BaseDesign {
    BuildPlan plan;
    DefenseStrategy strategy;
    int doors = 0;
    int traps = 0;
    int storeSpots = 0;     // barrels
    int stockSpots = 0;     // stockpiles
    int floors = 1;
    int bombsToCore = 0;    // the fewest bombs that open a way from outside into the core's ground floor, in its material
    int startX = -1, startZ = -1;   // where a base grown from nothing starts (a 3 by 3 foundation's corner, in the plan); -1: the middle
    int altarX = -1, altarZ = -1;   // the Altar's tile in the plan, when the base is built round it; -1: the Altar stands west of it
};

// A base of this strategy whose core holds `stores` barrels, with room for `stockpiles` stockpiles on the core's ground floor. Its
// corner is the plan's (0, 0); its first door faces +x (east).
BaseDesign designRaidBase(const DefenseStrategy& s, int stores, int stockpiles);
// The fewest bombs that open a way from outside the plan's box into the core (a tile with a Barrel, a stockpile or a ladder) on the
// ground floor: a shortest path where a door or wall tile costs the bombs it takes, any other tile nothing
int planBombsToCore(const BuildPlan& plan, BuildMaterial material);

// A faction building and keeping up its base: while `building` is on, every BASE_LOOK_SECONDS each piece of the plan that is not
// there (not built yet, or broken) is laid as a blueprint for its builders, by the strategy's rules: the foundation (all at once at
// first), then walls and doors, then each floor up; a piece that stands only on what is not built yet waits for it. Barrels and
// stockpiles are not laid (what they hold is carried in). A piece laid BASE_TRIES times without standing is given up. Not saved.
inline constexpr float BASE_LOOK_SECONDS = 5.0f;
inline constexpr int BASE_RELAY_PER_LOOK = 40;
inline constexpr int BASE_TRIES = 6;
// A stage of the build (pieceRank) stuck this many looks (12 game hours) lets the next stage be laid too
inline constexpr int BASE_STAGE_LOOKS = 72;
struct KeptBase {
    BaseDesign design;
    int x = 0, z = 0;
    int faction = -1;
    bool building = true;
    float look = 0.0f;
    std::vector<BuildMaterial> material;   // by plan piece: what it is built of now (hardened ones tougher)
    std::vector<bool> trapped;              // by plan piece: a Trap was put inside it after it broke
    std::vector<bool> stood;                // by plan piece: it has stood (only what stood is laid again)
    std::vector<int> tries;                 // by plan piece: laid again and gone again since it last stood (given up past BASE_TRIES)
    int relaid = 0, hardened = 0, trapsAdded = 0, missingNow = 0, builtNow = 0, keptPieces = 0;
    // Each storey's pieces at the last look: built/blueprint/missing/given up (and the foundation's), for test reports
    std::string status;
    int stage = -1, stageLooks = 0;   // the stage being built (pieceRank) and for how many looks
};
void keptBaseSystem(World& w, Terrain& t, float dt);
