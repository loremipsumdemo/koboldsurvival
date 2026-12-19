#pragma once
// Land work: the Tool Workbench's tools, and what they let units do to the land (docs/tools-and-moving-nodes-plan.md).
// - Tools are items tagged shovel, pickaxe or hatchet in itemdb.txt (stone_tool for the slower stone ones). One counts anywhere in a
//   unit's pack or gear, so a fighter keeps their weapon; the Axe is tagged hatchet too. Carried, a Pickaxe makes Mining and a
//   Hatchet Woodcutting IRON_TOOL_SPEED times as fast (a stone one STONE_TOOL_SPEED), and a Shovel clearing a Stump. Harvesting
//   still needs no tool: only the jobs below do.
// - Jobs on a prop (LandJob), each worked as harvesting is (a Use order, then Working at its work spot), the prop carrying a
//   LandJobMark while it is meant: Dig Up a Stump with a Shovel (it is cleared and the digger gets a Sapling); Load a movable prop
//   (props.txt flag movable: a Boulder, Ore, a Dragon Crystal, the spent ones) with a Pickaxe into the empty Wheelbarrow or Wagon
//   the unit holds; Feed Stone to a spent prop (flag regrows); Dig a Road Mark with a Shovel. Felling a tree on your order is
//   felling.h's FellMark, with a Hatchet.
// - A vehicle's load (VehicleCargo): a Wheelbarrow holds one, a Wagon two. While loaded it takes no items, and it slows whoever
//   moves it to PULLED_SPEED (wheelbarrow.h). Unload puts each one down beside it, as it was (taken count, regrowth).
// - A prop with runs_out gives that many items (NodeTaken counts them) and turns into its spent prop; fed its Stone, a spent prop
//   grows back (Regrow) after its hours: Ore in two days, a Dragon Crystal in four.
// - A Sapling item is planted (PlantOrder: the unit walks to the tile and plants it) as a Sapling prop, which grows into a Tree a
//   day later (its regrows flag, with no Stone).
// - Roads: a Road Mark (the Build tab's Road, dragged out as a foundation is) is dug by a unit with a Shovel; the tile's ground
//   becomes Biome::Road (Terrain's tile edits, kept in DugRoads and saved) and the mark goes. Walking on a dug road is ROAD_SPEED
//   times as fast.
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "ecs.h"
#include "factions.h"
#include "props.h"
#include "stats.h"
#include "terrain.h"

enum class ToolKind { Shovel, Pickaxe, Hatchet };
inline constexpr float IRON_TOOL_SPEED = 1.5f;
// A Fell order or a Load done with no Hatchet or Pickaxe: still done, so nothing is locked behind a tool, but at this pace
inline constexpr float NO_TOOL_SPEED = 0.25f;
inline constexpr float STONE_TOOL_SPEED = 1.25f;
inline constexpr float ROAD_SPEED = 1.25f;

enum class LandJob { DigUp, Load, FeedStone, DigRoad, DigMound };
// Game hours of one worker's work at skill 1 (Strength, but Mining for Load)
inline constexpr double DIG_UP_HOURS = 0.5;
inline constexpr double LOAD_HOURS = 0.5;
inline constexpr double FEED_HOURS = 0.25;
inline constexpr double DIG_ROAD_HOURS = 0.2;
inline constexpr float LAND_JOB_XP = 10.0f;

// On a prop: the job a unit was sent to do there, by a faction (not saved: an order in hand is lost with a save, as felling's is)
struct LandJobMark {
    LandJob job = LandJob::DigUp;
    int faction = 0;
};
// On a prop with runs_out: how many items it has given (saved)
struct NodeTaken {
    int count = 0;
};
// On a prop with regrows, fed (or a Sapling, planted): the game seconds left until it grows back, counted down as the game clock
// runs (saved). In a vehicle it waits.
struct Regrow {
    double left = 0.0;
};
// A prop loaded into a vehicle: its kind, and its NodeTaken and Regrow as they were (regrowLeft: game seconds, below 0 for none)
struct CargoNode {
    PropKind kind{};
    int taken = 0;
    double regrowLeft = -1.0;
};
// On a Wheelbarrow or Wagon: what is loaded into it (saved)
struct VehicleCargo {
    std::vector<CargoNode> nodes;
};
// An order of yours: walk to this tile and plant a Sapling there
struct PlantOrder {
    float x = 0.0f, z = 0.0f;
    float waited = 0.0f;
    bool sent = false;
    int item = 0;   // what is set down: an item with sets_down in itemdb.txt (0: a Sapling)
};
// World resource: a road digger's next mark, ordered by landWorkSystem (which has the Terrain to send it there)
struct RoadsNext {
    std::vector<std::pair<ObjectId, ObjectId>> orders;   // unit, Road Mark
    std::vector<ObjectId> planters;                        // units that dug up a Sapling to plant at their ReplantAt
};
// On a unit sent to dig up a Stump for its faction's replanting: where it plants the Sapling after (not saved)
struct ReplantAt {
    float x = 0.0f, z = 0.0f;
};
// World resource: the tiles dug into roads in play, by Terrain::cornerKey (saved)
struct DugRoads {
    std::set<long long> tiles;
};
// World resource: road tiles finished this step, for landWorkSystem to turn into Road (the work system has no Terrain)
struct RoadsToLay {
    std::vector<std::pair<int, int>> tiles;
};

// The speed the best tool of this kind the unit carries gives (IRON_TOOL_SPEED or STONE_TOOL_SPEED); 0 for none
float toolSpeed(World& w, ObjectId u, ToolKind kind);
inline bool hasTool(World& w, ObjectId u, ToolKind kind) { return toolSpeed(w, u, kind) > 0.0f; }
// What one item gives as a tool of this kind (0 if it is none); the Stone item fed to spent nodes
float toolSpeedOfItem(int item, ToolKind kind);
int landStoneItem();
// What a worker's tools do to working a prop: Mining with a Pickaxe, Woodcutting with a Hatchet, clearing a Stump with a Shovel; else 1
float toolWorkFactor(World& w, ObjectId u, PropKind kind, StatId stat);
// The pace of a job that wants this tool: the tool's speed, or NO_TOOL_SPEED without one
float toolOrBareSpeed(World& w, ObjectId u, ToolKind kind);
// The first of these units with the tool, or NO_OBJECT
ObjectId unitWithTool(World& w, const std::vector<ObjectId>& units, ToolKind kind);

// Whether the prop takes this job at all (a Stump for Dig Up, a movable prop for Load, ...), whoever does it
bool propTakesLandJob(World& w, ObjectId prop, LandJob job);
// Whether this unit can do it there now; if not, whyKey is the language key of the reason
bool landJobFits(World& w, ObjectId u, ObjectId prop, LandJob job, const char** whyKey = nullptr);
// The unit is sent to do it: the prop marked, and a Use order given. False (with whyKey) if it can't.
bool orderLandJob(World& w, Terrain& t, ObjectId u, ObjectId prop, LandJob job, const char** whyKey = nullptr);
// Whether units may work this prop although it is no resource or crafting prop: it has a job meant
bool landWorkable(World& w, ObjectId prop);
// The work system's turn for a prop with a job meant: its workers (those fit for it; the rest are let go) work it, and it is done
// when their work adds up to its hours. True if the prop has a job meant (the work system does nothing more with it).
bool landJobWork(World& w, ObjectId prop, std::vector<ObjectId>& workers, double gameSeconds);
// After a prop with runs_out gives one item: counted; true when that was its last (runOutNode then turns it into its spent prop,
// once the work system is done with it)
bool nodeGaveItem(World& w, ObjectId prop);
void runOutNode(World& w, ObjectId prop);
// The prop a runs_out or regrows flag names (or the kind itself, if the flag names none)
PropKind runsOutKind(PropKind kind);
PropKind regrowsKind(PropKind kind);

// How many more props this vehicle can be loaded with (0 if it is no Wheelbarrow or Wagon, full, or has items in it)
int cargoRoom(World& w, ObjectId vehicle);
bool hasCargo(World& w, ObjectId vehicle);
// Everything loaded in it put down beside it, as it was. False if there is no room (nothing is put down then).
bool unloadCargo(World& w, const Terrain& t, ObjectId vehicle);

// Whether a Sapling may be planted here: a free spot on open ground, no road, no building
bool plantSpotOk(World& w, const Terrain& t, float x, float z, int item = 0, int faction = FACTION_PLAYER);
// The unit is sent to plant one of its Saplings there, or to set down another item that becomes a prop (a packed
// Wheelbarrow: itemdb.txt's sets_down)
bool orderPlant(World& w, Terrain& t, ObjectId u, float x, float z, int item = 0);
// The prop an item becomes when set down, or false
bool setsDownKind(int item, PropKind& kind);
int saplingItem();
PropKind saplingKind();

// Whether a Road Mark may go on this tile: open ground with nothing on it, not a road already
bool roadMarkOk(World& w, const Terrain& t, int x, int z);
// Road Marks on every tile of the rectangle that may take one; how many were laid
int placeRoadMarks(World& w, const Terrain& t, int x0, int z0, int x1, int z1, int owner);
PropKind roadMarkKind();
// A tile's ground made Road (road) or back to the map's own; kept in DugRoads
void setRoadTile(World& w, Terrain& t, int x, int z, bool road);
// A save's roads laid on the terrain again (after DugRoads is read)
void restoreRoads(World& w, Terrain& t);
// How a dug road speeds walking at this spot (ROAD_SPEED on one, else 1)
float roadPace(World& w, float x, float z);

// Each step: plant orders walked and done, props grown back, dug roads laid, job marks nobody works any more taken off
void landWorkSystem(World& w, Terrain& t, float dt);
// A line for the hover over a prop: what it has left, or how long until it grows back. Empty for none.
std::string landInfoLine(World& w, ObjectId prop);
// Prospecting: a unit of yours with a Shovel in its hand finds a Mound on open ground 30 to 100 tiles away and is sent to
// dig it. The Mound is gone after 60 seconds of play (the game's speed counts); dug, it gives 1 to 5 Widgets (the item
// keyed Gizmo), or 20 at a 5% chance. A unit prospects once a game hour.
inline constexpr float MOUND_SECONDS = 60.0f;
inline constexpr float PROSPECT_MIN_TILES = 30.0f, PROSPECT_MAX_TILES = 100.0f;
inline constexpr double PROSPECT_COOLDOWN_HOURS = 1.0;
inline constexpr double DIG_MOUND_HOURS = 0.05;
struct ProspectedAt {   // when the unit last prospected, by the world clock (not saved: a load lets it prospect again)
    double seconds = 0.0;
};
struct MoundLife {   // seconds of play left before a Mound sinks back (not saved: a loaded Mound gets a fresh minute)
    float left = MOUND_SECONDS;
};
bool shovelInHand(World& w, ObjectId u);
// Why the unit can't prospect now, as a language key ({0}: minutes left), or nullptr if it can
const char* prospectBlock(World& w, ObjectId u, int* minutesLeft = nullptr);
// Finds the Mound and sends the unit to dig it; NO_OBJECT if it can't (no open ground found)
ObjectId prospect(World& w, Terrain& t, ObjectId u);
// The Widgets a Mound gives, from its id and the clock: 1 to 5, or 20 one time in 20
int moundWidgets(ObjectId mound, double clock);
int widgetItem();
// The factions that run by themselves (land_work.cpp): their hourly replanting and their daily roads from each Gate to the Altar
void replantClaims(World& w, Terrain& t);
void layNpcRoads(World& w, Terrain& t);
