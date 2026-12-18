#pragma once
#include <functional>
#include <random>
#include <string>
#include <utility>
#include <vector>
#include "build_plan.h"
#include "props.h"

// Buildings made by rule rather than drawn by hand: the raid town's 64 (designCityBase) and the catalog of building types
// (docs/npc-bases-raid-mode-plan.md, part 2).

// A building's outline in its box: a plain box, an L (a back corner gone), a T (both back corners gone), a U (a courtyard out of the
// back), a cross (all four corners gone), a circle, an oval, or two ovals run together
enum class BuildingShape { Box, L, T, U, Cross, Round, Oval, Twin, Count };
// What is in it. The raid town rolls the first eight (its kinds of building, to be raided); the catalog also has cottages, kitchens and
// guardhouses. Hall is the catalog's Great Hall, Store its Storehouse.
enum class BuildingPurpose { Store, Vault, Armory, Barracks, Workshop, Hall, Pantry, Decoy, Cottage, Kitchen, Guardhouse, Count };

// What designBuilding is told: each left at -1 (0 for storeys) is rolled (the raid town rolls them all, the catalog gives them all)
struct BuildingGenes {
    int shape = -1;     // a BuildingShape; one too small for its box takes a simpler one
    int purpose = -1;   // a BuildingPurpose (rolled: one of the raid town's eight)
    int storeys = 0;    // 1 to 3
};

// What one building made
struct BuildingOut {
    std::function<void(PropKind, int, int, int)> put;   // a piece on a tile (in the tiles map gives), on a level: called as it is designed
    std::vector<PlanPiece> turned;                        // pieces with their own turn (furniture, Wall Torches), in the same tiles
    int doors = 0;                                        // doors, inner and outer
    int storeSpots = 0;                                   // barrels
    int storeys = 1;
    int pillars = 0;                                      // pillars put up to hold the floors
    int unheld = 0;                                       // upper floor tiles no pillar could be put in reach of (none, if it worked)
};

// One building in a w by d box, its front (row 0) on the road: the one way buildings are made, for the raid town and the catalog
// alike. map turns (i, j) of the box into the tiles out.put is given. Its walls; doors (the front one first, then more round the
// walls); inner walls with doors in the bigger ones (but a Great Hall, one room), the same on every storey; 1 to 3 storeys with a
// ladder up through them and a roof; a pillar under an upper floor wherever no wall stands within FLOOR_SPAN of it (collapseCheck); a
// Wall Torch in every room and by every door out; and what its purpose holds, room by room, so each room is what it is for (rooms.h
// names a room by what stands in it: a Stove's room a kitchen, three beds a barracks): along the walls, facing into the room (a work
// spot in front of a bench, prop_use.cpp), tables and their seats in the middle, seats facing their table.
void designBuilding(std::mt19937& rng, int w, int d, const std::function<std::pair<int, int>(int, int)>& map, const BuildingGenes& genes,
                    BuildingOut& out);

// ---- The catalog (docs/npc-bases-raid-mode-plan.md, part 2): the 8 shapes each built for 8 purposes, 64 buildings ----------------
// Each has a fixed size inside its purpose's range, as big as its shape needs (a cross 11x11, a U 13x8, ...), so footprints differ too.
struct CatalogBuilding {
    BuildingShape shape = BuildingShape::Box;
    BuildingPurpose purpose = BuildingPurpose::Cottage;
    int w = 5, d = 5, storeys = 1;
    std::string name;   // "Catalog L Cottage": its plan's name, and its file's in MAP/BLUEPRINT
    std::string shapeName, purposeName;   // "L", "Cottage"
};
// By purpose (Cottage, Barracks, Kitchen, Great Hall, Storehouse, Vault, Workshop, Guardhouse), each in the shapes' order
const std::vector<CatalogBuilding>& buildingCatalog();
// The building as a plan, furnished, the same every time (its own seed); every room given a way out (connectRooms) if it had none
BuildPlan catalogPlan(const CatalogBuilding& b, int* doorsAdded = nullptr, BuildingOut* made = nullptr);
// The catalog set out in rows, a purpose a row and a shape a column, from the corner (x0, z0): each building's corner, in catalog order
std::vector<std::pair<int, int>> catalogLayout(int x0, int z0);
