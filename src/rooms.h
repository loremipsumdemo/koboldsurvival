#pragma once
// Rooms: what a faction's buildings hold, room by room. A room is a stretch of finished floor on one storey, closed all round by
// walls and doors (nowhere open to the outside or to a missing floor), with at least one way in: a door, or for an upper storey a
// ladder or stairs coming up into it. What it is for comes from what stands in it:
//  - a Forge: a forge; a Stove: a kitchen; a Water Pump: a bath;
//  - beds or bedrolls: a bedroom (one or two) or barracks (three or more);
//  - a crafting bench (weapons, armor, ammo, a Bomb Machine): a workshop; a Research Table: a study; a Training Dummy: a training room;
//  - barrels, stockpiles and other stores only: a storeroom;
//  - a table and seats, at least 5 by 5: a great hall;
//  - nothing of these: a hall (at least 5 by 5), a hallway (one tile wide), or an empty room.
// A room is lit when a light stands in it (a torch, a fire) or a Wall Torch hangs on a wall facing into it.
// Nothing here is saved: rooms are found again whenever they are asked for (base_design's tests, and later the game's own panels).
#include <string>
#include <vector>
#include "ecs.h"

enum class RoomKind { Empty, Hallway, Hall, GreatHall, Storeroom, Bedroom, Barracks, Kitchen, Forge, Bath, Workshop, Study, Training };

struct Room {
    RoomKind kind = RoomKind::Empty;
    int storey = 0;
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;   // the box round its tiles
    int tiles = 0;
    int doors = 0;                        // doors in its walls (and ladders or stairs coming up into it)
    int beds = 0, stores = 0;
    bool lit = false;
};

// The rooms of a faction's buildings, every storey. Open stretches (a yard, a half-built building) are not rooms
std::vector<Room> roomsOf(World& w, int faction);
// Its name's language key (UILABEL_ROOM_*)
const char* roomKindKey(RoomKind k);
// "2 bedrooms, 1 kitchen, ...": a line for the tests' notes
std::string roomSummary(const std::vector<Room>& rooms);
