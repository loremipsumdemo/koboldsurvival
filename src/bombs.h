#pragma once
#include <unordered_map>
#include "building.h"
#include "ecs.h"
#include "props.h"
#include "terrain.h"

// Bombs (docs/bombs-and-raiding.md). The Bomb item (tag bomb) is made at a Bomb Machine from 2 Sulfur and 1 Stone. Sulfur is smelted
// at a Forge from Sulfur Ore, which Ore sometimes gives (1 in 4). Using one picks a spot with the checks placing a prop has (a free spot, on the ground or a finished floor); the unit
// carrying it walks there and plants it (PlantBomb), and the item leaves its inventory then. The planted Bomb (props.txt flag
// bomb) is owned by the planter's faction, flickers red while its fuse burns, and then blows up:
//  - BOMB_DAMAGE to every finished building piece in the blast: the 3x3 tiles round it, on the floor it stands on (the walls, doors
//    and the like there, and the floor tile under it: a foundation or an upper floor), the floor below and the floor above. A piece
//    at 0 breaks. A wooden door (DOOR_HEALTH) takes 4 bombs, a wooden wall or foundation tile 40; iron and crystal more.
//  - Then the building's floors are looked at again (collapseCheck): an upper floor tile no longer held up falls.
// Units are not hurt.
inline constexpr double BOMB_DAMAGE = DOOR_HEALTH / 4.0;
inline constexpr float BOMB_FUSE_SECONDS = 4.0f;
inline constexpr float BOMB_PLANT_REACH = 1.6f;   // how near the spot the carrier must be to plant
inline constexpr int BOMB_REACH_TILES = 1;        // the blast: this many tiles each way, so 3x3
inline constexpr float BOMB_GIVE_UP_SECONDS = 30.0f;
inline constexpr int BOMB_UNIT_DAMAGE = 40;       // to every living thing in the blast's 3x3, on its floor or the ones next to it
inline constexpr float BOMB_DODGE_RADIUS = 3.5f;  // a unit or beast this near a lit Bomb runs from it...
inline constexpr float BOMB_DODGE_RUN = 5.0f;     // ...to this far from it, and waits there till it has gone off
// Bombs planted together as one (the Bomb's inventory menu: Plant 4 at once): a wooden door's worth. The bundle blows as that many
// Bombs would, to building pieces and to living things.
inline constexpr int BOMB_BUNDLE = 4;
// On a planted bundle: how many Bombs it is. Not saved, as the Fuse is not.
struct BombCharges {
    int n = 1;
};

// Running from a lit Bomb (bombs.cpp): no work is picked up meanwhile. Units of yours under an order of yours stay put. Not saved.
// A piece a Bomb hurt: it does not mend by itself (claims.cpp) for BOMB_NO_MEND_HOURS game hours after the last one, so a siege
// adds up. Not saved.
inline constexpr double BOMB_NO_MEND_HOURS = 1.0;
struct BombStruck {
    double hours = BOMB_NO_MEND_HOURS;
};
struct BombDodge {
    ObjectId bomb = NO_OBJECT;
};

// On a planted Bomb: the fuse left, in seconds. Not saved: a Bomb loaded from a save gets a whole fuse.
struct Fuse {
    float left = BOMB_FUSE_SECONDS;
};
// An order to plant a Bomb carried at a spot. Ended by any other order. Not saved.
struct PlantBomb {
    float x = 0.0f, z = 0.0f;
    int storey = 0;
    float waited = 0.0f;
    bool sent = false;
    int count = 1;   // Bombs planted there together, as one bundle (as many as the unit still carries, if fewer)
};

PropKind bombKind();
int bombItem();
// Plants Bombs from the unit's inventory at the spot (checked as a placed prop is): count of them together as one bundle (as many
// as it carries, if fewer), or NO_OBJECT
ObjectId plantBomb(World& w, const Terrain& t, ObjectId unit, float x, float z, int storey, int count = 1);
// Puts a Bomb down at a spot for a faction, fuse lit, without a unit (the Debug Room's tests)
ObjectId placeBomb(World& w, const Terrain& t, int faction, float x, float z, int storey);
// Blows a Bomb up at once: the pieces it breaks
int blastBomb(World& w, ObjectId bomb);
// The building pieces a blast at this tile and floor would hit
std::vector<ObjectId> blastPieces(World& w, int tx, int tz, int storey);
void orderPlantBomb(World& w, ObjectId unit, float x, float z, int storey, int count = 1);
// Whether a Bomb may be put down here: a free spot (nothing's footprint in the way) on open ground or a finished floor
bool bombSpotOk(World& w, const Terrain& t, float x, float z, int storey);
// Counts by carrier, for test reports: Bombs planted, spots found taken on arrival, and given up (never got near). Not saved.
struct BombTally {
    std::unordered_map<ObjectId, std::array<int, 3>> byUnit;
};
struct BombScan {
    float left = 0.0f;
};
// When each faction last had a piece hit by another faction's Bomb, in game seconds (WorldClock): its builders put up a Vault
// after a raid (npc_builders.h). Not saved.
struct BombedAt {
    std::unordered_map<int, double> seconds;
};
void bombSystem(World& w, Terrain& t, float dt);
