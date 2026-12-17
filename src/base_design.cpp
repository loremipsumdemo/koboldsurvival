#include "base_design.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <deque>
#include <queue>
#include <unordered_map>
#include "bombs.h"
#include "building.h"
#include "components.h"
#include "recipes.h"
#include "trap.h"

const std::vector<DefenseStrategy>& defenseStrategies() {
    // name, rings, doors, loot floors, loot from, material, traps, harden, doors first, trap breaches
    static const std::vector<DefenseStrategy> all = {
        { "compound", 0, 1, 1, 0, BuildMaterial::Wood, true, false, true, false, DefenseStrategy::COMPOUND, true },   // rooms with uses round the Altar, a Perimeter
        { "keep", 0, 1, 1, 0, BuildMaterial::Wood, true, false, true, false },
        { "vault", 1, 1, 1, 0, BuildMaterial::Wood, true, false, true, false },
        { "compound_open", 0, 1, 1, 0, BuildMaterial::Wood, true, false, true, false, DefenseStrategy::COMPOUND },   // the same, no Perimeter
        { "courtyard", 0, 1, 2, 1, BuildMaterial::Wood, true, false, true, false, DefenseStrategy::COURTYARD },   // four towers, loot upstairs, hallways round a yard
        { "tower_ring", 1, 1, 2, 1, BuildMaterial::Wood, true, false, true, false },
        { "deep_vault", 2, 1, 1, 0, BuildMaterial::Wood, true, false, true, false },   // two rings, one floor (only wood is given)
        { "vault_adapts", 1, 1, 1, 0, BuildMaterial::Wood, true, true, true, true },
        { "walls_first", 1, 1, 1, 0, BuildMaterial::Wood, true, false, false, true },  // a vault that shuts its walls before its door
        { "vault_walled", 1, 1, 1, 0, BuildMaterial::Wood, true, false, true, false, DefenseStrategy::RINGS, true },   // vault and its Altar in a Perimeter
    };
    return all;
}

BaseDesign designRingBase(const DefenseStrategy& s, int stores, int stockpiles);
namespace {
PlanPiece piece(PropKind kind, int x, int z, int level = 0) {
    PlanPiece p;
    p.kind = kind;
    p.x = (float)x + 0.5f;
    p.z = (float)z + 0.5f;
    p.level = level;
    return p;
}

int bombsFor(double health) { return std::max(1, (int)std::ceil(health / BOMB_DAMAGE - 1e-9)); }

bool isStockpile(PropKind k) {
    return k == PropKind::WoodStockpile || k == PropKind::StoneStockpile || k == PropKind::IronStockpile || k == PropKind::OreStockpile;
}
}

BaseDesign designRingBase(const DefenseStrategy& s, int stores, int stockpiles) {
    BaseDesign out;
    out.strategy = s;
    const int levels = std::max(1, s.lootFloors);
    const int top = s.lootFrom + levels - 1;        // the highest floor with loot
    const bool upper = top > 0;
    const int perLevel = (stores + levels - 1) / levels;
    // The core's block of spots (an aisle of one tile round it). Cell 0 is the ladder's on every floor but the top, when there are
    // upper floors; the ground floor's other cells hold the stockpiles, then the ground floor's barrels.
    const int ladderCells = !upper ? 0 : top >= 2 ? 2 : 1;   // the cells the ladders take (they alternate between two)
    const int groundItems = (s.lootFrom == 0 ? perLevel : 0) + stockpiles + ladderCells;
    const int cells = std::max(groundItems, perLevel + ladderCells);
    int cols = upper ? std::min(BASE_MAX_INSIDE - 2, std::max(2, (int)std::ceil(std::sqrt((double)cells))))
                     : std::max(2, (int)std::ceil(std::sqrt((double)cells * 1.4)));
    const int rows = std::max(2, (cells + cols - 1) / cols);
    const int coreW = cols + 2, coreD = rows + 2;   // inside the core's walls
    const int step = BASE_CORRIDOR + 1;             // from one wall to the next
    const int margin = s.rings * step;              // from the outer wall to the core's wall
    const int W = coreW + 2 + 2 * margin, D = coreD + 2 + 2 * margin;
    BuildPlan& plan = out.plan;
    plan.name = std::string("raid_") + s.name;
    plan.w = W;
    plan.d = D;
    plan.floors = top + 1;
    out.floors = top + 1;
    for (int z = 0; z < D; ++z) {
        for (int x = 0; x < W; ++x) plan.pieces.push_back(piece(PropKind::Foundation, x, z));
    }
    // The walls, the core's (ring 0) first, then each ring out
    const int mid = D / 2, midX = W / 2;
    for (int r = 0; r <= s.rings; ++r) {
        const int x0 = margin - r * step, z0 = margin - r * step;
        const int x1 = W - 1 - x0, z1 = D - 1 - z0;
        const bool east = (r % 2) == 0;   // one door: the core's east, the next ring's west, then east again
        std::vector<std::pair<int, int>> doors;
        if (s.doors <= 1) doors.push_back({ east ? x1 : x0, mid });
        else if (s.doors == 2) doors = { { x1, mid }, { x0, mid } };
        else doors = { { x1, mid }, { x0, mid }, { midX, z0 }, { midX, z1 } };
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                if (x != x0 && x != x1 && z != z0 && z != z1) continue;
                const bool door = std::find(doors.begin(), doors.end(), std::pair<int, int>{ x, z }) != doors.end();
                plan.pieces.push_back(piece(door ? PropKind::WoodDoor : PropKind::WoodWall, x, z));
            }
        }
        if (s.traps) {
            for (const auto& [dx, dz] : doors) {
                const int tx = dx == x1 ? dx - 1 : dx == x0 ? dx + 1 : dx;
                const int tz = dz == z1 ? dz - 1 : dz == z0 ? dz + 1 : dz;
                plan.pieces.push_back(piece(trapKind(), tx, tz));
                ++out.traps;
            }
        }
        out.doors += (int)doors.size();
    }
    // The core's upper floors: a floor over the whole core (its walls too) and walls round it on each, no doors. The ladders go up
    // from cell 0 and cell 1 of the block in turn (one can't stand on the hole the one below comes up through), and each floor is left
    // open over the ladder that climbs to it (a ladder can't stand under a floor)
    const int cx0 = margin, cz0 = margin, cx1 = W - 1 - margin, cz1 = D - 1 - margin;
    const int bx0 = margin + 2, bz0 = margin + 2;
    for (int level = 1; level <= top; ++level) {
        const int holeX = bx0 + (level - 1) % 2, holeZ = bz0;   // the ladder on the floor below, at cell (level - 1) % 2
        for (int z = cz0; z <= cz1; ++z) {
            for (int x = cx0; x <= cx1; ++x) {
                if (!(x == holeX && z == holeZ)) plan.pieces.push_back(piece(PropKind::UpperFloor, x, z, level - 1));   // this floor
                if (x == cx0 || x == cx1 || z == cz0 || z == cz1) plan.pieces.push_back(piece(PropKind::WoodWall, x, z, level));
            }
        }
    }
    // The block's cells, in order (cols is at least 2, so cells 0 and 1 are side by side in the first row)
    auto cell = [&](int i) { return std::pair<int, int>{ bx0 + i % cols, bz0 + i / cols }; };
    int next = 0;
    for (int level = 0; level < top; ++level) {
        const auto [lx, lz] = cell(level % 2);
        plan.pieces.push_back(piece(PropKind::Ladder, lx, lz, level));
    }
    next = ladderCells;
    // Stockpiles on the ground floor; what they hold is set when the base is stocked
    static const PropKind STOCK[] = { PropKind::WoodStockpile, PropKind::StoneStockpile, PropKind::IronStockpile };
    for (int i = 0; i < stockpiles; ++i) {
        const auto [x, z] = cell(next++);
        plan.pieces.push_back(piece(STOCK[i % 3], x, z));
        ++out.stockSpots;
    }
    // The barrels, floor by floor
    int left = stores;
    for (int level = s.lootFrom; level <= top && left > 0; ++level) {
        int i = level == 0 ? next : ladderCells;
        for (int k = 0; k < perLevel && left > 0; ++k, ++i, --left) {
            const auto [x, z] = cell(i);
            plan.pieces.push_back(piece(PropKind::Barrel, x, z, level));
            ++out.storeSpots;
        }
    }
    out.bombsToCore = planBombsToCore(plan, s.material);
    return out;
}

// ---- Designs of small rooms ("cells"), each behind its own door
//
// With walls ten doors strong, what a raider pays to reach loot is the doors on its way (4 bombs each), so these designs cut the
// base into rooms of 3 by 3 tiles (a grid, 4 tiles from wall to wall), join them by doors in a tree (one way to each room, no loops)
// and spread the loot one barrel to a room, the deepest rooms first: every barrel past the first costs the raiders more doors.
// Each door is put where it is farthest from every door placed before it, so one blast (3 by 3) opens only one door when it can.
namespace {
constexpr int CELL = 3, PITCH = CELL + 1;

struct Layout {
    int w = 0, d = 0;
    std::vector<std::string> storeys;   // ground: ' ' nothing, '.' floor, '#' wall, 'D' door, 'T' Trap, 'L' ladder up.
                                        // upper: ' ' nothing, 'o' open over a ladder, '.' floor, '#' floor and a wall on it
    std::vector<std::array<int, 3>> spots;   // the store spots, in the order they are taken: x, z, storey
    int startX = -1, startZ = -1;
    char at(int s, int x, int z) const { return storeys[(size_t)s][(size_t)(z * w + x)]; }
    void set(int s, int x, int z, char c) { storeys[(size_t)s][(size_t)(z * w + x)] = c; }
};

struct Cells {
    int nx = 0, nz = 0;
    std::vector<bool> built;
    std::vector<std::pair<int, int>> links;   // doors between cells (a tree)
    int entry = 0;                            // the cell the way in opens into, through its outer wall on side entrySide
    int entrySide = 0;                        // 0 east, 1 west, 2 north (z - 1), 3 south
    std::vector<bool> hall;                   // a hallway cell: no loot
    int id(int x, int z) const { return z * nx + x; }
};

Layout layoutFromCells(const Cells& c, std::vector<int>& depth) {
    Layout L;
    L.w = c.nx * PITCH + 1;
    L.d = c.nz * PITCH + 1;
    L.storeys.assign(1, std::string((size_t)(L.w * L.d), ' '));
    for (int cz = 0; cz < c.nz; ++cz) {
        for (int cx = 0; cx < c.nx; ++cx) {
            if (!c.built[(size_t)c.id(cx, cz)]) continue;
            for (int z = cz * PITCH; z <= cz * PITCH + PITCH; ++z) {
                for (int x = cx * PITCH; x <= cx * PITCH + PITCH; ++x) {
                    const bool edge = x == cx * PITCH || x == cx * PITCH + PITCH || z == cz * PITCH || z == cz * PITCH + PITCH;
                    if (edge) L.set(0, x, z, '#');
                    else L.set(0, x, z, '.');
                }
            }
        }
    }
    std::vector<std::pair<int, int>> doors;
    auto place = [&](const std::vector<std::pair<int, int>>& options) {
        std::pair<int, int> best = options[options.size() / 2];
        int bestGap = -1;
        for (const auto& o : options) {
            int gap = 99;
            for (const auto& d : doors) gap = std::min(gap, std::max(std::abs(o.first - d.first), std::abs(o.second - d.second)));
            if (gap > bestGap) bestGap = gap, best = o;
        }
        doors.push_back(best);
        L.set(0, best.first, best.second, 'D');
        return best;
    };
    // The way in first, in the middle of the entry cell's outer wall, a Trap inside it
    const int ex = c.entry % c.nx, ez = c.entry / c.nx;
    const int mx = ex * PITCH + PITCH / 2, mz = ez * PITCH + PITCH / 2;
    const std::pair<int, int> way = c.entrySide == 0 ? std::pair<int, int>{ ex * PITCH + PITCH, mz }
                                  : c.entrySide == 1 ? std::pair<int, int>{ ex * PITCH, mz }
                                  : c.entrySide == 2 ? std::pair<int, int>{ mx, ez * PITCH } : std::pair<int, int>{ mx, ez * PITCH + PITCH };
    place({ way });
    const int tx = way.first + (c.entrySide == 0 ? -1 : c.entrySide == 1 ? 1 : 0);
    const int tz = way.second + (c.entrySide == 2 ? 1 : c.entrySide == 3 ? -1 : 0);
    L.set(0, tx, tz, 'T');
    // The doors between cells, from the way in outwards (breadth first), so the near ones get the first pick of places
    depth.assign((size_t)(c.nx * c.nz), -1);
    depth[(size_t)c.entry] = 1;
    std::vector<int> queue{ c.entry };
    for (size_t q = 0; q < queue.size(); ++q) {
        const int a = queue[q];
        for (const auto& [p, r] : c.links) {
            const int b = p == a ? r : r == a ? p : -1;
            if (b < 0 || depth[(size_t)b] >= 0) continue;
            depth[(size_t)b] = depth[(size_t)a] + 1;
            queue.push_back(b);
            const int ax = a % c.nx, az = a / c.nx, bx = b % c.nx, bz = b / c.nx;
            std::vector<std::pair<int, int>> options;
            if (az == bz) {   // side by side: the wall between them runs along z
                const int wx = std::max(ax, bx) * PITCH;
                for (int k = 1; k <= CELL; ++k) options.push_back({ wx, az * PITCH + k });
            } else {
                const int wz = std::max(az, bz) * PITCH;
                for (int k = 1; k <= CELL; ++k) options.push_back({ ax * PITCH + k, wz });
            }
            place(options);
        }
    }
    return L;
}

// The store spots: one tile of each loot cell in turn, the deepest cells first, round after round
void spreadSpots(Layout& L, const Cells& c, const std::vector<int>& depth, int storey) {
    std::vector<int> order;
    for (int i = 0; i < c.nx * c.nz; ++i) {
        if (c.built[(size_t)i] && !c.hall[(size_t)i] && depth[(size_t)i] > 0) order.push_back(i);
    }
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return depth[(size_t)a] > depth[(size_t)b]; });
    // Within a cell, the tiles away from its doors first (the middle last: it is where the cell is crossed)
    static const int TILE_ORDER[CELL * CELL][2] = { { 0, 0 }, { 2, 2 }, { 2, 0 }, { 0, 2 }, { 1, 0 }, { 0, 1 }, { 2, 1 }, { 1, 2 }, { 1, 1 } };
    for (int round = 0; round < CELL * CELL; ++round) {
        for (int i : order) {
            const int x = (i % c.nx) * PITCH + 1 + TILE_ORDER[round][0], z = (i / c.nx) * PITCH + 1 + TILE_ORDER[round][1];
            if (L.at(storey, x, z) != '.') continue;
            bool nextToDoor = false;
            for (int k = 0; k < 4 && storey == 0; ++k) {
                static const int DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
                if (L.at(0, x + DX[k], z + DZ[k]) == 'D') nextToDoor = true;
            }
            if (!nextToDoor) L.spots.push_back({ x, z, storey });
        }
    }
}

int deepestCell(const Cells& c, const std::vector<int>& depth) {
    int best = c.entry;
    for (int i = 0; i < c.nx * c.nz; ++i) {
        if (depth[(size_t)i] > depth[(size_t)best]) best = i;
    }
    return best;
}

Layout hallsLayout() {
    // 5 by 5 cells: a hallway of cells along the middle row, a door between each, the way in at its east end; a room off each hall
    // cell to the north and south, and a room behind each of those
    Cells c;
    c.nx = c.nz = 5;
    c.built.assign(25, true);
    c.hall.assign(25, false);
    for (int x = 0; x < 5; ++x) {
        c.hall[(size_t)c.id(x, 2)] = true;
        if (x > 0) c.links.push_back({ c.id(x, 2), c.id(x - 1, 2) });
        c.links.push_back({ c.id(x, 2), c.id(x, 1) });
        c.links.push_back({ c.id(x, 1), c.id(x, 0) });
        c.links.push_back({ c.id(x, 2), c.id(x, 3) });
        c.links.push_back({ c.id(x, 3), c.id(x, 4) });
    }
    c.entry = c.id(4, 2);
    c.entrySide = 0;
    std::vector<int> depth;
    Layout L = layoutFromCells(c, depth);
    spreadSpots(L, c, depth, 0);
    const int s = deepestCell(c, depth);
    L.startX = (s % c.nx) * PITCH + 1, L.startZ = (s / c.nx) * PITCH + 1;
    return L;
}

Layout mazeLayout() {
    // 5 by 5 cells joined in a winding tree (a maze dug from the way in, the same every time): long branches, each room deeper
    Cells c;
    c.nx = c.nz = 5;
    c.built.assign(25, true);
    c.hall.assign(25, false);
    c.entry = c.id(4, 2);
    c.entrySide = 0;
    std::vector<bool> seen(25, false);
    std::vector<int> stack{ c.entry };
    seen[(size_t)c.entry] = true;
    uint32_t r = 12345u;
    while (!stack.empty()) {
        const int a = stack.back(), ax = a % 5, az = a / 5;
        std::vector<int> next;
        if (ax > 0 && !seen[(size_t)(a - 1)]) next.push_back(a - 1);
        if (ax < 4 && !seen[(size_t)(a + 1)]) next.push_back(a + 1);
        if (az > 0 && !seen[(size_t)(a - 5)]) next.push_back(a - 5);
        if (az < 4 && !seen[(size_t)(a + 5)]) next.push_back(a + 5);
        if (next.empty()) {
            stack.pop_back();
            continue;
        }
        r = r * 1664525u + 1013904223u;
        const int b = next[(r >> 16) % next.size()];
        seen[(size_t)b] = true;
        c.links.push_back({ a, b });
        stack.push_back(b);
    }
    std::vector<int> depth;
    Layout L = layoutFromCells(c, depth);
    spreadSpots(L, c, depth, 0);
    const int s = deepestCell(c, depth);
    L.startX = (s % c.nx) * PITCH + 1, L.startZ = (s / c.nx) * PITCH + 1;
    return L;
}

Layout courtyardLayout(bool upstairs) {
    // 5 by 5 cells: a tower of 2 by 2 rooms at each corner, a hallway cell between each two towers, the 5 cells in the middle an open
    // yard. One way round, no loop: the way in at the east hall, then the north-east tower, the north hall, the north-west tower, the
    // west hall, the south-west tower, the south hall, the south-east tower. In each tower its rooms go one behind another, the
    // outer corner deepest. Upstairs: each tower has a second storey, its loot there, a ladder up from the outer corner room
    Cells c;
    c.nx = c.nz = 5;
    c.built.assign(25, false);
    c.hall.assign(25, false);
    const int towers[4][2] = { { 3, 0 }, { 0, 0 }, { 0, 3 }, { 3, 3 } };   // NE, NW, SW, SE: their low corner cell
    for (const auto& t : towers) {
        for (int dz = 0; dz < 2; ++dz) {
            for (int dx = 0; dx < 2; ++dx) c.built[(size_t)c.id(t[0] + dx, t[1] + dz)] = true;
        }
    }
    const int halls[4][2] = { { 4, 2 }, { 2, 0 }, { 0, 2 }, { 2, 4 } };   // E, N, W, S
    for (const auto& h : halls) c.built[(size_t)c.id(h[0], h[1])] = true, c.hall[(size_t)c.id(h[0], h[1])] = true;
    // Each tower: the room by the hall it is entered from, then the two beside it, the outer corner last
    auto tower = [&](int tx, int tz, int inX, int inZ) {
        const int outX = tx + (inX == tx ? 1 : 0), outZ = tz + (inZ == tz ? 1 : 0);   // the room diagonal to the entered one
        const int ax = inX, az = outZ, bx = outX, bz = inZ;
        c.links.push_back({ c.id(inX, inZ), c.id(ax, az) });
        c.links.push_back({ c.id(inX, inZ), c.id(bx, bz) });
        c.links.push_back({ c.id(ax, az), c.id(outX, outZ) });
        return c.id(outX, outZ);
    };
    c.entry = c.id(4, 2);
    c.entrySide = 0;
    std::vector<int> corners;
    c.links.push_back({ c.id(4, 2), c.id(4, 1) });   // E hall into the NE tower
    corners.push_back(tower(3, 0, 4, 1));
    c.links.push_back({ c.id(3, 0), c.id(2, 0) });   // the NE tower to the N hall
    c.links.push_back({ c.id(2, 0), c.id(1, 0) });   // into the NW tower
    corners.push_back(tower(0, 0, 1, 0));
    c.links.push_back({ c.id(0, 1), c.id(0, 2) });   // to the W hall
    c.links.push_back({ c.id(0, 2), c.id(0, 3) });   // into the SW tower
    corners.push_back(tower(0, 3, 0, 3));
    c.links.push_back({ c.id(1, 4), c.id(2, 4) });   // to the S hall
    c.links.push_back({ c.id(2, 4), c.id(3, 4) });   // into the SE tower
    corners.push_back(tower(3, 3, 3, 4));
    // The towers' trees above can link a room twice (as a way on and inside its tower): keep the first link to each room
    {
        std::vector<bool> reached(25, false);
        reached[(size_t)c.entry] = true;
        std::vector<std::pair<int, int>> kept;
        bool grew = true;
        while (grew) {
            grew = false;
            for (const auto& [a, b] : c.links) {
                if (reached[(size_t)a] == reached[(size_t)b]) continue;
                reached[(size_t)a] = reached[(size_t)b] = true;
                kept.push_back({ a, b });
                grew = true;
            }
        }
        c.links = kept;
    }
    std::vector<int> depth;
    Layout L = layoutFromCells(c, depth);
    if (upstairs) {
        L.storeys.push_back(std::string((size_t)(L.w * L.d), ' '));
        for (size_t k = 0; k < 4; ++k) {
            const int x0 = towers[k][0] * PITCH, z0 = towers[k][1] * PITCH, x1 = x0 + 2 * PITCH, z1 = z0 + 2 * PITCH;
            for (int z = z0; z <= z1; ++z) {
                for (int x = x0; x <= x1; ++x) L.set(1, x, z, (x == x0 || x == x1 || z == z0 || z == z1) ? '#' : '.');
            }
            const int cc = corners[k], lx = (cc % 5) * PITCH + 2, lz = (cc / 5) * PITCH + 2;   // the ladder: the corner room's middle
            L.set(0, lx, lz, 'L');
            L.set(1, lx, lz, 'o');
        }
        // Upstairs spots first, a tower at a time in turn, the farthest towers first
        std::vector<std::vector<std::array<int, 3>>> per(4);
        for (size_t k = 0; k < 4; ++k) {
            const int x0 = towers[k][0] * PITCH, z0 = towers[k][1] * PITCH;
            for (int z = z0 + 1; z < z0 + 2 * PITCH; ++z) {
                for (int x = x0 + 1; x < x0 + 2 * PITCH; ++x) {
                    if (L.at(1, x, z) == '.' && L.at(0, x, z) != '#') per[k].push_back({ x, z, 1 });
                }
            }
        }
        for (size_t i = 0; i < 64; ++i) {
            for (int k = 3; k >= 0; --k) {
                if (i < per[(size_t)k].size()) L.spots.push_back(per[(size_t)k][i]);
            }
        }
    }
    spreadSpots(L, c, depth, 0);
    const int s = corners[3];
    L.startX = (s % c.nx) * PITCH + 1, L.startZ = (s / c.nx) * PITCH + 1;
    return L;
}

BaseDesign designFromLayout(const DefenseStrategy& s, const Layout& L, int stores, int stockpiles) {
    BaseDesign out;
    out.strategy = s;
    BuildPlan& plan = out.plan;
    plan.name = std::string("raid_") + s.name;
    plan.w = L.w;
    plan.d = L.d;
    plan.floors = (int)L.storeys.size();
    out.floors = plan.floors;
    for (int z = 0; z < L.d; ++z) {
        for (int x = 0; x < L.w; ++x) {
            const char c = L.at(0, x, z);
            if (c == ' ') continue;
            plan.pieces.push_back(piece(PropKind::Foundation, x, z));
            if (c == '#') plan.pieces.push_back(piece(PropKind::WoodWall, x, z));
            if (c == 'D') {
                plan.pieces.push_back(piece(PropKind::WoodDoor, x, z));
                ++out.doors;
            }
            if (c == 'T' && s.traps) {
                plan.pieces.push_back(piece(trapKind(), x, z));
                ++out.traps;
            }
            if (c == 'L') plan.pieces.push_back(piece(PropKind::Ladder, x, z, 0));
        }
    }
    for (int st = 1; st < (int)L.storeys.size(); ++st) {
        for (int z = 0; z < L.d; ++z) {
            for (int x = 0; x < L.w; ++x) {
                const char c = L.at(st, x, z);
                if (c == ' ' || c == 'o') continue;
                plan.pieces.push_back(piece(PropKind::UpperFloor, x, z, st - 1));
                if (c == '#') plan.pieces.push_back(piece(PropKind::WoodWall, x, z, st));
            }
        }
    }
    // The barrels take the first spots, the stockpiles the next ones (stockpiles on the ground only): both spread over the rooms
    size_t next = 0;
    for (; next < L.spots.size() && out.storeSpots < stores; ++next) {
        plan.pieces.push_back(piece(PropKind::Barrel, L.spots[next][0], L.spots[next][1], L.spots[next][2]));
        ++out.storeSpots;
    }
    static const PropKind STOCK[] = { PropKind::WoodStockpile, PropKind::StoneStockpile, PropKind::IronStockpile };
    for (; next < L.spots.size() && out.stockSpots < stockpiles; ++next) {
        if (L.spots[next][2] != 0) continue;
        plan.pieces.push_back(piece(STOCK[out.stockSpots % 3], L.spots[next][0], L.spots[next][1]));
        ++out.stockSpots;
    }
    out.bombsToCore = planBombsToCore(plan, s.material);
    out.startX = L.startX;
    out.startZ = L.startZ;
    return out;
}
}

// ---- A compound round the Altar: rooms with their uses
//
// 25 by 27. A courtyard in the middle, open to the sky, with the Altar in it. North of it a great hall (tables, seats, torches), a
// kitchen (a Stove) west of the hall and a forge east of it, each with a door into the hall. West of the courtyard barracks (eight
// beds), east of it a gatehouse: the way in from outside (a Trap inside its door) and a door on into the courtyard. South of the
// courtyard a hallway cut in three by doors, with bedrooms and a bath (a Water Pump) off it, and behind each of those a storeroom,
// where the loot is kept: one barrel to a storeroom in turn, the deepest first. Every room behind its own door.
// Grid: ' ' no foundation (outside, the courtyard), 'A' the Altar's tile, '#' wall, 'D' door, 'X' Trap, '.' floor, 's' a store spot,
// 'B' bed, 'F' Forge, 'K' Stove, 'P' Water Pump, 'Y' table, 'h' chair, 'i' standing torch
namespace {
struct Grid {
    int w = 0, d = 0;
    std::string g;
    Grid(int w_, int d_) : w(w_), d(d_), g((size_t)(w_ * d_), ' ') {}
    char& at(int x, int z) { return g[(size_t)(z * w + x)]; }
    char get(int x, int z) const { return x < 0 || z < 0 || x >= w || z >= d ? ' ' : g[(size_t)(z * w + x)]; }
    void rect(int x0, int z0, int x1, int z1) {
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) at(x, z) = (x == x0 || x == x1 || z == z0 || z == z1) ? '#' : '.';
        }
    }
};

Grid compoundGrid() {
    Grid G(25, 27);
    G.rect(0, 0, 6, 8);      // kitchen
    G.rect(6, 0, 18, 8);     // great hall
    G.rect(18, 0, 24, 8);    // forge
    G.rect(0, 8, 8, 16);     // barracks
    G.rect(16, 8, 24, 16);   // gatehouse
    G.rect(0, 16, 24, 26);   // the south wing: a hallway (z 17), rooms (z 19 to 21), storerooms behind them (z 23 to 25)
    for (int x = 0; x <= 24; ++x) G.at(x, 18) = '#', G.at(x, 22) = '#';
    for (int k = 1; k < 6; ++k) {
        for (int z = 18; z <= 26; ++z) G.at(4 * k, z) = '#';
    }
    G.at(12, 12) = 'A';
    // Doors
    G.at(6, 4) = 'D', G.at(18, 4) = 'D', G.at(12, 8) = 'D';   // kitchen and forge into the hall, the hall into the courtyard
    G.at(8, 12) = 'D';                                        // barracks into the courtyard
    G.at(24, 12) = 'D', G.at(23, 12) = 'X', G.at(16, 12) = 'D';   // the way in, a Trap inside it; on into the courtyard
    G.at(12, 16) = 'D';                                       // the courtyard into the south hallway
    G.at(8, 17) = 'D', G.at(16, 17) = 'D';                    // the hallway cut in three
    const int roomDoor[6] = { 2, 5, 10, 14, 19, 22 };
    for (int k = 0; k < 6; ++k) {
        G.at(roomDoor[k], 18) = 'D';
        G.at(roomDoor[k], 22) = 'D';
        // The storeroom behind: every tile a store spot but the one inside its door
        for (int z = 23; z <= 25; ++z) {
            for (int x = 4 * k + 1; x <= 4 * k + 3; ++x) {
                if (!(x == roomDoor[k] && z == 23)) G.at(x, z) = 's';
            }
        }
    }
    // The rooms off the hallway: bedrooms (a bed and a torch), the third a bath
    for (int k = 0; k < 6; ++k) {
        const int x0 = 4 * k + 1;
        if (k == 2) {
            G.at(x0 + 1, 20) = 'P';
            continue;
        }
        const int bedX = roomDoor[k] == x0 ? x0 + 2 : x0;   // the bed away from the door
        G.at(bedX, 21) = 'B';
        G.at(bedX, 19) = 'i';
    }
    // The great hall: three tables with a seat each side, torches in its corners
    for (int x : { 10, 12, 14 }) G.at(x, 4) = 'Y', G.at(x, 3) = 'h', G.at(x, 5) = 'h';
    G.at(7, 1) = 'i', G.at(17, 1) = 'i', G.at(7, 7) = 'i', G.at(17, 7) = 'i';
    // The kitchen: a stove, a table and two seats
    G.at(1, 1) = 'K', G.at(3, 4) = 'Y', G.at(3, 3) = 'h', G.at(3, 5) = 'h';
    // The forge
    G.at(21, 2) = 'F', G.at(23, 7) = 'i';
    // The barracks: two rows of four beds, a torch
    for (int z : { 9, 11, 13, 15 }) G.at(1, z) = 'B', G.at(3, z) = 'B';
    G.at(7, 9) = 'i';
    // The gatehouse: torches
    G.at(17, 9) = 'i', G.at(17, 15) = 'i';
    return G;
}

PropKind perimeterPiece(bool wall) {
    PropKind out = PropKind::Wagon;
    for (int k = 0; k < propKindCount(); ++k) {
        const PropInfo& info = propInfo((PropKind)k);
        if (info.perimeter && info.solid == wall) out = (PropKind)k;
    }
    return out;
}

// A ring of Perimeter Walls (2 by 2) round the box x0..x1, z0..z1 (plan tiles, made even), a Perimeter Gate (2 by 4) in its east side
// at gateZ
void addPerimeter(BaseDesign& out, int x0, int z0, int x1, int z1, int gateZ) {
    if ((x1 - x0 + 1) % 2) ++x1;
    if ((z1 - z0 + 1) % 2) ++z1;
    const PropKind wall = perimeterPiece(true), gate = perimeterPiece(false);
    auto put = [&](PropKind k, float cx, float cz, int dir) {
        PlanPiece p;
        p.kind = k;
        p.x = cx;
        p.z = cz;
        p.yaw = (float)dir * 1.5707963f;
        out.plan.pieces.push_back(p);
    };
    int g = z0 + 2 * (int)std::lround((double)(gateZ - 1 - z0) / 2.0);
    g = std::clamp(g, z0 + 2, z1 - 5);
    for (int x = x0; x <= x1 - 1; x += 2) {
        put(wall, (float)(x + 1), (float)(z0 + 1), 0);
        put(wall, (float)(x + 1), (float)(z1), 2);
    }
    for (int z = z0 + 2; z <= z1 - 3; z += 2) {
        put(wall, (float)(x0 + 1), (float)(z + 1), 3);
        if (z == g || z == g + 2) continue;
        put(wall, (float)(x1), (float)(z + 1), 1);
    }
    put(gate, (float)(x1), (float)(g + 2), 1);
}

BaseDesign designCompound(const DefenseStrategy& s, int stores, int stockpiles) {
    const Grid G = compoundGrid();
    BaseDesign out;
    out.strategy = s;
    BuildPlan& plan = out.plan;
    plan.name = std::string("raid_") + s.name;
    plan.w = G.w;
    plan.d = G.d;
    plan.floors = 1;
    for (int z = 0; z < G.d; ++z) {
        for (int x = 0; x < G.w; ++x) {
            const char c = G.get(x, z);
            if (c == ' ' || c == 'A') continue;
            plan.pieces.push_back(piece(PropKind::Foundation, x, z));
            switch (c) {
            case '#': plan.pieces.push_back(piece(PropKind::WoodWall, x, z)); break;
            case 'D': plan.pieces.push_back(piece(PropKind::WoodDoor, x, z)), ++out.doors; break;
            case 'X':
                if (s.traps) plan.pieces.push_back(piece(trapKind(), x, z)), ++out.traps;
                break;
            case 'B': plan.pieces.push_back(piece(PropKind::Bed, x, z)); break;
            case 'F': plan.pieces.push_back(piece(PropKind::Forge, x, z)); break;
            case 'K': plan.pieces.push_back(piece(PropKind::Stove, x, z)); break;
            case 'P': plan.pieces.push_back(piece(PropKind::WaterPump, x, z)); break;
            case 'Y': plan.pieces.push_back(piece(PropKind::Table, x, z)); break;
            case 'h': plan.pieces.push_back(piece(PropKind::Chair, x, z)); break;
            case 'i': plan.pieces.push_back(piece(PropKind::StandingTorch, x, z)); break;
            default: break;
            }
        }
    }
    // How many doors from outside each tile is (the courtyard is inside: reached through the gatehouse), and each store spot's room
    const int W = G.w, D = G.d;
    std::vector<int> depth((size_t)(W * D), 1 << 20);
    std::deque<int> open;
    for (int z = 0; z < D; ++z) {
        for (int x = 0; x < W; ++x) {
            if ((x == 0 || z == 0 || x == W - 1 || z == D - 1) && G.get(x, z) == ' ') depth[(size_t)(x + z * W)] = 0, open.push_back(x + z * W);
            if ((x == 0 || z == 0 || x == W - 1 || z == D - 1) && G.get(x, z) == 'D') depth[(size_t)(x + z * W)] = 1, open.push_back(x + z * W);
        }
    }
    while (!open.empty()) {
        const int i = open.front();
        open.pop_front();
        const int x = i % W, z = i / W;
        for (const auto& [dx, dz] : { std::pair{ 1, 0 }, std::pair{ -1, 0 }, std::pair{ 0, 1 }, std::pair{ 0, -1 } }) {
            const int nx = x + dx, nz = z + dz;
            if (nx < 0 || nz < 0 || nx >= W || nz >= D) continue;
            const char c = G.get(nx, nz);
            if (c == '#') continue;
            const int j = nx + nz * W, nd = depth[(size_t)i] + (c == 'D' ? 1 : 0);
            if (nd >= depth[(size_t)j]) continue;
            depth[(size_t)j] = nd;
            if (c == 'D') open.push_back(j);
            else open.push_front(j);
        }
    }
    // The storerooms (each a stretch of store spots), the deepest first; a spot from each in turn
    std::vector<int> room((size_t)(W * D), -1);
    std::vector<std::vector<int>> rooms;
    for (int i = 0; i < W * D; ++i) {
        if (G.g[(size_t)i] != 's' || room[(size_t)i] >= 0) continue;
        rooms.push_back({});
        std::vector<int> stack{ i };
        room[(size_t)i] = (int)rooms.size() - 1;
        while (!stack.empty()) {
            const int k = stack.back();
            stack.pop_back();
            rooms.back().push_back(k);
            const int x = k % W, z = k / W;
            for (const auto& [dx, dz] : { std::pair{ 1, 0 }, std::pair{ -1, 0 }, std::pair{ 0, 1 }, std::pair{ 0, -1 } }) {
                const int nx = x + dx, nz = z + dz;
                if (G.get(nx, nz) != 's' || room[(size_t)(nx + nz * W)] >= 0) continue;
                room[(size_t)(nx + nz * W)] = room[(size_t)i];
                stack.push_back(nx + nz * W);
            }
        }
        std::sort(rooms.back().begin(), rooms.back().end());
    }
    std::stable_sort(rooms.begin(), rooms.end(), [&](const std::vector<int>& a, const std::vector<int>& b) {
        return depth[(size_t)a.front()] > depth[(size_t)b.front()];
    });
    std::vector<int> spots;
    for (size_t round = 0; round < 9; ++round) {
        for (const auto& r : rooms) {
            if (round < r.size()) spots.push_back(r[round]);
        }
    }
    size_t next = 0;
    for (; next < spots.size() && out.storeSpots < stores; ++next) {
        plan.pieces.push_back(piece(PropKind::Barrel, spots[next] % W, spots[next] / W));
        ++out.storeSpots;
    }
    static const PropKind STOCK[] = { PropKind::WoodStockpile, PropKind::StoneStockpile, PropKind::IronStockpile };
    for (; next < spots.size() && out.stockSpots < stockpiles; ++next) {
        plan.pieces.push_back(piece(STOCK[out.stockSpots % 3], spots[next] % W, spots[next] / W));
        ++out.stockSpots;
    }
    // The start: a 3 by 3 in the deepest storeroom (its box)
    if (!rooms.empty()) {
        int sx = W, sz = D;
        for (int k : rooms.front()) sx = std::min(sx, k % W), sz = std::min(sz, k / W);
        out.startX = sx;
        out.startZ = sz;
    }
    out.altarX = 12;
    out.altarZ = 12;
    if (s.perimeter) addPerimeter(out, -3, -3, W + 2, D + 2, 12);
    out.bombsToCore = planBombsToCore(plan, s.material);
    return out;
}
}
BaseDesign designRaidBase(const DefenseStrategy& s, int stores, int stockpiles) {
    switch (s.shape) {
    case DefenseStrategy::COMPOUND: return designCompound(s, stores, stockpiles);
    case DefenseStrategy::HALLS: return designFromLayout(s, hallsLayout(), stores, stockpiles);
    case DefenseStrategy::MAZE: return designFromLayout(s, mazeLayout(), stores, stockpiles);
    case DefenseStrategy::COURTYARD: return designFromLayout(s, courtyardLayout(true), stores, stockpiles);
    case DefenseStrategy::COURTYARD_LOW: return designFromLayout(s, courtyardLayout(false), stores, stockpiles);
    default: {
        BaseDesign out = designRingBase(s, stores, stockpiles);
        // A Perimeter round the base and its Altar (which stands 2 tiles west of the base, level with its middle)
        if (s.perimeter) addPerimeter(out, -2 - 4, -3, out.plan.w + 2, out.plan.d + 2, out.plan.d / 2);
        return out;
    }
    }
}
int planBombsToCore(const BuildPlan& plan, BuildMaterial material) {
    // The grid with a tile of open ground round it, where the raiders start
    const int W = plan.w + 2, D = plan.d + 2;
    std::vector<int> cost((size_t)(W * D), 0);
    std::vector<bool> core((size_t)(W * D), false);
    const double tough = materialToughness(material);
    for (const PlanPiece& p : plan.pieces) {
        const int x = (int)std::floor(p.x) + 1, z = (int)std::floor(p.z) + 1;
        if (x < 0 || z < 0 || x >= W || z >= D || p.level != 0) continue;
        const PropInfo& info = propInfo(p.kind);
        if (info.door) cost[(size_t)(x + z * W)] = bombsFor(DOOR_HEALTH * tough);
        else if (info.wallRule) cost[(size_t)(x + z * W)] = bombsFor(WALL_HEALTH * tough);
        else if (p.kind == PropKind::Barrel || p.kind == PropKind::Ladder || isStockpile(p.kind)) core[(size_t)(x + z * W)] = true;
    }
    std::vector<int> best((size_t)(W * D), 1 << 30);
    using Item = std::pair<int, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    for (int x = 0; x < W; ++x) {
        for (int z : { 0, D - 1 }) open.push({ best[(size_t)(x + z * W)] = 0, x + z * W });
    }
    for (int z = 0; z < D; ++z) {
        for (int x : { 0, W - 1 }) open.push({ best[(size_t)(x + z * W)] = 0, x + z * W });
    }
    while (!open.empty()) {
        const auto [c, i] = open.top();
        open.pop();
        if (c > best[(size_t)i]) continue;
        if (core[(size_t)i]) return c;
        const int x = i % W, z = i / W;
        for (const auto& [dx, dz] : { std::pair{ 1, 0 }, std::pair{ -1, 0 }, std::pair{ 0, 1 }, std::pair{ 0, -1 } }) {
            const int nx = x + dx, nz = z + dz;
            if (nx < 0 || nz < 0 || nx >= W || nz >= D) continue;
            const int j = nx + nz * W;
            const int nc = c + cost[(size_t)j];
            if (nc < best[(size_t)j]) open.push({ best[(size_t)j] = nc, j });
        }
    }
    return -1;
}

// ---- Keeping a base up

namespace {
// Furniture a plan puts in its rooms, and Perimeter pieces: laid where the plan says, found again by kind on their tile
bool loosePiece(PropKind k) {
    switch (k) {
    case PropKind::Bed:
    case PropKind::Forge:
    case PropKind::Stove:
    case PropKind::WaterPump:
    case PropKind::Table:
    case PropKind::Chair:
    case PropKind::StandingTorch: return true;
    default: return propInfo(k).perimeter;
    }
}

bool keptPiece(PropKind k) {
    const PropInfo& info = propInfo(k);
    return info.foundation || info.onFoundation || info.trap || loosePiece(k);
}

// Where a loose piece goes, in the world: a Perimeter piece snapped as the build tool snaps it
void looseSpot(const PlanPiece& p, int bx, int bz, float& x, float& z) {
    x = (float)bx + p.x;
    z = (float)bz + p.z;
    if (propInfo(p.kind).perimeter) snapBuildSpot(p.kind, x, z, x, z);
}

// The faction's loose pieces this look, by storey and tile
using LooseMap = std::unordered_multimap<long long, ObjectId>;
long long looseKey(int s, float x, float z) { return (long long)s * 4000000000000LL + tileKey((int)std::floor(x), (int)std::floor(z)); }
LooseMap looseMap(World& w, int faction) {
    LooseMap m;
    for (ObjectId e : w.view<Prop, Owner, Transform>()) {
        if (w.get<Owner>(e)->faction != faction || !loosePiece(w.get<Prop>(e)->kind)) continue;
        const Transform* tr = w.get<Transform>(e);
        m.emplace(looseKey(storeyOf(w, e), tr->x, tr->z), e);
    }
    return m;
}


ObjectId trapAt(World& w, float x, float z, int level) {
    for (ObjectId e : w.view<Prop, Transform>()) {
        if (!propInfo(w.get<Prop>(e)->kind).trap) continue;
        const Transform* tr = w.get<Transform>(e);
        if (std::abs(tr->x - x) < 0.6f && std::abs(tr->z - z) < 0.6f && storeyOf(w, e) == level) return e;
    }
    return NO_OBJECT;
}

// The piece of this plan piece standing (or laid as a blueprint) now, or NO_OBJECT
ObjectId standing(World& w, const PlanPiece& p, int x, int z, const LooseMap& loose) {
    if (loosePiece(p.kind)) {
        float lx = 0.0f, lz = 0.0f;
        looseSpot(p, x, z, lx, lz);
        const auto [a, b] = loose.equal_range(looseKey(p.level, lx, lz));
        for (auto it = a; it != b; ++it) {
            if (w.has<Prop>(it->second) && w.get<Prop>(it->second)->kind == p.kind) return it->second;
        }
        return NO_OBJECT;
    }
    const int tx = x + (int)std::floor(p.x), tz = z + (int)std::floor(p.z);
    const PropInfo& info = propInfo(p.kind);
    if (info.foundation) return foundationAt(w, tx, tz);
    if (info.upperFloor) return upperFloorAt(w, tx, tz, p.level + 1);
    if (info.trap) return trapAt(w, (float)tx + 0.5f, (float)tz + 0.5f, p.level);
    return groundPieceAt(w, tx, tz, p.level);
}

// The order a base goes up in, as stages: the foundation (0); the ground floor's walls and doors (1, 2, by the rule); then storey by
// storey, the walls and ladder standing on it (3 + 2L) before the floor over them (4 + 2L), which they hold up (an upper floor with
// nothing finished under it within FLOOR_SPAN falls in at once); Traps last (90)
int pieceRank(const KeptBase& kb, const PlanPiece& p) {
    const PropInfo& info = propInfo(p.kind);
    if (info.foundation) return 0;
    if (info.trap) return 90;
    if (info.perimeter) return 50;          // the Perimeter once the buildings stand
    if (loosePiece(p.kind)) return 80;      // furniture last but for Traps
    if (info.upperFloor) return 4 + 2 * p.level;
    if (p.level > 0 || info.ladder) return 3 + 2 * p.level;
    if (info.door) return kb.design.strategy.doorsFirst ? 1 : 2;
    return kb.design.strategy.doorsFirst ? 2 : 1;
}

BuildMaterial tougher(BuildMaterial m) {
    switch (m) {
    case BuildMaterial::Wood: return BuildMaterial::Stone;
    case BuildMaterial::Stone: return BuildMaterial::Iron;
    default: return m;
    }
}
}

void keptBaseSystem(World& w, Terrain& t, float dt) {
    for (ObjectId e : w.view<KeptBase>()) {
        KeptBase& kb = *w.get<KeptBase>(e);
        if ((kb.look -= dt) > 0.0f) continue;
        kb.look = BASE_LOOK_SECONDS;
        const std::vector<PlanPiece>& pieces = kb.design.plan.pieces;
        const LooseMap loose = looseMap(w, kb.faction);
        if (kb.material.size() != pieces.size()) {
            kb.material.assign(pieces.size(), kb.design.strategy.material);
            kb.trapped.assign(pieces.size(), false);
            kb.stood.assign(pieces.size(), false);
            kb.tries.assign(pieces.size(), 0);
        }
        // What is not there (never built yet, or broken): foundations first, then (by the rule) doors or walls, then each floor up
        std::vector<std::pair<int, size_t>> gone;
        int kept = 0, built = 0, foundations = 0;
        for (size_t i = 0; i < pieces.size(); ++i) {
            const PlanPiece& p = pieces[i];
            if (!keptPiece(p.kind)) continue;
            ++kept;
            const PropInfo& info = propInfo(p.kind);
            if (const ObjectId there = standing(w, p, kb.x, kb.z, loose); there != NO_OBJECT) {
                if (!w.has<Blueprint>(there)) {
                    kb.stood[i] = true;
                    kb.tries[i] = 0;
                    ++built;
                }
                if (info.foundation) ++foundations;
                continue;
            }
            if (kb.tries[i] >= BASE_TRIES) continue;
            gone.push_back({ pieceRank(kb, p), i });
        }
        kb.missingNow = (int)gone.size();
        kb.builtNow = built;
        kb.keptPieces = kept;
        {
            // Each storey: built / blueprint / missing / given up (an upper floor counts on the storey it makes)
            int levels = 1;
            for (const PlanPiece& p : pieces) levels = std::max(levels, p.level + 2);
            std::vector<std::array<int, 4>> n((size_t)levels, std::array<int, 4>{ 0, 0, 0, 0 });
            int fBuilt = 0, fPlan = 0;
            for (size_t i = 0; i < pieces.size(); ++i) {
                const PlanPiece& p = pieces[i];
                if (!keptPiece(p.kind)) continue;
                const PropInfo& info = propInfo(p.kind);
                const int s = info.upperFloor ? p.level + 1 : p.level;
                const ObjectId there = standing(w, p, kb.x, kb.z, loose);
                const int c = there != NO_OBJECT ? (w.has<Blueprint>(there) ? 1 : 0) : (kb.tries[i] >= BASE_TRIES ? 3 : 2);
                ++n[(size_t)s][(size_t)c];
                if (info.foundation && there != NO_OBJECT) (w.has<Blueprint>(there) ? fPlan : fBuilt)++;
            }
            kb.status = "foundation " + std::to_string(fBuilt) + " built, " + std::to_string(fPlan) + " plan";
            for (size_t s = 0; s < n.size(); ++s) {
                kb.status += "; s" + std::to_string(s) + " " + std::to_string(n[s][0]) + "/" + std::to_string(n[s][1]) + "/" + std::to_string(n[s][2]) + "/" +
                             std::to_string(n[s][3]);
            }
        }
        if (!kb.building) continue;
        // None of its foundation yet: the whole of it at once (a building is begun at least 3 by 3)
        if (foundations == 0) {
            if (placeFoundation(w, t, kb.x, kb.z, kb.x + kb.design.plan.w - 1, kb.z + kb.design.plan.d - 1, kb.faction, kb.design.strategy.material) !=
                NO_OBJECT) {
                ++kb.relaid;
            }
            continue;
        }
        std::sort(gone.begin(), gone.end());
        // The stage being built: the lowest with a piece missing or not yet finished. Nothing of a later stage is laid till it is done
        // (or has been stuck BASE_STAGE_LOOKS looks: then the next goes ahead too, so one unreachable piece can't hold up the rest)
        int stage = gone.empty() ? 1000 : gone.front().first;
        for (size_t i = 0; i < pieces.size(); ++i) {
            if (!keptPiece(pieces[i].kind)) continue;
            const ObjectId there = standing(w, pieces[i], kb.x, kb.z, loose);
            if (there != NO_OBJECT && w.has<Blueprint>(there)) stage = std::min(stage, pieceRank(kb, pieces[i]));
        }
        if (stage != kb.stage) {
            kb.stage = stage;
            kb.stageLooks = 0;
        }
        int upTo = stage;
        if (++kb.stageLooks > BASE_STAGE_LOOKS) {
            for (const auto& g : gone) {
                if (g.first > stage) {
                    upTo = g.first;
                    break;
                }
            }
        }
        int laid = 0;
        for (const auto& [rank, i] : gone) {
            if (laid >= BASE_RELAY_PER_LOOK || rank > upTo) break;
            const PlanPiece& p = pieces[i];
            const PropInfo& info = propInfo(p.kind);
            const int tx = kb.x + (int)std::floor(p.x), tz = kb.z + (int)std::floor(p.z);
            // The rules for a wall or door that stood and broke: tougher this time, while the stock lasts; a Trap inside it
            if ((info.wallRule || info.door) && p.level == 0 && kb.stood[i]) {
                if (kb.design.strategy.hardenBreaches) {
                    const BuildMaterial m = tougher(kb.material[i]);
                    if (m != kb.material[i] && factionStock(w, kb.faction, materialItem(m)) >= 4) {
                        kb.material[i] = m;
                        ++kb.hardened;
                    }
                }
                if (kb.design.strategy.trapBreaches && !kb.trapped[i]) {
                    // The tile inside it: a step toward the middle of the base, along the side it stands on
                    const float mx = kb.x + kb.design.plan.w * 0.5f, mz = kb.z + kb.design.plan.d * 0.5f;
                    const float ddx = (float)tx + 0.5f - mx, ddz = (float)tz + 0.5f - mz;
                    const bool alongX = std::abs(ddx) / kb.design.plan.w > std::abs(ddz) / kb.design.plan.d;
                    const int ix = tx + (alongX ? (ddx > 0 ? -1 : 1) : 0), iz = tz + (alongX ? 0 : (ddz > 0 ? -1 : 1));
                    if (trapAt(w, ix + 0.5f, iz + 0.5f, 0) == NO_OBJECT &&
                        placeCostedProp(w, t, trapKind(), ix + 0.5f, iz + 0.5f, 0.0f, kb.faction, 0) != NO_OBJECT) {
                        ++kb.trapsAdded;
                    }
                    kb.trapped[i] = true;
                }
            }
            ObjectId placed = NO_OBJECT;
            if (info.foundation) placed = placeFoundation(w, t, tx, tz, tx, tz, kb.faction, kb.material[i]);
            else if (info.trap) placed = placeCostedProp(w, t, p.kind, (float)tx + 0.5f, (float)tz + 0.5f, 0.0f, kb.faction, p.level);
            else if (loosePiece(p.kind)) {
                float lx = 0.0f, lz = 0.0f;
                looseSpot(p, kb.x, kb.z, lx, lz);
                placed = placeCostedProp(w, t, p.kind, lx, lz, p.yaw, kb.faction, p.level);
                if (placed != NO_OBJECT && info.perimeter && !w.has<Material>(placed)) w.add(placed, Material{ BuildMaterial::Wood });
            }
            else placed = placePiece(w, t, p.kind, tx, tz, kb.faction, takesMaterial(p.kind) ? kb.material[i] : BuildMaterial::Wood, p.level, 0);
            if (placed != NO_OBJECT) {
                ++kb.tries[i];   // laid: if it is gone again before it stands, this counts toward giving it up
                ++laid;
                ++kb.relaid;
            }
        }
    }
}
