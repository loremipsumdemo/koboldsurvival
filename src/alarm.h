#pragma once
#include "ecs.h"
#include <unordered_map>
#include <vector>

class Terrain;

// The village alarm. A unit of a faction hostile to a claim's owner, standing in that claim (or within ALARM_MARGIN of its
// edge, where walls are smashed), puts the owner's village on alarm, whether or not it has struck anyone yet. While it is on:
// - the owner's guards (Fortified) and soldiers (its game-run military) go after the nearest such foe, however far across the
//   village, leaving their gates, posts and walkway rounds (an archer shoots from where it stands when in reach, so the walls
//   are its post; one that cannot strike from where it is comes down);
// - its citizens do not join the fight: they get up from their beds and hide in the nearest of their faction's finished
//   buildings (or, with none, keep away from the foe), fighting back only when one is right on them;
// - nobody of the faction goes to sleep (too scared), in a bed or on the ground.
// It stays on while any such foe is up: it goes off only once every one is dead, downed (out cold or playing dead), locked in a
// prisoner's cage, carried off, or back outside, and then everyone goes back to what they were doing.
constexpr float ALARM_MARGIN = 4.0f;
constexpr float ALARM_LOOK_SECONDS = 1.0f;
constexpr float SHELTER_KEEP_AWAY = 14.0f;   // with no building to hide in: how far from the nearest foe a citizen goes
constexpr float SHELTER_REACH = 1.2f;        // tiles from its hiding spot at which a citizen counts as there
constexpr float ALARM_EMOTE_SCALE = 2.2f;    // the bell over an Altar on alarm, as times an emote's usual size (renderer_overlays.cpp)
constexpr float CORNERED_MARGIN = 1.0f;      // a hiding citizen fights back at a foe this much beyond its reach

struct AlarmEntry {
    std::vector<ObjectId> threats;
    bool on = false;
};
// A world resource: each faction's alarm. Not saved (worked out again within a second).
struct VillageAlarm {
    std::unordered_map<int, AlarmEntry> byFaction;
    float clock = 0.0f;
};
// A world resource: ground that counts as a faction's village for its alarm besides its Altars' claims, a box of tiles (Raid Mode's
// town, which has no Altar, once a Bomb has gone off in it: raid_mode.h). A foe within ALARM_MARGIN of the box counts. Not saved.
struct AlarmArea {
    int faction = -1;
    float x0 = 0.0f, z0 = 0.0f, x1 = 0.0f, z1 = 0.0f;
};
struct AlarmAreas {
    std::vector<AlarmArea> areas;
};

// On a citizen hiding during an alarm: where. Not saved.
struct Sheltering {
    float x = 0.0f, z = 0.0f;
};
// On a unit asleep on the ground (no bed was free in its hours for sleep): it rests at GROUND_SLEEP_SHARE of a bedroll's
// rate (needs.cpp) and lies where it is till morning, till it is too scared to sleep, or till a bed comes free (looked for every
// GROUND_BED_LOOK_SECONDS; its faction lays the bedrolls it is short, npc_camps.h), when it gets up and goes to sleep in that.
// Shown with the Sleeping emote. Not saved.
struct GroundSleep {};
constexpr double GROUND_SLEEP_SHARE = 0.5;
constexpr float GROUND_BED_LOOK_SECONDS = 5.0f;

bool villageAlarm(World& w, int faction);
// Too scared to sleep: its village is on alarm, or a hostile is near (hostileNear)
bool tooScaredToSleep(World& w, ObjectId u);
void villageAlarmSystem(World& w, Terrain& t, float dt);
