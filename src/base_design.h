#pragma once
#include <cstdint>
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

// Where a base's stone goes first, while there is not enough for every piece (docs/raid-tournament.md): nowhere; the doors, nearest the
// loot first; the outer walls and doors in, layer by layer; the loot's walls and doors out; the Perimeter Gate, then the doors from the
// outside in; the cheapest way in (the way to the loot that takes the fewest Bombs gets stone, then the next cheapest with that counted,
// and so on: each stone raises what the cheapest way costs); every wall and door, from the outside in
enum StonePlan { STONE_NONE = 0, STONE_DOORS, STONE_OUTER, STONE_CORE, STONE_GATE, STONE_PATH, STONE_ALL, STONE_PLANS };
const char* stonePlanWord(int plan);

// A way of defending: a layout and conditional rules for keeping it up (keptBaseSystem)
struct DefenseStrategy {
    std::string name;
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
    // ROOMS: a grid of rooms of 3 by 3, each behind its own door, made from the fields below
    enum Shape { RINGS, HALLS, COURTYARD, COURTYARD_LOW, MAZE, COMPOUND, ROOMS };
    int shape = RINGS;
    bool perimeter = false;   // a ring of Perimeter Walls round the base and its Altar, a Perimeter Gate on the raiders' side
    // ROOMS: roomsX by roomsZ rooms (2 to 6 each way), the way in on the east side's middle, joined by `links`: 0 a maze dug from the way
    // in (`seed` picks it), 1 a hallway along the middle row with a chain of rooms off each side, 2 a comb (a hallway down the east
    // side, a row of rooms off each of its rooms)
    int roomsX = 5, roomsZ = 5, links = 0, seed = 1;
    bool bigRoom = false;     // ROOMS: 2 by 2 rooms as one hall of 7 by 7 by the way in, with a bed for each builder and a torch (no loot)
    int stone = STONE_NONE;   // StonePlan
};
const std::vector<DefenseStrategy>& defenseStrategies();
// A strategy as one line of key=value words (shape=rooms rx=4 rz=5 links=maze ... stone=path name=...), for the raid tournament's pool
// file, and read back (words it does not know are refused: false)
std::string strategyText(const DefenseStrategy& s);
bool parseStrategy(const std::string& text, DefenseStrategy& s);
// A short name made from a strategy's genes (maze4x5H+P/sPath: a 4 by 5 maze with a hall, a Perimeter, stone on the cheapest way)
std::string strategyLabel(const DefenseStrategy& s);
// A strategy of random genes, and a copy of one with one or two genes changed, each named by strategyLabel. `seed` is moved on.
DefenseStrategy randomStrategy(uint32_t& seed);
DefenseStrategy mutateStrategy(const DefenseStrategy& s, uint32_t& seed);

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
    std::vector<int> stoneOrder;    // plan pieces in the order stone goes to them (the strategy's StonePlan); the rest stay wood
    // Every room has a way out (connectRooms): walls made doors so it has, and tiles still shut in after that (none if it worked)
    int doorsAdded = 0, shutIn = 0;
    int built[(int)BuildMaterial::Count] = {};   // the raid town: its buildings of each material (by BuildMaterial)
};

// A sprawling base for raid tests (raid.tunnel), the same for a seed: a main tunnel from its way in (a door at its south end) forks
// into a west and an east arm; 32 rooms line them, each its own size (3 to 7 tiles inside each way), 1 to 4 storeys, reached by a
// door in the tunnel's wall, a corridor or only through the room beside it, many with a door to the next room as well, and each one
// a kind: store, vault (barrels all round, a locked chest, a Trap in the middle), armory, barracks, workshop, hall, pantry
// (stockpiles) or decoy (nothing downstairs, barrels upstairs). Upper storeys mostly hold barrels.
BaseDesign designTunnelBase(unsigned seed);
// A whole town for raid tests (raid.city), the same for a seed, laid out round the land: boulders scattered and heaped over it,
// round clearings cut in them, roads 3 tiles wide winding from clearing to clearing (from the way in at the south edge), and 64
// buildings fitted beside the roads where there is room, each its own footprint from 5 by 5 up to 20 by 20 tiles, most of them L, T, U or cross
// shaped, its door facing the road; the bigger ones split by inner walls with doors; 1-3 storeys; each a kind as in the tunnel base.
// Each is made of its own material (its pieces' PlanPiece::material), by what it is for (townMaterial), from a roll of its own, so
// the layout is the same as it was before buildings had materials.
// `roads` gets the plan's road tiles (not pieces: ground to paint as Road), `boulders` and `trees` the tiles of the Boulders and Trees left standing (scattered, a few in clumps: the land the town is laid round).
BaseDesign designCityBase(unsigned seed, std::vector<std::pair<int, int>>& roads, std::vector<std::pair<int, int>>& boulders,
                          std::vector<std::pair<int, int>>& trees);
// What a raid town building of this purpose (a BuildingPurpose) is made of, for a roll of 0 to 99: vaults mostly Dragon Crystal or
// iron, armories iron or stone, stores and workshops often stone, the rest mostly wood (about half the town wood, a quarter stone,
// one in seven iron, one in twelve Dragon Crystal)
BuildMaterial townMaterial(int purpose, int roll);
// Puts a plan down finished at once, stage by stage (foundation, each floor's pieces, the floor over them): walls, doors, ladders,
// upper floors, Traps and barrels; for test scenes. Each piece made of its own material if it has one, else `material`. The pieces it
// could not place.
int buildPlanNow(World& w, Terrain& t, const BuildPlan& plan, int x, int z, int faction, BuildMaterial material);

// Every room of the plan given a way out from outside (a walk on the ground, through doors, up ladders): a wall between a room that has
// none and one that has becomes a door, till every room has. The doors added; shutIn gets the tiles still shut in (0 if it worked).
int connectPlanRooms(BuildPlan& plan, int& shutIn);
// The plan's upper floor tiles that would fall in once built (collapseCheck's rule): those not within FLOOR_SPAN tiles, across their
// own floor, of a tile with a wall, door, ladder or stairs under it
int planUnheldFloors(const BuildPlan& plan);

// A base of this strategy whose core holds `stores` barrels, with room for `stockpiles` stockpiles on the core's ground floor. Its
// corner is the plan's (0, 0); its first door faces +x (east).
BaseDesign designRaidBase(const DefenseStrategy& s, int stores, int stockpiles);
// The fewest bombs that open a way from outside the plan's box into the core (a tile with a Barrel, a stockpile or a ladder) on the
// ground floor: a shortest path where a door or wall tile costs the bombs it takes, any other tile nothing
int planBombsToCore(const BuildPlan& plan, BuildMaterial material);

// A base goes up from a starter outward (planBuildLayers): first the rooms holding its first BASE_STARTER_BARRELS barrels and its
// stockpiles, closed in by their walls (layer 0), then each room or ring beyond, one wall further out each layer, the Perimeter last.
// A layer is finished before the next is begun, so a big design is a small closed base early and grows to its whole plan.
inline constexpr int BASE_STARTER_BARRELS = 3;
inline constexpr int BASE_PERIMETER_LAYER = 1000;
// Each plan piece's layer: how many walls out from the starter's rooms it stands (a wall or door the shell of the layer inside it)
std::vector<int> planBuildLayers(const BaseDesign& d);
// The wood (and stone, as wood) the starter's pieces take
int starterMaterial(const BaseDesign& d);

// A faction building and keeping up its base: while `building` is on, every BASE_LOOK_SECONDS each piece of the plan that is not
// there (not built yet, or broken) is laid as a blueprint for its builders, by the strategy's rules: the foundation (all at once at
// first), then walls and doors, then each floor up; a piece that stands only on what is not built yet waits for it. Barrels and
// stockpiles are not laid (what they hold is carried in). A piece laid BASE_TRIES times without standing is given up. Not saved.
inline constexpr float BASE_LOOK_SECONDS = 5.0f;
inline constexpr int BASE_RELAY_PER_LOOK = 40;
inline constexpr int BASE_TRIES = 6;
// A stage of the build (pieceRank) stuck this many looks (12 game hours) lets the next stage be laid too
inline constexpr int BASE_STAGE_LOOKS = 72;
inline constexpr int BASE_STONE_PENDING = 4;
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
    int stage = -1, stageLooks = 0;   // the stage being built (pieceRank: layer * 100 + its step in the layer) and for how many looks
    std::vector<int> layer;           // by plan piece: planBuildLayers
    int starterPieces = 0, starterBuilt = 0;
    // Stone, down the design's stoneOrder: a piece laid is laid in stone while the stone in stock pays for it, the earlier in the order
    // first; and while `upgrading` is on (the test: from 6 am to 8 pm, hours clear of raids) a standing wooden piece the stone pays for is
    // rebuilt in stone where it stands (a blueprint till built, at most BASE_STONE_PENDING at once)
    bool upgrading = false;
    int stoneLaid = 0, upgraded = 0;
};
void keptBaseSystem(World& w, Terrain& t, float dt);
