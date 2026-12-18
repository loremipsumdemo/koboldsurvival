#pragma once
#include <set>
#include <string>
#include <unordered_map>
#include <vector>
#include "build_plan.h"
#include "ecs.h"
#include "geometry.h"
#include "rng.h"
#include "terrain.h"

// Factions other than yours that have an Altar build houses in its claim, by what they need (docs/npc-bases-raid-mode-plan.md, part 3).
//  - What it needs most decides what it builds next, the first of these not met: a Vault, raided in the last NPC_RAIDED_HOURS and
//    without one; beds under a roof for every unit (a Cottage under NPC_BARRACKS_UNITS units, else a Barracks); a kitchen; a
//    Storehouse, its stores NPC_STORES_FULL_PERCENT full; a Guardhouse, with Fortified and none yet; a Workshop, with ore, ingots or
//    Sulfur in store and no forge or workshop; a Great Hall, at NPC_GREAT_HALL_UNITS units. Needing none of these, it builds nothing.
//  - It has up to one building for each NPC_UNITS_PER_BUILDING units (NPC_BUILDINGS_LEAST at least). The material wanted is wood
//    for the first 3, and once those 3 are complete stone for 2 and metal for 1, then wood again; stone for a Vault or Guardhouse.
//    Each plan is laid in the wanted material if its stores pay for the whole of it, else in wood or stone, whichever they pay for
//    (metal too for a Vault or Guardhouse; otherwise metal is kept for the forge), else whichever there is more of: a faction out of
//    Wood Logs with stone in store builds in stone. One is under construction at a time, and a new one stands at least a tile from
//    every other building so that the two are never taken for one.
//  - Premade first: the plans for that need (hand-made ones in MAP/BLUEPRINT by what stands in them, planPurposeOf, and the
//    catalog's buildings of it), in a random order, those its stores pay for first, each tried at NPC_PLACE_TRIES_EACH places and
//    turns in its claim where the game lets the foundation go. When none fits, it designs its own (designPlan, building_designs.h),
//    as big as the biggest free box in its claim allows, in a shape that suits the box, named by its genes so a save makes it
//    again. A faction that finds no room for either looks again a game hour later. The whole plan is laid as Auto
//    Placed Blueprints (Blueprint::autoPlaced; placePlanAll): the foundation as blueprints and everything on it as ghosts. Its
//    citizens build it by Auto-Construct, as yours do, fetching the material from the faction's stores. When what is laid is
//    built, the ghosts of the next stage (the walls and door on the foundation, then the upper floor, and so on) become
//    blueprints, until the plan is built. Yours work the same way.
//  - A finished NPC building keeps its PlanSite (done), and once a game hour what Bombs and blows broke of it is laid again:
//    foundation, walls before doors, each storey up; a ground-floor wall or door on its outside one material tougher while the
//    stock lasts (NPC_HARDEN_STOCK), with a Trap on the tile inside it if none is there (what the raid tests taught).
//  - An NPC building that makes no progress for NPC_STALL_HOURS is condemned: tinted red, its units are asked to leave, and over
//    NPC_DEMOLISH_HOURS, once nobody is on its ground floor, the whole of it comes down at once. What stood above the ground floor
//    drops to it. Its slot is free then. A finished building is never pulled down for being over the number.
inline constexpr int NPC_BUILDINGS_WOOD = 3;
inline constexpr int NPC_BUILDINGS_STONE = 2;
inline constexpr int NPC_BUILDINGS_METAL = 1;
inline constexpr int NPC_UNITS_PER_BUILDING = 4;
inline constexpr int NPC_BUILDINGS_LEAST = 2;
inline constexpr double NPC_STALL_HOURS = 240.0;      // 10 game days
inline constexpr double NPC_DEMOLISH_HOURS = 24.0;    // one game day
inline constexpr float NPC_BUILDERS_LOOK_SECONDS = 10.0f;   // how often a faction looks at what it could build
inline constexpr int NPC_PLACE_TRIES_EACH = 24;
inline constexpr double NPC_RAIDED_HOURS = 72.0;      // a raid this recent (a piece hit by a Bomb) calls for a Vault
inline constexpr int NPC_BARRACKS_UNITS = 12;
inline constexpr int NPC_STORES_FULL_PERCENT = 80;
inline constexpr int NPC_GREAT_HALL_UNITS = 20;
inline constexpr int NPC_CUSTOM_LEAST = 5;            // a building it designs is at least this many tiles each way
inline constexpr float NPC_CUSTOM_NARROW = 1.6f;      // a box this many times longer than wide takes a narrow shape
inline constexpr int NPC_HARDEN_STOCK = 4;
inline constexpr int NPC_REPAIRS_PER_HOUR = 24;       // pieces laid again in one building's look

// Factions that lay no houses from plans and no Perimeter of their own: they build only what is laid for them (a base kept by
// keptBaseSystem, base_design.h). Not saved (the Debug Room's raid tests set it).
struct NpcOwnPlansOnly {
    std::set<int> factions;
};
// On the first foundation tile of a building laid from a plan: how far it has come. Saved.
struct PlanSite {
    std::string plan;     // the plan's name
    int x = 0, z = 0;     // where the plan's corner is, in tiles, once turned
    int turns = 0;        // how many quarter turns the plan was given
    int material = 0;     // the BuildMaterial it is made of
    int stage = 0;        // the last stage whose ghosts were made blueprints
    double hours = 0.0;   // game hours since it was laid
    // NPC factions' buildings: how long without progress (a piece built, material brought, a ghost made a blueprint), and what the
    // progress was last time (to tell). Saved.
    double idleHours = 0.0;
    int mark = -1;
    // Condemned (every piece of it is Condemned): game hours it has been coming down, or -1 while it is not. Saved.
    double demolishHours = -1.0;
    // An NPC faction's building, finished: kept so that what Bombs and blows break of it is laid again (yours are let go). Saved.
    bool done = false;
};

// What the buildings of a faction's claim add up to, by material
struct NpcBuildCount {
    int total = 0;
    int wood = 0, stone = 0, metal = 0;
    int woodComplete = 0;
};
// Which material the faction builds next, if any (it has fewer than `most`): wood until it has 3 wood buildings, then stone and
// metal once 3 are complete, then wood
bool npcNextMaterial(const NpcBuildCount& have, BuildMaterial& out, int most);
// The most buildings a faction of this many units has in its claim
int npcBuildingLimit(int units);
// What a faction's base needs now and what that was measured from, and the pieces its repairs have laid: for the control channel
std::string npcBuildingNeeds(World& w, int faction);
// A plan a PlanSite names: a file in MAP/BLUEPRINT, a catalog building, or one an NPC faction designed (made again from its name)
const BuildPlan* npcPlanNamed(const std::string& name);
// Pieces laid again by repairs, by faction (for reports). Not saved.
struct NpcRepairs {
    std::unordered_map<int, int> laid;
};

void npcBuilderSystem(World& w, Terrain& t, Rng& rng, float realSeconds, double gameSeconds);
// What was last said of a faction's Perimeter: 0 nothing yet, 1 secure (a whole ring, built, with a Gate), 2 exposed
int perimeterState(World& w, int faction);
// For the Debug Room's tests (app_debug_tests.cpp): lays the faction's whole Perimeter ring as blueprints of wood, a Gate first as the
// builders would, but leaves out gaps of its wall cells, spread round the ring. Returns where each gap's piece would stand. The
// Debug Room finishes every blueprint after setting a scene out, so the ring stands built with those gaps.
std::vector<Vec2> layPerimeterWithGaps(World& w, Terrain& t, int faction, int gaps);
