#pragma once
// Sieges: a boss sent to destroy a faction's Altar. It marches straight at the Altar, smashing any wall or gate in its way (the
// doors and walls rule in building.cpp does the smashing), fights only those who stand next to it, and strikes the Altar once it
// is there. An Altar's structure (AltarStructure) is damaged only by bosses, and holds ALTAR_HOLD_SECONDS of one boss's strikes.
#include "ecs.h"

class Terrain;

constexpr float ALTAR_HOLD_SECONDS = 30.0f;      // how long an Altar lasts under one boss striking it without a break
constexpr float BOSS_WALL_SECONDS = 120.0f;      // how long a Perimeter Wall or Gate lasts under one boss smashing it (building.cpp)
constexpr float BOSS_PIECE_SECONDS = 12.0f;      // and any other building piece (a house's wall, door, window...): ten times the damage
constexpr float SIEGE_MARCH_SECONDS = 1.0f;      // how often a besieger's march at its Altar is renewed
constexpr float SIEGE_ALTAR_REACH = 1.5f;        // tiles past the boss's and the Altar's edges from which it strikes the Altar
constexpr float SIEGE_FIGHT_REACH = 1.0f;        // a besieger turns on a foe only this far past its reach: those in its way

constexpr float ALTAR_MOST_STRENGTH = 10.0f;     // an Altar grows to at most this many times its first structure
constexpr float OFFERING_REACH = 2.5f;           // tiles from an Altar's middle at which a carried boss is put in its fire
constexpr float OFFERING_SECONDS = 180.0f;       // an NPC taking a boss to its Altar gives up after this long
constexpr float OFFERING_CLAIM_MARGIN = 20.0f;   // a boss fallen this far outside a claim is still that faction's to take

// Sends a boss at an Altar: it gives up its own haunts (no home to go back to, no roaming) for the march
void sendBesieger(World& w, ObjectId boss, ObjectId altar);
void siegeSystem(World& w, Terrain& t, float dt);
// A fallen boss, its items taken, carried into an Altar's fire makes the Altar stronger: another ALTAR_STRUCTURE_HP of
// structure, healed by as much, up to ALTAR_MOST_STRENGTH times its first. Anyone's unit can do it by carrying it there; an
// NPC faction sends one of its own to take each boss fallen in or near its claim.
void bossOfferingSystem(World& w, Terrain& t, float dt);