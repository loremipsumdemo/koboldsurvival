#pragma once
#include <cmath>
#include <cstdint>
#include <functional>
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
inline constexpr int DUNGEON_LOBBY_SIZE = 2 * DUNGEON_LOBBY_RADIUS + 72;   // the meadow, and a ring of void round it where rocks float
inline constexpr int DUNGEON_HOARD_MOST = 1000000000;
inline constexpr float DUNGEON_PICKUP_REACH = 1.6f;   // loot this near the character is picked up
inline constexpr float DUNGEON_TREASURE_REACH = 3.5f; // the treasure this near ends the mission
inline constexpr float DUNGEON_PORTAL_REACH = 2.2f;   // standing this near the Portal starts its count
inline constexpr float DUNGEON_PORTAL_SECONDS = 3.0f; // the count, in real seconds
inline constexpr float DUNGEON_FLOOR_Y = 1.0f;       // the ground's height, above the water line (0)
inline constexpr int DUNGEON_BOMBS = 10;              // Bombs each run starts with
inline constexpr float DUNGEON_KEY_REACH = 1.8f;      // a locked door this near opens with a key
inline constexpr const char* ITEM_TAG_DUNGEON_KEY = "dungeon_key";

// Stone: a corridor tile closed by a stone wall piece, beside a door (the floor stays flat; the piece is a prop). Lava: a lava lake's
// tile, never walked. Pit: the floor of a sunken pit, DUNGEON_PIT_DEPTH under the rest, walked down into. Throne: the throne room's floor
enum class DungeonTile : uint8_t { Wall = 0, Room, Corridor, Hall, Stone, Lava, Pit, Throne };
inline constexpr float DUNGEON_PIT_DEPTH = 1.6f;
inline constexpr int DUNGEON_ESCAPE_FEATHERS = 1;   // the treasure gives this many Escape Feathers
inline constexpr const char* ITEM_TAG_ESCAPE_FEATHER = "escape_feather";
// What a room is: a plain one; one round a lava lake (a ledge two tiles wide all round it); a sunken pit of wild animals and bones (a
// ledge round it too); the throne room, where a boss sits before the throne
enum class DungeonRoomKind : uint8_t { Plain = 0, Lava, Pit, Throne, Start };

struct DungeonRect {
    int x = 0, z = 0, w = 0, h = 0;
};
struct DungeonRoom {
    std::vector<DungeonRect> rects;   // a base rectangle and its wings
    DungeonRect box;                  // round all of them
    int cx = 0, cz = 0;               // its cell
    float midX = 0.0f, midZ = 0.0f;   // the middle of its base rectangle
    DungeonRoomKind kind = DungeonRoomKind::Plain;
};
// Something put in the dungeon by key: a mob (mobs.txt key; boss for the throne room's), a prop (props.txt key), or someone lost
// down there who joins you when you walk up to them
struct DungeonThing {
    float x = 0.0f, z = 0.0f, yaw = 0.0f;
    std::string key;
    bool boss = false;
};
// A wall torch: on the floor tile beside a wall, facing away from the wall on that side (side as build.h's SIDE_DX / SIDE_DZ)
struct DungeonTorch {
    int x = 0, z = 0, side = 0;
};
struct DungeonLoot {
    float x = 0.0f, z = 0.0f;
    int item = 0, count = 1;
};
// A chest, barrel or crate standing against a room's wall with loot (and perhaps a key) in it: a party member walking up to it opens
// it and what it holds spills out beside it
struct DungeonStash {
    float x = 0.0f, z = 0.0f, yaw = 0.0f;
    std::string key;   // its prop
    std::vector<DungeonLoot> items;   // where each lies is unused: all of it is in the stash
};
// A locked door across a corridor: alongX when the corridor runs east to west (its walls are north and south of it)
struct DungeonDoor {
    int x = 0, z = 0;
    bool alongX = true;
};

// The kinds of dungeon: DUNGEON_KINDS of them, each with its own rules for rooms, corridors and what fills them (dungeon.cpp's
// STYLES), each shown by the color of one of the 16 colored factions (dungeonKindFaction) on the Lobby's Portal. Every kind has the
// same treasure hall (the way out), wherever it lies.
inline constexpr int DUNGEON_KINDS = 16;
inline constexpr int dungeonKindFaction(int kind) { return 100 + ((kind % DUNGEON_KINDS) + DUNGEON_KINDS) % DUNGEON_KINDS; }
const char* dungeonKindNameKey(int kind);   // its name's language key
inline constexpr long long DUNGEON_REGEN_SECONDS = 300;   // a new dungeon can be made once in this many real seconds

// Stuck on the ground's shape: a unit sent somewhere that has got no nearer (by a tile) for DUNGEON_STUCK_SECONDS while staying within
// 2 tiles of where that began. It may be still, or jittering to and fro (path: how far it walked meanwhile). step() is true once per
// such spell; any headway, a new goal or leaving the spot starts a new one.
inline constexpr float DUNGEON_STUCK_SECONDS = 8.0f;
inline constexpr float DUNGEON_WANDER_SECONDS = 20.0f;   // ...and going back and forth: no nearer by 2 tiles in this long, however far it walks
enum class DungeonStuckKind { None, Still, Jitter, BackAndForth, Switching, Idle };
struct DungeonStuckWatch {
    // The short watch: within 2 tiles of (ax, az), no nearer by a tile
    float ax = -1e9f, az = -1e9f, best = 1e9f, path = 0.0f, px = 0.0f, pz = 0.0f, seconds = 0.0f, gx = -1e9f, gz = -1e9f;
    bool noticed = false;
    // The long watch: the nearest it has come to the goal, wherever it walks; and the two ends of its swing meanwhile
    float wBest = 1e9f, wSeconds = 0.0f, wPath = 0.0f, nearX = 0.0f, nearZ = 0.0f, farX = 0.0f, farZ = 0.0f, farD = 0.0f;
    bool wNoticed = false;
    DungeonStuckKind step(float x, float z, float goalX, float goalZ, float dt) {
        auto dist = [](float x0, float z0, float x1, float z1) { return std::sqrt((x0 - x1) * (x0 - x1) + (z0 - z1) * (z0 - z1)); };
        const float d = dist(x, z, goalX, goalZ);
        if (d < 1.6f) {
            seconds = wSeconds = 0.0f;
            wBest = 1e9f;
            return DungeonStuckKind::None;
        }
        const float moved = dist(x, z, px, pz);
        // A goal more than 3 tiles from the last is a new errand: both watches start again
        if (dist(goalX, goalZ, gx, gz) > 3.0f) {
            wBest = 1e9f;
            gx = goalX;
            gz = goalZ;
        }
        if (d < wBest - 2.0f) {
            wBest = d;
            wSeconds = wPath = 0.0f;
            nearX = farX = x;
            nearZ = farZ = z;
            farD = d;
            wNoticed = false;
        } else {
            wSeconds += dt;
            wPath += moved;
            if (d > farD) {
                farD = d;
                farX = x;
                farZ = z;
            }
        }
        DungeonStuckKind out = DungeonStuckKind::None;
        if (dist(x, z, ax, az) > 2.0f || d < best - 1.0f || dist(goalX, goalZ, gx, gz) > 0.5f) {
            ax = x;
            az = z;
            best = d;
            path = 0.0f;
            seconds = 0.0f;
            noticed = false;
        } else {
            path += moved;
            seconds += dt;
            if (seconds >= DUNGEON_STUCK_SECONDS && !noticed) {
                noticed = true;
                out = path > 2.0f ? DungeonStuckKind::Jitter : DungeonStuckKind::Still;
            }
        }
        px = x;
        pz = z;
        if (out == DungeonStuckKind::None && wSeconds >= DUNGEON_WANDER_SECONDS && !wNoticed && wPath > 6.0f) {
            wNoticed = true;
            out = DungeonStuckKind::BackAndForth;
        }
        return out;
    }
};
struct DungeonPlan {
    int mission = 1;
    uint32_t seed = 0;
    int kind = 0;
    int hallX = DUNGEON_SIZE / 2, hallZ = DUNGEON_SIZE / 2;   // the treasure hall's middle tile
    int size = DUNGEON_SIZE;
    std::vector<uint8_t> tiles;   // DungeonTile, z * size + x
    std::vector<DungeonRoom> rooms;
    std::vector<DungeonTorch> torches;
    std::vector<DungeonLoot> loot;        // what lies loose on the floor: little, at dead ends and in a few rooms
    std::vector<DungeonStash> stashes;    // the rest of it, in chests and barrels, and most of the keys
    std::vector<DungeonDoor> doors;
    std::vector<std::pair<int, int>> mushrooms;   // glowing mushrooms, on corridor tiles beside the rock
    std::vector<DungeonThing> mobs;       // foes, and the pits' wild animals, and the throne room's boss
    std::vector<DungeonThing> props;      // wagons and wheelbarrows left about, bones in the pits, glowing rocks in the lava, the throne
    std::vector<DungeonThing> recruits;   // the lost, waiting to be found
    float spawnX = 0.0f, spawnZ = 0.0f, spawnYaw = 0.0f;
    float treasureX = 0.0f, treasureZ = 0.0f;
    float bossX = -1.0f, bossZ = -1.0f;   // the throne room's boss, where it waits (-1: no throne room)
    DungeonTile at(int x, int z) const {
        return x >= 0 && z >= 0 && x < size && z < size ? (DungeonTile)tiles[(size_t)z * size + x] : DungeonTile::Wall;
    }
    bool open(int x, int z) const {
        const DungeonTile t = at(x, z);
        return t != DungeonTile::Wall && t != DungeonTile::Stone && t != DungeonTile::Lava;
    }
    bool rock(int x, int z) const { return at(x, z) == DungeonTile::Wall; }
};

// A dungeon of this kind for this mission (1 and up) from this seed, with its torches, doors, mushrooms and loot. progress (if
// given) is told how far it has got, 0 to 1. Every dungeon it makes can be won: its keys are laid so the way to the treasure always
// opens (dungeonProblems checks it), never by making dungeons until one works.
// scale: how big, DUNGEON_SCALES of them (0 small, about two minutes to the treasure; 1 middling, two and a half; 2 large, five): the
// rooms fill only the first DUNGEON_SCALE_CELLS[scale] cells across and down of the 16 by 16 grid, the rest stays rock
inline constexpr int DUNGEON_SCALES = 3;
inline constexpr int DUNGEON_SCALE_CELLS[DUNGEON_SCALES] = { 6, 10, 16 };
inline const char* dungeonScaleNameKey(int scale) {
    static const char* KEYS[DUNGEON_SCALES] = { "UILABEL_DUNGEON_SCALE_SMALL", "UILABEL_DUNGEON_SCALE_MIDDLING", "UILABEL_DUNGEON_SCALE_LARGE" };
    return KEYS[scale < 0 ? 0 : scale >= DUNGEON_SCALES ? DUNGEON_SCALES - 1 : scale];
}
DungeonPlan makeDungeon(int mission, uint32_t seed, int kind, int scale, const std::function<void(float)>& progress = {});
// The Debug Room's Dungeon scene (docs/debug-room.md): the generator's own pieces set out side by side on one map, each with walks for
// units to make through it. Pairs: 128 pairs of rooms of every kind joined by a passage (short or long, straight or round a corner,
// with doors or without). Crossings: 64 meetings of three or four ways (a room, or corridors with no room, in the middle). Special:
// 64 of the rest (the throne room as a dead end, lava, pit and pillared rooms between two others, the treasure hall with and without
// its ring corridor, the start chamber, a door corridor with a dead end off it).
enum class DungeonPieceSet { Pairs, Crossings, Special };
inline constexpr int DUNGEON_PIECES_SIZE = 768;
struct DungeonWalk {
    float fromX = 0.0f, fromZ = 0.0f, toX = 0.0f, toZ = 0.0f;
    int piece = 0;
    std::string what;
};
DungeonPlan makeDungeonPieces(DungeonPieceSet set, uint32_t seed, std::vector<DungeonWalk>& walks);// What keeps a dungeon from being won, or a room from ever being reached (empty: none). The party starts with DUNGEON_BOMBS Bombs and
// picks up every key it can get to; any key opens any locked door, and four Bombs break one.
std::vector<std::string> dungeonProblems(const DungeonPlan& p);
// Its ground: the walls risen in rock, under the black sky of the abyss theme
std::shared_ptr<const ChunkSource> dungeonChunkSource(std::shared_ptr<const DungeonPlan> plan);
// The Dungeon Lobby's ground: the meadow, its pool, and nothing round it
std::shared_ptr<const ChunkSource> dungeonLobbySource();
// Where the Lobby's things stand: its middle, the pool's middle and size
inline constexpr float DUNGEON_LOBBY_MID = DUNGEON_LOBBY_SIZE * 0.5f;
inline constexpr float DUNGEON_POOL_X = DUNGEON_LOBBY_MID - 16.0f, DUNGEON_POOL_Z = DUNGEON_LOBBY_MID + 5.0f;
inline constexpr float DUNGEON_POOL_RX = 6.0f, DUNGEON_POOL_RZ = 4.5f;
bool dungeonLobbyGrass(int x, int z);   // a tile of the meadow (not the pool)
// The Lobby's fixed pieces (tiles): the cottage north-east of the camp, its door to the south; the sheep pen south-east, its fence
// on the border tiles of the box and its gate (shut) in the middle of the north side; the Portal near the north edge, facing the camp.
// The cottage's tiles and the pen's fence are unwalkable ground, so the sheep stay in
inline constexpr int DUNGEON_LOBBY_M = DUNGEON_LOBBY_SIZE / 2;
inline constexpr int DUNGEON_COTTAGE_X0 = DUNGEON_LOBBY_M + 11, DUNGEON_COTTAGE_Z0 = DUNGEON_LOBBY_M - 15, DUNGEON_COTTAGE_SIDE = 4;
inline constexpr int DUNGEON_PEN_X0 = DUNGEON_LOBBY_M + 7, DUNGEON_PEN_Z0 = DUNGEON_LOBBY_M + 8;
inline constexpr int DUNGEON_PEN_X1 = DUNGEON_LOBBY_M + 16, DUNGEON_PEN_Z1 = DUNGEON_LOBBY_M + 15;
inline constexpr int DUNGEON_PEN_GATE_X = DUNGEON_LOBBY_M + 11;   // the gate's segment runs from this tile's middle to the next one's
// The marble pillars round the rim: DUNGEON_PILLARS of them, evenly round, this far from the middle
inline constexpr int DUNGEON_PILLARS = 24;
inline constexpr float DUNGEON_PILLAR_RING = DUNGEON_LOBBY_RADIUS - 1.5f;
inline void dungeonPillarTile(int i, int& x, int& z) {
    const float a = (float)i / (float)DUNGEON_PILLARS * 6.2831853f;
    x = (int)std::floor(DUNGEON_LOBBY_MID + std::cos(a) * DUNGEON_PILLAR_RING);
    z = (int)std::floor(DUNGEON_LOBBY_MID + std::sin(a) * DUNGEON_PILLAR_RING);
}
inline constexpr float DUNGEON_PORTAL_X = DUNGEON_LOBBY_MID + 0.5f, DUNGEON_PORTAL_Z = DUNGEON_LOBBY_MID - 24.5f;
// The Frayed Bazaar: the Frayed Merchant's shop, north-west of the camp, off to the side of the way to the Portal, its front to the south;
// he stands beside it, and a fountain plays in front of it
inline constexpr float DUNGEON_BAZAAR_X = DUNGEON_LOBBY_MID - 11.0f, DUNGEON_BAZAAR_Z = DUNGEON_LOBBY_MID - 21.0f;
inline constexpr float DUNGEON_FOUNTAIN_X = DUNGEON_BAZAAR_X, DUNGEON_FOUNTAIN_Z = DUNGEON_BAZAAR_Z + 6.0f;
inline constexpr float DUNGEON_MERCHANT_X = DUNGEON_BAZAAR_X + 3.2f, DUNGEON_MERCHANT_Z = DUNGEON_BAZAAR_Z + 2.0f;
inline constexpr int DUNGEON_HOUSE_MOST = 256;   // units the House keeps
// Units that go into a dungeon at once: the first of the party (the leader) and the next ones; the rest go into the House as the
// Portal takes the party. Anyone found down there past this many goes to the House too, and is there when the party is back.
inline constexpr int DUNGEON_PARTY_MOST = 16;   // more kills the balance
// The Frayed Merchant, who keeps the Frayed Bazaar: made again each time the Lobby is entered, never saved
struct FrayedMerchant {};
inline constexpr int DUNGEON_LOBBY_LAYOUT = 5;  // bumped when the Lobby's fixed pieces change: an older Lobby is made again
inline bool dungeonLobbyBlocked(int x, int z) {
    if (x >= DUNGEON_COTTAGE_X0 && x < DUNGEON_COTTAGE_X0 + DUNGEON_COTTAGE_SIDE && z >= DUNGEON_COTTAGE_Z0 && z < DUNGEON_COTTAGE_Z0 + DUNGEON_COTTAGE_SIDE) return true;
    // The Bazaar's stall (4.8 by 2.2, its back at -0.9) and the fountain's basin
    const float tx = (float)x + 0.5f, tz = (float)z + 0.5f;
    if (std::abs(tx - DUNGEON_BAZAAR_X) < 2.6f && tz > DUNGEON_BAZAAR_Z - 1.1f && tz < DUNGEON_BAZAAR_Z + 1.4f) return true;
    if ((tx - DUNGEON_FOUNTAIN_X) * (tx - DUNGEON_FOUNTAIN_X) + (tz - DUNGEON_FOUNTAIN_Z) * (tz - DUNGEON_FOUNTAIN_Z) < 1.6f * 1.6f) return true;
    for (int i = 0; i < DUNGEON_PILLARS; ++i) {
        int px = 0, pz = 0;
        dungeonPillarTile(i, px, pz);
        if (x == px && z == pz) return true;
    }
    const bool inBox = x >= DUNGEON_PEN_X0 && x <= DUNGEON_PEN_X1 && z >= DUNGEON_PEN_Z0 && z <= DUNGEON_PEN_Z1;
    return inBox && (x == DUNGEON_PEN_X0 || x == DUNGEON_PEN_X1 || z == DUNGEON_PEN_Z0 || z == DUNGEON_PEN_Z1);
}

// Dungeon Mode's state, a World resource. In the Lobby it is saved with the game (the save's dungeon line).
struct DungeonState {
    bool on = false;
    bool inRun = false;           // in a dungeon; false: in the Lobby
    int mission = 1;              // the next mission (in a run: this one)
    long long bestScore = 0;      // the best one mission has scored
    long long totalScore = 0;     // every mission's added up
    int done = 0;                 // missions finished
    int layout = 0;               // the Lobby's DUNGEON_LOBBY_LAYOUT when it was made
    // The dungeon the Portal leads to: made from this seed and kind each time it is entered (0: none yet; the first entry picks one).
    // A new one (the Portal's right-click) can be made once in DUNGEON_REGEN_SECONDS: madeAt is when, in real seconds since 1970.
    uint32_t seed = 0;
    int kind = 0;
    int scale = 2;                // its size (DUNGEON_SCALES), picked with the seed
    long long madeAt = 0;
    // Fog of war: the tiles of the Portal's dungeon seen so far (size by size, non-zero seen; empty: none). Kept while the Portal leads
    // to the same dungeon (leaving and going back in, a fall, an Escape Feather, a save), wiped when it leads to another (a new one
    // made, a mission won): seenSeed and seenKind say whose it is.
    std::vector<uint8_t> seen;
    uint32_t seenSeed = 0;
    int seenKind = -1;
    int seenScale = -1;
    // In a run
    double startClock = 0.0;
    long long lootWorth = 0;
    std::map<int, int> loot;      // what was picked up: item, count
    bool reached = false;         // the treasure: the mission is over
    std::map<int, int> reward;    // what the treasure gave besides its gold (Bombs of every kind, Escape Feathers, the boss's drop)
    long long score = 0, treasureWorth = 0, quickBonus = 0;
    int seconds = 0;              // real seconds it took at x1
};
// The save's dungeon line, and reading it back
std::string dungeonStateText(const DungeonState& d);
// The fog of war's seen tiles as text and back: runs, unseen first, ',' between ("-": none)
std::string dungeonSeenText(const std::vector<uint8_t>& seen);
std::vector<uint8_t> dungeonSeenFromText(const std::string& text);
bool dungeonStateFromText(const std::string& text, DungeonState& d);
// The treasure's worth for a mission, and the bonus for reaching it in this many real seconds at x1
long long dungeonTreasureWorth(int mission);
long long dungeonQuickBonus(int mission, int seconds);
