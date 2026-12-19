#pragma once
#include "building.h"
#include <array>
#include <map>
#include <optional>
#include <string>
#include <vector>
#include "components.h"
#include "game_state.h"
#include "squads.h"
#include "ghosts.h"
#include "factions.h"

// Plain text, one record per line. Terrain comes from the named map; everything else is in the file.
// Props, mobs, behaviors and stats are named by their keys, so adding one needs no new version. Whenever a line changes,
// raise SAVE_VERSION and add a step to save_migrate.cpp that turns the old lines into the new. A file from a version older than SAVE_OLDEST_VERSION or newer than this game is not read.
inline constexpr int SAVE_VERSION = 25;
inline constexpr int SAVE_OLDEST_VERSION = 6;
inline constexpr int AUTOSAVE_SLOTS = 3;

std::string saveDir();

struct SaveSlot {
    int slot = 0;
    ItemStack stack;
};

struct SaveGear {
    int slot = 0;
    int item = 0;
};

struct SaveRule {
    BehaviorRule rule;
    int prop = -1;
};

struct SaveUnit {
    Transform at;
    bool housed = false;   // from version 25: kept in the Dungeon Lobby's House (DungeonHouseRoll), not in the world
    int sprite = 1;
    int faction = 0;
    int mob = 0;
    std::string name;
    std::optional<int> body;
    std::optional<SpawnHome> home;
    int occupying = -1;
    int pushing = -1;    // the Wheelbarrow (a prop index) it pushes
    int upLevel = 0;     // which upper floor it stands on (0: the ground); a walkway on a wall or gate has no foundation but is a floor too
    int upstairs = -1;  // the foundation (a prop index) of the building whose upper floor it stands on
    std::optional<Unconscious> down;
    std::optional<double> corpseHours;
    std::optional<Retreating> retreat;   // from version 15
    int carriedBy = -1;
    bool playingDead = false;
    Needs needs;
    std::vector<SaveSlot> stacks;
    std::vector<SaveGear> gear;
    std::optional<Stats> stats;
    std::optional<XpBuffer> xpParts;
    std::vector<SaveRule> rules;
    bool passive = false, block = false, sneak = false;
    int stepKind = -1;
    // Dancing, or walking to its place on the circle: the Campfire or Altar (a prop index), its place, whether it has begun, the
    // real seconds of dancing left, and how long the circle has been going (line dance; a file without it loads as before)
    int danceProp = -1, danceSlot = -1;
    bool danceBegan = false;
    float danceLeft = 0.0f;
    double danceClock = 0.0;
    float buffLeft = 0.0f, buffAttack = 0.0f;
    std::vector<Provoked::Entry> provoked;
    int followUnit = -1, defendUnit = -1, attackUnit = -1;
    std::optional<Vec2> move;
    // From version 16: a walk to another floor, by ladders or stairs: where to, and on which floor (move only names a
    // point, which is walked to on the unit's own floor)
    std::optional<Vec2> floorMove;
    int floorMoveStorey = 0;
    int propOrder = -1;
    int workProp = -1;
    bool workUnlocking = false;
    int propAction = 0;
    int squad = -1;        // a military unit's squad, 0 to 8
    bool citizen = false;
    bool fortified = false;   // a citizen of yours that is Fortified (squads.h)
    int citizenGroup = 0;  // the behavior group a citizen of yours follows, 0 for Group 1
    int npcSchedule = 0;   // another faction's unit: 1 or 2 for an Irregular schedule (schedule.h)
    std::optional<int> coloration;     // from version 17: a boss's hue turn, degrees
    std::optional<double> tamingHours; // from version 17: game hours in a Taming Cage of another faction's
};
// The units kept in the Dungeon Lobby's House: out of the world, as they were when they went in (a World resource, saved as housed units)
struct DungeonHouseRoll {
    std::vector<SaveUnit> units;
};


// A behavior group's task list (a group's index, GROUP_REF_MILITARY or GROUP_REF_CITIZEN). A Group task keeps the ref it
// names in its rule's propKind.
struct SaveGroup {
    int ref = 0;
    std::vector<SaveRule> rules;
};
// A daily schedule (schedule.h): ref -1 the global one, otherwise a group's index; hours as 24 digits
struct SaveSchedule {
    int ref = -1;
    bool override = false;
    std::string hours;
};

struct SaveGround {
    Transform at;
    GroundItem item;
};

// A building laid from a plan, on its first foundation tile (npc_builders.h)
struct SaveSite {
    std::string plan;
    int x = 0, z = 0, turns = 0, material = 0, stage = 0;
    double hours = 0.0;
    double idleHours = 0.0;
    int mark = -1;
    double demolishHours = -1.0;
    bool done = false;   // an NPC building finished, kept for its repairs
};

struct SaveProp {
    int kind = 0;
    Transform at;
    float yaw = 0.0f;
    int owner = -1;
    std::optional<Lock> lock;
    std::vector<SaveSlot> storage, output;
    std::optional<Fuel> fuel;
    std::optional<double> workProgress;
    unsigned workTurn = 0;
    std::optional<double> bonesHours;
    std::optional<double> outdoorHours;   // from version 15: a bedroll or campfire out in the open
    std::vector<ItemStack> bonesItems;
    std::optional<Health> health;
    std::optional<PropVisual> visual;   // from version 17: how it is drawn apart from where it stands
    std::optional<int> claimSteps;      // from version 19: an Altar's claim, grown this many steps
    std::vector<std::pair<int, int>> perimeter;   // an Altar's Perimeter, beyond its core: the ground tiles drawn
    std::optional<SaveSite> site;       // from version 19: a building laid from a plan, being built
    std::string craftRecipe;            // from version 17: an Advanced Crafting prop's order: its recipe's key, or empty
    int craftKeep = 0;                  //   and the stock it keeps
    std::optional<Foundation> foundation;
    std::optional<Blueprint> blueprint;   // its autoPlaced, ghost and stage: lines bpauto
    bool condemned = false;               // part of an NPC building being pulled down
    double freeBuildHours = -1.0;         // a free blueprint: game hours since it was placed; -1 for none
    int nodeTaken = 0;                    // from version 23 (land_work.h): items an Ore or Dragon Crystal has given
    double regrowLeft = -1.0;             //   game seconds until a fed spent one or a planted Sapling grows back; -1 for none
    struct Cargo {
        std::string key;                  //   a prop loaded in this vehicle: its key, NodeTaken and regrowLeft
        int taken = 0;
        double left = -1.0;
    };
    std::vector<Cargo> cargo;
    int material = 0;
    std::optional<std::uint32_t> storeFilter;
    bool bedPublic = false;
    bool startsUnlocked = false;   // put down from a plan that has its lock open: see StartsUnlocked
    std::optional<std::uint32_t> stallPayment;
    std::vector<std::array<int, 3>> stallRequests;   // a Stall's orders: the store (prop index), item, count
};

struct SaveCamera {
    float fx = 0.0f, fy = 0.0f, fz = 0.0f;
    float yaw = 0.0f, pitch = 0.0f, distance = 0.0f;
};

struct SaveData {
    std::string name;
    bool storesListed = false;   // from version 13: the Citizen Default already has its store hauls
    bool stallHaulListed = false;   // units and the Citizen Default already have Auto-Haul to Stalls
    bool autosave = false;
    long long timestamp = 0;
    std::string mapSource, mapStem;
    GameState gs;
    SaveCamera cam;
    std::string rngState;
    std::map<int, int> reputation;
    std::map<int, FactionRules> factionRules;   // the factions whose rules were changed in play
    std::vector<std::pair<int, std::string>> researched;   // a faction and the key of a recipe it has researched
    std::array<std::string, SQUAD_COUNT> squadNames{};
    int currentSquad = 0;
    std::string playerFactionName;   // what you named your faction; empty takes its color's name
    int playerSlot = -1;  // the color you are, a slot of the loop (factions.h); -1 in a file from before the colors
    std::vector<Ghost> ghosts;
    std::vector<SaveGroup> groups;   // empty in a file from before behavior groups: the defaults are used
    std::vector<std::pair<int, int>> diplomats;   // each faction's diplomat (diplomats.h)
    std::vector<std::pair<int, double>> motivation;   // each faction's Motivation (motivation.h)
    std::vector<SaveSchedule> schedules;   // none in a file from before schedules: the default one
    std::vector<SaveProp> props;
    std::vector<SaveGround> ground;
    std::vector<SaveUnit> units;   // a housed one (in the Dungeon Lobby's House, written last) is not put in the world
    std::vector<std::array<float, 3>> groundEdits;   // ground levelled in play: a corner's x, z and height
    std::vector<std::pair<int, int>> roads;          // from version 23: tiles dug into roads in play (land_work.h)
    std::string story;   // from version 20: the Story Mode mission being played, as storyStateText says; empty for none
    std::string dungeon; // from version 24: the Dungeon Lobby's Dungeon Mode, as dungeonStateText says; empty for none
    std::vector<std::pair<int, std::string>> storyPropTags, storyUnitTags;   // the props and units it names (their indices)
};

struct SaveSummary {
    std::string path;
    std::string name;
    long long timestamp = 0;
    bool autosave = false;
    std::string mapSource, mapStem;
    std::string mapName;   // filled in by the list that shows it
    double clock = -1.0;   // the game's clock, in seconds; below 0 if not known (a level has none)
};

// The picture kept beside a save or level file: the same path with .png in place of its extension
std::string savePreviewPath(const std::string& path);

bool writeSaveFile(const std::string& path, const SaveData& d);
// False if the file is damaged, truncated or of another version
bool readSaveFile(const std::string& path, SaveData& d);
// Turns the lines of a file of any version this game can read into the current version's. False if it can't.
bool upgradeSaveLines(std::vector<std::string>& lines);
std::vector<SaveSummary> listSaves();
std::string nextAutosavePath();
std::string manualSavePath(long long ts);
