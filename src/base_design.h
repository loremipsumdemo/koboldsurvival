#pragma once
#include <string>
#include "build_plan.h"

// Bases designed against raids with Bombs (docs/raid-defense.md): building plans made in code, not read from MAP/BLUEPRINT.
//  - A core room for what is kept (its barrels laid out with an aisle round them), walled, with RINGS more walls round it.
//  - Corridors of BASE_CORRIDOR tiles between walls, so that a bomb against one wall never reaches the next (a blast reaches 1 tile).
//  - One door in each wall, each on the side opposite the last, so no two doors are in one blast and raiders walk round each corridor.
//  - A Trap on the tile just inside each door.
//  - Walls and doors of one material, picked when it is built.
// The kinds trade safety for use: every wall and door the raiders pass is one the faction's own units pass too.
enum class BaseKind {
    Vault,   // two rings round the core, one door each: the most bombs to the core, the slowest to use (stores, loot)
    Keep,    // the core only, doors on two opposite sides: two ways in for the faction, two weak points (homes, workshops)
    Hall,    // the core only, a door on every side: quick to use, weak against raids (busy places)
};
inline constexpr int BASE_CORRIDOR = 2;

struct BaseDesign {
    BuildPlan plan;
    int rings = 0;          // walls round the core
    int doors = 0;
    int traps = 0;
    int storeSpots = 0;     // barrels in the core
    int bombsToCore = 0;    // the fewest bombs that open a way from outside into the core, in the material given
};

// A base of this kind whose core holds `stores` barrels (a Barrel on each store spot). Its corner is the plan's (0, 0); its first
// door faces +x (east).
BaseDesign designRaidBase(BaseKind kind, int stores, BuildMaterial material);
// The fewest bombs that open a way from outside the plan's box into a core tile (any tile with a Barrel), walls and doors of this
// material: a shortest path where a door or wall tile costs the bombs it takes, any other tile nothing
int planBombsToCore(const BuildPlan& plan, BuildMaterial material);
const char* baseKindName(BaseKind kind);
