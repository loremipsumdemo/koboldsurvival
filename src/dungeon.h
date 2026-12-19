#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "chunk_source.h"

// Dungeon Mode (docs/dungeon-mode.md): one character goes through a generated dungeon in the dark to the treasure at its middle, and
// between missions lives in the Dungeon Lobby.
//  - A dungeon is DUNGEON_SIZE tiles each way, new each run (made from a seed picked at random): a 16 by 16 grid of cells, most holding a room (a rectangle with up to three wings: L, T, U, Z and cross shapes), joined to the rooms
//    beside them by corridors 3 tiles wide, with a few extra loops. Its walls are the ground itself, raised steep in bare rock; wall
//    torches hang along them and glowing mushrooms grow along the corridors. The treasure hall is a round hall at the middle, and the
//    way in is a corridor dug in from an edge.
//  - Some corridors are closed by a wall line across them: stone wall pieces either side of a locked Wood Door (never a stone
//    door), and a stone block on the rock at each end, so no gap shows where the line meets the sloping rock. Dungeon Keys
//    lie about the dungeon: any key opens any door (walking up to it with one uses it up). Each run also brings DUNGEON_BOMBS Bombs,
//    which blow a door open (four break one).
//  - Loot lies all over it, in rooms and corridors; walking over it picks it up. Reaching the treasure ends the mission: its score is
//    the loot's worth plus the treasure's (more each mission) plus a bonus for being quick.
//  - The Dungeon Lobby is a round meadow DUNGEON_LOBBY_RADIUS tiles across the middle, with an oasis pool and trees, lit as by a
//    spotlight in the dark: all of it is your claim. It keeps what you build, and is saved between missions. Its campfire and storage
//    props are for show; the Hoard chest holds everything you have (up to DUNGEON_HOARD_MOST of each item). The Portal takes you to
//    the next dungeon.
inline constexpr int DUNGEON_SIZE = 256;
inline constexpr int DUNGEON_CELL = 16;            // the grid a room is placed in
inline constexpr int DUNGEON_HALL_RADIUS = 8;      // the treasure hall at the middle
inline constexpr float DUNGEON_WALL_HEIGHT = 2.4f; // how high the rock of a wall rises: a door's height
inline constexpr int DUNGEON_LOBBY_RADIUS = 32;
inline constexpr int DUNGEON_LOBBY_SIZE = 2 * DUNGEON_LOBBY_RADIUS + 16;
inline constexpr int DUNGEON_HOARD_MOST = 1000000000;
inline constexpr float DUNGEON_PICKUP_REACH = 1.6f;   // loot this near the character is picked up
inline constexpr float DUNGEON_TREASURE_REACH = 3.5f; // the treasure this near ends the mission
inline constexpr float DUNGEON_PORTAL_REACH = 2.2f;   // standing this near the Portal starts its count
inline constexpr float DUNGEON_PORTAL_SECONDS = 3.0f; // the count, in real seconds
inline constexpr float DUNGEON_FLOOR_Y = 1.0f;       // the ground's height, above the water line (0)
inline constexpr int DUNGEON_BOMBS = 10;              // Bombs each run starts with
inline constexpr float DUNGEON_KEY_REACH = 1.8f;      // a locked door this near opens with a key
inline constexpr const char* ITEM_TAG_DUNGEON_KEY = "dungeon_key";

// Stone: a corridor tile closed by a stone wall piece, beside a door (the floor stays flat; the piece is a prop)
enum class DungeonTile : uint8_t { Wall = 0, Room, Corridor, Hall, Stone };

struct DungeonRect {
    int x = 0, z = 0, w = 0, h = 0;
};
struct DungeonRoom {
    std::vector<DungeonRect> rects;   // a base rectangle and its wings
    DungeonRect box;                  // round all of them
    int cx = 0, cz = 0;               // its cell
    float midX = 0.0f, midZ = 0.0f;   // the middle of its base rectangle
};
// A wall torch: on the floor tile beside a wall, facing away from the wall on that side (side as build.h's SIDE_DX / SIDE_DZ)
struct DungeonTorch {
    int x = 0, z = 0, side = 0;
};
struct DungeonLoot {
    float x = 0.0f, z = 0.0f;
    int item = 0, count = 1;
};
// A locked door across a corridor: alongX when the corridor runs east to west (its walls are north and south of it)
struct DungeonDoor {
    int x = 0, z = 0;
    bool alongX = true;
};

struct DungeonPlan {
    int mission = 1;
    uint32_t seed = 0;
    int size = DUNGEON_SIZE;
    std::vector<uint8_t> tiles;   // DungeonTile, z * size + x
    std::vector<DungeonRoom> rooms;
    std::vector<DungeonTorch> torches;
    std::vector<DungeonLoot> loot;
    std::vector<DungeonDoor> doors;
    std::vector<std::pair<int, int>> mushrooms;   // glowing mushrooms, on corridor tiles beside the rock
    float spawnX = 0.0f, spawnZ = 0.0f, spawnYaw = 0.0f;
    float treasureX = 0.0f, treasureZ = 0.0f;
    DungeonTile at(int x, int z) const {
        return x >= 0 && z >= 0 && x < size && z < size ? (DungeonTile)tiles[(size_t)z * size + x] : DungeonTile::Wall;
    }
    bool open(int x, int z) const { const DungeonTile t = at(x, z); return t != DungeonTile::Wall && t != DungeonTile::Stone; }
    bool rock(int x, int z) const { return at(x, z) == DungeonTile::Wall; }
};

// A dungeon for this mission (1 and up) from this seed, with its torches, doors, mushrooms and loot
DungeonPlan makeDungeon(int mission, uint32_t seed);
// Its ground: the walls risen in rock, under the black sky of the abyss theme
std::shared_ptr<const ChunkSource> dungeonChunkSource(std::shared_ptr<const DungeonPlan> plan);
// The Dungeon Lobby's ground: the meadow, its pool, and nothing round it
std::shared_ptr<const ChunkSource> dungeonLobbySource();
// Where the Lobby's things stand: its middle, the pool's middle and size
inline constexpr float DUNGEON_LOBBY_MID = DUNGEON_LOBBY_SIZE * 0.5f;
inline constexpr float DUNGEON_POOL_X = DUNGEON_LOBBY_MID - 16.0f, DUNGEON_POOL_Z = DUNGEON_LOBBY_MID + 5.0f;
inline constexpr float DUNGEON_POOL_RX = 6.0f, DUNGEON_POOL_RZ = 4.5f;
bool dungeonLobbyGrass(int x, int z);   // a tile of the meadow (not the pool)

// Dungeon Mode's state, a World resource. In the Lobby it is saved with the game (the save's dungeon line).
struct DungeonState {
    bool on = false;
    bool inRun = false;           // in a dungeon; false: in the Lobby
    int mission = 1;              // the next mission (in a run: this one)
    long long bestScore = 0;      // the best one mission has scored
    long long totalScore = 0;     // every mission's added up
    int done = 0;                 // missions finished
    // In a run
    double startClock = 0.0;
    long long lootWorth = 0;
    std::map<int, int> loot;      // what was picked up: item, count
    bool reached = false;         // the treasure: the mission is over
    long long score = 0, treasureWorth = 0, quickBonus = 0;
    int seconds = 0;              // real seconds it took at x1
};
// The save's dungeon line, and reading it back
std::string dungeonStateText(const DungeonState& d);
bool dungeonStateFromText(const std::string& text, DungeonState& d);
// The treasure's worth for a mission, and the bonus for reaching it in this many real seconds at x1
long long dungeonTreasureWorth(int mission);
long long dungeonQuickBonus(int mission, int seconds);
