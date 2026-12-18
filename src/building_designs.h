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
// back), a cross (all four corners gone), a circle, an oval, two ovals run together, or a compound: a few circles and rectangles run
// together, from a pattern (corner towers, round ends, a wing on a rotunda) or as a random cluster, so each one differs
enum class BuildingShape { Box, L, T, U, Cross, Round, Oval, Twin, Compound, Count };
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
    int purpose = -1;                                     // what it was made for (a BuildingPurpose; rolled for the raid town)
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

// ---- The catalog (docs/npc-bases-raid-mode-plan.md, part 2): the 9 shapes each built for 8 purposes, 72 buildings ----------------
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
// A catalog building's plan by its name ("Catalog L Cottage"), made in memory: NPC builders use it when MAP/BLUEPRINT has no file of it
bool catalogPlanNamed(const std::string& name, BuildPlan& out);

// Any building as a plan: designBuilding with all its genes given, from that seed, furnished, every room given a way out. The catalog's
// are made this way, and so are the buildings NPC factions design for themselves when no plan fits their land (npc_builders.h).
BuildPlan designPlan(BuildingPurpose purpose, BuildingShape shape, int w, int d, int storeys, unsigned seed, const std::string& name,
                     int* doorsAdded = nullptr, BuildingOut* made = nullptr);
// A purpose's catalog sizes (tiles each way) and storeys; false for the raid town's own kinds, which the catalog has not
bool purposeSizes(BuildingPurpose p, int& lo, int& hi, int& storeysLo, int& storeysHi);
// "Cottage", "Great Hall", ... ("Armory", "Pantry", "Decoy" for the town's own)
const char* purposeName(BuildingPurpose p);
const char* shapeName(BuildingShape s);
// Whether a w by d box (w the long side) is big enough for the shape, by designBuilding's own limits (a cross 11x11, a U 13x8, ...)
bool shapeFits(BuildingShape s, int w, int d);
// What a plan is for, from what stands in it, as rooms.h names a room: a Trap and stores a Vault; a Forge, a crafting bench or a Research
// Table a Workshop; a Stove a Kitchen; 7 beds or more a Barracks; beds with Weapon Racks or Armor Stands a Guardhouse, without them a
// Cottage; two tables or more with four seats a Great Hall; racks and stands alone an Armory; stores a Storehouse. -1: none of these.
// Any plan, hand-made ones too: NPC builders pick plans by it.
int planPurposeOf(const BuildPlan& plan);
// A building an NPC faction designs for itself is named by its genes, "Custom L Cottage 9x7x2 #1234", so that its plan is made
// again, the same, from the name a save keeps (PlanSite::plan)
std::string customPlanName(BuildingPurpose purpose, BuildingShape shape, int w, int d, int storeys, unsigned seed);
bool customPlanFromName(const std::string& name, BuildPlan& out);
// The catalog set out in rows, a purpose a row and a shape a column, from the corner (x0, z0): each building's corner, in catalog order
std::vector<std::pair<int, int>> catalogLayout(int x0, int z0);
