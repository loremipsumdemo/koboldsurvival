#pragma once
#include <functional>
#include <unordered_map>
#include <vector>
#include "building.h"
#include "ecs.h"
#include "props.h"
#include "terrain.h"

struct Inventory;

// Bombs (docs/bombs-and-raiding.md). Three kinds, each an item made at a Bomb Machine from Sulfur and Stone and a prop it is planted
// as (props.txt's bomb:item:power:reach flag): the Bomb (2 Sulfur, 1 Stone; tag bomb, the one NPC raiders make and carry), the Mega
// Bomb (4 and 2: twice a Bomb's power, reaching 2 tiles) and the Omega Bomb (6 and 3: three times, reaching 2.5). Sulfur is smelted
// at a Forge from Sulfur Ore, mined from a Sulfur Deposit (props.txt). Planting one picks a spot with the checks placing a prop has (a
// free spot, on the ground or a finished floor), and **one bomb to a tile**: bombs are never stacked. Several bombs whose blasts
// reach a piece, each on its own tile, break it faster than one after another (the three tiles in front of a door all reach it).
// The unit carrying them walks to each spot it was sent to in turn and plants one there (PlantBomb), and the item leaves its
// inventory then. The bombs one order plants are lit together once the last is down (BombLaid till then), so they go off together
// and the planter never stands among lit ones. Everyone plants by these rules: a player's clicks, NPC raiders (raid.cpp) and the
// Debug Room's tests all send a unit with the bombs (orderPlantBomb), never to more spots than it carries bombs for; a bomb put
// down without a unit (placeBomb: the Developer panel, a level) goes only where a planted one could. A planted bomb is owned by
// the planter's faction, flickers red while its fuse burns, and then blows up:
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
inline constexpr int BOMB_ORDER_SPOTS = 16;       // the most spots one order to plant holds

// Running from lit Bombs (bombs.cpp): to a spot clear of every lit one's reach where there is one, and no work is picked up
// meanwhile; a unit already planting waits there till the bomb has gone off. Units of yours under an order of yours stay put.
// Not saved.
// A piece a Bomb hurt: it does not mend by itself (claims.cpp) for BOMB_NO_MEND_HOURS game hours after the last one, so a siege
// adds up. Not saved.
inline constexpr double BOMB_NO_MEND_HOURS = 1.0;
struct BombStruck {
    double hours = BOMB_NO_MEND_HOURS;
};
struct BombDodge {
    ObjectId bomb = NO_OBJECT;   // the nearest lit one when it ran: it waits till that has gone off
    Vec2 to{ 0.0f, 0.0f };       // where it runs to (it runs again if a bomb lit since reaches there)
};

// On a planted Bomb: the fuse left, in seconds. Not saved: a Bomb loaded from a save gets a whole fuse.
struct Fuse {
    float left = BOMB_FUSE_SECONDS;
};
// On a Bomb planted by an order with more spots to go: not lit yet. It is lit with the others once the order's last is down, or
// as soon as the planter has no order to plant (sent elsewhere, out cold, gone): bombSystem looks once a second. Not saved.
struct BombLaid {
    ObjectId planter = NO_OBJECT;
};
// One spot of an order to plant: one bomb of this kind there
struct BombSpot {
    float x = 0.0f, z = 0.0f;
    int storey = 0;
    int item = 0;   // which kind (bombItems()); 0: the strongest it carries
};
// An order to plant Bombs a unit carries, one on each spot in turn (the first of `spots` next). Ended by any other order, or once
// the last is planted. Not saved.
struct PlantBomb {
    std::vector<BombSpot> spots;
    float waited = 0.0f;   // on the way to the first spot
    bool sent = false;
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
// Plants one Bomb of a kind (0: the strongest it carries) from the unit's inventory at the spot (checked as a placed prop is, one
// to a tile), lit unless `lit` is false (then BombLaid: lit with the rest of its order), or NO_OBJECT
ObjectId plantBomb(World& w, const Terrain& t, ObjectId unit, float x, float z, int storey, int item = 0, bool lit = true);
// Puts a Bomb (or another kind's prop) down at a spot for a faction (none if below 0), fuse lit, without a unit (the Developer
// panel, a level, and the Debug Room's tests of the blast itself), or NO_OBJECT where a planted one could not go (a bomb already
// on the tile, among others): the same rules as planting
ObjectId placeBomb(World& w, const Terrain& t, int faction, float x, float z, int storey, PropKind kind = bombKind());
// Blows a Bomb up at once: the pieces it breaks
int blastBomb(World& w, ObjectId bomb);
// The building pieces a blast at this tile and floor would hit, reaching this many tiles from it
std::vector<ObjectId> blastPieces(World& w, int tx, int tz, int storey, float reach = BOMB_REACH);
// Sends the unit to plant one bomb of a kind (0: the strongest it carries) at the spot. With `more`, after the spots it was already
// sent to (up to BOMB_ORDER_SPOTS); otherwise as a new order in place of any other. False when the tile is already some order's
// spot (one bomb to a tile), the order is full, or it would be sent to more spots than it carries bombs for (of that kind, or in
// all): the limits a player's clicks have, for everyone who plants (players, NPC raiders, the Debug Room's tests).
bool orderPlantBomb(World& w, ObjectId unit, float x, float z, int storey, int item = 0, bool more = false);
// Whether a Bomb may be put down here: a free spot (nothing's footprint in the way, no Bomb on the tile) on open ground or a
// finished floor
bool bombSpotOk(World& w, const Terrain& t, float x, float z, int storey);
// Whether a bomb (lit or laid) is on this tile and floor
bool bombOnTile(World& w, float x, float z, int storey);
// Whether a blast at this tile and floor, reaching this far, hits the piece (blastPieces' rule: its tile nearest the blast's within
// reach, on the floors a blast reaches)
bool blastReaches(World& w, ObjectId piece, int tx, int tz, int storey, float reach);
// Where bombs of this reach may go to blast a piece, as a player picks them, one to a tile: free spots (bombSpotOk: no bomb on the
// tile, nothing in the way) on the piece's floor whose blast reaches it and that a unit of `faction` at `from` can walk to (looked
// at on the ground floor): never a tile behind the piece, inside the house whose door it is, that is only got to through the piece
// itself or a door locked to that faction (any locked door when it is -1); and not a tile some unit is already sent to unless
// `ordered`. At most `most`, the best first: the nearest to `from`, a tile straight beside the piece before a slantwise one or one
// further out, plus `score` if given (lower first). NPC raiders pick their spots by it.
std::vector<Vec2> bombSpotsReaching(World& w, const Terrain& t, ObjectId piece, float reach, Vec2 from, int most, bool ordered = false,
                                    const std::function<float(Vec2)>& score = nullptr, int faction = -1);
// The damage on its way to a piece: bombs lit or laid whose blast reaches it, and the spots units are sent to plant at that will
// (a spot's bomb taken as the strongest its planter carries)
double bombDamageComing(World& w, ObjectId piece);
// Whether some unit's order to plant has a spot on this tile and floor (not planted yet)
bool bombSpotOrdered(World& w, float x, float z, int storey);
// How many spots of the unit's order to plant are for this kind of bomb (0 for every kind)
int bombSpotsOrdered(World& w, ObjectId unit, int item = 0);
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
