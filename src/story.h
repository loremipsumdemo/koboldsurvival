#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "ecs.h"
#include "rng.h"

class Terrain;
class ChunkSource;

// Story Mode (docs/story-mode-plan.md): short missions played in order, each a small story told between a few of the colored
// factions through their Diplomats. A mission is data: data/story/mission_<n>.txt says the faction you play, the factions in it
// (on its map, or a voice only), the hour, what is set out where, the goals in order, what fails it, the Diplomats' lines and the
// DEMO-NPC's steps. Its ground is a map made by hand and baked to data/story/map_<n>.txt (tools/make_story_maps.py), not a seed.
//
// Only the factions a mission names are in it: no camps, units, Diplomats or Reputation rows for the rest.
//
// The goals are looked at once a game second (storySystem) and done in order; a bonus goal is done alongside them. The DEMO-NPC
// (storyDemoSystem) plays a mission with only what a player can do: the same orders and tasks the mouse and the panels give.

// ---- the mission data

enum class StoryGoalKind {
    Stock,      // stock <item> <n>: your stores hold n of the item
    Built,      // built <prop> <n>: n finished props of the kind are yours
    InProp,     // inprop <tag> <prop> [n]: the unit tagged lies in (occupies) a prop of the kind; or n of a group tagged
    Awake,      // awake <tag>: the unit tagged is up again (not knocked out)
    Down,       // down <faction> <n>: n units of the faction are out of the fight (knocked out, caged or dead)
    Caged,      // caged <faction> <n>: n units of the faction are locked in your Prisoner Cages
    Reach,      // reach <x> <z> <r> <n>: n of your units stand within r tiles of (x, z)
    Survive,    // survive <hour>: the clock reaches the hour (game hours since midnight of the first day, so 26 is 2 at night)
    Carried,    // carried <tag> <x> <z> <r>: the unit tagged is within r tiles of (x, z) (carried or walked there)
    Gone,       // gone <tag>: the prop tagged is destroyed
    Talked,     // talked <tag>: one of your units has spoken with (Talk) the unit tagged
    Bought,     // bought <item> <n>: your units carry n of the item (in their packs)
    Slain,      // slain <tag> <n>: n of the beasts or units placed with the tag (tag1, tag2...) are down or dead
};

struct StoryGoal {
    StoryGoalKind kind = StoryGoalKind::Stock;
    std::string what;          // the item, prop, tag or faction it names
    int count = 1;
    float x = 0.0f, z = 0.0f, r = 0.0f;
    std::string textKey;       // what it says on the HUD (a language key)
    bool bonus = false;        // done alongside the others, not in order; the mission is won without it
};

enum class StoryFailKind { Hour, Lost, Dead, Gone };
struct StoryFail {
    StoryFailKind kind = StoryFailKind::Hour;
    std::string what;          // a tag (dead: the unit, or any of a group; gone)
    float value = 0.0f;        // the hour, or how many of your units lost
    std::string textKey;       // why, for the fail screen
};

// A pair of lines, the call and the response, spoken by two factions' Diplomats when its cue comes:
// start, goal <n> (the goal done), bonus, win, fail, down (your first unit out of the fight), hour <h>
struct StoryLine {
    std::string cue;
    int caller = 0, responder = 0;      // factions (0: you)
    std::string callKey, responseKey;
};

// One thing set out at the start
struct StoryPlace {
    enum class Kind { Unit, Mob, Prop, Altar, Item, Fill, Gear, Down, Role, Cage, Keep };   // Keep: once knocked out, stays out
    Kind kind = Kind::Unit;
    int faction = 0;
    std::string key;           // prop, mob or item key; the role (citizen, military, guard)
    int count = 1;
    float x = 0.0f, z = 0.0f, yaw = 0.0f;
    std::string tag;           // a name the goals, fills and demo steps use for it (for Fill, Gear, Down, Role, Cage: whose)
    double at = -1.0;          // "at=<hour>": a unit or beast that arrives at that hour of the mission's day, not at the start
    float goX = -1.0f, goZ = -1.0f;   // "go=<x>,<z>": where it walks to once it is there
    std::string gear;          // "gear=<item>+<item>": what each unit of it wears or carries (for units that arrive later)
};

// One step of the DEMO-NPC's route for a goal, as words: verb then its arguments (see story.cpp, demoStep)
struct StoryDemoStep {
    std::vector<std::string> words;
};

struct StoryMission {
    int number = 0;
    std::string titleKey, briefKey;
    std::string map;           // its baked map, data/story/<map>.txt
    int play = 0;              // the colored faction you play (its id)
    std::vector<int> onMap, voices;   // the factions in it besides yours: on the map, and a voice only
    double hour = 8.0;         // the hour it starts at
    std::map<std::pair<int, int>, int> standings;   // how two factions stand (0: you), where the loop is not what the story wants
    std::vector<StoryPlace> places;
    std::vector<StoryGoal> goals;
    std::vector<StoryFail> fails;
    std::vector<StoryLine> lines;
    std::vector<std::vector<StoryDemoStep>> demo;   // per goal (goals.size() of them)
    float parSeconds = 180.0f;  // the speedrun target, real seconds at x1
    int day = 170;              // "day <n>": the day of the year it is played on (0 to 364), which sets the season; its hours count from it
    std::string schedule;       // "schedule <24 digits>": your schedule for the mission (0 sleep, 1 work, 2 recreation by hour); empty keeps the default
};

// Reads data/story/mission_1.txt, mission_2.txt and so on, from the pak, until one is missing. False with the file and
// line of the first mistake.
bool loadStoryMissions(std::string& err);
const std::vector<StoryMission>& storyMissions();
const StoryMission* storyMission(int number);

// A faction named in a mission file: "you", a colored faction's color ("jade", "garnet"), or a number
bool storyFactionNamed(const std::string& word, int play, int& out);

// ---- the baked maps

// A map made by hand (data/story/<name>.txt in the pak): its ground, heights and nature props. Null with the reason if it
// can't be read. The props it lays (trees, boulders, ore, mushrooms) come from storyMapProps.
std::shared_ptr<const ChunkSource> storyMapSource(const std::string& name, std::string& err);
struct StoryMapProp {
    std::string key;
    float x = 0.0f, z = 0.0f;
};
std::vector<StoryMapProp> storyMapProps(const std::string& name);

// ---- a mission being played

// A unit or prop that a mission names. Saved.
struct StoryTag {
    std::string tag;
};

enum class StoryResult { Playing, Won, Failed };

// A line to show, for the app (taken each frame)
struct StorySay {
    int caller = 0, responder = 0;
    std::string call, response;   // the text
};

// A world resource: the mission being played, if any. Saved (all but the out lines and the demo's notes).
struct StoryState {
    int mission = 0;              // 0: not a story mission
    int goal = 0;                 // the goal being worked on (its index)
    std::uint32_t done = 0;       // the goals done, a bit each
    StoryResult result = StoryResult::Playing;
    std::string failKey;          // why it failed
    double seconds = 0.0;         // real seconds played (game seconds at x1 are not counted twice when faster)
    double nextLook = 0.0;        // game clock of the next look at the goals
    std::vector<std::string> said;   // cues already spoken
    bool demo = false;            // the DEMO-NPC is playing
    bool talked = false;          // one of your units has talked with a tagged unit (Talked goals)
    std::string talkedTo;
    std::vector<StorySay> out;    // not saved
    double demoNext = 0.0;        // not saved: the demo's next look
};

// The goals and fails, once a game second; the demo too when it is on. clock: the game clock in seconds; realDt: real seconds
// since the last call, for the mission's time.
void storySystem(World& w, Terrain& t, double clock, double realDt);
// Puts a mission's things out on the world (empty, its terrain open): units, props, items, roles, standings, Diplomats. The
// player's color is set first, by the caller (setPlayerSlot), since the faction ids hang on it.
void setUpStoryMission(World& w, Terrain& t, Rng& rng, const StoryMission& m);
// The tagged object, or NO_OBJECT
ObjectId storyTagged(World& w, const std::string& tag);
// Whether a faction is in the mission being played (yours, on the map or a voice); always true outside Story Mode
bool storyHasFaction(World& w, int faction);
// The units or props tagged so, or a group tagged so with a number after (guard: guard1, guard2...), by id
std::vector<ObjectId> storyGroup(World& w, const std::string& tag);
// An item by the slug of its name (wood_log) or its tag; 0 if none
int storyItemId(const std::string& key);
// The goal's state for the HUD: whether done
bool storyGoalDone(const StoryState& s, int goal);
// A mission's state as one line of a save, and back (false if it can't be read)
std::string storyStateText(const StoryState& s);
bool readStoryState(const std::string& text, StoryState& s);
