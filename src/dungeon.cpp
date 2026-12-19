#include "dungeon.h"
#include <algorithm>
#include <cmath>
#include <random>
#include <sstream>
#include "biome.h"
#include "build.h"
#include "commerce.h"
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

// A base rectangle and 0 to 3 wings on different sides: a rectangle, an L or T, a U or Z, or a cross
Shape roomShape(DRand& r) {
    const int most = DUNGEON_CELL - PAD * 2;   // 12
    const double size = r.unit();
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
    const int wings = roll < 0.20 ? 0 : roll < 0.55 ? 1 : roll < 0.85 ? 2 : 3;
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
    void across(int x0, int x1, int z) {
        runs.push_back(Run{ true, std::min(x0, x1), std::max(x0, x1), z });
        for (int x = std::min(x0, x1); x <= std::max(x0, x1); ++x) {
            for (int k = -1; k <= 1; ++k) dig(x, z + k);
        }
    }
    void down(int z0, int z1, int x) {
        runs.push_back(Run{ false, std::min(z0, z1), std::max(z0, z1), x });
        for (int z = std::min(z0, z1); z <= std::max(z0, z1); ++z) {
            for (int k = -1; k <= 1; ++k) dig(x + k, z);
        }
    }
    void join(const DungeonRoom& a, const DungeonRoom& b, DRand& r) {
        const int ax = (int)a.midX, az = (int)a.midZ, bx = (int)b.midX, bz = (int)b.midZ;
        if (r.chance(0.5)) {
            across(ax, bx, az);
            down(az, bz, bx);
        } else {
            down(az, bz, ax);
            across(ax, bx, bz);
        }
    }

private:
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

}   // namespace

DungeonPlan makeDungeon(int mission, uint32_t seed) {
    mission = std::max(1, mission);
    DRand r(seed ^ 0xD0A6E0u);
    DungeonPlan p;
    p.mission = mission;
    p.seed = seed;
    p.size = DUNGEON_SIZE;
    p.tiles.assign((size_t)p.size * p.size, (uint8_t)DungeonTile::Wall);
    Carver carve(p);
    const int mid = p.size / 2;
    const DungeonRect hall{ mid - DUNGEON_HALL_RADIUS - 2, mid - DUNGEON_HALL_RADIUS - 2, 2 * DUNGEON_HALL_RADIUS + 4, 2 * DUNGEON_HALL_RADIUS + 4 };

    // 1. A room in most cells of the grid, none on the treasure hall
    std::vector<int> cellRoom((size_t)GRID * GRID, -1);
    for (int cz = 0; cz < GRID; ++cz) {
        for (int cx = 0; cx < GRID; ++cx) {
            if (r.chance(0.15)) continue;
            const Shape s = roomShape(r);
            const int slackX = std::max(0, DUNGEON_CELL - PAD * 2 - s.w), slackZ = std::max(0, DUNGEON_CELL - PAD * 2 - s.h);
            const int bx = cx * DUNGEON_CELL + PAD + r.below(slackX + 1), bz = cz * DUNGEON_CELL + PAD + r.below(slackZ + 1);
            const DungeonRect box{ bx, bz, s.w, s.h };
            if (box.x < 2 || box.z < 2 || box.x + box.w > p.size - 2 || box.z + box.h > p.size - 2) continue;
            if (overlaps(box, hall)) continue;
            bool clash = false;
            for (const DungeonRoom& o : p.rooms) clash = clash || overlaps(box, o.box);
            if (clash) continue;
            DungeonRoom room;
            room.box = box;
            for (const DungeonRect& k : s.rects) room.rects.push_back(DungeonRect{ k.x + bx, k.z + bz, k.w, k.h });
            room.cx = cx;
            room.cz = cz;
            room.midX = s.midX + bx;
            room.midZ = s.midZ + bz;
            cellRoom[(size_t)cz * GRID + cx] = (int)p.rooms.size();
            p.rooms.push_back(room);
            for (const DungeonRect& k : room.rects) carve.rect(k, DungeonTile::Room);
        }
    }

    // 2. Every room joined: a walk through the grid from the first room to the rooms beside it, any room left over joined to the
    //    nearest joined one, and a few extra corridors so it is not all dead ends
    const int n = (int)p.rooms.size();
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
            stack.push_back(k);
        }
    };
    if (n > 0) {
        seen[0] = 1;
        walk(0);
        for (;;) {
            int left = -1;
            for (int i = 0; i < n && left < 0; ++i) left = seen[(size_t)i] ? -1 : i;
            if (left < 0) break;
            int best = 0, bestD = 1 << 30;
            for (int i = 0; i < n; ++i) {
                if (!seen[(size_t)i]) continue;
                const int dx = p.rooms[(size_t)i].cx - p.rooms[(size_t)left].cx, dz = p.rooms[(size_t)i].cz - p.rooms[(size_t)left].cz;
                if (dx * dx + dz * dz < bestD) bestD = dx * dx + dz * dz, best = i;
            }
            carve.join(p.rooms[(size_t)best], p.rooms[(size_t)left], r);
            seen[(size_t)left] = 1;
            walk(left);
        }
        for (int i = 0; i < n; ++i) {
            for (const auto& d : DIRS) {
                const int nx = p.rooms[(size_t)i].cx + d[0], nz = p.rooms[(size_t)i].cz + d[1];
                if (nx < 0 || nz < 0 || nx >= GRID || nz >= GRID) continue;
                const int k = cellRoom[(size_t)nz * GRID + nx];
                if (k > i && r.chance(0.08)) carve.join(p.rooms[(size_t)i], p.rooms[(size_t)k], r);
            }
        }
    }

    // 3. The treasure hall at the middle, and corridors from it to the nearest room on each side
    for (int z = mid - DUNGEON_HALL_RADIUS; z <= mid + DUNGEON_HALL_RADIUS; ++z) {
        for (int x = mid - DUNGEON_HALL_RADIUS; x <= mid + DUNGEON_HALL_RADIUS; ++x) {
            const int dx = x - mid, dz = z - mid;
            if (dx * dx + dz * dz <= DUNGEON_HALL_RADIUS * DUNGEON_HALL_RADIUS) p.tiles[(size_t)z * p.size + x] = (uint8_t)DungeonTile::Hall;
        }
    }
    {
        DungeonRoom hub;
        hub.midX = hub.midZ = (float)mid;
        for (const auto& d : DIRS) {
            int best = -1;
            float bestD = 1e30f;
            for (int i = 0; i < n; ++i) {
                const float dx = p.rooms[(size_t)i].midX - mid, dz = p.rooms[(size_t)i].midZ - mid;
                if (dx * d[0] + dz * d[1] <= std::abs(dx * d[1]) + std::abs(dz * d[0])) continue;   // not on this side
                if (dx * dx + dz * dz < bestD) bestD = dx * dx + dz * dz, best = i;
            }
            if (best >= 0) carve.join(hub, p.rooms[(size_t)best], r);
        }
    }
    p.treasureX = p.treasureZ = (float)mid + 0.5f;

    // 4. The way in: from a random edge straight in until it meets the dungeon
    {
        const int edge = r.below(4);
        int x = 0, z = 0, dx = 0, dz = 0;
        const int along = 16 + r.below(p.size - 32);
        if (edge == 0) x = along, z = 1, dz = 1;
        else if (edge == 1) x = along, z = p.size - 2, dz = -1;
        else if (edge == 2) x = 1, z = along, dx = 1;
        else x = p.size - 2, z = along, dx = -1;
        std::vector<std::pair<int, int>> path;
        for (int step = 0; step < p.size; ++step) {
            if (x < 1 || z < 1 || x >= p.size - 1 || z >= p.size - 1) break;
            bool hit = false;
            if (step > 3) {
                for (int k = -1; k <= 1; ++k) hit = hit || p.open(x + (dz != 0 ? k : 0), z + (dx != 0 ? k : 0));
            }
            if (hit) break;
            path.push_back({ x, z });
            for (int k = -1; k <= 1; ++k) carve.dig(x + (dz != 0 ? k : 0), z + (dx != 0 ? k : 0));
            x += dx;
            z += dz;
        }
        const std::pair<int, int> at = path.empty() ? std::pair<int, int>{ (int)p.rooms[0].midX, (int)p.rooms[0].midZ } : path[std::min<size_t>(3, path.size() - 1)];
        carve.rect(DungeonRect{ at.first - 2, at.second - 2, 5, 5 }, DungeonTile::Corridor);
        p.spawnX = at.first + 0.5f;
        p.spawnZ = at.second + 0.5f;
        p.spawnYaw = std::atan2((float)dx, (float)dz);
    }

    // 4b. What the rooms are: the throne room (the largest big room well away from the way in), lava lakes and sunken pits in some of
    //     the other big ones, the rest plain. A lake or a pit takes only the tiles with room all round them for two tiles, so a ledge two
    //     tiles wide runs round it and every way into the room still meets every other.
    {
        auto awayFromStart = [&](const DungeonRoom& rm, float most) {
            const float dx = rm.midX - p.spawnX, dz = rm.midZ - p.spawnZ;
            return dx * dx + dz * dz > most * most;
        };
        auto interior = [&](const DungeonRoom& rm) {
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
        };
        auto set = [&](int x, int z, DungeonTile t) { p.tiles[(size_t)z * p.size + x] = (uint8_t)t; };
        int throne = -1, throneArea = 0;
        for (int i = 0; i < n; ++i) {
            const DungeonRect& b = p.rooms[(size_t)i].rects[0];
            if (b.w < 9 || b.h < 9 || !awayFromStart(p.rooms[(size_t)i], 60.0f)) continue;
            if (b.w * b.h > throneArea) throneArea = b.w * b.h, throne = i;
        }
        if (throne >= 0) {
            DungeonRoom& rm = p.rooms[(size_t)throne];
            rm.kind = DungeonRoomKind::Throne;
            for (const DungeonRect& k : rm.rects) {
                for (int z = k.z; z < k.z + k.h; ++z) {
                    for (int x = k.x; x < k.x + k.w; ++x) {
                        if (p.at(x, z) == DungeonTile::Room) set(x, z, DungeonTile::Throne);
                    }
                }
            }
            // The throne against the base's north side, facing south into the room, a torch either side; the boss waits before it
            const DungeonRect& b = rm.rects[0];
            const float tx = b.x + b.w * 0.5f, tz = b.z + 1.2f;
            p.props.push_back(DungeonThing{ tx, tz, 0.0f, "DungeonThrone" });
            p.props.push_back(DungeonThing{ tx - 2.0f, tz, 0.0f, "StandingTorch" });
            p.props.push_back(DungeonThing{ tx + 2.0f, tz, 0.0f, "StandingTorch" });
            static const char* const BOSSES[] = { "Gorlicorn", "Griffin", "Manticore" };
            p.bossX = tx;
            p.bossZ = tz + 3.5f;
            p.mobs.push_back(DungeonThing{ p.bossX, p.bossZ, 0.0f, BOSSES[r.below(3)], true });
        }
        std::vector<int> order((size_t)n);
        for (int i = 0; i < n; ++i) order[(size_t)i] = i;
        for (int i = n - 1; i > 0; --i) std::swap(order[(size_t)i], order[(size_t)r.below(i + 1)]);
        int lavaLeft = 2 + r.below(2) + std::min(3, mission / 2), pitLeft = 1 + r.below(2) + std::min(2, mission / 3);
        std::vector<const char*> wild{ "Boar", "Wolf", "Snake" };
        if (mission >= 2) wild.push_back("Bear");
        for (int i : order) {
            DungeonRoom& rm = p.rooms[(size_t)i];
            const DungeonRect& b = rm.rects[0];
            if (rm.kind != DungeonRoomKind::Plain || b.w < 8 || b.h < 8 || !awayFromStart(rm, 24.0f)) continue;
            const bool pitFits = b.w >= 9 && b.h >= 9 && pitLeft > 0;
            const bool lava = lavaLeft > 0 && (!pitFits || r.chance(0.55));
            if (!lava && !pitFits) continue;
            const std::vector<std::pair<int, int>> in = interior(rm);
            if (in.size() < 9) continue;
            if (lava) {
                rm.kind = DungeonRoomKind::Lava;
                --lavaLeft;
                for (const auto& [x, z] : in) set(x, z, DungeonTile::Lava);
                // Glowing rocks in the lake: its light
                const int rocks = 2 + std::min(3, (int)in.size() / 20);
                for (int k = 0; k < rocks; ++k) {
                    const auto& [x, z] = in[(size_t)r.below((int)in.size())];
                    p.props.push_back(DungeonThing{ x + 0.5f, z + 0.5f, (float)r.below(628) * 0.01f, "LavaRock" });
                }
            } else {
                rm.kind = DungeonRoomKind::Pit;
                --pitLeft;
                for (const auto& [x, z] : in) set(x, z, DungeonTile::Pit);
                // Bones on its floor, and wild animals that live down there; only the floor's own tiles, not its sloping edge
                std::vector<std::pair<int, int>> floor;
                for (const auto& [x, z] : in) {
                    bool deep = true;
                    for (int s = 0; s < 4; ++s) deep = deep && p.at(x + SIDE_DX[s], z + SIDE_DZ[s]) == DungeonTile::Pit;
                    if (deep) floor.push_back({ x, z });
                }
                if (floor.empty()) floor = in;
                const int bones = 3 + r.below(4), beasts = 2 + r.below(3) + std::min(3, mission / 2);
                for (int k = 0; k < bones; ++k) {
                    const auto& [x, z] = floor[(size_t)r.below((int)floor.size())];
                    p.props.push_back(DungeonThing{ x + 0.5f, z + 0.5f, (float)r.below(628) * 0.01f, "Boneheap" });
                }
                for (int k = 0; k < beasts; ++k) {
                    const auto& [x, z] = floor[(size_t)r.below((int)floor.size())];
                    p.mobs.push_back(DungeonThing{ x + 0.5f, z + 0.5f, 0.0f, wild[(size_t)r.below((int)wild.size())] });
                }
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
            if (!r.chance(0.45)) continue;
            const DungeonRoom& rm = p.rooms[(size_t)plain[next]];
            const char* kind = foes[(size_t)r.below((int)foes.size())];
            const int group = std::min(foesLeft, 1 + r.below(3));
            for (int k = 0; k < group; ++k) {
                const DungeonRect& rc = rm.rects[(size_t)r.below((int)rm.rects.size())];
                const int x = rc.x + 1 + r.below(std::max(1, rc.w - 2)), z = rc.z + 1 + r.below(std::max(1, rc.h - 2));
                if (!p.open(x, z)) continue;
                p.mobs.push_back(DungeonThing{ x + 0.5f, z + 0.5f, 0.0f, kind });
                --foesLeft;
            }
        }
        const int carts = 3 + r.below(4);
        for (int k = 0, placed = 0; k < n * 2 && placed < carts; ++k) {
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

    // 5. Doors: on some long corridor runs, where the corridor is alone between the rock for 3 tiles, the rock closes in to one tile
    //    and a door stands in the gap. Never near the way in, the hall or another door.
    {
        auto clearFor = [&](const Run& run, int along) {
            for (int a = along - 1; a <= along + 1; ++a) {
                for (int k = -2; k <= 2; ++k) {
                    const int x = run.alongX ? a : run.at + k, z = run.alongX ? run.at + k : a;
                    const DungeonTile t = p.at(x, z);
                    if (std::abs(k) <= 1 ? t != DungeonTile::Corridor : t != DungeonTile::Wall) return false;
                }
            }
            return true;
        };
        for (const Run& run : carve.runs) {
            if (run.to - run.from < 9 || !r.chance(0.3)) continue;
            for (int tries = 0; tries < 6; ++tries) {
                const int along = run.from + 3 + r.below(run.to - run.from - 5);
                const int x = run.alongX ? along : run.at, z = run.alongX ? run.at : along;
                if (!clearFor(run, along)) continue;
                const float sx = x - p.spawnX, sz = z - p.spawnZ, hx = x - p.treasureX, hz = z - p.treasureZ;
                if (sx * sx + sz * sz < 10.0f * 10.0f || hx * hx + hz * hz < (DUNGEON_HALL_RADIUS + 3.0f) * (DUNGEON_HALL_RADIUS + 3.0f)) continue;
                bool near = false;
                for (const DungeonDoor& d : p.doors) near = near || std::abs(d.x - x) + std::abs(d.z - z) < 8;
                if (near) continue;
                for (int k : { -1, 1 }) {
                    const int wx = run.alongX ? along : run.at + k, wz = run.alongX ? run.at + k : along;
                    p.tiles[(size_t)wz * p.size + wx] = (uint8_t)DungeonTile::Stone;
                }
                p.doors.push_back(DungeonDoor{ x, z, run.alongX });
                break;
            }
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

    // 8. Loot all over: piles in the rooms (one to three each) and along the corridors, gold the most; later missions hold more. Then
    //    the keys, about one for each door and a few spare, anywhere
    {
        int gold = 0;
        const std::vector<int> choices = lootChoices(gold);
        auto pile = [&](int x, int z) {
            if (!p.open(x, z) || p.at(x, z) == DungeonTile::Hall) return;
            DungeonLoot l{ x + 0.5f, z + 0.5f, gold, 1 };
            if (gold > 0 && (choices.empty() || r.chance(0.6))) {
                l.count = 2 + r.below(6 + mission * 2);
            } else if (!choices.empty()) {
                l.item = choices[(size_t)r.below((int)choices.size())];
                l.count = 1 + r.below(std::max(1, std::min(5, findItem(l.item) ? findItem(l.item)->maxStackSize : 1)));
            }
            if (l.item > 0) p.loot.push_back(l);
        };
        for (const DungeonRoom& room : p.rooms) {
            const int piles = room.kind == DungeonRoomKind::Throne ? 6 : 1 + r.below(3);
            for (int i = 0; i < piles; ++i) {
                const DungeonRect& k = room.rects[(size_t)r.below((int)room.rects.size())];
                pile(k.x + 1 + r.below(std::max(1, k.w - 2)), k.z + 1 + r.below(std::max(1, k.h - 2)));
            }
        }
        for (int tries = 0, placed = 0; tries < 5000 && placed < 65; ++tries) {
            const int x = 1 + r.below(p.size - 2), z = 1 + r.below(p.size - 2);
            if (p.at(x, z) != DungeonTile::Corridor) continue;
            pile(x, z);
            ++placed;
        }
        const int key = itemTagged(ITEM_TAG_DUNGEON_KEY);
        const int keys = key > 0 ? (int)p.doors.size() + 3 : 0;
        for (int tries = 0, placed = 0; tries < 20000 && placed < keys; ++tries) {
            const int x = 1 + r.below(p.size - 2), z = 1 + r.below(p.size - 2);
            if (!p.open(x, z) || p.at(x, z) == DungeonTile::Hall) continue;
            p.loot.push_back(DungeonLoot{ x + 0.5f, z + 0.5f, key, 1 });
            ++placed;
        }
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
                out.biome[o] = (uint8_t)(t == DungeonTile::Wall ? Biome::CliffRock : t == DungeonTile::Corridor ? Biome::Gravel
                                         : t == DungeonTile::Hall ? Biome::Road : t == DungeonTile::Lava ? Biome::Lava
                                         : t == DungeonTile::Pit ? Biome::Scree : t == DungeonTile::Throne ? Biome::Clay : Biome::Rock);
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
    out << d.mission << ' ' << d.bestScore << ' ' << d.totalScore << ' ' << d.done << ' ' << d.layout;
    return out.str();
}

bool dungeonStateFromText(const std::string& text, DungeonState& d) {
    std::istringstream in(text);
    DungeonState got;
    if (!(in >> got.mission >> got.bestScore >> got.totalScore >> got.done)) return false;
    if (!(in >> got.layout)) got.layout = 1;   // from before the layout was written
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
