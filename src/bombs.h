#pragma once
#include <unordered_map>
#include "building.h"
#include "ecs.h"
#include "props.h"
#include "terrain.h"

struct Inventory;

// Bombs (docs/bombs-and-raiding.md). Three kinds, each an item made at a Bomb Machine from Sulfur and Stone and a prop it is planted
// as (props.txt's bomb:item:power:reach flag): the Bomb (2 Sulfur, 1 Stone; tag bomb, the one NPC raiders make and carry), the Mega
// Bomb (4 and 2: twice a Bomb's power, reaching 2 tiles) and the Omega Bomb (6 and 3: three times, reaching 2.5). Sulfur is smelted
// at a Forge from Sulfur Ore, which Ore sometimes gives (1 in 4). Using one picks a spot with the checks placing a prop has (a free
// spot, on the ground or a finished floor); the unit carrying it walks there and plants it (PlantBomb), and the item leaves its
// inventory then. The planted Bomb is owned by the planter's faction, flickers red while its fuse burns, and then blows up:
//  - BOMB_DAMAGE times its power to every finished building piece in the blast: the tiles within its reach (a Bomb's 1.5: the 3x3
//    round it), on the floor it stands on (the walls, doors and the like there, and the floor tile under it: a foundation or an
//    upper floor), the floor below and the floor above. A piece at 0 breaks. A wooden door (DOOR_HEALTH) takes 4 Bombs, a wooden
//    wall or foundation tile (WALL_HEALTH, four doors) 16; stone, iron and crystal (materialToughness) 2, 2.5 and 3 times that. So
//    a stone door takes 4 Mega Bombs, and an iron or crystal one 4 Omega Bombs.
//  - Then the building's floors are looked at again (collapseCheck): an upper floor tile no longer held up falls.
//  - BOMB_UNIT_DAMAGE times its power to every living thing within its reach, on its floor or the ones next to it.
// The bigger the reach, the bigger the fireball and smoke (Puff::scale) and the further those near it run.
inline constexpr double BOMB_DAMAGE = DOOR_HEALTH / 4.0;
inline constexpr float BOMB_FUSE_SECONDS = 4.0f;
inline constexpr float BOMB_PLANT_REACH = 1.6f;   // how near the spot the carrier must be to plant
inline constexpr float BOMB_REACH = 1.5f;         // a Bomb's blast, in tiles from its own: the 3x3 round it (the corners are 1.41 away)
inline constexpr float BOMB_GIVE_UP_SECONDS = 30.0f;
inline constexpr int BOMB_UNIT_DAMAGE = 40;       // a Bomb's to every living thing in its blast, on its floor or the ones next to it
inline constexpr float BOMB_DODGE_RADIUS = 3.5f;  // a unit or beast this near a lit Bomb runs from it (further from a bigger one)...
inline constexpr float BOMB_DODGE_RUN = 5.0f;     // ...to this far from it, and waits there till it has gone off
// Bombs of one kind planted together as one (a bomb's inventory menu: Plant 4 Together): a wooden door's worth of Bombs, a stone
// door's of Mega Bombs, an iron or crystal door's of Omega Bombs. The bundle blows as that many would, to building pieces and to
// living things.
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
    int item = 0;    // which kind (bombItems()); 0: the strongest it carries
};

// The Bomb's prop and item (tag bomb)
PropKind bombKind();
int bombItem();
// Every bomb item, weakest first (the Bomb, the Mega Bomb, the Omega Bomb), and the prop each is planted as
const std::vector<int>& bombItems();
bool isBombItem(int item);
PropKind bombKindOf(int item);   // bombKind() for an item that is no bomb
// Bombs of every kind in an inventory, and the strongest kind there (0 for none)
int bombsIn(const Inventory& inv);
int strongestBombIn(const Inventory& inv);
// Plants Bombs of a kind (0: the strongest it carries) from the unit's inventory at the spot (checked as a placed prop is): count of
// them together as one bundle (as many as it carries, if fewer), or NO_OBJECT
ObjectId plantBomb(World& w, const Terrain& t, ObjectId unit, float x, float z, int storey, int count = 1, int item = 0);
// Puts a Bomb (or another kind's prop) down at a spot for a faction, fuse lit, without a unit (the Debug Room's tests)
ObjectId placeBomb(World& w, const Terrain& t, int faction, float x, float z, int storey, PropKind kind = bombKind());
// Blows a Bomb up at once: the pieces it breaks
int blastBomb(World& w, ObjectId bomb);
// The building pieces a blast at this tile and floor would hit, reaching this many tiles from it
std::vector<ObjectId> blastPieces(World& w, int tx, int tz, int storey, float reach = BOMB_REACH);
void orderPlantBomb(World& w, ObjectId unit, float x, float z, int storey, int count = 1, int item = 0);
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
