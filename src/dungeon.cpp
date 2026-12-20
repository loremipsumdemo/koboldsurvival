#include "dungeon.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <random>
#include <sstream>
#include "biome.h"
#include "build.h"
#include "commerce.h"
#include "game_tables.h"
#include "props.h"
#include "items.h"
#include "map_theme.h"
#include "surface_tiles.h"

namespace {

// The dungeon's own numbers: the same mission always makes the same dungeon, on any machine
struct DRand {
    std::mt19937 gen;
    explicit DRand(uint32_t seed) : gen(seed) {}
    int below(int n) { return n <= 1 ? 0 : (int)(gen() % (uint32_t)n); }
    double unit() { return (double)(gen() >> 8) / (double)(1u << 24); }
    bool chance(double p) { return unit() < p; }
};

constexpr int GRID = DUNGEON_SIZE / DUNGEON_CELL;   // 16
constexpr int PAD = 2;

struct Shape {
    std::vector<DungeonRect> rects;
    int w = 0, h = 0;
    float midX = 0.0f, midZ = 0.0f;
};

// The kinds of dungeon (dungeon.h DUNGEON_KINDS): each kind's rules for what the generator makes. Every kind keeps the same pieces
// (a grid of rooms joined by 3-wide corridors, the same round treasure hall, a way in from an edge), so every kind is won the same way.
struct Style {
    const char* nameKey;
    double emptyCell;   // the chance a cell of the grid has no room
    double sizeShift;   // added to the roll for a room's size: below 0 smaller rooms, above 0 bigger
    int mostWings;      // 0 to 3 wings on a room
    double loops;       // the chance of an extra corridor between rooms side by side (0: a maze, one way between any two rooms)
    int lava, pits;     // lava lakes and sunken pits, before the more each mission brings
    double doors;       // the chance a long straight corridor is closed by a locked door
    double foes;        // the share of plain rooms with foes in them
    bool caves;         // rooms are ragged: alcoves dug out of their sides
    bool pillars;       // big plain rooms have rows of stone pillars
    bool mirror;        // the east half is the west half mirrored, the treasure hall on the line between
    bool ring;          // a corridor runs right round the treasure hall
    int carts;          // wagons and wheelbarrows left about
    int spareKeys;      // keys besides one for each door
};
// In the order of dungeonKindFaction: kind k is shown in the color of faction 100 + k
const Style STYLES[DUNGEON_KINDS] = {
    // name key                     empty  size  wings loops lava pits doors foes  caves  pillars mirror ring  carts keys
    { "DUNGEON_KIND_EMBER",          0.15,  0.10, 3,    0.08, 6,   0,   0.30, 0.40, false, false,  false, false, 2,    3 },   // Ember Forge: lava everywhere
    { "DUNGEON_KIND_SOLAR",          0.25,  0.30, 3,    0.10, 1,   1,   0.25, 0.40, false, true,   false, false, 3,    3 },   // Sun Halls: great pillared halls
    { "DUNGEON_KIND_AMBER",          0.30, -0.20, 1,    0.04, 1,   1,   0.35, 0.40, false, false,  false, false, 12,   3 },   // Amber Mines: small rooms, long tunnels, carts
    { "DUNGEON_KIND_DAWN",           0.20,  0.00, 2,    0.08, 1,   1,   0.30, 0.40, false, false,  true,  false, 3,    3 },   // Dawn Chapels: east mirrors west
    { "DUNGEON_KIND_UMBER",          0.20,  0.00, 2,    0.10, 0,   4,   0.20, 0.55, true,  false,  false, false, 2,    3 },   // Umber Burrows: caves, pits of beasts
    { "DUNGEON_KIND_THICKET",        0.05, -0.30, 2,    0.30, 1,   1,   0.25, 0.45, false, false,  false, false, 4,    3 },   // Thicket Warren: crowded small rooms, many ways round
    { "DUNGEON_KIND_VERDANT",        0.15,  0.10, 3,    0.12, 1,   2,   0.20, 0.35, true,  false,  false, false, 2,    3 },   // Verdant Grotto: green caves
    { "DUNGEON_KIND_JADE",           0.15,  0.00, 2,    0.08, 1,   1,   0.75, 0.40, false, false,  false, false, 3,    6 },   // Jade Vaults: doors on most corridors
    { "DUNGEON_KIND_TIDAL",          0.15,  0.15, 2,    0.10, 0,   6,   0.25, 0.30, false, false,  false, false, 2,    3 },   // Tidal Cisterns: sunken pits
    { "DUNGEON_KIND_GLACIER",        0.45,  0.45, 3,    0.15, 1,   1,   0.25, 0.40, false, true,   false, false, 3,    3 },   // Glacier Galleries: few, huge rooms
    { "DUNGEON_KIND_ZEPHYR",         0.35,  0.00, 2,    0.10, 1,   1,   0.30, 0.40, false, false,  false, true,  3,    3 },   // Zephyr Ring: a ring round the hall
    { "DUNGEON_KIND_COBALT",         0.05, -0.15, 1,    0.00, 1,   1,   0.30, 0.35, false, false,  false, false, 2,    4 },   // Cobalt Labyrinth: a maze, no loops
    { "DUNGEON_KIND_MYSTIC",         0.20,  0.20, 2,    0.08, 1,   1,   0.30, 0.35, false, true,   true,  false, 2,    3 },   // Mystic Sanctum: mirrored and pillared
    { "DUNGEON_KIND_VEIL",           0.10, -0.25, 2,    0.12, 0,   3,   0.30, 0.60, true,  false,  false, false, 2,    3 },   // Veil Catacombs: crowded, haunted
    { "DUNGEON_KIND_GARNET",         0.20,  0.10, 2,    0.08, 4,   0,   0.50, 0.45, false, false,  false, true,  3,    4 },   // Garnet Keep: lava, doors and a ring
    { "DUNGEON_KIND_BLOSSOM",        0.15,  0.00, 3,    0.08, 2,   1,   0.30, 0.45, false, false,  false, false, 4,    3 },   // Blossom Gardens: the first kind, a bit of all
};

// How each kind looks: its rooms', corridors' and rock's ground, the color of its light, what holds its loot, and the things left
// standing about in its rooms (all props.txt keys)
struct DungeonLook {
    Biome floor, corridor, wall;
    uint32_t light;          // the light's color (MapTheme::lightColor)
    const char* stash[2];    // what holds its loot: the first most often
    const char* scenery[4];  // what stands against its rooms' walls
};
const DungeonLook LOOKS[DUNGEON_KINDS] = {
    { Biome::Clay, Biome::Scree, Biome::CliffRock, 0xFF8A4A, { "Barrel", "LockedChest" }, { "Forge", "LavaRock", "Debris", "WeaponRack" } },              // Ember Forge
    { Biome::Desert, Biome::Road, Biome::CliffRock, 0xFFE7A0, { "LockedChest", "Barrel" }, { "MarblePillar", "DungeonFountain", "Bench", "StandingTorch" } },   // Sun Halls
    { Biome::AridSoil, Biome::Gravel, Biome::CliffRock, 0xFFC070, { "Barrel", "LockedChest" }, { "Ore", "SupportBeam", "Wheelbarrow", "Debris" } },        // Amber Mines
    { Biome::Sand, Biome::Road, Biome::CliffRock, 0xFFDCC8, { "LockedChest", "Barrel" }, { "Bench", "Flowers", "MarblePillar", "StandingTorch" } },         // Dawn Chapels
    { Biome::Clay, Biome::Scree, Biome::CliffRock, 0xC89868, { "Barrel", "LockedChest" }, { "Boneheap", "Boulder", "Mound", "Stump" } },                   // Umber Burrows
    { Biome::Forest, Biome::Floodplain, Biome::CliffRock, 0xC8E890, { "Barrel", "LockedChest" }, { "Sapling", "Stump", "Boulder", "Flowers" } },          // Thicket Warren
    { Biome::Grass, Biome::Forest, Biome::CliffRock, 0x90FFB0, { "Barrel", "LockedChest" }, { "GlowMushroom", "Mushroom", "Sapling", "Boulder" } },       // Verdant Grotto
    { Biome::Rock, Biome::Gravel, Biome::CliffRock, 0x98E0B8, { "LockedChest", "Barrel" }, { "WeaponRack", "ArmorStand", "Table", "MarblePillar" } },    // Jade Vaults
    { Biome::Silt, Biome::Beach, Biome::CliffRock, 0x80D8E8, { "Barrel", "LockedChest" }, { "DungeonFountain", "WaterTank", "Debris", "Boulder" } },     // Tidal Cisterns
    { Biome::Snow, Biome::FrozenClay, Biome::Snow, 0xC0F4FF, { "LockedChest", "Barrel" }, { "Boulder", "FloatingRockSmall", "DragonCrystal", "Debris" } },// Glacier Galleries
    { Biome::Gravel, Biome::Road, Biome::CliffRock, 0xB0D8FF, { "Barrel", "LockedChest" }, { "FloatingRockSmall", "FloatingRock", "Boulder", "StandingTorch" } },   // Zephyr Ring
    { Biome::Rock, Biome::Scree, Biome::CliffRock, 0x8090FF, { "Barrel", "LockedChest" }, { "Boulder", "Debris", "SupportBeam", "Boneheap" } },           // Cobalt Labyrinth
    { Biome::Rock, Biome::Silt, Biome::CliffRock, 0xC8A8FF, { "LockedChest", "Barrel" }, { "DragonCrystal", "ResearchTable", "MarblePillar", "FloatingRockSmall" } },   // Mystic Sanctum
    { Biome::Scree, Biome::Gravel, Biome::CliffRock, 0xE0D8F0, { "LockedChest", "Barrel" }, { "Boneheap", "PrisonerCage", "Debris", "Bedroll" } },        // Veil Catacombs
    { Biome::Clay, Biome::Rock, Biome::CliffRock, 0xF07090, { "LockedChest", "Barrel" }, { "WeaponRack", "ArmorStand", "TrainingDummy", "Forge" } },     // Garnet Keep
    { Biome::Grass, Biome::Road, Biome::CliffRock, 0xFFC0D8, { "Barrel", "LockedChest" }, { "Flowers", "Sapling", "Bench", "DungeonFountain" } },         // Blossom Gardens
};

// A base rectangle and 0 to 3 wings on different sides: a rectangle, an L or T, a U or Z, or a cross
Shape roomShape(DRand& r, double sizeShift, int mostWings) {
    const int most = DUNGEON_CELL - PAD * 2;   // 12
    const double size = std::clamp(r.unit() + sizeShift, 0.0, 0.999);
    int bw = 0, bh = 0;
    if (size < 0.25) bw = 4 + r.below(3), bh = 4 + r.below(3);
    else if (size < 0.60) bw = 5 + r.below(4), bh = 5 + r.below(4);
    else if (size < 0.85) bw = 7 + r.below(4), bh = 7 + r.below(4);
    else bw = 9 + r.below(4), bh = 9 + r.below(4);
    bw = std::min(bw, most);
    bh = std::min(bh, most);
    std::vector<DungeonRect> rects{ DungeonRect{ 0, 0, bw, bh } };
    const DungeonRect base = rects[0];
    const double roll = r.unit();
    const int wings = std::min(mostWings, roll < 0.20 ? 0 : roll < 0.55 ? 1 : roll < 0.85 ? 2 : 3);
    int sides[4] = { 0, 1, 2, 3 };
    for (int i = 3; i > 0; --i) std::swap(sides[i], sides[r.below(i + 1)]);
    for (int i = 0; i < wings; ++i) {
        const int overlap = 1;
        const int ww = std::max(3, std::min(base.w, (int)(base.w * (0.35 + r.unit() * 0.45))));
        const int wh = std::max(3, std::min(base.h, (int)(base.h * (0.35 + r.unit() * 0.45))));
        DungeonRect k{ 0, 0, ww, wh };
        switch (sides[i]) {
        case 0: k.x = base.x + r.below(base.w - ww + 1); k.z = base.z - wh + overlap; break;
        case 1: k.x = base.x + r.below(base.w - ww + 1); k.z = base.z + base.h - overlap; break;
        case 2: k.x = base.x - ww + overlap; k.z = base.z + r.below(base.h - wh + 1); break;
        default: k.x = base.x + base.w - overlap; k.z = base.z + r.below(base.h - wh + 1); break;
        }
        rects.push_back(k);
    }
    int minX = 1 << 30, minZ = 1 << 30, maxX = -(1 << 30), maxZ = -(1 << 30);
    for (const DungeonRect& k : rects) {
        minX = std::min(minX, k.x), minZ = std::min(minZ, k.z);
        maxX = std::max(maxX, k.x + k.w), maxZ = std::max(maxZ, k.z + k.h);
    }
    for (DungeonRect& k : rects) k.x -= minX, k.z -= minZ;
    Shape s;
    s.rects = rects;
    s.w = maxX - minX;
    s.h = maxZ - minZ;
    s.midX = (float)rects[0].x + rects[0].w * 0.5f;
    s.midZ = (float)rects[0].z + rects[0].h * 0.5f;
    return s;
}

bool overlaps(const DungeonRect& a, const DungeonRect& b) {
    return a.x < b.x + b.w && a.x + a.w > b.x && a.z < b.z + b.h && a.z + a.h > b.z;
}

// A straight run of corridor as it was dug: along x (at row z) or along z (at column x)
struct Run {
    bool alongX = true;
    int from = 0, to = 0, at = 0;
};

class Carver {
public:
    explicit Carver(DungeonPlan& p) : p_(p) {}
    std::vector<Run> runs;
    void rect(const DungeonRect& k, DungeonTile t) {
        for (int z = std::max(0, k.z); z < std::min(p_.size, k.z + k.h); ++z) {
            for (int x = std::max(0, k.x); x < std::min(p_.size, k.x + k.w); ++x) p_.tiles[(size_t)z * p_.size + x] = (uint8_t)t;
        }
    }
    // A corridor tile: dug only through rock, so it never changes a room
    void dig(int x, int z) {
        if (x < 1 || z < 1 || x >= p_.size - 1 || z >= p_.size - 1) return;
        uint8_t& t = p_.tiles[(size_t)z * p_.size + x];
        if (t == (uint8_t)DungeonTile::Wall) t = (uint8_t)DungeonTile::Corridor;
    }
    // With wobble set, corridors wander: every few tiles a run steps a tile to one side (at most two off its line, and back on it for
    // its last tiles, so its ends meet the corridors and rooms it joins), and stretches of it are a tile wider. Never under 3 wide: at a
    // step both its old and new lines are dug, so 3 tiles always carry on across it.
    DRand* wobble = nullptr;
    void across(int x0, int x1, int z) { run(true, x0, x1, z); }
    void down(int z0, int z1, int x) { run(false, z0, z1, x); }
    void run(bool alongX, int a0, int a1, int at) {
        const int lo = std::min(a0, a1), hi = std::max(a0, a1);
        runs.push_back(Run{ alongX, lo, hi, at });
        int off = 0, wide = 0, nextStep = wobble ? 4 + wobble->below(6) : 1 << 30, nextWide = wobble ? 3 + wobble->below(8) : 1 << 30;
        auto cut = [&](int along, int o, int extra) {
            // 3 wide, or 4 where a wider stretch grows to one side (extra 1) or the other (extra -1)
            for (int k = extra < 0 ? -2 : -1; k <= (extra > 0 ? 2 : 1); ++k) {
                if (alongX) dig(along, at + o + k);
                else dig(at + o + k, along);
            }
        };
        for (int a = lo; a <= hi; ++a) {
            const int left = hi - a;
            int newOff = off;
            if (wobble && left <= 4) newOff = off > 0 ? off - 1 : off < 0 ? off + 1 : 0;   // back on its line for the end
            else if (wobble && --nextStep <= 0) {
                newOff = std::clamp(off + (wobble->chance(0.5) ? 1 : -1), -2, 2);
                nextStep = 4 + wobble->below(6);
            }
            if (wobble && --nextWide <= 0) {
                wide = wide != 0 ? 0 : (wobble->chance(0.5) ? 1 : -1);
                nextWide = wide != 0 ? 3 + wobble->below(5) : 4 + wobble->below(8);
            }
            if (a - lo < 2 || left < 2) wide = 0;
            cut(a, off, std::abs(wide) > 0 ? (wide > 0 ? 1 : -1) : 0);
            if (newOff != off) {
                cut(a, newOff, 0);   // the step: both lines dug here
                off = newOff;
            }
        }
    }
    // A room no corridor may pass through (the throne room, a dead end): only a corridor to or from it goes in
    DungeonRect avoid{ 0, 0, 0, 0 };
    bool isAvoided(const DungeonRoom& a) const { return avoid.w > 0 && sameBox(a.box, avoid); }
    // Whether joining these two would have to go through the avoided room
    bool mustCross(const DungeonRoom& a, const DungeonRoom& b) const {
        if (avoid.w <= 0 || isAvoided(a) || isAvoided(b)) return false;
        const int ax = (int)a.midX, az = (int)a.midZ, bx = (int)b.midX, bz = (int)b.midZ;
        return (hits(ax, bx, az, true) || hits(az, bz, bx, false)) && (hits(az, bz, ax, false) || hits(ax, bx, bz, true));
    }
    void join(const DungeonRoom& a, const DungeonRoom& b, DRand& r) {
        const int ax = (int)a.midX, az = (int)a.midZ, bx = (int)b.midX, bz = (int)b.midZ;
        if (avoid.w > 0 && !sameBox(a.box, avoid) && !sameBox(b.box, avoid)) {
            // Of the two ways round the corner, one that keeps out of the avoided room (with a tile of rock to spare)
            const bool acrossFirstHits = hits(ax, bx, az, true) || hits(az, bz, bx, false);
            const bool downFirstHits = hits(az, bz, ax, false) || hits(ax, bx, bz, true);
            if (acrossFirstHits != downFirstHits) {
                if (!acrossFirstHits) {
                    across(ax, bx, az);
                    down(az, bz, bx);
                } else {
                    down(az, bz, ax);
                    across(ax, bx, bz);
                }
                return;
            }
        }
        if (r.chance(0.5)) {
            across(ax, bx, az);
            down(az, bz, bx);
        } else {
            down(az, bz, ax);
            across(ax, bx, bz);
        }
    }

private:
    static bool sameBox(const DungeonRect& a, const DungeonRect& b) { return a.x == b.x && a.z == b.z && a.w == b.w && a.h == b.h; }
    // Whether a 3-wide run (along x at row `at` from a to b, or along z at column `at`) comes within a tile of the avoided room
    bool hits(int a, int b, int at, bool alongX) const {
        const DungeonRect k{ avoid.x - 3, avoid.z - 3, avoid.w + 6, avoid.h + 6 };
        const int lo = std::min(a, b), hi = std::max(a, b);
        return alongX ? at >= k.z && at < k.z + k.h && hi >= k.x && lo < k.x + k.w : at >= k.x && at < k.x + k.w && hi >= k.z && lo < k.z + k.h;
    }
    DungeonPlan& p_;
};

// What lies in the rooms: mostly gold, then any item a trader pays for, and now and then gear; more of it on later missions
std::vector<int> lootChoices(int& gold) {
    gold = itemTagged(ITEM_TAG_GOLD_COIN);
    std::vector<int> out;
    for (const ItemDef& d : itemDatabase()) {
        if (d.id == gold || valueOf(d.id) <= 0) continue;
        out.push_back(d.id);
    }
    return out;
}

// The tiles a party can walk to from (sx, sz), side to side (never corner to corner, as units can't squeeze diagonally between
// rock), through every open tile but the locked doors (shut: a door's tile, by z * size + x)
void reachFrom(const DungeonPlan& p, int sx, int sz, const std::vector<uint8_t>& shut, std::vector<uint8_t>& seen) {
    seen.assign((size_t)p.size * p.size, 0);
    if (!p.open(sx, sz)) return;
    std::vector<int> todo{ sz * p.size + sx };
    seen[(size_t)todo[0]] = 1;
    while (!todo.empty()) {
        const int at = todo.back();
        todo.pop_back();
        const int x = at % p.size, z = at / p.size;
        for (int s = 0; s < 4; ++s) {
            const int nx = x + SIDE_DX[s], nz = z + SIDE_DZ[s];
            if (!p.open(nx, nz)) continue;
            const int k = nz * p.size + nx;
            if (seen[(size_t)k] || (!shut.empty() && shut[(size_t)k])) continue;
            seen[(size_t)k] = 1;
            todo.push_back(k);
        }
    }
}

// ---- The pieces of a room, used alike by makeDungeon and by makeDungeonPieces (the Debug Room's Dungeon scene tests them) ----

// Ragged caves: alcoves dug out of a room's sides, each one straight strip of 2 to 4 tiles along the wall and 1 or 2 deep, only
// through rock and only inside (x0, z0)-(x1, z1), so a room is never cut in two, never runs into another, and leaves no one-tile
// notches to snag on
void digCaves(DungeonPlan& p, const DungeonRoom& rm, DRand& r, int x0, int z0, int x1, int z1) {
    const int bumps = 3 + r.below(5);
    for (int b = 0; b < bumps; ++b) {
        const DungeonRect& k = rm.rects[(size_t)r.below((int)rm.rects.size())];
        const int side = r.below(4);
        const int len = 2 + r.below(3), deep = 1 + r.below(2);
        const int start = side < 2 ? k.x + r.below(std::max(1, k.w - len + 1)) : k.z + r.below(std::max(1, k.h - len + 1));
        // The whole strip or none of it: every tile of it rock, inside the bounds, and the first row touching the room
        std::vector<std::pair<int, int>> strip;
        bool fits = true;
        for (int d = 1; d <= deep && fits; ++d) {
            for (int a = 0; a < len && fits; ++a) {
                int x = 0, z = 0;
                if (side == 0) x = start + a, z = k.z - d;
                else if (side == 1) x = start + a, z = k.z + k.h - 1 + d;
                else if (side == 2) x = k.x - d, z = start + a;
                else x = k.x + k.w - 1 + d, z = start + a;
                fits = x >= x0 && z >= z0 && x <= x1 && z <= z1 && p.at(x, z) == DungeonTile::Wall;
                if (d == 1 && fits) {
                    const int ix = side == 2 ? x + 1 : side == 3 ? x - 1 : x, iz = side == 0 ? z + 1 : side == 1 ? z - 1 : z;
                    fits = p.at(ix, iz) == DungeonTile::Room;
                }
                strip.push_back({ x, z });
            }
        }
        if (!fits) continue;
        for (const auto& [x, z] : strip) p.tiles[(size_t)z * p.size + x] = (uint8_t)DungeonTile::Room;
    }
}

// Pillared halls: in a big room, a stone pillar on every third tile each way, kept two tiles in from the walls and off the room's
// middle. Each stands alone with open floor all round it, so it never cuts a way through the room.
void raisePillars(DungeonPlan& p, const DungeonRoom& rm) {
    const DungeonRect& b = rm.rects[0];
    if (b.w < 8 || b.h < 8) return;
    for (int z = b.z + 2; z <= b.z + b.h - 3; ++z) {
        for (int x = b.x + 2; x <= b.x + b.w - 3; ++x) {
            if ((x - b.x) % 3 != 2 || (z - b.z) % 3 != 2 || p.at(x, z) != DungeonTile::Room) continue;
            if (std::abs(x + 0.5f - rm.midX) < 2.0f && std::abs(z + 0.5f - rm.midZ) < 2.0f) continue;
            bool clear = true;
            for (int dz = -1; dz <= 1 && clear; ++dz) {
                for (int dx = -1; dx <= 1 && clear; ++dx) clear = (dx == 0 && dz == 0) || p.at(x + dx, z + dz) == DungeonTile::Room;
            }
            if (!clear) continue;
            p.tiles[(size_t)z * p.size + x] = (uint8_t)DungeonTile::Stone;
            p.props.push_back(DungeonThing{ x + 0.5f, z + 0.5f, 0.0f, "DungeonStoneBlock" });
        }
    }
}

// The tiles of a room with Room all round them for two tiles: where a lake or a pit may go, leaving a ledge two wide round it
std::vector<std::pair<int, int>> roomInterior(const DungeonPlan& p, const DungeonRoom& rm) {
    std::vector<std::pair<int, int>> in;
    for (int z = rm.box.z; z < rm.box.z + rm.box.h; ++z) {
        for (int x = rm.box.x; x < rm.box.x + rm.box.w; ++x) {
            bool all = true;
            for (int dz = -2; dz <= 2 && all; ++dz) {
                for (int dx = -2; dx <= 2 && all; ++dx) all = p.at(x + dx, z + dz) == DungeonTile::Room;
            }
            if (all) in.push_back({ x, z });
        }
    }
    return in;
}

// The throne room: its floor, the throne against the side of its base with no way in near it (facing into the room), a torch either
// side, and (boss) the boss before it. False if no side is clear of the corridors.
bool makeThroneRoom(DungeonPlan& p, DungeonRoom& rm, DRand& r, bool boss) {
    const DungeonRect& b = rm.rects[0];
    // A side's middle, two in from the wall: clear when no corridor or other way in is within 4 tiles of it
    int sideAt = -1;
    float tx = 0.0f, tz = 0.0f;
    const int order[4] = { 0, 1, 2, 3 };
    for (int s : order) {
        const float cx = s == 2 ? b.x + 1.2f : s == 3 ? b.x + b.w - 1.2f : b.x + b.w * 0.5f;
        const float cz = s == 0 ? b.z + 1.2f : s == 1 ? b.z + b.h - 1.2f : b.z + b.h * 0.5f;
        bool clear = true;
        for (int dz = -4; dz <= 4 && clear; ++dz) {
            for (int dx = -4; dx <= 4 && clear; ++dx) {
                const DungeonTile t = p.at((int)cx + dx, (int)cz + dz);
                clear = t != DungeonTile::Corridor && t != DungeonTile::Hall;
            }
        }
        if (clear) {
            sideAt = s;
            tx = cx;
            tz = cz;
            break;
        }
    }
    if (sideAt < 0) return false;
    rm.kind = DungeonRoomKind::Throne;
    for (const DungeonRect& k : rm.rects) {
        for (int z = k.z; z < k.z + k.h; ++z) {
            for (int x = k.x; x < k.x + k.w; ++x) {
                if (p.at(x, z) == DungeonTile::Room) p.tiles[(size_t)z * p.size + x] = (uint8_t)DungeonTile::Throne;
            }
        }
    }
    // Facing into the room: away from its wall
    const float yaw = sideAt == 0 ? 0.0f : sideAt == 1 ? 3.14159265f : sideAt == 2 ? 1.5707963f : -1.5707963f;
    const float ax = sideAt < 2 ? 1.0f : 0.0f, az = sideAt < 2 ? 0.0f : 1.0f;   // along the wall
    const float ix = sideAt == 2 ? 1.0f : sideAt == 3 ? -1.0f : 0.0f, iz = sideAt == 0 ? 1.0f : sideAt == 1 ? -1.0f : 0.0f;   // into the room
    p.props.push_back(DungeonThing{ tx, tz, yaw, "DungeonThrone" });
    p.props.push_back(DungeonThing{ tx - 2.0f * ax, tz - 2.0f * az, 0.0f, "StandingTorch" });
    p.props.push_back(DungeonThing{ tx + 2.0f * ax, tz + 2.0f * az, 0.0f, "StandingTorch" });
    if (boss) {
        static const char* const BOSSES[] = { "Gorlicorn", "Griffin", "Manticore" };
        p.bossX = tx + ix * 3.5f;
        p.bossZ = tz + iz * 3.5f;
        p.mobs.push_back(DungeonThing{ p.bossX, p.bossZ, 0.0f, BOSSES[r.below(3)], true });
    }
    return true;
}

// A lava lake in a room (its interior), with glowing rocks in it; false if the room has too little interior
// The room is first opened out into a round cavern (radius 8 to 10 from its middle, dug only through rock, so nothing else changes),
// then the lake fills the cavern's middle: every tile within 2 tiles of its rim that has open floor all round it for two tiles, so a
// ledge at least 2 wide runs right round the lake and every way in still meets every other
bool makeLavaRoom(DungeonPlan& p, DungeonRoom& rm, DRand& r) {
    const DungeonRect& b = rm.rects[0];
    const float cx = b.x + b.w * 0.5f, cz = b.z + b.h * 0.5f;
    const float R = 8.0f + (float)r.below(3) + r.unit() * 0.5f;
    std::vector<std::pair<int, int>> cavern;
    for (int z = (int)(cz - R) - 1; z <= (int)(cz + R) + 1; ++z) {
        for (int x = (int)(cx - R) - 1; x <= (int)(cx + R) + 1; ++x) {
            if (x < 3 || z < 3 || x >= p.size - 3 || z >= p.size - 3) continue;
            // A slightly lumpy rim, so it is round but not drawn with a compass
            const float wob = 0.6f * std::sin((float)std::atan2(z + 0.5f - cz, x + 0.5f - cx) * 5.0f + (float)(p.seed % 7));
            const float dx = x + 0.5f - cx, dz = z + 0.5f - cz;
            if (dx * dx + dz * dz > (R + wob) * (R + wob)) continue;
            if (p.at(x, z) == DungeonTile::Wall) p.tiles[(size_t)z * p.size + x] = (uint8_t)DungeonTile::Room;
            cavern.push_back({ x, z });
        }
    }
    std::vector<std::pair<int, int>> in;
    for (const auto& [x, z] : cavern) {
        const float dx = x + 0.5f - cx, dz = z + 0.5f - cz;
        if (dx * dx + dz * dz > (R - 2.5f) * (R - 2.5f)) continue;
        bool all = true;
        for (int oz = -2; oz <= 2 && all; ++oz) {
            for (int ox = -2; ox <= 2 && all; ++ox) all = p.at(x + ox, z + oz) == DungeonTile::Room;
        }
        if (all) in.push_back({ x, z });
    }
    if (in.size() < 9) return false;
    rm.box = DungeonRect{ (int)(cx - R) - 1, (int)(cz - R) - 1, (int)(2 * R) + 3, (int)(2 * R) + 3 };
    rm.kind = DungeonRoomKind::Lava;
    for (const auto& [x, z] : in) p.tiles[(size_t)z * p.size + x] = (uint8_t)DungeonTile::Lava;
    const int rocks = 2 + std::min(3, (int)in.size() / 20);
    for (int k = 0; k < rocks; ++k) {
        const auto& [x, z] = in[(size_t)r.below((int)in.size())];
        p.props.push_back(DungeonThing{ x + 0.5f, z + 0.5f, (float)r.below(628) * 0.01f, "LavaRock" });
    }
    return true;
}

// A sunken pit in a room (its interior), bones on its floor and (beasts) wild animals living there
bool makePitRoom(DungeonPlan& p, DungeonRoom& rm, DRand& r, int beasts, const std::vector<const char*>& wild) {
    const std::vector<std::pair<int, int>> in = roomInterior(p, rm);
    if (in.size() < 9) return false;
    rm.kind = DungeonRoomKind::Pit;
    for (const auto& [x, z] : in) p.tiles[(size_t)z * p.size + x] = (uint8_t)DungeonTile::Pit;
    std::vector<std::pair<int, int>> floor;
    for (const auto& [x, z] : in) {
        bool deep = true;
        for (int s = 0; s < 4; ++s) deep = deep && p.at(x + SIDE_DX[s], z + SIDE_DZ[s]) == DungeonTile::Pit;
        if (deep) floor.push_back({ x, z });
    }
    if (floor.empty()) floor = in;
    const int bones = 3 + r.below(4);
    for (int k = 0; k < bones; ++k) {
        const auto& [x, z] = floor[(size_t)r.below((int)floor.size())];
        p.props.push_back(DungeonThing{ x + 0.5f, z + 0.5f, (float)r.below(628) * 0.01f, "Boneheap" });
    }
    for (int k = 0; k < beasts && !wild.empty(); ++k) {
        const auto& [x, z] = floor[(size_t)r.below((int)floor.size())];
        p.mobs.push_back(DungeonThing{ x + 0.5f, z + 0.5f, 0.0f, wild[(size_t)r.below((int)wild.size())] });
    }
    return true;
}

// A door on a long straight run of corridor, where the corridor is alone between the rock for 3 tiles: the rock closes in to one tile
// either side and the door stands in the gap. allowed says whether a tile may have one (away from the way in, the hall, other doors).
bool placeDoorOn(DungeonPlan& p, const Run& run, DRand& r, const std::function<bool(int, int)>& allowed) {
    if (run.to - run.from < 9) return false;
    auto clearFor = [&](int along) {
        for (int a = along - 1; a <= along + 1; ++a) {
            for (int k = -2; k <= 2; ++k) {
                const int x = run.alongX ? a : run.at + k, z = run.alongX ? run.at + k : a;
                const DungeonTile t = p.at(x, z);
                if (std::abs(k) <= 1 ? t != DungeonTile::Corridor : t != DungeonTile::Wall) return false;
            }
        }
        return true;
    };
    for (int tries = 0; tries < 6; ++tries) {
        const int along = run.from + 3 + r.below(run.to - run.from - 5);
        const int x = run.alongX ? along : run.at, z = run.alongX ? run.at : along;
        if (!clearFor(along) || !allowed(x, z)) continue;
        bool near = false;
        for (const DungeonDoor& d : p.doors) near = near || std::abs(d.x - x) + std::abs(d.z - z) < 8;
        if (near) continue;
        for (int k : { -1, 1 }) {
            const int wx = run.alongX ? along : run.at + k, wz = run.alongX ? run.at + k : along;
            p.tiles[(size_t)wz * p.size + wx] = (uint8_t)DungeonTile::Stone;
        }
        p.doors.push_back(DungeonDoor{ x, z, run.alongX });
        return true;
    }
    return false;
}

// Chests, barrels and a kind's own things, set against the rooms' walls. A spot is a Room tile with rock on just one side, Room on
// both sides along the wall and in front; nothing else put within its size, and no corridor within its size plus two, so whatever
// stands there never narrows a way into the room or through it.
class Furnisher {
public:
    Furnisher(DungeonPlan& p, DRand& r) : p_(p), r_(r), used_((size_t)p.size * p.size, 0) {
        for (const DungeonDoor& d : p.doors) used_[(size_t)d.z * p.size + d.x] = 1;
    }
    bool used(int x, int z) const { return used_[(size_t)z * p_.size + x] != 0; }
    // reach: how many tiles out from its middle the thing covers (0 for one tile)
    bool wallSpot(const DungeonRoom& rm, int reach, int& ox, int& oz, float& yaw) {
        for (int tries = 0; tries < 32; ++tries) {
            const DungeonRect& k = rm.rects[(size_t)r_.below((int)rm.rects.size())];
            const int x = k.x + r_.below(std::max(1, k.w)), z = k.z + r_.below(std::max(1, k.h));
            if (p_.at(x, z) != DungeonTile::Room || used(x, z)) continue;
            int side = -1, rocks = 0;
            for (int s = 0; s < 4; ++s) {
                if (!p_.open(x + SIDE_DX[s], z + SIDE_DZ[s])) side = s, ++rocks;
            }
            if (rocks != 1) continue;
            const int ax = SIDE_DZ[side], az = SIDE_DX[side];
            bool ok = true;
            for (int a = -reach - 1; a <= reach + 1 && ok; ++a) ok = p_.at(x + ax * a, z + az * a) == DungeonTile::Room;   // floor along the wall
            for (int d = 1; d <= reach + 1 && ok; ++d) ok = p_.at(x - SIDE_DX[side] * d, z - SIDE_DZ[side] * d) == DungeonTile::Room;   // and in front
            const int clear = reach + 2;
            for (int dz = -clear; dz <= clear && ok; ++dz) {
                for (int dx = -clear; dx <= clear && ok; ++dx) {
                    const DungeonTile t = p_.at(x + dx, z + dz);
                    ok = t != DungeonTile::Corridor && t != DungeonTile::Hall && (std::max(std::abs(dx), std::abs(dz)) > reach + 1 || !used(x + dx, z + dz));
                }
            }
            if (!ok) continue;
            for (int dz = -reach; dz <= reach; ++dz) {
                for (int dx = -reach; dx <= reach; ++dx) used_[(size_t)(z + dz) * p_.size + (x + dx)] = 1;
            }
            ox = x;
            oz = z;
            yaw = std::atan2(-(float)SIDE_DX[side], -(float)SIDE_DZ[side]);
            return true;
        }
        return false;
    }
    // A room's chests or barrels (filled by lootAt), now and then a pile on its floor, and one to three of its kind's own things
    void furnish(const DungeonRoom& room, const DungeonLook& look, const std::function<DungeonLoot(float, float)>& lootAt) {
        if (room.kind == DungeonRoomKind::Start) return;   // the start chamber stays clear
        const bool throne = room.kind == DungeonRoomKind::Throne;
        const int stashes = throne ? 3 : (r_.chance(0.75) ? 1 : 0) + (r_.chance(0.3) ? 1 : 0);
        for (int i = 0; i < stashes; ++i) {
            int x = 0, z = 0;
            float yaw = 0.0f;
            if (!wallSpot(room, 0, x, z, yaw)) break;
            DungeonStash s{ x + 0.5f, z + 0.5f, yaw, throne ? "LockedChest" : look.stash[r_.chance(0.7) ? 0 : 1], {} };
            const int n = throne ? 4 + r_.below(3) : 1 + r_.below(3);
            for (int k = 0; k < n; ++k) {
                const DungeonLoot l = lootAt(s.x, s.z);
                if (l.item > 0) s.items.push_back(l);
            }
            p_.stashes.push_back(s);
        }
        if (!throne && r_.chance(0.2)) {
            const DungeonRect& k = room.rects[0];
            const int x = k.x + 1 + r_.below(std::max(1, k.w - 2)), z = k.z + 1 + r_.below(std::max(1, k.h - 2));
            if (p_.at(x, z) == DungeonTile::Room && !used(x, z)) {
                const DungeonLoot l = lootAt(x + 0.5f, z + 0.5f);
                if (l.item > 0) p_.loot.push_back(l);
            }
        }
        const int things = room.kind == DungeonRoomKind::Pit ? 0 : 1 + r_.below(3);
        for (int i = 0; i < things; ++i) {
            const char* key = look.scenery[(size_t)r_.below(4)];
            int reach = 0;
            PropKind pk;
            if (propKindNamed(key, pk)) {
                const PropInfo& info = propInfo(pk);
                reach = std::max(info.tilesW, info.tilesD) / 2;
            }
            int x = 0, z = 0;
            float yaw = 0.0f;
            if (!wallSpot(room, reach, x, z, yaw)) continue;
            p_.props.push_back(DungeonThing{ x + 0.5f, z + 0.5f, yaw, key });
        }
    }

private:
    DungeonPlan& p_;
    DRand& r_;
    std::vector<uint8_t> used_;
};

// The start chamber, the same in every kind: a square START_SIZE across round (sx, sz), added to the room, a torch in each corner
// where no way into the chamber comes by it
constexpr int START_SIZE = 9;
void startChamber(DungeonPlan& p, Carver& carve, DungeonRoom& rm, int sx, int sz) {
    const DungeonRect chamber{ sx - START_SIZE / 2, sz - START_SIZE / 2, START_SIZE, START_SIZE };
    carve.rect(chamber, DungeonTile::Room);
    rm.rects.push_back(chamber);
    for (int cz : { chamber.z + 1, chamber.z + chamber.h - 2 }) {
        for (int cx : { chamber.x + 1, chamber.x + chamber.w - 2 }) {
            bool clear = true;
            for (int dz = -2; dz <= 2 && clear; ++dz) {
                for (int dx = -2; dx <= 2 && clear; ++dx) {
                    const int x = cx + dx, z = cz + dz;
                    const bool inside = x >= chamber.x && z >= chamber.z && x < chamber.x + chamber.w && z < chamber.z + chamber.h;
                    clear = inside || p.at(x, z) == DungeonTile::Wall;
                }
            }
            if (clear) p.props.push_back(DungeonThing{ cx + 0.5f, cz + 0.5f, 0.0f, "StandingTorch" });
        }
    }
}

}   // namespace

const char* dungeonKindNameKey(int kind) { return STYLES[((kind % DUNGEON_KINDS) + DUNGEON_KINDS) % DUNGEON_KINDS].nameKey; }

std::vector<std::string> dungeonProblems(const DungeonPlan& p) {
    std::vector<std::string> out;
    const int sx = (int)std::floor(p.spawnX), sz = (int)std::floor(p.spawnZ);
    const int tx = (int)std::floor(p.treasureX), tz = (int)std::floor(p.treasureZ);
    if (!p.open(sx, sz)) out.push_back("the way in is not on open ground");
    if (!p.open(tx, tz)) out.push_back("the treasure is not on open ground");
    if (!out.empty()) return out;
    // As a party plays it: walk everywhere it can, pick up every key there, then open the nearest shut door with a key, or with four
    // Bombs when no key is left; again until the treasure is reached or no door can be opened
    std::vector<uint8_t> shut((size_t)p.size * p.size, 0);
    for (const DungeonDoor& d : p.doors) shut[(size_t)d.z * p.size + d.x] = 1;
    const int keyItem = itemTagged(ITEM_TAG_DUNGEON_KEY);
    std::vector<uint8_t> keyTaken(p.loot.size(), 0), stashTaken(p.stashes.size(), 0);
    int keys = 0, bombs = DUNGEON_BOMBS;
    std::vector<uint8_t> seen;
    for (;;) {
        reachFrom(p, sx, sz, shut, seen);
        if (seen[(size_t)tz * p.size + tx]) break;
        for (size_t i = 0; i < p.loot.size(); ++i) {
            const DungeonLoot& l = p.loot[i];
            if (keyTaken[i] || l.item != keyItem || keyItem <= 0) continue;
            if (!seen[(size_t)((int)l.z * p.size + (int)l.x)]) continue;
            keyTaken[i] = 1;
            keys += l.count;
        }
        for (size_t i = 0; i < p.stashes.size(); ++i) {
            const DungeonStash& s = p.stashes[i];
            if (stashTaken[i] || !seen[(size_t)((int)s.z * p.size + (int)s.x)]) continue;
            stashTaken[i] = 1;
            for (const DungeonLoot& l : s.items) keys += l.item == keyItem && keyItem > 0 ? l.count : 0;
        }
        int door = -1;
        for (size_t i = 0; i < p.doors.size() && door < 0; ++i) {
            const DungeonDoor& d = p.doors[i];
            if (!shut[(size_t)d.z * p.size + d.x]) continue;
            for (int s = 0; s < 4 && door < 0; ++s) {
                const int nx = d.x + SIDE_DX[s], nz = d.z + SIDE_DZ[s];
                if (p.open(nx, nz) && seen[(size_t)nz * p.size + nx]) door = (int)i;
            }
        }
        if (door < 0) {
            out.push_back("the treasure can't be reached: no shut door is left beside the ground the party can walk");
            return out;
        }
        if (keys > 0) {
            --keys;
        } else if (bombs >= 4) {
            bombs -= 4;
        } else {
            out.push_back("the treasure can't be reached: out of keys and Bombs before the way opened");
            return out;
        }
        shut[(size_t)p.doors[(size_t)door].z * p.size + p.doors[(size_t)door].x] = 0;
    }
    // With every door open: no room, nobody lost and no key left where the party can never go
    std::fill(shut.begin(), shut.end(), 0);
    reachFrom(p, sx, sz, shut, seen);
    int roomsCut = 0;
    for (const DungeonRoom& rm : p.rooms) {
        bool any = false;
        for (const DungeonRect& k : rm.rects) {
            for (int z = k.z; z < k.z + k.h && !any; ++z) {
                for (int x = k.x; x < k.x + k.w && !any; ++x) any = p.open(x, z) && seen[(size_t)z * p.size + x];
            }
        }
        if (!any) ++roomsCut;
    }
    if (roomsCut > 0) out.push_back(std::to_string(roomsCut) + " rooms can never be reached");
    int lostCut = 0;
    for (const DungeonThing& t : p.recruits) lostCut += seen[(size_t)((int)t.z * p.size + (int)t.x)] ? 0 : 1;
    if (lostCut > 0) out.push_back(std::to_string(lostCut) + " of the lost can never be reached");
    return out;
}

DungeonPlan makeDungeon(int mission, uint32_t seed, int kind, int scale, const std::function<void(float)>& progress) {
    mission = std::max(1, mission);
    kind = ((kind % DUNGEON_KINDS) + DUNGEON_KINDS) % DUNGEON_KINDS;
    const Style& st = STYLES[kind];
    auto report = [&](float f) {
        if (progress) progress(f);
    };
    DRand r(seed ^ 0xD0A6E0u ^ ((uint32_t)kind * 0x9E3779B1u));
    scale = std::clamp(scale, 0, DUNGEON_SCALES - 1);
    const int span = DUNGEON_SCALE_CELLS[scale], area = span * DUNGEON_CELL;   // the cells across used, and their tiles
    DungeonPlan p;
    p.mission = mission;
    p.seed = seed;
    p.kind = kind;
    p.size = DUNGEON_SIZE;
    p.tiles.assign((size_t)p.size * p.size, (uint8_t)DungeonTile::Wall);
    Carver carve(p);
    carve.wobble = &r;   // corridors wander a little
    // The treasure hall: the same round hall in every kind, anywhere well inside the edges (on the middle line when mirrored)
    constexpr int HALL_MARGIN = 40;
    p.hallX = st.mirror ? area / 2 : HALL_MARGIN + r.below(std::max(1, area - 2 * HALL_MARGIN));
    p.hallZ = HALL_MARGIN + r.below(std::max(1, area - 2 * HALL_MARGIN));
    const int hx = p.hallX, hz = p.hallZ;
    const DungeonRect hall{ hx - DUNGEON_HALL_RADIUS - 2, hz - DUNGEON_HALL_RADIUS - 2, 2 * DUNGEON_HALL_RADIUS + 4, 2 * DUNGEON_HALL_RADIUS + 4 };

    // 1. A room in most cells of the grid, none on the treasure hall; mirrored, the west half's rooms again in the east half
    std::vector<int> cellRoom((size_t)GRID * GRID, -1);
    auto addRoom = [&](const Shape& s, int bx, int bz, int cx, int cz, bool flip) {
        DungeonRect box{ bx, bz, s.w, s.h };
        if (flip) box.x = area - bx - s.w;
        if (box.x < 2 || box.z < 2 || box.x + box.w > p.size - 2 || box.z + box.h > p.size - 2) return false;
        if (overlaps(box, hall) || cellRoom[(size_t)cz * GRID + cx] >= 0) return false;
        for (const DungeonRoom& o : p.rooms) {
            if (overlaps(box, o.box)) return false;
        }
        DungeonRoom room;
        room.box = box;
        for (const DungeonRect& k : s.rects) {
            room.rects.push_back(flip ? DungeonRect{ box.x + (s.w - k.x - k.w), k.z + bz, k.w, k.h } : DungeonRect{ k.x + bx, k.z + bz, k.w, k.h });
        }
        room.cx = cx;
        room.cz = cz;
        room.midX = flip ? box.x + (s.w - s.midX) : s.midX + bx;
        room.midZ = s.midZ + bz;
        cellRoom[(size_t)cz * GRID + cx] = (int)p.rooms.size();
        p.rooms.push_back(room);
        for (const DungeonRect& k : room.rects) carve.rect(k, DungeonTile::Room);
        return true;
    };
    for (int cz = 0; cz < span; ++cz) {
        for (int cx = 0; cx < (st.mirror ? span / 2 : span); ++cx) {
            if (r.chance(st.emptyCell)) continue;
            const Shape s = roomShape(r, st.sizeShift, st.mostWings);
            const int slackX = std::max(0, DUNGEON_CELL - PAD * 2 - s.w), slackZ = std::max(0, DUNGEON_CELL - PAD * 2 - s.h);
            const int bx = cx * DUNGEON_CELL + PAD + r.below(slackX + 1), bz = cz * DUNGEON_CELL + PAD + r.below(slackZ + 1);
            if (addRoom(s, bx, bz, cx, cz, false) && st.mirror) addRoom(s, bx, bz, span - 1 - cx, cz, true);
        }
    }
    // Ragged caves, each room's alcoves kept inside its own cell of the grid
    if (st.caves) {
        for (const DungeonRoom& rm : p.rooms) {
            const int cx0 = rm.cx * DUNGEON_CELL + 1, cz0 = rm.cz * DUNGEON_CELL + 1;
            digCaves(p, rm, r, cx0, cz0, cx0 + DUNGEON_CELL - 3, cz0 + DUNGEON_CELL - 3);
        }
    }
    report(0.15f);

    // 2. Every room joined: a walk through the grid from the first room to the rooms beside it, any room left over joined to the
    //    nearest joined one, and a few extra corridors so it is not all dead ends
    const int n = (int)p.rooms.size();
    // The throne room is picked now, so it is a dead end: one corridor in, none through it. The largest big room a fair way from the
    // treasure hall (the way in is beyond the hall's far side, so that keeps it from the way in too)
    int throne = -1;
    {
        int area = 0;
        for (int i = 0; i < n; ++i) {
            const DungeonRoom& rm = p.rooms[(size_t)i];
            const DungeonRect& b = rm.rects[0];
            const float dx = rm.midX - hx, dz = rm.midZ - hz;
            if (b.w < 9 || b.h < 9 || dx * dx + dz * dz < 40.0f * 40.0f || dx * dx + dz * dz > 110.0f * 110.0f) continue;
            if (b.w * b.h > area) area = b.w * b.h, throne = i;
        }
        if (throne >= 0) carve.avoid = p.rooms[(size_t)throne].box;
    }
    std::vector<uint8_t> seen((size_t)n, 0);
    const int DIRS[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    auto walk = [&](int start) {
        std::vector<int> stack{ start };
        while (!stack.empty()) {
            const DungeonRoom& cur = p.rooms[(size_t)stack.back()];
            std::vector<int> next;
            for (const auto& d : DIRS) {
                const int nx = cur.cx + d[0], nz = cur.cz + d[1];
                if (nx < 0 || nz < 0 || nx >= GRID || nz >= GRID) continue;
                const int k = cellRoom[(size_t)nz * GRID + nx];
                if (k >= 0 && !seen[(size_t)k]) next.push_back(k);
            }
            if (next.empty()) {
                stack.pop_back();
                continue;
            }
            const int k = next[(size_t)r.below((int)next.size())];
            seen[(size_t)k] = 1;
            carve.join(cur, p.rooms[(size_t)k], r);
            if (k != throne) stack.push_back(k);   // the throne room is a leaf: nothing goes on from it
        }
    };
    if (n > 0) {
        const int first = throne == 0 && n > 1 ? 1 : 0;
        seen[(size_t)first] = 1;
        walk(first);
        for (;;) {
            int left = -1;
            for (int i = 0; i < n && left < 0; ++i) left = seen[(size_t)i] ? -1 : i;
            if (left < 0) break;
            int best = 0, bestD = 1 << 30;
            for (int i = 0; i < n; ++i) {
                if (!seen[(size_t)i] || (i == throne && n > 1)) continue;
                const int dx = p.rooms[(size_t)i].cx - p.rooms[(size_t)left].cx, dz = p.rooms[(size_t)i].cz - p.rooms[(size_t)left].cz;
                if (dx * dx + dz * dz < bestD) bestD = dx * dx + dz * dz, best = i;
            }
            carve.join(p.rooms[(size_t)best], p.rooms[(size_t)left], r);
            seen[(size_t)left] = 1;
            if (left != throne) walk(left);
        }
        for (int i = 0; i < n; ++i) {
            for (const auto& d : DIRS) {
                const int nx = p.rooms[(size_t)i].cx + d[0], nz = p.rooms[(size_t)i].cz + d[1];
                if (nx < 0 || nz < 0 || nx >= GRID || nz >= GRID) continue;
                const int k = cellRoom[(size_t)nz * GRID + nx];
                if (k > i && i != throne && k != throne && r.chance(st.loops) && !carve.mustCross(p.rooms[(size_t)i], p.rooms[(size_t)k])) carve.join(p.rooms[(size_t)i], p.rooms[(size_t)k], r);
            }
        }
    }

    report(0.3f);

    // 3. The treasure hall, and corridors from it to the nearest room on each side (it is joined whatever side the rooms are on:
    //    with none on a side it is joined to the nearest room of all, so the hall is never cut off)
    for (int z = hz - DUNGEON_HALL_RADIUS; z <= hz + DUNGEON_HALL_RADIUS; ++z) {
        for (int x = hx - DUNGEON_HALL_RADIUS; x <= hx + DUNGEON_HALL_RADIUS; ++x) {
            const int dx = x - hx, dz = z - hz;
            if (dx * dx + dz * dz <= DUNGEON_HALL_RADIUS * DUNGEON_HALL_RADIUS) p.tiles[(size_t)z * p.size + x] = (uint8_t)DungeonTile::Hall;
        }
    }
    {
        DungeonRoom hub;
        hub.midX = (float)hx;
        hub.midZ = (float)hz;
        int joined = 0, nearest = -1;
        float nearestD = 1e30f;
        for (const auto& d : DIRS) {
            int best = -1;
            float bestD = 1e30f;
            for (int i = 0; i < n; ++i) {
                if (i == throne) continue;   // a dead end
                const float dx = p.rooms[(size_t)i].midX - hx, dz = p.rooms[(size_t)i].midZ - hz;
                if (dx * dx + dz * dz < nearestD) nearestD = dx * dx + dz * dz, nearest = i;
                if (dx * d[0] + dz * d[1] <= std::abs(dx * d[1]) + std::abs(dz * d[0])) continue;   // not on this side
                if (dx * dx + dz * dz < bestD) bestD = dx * dx + dz * dz, best = i;
            }
            if (best >= 0) {
                carve.join(hub, p.rooms[(size_t)best], r);
                ++joined;
            }
        }
        if (joined == 0 && nearest >= 0) carve.join(hub, p.rooms[(size_t)nearest], r);
    }
    // A ring corridor right round the hall, joining every corridor that crosses it
    if (st.ring) {
        const int R = DUNGEON_HALL_RADIUS + 10;
        const int x0 = std::max(3, hx - R), x1 = std::min(p.size - 4, hx + R), z0 = std::max(3, hz - R), z1 = std::min(p.size - 4, hz + R);
        carve.across(x0, x1, z0);
        carve.across(x0, x1, z1);
        carve.down(z0, z1, x0);
        carve.down(z0, z1, x1);
    }
    p.treasureX = (float)hx + 0.5f;
    p.treasureZ = (float)hz + 0.5f;
    report(0.4f);

    // 4. The start chamber: the room farthest from the treasure hall along the way there (counted in steps through the dungeon, not
    //    as the crow flies), never the throne room, made the same in every kind: a square chamber START_SIZE across round its
    //    middle, a torch in each corner, the party starting at its middle facing the way out
    {
        std::vector<int> steps((size_t)p.size * p.size, -1);
        {
            std::vector<int> q{ hz * p.size + hx };
            steps[(size_t)q[0]] = 0;
            for (size_t i = 0; i < q.size(); ++i) {
                const int at = q[i], x = at % p.size, z = at / p.size;
                for (int s = 0; s < 4; ++s) {
                    const int nx = x + SIDE_DX[s], nz = z + SIDE_DZ[s];
                    if (!p.open(nx, nz) || steps[(size_t)nz * p.size + nx] >= 0) continue;
                    steps[(size_t)nz * p.size + nx] = steps[(size_t)at] + 1;
                    q.push_back(nz * p.size + nx);
                }
            }
        }
        int start = -1, farthest = -1;
        for (int i = 0; i < n; ++i) {
            const DungeonRoom& rm = p.rooms[(size_t)i];
            if (i == throne) continue;
            const int st2 = steps[(size_t)((int)rm.midZ * p.size + (int)rm.midX)];
            if (st2 > farthest) farthest = st2, start = i;
        }
        int sx = hx, sz = hz;
        if (start >= 0) {
            DungeonRoom& rm = p.rooms[(size_t)start];
            rm.kind = DungeonRoomKind::Start;
            // Its middle kept inside its own cell of the grid, so the chamber never runs into a neighbour
            const int lo = START_SIZE / 2 + 1;
            sx = std::clamp((int)rm.midX, rm.cx * DUNGEON_CELL + lo, rm.cx * DUNGEON_CELL + DUNGEON_CELL - 1 - lo);
            sz = std::clamp((int)rm.midZ, rm.cz * DUNGEON_CELL + lo, rm.cz * DUNGEON_CELL + DUNGEON_CELL - 1 - lo);
            startChamber(p, carve, rm, sx, sz);
        }
        p.spawnX = sx + 0.5f;
        p.spawnZ = sz + 0.5f;
        p.spawnYaw = std::atan2((float)(hx - sx), (float)(hz - sz));
    }
    // 4b. What the rooms are: the throne room (the largest big room well away from the way in), lava lakes and sunken pits in some of
    //     the other big ones, the rest plain. A lake or a pit takes only the tiles with room all round them for two tiles, so a ledge two
    //     tiles wide runs round it and every way into the room still meets every other.
    {
        auto awayFromStart = [&](const DungeonRoom& rm, float most) {
            const float dx = rm.midX - p.spawnX, dz = rm.midZ - p.spawnZ;
            return dx * dx + dz * dz > most * most;
        };
        if (throne >= 0) makeThroneRoom(p, p.rooms[(size_t)throne], r, true);
        std::vector<int> order((size_t)n);
        for (int i = 0; i < n; ++i) order[(size_t)i] = i;
        for (int i = n - 1; i > 0; --i) std::swap(order[(size_t)i], order[(size_t)r.below(i + 1)]);
        int lavaLeft = st.lava > 0 ? st.lava + r.below(2) + std::min(3, mission / 2) : 0;
        int pitLeft = st.pits > 0 ? st.pits + r.below(2) + std::min(2, mission / 3) : 0;
        std::vector<const char*> wild{ "Boar", "Wolf", "Snake" };
        if (mission >= 2) wild.push_back("Bear");
        for (int i : order) {
            DungeonRoom& rm = p.rooms[(size_t)i];
            const DungeonRect& b = rm.rects[0];
            if (rm.kind != DungeonRoomKind::Plain || b.w < 8 || b.h < 8 || !awayFromStart(rm, 24.0f)) continue;
            const bool pitFits = b.w >= 9 && b.h >= 9 && pitLeft > 0;
            const bool lava = lavaLeft > 0 && (!pitFits || r.chance(0.55));
            if (!lava && !pitFits) continue;
            if (lava) {
                if (!makeLavaRoom(p, rm, r)) continue;
                --lavaLeft;
            } else {
                if (!makePitRoom(p, rm, r, 2 + r.below(3) + std::min(3, mission / 2), wild)) continue;
                --pitLeft;
            }
            if (lavaLeft <= 0 && pitLeft <= 0) break;
        }
        // The plain rooms well away from the way in: someone lost in a few of them, foes in others, and wagons and wheelbarrows left
        // in the corners of some
        std::vector<int> plain;
        for (int i : order) {
            if (p.rooms[(size_t)i].kind == DungeonRoomKind::Plain && awayFromStart(p.rooms[(size_t)i], 24.0f)) plain.push_back(i);
        }
        size_t next = 0;
        const int lost = std::min((int)plain.size(), 2 + std::min(3, mission / 2));
        for (int k = 0; k < lost; ++k, ++next) {
            const DungeonRoom& rm = p.rooms[(size_t)plain[next]];
            p.recruits.push_back(DungeonThing{ std::floor(rm.midX) + 0.5f, std::floor(rm.midZ) + 0.5f, 0.0f, "" });
        }
        std::vector<const char*> foes{ "Bat", "Snake", "Wolf" };
        if (mission >= 2) foes.push_back("Boar");
        if (mission >= 3) foes.push_back("Bear");
        int foesLeft = std::min(30, 8 + 3 * mission);
        for (; next < plain.size() && foesLeft > 0; ++next) {
            if (!r.chance(st.foes)) continue;
            const DungeonRoom& rm = p.rooms[(size_t)plain[next]];
            // None near the way in: the party gets its bearings, and finds the lost, before the first fight
            const float fx = rm.midX - p.spawnX, fz = rm.midZ - p.spawnZ;
            if (fx * fx + fz * fz < 45.0f * 45.0f) continue;
            const char* foeKind = foes[(size_t)r.below((int)foes.size())];
            const int group = std::min(foesLeft, 1 + r.below(3));
            for (int k = 0; k < group; ++k) {
                const DungeonRect& rc = rm.rects[(size_t)r.below((int)rm.rects.size())];
                const int x = rc.x + 1 + r.below(std::max(1, rc.w - 2)), z = rc.z + 1 + r.below(std::max(1, rc.h - 2));
                if (!p.open(x, z)) continue;
                p.mobs.push_back(DungeonThing{ x + 0.5f, z + 0.5f, 0.0f, foeKind });
                --foesLeft;
            }
        }
        const int carts = st.carts + r.below(3);
        for (int k = 0, placed = 0; n > 0 && k < n * 4 && placed < carts; ++k) {
            const DungeonRoom& rm = p.rooms[(size_t)r.below(n)];
            if (rm.kind != DungeonRoomKind::Plain) continue;
            const DungeonRect& rc = rm.rects[0];
            if (rc.w < 6 || rc.h < 6) continue;
            const bool east = r.chance(0.5), south = r.chance(0.5);
            const float x = east ? rc.x + rc.w - 1.5f : rc.x + 1.5f, z = south ? rc.z + rc.h - 1.5f : rc.z + 1.5f;
            p.props.push_back(DungeonThing{ x, z, (float)r.below(628) * 0.01f, r.chance(0.5) ? "Wagon" : "Wheelbarrow" });
            ++placed;
        }
    }
    // Pillared halls in the big plain rooms
    if (st.pillars) {
        for (const DungeonRoom& rm : p.rooms) {
            if (rm.kind == DungeonRoomKind::Plain) raisePillars(p, rm);
        }
    }
    report(0.6f);

    // 5. Doors: on some long corridor runs, where the corridor is alone between the rock for 3 tiles, the rock closes in to one tile
    //    and a door stands in the gap. Never near the way in, the hall or another door.
    {
        auto allowed = [&](int x, int z) {
            const float sx = x - p.spawnX, sz = z - p.spawnZ, tx = x - p.treasureX, tz = z - p.treasureZ;
            return sx * sx + sz * sz >= 10.0f * 10.0f && tx * tx + tz * tz >= (DUNGEON_HALL_RADIUS + 3.0f) * (DUNGEON_HALL_RADIUS + 3.0f);
        };
        std::vector<Run> runs = carve.runs;   // in a shuffled order, so the doors spread over the whole dungeon
        for (int i = (int)runs.size() - 1; i > 0; --i) std::swap(runs[(size_t)i], runs[(size_t)r.below(i + 1)]);
        for (const Run& run : runs) {
            if ((int)p.doors.size() >= 6 + (int)(st.doors * 20.0)) break;   // a handful of doors, a few more in the door-heavy kinds
            if (r.chance(st.doors)) placeDoorOn(p, run, r, allowed);
        }
    }
    // 6. Wall torches: on floor beside a wall, at most one in each 9 by 9 block of tiles (more of them round the treasure hall)
    {
        constexpr int BLOCK = 9;
        const int blocks = (p.size + BLOCK - 1) / BLOCK;
        std::vector<uint8_t> lit((size_t)blocks * blocks, 0);
        for (int z = 1; z < p.size - 1; ++z) {
            for (int x = 1; x < p.size - 1; ++x) {
                if (!p.open(x, z)) continue;
                const size_t b = (size_t)(z / BLOCK) * blocks + (size_t)(x / BLOCK);
                if (lit[b]) continue;
                // The wall side, if there is one: the side with rock beyond this tile
                for (int side = 0; side < 4; ++side) {
                    if (p.open(x + SIDE_DX[side], z + SIDE_DZ[side])) continue;
                    // Not in a corner, so the torch stands clear of the rock beside it; and solid rock behind it three tiles wide and two
                    // deep, so the rock face it hangs on rises fully there (at a corner of the rock it slopes away, and the torch floated)
                    const int ax = SIDE_DZ[side], az = SIDE_DX[side];
                    if (!p.open(x + ax, z + az) || !p.open(x - ax, z - az)) continue;
                    bool solid = true;
                    for (int deep = 1; deep <= 2 && solid; ++deep) {
                        for (int k = -1; k <= 1 && solid; ++k) solid = p.rock(x + SIDE_DX[side] * deep + ax * k, z + SIDE_DZ[side] * deep + az * k);
                    }
                    if (!solid) continue;
                    if (((x * 73856093) ^ (z * 19349663) ^ (int)seed) % 3 != 0) continue;
                    bool byDoor = false;
                    for (const DungeonDoor& d : p.doors) byDoor = byDoor || std::abs(d.x - x) + std::abs(d.z - z) < 3;
                    if (byDoor) continue;
                    p.torches.push_back(DungeonTorch{ x, z, side });
                    lit[b] = 1;
                    break;
                }
            }
        }
    }

    // 7. Glowing mushrooms along the corridors: on a corridor tile beside the rock, at most one cluster in each 13 by 13 block
    {
        constexpr int BLOCK = 13;
        const int blocks = (p.size + BLOCK - 1) / BLOCK;
        std::vector<uint8_t> grown((size_t)blocks * blocks, 0);
        for (int z = 1; z < p.size - 1; ++z) {
            for (int x = 1; x < p.size - 1; ++x) {
                if (p.at(x, z) != DungeonTile::Corridor) continue;
                const size_t b = (size_t)(z / BLOCK) * blocks + (size_t)(x / BLOCK);
                if (grown[b]) continue;
                bool byRock = false;
                for (int side = 0; side < 4; ++side) byRock = byRock || !p.open(x + SIDE_DX[side], z + SIDE_DZ[side]);
                if (!byRock || ((x * 83492791) ^ (z * 2971215073u) ^ seed) % 7 != 0) continue;
                bool byDoor = false;
                for (const DungeonDoor& d : p.doors) byDoor = byDoor || std::abs(d.x - x) + std::abs(d.z - z) < 4;
                if (byDoor) continue;
                p.mushrooms.push_back({ x, z });
                grown[b] = 1;
            }
        }
    }

    // 8. What lies about. Most loot is in chests and barrels standing against the rooms' walls (the throne room's three chests the
    //    richest); a few rooms have a pile on the floor, some dead ends a stash of their own. The things of the kind's own (forges,
    //    bones, fountains, crystals...) stand against the walls too, clear of every way through. Then the keys, a stage at a time.
    {
        const DungeonLook& look = LOOKS[kind];
        int gold = 0;
        const std::vector<int> choices = lootChoices(gold);
        auto lootAt = [&](float x, float z) {
            DungeonLoot l{ x, z, gold, 1 };
            if (gold > 0 && (choices.empty() || r.chance(0.6))) {
                l.count = 3 + r.below(8 + mission * 3);
            } else if (!choices.empty()) {
                l.item = choices[(size_t)r.below((int)choices.size())];
                l.count = 1 + r.below(std::max(1, std::min(5, findItem(l.item) ? findItem(l.item)->maxStackSize : 1)));
            }
            return l;
        };
        Furnisher furnisher(p, r);
        for (const DungeonRoom& room : p.rooms) furnisher.furnish(room, look, lootAt);
        // Dead ends: a pile, as if someone stopped there
        for (int z = 2, placed = 0; z < p.size - 2 && placed < 12; ++z) {
            for (int x = 2; x < p.size - 2 && placed < 12; ++x) {
                if (p.at(x, z) != DungeonTile::Corridor || furnisher.used(x, z)) continue;
                int rocks = 0;
                for (int s = 0; s < 4; ++s) rocks += p.open(x + SIDE_DX[s], z + SIDE_DZ[s]) ? 0 : 1;
                if (rocks < 3 || !r.chance(0.5)) continue;
                const DungeonLoot l = lootAt(x + 0.5f, z + 0.5f);
                if (l.item > 0) p.loot.push_back(l), ++placed;
            }
        }
        // The keys, a stage at a time: with the doors still shut, a key is laid in the part of the dungeon the last door opened (in a
        // chest or barrel there if it has one, else on a room's floor), and one more door beside the ground walked so far is opened;
        // again until every door is open. So a key is always found before the door it opens, and keys turn up all through the dungeon
        // rather than in a heap at the way in. Any key opens any door. The spares go in stashes anywhere.
        const int key = itemTagged(ITEM_TAG_DUNGEON_KEY);
        if (key > 0) {
            const int sx = (int)std::floor(p.spawnX), sz = (int)std::floor(p.spawnZ);
            std::vector<uint8_t> shut((size_t)p.size * p.size, 0), reach, before((size_t)p.size * p.size, 0);
            for (const DungeonDoor& d : p.doors) shut[(size_t)d.z * p.size + d.x] = 1;
            auto layIn = [&](const std::vector<uint8_t>& here, const std::vector<uint8_t>& notIn) {
                auto in = [&](int x, int z) { const size_t k = (size_t)z * p.size + x; return here[k] && !notIn[k]; };
                std::vector<size_t> boxes;
                for (size_t i = 0; i < p.stashes.size(); ++i) {
                    if (in((int)p.stashes[i].x, (int)p.stashes[i].z)) boxes.push_back(i);
                }
                if (!boxes.empty()) {
                    DungeonStash& s = p.stashes[boxes[(size_t)r.below((int)boxes.size())]];
                    s.items.push_back(DungeonLoot{ s.x, s.z, key, 1 });
                    return true;
                }
                std::vector<int> floor, any;
                for (int z = 1; z < p.size - 1; ++z) {
                    for (int x = 1; x < p.size - 1; ++x) {
                        if (!in(x, z) || shut[(size_t)z * p.size + x] || furnisher.used(x, z)) continue;
                        const DungeonTile t = p.at(x, z);
                        if (t == DungeonTile::Room) floor.push_back(z * p.size + x);
                        if (t == DungeonTile::Room || t == DungeonTile::Corridor) any.push_back(z * p.size + x);
                    }
                }
                const std::vector<int>& from = floor.empty() ? any : floor;
                if (from.empty()) return false;
                const int k = from[(size_t)r.below((int)from.size())];
                p.loot.push_back(DungeonLoot{ k % p.size + 0.5f, k / p.size + 0.5f, key, 1 });
                return true;
            };
            for (size_t stage = 0; stage < p.doors.size(); ++stage) {
                reachFrom(p, sx, sz, shut, reach);
                std::vector<size_t> next;
                for (size_t i = 0; i < p.doors.size(); ++i) {
                    const DungeonDoor& d = p.doors[i];
                    if (!shut[(size_t)d.z * p.size + d.x]) continue;
                    for (int s = 0; s < 4; ++s) {
                        const int nx = d.x + SIDE_DX[s], nz = d.z + SIDE_DZ[s];
                        if (p.open(nx, nz) && reach[(size_t)nz * p.size + nx]) {
                            next.push_back(i);
                            break;
                        }
                    }
                }
                if (next.empty()) break;   // the doors left are behind no ground anyone walks: they need no key
                // In what the last door opened; failing that, anywhere walked so far
                if (!layIn(reach, before)) layIn(reach, std::vector<uint8_t>((size_t)p.size * p.size, 0));
                const DungeonDoor& d = p.doors[next[(size_t)r.below((int)next.size())]];
                shut[(size_t)d.z * p.size + d.x] = 0;
                before = reach;
            }
            std::vector<uint8_t> none((size_t)p.size * p.size, 0);
            std::fill(shut.begin(), shut.end(), 0);
            reachFrom(p, sx, sz, shut, reach);
            for (int i = 0; i < st.spareKeys; ++i) layIn(reach, none);
        }
    }
    report(1.0f);
    return p;
}

// ---- The Debug Room's Dungeon scene: the generator's own pieces, set out side by side to be walked through ----

DungeonPlan makeDungeonPieces(DungeonPieceSet set, uint32_t seed, std::vector<DungeonWalk>& walks) {
    DRand r(seed ^ 0x51ECE5u);
    DungeonPlan p;
    p.mission = 1;
    p.seed = seed;
    p.kind = DUNGEON_KINDS - 1;
    p.size = DUNGEON_PIECES_SIZE;
    p.tiles.assign((size_t)p.size * p.size, (uint8_t)DungeonTile::Wall);
    p.treasureX = p.treasureZ = -100.0f;   // no treasure, no way in: nothing is kept away from anything
    p.spawnX = p.spawnZ = -100.0f;
    Carver carve(p);
    carve.wobble = &r;   // corridors wander a little
    walks.clear();
    const int cells = p.size / DUNGEON_CELL;
    std::vector<int> cellRoom((size_t)cells * cells, -1);
    // A room of the kind's own shape in a cell of the grid (big: a square big enough for a lake, a pit, pillars or a throne)
    auto room = [&](int cx, int cz, int kind, bool big) {
        const Style& st = STYLES[kind];
        Shape s;
        if (big) {
            s.rects = { DungeonRect{ 0, 0, 12, 12 } };
            s.w = s.h = 12;
            s.midX = s.midZ = 6.0f;
        } else {
            s = roomShape(r, st.sizeShift, st.mostWings);
        }
        const int slackX = std::max(0, DUNGEON_CELL - PAD * 2 - s.w), slackZ = std::max(0, DUNGEON_CELL - PAD * 2 - s.h);
        const int bx = cx * DUNGEON_CELL + PAD + r.below(slackX + 1), bz = cz * DUNGEON_CELL + PAD + r.below(slackZ + 1);
        DungeonRoom rm;
        rm.box = DungeonRect{ bx, bz, s.w, s.h };
        for (const DungeonRect& k : s.rects) rm.rects.push_back(DungeonRect{ k.x + bx, k.z + bz, k.w, k.h });
        rm.cx = cx;
        rm.cz = cz;
        rm.midX = s.midX + bx;
        rm.midZ = s.midZ + bz;
        for (const DungeonRect& k : rm.rects) carve.rect(k, DungeonTile::Room);
        cellRoom[(size_t)cz * cells + cx] = (int)p.rooms.size();
        p.rooms.push_back(rm);
        return (int)p.rooms.size() - 1;
    };
    // A meeting of corridors with no room: a point the corridors are dug to
    auto crossing = [&](int cx, int cz) {
        DungeonRoom rm;
        rm.midX = cx * DUNGEON_CELL + DUNGEON_CELL * 0.5f;
        rm.midZ = cz * DUNGEON_CELL + DUNGEON_CELL * 0.5f;
        rm.box = DungeonRect{ (int)rm.midX - 1, (int)rm.midZ - 1, 3, 3 };
        rm.rects = { rm.box };
        rm.cx = cx;
        rm.cz = cz;
        return rm;
    };
    auto hall = [&](int x0, int z0) {
        for (int z = z0 - DUNGEON_HALL_RADIUS; z <= z0 + DUNGEON_HALL_RADIUS; ++z) {
            for (int x = x0 - DUNGEON_HALL_RADIUS; x <= x0 + DUNGEON_HALL_RADIUS; ++x) {
                const int dx = x - x0, dz = z - z0;
                if (dx * dx + dz * dz <= DUNGEON_HALL_RADIUS * DUNGEON_HALL_RADIUS) p.tiles[(size_t)z * p.size + x] = (uint8_t)DungeonTile::Hall;
            }
        }
    };
    // A walk to test: from a room's middle (or a spot) to another's
    auto walk = [&](float fx, float fz, float tx, float tz, int piece, const std::string& what) {
        walks.push_back(DungeonWalk{ fx, fz, tx, tz, piece, what });
    };
    auto mid = [&](int i) { return std::pair<float, float>{ std::floor(p.rooms[(size_t)i].midX) + 0.5f, std::floor(p.rooms[(size_t)i].midZ) + 0.5f }; };
    // The kind's finish on a piece's rooms: caves, pillars, doors (all doors on doorRuns), then chests and things
    struct Finish {
        int kind;
        size_t firstRoom, firstRun;
        bool doors;
    };
    auto finishPiece = [&](const Finish& f, size_t endRoom, size_t endRun) {
        const Style& st = STYLES[f.kind];
        if (f.doors) {
            for (size_t i = f.firstRun; i < endRun; ++i) placeDoorOn(p, carve.runs[i], r, [](int, int) { return true; });
        }
        if (st.pillars) {
            for (size_t i = f.firstRoom; i < endRoom; ++i) {
                if (p.rooms[i].kind == DungeonRoomKind::Plain) raisePillars(p, p.rooms[i]);
            }
        }
    };
    const int pieceCells = 6;
    const int across = cells / pieceCells;
    auto names = [&](int kind) { return std::string(STYLES[kind].nameKey).substr(13); };   // "DUNGEON_KIND_EMBER" -> "EMBER"
    int count = set == DungeonPieceSet::Pairs ? 128 : 64;
    for (int i = 0; i < count; ++i) {
        const int kind = set == DungeonPieceSet::Special ? (i * 5) % DUNGEON_KINDS : i % DUNGEON_KINDS;
        const Style& st = STYLES[kind];
        const size_t firstRoom = p.rooms.size(), firstRun = carve.runs.size();
        int c0 = 0, r0 = 0;
        if (set == DungeonPieceSet::Pairs) {
            c0 = (i % across) * pieceCells;
            r0 = (i / across) * 3;   // 8 across by 16 down, each 6 cells by 3
        } else {
            c0 = (i % across) * pieceCells;
            r0 = (i / across) * pieceCells;
        }
        const bool doors = (i / DUNGEON_KINDS) % 2 == 1;
        std::string what = names(kind);
        if (set == DungeonPieceSet::Pairs) {
            // Two rooms, side by side or a cell up or down, 0 to 3 cells apart: a short or long passage, straight or round a corner
            const int gap = i % 4, dz = (i / 4) % 3 - 1;
            const int a = room(c0, r0 + 1, kind, false), b = room(c0 + 1 + gap, r0 + 1 + dz, kind, false);
            carve.join(p.rooms[(size_t)a], p.rooms[(size_t)b], r);
            what += " pair gap " + std::to_string(gap) + (dz ? " offset" : "") + (doors ? " doors" : "");
            if (st.caves) {
                for (int k : { a, b }) {
                    const int x0 = p.rooms[(size_t)k].cx * DUNGEON_CELL + 1, z0 = p.rooms[(size_t)k].cz * DUNGEON_CELL + 1;
                    digCaves(p, p.rooms[(size_t)k], r, x0, z0, x0 + DUNGEON_CELL - 3, z0 + DUNGEON_CELL - 3);
                }
            }
            const auto [ax, az] = mid(a);
            const auto [bx, bz] = mid(b);
            walk(ax, az, bx, bz, i, what);
        } else if (set == DungeonPieceSet::Crossings) {
            // A middle (a room, or corridors meeting with no room) with rooms on three or four sides, one or two cells out
            const bool four = i % 2 == 1, roomHub = (i / 2) % 2 == 0;
            const int out = 1 + (i / 4) % 2, skip = (i / 8) % 4;
            const int hx = c0 + 2, hz = r0 + 2;
            DungeonRoom hub = roomHub ? p.rooms[(size_t)room(hx, hz, kind, false)] : crossing(hx, hz);
            std::vector<int> arms;
            const int DIRS[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
            for (int d = 0; d < 4; ++d) {
                if (!four && d == skip) continue;
                const int k = room(hx + DIRS[d][0] * out, hz + DIRS[d][1] * out, kind, false);
                carve.join(hub, p.rooms[(size_t)k], r);
                arms.push_back(k);
            }
            what += std::string(four ? " 4-way" : " 3-way") + (roomHub ? " room" : " crossing") + " out " + std::to_string(out) + (doors ? " doors" : "");
            if (st.caves) {
                for (size_t k = firstRoom; k < p.rooms.size(); ++k) {
                    const int x0 = p.rooms[k].cx * DUNGEON_CELL + 1, z0 = p.rooms[k].cz * DUNGEON_CELL + 1;
                    digCaves(p, p.rooms[k], r, x0, z0, x0 + DUNGEON_CELL - 3, z0 + DUNGEON_CELL - 3);
                }
            }
            for (size_t a = 0; a < arms.size(); ++a) {
                for (size_t b = a + 1; b < arms.size(); ++b) {
                    const auto [ax, az] = mid(arms[a]);
                    const auto [bx, bz] = mid(arms[b]);
                    walk(ax, az, bx, bz, i, what);
                }
            }
        } else {
            // The rooms that are not plain, and the dungeon's other parts, each between ordinary rooms
            const int variant = i % 8;
            const std::vector<const char*> wild{ "Boar", "Wolf", "Snake" };
            switch (variant) {
            case 0: {   // the throne room, a dead end off a room
                const int a = room(c0 + 1, r0 + 2, kind, false), t = room(c0 + 3, r0 + 2, kind, true);
                carve.join(p.rooms[(size_t)a], p.rooms[(size_t)t], r);
                makeThroneRoom(p, p.rooms[(size_t)t], r, false);
                const auto [ax, az] = mid(a);
                const DungeonRect& b = p.rooms[(size_t)t].rects[0];
                walk(ax, az, b.x + b.w * 0.5f, b.z + b.h * 0.5f, i, what + " throne room");
                break;
            }
            case 1:     // a lava lake between two rooms
            case 2:     // a sunken pit between two rooms
            case 3: {   // a pillared hall between two rooms
                const int a = room(c0, r0 + 2, kind, false), m = room(c0 + 2, r0 + 2, kind, true), b = room(c0 + 4, r0 + 2, kind, false);
                carve.join(p.rooms[(size_t)a], p.rooms[(size_t)m], r);
                carve.join(p.rooms[(size_t)m], p.rooms[(size_t)b], r);
                if (variant == 1) makeLavaRoom(p, p.rooms[(size_t)m], r);
                else if (variant == 2) makePitRoom(p, p.rooms[(size_t)m], r, 0, wild);
                else raisePillars(p, p.rooms[(size_t)m]);
                const auto [ax, az] = mid(a);
                const auto [bx, bz] = mid(b);
                walk(ax, az, bx, bz, i, what + (variant == 1 ? " lava room" : variant == 2 ? " pit room" : " pillared hall"));
                break;
            }
            case 4:     // the treasure hall with rooms round it
            case 6: {   // ...and a ring corridor round it
                const int hx = c0 * DUNGEON_CELL + 3 * DUNGEON_CELL, hz = r0 * DUNGEON_CELL + 3 * DUNGEON_CELL;
                hall(hx, hz);
                DungeonRoom hub;
                hub.midX = (float)hx;
                hub.midZ = (float)hz;
                const int a = room(c0, r0 + 2 + (i / 8) % 2, kind, false), b = room(c0 + 5, r0 + 1 + (i / 16) % 3, kind, false);
                carve.join(hub, p.rooms[(size_t)a], r);
                carve.join(hub, p.rooms[(size_t)b], r);
                if (variant == 6) {
                    const int R = DUNGEON_HALL_RADIUS + 10;
                    carve.across(hx - R, hx + R, hz - R);
                    carve.across(hx - R, hx + R, hz + R);
                    carve.down(hz - R, hz + R, hx - R);
                    carve.down(hz - R, hz + R, hx + R);
                }
                const auto [ax, az] = mid(a);
                const auto [bx, bz] = mid(b);
                walk(ax, az, hx + 0.5f, hz + 0.5f, i, what + (variant == 6 ? " ring to hall" : " room to hall"));
                walk(ax, az, bx, bz, i, what + (variant == 6 ? " ring across hall" : " across hall"));
                break;
            }
            case 5: {   // the start chamber, joined to a room or two
                const int s = room(c0 + 1, r0 + 2, kind, false), a = room(c0 + 3, r0 + 2 + (i / 8) % 2 - 0, kind, false);
                carve.join(p.rooms[(size_t)s], p.rooms[(size_t)a], r);
                p.rooms[(size_t)s].kind = DungeonRoomKind::Start;
                const int cx = std::clamp((int)p.rooms[(size_t)s].midX, (c0 + 1) * DUNGEON_CELL + 5, (c0 + 1) * DUNGEON_CELL + DUNGEON_CELL - 6);
                const int cz = std::clamp((int)p.rooms[(size_t)s].midZ, (r0 + 2) * DUNGEON_CELL + 5, (r0 + 2) * DUNGEON_CELL + DUNGEON_CELL - 6);
                startChamber(p, carve, p.rooms[(size_t)s], cx, cz);
                const auto [ax, az] = mid(a);
                walk(cx + 0.5f, cz + 0.5f, ax, az, i, what + " start chamber");
                break;
            }
            default: {   // a long corridor with a door, and a dead end off it
                const int a = room(c0, r0 + 2, kind, false), b = room(c0 + 5, r0 + 2, kind, false);
                carve.join(p.rooms[(size_t)a], p.rooms[(size_t)b], r);
                // Off the longest straight of that corridor, halfway along it, a dead end 14 long to one side
                const size_t joinEnd = carve.runs.size();
                size_t longest = firstRun;
                for (size_t k = firstRun; k < joinEnd; ++k) {
                    if (carve.runs[k].to - carve.runs[k].from > carve.runs[longest].to - carve.runs[longest].from) longest = k;
                }
                const Run main = carve.runs[longest];
                const int along = (main.from + main.to) / 2, sideWay = i % 2 ? 14 : -14;
                int endX = 0, endZ = 0;
                if (main.alongX) {
                    carve.down(main.at, main.at + sideWay, along);
                    endX = along, endZ = main.at + sideWay;
                } else {
                    carve.across(main.at, main.at + sideWay, along);
                    endX = main.at + sideWay, endZ = along;
                }
                for (size_t k = firstRun; k < joinEnd; ++k) placeDoorOn(p, carve.runs[k], r, [&](int x, int z) { return std::abs(x - along) + std::abs(z - along) > 0 && std::abs((main.alongX ? x : z) - along) > 4; });
                const auto [ax, az] = mid(a);
                const auto [bx, bz] = mid(b);
                walk(ax, az, bx, bz, i, what + " door corridor");
                walk(ax, az, endX + 0.5f, endZ + 0.5f, i, what + " to dead end");
                break;
            }
            }
        }
        finishPiece(Finish{ kind, firstRoom, firstRun, doors && set != DungeonPieceSet::Special }, p.rooms.size(), carve.runs.size());
        Furnisher furnisher(p, r);
        for (size_t k = firstRoom; k < p.rooms.size(); ++k) furnisher.furnish(p.rooms[k], LOOKS[kind], [](float x, float z) { return DungeonLoot{ x, z, 0, 0 }; });
    }
    return p;
}

namespace {

// The walls as the ground: a corner rises only where all four tiles round it are rock, so every floor tile stays flat and the rock
// rises steeply from its edge
class DungeonSource : public ChunkSource {
public:
    explicit DungeonSource(std::shared_ptr<const DungeonPlan> plan) : plan_(std::move(plan)) {
        surface_.ground = surfaceTilePixels(GROUND_TILE_SPEC);
        surface_.water = surfaceTilePixels(WATER_TILE_SPEC);
        theme_ = themePresets()[themePresetNamed("abyss")].theme;
        theme_.waterShown = 0;
        theme_.fog = 18;
        theme_.ambient = 34;
        theme_.sunStrength = 18;
        theme_.modelLight = 70;
        theme_.lightColor = LOOKS[plan_->kind].light;   // each kind's own light
    }
    int size() const override { return plan_->size; }
    float floorY() const override { return -2.0f; }
    const WorldSurface& surface() const override { return surface_; }
    bool streamed() const override { return false; }
    const MapTheme* theme() const override { return &theme_; }
    bool walledIn() const override { return true; }
    bool fill(int cx, int cz, ChunkData& out) const override {
        out = emptyChunk(cx, cz);
        const DungeonPlan& p = *plan_;
        for (int j = 0; j < CHUNK_TILES; ++j) {
            for (int i = 0; i < CHUNK_TILES; ++i) {
                const int x = cx * CHUNK_TILES + i, z = cz * CHUNK_TILES + j;
                const size_t o = (size_t)j * CHUNK_TILES + i;
                const DungeonTile t = p.at(x, z);
                out.walk[o] = p.open(x, z) ? 1 : 0;
                const DungeonLook& look = LOOKS[p.kind];
                out.biome[o] = (uint8_t)(t == DungeonTile::Wall ? look.wall : t == DungeonTile::Corridor ? look.corridor
                                         : t == DungeonTile::Hall ? Biome::Road : t == DungeonTile::Lava ? Biome::Lava
                                         : t == DungeonTile::Pit ? Biome::Scree : t == DungeonTile::Throne ? Biome::Clay : look.floor);
            }
        }
        for (int j = 0; j < CHUNK_CORNERS; ++j) {
            for (int i = 0; i < CHUNK_CORNERS; ++i) {
                const int x = cx * CHUNK_TILES + i, z = cz * CHUNK_TILES + j;
                // A corner rises in rock where all four tiles round it are rock, and sinks where all four are a pit's floor (or a lava
                // lake's, a little)
                auto all = [&](DungeonTile k) { return p.at(x, z) == k && p.at(x - 1, z) == k && p.at(x, z - 1) == k && p.at(x - 1, z - 1) == k; };
                const float lift = all(DungeonTile::Wall) ? DUNGEON_WALL_HEIGHT : all(DungeonTile::Pit) ? -DUNGEON_PIT_DEPTH
                                   : all(DungeonTile::Lava) ? -0.35f : 0.0f;
                out.heights[(size_t)j * CHUNK_CORNERS + i] = DUNGEON_FLOOR_Y + lift;
            }
        }
        return true;
    }

private:
    std::shared_ptr<const DungeonPlan> plan_;
    WorldSurface surface_;
    MapTheme theme_;
};

// The meadow in the dark: grass and a pool in a circle, lit by the light from above, and nothing past it
class LobbySource : public ChunkSource {
public:
    LobbySource() {
        surface_.ground = surfaceTilePixels(GROUND_TILE_SPEC);
        surface_.water = surfaceTilePixels(WATER_TILE_SPEC);
        theme_ = themePresets()[themePresetNamed("abyss")].theme;
        theme_.lightColor = 0xFFF4DC;
        theme_.sunStrength = 85;
        theme_.ambient = 42;
        theme_.shadows = 50;
        theme_.modelLight = 25;
        theme_.fog = 0;
        // A starry galaxy overhead, and nothing at all below the horizon
        theme_.skyKind = (int)SkyKind::Galaxy;
        theme_.skyBlackBelow = 1;
        theme_.stars = 100;
        theme_.sunShown = false;
        theme_.moonShown = false;
        theme_.cloudsShown = 0;   // no clouds under a clear galaxy, and no cloud shadows sliding over the meadow
        theme_.treeDay = 170;     // midsummer: the trees are always in full leaf
        theme_.waterShown = 1;
        theme_.waterColor = 0x2E9FB0;
        theme_.waterDeepColor = 0x0E4A5A;
        theme_.waterOpacity = 100;
        theme_.waterGlow = 10;
        theme_.groundTintAmount = 0;
    }
    int size() const override { return DUNGEON_LOBBY_SIZE; }
    float floorY() const override { return -2.0f; }
    const WorldSurface& surface() const override { return surface_; }
    bool streamed() const override { return false; }
    const MapTheme* theme() const override { return &theme_; }
    bool walledIn() const override { return true; }
    bool fill(int cx, int cz, ChunkData& out) const override {
        out = emptyChunk(cx, cz);
        for (int j = 0; j < CHUNK_TILES; ++j) {
            for (int i = 0; i < CHUNK_TILES; ++i) {
                const int x = cx * CHUNK_TILES + i, z = cz * CHUNK_TILES + j;
                const size_t o = (size_t)j * CHUNK_TILES + i;
                const float pool = poolAt(x + 0.5f, z + 0.5f);
                if (!inside(x + 0.5f, z + 0.5f)) {
                    out.biome[o] = BIOME_VOID;
                } else if (pool < 1.0f) {
                    out.biome[o] = (uint8_t)Biome::Silt;
                } else if (pool < 1.35f) {
                    out.biome[o] = (uint8_t)Biome::Beach;
                    out.walk[o] = 1;
                } else {
                    // Grass, with patches of taller growth round the pool's oasis
                    const bool oasis = pool < 2.4f;
                    out.biome[o] = (uint8_t)(oasis ? Biome::Forest : Biome::Grass);
                    out.veg[o] = (uint8_t)(oasis ? 250 : 222 + ((x * 31 + z * 17) % 24));
                    out.walk[o] = dungeonLobbyBlocked(x, z) ? 0 : 1;
                }
            }
        }
        for (int j = 0; j < CHUNK_CORNERS; ++j) {
            for (int i = 0; i < CHUNK_CORNERS; ++i) {
                const int x = cx * CHUNK_TILES + i, z = cz * CHUNK_TILES + j;
                const float pool = poolAt((float)x, (float)z);
                out.heights[(size_t)j * CHUNK_CORNERS + i] = pool < 1.0f ? DUNGEON_FLOOR_Y - 3.0f * (1.0f - pool) : DUNGEON_FLOOR_Y;   // the pool's floor dips under the water
            }
        }
        return true;
    }
    static bool inside(float x, float z) {
        const float dx = x - DUNGEON_LOBBY_MID, dz = z - DUNGEON_LOBBY_MID;
        return dx * dx + dz * dz <= (float)DUNGEON_LOBBY_RADIUS * DUNGEON_LOBBY_RADIUS;
    }
    // Under 1 inside the pool's oval, 1 at its edge
    static float poolAt(float x, float z) {
        const float dx = (x - DUNGEON_POOL_X) / DUNGEON_POOL_RX, dz = (z - DUNGEON_POOL_Z) / DUNGEON_POOL_RZ;
        return std::sqrt(dx * dx + dz * dz);
    }

private:
    WorldSurface surface_;
    MapTheme theme_;
};

}   // namespace

std::shared_ptr<const ChunkSource> dungeonChunkSource(std::shared_ptr<const DungeonPlan> plan) {
    return std::make_shared<DungeonSource>(std::move(plan));
}

std::shared_ptr<const ChunkSource> dungeonLobbySource() { return std::make_shared<LobbySource>(); }

bool dungeonLobbyGrass(int x, int z) {
    return LobbySource::inside(x + 0.5f, z + 0.5f) && LobbySource::poolAt(x + 0.5f, z + 0.5f) >= 1.35f;
}

std::string dungeonStateText(const DungeonState& d) {
    std::ostringstream out;
    out << d.mission << ' ' << d.bestScore << ' ' << d.totalScore << ' ' << d.done << ' ' << d.layout << ' ' << d.seed << ' ' << d.kind
        << ' ' << d.madeAt << ' ' << d.seenSeed << ' ' << d.seenKind << ' ' << dungeonSeenText(d.seen) << ' ' << d.scale << ' ' << d.seenScale;
    return out.str();
}

std::string dungeonSeenText(const std::vector<uint8_t>& seen) {
    if (seen.empty()) return "-";
    std::string out;
    uint8_t now = 0;
    size_t run = 0;
    for (uint8_t v : seen) {
        if ((v != 0) == (now != 0)) {
            ++run;
            continue;
        }
        out += std::to_string(run) + ',';
        now = v ? 1 : 0;
        run = 1;
    }
    return out + std::to_string(run);
}

std::vector<uint8_t> dungeonSeenFromText(const std::string& text) {
    std::vector<uint8_t> out;
    if (text.empty() || text == "-") return out;
    uint8_t now = 0;
    size_t at = 0;
    while (at <= text.size()) {
        size_t end = text.find(',', at);
        if (end == std::string::npos) end = text.size();
        const long long n = std::atoll(text.substr(at, end - at).c_str());
        if (n < 0 || out.size() + (size_t)n > (size_t)DUNGEON_SIZE * DUNGEON_SIZE * 4) return {};
        out.insert(out.end(), (size_t)n, now);
        now = now ? 0 : 1;
        at = end + 1;
    }
    return out;
}

bool dungeonStateFromText(const std::string& text, DungeonState& d) {
    std::istringstream in(text);
    DungeonState got;
    if (!(in >> got.mission >> got.bestScore >> got.totalScore >> got.done)) return false;
    if (!(in >> got.layout)) got.layout = 1;   // from before the layout was written
    if (!(in >> got.seed >> got.kind >> got.madeAt)) got.seed = 0, got.kind = 0, got.madeAt = 0;   // from before the Portal kept its dungeon
    std::string seen;
    if (in >> got.seenSeed >> got.seenKind >> seen) got.seen = dungeonSeenFromText(seen);   // from before the fog of war: none seen
    if (!(in >> got.scale >> got.seenScale)) got.scale = 2, got.seenScale = got.seen.empty() ? -1 : 2;   // from before the sizes: large
    got.scale = std::clamp(got.scale, 0, DUNGEON_SCALES - 1);
    got.kind = ((got.kind % DUNGEON_KINDS) + DUNGEON_KINDS) % DUNGEON_KINDS;
    got.mission = std::max(1, got.mission);
    got.on = true;
    d = got;
    return true;
}

long long dungeonTreasureWorth(int mission) { return 500 + 250LL * std::max(0, mission - 1); }

long long dungeonQuickBonus(int mission, int seconds) {
    // Up to the treasure's worth again, for reaching it in a minute; nothing after ten
    const long long most = dungeonTreasureWorth(mission);
    const int over = std::clamp(seconds - 60, 0, 540);
    return most * (540 - over) / 540;
}
