#pragma once
#include <functional>
#include <random>
#include <utility>
#include <vector>
#include "build_plan.h"
#include "props.h"

// Buildings made by rule rather than drawn by hand: the raid town's 64 (designCityBase) and the catalog of building types
// (docs/npc-bases-raid-mode-plan.md, part 2).

// A building's outline in its box: a plain box, an L (a back corner gone), a T (both back corners gone), a U (a courtyard out of the
// back), a cross (all four corners gone), a circle, an oval, or two ovals run together
enum class BuildingShape { Box, L, T, U, Cross, Round, Oval, Twin, Count };
// What is in it. The raid town rolls these eight (its kinds of building, to be raided)
enum class BuildingPurpose { Store, Vault, Armory, Barracks, Workshop, Hall, Pantry, Decoy, Count };

// What designBuilding is told, and what it rolls: each left at -1 (0 for storeys) is rolled as the raid town always has
struct BuildingGenes {
    int shape = -1;     // a BuildingShape; one too small for its box takes a simpler one
    int purpose = -1;   // a BuildingPurpose
    int storeys = 0;    // 1 to 3
};

// What one building made
struct BuildingOut {
    std::function<void(PropKind, int, int, int)> put;   // a piece on a tile (in the tiles map gives), on a level: called as it is designed
    std::vector<PlanPiece> turned;                        // pieces with their own turn (Wall Torches, seats), in the same tiles
    int doors = 0;                                        // doors, inner and outer
    int storeSpots = 0;                                   // barrels
    int storeys = 1;
};

// One building in a w by d box, its front (row 0) on the road. map turns (i, j) of the box into the tiles out.put is given. Its walls,
// doors (the front one first, then more round the walls), inner walls with doors in the bigger ones, 1 to 3 storeys with a ladder up
// through them and a roof, a Wall Torch in every room and by every door out, and what its purpose puts along the walls, seats turned
// to face a table. Draws from rng in the order the raid town always has, so a town seed still makes the same town.
void designBuilding(std::mt19937& rng, int w, int d, const std::function<std::pair<int, int>(int, int)>& map, const BuildingGenes& genes,
                    BuildingOut& out);
