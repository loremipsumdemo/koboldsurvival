#pragma once
// The steward: what you do for your base by hand, done for a faction that runs by itself (an NPC faction, or yours with DEMO
// play on; factions.h runsByItself). Once a game hour, for each such faction with an Altar claim:
// - Workbenches: it lays the crafting props it lacks, one at a time, round its Altar (Tool Workbench, Forge, Ammunition,
//   Weapon and Armor Workbenches, Bomb Machine), built by its citizens as any blueprint; then the Ore, Iron, Sulfur and Bomb
//   Stockpiles for what they make.
// - Crafting Orders: on each finished bench, the recipe it is shortest of (tools for its citizens, then vehicles; arrows;
//   weapons for its unarmed Fortified; armour; Bombs), iron where researched and paid for, else stone or wood, with the stock to
//   keep. Its citizens' Auto-Craft fills them, as yours do.
// - Research: the cheapest open node it holds the Widgets for, Tools first, then Weapons, Ammunition, Armor.
// - Prospecting: a citizen with a Shovel takes it in hand and prospects, while there is research left to pay for.
// - Tools and gear: an idle citizen with no tool fetches one from the stores (the kind fewest carry); an unarmed Fortified a
//   weapon or armour, worn at once (optimizeGear).
// - Its Forges are kept supplied: Sulfur Ore while it holds little Sulfur, else Iron Ore while it holds few Iron Ingots, fetched from
//   its stores (a store is hauled to only with what a unit carries, so ore stockpiled never reached a Forge).
// - Spent nodes in or near its claim are fed Stone (fetched from the stores when the citizen carries none), so they grow back.
// - At war, at dusk, a few Fortified take Bombs from the stores, and so raid the enemy as a band (raid.h).
// - A packed Wheelbarrow in its stores is set down by the Altar; with one standing idle, every 6 hours, an Ore or Sulfur deposit
//   outside the claim (none of its kind inside) is loaded into it with the Land work Load job and wheeled home.
// Each errand is a StewardTrip on the unit (not saved: a load drops it, as other orders in hand). An order of yours ends it.
#include <map>
#include <string>
#include "ecs.h"
#include "terrain.h"

struct StewardTrip {
    enum class Kind { Gear, Prospect, Feed, SetDown, Haul, Supply };
    enum class Phase { Fetch, ToBarrow, Loading, Home };
    Kind kind = Kind::Gear;
    Phase phase = Phase::Fetch;
    ObjectId store = NO_OBJECT;    // where it fetches item
    int item = 0;
    int count = 1;
    ObjectId target = NO_OBJECT;   // the spent node to feed, the vehicle, or the node to haul
    float x = 0.0f, z = 0.0f;      // where it sets down or unloads
    float stuck = 0.0f;
    float age = 0.0f;
};

// What the steward did, by faction, for the control channel's report
struct StewardCounts {
    int stations = 0, orders = 0, researched = 0, prospects = 0, gear = 0, feeds = 0, setDowns = 0, hauls = 0, unloads = 0;
    int supplies = 0;  // loads of ore taken to a Forge
    int bombers = 0;   // Fortified handed Bombs, at war
    int givenUp = 0;   // errands that ran out of time or were cut short
    std::map<std::string, int> ends;   // why hauls ended early, for the report
};
struct StewardLog {
    std::map<int, StewardCounts> by;
};

// The hourly look, for every faction that runs by itself
void stewardHour(World& w, Terrain& t);
// Each step: the errands under way
void stewardTripSystem(World& w, Terrain& t, float dt);
