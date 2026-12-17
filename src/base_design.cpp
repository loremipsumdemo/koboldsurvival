#include "base_design.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <queue>
#include "bombs.h"
#include "building.h"
#include "components.h"
#include "recipes.h"
#include "trap.h"

const std::vector<DefenseStrategy>& defenseStrategies() {
    // name, rings, doors, loot floors, loot from, material, traps, harden, doors first, trap breaches
    static const std::vector<DefenseStrategy> all = {
        { "hall", 0, 4, 1, 0, BuildMaterial::Wood, false, false, true, false },
        { "keep", 0, 1, 1, 0, BuildMaterial::Wood, true, false, true, false },
        { "vault", 1, 1, 1, 0, BuildMaterial::Wood, true, false, true, false },
        { "vault2", 2, 1, 3, 1, BuildMaterial::Wood, true, false, true, false },
        { "tower", 0, 1, 2, 1, BuildMaterial::Wood, true, false, true, false },
        { "tower_ring", 1, 1, 2, 1, BuildMaterial::Wood, true, false, true, false },
        { "deep_vault", 2, 1, 1, 0, BuildMaterial::Wood, true, false, true, false },   // two rings, one floor (only wood is given)
        { "vault_adapts", 1, 1, 1, 0, BuildMaterial::Wood, true, true, true, true },
        { "deep_tower", 2, 1, 2, 1, BuildMaterial::Wood, true, false, true, false },   // two rings round a two-floor loot tower
        { "walls_first", 1, 1, 1, 0, BuildMaterial::Wood, true, false, false, true },  // a vault that shuts its walls before its door
    };
    return all;
}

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

BaseDesign designRaidBase(const DefenseStrategy& s, int stores, int stockpiles) {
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
bool keptPiece(PropKind k) {
    const PropInfo& info = propInfo(k);
    return info.foundation || info.onFoundation || info.trap;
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
ObjectId standing(World& w, const PlanPiece& p, int x, int z) {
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
            if (const ObjectId there = standing(w, p, kb.x, kb.z); there != NO_OBJECT) {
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
                const ObjectId there = standing(w, p, kb.x, kb.z);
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
            const ObjectId there = standing(w, pieces[i], kb.x, kb.z);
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
            else placed = placePiece(w, t, p.kind, tx, tz, kb.faction, takesMaterial(p.kind) ? kb.material[i] : BuildMaterial::Wood, p.level, 0);
            if (placed != NO_OBJECT) {
                ++kb.tries[i];   // laid: if it is gone again before it stands, this counts toward giving it up
                ++laid;
                ++kb.relaid;
            }
        }
    }
}