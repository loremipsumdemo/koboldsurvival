#include "base_design.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <queue>
#include <random>
#include <set>
#include <tuple>
#include <sstream>
#include <unordered_map>
#include "bombs.h"
#include "building.h"
#include "game_tables.h"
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
        { "tower", 0, 1, 2, 1, BuildMaterial::Wood, true, false, true, false },   // the core, its loot on floors 1 and 2
        { "tower_ring", 1, 1, 2, 1, BuildMaterial::Wood, true, false, true, false },
        { "deep_vault", 2, 1, 1, 0, BuildMaterial::Wood, true, false, true, false },   // two rings, one floor (only wood is given)
        { "vault_adapts", 1, 1, 1, 0, BuildMaterial::Wood, true, true, true, true },
        { "walls_first", 1, 1, 1, 0, BuildMaterial::Wood, true, false, false, true },  // a vault that shuts its walls before its door
        { "vault_walled", 1, 1, 1, 0, BuildMaterial::Wood, true, false, true, false, DefenseStrategy::RINGS, true },   // vault and its Altar in a Perimeter
    };
    return all;
}

// ---- A strategy's genes as text, and new strategies from old (docs/raid-tournament.md)
namespace {
const char* const SHAPE_WORDS[] = { "rings", "halls", "courtyard", "courtyard_low", "maze", "compound", "rooms" };
const char* const LINK_WORDS[] = { "maze", "hall", "comb" };
const char* const STONE_WORDS[] = { "none", "doors", "outer", "core", "gate", "path", "all" };
constexpr int SHAPE_COUNT = 7, LINK_COUNT = 3;

int roll(uint32_t& seed, int n) {
    seed = seed * 1664525u + 1013904223u;
    return (int)((seed >> 8) % (uint32_t)std::max(1, n));
}
bool chance(uint32_t& seed, int percent) { return roll(seed, 100) < percent; }
}

const char* stonePlanWord(int plan) { return STONE_WORDS[std::clamp(plan, 0, (int)STONE_PLANS - 1)]; }

std::string strategyText(const DefenseStrategy& s) {
    std::string out = std::string("shape=") + SHAPE_WORDS[std::clamp(s.shape, 0, SHAPE_COUNT - 1)];
    auto num = [&](const char* k, int v) { out += std::string(" ") + k + "=" + std::to_string(v); };
    num("rings", s.rings);
    num("doors", s.doors);
    num("floors", s.lootFloors);
    num("from", s.lootFrom);
    num("rx", s.roomsX);
    num("rz", s.roomsZ);
    out += std::string(" links=") + LINK_WORDS[std::clamp(s.links, 0, LINK_COUNT - 1)];
    num("seed", s.seed);
    num("big", s.bigRoom ? 1 : 0);
    num("perimeter", s.perimeter ? 1 : 0);
    num("traps", s.traps ? 1 : 0);
    num("doorsfirst", s.doorsFirst ? 1 : 0);
    num("harden", s.hardenBreaches ? 1 : 0);
    num("trapbreach", s.trapBreaches ? 1 : 0);
    out += std::string(" stone=") + stonePlanWord(s.stone);
    out += " name=" + s.name;
    return out;
}

bool parseStrategy(const std::string& text, DefenseStrategy& s) {
    std::istringstream in(text);
    std::string word;
    while (in >> word) {
        const size_t eq = word.find('=');
        if (eq == std::string::npos) return false;
        const std::string k = word.substr(0, eq), v = word.substr(eq + 1);
        auto pick = [&](const char* const* words, int count, int& to) {
            for (int i = 0; i < count; ++i) {
                if (v == words[i]) {
                    to = i;
                    return true;
                }
            }
            return false;
        };
        auto num = [&](int& to) {
            char* end = nullptr;
            const long n = std::strtol(v.c_str(), &end, 10);
            if (v.empty() || *end) return false;
            to = (int)n;
            return true;
        };
        auto flag = [&](bool& to) {
            int n = 0;
            if (!num(n)) return false;
            to = n != 0;
            return true;
        };
        bool ok = true;
        if (k == "shape") ok = pick(SHAPE_WORDS, SHAPE_COUNT, s.shape);
        else if (k == "rings") ok = num(s.rings);
        else if (k == "doors") ok = num(s.doors);
        else if (k == "floors") ok = num(s.lootFloors);
        else if (k == "from") ok = num(s.lootFrom);
        else if (k == "rx") ok = num(s.roomsX);
        else if (k == "rz") ok = num(s.roomsZ);
        else if (k == "links") ok = pick(LINK_WORDS, LINK_COUNT, s.links);
        else if (k == "seed") ok = num(s.seed);
        else if (k == "big") ok = flag(s.bigRoom);
        else if (k == "perimeter") ok = flag(s.perimeter);
        else if (k == "traps") ok = flag(s.traps);
        else if (k == "doorsfirst") ok = flag(s.doorsFirst);
        else if (k == "harden") ok = flag(s.hardenBreaches);
        else if (k == "trapbreach") ok = flag(s.trapBreaches);
        else if (k == "stone") ok = pick(STONE_WORDS, STONE_PLANS, s.stone);
        else if (k == "name") s.name = v;
        else return false;
        if (!ok) return false;
    }
    s.rings = std::clamp(s.rings, 0, 3);
    s.doors = s.doors >= 4 ? 4 : s.doors >= 2 ? 2 : 1;
    s.lootFloors = std::clamp(s.lootFloors, 1, 3);
    s.lootFrom = std::clamp(s.lootFrom, 0, 1);
    s.roomsX = std::clamp(s.roomsX, 2, 6);
    s.roomsZ = std::clamp(s.roomsZ, 2, 6);
    return true;
}

std::string strategyLabel(const DefenseStrategy& s) {
    std::string out;
    switch (s.shape) {
    case DefenseStrategy::ROOMS:
        out = std::string(LINK_WORDS[std::clamp(s.links, 0, LINK_COUNT - 1)]) + std::to_string(s.roomsX) + "x" + std::to_string(s.roomsZ) + (s.bigRoom ? "H" : "");
        break;
    case DefenseStrategy::RINGS:
        out = "ring" + std::to_string(s.rings) + (s.doors > 1 ? "d" + std::to_string(s.doors) : std::string()) +
              (s.lootFrom + s.lootFloors > 1 ? "^" + std::to_string(s.lootFrom + s.lootFloors - 1) : std::string());
        break;
    default: out = SHAPE_WORDS[std::clamp(s.shape, 0, SHAPE_COUNT - 1)]; break;
    }
    if (s.perimeter) out += "+P";
    if (s.stone > STONE_NONE && s.stone < STONE_PLANS) {
        std::string w = stonePlanWord(s.stone);
        w[0] = (char)(w[0] - 'a' + 'A');
        out += "/s" + w;
    }
    std::string rules;
    if (!s.traps) rules += "n";
    if (s.hardenBreaches) rules += "h";
    if (s.trapBreaches) rules += "t";
    if (!s.doorsFirst) rules += "w";
    if (!rules.empty()) out += "-" + rules;
    return out;
}

DefenseStrategy randomStrategy(uint32_t& seed) {
    DefenseStrategy s;
    const int shape = roll(seed, 20);
    s.shape = shape < 9 ? DefenseStrategy::RINGS : shape < 18 ? DefenseStrategy::ROOMS : DefenseStrategy::COMPOUND;
    s.rings = roll(seed, 4);
    static const int DOORS[] = { 1, 1, 2, 4 };
    s.doors = DOORS[roll(seed, 4)];
    const bool upstairs = chance(seed, 30);
    s.lootFrom = upstairs ? 1 : 0;
    s.lootFloors = upstairs ? 1 + roll(seed, 2) : 1;
    s.roomsX = 2 + roll(seed, 4);
    s.roomsZ = 2 + roll(seed, 4);
    s.links = roll(seed, LINK_COUNT);
    s.seed = 1 + roll(seed, 100000);
    s.bigRoom = chance(seed, 50);
    s.perimeter = chance(seed, 35);
    s.traps = chance(seed, 80);
    s.doorsFirst = chance(seed, 75);
    s.hardenBreaches = chance(seed, 30);
    s.trapBreaches = chance(seed, 30);
    s.stone = roll(seed, STONE_PLANS);
    s.name = strategyLabel(s);
    return s;
}

DefenseStrategy mutateStrategy(const DefenseStrategy& from, uint32_t& seed) {
    DefenseStrategy s = from;
    const bool rooms = s.shape == DefenseStrategy::ROOMS, rings = s.shape == DefenseStrategy::RINGS;
    const int changes = chance(seed, 60) ? 1 : 2;
    for (int k = 0; k < changes; ++k) {
        switch (roll(seed, 11)) {
        case 0: {   // another shape
            const int shapes[] = { DefenseStrategy::RINGS, DefenseStrategy::ROOMS, DefenseStrategy::COMPOUND };
            int next = s.shape;
            while (next == s.shape) next = shapes[roll(seed, 3)];
            s.shape = next;
            break;
        }
        case 1:   // bigger or smaller
            if (rooms) s.roomsX = std::clamp(s.roomsX + (chance(seed, 50) ? 1 : -1), 2, 6);
            else s.rings = std::clamp(s.rings + (chance(seed, 50) ? 1 : -1), 0, 3);
            break;
        case 2:
            if (rooms) s.roomsZ = std::clamp(s.roomsZ + (chance(seed, 50) ? 1 : -1), 2, 6);
            else s.doors = s.doors == 1 ? 2 : s.doors == 2 ? 4 : 1;
            break;
        case 3:   // how its rooms join, or where its loot is
            if (rooms) s.links = (s.links + 1 + roll(seed, LINK_COUNT - 1)) % LINK_COUNT;
            else if (rings) {
                const bool upstairs = s.lootFrom == 0;
                s.lootFrom = upstairs ? 1 : 0;
                s.lootFloors = upstairs ? 1 + roll(seed, 2) : 1;
            }
            break;
        case 4:
            if (rooms && s.links == 0) s.seed = 1 + roll(seed, 100000);
            else s.bigRoom = !s.bigRoom;
            break;
        case 5: s.perimeter = !s.perimeter; break;
        case 6: s.traps = !s.traps; break;
        case 7: s.doorsFirst = !s.doorsFirst; break;
        case 8: s.hardenBreaches = !s.hardenBreaches; break;
        case 9: s.trapBreaches = !s.trapBreaches; break;
        default: s.stone = (s.stone + 1 + roll(seed, STONE_PLANS - 1)) % STONE_PLANS; break;
        }
    }
    s.name = strategyLabel(s);
    return s;
}

BaseDesign designRingBase(const DefenseStrategy& s, int stores, int stockpiles);
BaseDesign designRaidBaseLaid(const DefenseStrategy& s, int stores, int stockpiles);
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
    std::vector<std::pair<int, int>> open;    // cells with no wall between them: one room (a hall of 2 by 2 cells)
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
    // Open cells: the wall between them goes, and a post where four open cells meet
    for (const auto& [a, b] : c.open) {
        const int ax = a % c.nx, az = a / c.nx, bx = b % c.nx, bz = b / c.nx;
        if (az == bz) {
            const int wx = std::max(ax, bx) * PITCH;
            for (int k = 1; k <= CELL; ++k) L.set(0, wx, az * PITCH + k, '.');
        } else {
            const int wz = std::max(az, bz) * PITCH;
            for (int k = 1; k <= CELL; ++k) L.set(0, ax * PITCH + k, wz, '.');
        }
    }
    for (int cz = 1; cz < c.nz; ++cz) {
        for (int cx = 1; cx < c.nx; ++cx) {
            const int px = cx * PITCH, pz = cz * PITCH;
            if (L.at(0, px - 1, pz) == '.' && L.at(0, px + 1, pz) == '.' && L.at(0, px, pz - 1) == '.' && L.at(0, px, pz + 1) == '.') L.set(0, px, pz, '.');
        }
    }
    // Each cell's room: open cells share one
    std::vector<int> group((size_t)(c.nx * c.nz));
    for (int i = 0; i < c.nx * c.nz; ++i) group[(size_t)i] = i;
    for (bool merged = true; merged;) {
        merged = false;
        for (const auto& [a, b] : c.open) {
            const int g = std::min(group[(size_t)a], group[(size_t)b]);
            if (group[(size_t)a] != g || group[(size_t)b] != g) group[(size_t)a] = group[(size_t)b] = g, merged = true;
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
    std::vector<int> queue;
    auto reach = [&](int cell, int d) {   // a cell reached, and every cell of its room with it
        for (int k = 0; k < c.nx * c.nz; ++k) {
            if (group[(size_t)k] == group[(size_t)cell] && depth[(size_t)k] < 0) depth[(size_t)k] = d, queue.push_back(k);
        }
    };
    reach(c.entry, 1);
    for (size_t q = 0; q < queue.size(); ++q) {
        const int a = queue[q];
        for (const auto& [p, r] : c.links) {
            const int b = p == a ? r : r == a ? p : -1;
            if (b < 0 || depth[(size_t)b] >= 0) continue;
            reach(b, depth[(size_t)a] + 1);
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

// A grid of rooms made from a strategy's genes (DefenseStrategy::ROOMS)
Layout roomsLayout(const DefenseStrategy& s) {
    Cells c;
    c.nx = std::clamp(s.roomsX, 2, 6);
    c.nz = std::clamp(s.roomsZ, 2, 6);
    const int n = c.nx * c.nz, midZ = c.nz / 2;
    c.built.assign((size_t)n, true);
    c.hall.assign((size_t)n, false);
    c.entry = c.id(c.nx - 1, midZ);
    c.entrySide = 0;
    if (s.links == 1) {
        // A hallway along the middle row from the way in, a chain of rooms north and south off each of its rooms
        for (int x = 0; x < c.nx; ++x) {
            c.hall[(size_t)c.id(x, midZ)] = true;
            if (x + 1 < c.nx) c.links.push_back({ c.id(x + 1, midZ), c.id(x, midZ) });
            for (int z = midZ - 1; z >= 0; --z) c.links.push_back({ c.id(x, z + 1), c.id(x, z) });
            for (int z = midZ + 1; z < c.nz; ++z) c.links.push_back({ c.id(x, z - 1), c.id(x, z) });
        }
    } else if (s.links == 2) {
        // A comb: a hallway down the east column, a row of rooms going west off each of its rooms
        for (int z = 0; z < c.nz; ++z) c.hall[(size_t)c.id(c.nx - 1, z)] = true;
        for (int z = midZ - 1; z >= 0; --z) c.links.push_back({ c.id(c.nx - 1, z + 1), c.id(c.nx - 1, z) });
        for (int z = midZ + 1; z < c.nz; ++z) c.links.push_back({ c.id(c.nx - 1, z - 1), c.id(c.nx - 1, z) });
        for (int z = 0; z < c.nz; ++z) {
            for (int x = c.nx - 2; x >= 0; --x) c.links.push_back({ c.id(x + 1, z), c.id(x, z) });
        }
    } else {
        // A maze dug from the way in, the seed picking the turns
        std::vector<bool> seen((size_t)n, false);
        std::vector<int> stack{ c.entry };
        seen[(size_t)c.entry] = true;
        uint32_t r = (uint32_t)s.seed * 2654435761u + 12345u;
        while (!stack.empty()) {
            const int a = stack.back(), ax = a % c.nx, az = a / c.nx;
            std::vector<int> next;
            if (ax > 0 && !seen[(size_t)(a - 1)]) next.push_back(a - 1);
            if (ax + 1 < c.nx && !seen[(size_t)(a + 1)]) next.push_back(a + 1);
            if (az > 0 && !seen[(size_t)(a - c.nx)]) next.push_back(a - c.nx);
            if (az + 1 < c.nz && !seen[(size_t)(a + c.nx)]) next.push_back(a + c.nx);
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
    }
    // The hall: the 2 by 2 rooms just west of the way in, one room of 7 by 7, a hallway (no loot)
    int hx = -1, hz = -1;
    if (s.bigRoom && c.nx >= 3) {
        hx = c.nx - 3;
        hz = std::clamp(midZ - 1, 0, c.nz - 2);
        const int a = c.id(hx, hz), b = c.id(hx + 1, hz), d = c.id(hx, hz + 1), e = c.id(hx + 1, hz + 1);
        c.open = { { a, b }, { d, e }, { a, d }, { b, e } };
        for (int k : { a, b, d, e }) c.hall[(size_t)k] = true;
    }
    std::vector<int> depth;
    Layout L = layoutFromCells(c, depth);
    if (hx >= 0) {
        // A bed for each of 3 builders along its north side (a tile in from the wall, clear of any door's inside tile), a torch south
        const int x0 = hx * PITCH, z0 = hz * PITCH;
        for (int k = 0; k < 3; ++k) L.set(0, x0 + 2 + 2 * k, z0 + 2, 'B');
        L.set(0, x0 + 4, z0 + 6, 'i');
    }
    spreadSpots(L, c, depth, 0);
    const int deep = deepestCell(c, depth);
    L.startX = (deep % c.nx) * PITCH + 1, L.startZ = (deep / c.nx) * PITCH + 1;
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
            if (c == 'B') plan.pieces.push_back(piece(PropKind::Bed, x, z));
            if (c == 'i') plan.pieces.push_back(piece(PropKind::StandingTorch, x, z));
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
// ---- Where stone goes first (StonePlan)
namespace {
// The plan's ground floor with a ring of open ground round it: the wall or door piece on each tile, and the loot's tiles
struct GroundGrid {
    int W = 0, D = 0;
    std::vector<int> piece;
    std::vector<bool> core;
    int at(int x, int z) const { return x + z * W; }
};

GroundGrid groundGrid(const BuildPlan& plan) {
    GroundGrid g;
    g.W = plan.w + 2;
    g.D = plan.d + 2;
    g.piece.assign((size_t)(g.W * g.D), -1);
    g.core.assign((size_t)(g.W * g.D), false);
    for (size_t i = 0; i < plan.pieces.size(); ++i) {
        const PlanPiece& p = plan.pieces[i];
        const int x = (int)std::floor(p.x) + 1, z = (int)std::floor(p.z) + 1;
        if (x < 0 || z < 0 || x >= g.W || z >= g.D || p.level != 0) continue;
        const PropInfo& info = propInfo(p.kind);
        if (info.door || info.wallRule) g.piece[(size_t)g.at(x, z)] = (int)i;
        else if (p.kind == PropKind::Barrel || p.kind == PropKind::Ladder || isStockpile(p.kind)) g.core[(size_t)g.at(x, z)] = true;
    }
    return g;
}

constexpr std::pair<int, int> STEPS[4] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };

// How many walls and doors in each tile is from the ring of open ground round the plan (fromLoot: from the loot's tiles), counting its
// own: a walk where stepping onto a wall or door costs 1
std::vector<int> pieceLayers(const GroundGrid& g, bool fromLoot) {
    std::vector<int> layer((size_t)(g.W * g.D), 1 << 20);
    std::deque<int> open;
    for (int z = 0; z < g.D; ++z) {
        for (int x = 0; x < g.W; ++x) {
            const int i = g.at(x, z);
            if (fromLoot ? g.core[(size_t)i] : (x == 0 || z == 0 || x == g.W - 1 || z == g.D - 1)) layer[(size_t)i] = 0, open.push_back(i);
        }
    }
    while (!open.empty()) {
        const int i = open.front();
        open.pop_front();
        for (const auto& [dx, dz] : STEPS) {
            const int nx = i % g.W + dx, nz = i / g.W + dz;
            if (nx < 0 || nz < 0 || nx >= g.W || nz >= g.D) continue;
            const int j = g.at(nx, nz), step = g.piece[(size_t)j] >= 0 ? 1 : 0;
            if (layer[(size_t)i] + step >= layer[(size_t)j]) continue;
            layer[(size_t)j] = layer[(size_t)i] + step;
            if (step) open.push_back(j);
            else open.push_front(j);
        }
    }
    return layer;
}

// The pieces on the way into the loot that takes the fewest Bombs (each tile costing `cost`), nearest the loot first
std::vector<int> cheapestWayPieces(const GroundGrid& g, const std::vector<int>& cost) {
    const size_t n = (size_t)(g.W * g.D);
    std::vector<int> best(n, 1 << 30), from(n, -1);
    using Item = std::pair<int, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    for (int z = 0; z < g.D; ++z) {
        for (int x = 0; x < g.W; ++x) {
            if (x == 0 || z == 0 || x == g.W - 1 || z == g.D - 1) open.push({ best[(size_t)g.at(x, z)] = 0, g.at(x, z) });
        }
    }
    int found = -1;
    while (!open.empty()) {
        const auto [c, i] = open.top();
        open.pop();
        if (c > best[(size_t)i]) continue;
        if (g.core[(size_t)i]) {
            found = i;
            break;
        }
        for (const auto& [dx, dz] : STEPS) {
            const int nx = i % g.W + dx, nz = i / g.W + dz;
            if (nx < 0 || nz < 0 || nx >= g.W || nz >= g.D) continue;
            const int j = g.at(nx, nz), nc = c + cost[(size_t)j];
            if (nc < best[(size_t)j]) {
                best[(size_t)j] = nc;
                from[(size_t)j] = i;
                open.push({ nc, j });
            }
        }
    }
    std::vector<int> out;
    for (int i = found; i >= 0; i = from[(size_t)i]) {
        if (g.piece[(size_t)i] >= 0) out.push_back(g.piece[(size_t)i]);
    }
    return out;
}

void orderStone(BaseDesign& out) {
    out.stoneOrder.clear();
    const int plan = out.strategy.stone;
    if (plan <= STONE_NONE || plan >= STONE_PLANS) return;
    const BuildPlan& bp = out.plan;
    const GroundGrid g = groundGrid(bp);
    const std::vector<int> fromOut = pieceLayers(g, false), fromLoot = pieceLayers(g, true);
    std::vector<int> outLayer(bp.pieces.size(), 1 << 20), lootLayer(bp.pieces.size(), 1 << 20);
    std::vector<int> ground, gates, upper;
    for (int k = 0; k < g.W * g.D; ++k) {
        const int i = g.piece[(size_t)k];
        if (i < 0) continue;
        outLayer[(size_t)i] = fromOut[(size_t)k];
        lootLayer[(size_t)i] = fromLoot[(size_t)k];
        ground.push_back(i);
    }
    for (size_t i = 0; i < bp.pieces.size(); ++i) {
        const PropInfo& info = propInfo(bp.pieces[i].kind);
        if (info.perimeter && !info.solid) gates.push_back((int)i);
        else if (bp.pieces[i].level > 0 && info.wallRule) upper.push_back((int)i);
    }
    auto isDoor = [&](int i) { return propInfo(bp.pieces[(size_t)i].kind).door; };
    // By layer, doors before walls in one; doorsOnly: no walls
    auto byLayer = [&](std::vector<int> list, const std::vector<int>& layer, bool doorsOnly) {
        if (doorsOnly) list.erase(std::remove_if(list.begin(), list.end(), [&](int i) { return !isDoor(i); }), list.end());
        std::stable_sort(list.begin(), list.end(), [&](int a, int b) {
            if (layer[(size_t)a] != layer[(size_t)b]) return layer[(size_t)a] < layer[(size_t)b];
            return isDoor(a) && !isDoor(b);
        });
        return list;
    };
    std::vector<int>& order = out.stoneOrder;
    switch (plan) {
    case STONE_DOORS: order = byLayer(ground, lootLayer, true); break;
    case STONE_OUTER: order = byLayer(ground, outLayer, false); break;
    case STONE_CORE: order = byLayer(ground, lootLayer, false); break;
    case STONE_GATE: {
        order = gates;
        const std::vector<int> doors = byLayer(ground, outLayer, true);
        order.insert(order.end(), doors.begin(), doors.end());
        break;
    }
    case STONE_PATH: {
        std::vector<bool> stone(bp.pieces.size(), false);
        for (int round = 0; round < 1000; ++round) {
            std::vector<int> cost((size_t)(g.W * g.D), 0);
            for (int k = 0; k < g.W * g.D; ++k) {
                const int i = g.piece[(size_t)k];
                if (i < 0) continue;
                const double hp = isDoor(i) ? DOOR_HEALTH : WALL_HEALTH;
                cost[(size_t)k] = bombsFor(hp * materialToughness(stone[(size_t)i] ? BuildMaterial::Stone : BuildMaterial::Wood));
            }
            bool added = false;
            for (int i : cheapestWayPieces(g, cost)) {
                if (stone[(size_t)i]) continue;
                stone[(size_t)i] = true;
                order.push_back(i);
                added = true;
            }
            if (!added) break;
        }
        break;
    }
    case STONE_ALL: {
        order = byLayer(ground, outLayer, false);
        order.insert(order.end(), upper.begin(), upper.end());
        order.insert(order.end(), gates.begin(), gates.end());
        break;
    }
    default: break;
    }
}
}

// Every room of a plan with a way out: a walk from outside its box (on the ground, through doors, up ladders onto upper floors) that
// reaches every floor tile inside. Where a room can't be reached, a wall between it and a room that can becomes a door, till every one
// can. (The Perimeter is left out: it is drawn with its Gate on the base's way-in side.)
static void connectRooms(BaseDesign& out) {
    BuildPlan& plan = out.plan;
    int x0 = 1 << 20, z0 = 1 << 20, x1 = -(1 << 20), z1 = -(1 << 20), levels = 1;
    for (const PlanPiece& p : plan.pieces) {
        if (propInfo(p.kind).perimeter) continue;
        const int x = (int)std::floor(p.x), z = (int)std::floor(p.z);
        x0 = std::min(x0, x), z0 = std::min(z0, z), x1 = std::max(x1, x), z1 = std::max(z1, z);
        levels = std::max(levels, p.level + 2);
    }
    if (x1 < x0) return;
    --x0, --z0, ++x1, ++z1;   // a ring of open ground round it
    const int W = x1 - x0 + 1, D = z1 - z0 + 1, N = W * D;
    for (int round = 0; round < 400; ++round) {
        std::vector<int> wall((size_t)(N * levels), -1);
        std::vector<char> floor((size_t)(N * levels), 0), need((size_t)(N * levels), 0), ladder((size_t)(N * levels), 0);
        auto at = [&](int l, int x, int z) { return (size_t)(l * N + (z - z0) * W + (x - x0)); };
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) floor[at(0, x, z)] = 1;   // the ground is walkable everywhere
        }
        for (size_t i = 0; i < plan.pieces.size(); ++i) {
            const PlanPiece& p = plan.pieces[i];
            const PropInfo& info = propInfo(p.kind);
            if (info.perimeter) continue;
            const int x = (int)std::floor(p.x), z = (int)std::floor(p.z);
            if (info.foundation) need[at(0, x, z)] = 1;
            else if (info.upperFloor && p.level + 1 < levels) floor[at(p.level + 1, x, z)] = need[at(p.level + 1, x, z)] = 1;
            else if (info.ladder) ladder[at(p.level, x, z)] = 1;
            else if (info.wallRule && !info.door) wall[at(p.level, x, z)] = (int)i;
        }
        // The walk from outside
        std::vector<char> seen((size_t)(N * levels), 0);
        std::vector<std::array<int, 3>> open;
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                if ((x == x0 || x == x1 || z == z0 || z == z1) && wall[at(0, x, z)] < 0) seen[at(0, x, z)] = 1, open.push_back({ 0, x, z });
            }
        }
        while (!open.empty()) {
            const auto [l, x, z] = open.back();
            open.pop_back();
            for (const auto& [dx, dz] : STEPS) {
                const int nx = x + dx, nz = z + dz;
                if (nx < x0 || nz < z0 || nx > x1 || nz > z1) continue;
                // On its own floor, and from a ladder onto the floor over it
                for (int nl = l; nl <= std::min(l + 1, levels - 1); ++nl) {
                    if (nl > l && !ladder[at(l, x, z)]) break;
                    const size_t j = at(nl, nx, nz);
                    if (seen[j] || !floor[j] || wall[j] >= 0) continue;
                    seen[j] = 1;
                    open.push_back({ nl, nx, nz });
                }
            }
        }
        out.shutIn = 0;
        for (size_t j = 0; j < need.size(); ++j) out.shutIn += need[j] && wall[j] < 0 && !seen[j];
        if (out.shutIn == 0) return;
        // A wall with a reached tile on one side and a shut-in one on the other (across it first, then beside it) becomes a door
        int pick = -1;
        for (int pass = 0; pass < 2 && pick < 0; ++pass) {
            for (int l = 0; l < levels && pick < 0; ++l) {
                for (int z = z0 + 1; z < z1 && pick < 0; ++z) {
                    for (int x = x0 + 1; x < x1 && pick < 0; ++x) {
                        const int w = wall[at(l, x, z)];
                        if (w < 0) continue;
                        for (int k = 0; k < 4 && pick < 0; ++k) {
                            const auto [ax, az] = STEPS[k];
                            const size_t a = at(l, x + ax, z + az);
                            if (!seen[a]) continue;
                            for (int m = 0; m < 4; ++m) {
                                const auto [bx, bz] = STEPS[m];
                                if (pass == 0 ? !(bx == -ax && bz == -az) : (bx == ax && bz == az)) continue;
                                const size_t b = at(l, x + bx, z + bz);
                                if (need[b] && wall[b] < 0 && !seen[b]) {
                                    pick = w;
                                    break;
                                }
                            }
                        }
                    }
                }
            }
        }
        if (pick < 0) return;   // shut in behind more than one wall: left counted in shutIn
        plan.pieces[(size_t)pick].kind = PropKind::WoodDoor;
        ++out.doorsAdded;
        ++out.doors;
    }
}

BaseDesign designRaidBase(const DefenseStrategy& s, int stores, int stockpiles) {
    BaseDesign out = designRaidBaseLaid(s, stores, stockpiles);
    connectRooms(out);
    if (out.doorsAdded) out.bombsToCore = planBombsToCore(out.plan, s.material);
    orderStone(out);
    return out;
}

BaseDesign designRaidBaseLaid(const DefenseStrategy& s, int stores, int stockpiles) {
    switch (s.shape) {
    case DefenseStrategy::ROOMS: {
        BaseDesign out = designFromLayout(s, roomsLayout(s), stores, stockpiles);
        // A Perimeter round it, its Altar (2 tiles west of the base) inside, the Gate on the east
        if (s.perimeter) addPerimeter(out, -2 - 4, -3, out.plan.w + 2, out.plan.d + 2, out.plan.d / 2);
        return out;
    }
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

// A faction's loose pieces and Traps, by storey and tile; every faction's in one pass over the props, for all the bases that look in a
// step (their looks fall in the same steps)
using LooseMap = std::unordered_multimap<long long, ObjectId>;
long long looseKey(int s, float x, float z) { return (long long)s * 4000000000000LL + tileKey((int)std::floor(x), (int)std::floor(z)); }
std::unordered_map<int, LooseMap> looseMaps(World& w) {
    std::unordered_map<int, LooseMap> m;
    for (ObjectId e : w.view<Prop, Owner, Transform>()) {
        const PropKind k = w.get<Prop>(e)->kind;
        if (!loosePiece(k) && !propInfo(k).trap) continue;
        const Transform* tr = w.get<Transform>(e);
        m[w.get<Owner>(e)->faction].emplace(looseKey(storeyOf(w, e), tr->x, tr->z), e);
    }
    return m;
}

ObjectId trapAt(World& w, const LooseMap& loose, float x, float z, int level) {
    const auto [a, b] = loose.equal_range(looseKey(level, x, z));
    for (auto it = a; it != b; ++it) {
        if (w.has<Prop>(it->second) && propInfo(w.get<Prop>(it->second)->kind).trap) return it->second;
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
    if (info.trap) return trapAt(w, loose, (float)tx + 0.5f, (float)tz + 0.5f, p.level);
    return groundPieceAt(w, tx, tz, p.level);
}

// The order a base goes up in, as stages: the foundation (0); the ground floor's walls and doors (1, 2, by the rule); then storey by
// storey, the walls and ladder standing on it (3 + 2L) before the floor over them (4 + 2L), which they hold up (an upper floor with
// nothing finished under it within FLOOR_SPAN falls in at once); Traps last (90)
int stepInLayer(const KeptBase& kb, const PlanPiece& p) {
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
// Its layer first (the starter, then outward), then its step in the layer
int pieceRank(const KeptBase& kb, size_t i) {
    const int layer = i < kb.layer.size() ? kb.layer[i] : 0;
    return layer * 100 + stepInLayer(kb, kb.design.plan.pieces[i]);
}

BuildMaterial tougher(BuildMaterial m) {
    switch (m) {
    case BuildMaterial::Wood: return BuildMaterial::Stone;
    case BuildMaterial::Stone: return BuildMaterial::Iron;
    default: return m;
    }
}

// The material a piece takes (one of what it is made of, a Perimeter piece's four)
int materialCost(PropKind k) { return std::max(1, (int)std::ceil(propInfo(k).materials - 1e-9)); }
}

void keptBaseSystem(World& w, Terrain& t, float dt) {
    std::unordered_map<int, LooseMap> maps;
    bool mapped = false;
    static const LooseMap noPieces;
    const int stoneItem = materialItem(BuildMaterial::Stone);
    for (ObjectId e : w.view<KeptBase>()) {
        KeptBase& kb = *w.get<KeptBase>(e);
        if ((kb.look -= dt) > 0.0f) continue;
        kb.look = BASE_LOOK_SECONDS;
        if (!mapped) {
            maps = looseMaps(w);
            mapped = true;
        }
        const auto mine = maps.find(kb.faction);
        const LooseMap& loose = mine != maps.end() ? mine->second : noPieces;
        const std::vector<PlanPiece>& pieces = kb.design.plan.pieces;
        if (kb.material.size() != pieces.size()) {
            kb.material.assign(pieces.size(), kb.design.strategy.material);
            kb.trapped.assign(pieces.size(), false);
            kb.stood.assign(pieces.size(), false);
            kb.tries.assign(pieces.size(), 0);
            kb.layer = planBuildLayers(kb.design);
        }
        // What is there, and what is not (never built yet, or broken): foundations first, then (by the rule) doors or walls, then each
        // floor up
        std::vector<ObjectId> at(pieces.size(), NO_OBJECT);
        std::vector<std::pair<int, size_t>> gone;
        int kept = 0, built = 0, foundations = 0;
        kb.starterPieces = kb.starterBuilt = 0;
        for (size_t i = 0; i < pieces.size(); ++i) {
            const PlanPiece& p = pieces[i];
            if (!keptPiece(p.kind)) continue;
            ++kept;
            const PropInfo& info = propInfo(p.kind);
            const ObjectId there = standing(w, p, kb.x, kb.z, loose);
            at[i] = there;
            const bool starter = i < kb.layer.size() && kb.layer[i] == 0;
            kb.starterPieces += starter ? 1 : 0;
            kb.starterBuilt += starter && there != NO_OBJECT && !w.has<Blueprint>(there) ? 1 : 0;
            if (there != NO_OBJECT) {
                if (!w.has<Blueprint>(there)) {
                    kb.stood[i] = true;
                    kb.tries[i] = 0;
                    ++built;
                }
                if (info.foundation) ++foundations;
                continue;
            }
            if (kb.tries[i] >= BASE_TRIES) continue;
            gone.push_back({ pieceRank(kb, i), i });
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
                const ObjectId there = at[i];
                const int c = there != NO_OBJECT ? (w.has<Blueprint>(there) ? 1 : 0) : (kb.tries[i] >= BASE_TRIES ? 3 : 2);
                ++n[(size_t)s][(size_t)c];
                if (info.foundation && there != NO_OBJECT) (w.has<Blueprint>(there) ? fPlan : fBuilt)++;
            }
            kb.status = "starter " + std::to_string(kb.starterBuilt) + " of " + std::to_string(kb.starterPieces) + "; foundation " + std::to_string(fBuilt) + " built, " + std::to_string(fPlan) + " plan";
            for (size_t s = 0; s < n.size(); ++s) {
                kb.status += "; s" + std::to_string(s) + " " + std::to_string(n[s][0]) + "/" + std::to_string(n[s][1]) + "/" + std::to_string(n[s][2]) + "/" +
                             std::to_string(n[s][3]);
            }
        }
        if (!kb.building) continue;
        // None of its foundation yet: the whole of it at once (a building is begun at least 3 by 3)
        if (foundations == 0) {
            // The starter's foundation (its box, at least 3 by 3 inside the plan); the rest is laid tile by tile, layer by layer
            int x0 = kb.design.plan.w, z0 = kb.design.plan.d, x1 = -1, z1 = -1;
            for (size_t i = 0; i < pieces.size(); ++i) {
                if (!propInfo(pieces[i].kind).foundation || i >= kb.layer.size() || kb.layer[i] != 0) continue;
                const int px = (int)std::floor(pieces[i].x), pz = (int)std::floor(pieces[i].z);
                x0 = std::min(x0, px), z0 = std::min(z0, pz), x1 = std::max(x1, px), z1 = std::max(z1, pz);
            }
            if (x1 < 0) x0 = z0 = 0, x1 = kb.design.plan.w - 1, z1 = kb.design.plan.d - 1;
            while (x1 - x0 < 2) (x1 < kb.design.plan.w - 1 ? ++x1 : --x0);
            while (z1 - z0 < 2) (z1 < kb.design.plan.d - 1 ? ++z1 : --z0);
            if (placeFoundation(w, t, kb.x + x0, kb.z + z0, kb.x + x1, kb.z + z1, kb.faction, kb.design.strategy.material) !=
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
            if (keptPiece(pieces[i].kind) && at[i] != NO_OBJECT && w.has<Blueprint>(at[i])) stage = std::min(stage, pieceRank(kb, i));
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
        // Stone: down the stone order, the pieces the stone in stock pays for now (less what stone blueprints still wait for); a piece
        // that is stone already is passed over, and the first one the stock can't pay for ends it (the order is kept)
        std::vector<bool> stoneNow(pieces.size(), false);
        int pending = 0;
        if (!kb.design.stoneOrder.empty()) {
            int stock = factionStock(w, kb.faction, stoneItem);
            for (size_t i = 0; i < pieces.size(); ++i) {
                if (at[i] == NO_OBJECT || !w.has<Blueprint>(at[i]) || materialOf(w, at[i]) != BuildMaterial::Stone) continue;
                ++pending;
                stock -= std::max(0, materialCost(pieces[i].kind) - w.get<Blueprint>(at[i])->supplied);
            }
            for (int i : kb.design.stoneOrder) {
                if (at[(size_t)i] != NO_OBJECT && materialOf(w, at[(size_t)i]) == BuildMaterial::Stone) continue;
                const int cost = materialCost(pieces[(size_t)i].kind);
                if (stock < cost) break;
                stock -= cost;
                stoneNow[(size_t)i] = true;
            }
            // In the hours for it, standing wooden pieces the stone pays for are rebuilt in stone where they stand, in the order
            if (kb.upgrading) {
                for (int i : kb.design.stoneOrder) {
                    if (pending >= BASE_STONE_PENDING) break;
                    const ObjectId there = at[(size_t)i];
                    if (!stoneNow[(size_t)i] || there == NO_OBJECT || w.has<Blueprint>(there)) continue;
                    rebuildPieceIn(w, there, BuildMaterial::Stone);
                    kb.material[(size_t)i] = BuildMaterial::Stone;
                    ++kb.upgraded;
                    ++pending;
                }
            }
        }
        int laid = 0;
        for (const auto& [rank, i] : gone) {
            if (laid >= BASE_RELAY_PER_LOOK || rank > upTo) break;
            const PlanPiece& p = pieces[i];
            const PropInfo& info = propInfo(p.kind);
            const int tx = kb.x + (int)std::floor(p.x), tz = kb.z + (int)std::floor(p.z);
            // In stone while the stock pays for it (the stone order); one that was stone and is not paid for now comes back in wood
            if (!kb.design.stoneOrder.empty()) {
                if (stoneNow[i]) kb.material[i] = BuildMaterial::Stone;
                else if (kb.material[i] == BuildMaterial::Stone) kb.material[i] = BuildMaterial::Wood;
            }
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
                    if (trapAt(w, loose, ix + 0.5f, iz + 0.5f, 0) == NO_OBJECT &&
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
                if (placed != NO_OBJECT && info.perimeter && !w.has<Material>(placed)) w.add(placed, Material{ kb.material[i] });
            }
            else placed = placePiece(w, t, p.kind, tx, tz, kb.faction, takesMaterial(p.kind) ? kb.material[i] : BuildMaterial::Wood, p.level, 0);
            if (placed != NO_OBJECT) {
                ++kb.tries[i];   // laid: if it is gone again before it stands, this counts toward giving it up
                ++laid;
                ++kb.relaid;
                if (kb.material[i] == BuildMaterial::Stone && (takesMaterial(p.kind) || info.perimeter)) ++kb.stoneLaid;
            }
        }
    }
}

std::vector<int> planBuildLayers(const BaseDesign& d) {
    const BuildPlan& plan = d.plan;
    GroundGrid g = groundGrid(plan);
    // The starter's seeds: its first barrels (in plan order, the order they are filled) and its stockpiles
    std::fill(g.core.begin(), g.core.end(), false);
    int barrels = 0;
    for (const PlanPiece& p : plan.pieces) {
        const bool barrel = p.kind == PropKind::Barrel;
        if (!(barrel && barrels < BASE_STARTER_BARRELS) && !isStockpile(p.kind)) continue;
        barrels += barrel ? 1 : 0;
        const int x = (int)std::floor(p.x) + 1, z = (int)std::floor(p.z) + 1;
        if (x >= 0 && z >= 0 && x < g.W && z < g.D) g.core[(size_t)g.at(x, z)] = true;
    }
    const std::vector<int> walls = pieceLayers(g, true);
    std::vector<int> out(plan.pieces.size(), 0);
    for (size_t i = 0; i < plan.pieces.size(); ++i) {
        const PlanPiece& p = plan.pieces[i];
        if (propInfo(p.kind).perimeter) {
            out[i] = BASE_PERIMETER_LAYER;
            continue;
        }
        const int x = (int)std::floor(p.x) + 1, z = (int)std::floor(p.z) + 1;
        if (x < 0 || z < 0 || x >= g.W || z >= g.D) continue;
        const int k = g.at(x, z);
        // A wall or door (and all on its tile) is the shell of the layer inside it
        out[i] = std::max(0, walls[(size_t)k] - (g.piece[(size_t)k] >= 0 ? 1 : 0));
    }
    return out;
}

int starterMaterial(const BaseDesign& d) {
    const std::vector<int> layer = planBuildLayers(d);
    int n = 0;
    for (size_t i = 0; i < d.plan.pieces.size(); ++i) {
        const PlanPiece& p = d.plan.pieces[i];
        if (layer[i] != 0 || !keptPiece(p.kind)) continue;
        n += materialCost(p.kind);
    }
    return n;
}

BaseDesign designTunnelBase(unsigned seed) {
    BaseDesign out;
    out.strategy.name = "tunnel";
    out.strategy.shape = DefenseStrategy::ROOMS;
    BuildPlan& plan = out.plan;
    plan.name = "raid_tunnel";
    std::mt19937 rng(seed);
    auto roll = [&](int lo, int hi) { return lo + (int)(rng() % (unsigned)(hi - lo + 1)); };
    using Tile = std::pair<int, int>;
    std::map<Tile, char> g;   // the ground: '#' wall, '.' floor, 'D' door; missing is outside
    auto at = [&](int x, int z) { const auto it = g.find({ x, z }); return it == g.end() ? ' ' : it->second; };
    auto wall = [&](int x, int z) { if (at(x, z) == ' ') g[{ x, z }] = '#'; };
    auto rect = [&](int x0, int z0, int x1, int z1) {
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                if (x == x0 || x == x1 || z == z0 || z == z1) wall(x, z);
                else g[{ x, z }] = '.';
            }
        }
    };
    enum Kind { STORE, VAULT, ARMORY, BARRACKS, WORKSHOP, HALL, PANTRY, DECOY, KINDS };
    struct Room {
        int x0, z0, x1, z1, storeys, kind;
        std::vector<Tile> fronts;   // the tiles inside its doors, kept clear
    };
    std::vector<Room> rooms;
    // A strip: rooms side by side along one side of a tunnel, sharing walls. u runs along the tunnel, v away from it, v = 0 on the
    // tunnel's wall. A room is reached by a door in the tunnel's wall, through a corridor 0-2 tiles long, or only through a door from
    // the room before it; neighbours often have a door between them too
    auto strip = [&](std::function<Tile(int, int)> map, int count, int deepest) {
        int u = 0, prevVn = 0, prevVf = 0;
        size_t prev = SIZE_MAX;
        for (int k = 0; k < count; ++k) {
            const int w = roll(3, 7), d = roll(3, deepest);
            bool own = prev == SIZE_MAX || roll(0, 99) < 75;
            const int c = own ? roll(0, 2) : 0;
            const int u0 = u, u1 = u + w + 1, vn = c == 0 ? 0 : c + 1, vf = vn + d + 1, um = u0 + 1 + w / 2;
            const int lo = std::max(vn, prevVn) + 1, hi = std::min(vf, prevVf) - 1;
            const bool side = prev != SIZE_MAX && lo <= hi && (!own || roll(0, 99) < 40);
            if (!side) own = true;
            const Tile a = map(u0, vn), b = map(u1, vf);
            Room r{ std::min(a.first, b.first), std::min(a.second, b.second), std::max(a.first, b.first), std::max(a.second, b.second), 1, roll(0, KINDS - 1), {} };
            const int s = roll(0, 99);
            r.storeys = s < 25 ? 1 : s < 60 ? 2 : s < 85 ? 3 : 4;
            for (int z = r.z0; z <= r.z1; ++z) {
                for (int x = r.x0; x <= r.x1; ++x) {
                    if (x == r.x0 || x == r.x1 || z == r.z0 || z == r.z1) wall(x, z);
                    else g[{ x, z }] = '.';
                }
            }
            if (own) {
                g[map(um, 0)] = 'D';
                for (int v = 1; v <= c; ++v) {
                    g[map(um, v)] = '.';
                    const Tile l = map(um - 1, v), rr = map(um + 1, v);
                    wall(l.first, l.second);
                    wall(rr.first, rr.second);
                }
                if (c > 0) g[map(um, vn)] = 'D';
                r.fronts.push_back(map(um, vn + 1));
            }
            if (side) {
                const int vm = (lo + hi) / 2;
                g[map(u0, vm)] = 'D';
                rooms[prev].fronts.push_back(map(u0 - 1, vm));
                r.fronts.push_back(map(u0 + 1, vm));
            }
            prev = rooms.size();
            rooms.push_back(r);
            prevVn = vn;
            prevVf = vf;
            u = u1;
        }
    };
    // The arms (west and east) run along z 0-1, walls at z -1 and 2; the main tunnel comes up to them along x 0-1 from the south
    strip([](int u, int v) { return Tile{ u, -1 - v }; }, 5, 7);         // north of the east arm
    strip([](int u, int v) { return Tile{ -u, -1 - v }; }, 5, 7);        // north of the west arm
    strip([](int u, int v) { return Tile{ 2 + u, 2 + v }; }, 5, 6);      // south of the east arm
    strip([](int u, int v) { return Tile{ -1 - u, 2 + v }; }, 5, 6);     // south of the west arm
    int reach = 2, armW = 0, armE = 1;
    for (const Room& r : rooms) {
        reach = std::max(reach, r.z1);
        armW = std::min(armW, r.x0);
        armE = std::max(armE, r.x1);
    }
    const int z0 = reach + 1;
    strip([z0](int u, int v) { return Tile{ 2 + v, z0 + u }; }, 6, 7);  // east of the main tunnel
    strip([z0](int u, int v) { return Tile{ -1 - v, z0 + u }; }, 6, 7);  // west of the main tunnel
    int south = z0;
    for (const Room& r : rooms) south = std::max(south, r.z1);
    rect(armW, -1, armE, 2);
    rect(-1, 2, 2, south + 1);
    g[{ 0, 2 }] = '.';
    g[{ 1, 2 }] = '.';
    g[{ 0, south + 1 }] = 'D';   // the way in, at the main tunnel's south end
    // Shift to the plan's own tiles
    int mx = 0, mz = 0, Mx = 0, Mz = 0;
    for (const auto& [t, c] : g) {
        mx = std::min(mx, t.first);
        mz = std::min(mz, t.second);
        Mx = std::max(Mx, t.first);
        Mz = std::max(Mz, t.second);
    }
    plan.w = Mx - mx + 1;
    plan.d = Mz - mz + 1;
    std::set<std::tuple<int, int, int, int>> have;
    auto put = [&](PropKind k, int x, int z, int level = 0) {
        if (have.insert({ (int)k, x, z, level }).second) plan.pieces.push_back(piece(k, x - mx, z - mz, level));
    };
    for (const auto& [t, c] : g) {
        put(PropKind::Foundation, t.first, t.second);
        if (c == '#') put(PropKind::WoodWall, t.first, t.second);
        if (c == 'D') {
            put(PropKind::WoodDoor, t.first, t.second);
            ++out.doors;
        }
    }
    int storeys = 1;
    for (Room& r : rooms) {
        // The ladders: two tiles in a corner, used in turn going up, the corner none of the doors open onto
        Tile la{ 0, 0 }, lb{ 0, 0 };
        std::set<Tile> keep(r.fronts.begin(), r.fronts.end());
        if (r.storeys > 1) {
            bool found = false;
            const int first = roll(0, 3);
            for (int i = 0; i < 4 && !found; ++i) {
                const int corner = (first + i) % 4;
                const bool east = corner & 1, south = corner & 2;
                const Tile a{ east ? r.x1 - 1 : r.x0 + 1, south ? r.z1 - 1 : r.z0 + 1 };
                const Tile b{ a.first + (east ? -1 : 1), a.second };
                std::set<Tile> near;
                for (const Tile& t : { a, b }) {
                    near.insert(t);
                    near.insert({ t.first + 1, t.second });
                    near.insert({ t.first - 1, t.second });
                    near.insert({ t.first, t.second + 1 });
                    near.insert({ t.first, t.second - 1 });
                }
                bool clash = false;
                for (const Tile& f : r.fronts) clash = clash || near.count(f);
                if (clash) continue;
                found = true;
                la = a;
                lb = b;
                keep.insert(near.begin(), near.end());
            }
            if (!found) r.storeys = 1;
        }
        storeys = std::max(storeys, r.storeys);
        for (int level = 1; level < r.storeys; ++level) {
            const Tile hole = (level - 1) % 2 == 0 ? la : lb;
            for (int z = r.z0; z <= r.z1; ++z) {
                for (int x = r.x0; x <= r.x1; ++x) {
                    if (!(x == hole.first && z == hole.second)) put(PropKind::UpperFloor, x, z, level - 1);
                    if (x == r.x0 || x == r.x1 || z == r.z0 || z == r.z1) put(PropKind::WoodWall, x, z, level);
                }
            }
        }
        for (int level = 0; level + 1 < r.storeys; ++level) {
            const Tile t = level % 2 == 0 ? la : lb;
            put(PropKind::Ladder, t.first, t.second, level);
        }
        for (int z = r.z0; z <= r.z1; ++z)   // the roof: a floor over the top storey, whole
            for (int x = r.x0; x <= r.x1; ++x) put(PropKind::UpperFloor, x, z, r.storeys - 1);
        // What is in it, storey by storey: things stand along the walls, the middle is kept clear to walk
        for (int level = 0; level < r.storeys; ++level) {
            std::vector<Tile> ring;
            for (int z = r.z0 + 1; z < r.z1; ++z) {
                for (int x = r.x0 + 1; x < r.x1; ++x) {
                    const bool edge = x == r.x0 + 1 || x == r.x1 - 1 || z == r.z0 + 1 || z == r.z1 - 1;
                    if (edge && !keep.count({ x, z })) ring.push_back({ x, z });
                }
            }
            for (size_t i = ring.size(); i > 1; --i) std::swap(ring[i - 1], ring[rng() % i]);
            size_t next = 0;
            auto add = [&](PropKind k, int n) {
                for (int i = 0; i < n && next < ring.size(); ++i, ++next) {
                    put(k, ring[next].first, ring[next].second, level);
                    if (k == PropKind::Barrel) ++out.storeSpots;
                }
            };
            const int n = (int)ring.size();
            const PropKind kind = PropKind::Barrel;
            PropKind trap = PropKind::Barrel, bombMachine = PropKind::Barrel;
            propKindNamed("Trap", trap);
            propKindNamed("BombMachine", bombMachine);
            if (level == 0) {
                switch (r.kind) {
                case STORE: add(PropKind::Barrel, n * 7 / 10); break;
                case VAULT:
                    add(PropKind::LockedChest, 1);
                    add(PropKind::Barrel, n);
                    if (!keep.count({ (r.x0 + r.x1) / 2, (r.z0 + r.z1) / 2 }))
                        put(trap, (r.x0 + r.x1) / 2, (r.z0 + r.z1) / 2, 0);
                    break;
                case ARMORY: add(PropKind::WeaponRack, 2); add(PropKind::ArmorStand, 1); add(PropKind::Barrel, 2); break;
                case BARRACKS: add(PropKind::Bed, std::max(1, n / 3)); add(PropKind::EndTable, 1); add(PropKind::Barrel, 1); break;
                case WORKSHOP: add(PropKind::Forge, 1); add(bombMachine, 1); add(PropKind::Stove, 1); add(PropKind::Barrel, 2); break;
                case HALL: add(PropKind::StandingTorch, 2); add(PropKind::Bench, 1); add(PropKind::Chair, 2); add(PropKind::Barrel, 1); break;
                case PANTRY: add(PropKind::WoodStockpile, 1); add(PropKind::StoneStockpile, 1); add(PropKind::Barrel, 3); break;
                default: break;   // a decoy: nothing on the ground floor, it is all upstairs
                }
            } else {
                if (r.kind == BARRACKS) add(PropKind::Bed, std::max(1, n / 3));
                add(kind, r.kind == VAULT || r.kind == DECOY ? n : n / 2);
            }
        }
    }
    plan.floors = storeys;
    out.floors = storeys;
    connectRooms(out);
    out.bombsToCore = planBombsToCore(plan, BuildMaterial::Wood);
    return out;
}
BaseDesign designCityBase(unsigned seed, std::vector<std::pair<int, int>>& roads, std::vector<std::pair<int, int>>& boulders,
                          std::vector<std::pair<int, int>>& trees) {
    boulders.clear();
    trees.clear();
    BaseDesign out;
    out.strategy.name = "city";
    out.strategy.shape = DefenseStrategy::ROOMS;
    BuildPlan& plan = out.plan;
    plan.name = "raid_city";
    std::mt19937 rng(seed);
    auto roll = [&](int lo, int hi) { return hi <= lo ? lo : lo + (int)(rng() % (unsigned)(hi - lo + 1)); };
    using Tile = std::pair<int, int>;
    std::set<Tile> road;
    std::vector<std::tuple<PropKind, int, int, int>> pieces;   // kind, x, z, level, before the shift into the plan's tiles
    std::set<std::tuple<int, int, int, int>> have;
    auto put = [&](PropKind k, int x, int z, int level = 0) {
        if (have.insert({ (int)k, x, z, level }).second) pieces.push_back({ k, x, z, level });
    };
    PropKind trap = PropKind::Barrel, bombMachine = PropKind::Barrel, torch = PropKind::Barrel;
    propKindNamed("Trap", trap);
    propKindNamed("BombMachine", bombMachine);
    propKindNamed("WallTorch", torch);
    std::vector<PlanPiece> torches;   // already in the town's tiles, facing their way (yaw)
    enum Kind { STORE, VAULT, ARMORY, BARRACKS, WORKSHOP, HALL, PANTRY, DECOY, KINDS };
    int storeysMost = 1;
    // One building: a footprint in a w by d box, its front (row 0) on the road; map turns (i, j) into the town's tiles
    auto building = [&](int w, int d, std::function<Tile(int, int)> map) {
        std::vector<std::vector<char>> f((size_t)w, std::vector<char>((size_t)d, 1));   // in the footprint
        auto cut = [&](int i0, int j0, int i1, int j1) {
            for (int i = std::max(0, i0); i <= std::min(w - 1, i1); ++i)
                for (int j = std::max(0, j0); j <= std::min(d - 1, j1); ++j) f[(size_t)i][(size_t)j] = 0;
        };
        // The shape: a plain box only now and then, else an L, T, U or cross (arms at least 5 tiles thick), a circle, an oval or two
        // ovals run together; one too small for its shape takes a simpler one
        auto oval = [&](float ci, float cj, float ri, float rj) {
            for (int i = 0; i < w; ++i)
                for (int j = 0; j < d; ++j) {
                    const float a = ((float)i + 0.5f - ci) / ri, b = ((float)j + 0.5f - cj) / rj;
                    if (a * a + b * b <= 1.0f) f[(size_t)i][(size_t)j] = 2;
                }
        };
        int shape = roll(0, 99);
        if (shape >= 85 && !(w >= 12 && d >= 8)) shape = 70;            // two ovals
        if (shape >= 55 && shape < 85 && !(w >= 7 && d >= 7)) shape = 0;  // a circle or an oval
        if (shape >= 41 && shape < 55 && !(w >= 11 && d >= 11)) shape = 25;
        if (shape >= 29 && shape < 41 && !(w >= 13 && d >= 8)) shape = 25;
        if (shape >= 17 && shape < 29 && !(w >= 11 && d >= 8)) shape = 10;
        if (shape >= 5 && shape < 17 && !(w >= 8 && d >= 8)) shape = 0;
        if (shape >= 5 && shape < 17) {   // L: a back corner gone
            const int cw = roll(3, w - 5), cd = roll(3, d - 5);
            if (roll(0, 1)) cut(0, d - cd, cw - 1, d - 1);
            else cut(w - cw, d - cd, w - 1, d - 1);
        } else if (shape >= 17 && shape < 29) {   // T: both back corners gone
            const int cw = roll(3, (w - 5) / 2), cd = roll(3, d - 5);
            cut(0, d - cd, cw - 1, d - 1);
            cut(w - cw, d - cd, w - 1, d - 1);
        } else if (shape >= 29 && shape < 41) {   // U: a courtyard out of the back
            const int nw = roll(3, w - 10), nd = roll(3, d - 5), i0 = (w - nw) / 2;
            cut(i0, d - nd, i0 + nw - 1, d - 1);
        } else if (shape >= 41 && shape < 55) {   // a cross: all four corners gone
            const int cw = roll(3, (w - 5) / 2), cd = roll(3, (d - 5) / 2);
            cut(0, 0, cw - 1, cd - 1);
            cut(w - cw, 0, w - 1, cd - 1);
            cut(0, d - cd, cw - 1, d - 1);
            cut(w - cw, d - cd, w - 1, d - 1);
        } else if (shape >= 55) {
            cut(0, 0, w - 1, d - 1);
            if (shape < 70) {   // a circle, as big as the box's shorter side, at the front middle
                const float r = (float)std::min(w, d) * 0.5f;
                oval((float)w * 0.5f, r, r, r);
            } else if (shape < 85) {
                oval((float)w * 0.5f, (float)d * 0.5f, (float)w * 0.5f, (float)d * 0.5f);
            } else {   // two ovals, one at the front, one off to a side behind it
                const float ri = (float)w * 0.32f, back = (float)roll(0, 1) ? (float)w - ri : ri;
                oval((float)w * 0.5f, (float)d * 0.35f, (float)w * 0.36f, (float)d * 0.35f);
                oval(back, (float)d * 0.62f, ri, (float)d * 0.38f);
            }
            for (int i = 0; i < w; ++i)
                for (int j = 0; j < d; ++j) f[(size_t)i][(size_t)j] = f[(size_t)i][(size_t)j] == 2 ? 1 : 0;
        }        auto in = [&](int i, int j) { return i >= 0 && j >= 0 && i < w && j < d && f[(size_t)i][(size_t)j]; };
        // Walls: the footprint's tiles beside the outside (corners too); the rest is inside
        std::vector<std::vector<char>> c((size_t)w, std::vector<char>((size_t)d, ' '));   // '#' outer wall, '|' inner wall, 'D', '.'
        for (int i = 0; i < w; ++i) {
            for (int j = 0; j < d; ++j) {
                if (!in(i, j)) continue;
                bool edge = false;
                for (int di = -1; di <= 1; ++di)
                    for (int dj = -1; dj <= 1; ++dj) edge = edge || !in(i + di, j + dj);
                c[(size_t)i][(size_t)j] = edge ? '#' : '.';
            }
        }
        std::set<Tile> keep;   // kept clear: inside every door, round the ladders
        // Doors out ('E'): the front one, the wall tile nearest the front middle with the outside before it and the inside behind,
        // then 1 to 3 more round the walls, more on the bigger ones
        auto outward = [&](int i, int j, int& oi, int& oj) {
            static const int N[4][2] = { { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } };
            for (const auto& n : N) {
                if (!in(i + n[0], j + n[1]) && i - n[0] >= 0 && i - n[0] < w && j - n[1] >= 0 && j - n[1] < d && c[(size_t)(i - n[0])][(size_t)(j - n[1])] == '.') {
                    oi = i - n[0];
                    oj = j - n[1];
                    return n[1] == -1 ? 2 : 1;   // 2: it faces the front
                }
            }
            return 0;
        };
        const int doorI = w / 2;
        std::vector<std::array<int, 4>> outerDoors;   // door i, j and the tile inside it
        {
            int best = INT32_MAX, bi = -1, bj = -1, ii = 0, ij = 0;
            for (int i = 0; i < w; ++i) {
                for (int j = 0; j < d; ++j) {
                    int oi = 0, oj = 0;
                    if (c[(size_t)i][(size_t)j] != '#' || outward(i, j, oi, oj) != 2) continue;
                    const int score = std::abs(i - doorI) * 4 + j;
                    if (score < best) best = score, bi = i, bj = j, ii = oi, ij = oj;
                }
            }
            if (bi >= 0) {
                c[(size_t)bi][(size_t)bj] = 'E';
                keep.insert({ ii, ij });
                outerDoors.push_back({ bi, bj, ii, ij });
            }
            std::vector<std::array<int, 4>> sides;
            for (int i = 0; i < w; ++i) {
                for (int j = 0; j < d; ++j) {
                    int oi = 0, oj = 0;
                    if (c[(size_t)i][(size_t)j] == '#' && outward(i, j, oi, oj) && !keep.count({ oi, oj })) sides.push_back({ i, j, oi, oj });
                }
            }
            for (size_t k = sides.size(); k > 1; --k) std::swap(sides[k - 1], sides[rng() % k]);
            int more = 1 + (w * d) / 120;
            for (const auto& s : sides) {
                if (more <= 0) break;
                bool near = false;   // not right beside another door
                for (int di = -2; di <= 2; ++di)
                    for (int dj = -2; dj <= 2; ++dj) {
                        const int ni = s[0] + di, nj = s[1] + dj;
                        near = near || (ni >= 0 && nj >= 0 && ni < w && nj < d && c[(size_t)ni][(size_t)nj] == 'E');
                    }
                if (near) continue;
                c[(size_t)s[0]][(size_t)s[1]] = 'E';
                keep.insert({ s[2], s[3] });
                outerDoors.push_back(s);
                --more;
            }
        }
        // Inner walls in the bigger ones: a line across, each stretch of it with a door
        auto innerLine = [&](bool alongJ, int at) {
            const int n = alongJ ? d : w;
            std::vector<int> run;
            auto close = [&]() {
                std::vector<int> ok;
                for (int k : run) {
                    const int i = alongJ ? at : k, j = alongJ ? k : at;
                    const int ai = alongJ ? i - 1 : i, aj = alongJ ? j : j - 1, bi = alongJ ? i + 1 : i, bj = alongJ ? j : j + 1;
                    if (c[(size_t)ai][(size_t)aj] == '.' && c[(size_t)bi][(size_t)bj] == '.' && !keep.count({ ai, aj }) && !keep.count({ bi, bj })) ok.push_back(k);
                }
                if (ok.empty()) {
                    run.clear();
                    return;
                }
                for (int k : run) c[(size_t)(alongJ ? at : k)][(size_t)(alongJ ? k : at)] = '|';
                const int k = ok[ok.size() / 2], i = alongJ ? at : k, j = alongJ ? k : at;
                c[(size_t)i][(size_t)j] = 'D';
                keep.insert({ alongJ ? i - 1 : i, alongJ ? j : j - 1 });
                keep.insert({ alongJ ? i + 1 : i, alongJ ? j : j + 1 });
                run.clear();
            };
            for (int k = 0; k < n; ++k) {
                const int i = alongJ ? at : k, j = alongJ ? k : at;
                if (c[(size_t)i][(size_t)j] == '.' && !keep.count({ i, j })) run.push_back(k);
                else close();
            }
            close();
        };
        if (w >= 9) innerLine(true, w / 3);
        if (w >= 15) innerLine(true, w * 2 / 3);
        if (d >= 9) innerLine(false, d / 2);
        if (d >= 16) innerLine(false, d * 4 / 5);
        // Storeys, and a ladder up through them: two tiles side by side, each with room round it
        const int s = roll(0, 99);
        int storeys = s < 35 ? 1 : s < 75 ? 2 : 3;
        Tile la{ -1, -1 }, lb{ -1, -1 };
        if (storeys > 1) {
            for (int j = d - 3; j >= 2 && la.first < 0; --j) {
                for (int i = 2; i + 1 < w - 2 && la.first < 0; ++i) {
                    bool ok = true;
                    for (const Tile& t : { Tile{ i, j }, Tile{ i + 1, j } }) {
                        for (const Tile& n : { t, Tile{ t.first + 1, t.second }, Tile{ t.first - 1, t.second }, Tile{ t.first, t.second + 1 }, Tile{ t.first, t.second - 1 } })
                            ok = ok && c[(size_t)n.first][(size_t)n.second] == '.' && !keep.count(n);
                    }
                    if (!ok) continue;
                    la = { i, j };
                    lb = { i + 1, j };
                    for (const Tile& t : { la, lb }) {
                        keep.insert(t);
                        keep.insert({ t.first + 1, t.second });
                        keep.insert({ t.first - 1, t.second });
                        keep.insert({ t.first, t.second + 1 });
                        keep.insert({ t.first, t.second - 1 });
                    }
                }
            }
            if (la.first < 0) storeys = 1;
        }
        storeysMost = std::max(storeysMost, storeys);
        for (int i = 0; i < w; ++i) {
            for (int j = 0; j < d; ++j) {
                const char ch = c[(size_t)i][(size_t)j];
                if (ch == ' ') continue;
                const Tile t = map(i, j);
                put(PropKind::Foundation, t.first, t.second);
                if (ch == '#' || ch == '|') put(PropKind::WoodWall, t.first, t.second);
                if (ch == 'D' || ch == 'E') {
                    put(PropKind::WoodDoor, t.first, t.second);
                    ++out.doors;
                }
                for (int level = 1; level < storeys; ++level) {
                    const Tile hole = (level - 1) % 2 == 0 ? la : lb;
                    if (!(i == hole.first && j == hole.second)) put(PropKind::UpperFloor, t.first, t.second, level - 1);
                    if (ch == '#' || ch == 'E') put(PropKind::WoodWall, t.first, t.second, level);
                }
                put(PropKind::UpperFloor, t.first, t.second, storeys - 1);   // the roof: a floor over the top storey, whole
            }
        }
        for (int level = 0; level + 1 < storeys; ++level) {
            const Tile t = map(level % 2 == 0 ? la.first : lb.first, la.second);
            put(PropKind::Ladder, t.first, t.second, level);
        }
        // Light: a Wall Torch in every room (one more for each 40 tiles of it), on the ground floor each part the inner walls make,
        // upstairs the whole floor; hung on a wall tile, facing into the room
        if (torch != PropKind::Barrel) {
            for (int level = 0; level < storeys; ++level) {
                std::vector<std::vector<int>> room((size_t)w, std::vector<int>((size_t)d, -1));
                auto floorAt = [&](int i, int j) {
                    if (i < 0 || j < 0 || i >= w || j >= d) return false;
                    const char ch = c[(size_t)i][(size_t)j];
                    return level == 0 ? ch == '.' : (ch == '.' || ch == '|' || ch == 'D');
                };
                auto wallAt = [&](int i, int j) {
                    if (i < 0 || j < 0 || i >= w || j >= d) return false;
                    const char ch = c[(size_t)i][(size_t)j];
                    return ch == '#' || (level == 0 && ch == '|');
                };
                int rooms = 0;
                for (int i0 = 0; i0 < w; ++i0) {
                    for (int j0 = 0; j0 < d; ++j0) {
                        if (!floorAt(i0, j0) || room[(size_t)i0][(size_t)j0] >= 0) continue;
                        // This room's tiles
                        std::vector<Tile> tiles{ { i0, j0 } };
                        room[(size_t)i0][(size_t)j0] = rooms;
                        for (size_t k = 0; k < tiles.size(); ++k) {
                            const auto [i, j] = tiles[k];
                            for (const Tile& n : { Tile{ i + 1, j }, Tile{ i - 1, j }, Tile{ i, j + 1 }, Tile{ i, j - 1 } }) {
                                if (!floorAt(n.first, n.second) || room[(size_t)n.first][(size_t)n.second] >= 0) continue;
                                room[(size_t)n.first][(size_t)n.second] = rooms;
                                tiles.push_back(n);
                            }
                        }
                        ++rooms;
                        std::vector<std::pair<Tile, Tile>> hangs;   // wall tile, the room tile it lights
                        for (const auto& [i, j] : tiles) {
                            for (const Tile& n : { Tile{ i + 1, j }, Tile{ i - 1, j }, Tile{ i, j + 1 }, Tile{ i, j - 1 } })
                                if (wallAt(n.first, n.second)) hangs.push_back({ n, { i, j } });
                        }
                        for (size_t k = hangs.size(); k > 1; --k) std::swap(hangs[k - 1], hangs[rng() % k]);
                        const int want = 1 + (int)tiles.size() / 40;
                        std::vector<Tile> used;
                        for (const auto& [wallT, inT] : hangs) {
                            if ((int)used.size() >= want) break;
                            bool close = false;
                            for (const Tile& u : used) close = close || std::abs(u.first - wallT.first) + std::abs(u.second - wallT.second) < 5;
                            if (close) continue;
                            const Tile a = map(wallT.first, wallT.second), b = map(inT.first, inT.second);
                            int side = 0;
                            for (int s = 0; s < 4; ++s)
                                if (a.first + SIDE_DX[s] == b.first && a.second + SIDE_DZ[s] == b.second) side = s;
                            PlanPiece p = piece(torch, a.first, a.second, level);
                            p.yaw = (float)side * 1.5707963f;
                            torches.push_back(p);
                            used.push_back(wallT);
                        }
                    }
                }
            }
        }
        // A Wall Torch outside each door out, on the wall beside it
        if (torch != PropKind::Barrel) {
            for (const auto& dr : outerDoors) {
                const int oi = dr[0] - (dr[2] - dr[0]), oj = dr[1] - (dr[3] - dr[1]);   // the tile outside it
                const int pi = dr[3] - dr[1], pj = -(dr[2] - dr[0]);                     // along the wall
                for (int s = -1; s <= 1; s += 2) {
                    const int wi = dr[0] + pi * s, wj = dr[1] + pj * s;
                    if (wi < 0 || wj < 0 || wi >= w || wj >= d || c[(size_t)wi][(size_t)wj] != '#' || in(wi + (oi - dr[0]), wj + (oj - dr[1]))) continue;
                    const Tile a = map(wi, wj), b = map(wi + (oi - dr[0]), wj + (oj - dr[1]));
                    int side = 0;
                    for (int k = 0; k < 4; ++k)
                        if (a.first + SIDE_DX[k] == b.first && a.second + SIDE_DZ[k] == b.second) side = k;
                    PlanPiece p = piece(torch, a.first, a.second, 0);
                    p.yaw = (float)side * 1.5707963f;
                    torches.push_back(p);
                    break;
                }
            }
        }
        // What is in it: things along the walls, the middle kept clear to walk
        const int kind = roll(0, KINDS - 1);
        for (int level = 0; level < storeys; ++level) {
            std::vector<Tile> ring, middle;
            for (int i = 1; i + 1 < w; ++i) {
                for (int j = 1; j + 1 < d; ++j) {
                    const char ch = c[(size_t)i][(size_t)j];
                    const bool floor = level == 0 ? ch == '.' : (ch == '.' || ch == '|' || ch == 'D');
                    if (!floor || keep.count({ i, j })) continue;
                    bool byWall = false;
                    for (const Tile& n : { Tile{ i + 1, j }, Tile{ i - 1, j }, Tile{ i, j + 1 }, Tile{ i, j - 1 } }) {
                        const char nc = c[(size_t)n.first][(size_t)n.second];
                        byWall = byWall || nc == '#' || nc == 'E' || (level == 0 && nc == '|');
                    }
                    (byWall ? ring : middle).push_back({ i, j });
                }
            }
            for (size_t i = ring.size(); i > 1; --i) std::swap(ring[i - 1], ring[rng() % i]);
            size_t next = 0;
            std::vector<PropKind> seatKinds;
            std::vector<Tile> seats, tables;   // in the town's tiles: seats turn to face a table (or the way in) once all are down
            auto add = [&](PropKind k, int n) {
                for (int i = 0; i < n && next < ring.size(); ++i, ++next) {
                    const Tile t = map(ring[next].first, ring[next].second);
                    if (k == PropKind::Chair || k == PropKind::Bench) {
                        seats.push_back(t);
                        seatKinds.push_back(k);
                        continue;
                    }
                    put(k, t.first, t.second, level);
                    if (k == PropKind::Barrel) ++out.storeSpots;
                    if (k == PropKind::Table || k == PropKind::RoundTable || k == PropKind::EndTable) tables.push_back(t);
                }
            };
            // Each seat faces the nearest table on its floor; with none, the nearest door out (upstairs, the ladder)
            auto turnSeats = [&]() {
                std::vector<Tile> ways;
                for (const auto& dr : outerDoors) ways.push_back(map(dr[0], dr[1]));
                if (level > 0 && la.first >= 0) ways.push_back(map(la.first, la.second));
                for (size_t si = 0; si < seats.size(); ++si) {
                    const Tile s = seats[si];
                    const std::vector<Tile>& to = !tables.empty() ? tables : ways;
                    float best = 1e9f, yaw = 0.0f;
                    for (const Tile& t : to) {
                        const float dx = (float)(t.first - s.first), dz = (float)(t.second - s.second), dd = dx * dx + dz * dz;
                        if (dd < best && dd > 0.0f) best = dd, yaw = std::atan2(dx, dz);
                    }
                    PlanPiece p = piece(seatKinds[si], s.first, s.second, level);
                    p.yaw = yaw;   // a chair faces +z at yaw 0 (its back is at -z), turned toward (sin yaw, cos yaw)
                    torches.push_back(p);
                }
            };
            const int n = (int)ring.size();
            if (level > 0) {
                if (kind == BARRACKS) add(PropKind::Bed, std::max(1, n / 4));
                add(PropKind::Barrel, kind == VAULT || kind == DECOY ? n : n / 3);
                continue;
            }
            switch (kind) {
            case STORE: add(PropKind::Barrel, n * 6 / 10); break;
            case VAULT:
                add(PropKind::LockedChest, 1 + n / 20);
                add(PropKind::Barrel, n);
                for (size_t m = 0; m < middle.size(); m += 7) {
                    const Tile t = map(middle[m].first, middle[m].second);
                    put(trap, t.first, t.second, 0);
                }
                break;
            case ARMORY: add(PropKind::WeaponRack, 1 + n / 8); add(PropKind::ArmorStand, 1 + n / 12); add(PropKind::Barrel, n / 5); break;
            case BARRACKS: add(PropKind::Bed, std::max(1, n / 3)); add(PropKind::EndTable, 1 + n / 10); add(PropKind::Barrel, 1 + n / 10); break;
            case WORKSHOP: add(PropKind::Forge, 1); add(bombMachine, 1); add(PropKind::Stove, 1); add(PropKind::Barrel, n / 4); break;
            case HALL:
                if (!middle.empty()) {   // a table in the middle, the one nearest the room's middle
                    float cx = 0.0f, cz = 0.0f;
                    for (const Tile& m : middle) cx += (float)m.first / (float)middle.size(), cz += (float)m.second / (float)middle.size();
                    Tile mid = middle[0];
                    for (const Tile& m : middle)
                        if (std::hypot(m.first - cx, m.second - cz) < std::hypot(mid.first - cx, mid.second - cz)) mid = m;
                    const Tile t = map(mid.first, mid.second);
                    put(PropKind::RoundTable, t.first, t.second, 0);
                    tables.push_back(t);
                }
                add(PropKind::StandingTorch, 2 + n / 10);
                add(PropKind::Bench, 1 + n / 10);
                add(PropKind::Chair, 2 + n / 8);
                add(PropKind::Barrel, 1);
                break;
            case PANTRY: add(PropKind::WoodStockpile, 1 + n / 16); add(PropKind::StoneStockpile, 1 + n / 16); add(PropKind::Barrel, n / 4); break;
            default: break;   // a decoy: nothing on the ground floor
            }
            turnSeats();
        }
    };
    // The land: boulders and trees scattered over it (not thick: one tile in about 100, and some clumps), round clearings in them, roads winding from clearing to clearing (joined like a tree, from the
    // way in at the south edge), and the buildings put wherever one fits beside a road, facing it
    constexpr int S = 240, MARGIN = 1;
    std::vector<uint8_t> land((size_t)S * S, 0);   // 0 open, 1 a boulder or tree, 2 road, 3 a building or the alley round it
    auto cell = [&](int x, int z) -> uint8_t& { return land[(size_t)z * S + x]; };
    auto inLand = [&](int x, int z) { return x >= 0 && z >= 0 && x < S && z < S; };
    for (int k = 0; k < S * S / 100; ++k) cell(roll(0, S - 1), roll(0, S - 1)) = 1;
    for (int k = 0; k < 24; ++k) {   // clumps of them
        const int cx = roll(0, S - 1), cz = roll(0, S - 1), r = roll(2, 5);
        for (int z = cz - r; z <= cz + r; ++z)
            for (int x = cx - r; x <= cx + r; ++x)
                if (inLand(x, z) && (x - cx) * (x - cx) + (z - cz) * (z - cz) <= r * r && roll(0, 3) == 0) cell(x, z) = 1;
    }
    std::vector<std::pair<int, int>> nodes{ { S / 2, S - 4 } };   // the way in first
    std::vector<int> radius{ 10 };
    for (int k = 0; k < 16; ++k) {
        nodes.push_back({ roll(25, S - 26), roll(20, S - 40) });
        radius.push_back(roll(12, 26));
    }
    for (size_t n = 0; n < nodes.size(); ++n) {
        const auto [cx, cz] = nodes[n];
        const int r = radius[n];
        for (int z = cz - r; z <= cz + r; ++z)
            for (int x = cx - r; x <= cx + r; ++x)
                if (inLand(x, z) && (x - cx) * (x - cx) + (z - cz) * (z - cz) <= r * r) cell(x, z) = 0;
    }
    auto roadLine = [&](std::pair<int, int> a, std::pair<int, int> b) {
        const float dx = (float)(b.first - a.first), dz = (float)(b.second - a.second), len = std::max(1.0f, std::hypot(dx, dz));
        const float px = -dz / len, pz = dx / len, bend = (float)roll(-12, 12), waves = (float)roll(1, 2);
        for (float s = 0.0f; s <= 1.0f; s += 0.5f / len) {
            const float off = bend * std::sin(s * 3.14159265f * waves);
            const float x = (float)a.first + dx * s + px * off, z = (float)a.second + dz * s + pz * off;
            for (int oz = -1; oz <= 1; ++oz)
                for (int ox = -1; ox <= 1; ++ox) {
                    const int tx = (int)std::lround(x) + ox, tz = (int)std::lround(z) + oz;
                    if (inLand(tx, tz)) cell(tx, tz) = 2;
                }
        }
    };
    {   // the tree: each clearing joined to the nearest one already on it
        std::vector<char> on(nodes.size(), 0);
        on[0] = 1;
        for (size_t joined = 1; joined < nodes.size(); ++joined) {
            float best = 1e9f;
            size_t bi = 0, bj = 0;
            for (size_t i = 0; i < nodes.size(); ++i) {
                if (!on[i]) continue;
                for (size_t j = 0; j < nodes.size(); ++j) {
                    if (on[j]) continue;
                    const float d = std::hypot((float)(nodes[i].first - nodes[j].first), (float)(nodes[i].second - nodes[j].second));
                    if (d < best) best = d, bi = i, bj = j;
                }
            }
            on[bj] = 1;
            roadLine(nodes[bi], nodes[bj]);
        }
        roadLine(nodes[0], { S / 2, S - 1 });
    }
    // The buildings: a road tile by open ground, a side, a size; it goes there if its box is open and nothing built is in its alley
    std::vector<std::pair<int, int>> edges;
    for (int z = 0; z < S; ++z)
        for (int x = 0; x < S; ++x)
            if (cell(x, z) == 2) edges.push_back({ x, z });
    static const int DIRS[4][2] = { { 0, -1 }, { 0, 1 }, { 1, 0 }, { -1, 0 } };
    int placed = 0;
    for (int tries = 0; tries < 40000 && placed < 64 && !edges.empty(); ++tries) {
        const auto [rx, rz] = edges[rng() % edges.size()];
        const int* dir = DIRS[rng() % 4];
        if (!inLand(rx + dir[0], rz + dir[1]) || cell(rx + dir[0], rz + dir[1]) == 2) continue;   // not the road's edge that way
        const int big = tries < 20000 ? 20 : tries < 30000 ? 14 : 9;
        const int w = roll(5, big), d = roll(5, big);
        const int px = -dir[1], pz = dir[0];
        auto at = [=](int i, int j) { return Tile{ rx + dir[0] * (2 + j) + px * (i - w / 2), rz + dir[1] * (2 + j) + pz * (i - w / 2) }; };
        bool fits = true;
        for (int j = -MARGIN; j < d + MARGIN && fits; ++j) {
            for (int i = -MARGIN; i < w + MARGIN && fits; ++i) {
                const Tile t = at(i, j);
                const bool box = i >= 0 && j >= 0 && i < w && j < d;
                if (!inLand(t.first, t.second)) fits = false;
                else if (box) fits = cell(t.first, t.second) == 0;
                else fits = cell(t.first, t.second) != 3;
            }
        }
        if (!fits) continue;
        for (int j = -MARGIN; j < d + MARGIN; ++j) {
            for (int i = -MARGIN; i < w + MARGIN; ++i) {
                const Tile t = at(i, j);
                if (cell(t.first, t.second) != 2) cell(t.first, t.second) = 3;
            }
        }
        building(w, d, at);
        ++placed;
    }
    plan.name = "raid_city_" + std::to_string(placed);
    // Standing Torches along the roads: on open ground beside them, about 10 tiles apart
    std::vector<Tile> lamps;
    for (int z = 1; z + 1 < S; ++z) {
        for (int x = 1; x + 1 < S; ++x) {
            if (cell(x, z) != 0) continue;
            if (cell(x + 1, z) != 2 && cell(x - 1, z) != 2 && cell(x, z + 1) != 2 && cell(x, z - 1) != 2) continue;
            bool close = false;
            for (const Tile& l : lamps) close = close || std::abs(l.first - x) + std::abs(l.second - z) < 10;
            if (close) continue;
            lamps.push_back({ x, z });
            put(PropKind::StandingTorch, x, z, 0);
        }
    }
    for (int z = 0; z < S; ++z) {
        for (int x = 0; x < S; ++x) {
            if (cell(x, z) == 2) road.insert({ x, z });
            if (cell(x, z) == 1) (roll(0, 2) == 0 ? boulders : trees).push_back({ x, z });   // a third boulders, the rest trees
        }
    }    // Shift into the plan's tiles
    int mx = INT32_MAX, mz = INT32_MAX, Mx = INT32_MIN, Mz = INT32_MIN;
    auto grow = [&](int x, int z) {
        mx = std::min(mx, x);
        mz = std::min(mz, z);
        Mx = std::max(Mx, x);
        Mz = std::max(Mz, z);
    };
    for (const auto& [k, x, z, level] : pieces) grow(x, z);
    for (const Tile& t : road) grow(t.first, t.second);
    for (const Tile& t : boulders) grow(t.first, t.second);
    for (const Tile& t : trees) grow(t.first, t.second);
    plan.w = Mx - mx + 1;
    plan.d = Mz - mz + 1;
    plan.floors = storeysMost;
    out.floors = storeysMost;
    for (const auto& [k, x, z, level] : pieces) plan.pieces.push_back(piece(k, x - mx, z - mz, level));
    for (PlanPiece p : torches) {
        p.x -= (float)mx;
        p.z -= (float)mz;
        plan.pieces.push_back(p);
    }
    roads.clear();
    for (const Tile& t : road) roads.push_back({ t.first - mx, t.second - mz });
    for (Tile& t : boulders) t = { t.first - mx, t.second - mz };
    for (Tile& t : trees) t = { t.first - mx, t.second - mz };
    return out;
}
int buildPlanNow(World& w, Terrain& t, const BuildPlan& plan, int x, int z, int faction, BuildMaterial material) {
    int missed = 0;
    for (const PlanRect& r : planFoundationRects(plan)) {
        if (placeFoundation(w, t, x + r.x0, z + r.z0, x + r.x1, z + r.z1, faction, material) == NO_OBJECT) ++missed;
    }
    finishAllBlueprints(w, t);
    for (int stage = 1; stage < planStageCount(plan); ++stage) {
        std::vector<const PlanPiece*> hung;   // wall decorations: once the walls they hang on are finished
        for (const PlanPiece* pp : planStagePieces(plan, stage)) {
            const PlanPiece& p = *pp;
            const PropInfo& info = propInfo(p.kind);
            const int tx = x + (int)std::floor(p.x), tz = z + (int)std::floor(p.z);
            ObjectId placed = NO_OBJECT;
            if (info.foundation) continue;
            if (info.wallDecor) {
                hung.push_back(pp);
                continue;
            }
            const bool structure = info.wallRule || info.door || p.kind == PropKind::Ladder || p.kind == PropKind::UpperFloor;
            if (!structure && !info.trap) placed = placeBuiltProp(w, t, p.kind, (float)tx + 0.5f, (float)tz + 0.5f, p.yaw, faction, p.level);
            else if (info.trap) placed = placeCostedProp(w, t, p.kind, (float)tx + 0.5f, (float)tz + 0.5f, 0.0f, faction, p.level);
            else placed = placePiece(w, t, p.kind, tx, tz, faction, takesMaterial(p.kind) ? material : BuildMaterial::Wood, p.level, 0);
            if (placed == NO_OBJECT) ++missed;
            if (placed != NO_OBJECT && !w.has<Owner>(placed)) w.add(placed, Owner{ faction });
        }
        finishAllBlueprints(w, t);
        for (const PlanPiece* pp : hung) {
            const ObjectId placed = placeBuiltProp(w, t, pp->kind, (float)x + std::floor(pp->x) + 0.5f, (float)z + std::floor(pp->z) + 0.5f, pp->yaw, faction, pp->level);
            if (placed == NO_OBJECT) ++missed;
            else if (!w.has<Owner>(placed)) w.add(placed, Owner{ faction });
        }
    }
    return missed;
}