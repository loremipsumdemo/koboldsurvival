#include "base_design.h"
#include <algorithm>
#include <cmath>
#include <queue>
#include "bombs.h"
#include "trap.h"

const char* baseKindName(BaseKind kind) {
    switch (kind) {
    case BaseKind::Vault: return "vault";
    case BaseKind::Keep: return "keep";
    case BaseKind::Hall: return "hall";
    }
    return "?";
}

namespace {
PlanPiece piece(PropKind kind, int x, int z) {
    PlanPiece p;
    p.kind = kind;
    p.x = (float)x + 0.5f;
    p.z = (float)z + 0.5f;
    return p;
}

int bombsFor(double health) { return std::max(1, (int)std::ceil(health / BOMB_DAMAGE - 1e-9)); }
}

BaseDesign designRaidBase(BaseKind kind, int stores, BuildMaterial material) {
    BaseDesign out;
    out.rings = kind == BaseKind::Vault ? 2 : 0;
    // The core's floor: an aisle of one tile round the barrels, the barrels in a block as near square as fits them
    const int cols = std::max(2, (int)std::ceil(std::sqrt((double)std::max(1, stores) * 1.4)));
    const int rows = std::max(2, (stores + cols - 1) / cols);
    const int coreW = cols + 2, coreD = rows + 2;             // inside the core's walls
    const int step = BASE_CORRIDOR + 1;                       // from one wall to the next
    const int margin = out.rings * step;                      // from the outer wall to the core's wall
    const int W = coreW + 2 + 2 * margin, D = coreD + 2 + 2 * margin;
    BuildPlan& plan = out.plan;
    plan.name = std::string("raid_") + baseKindName(kind);
    plan.w = W;
    plan.d = D;
    plan.floors = 1;
    for (int z = 0; z < D; ++z) {
        for (int x = 0; x < W; ++x) plan.pieces.push_back(piece(PropKind::Foundation, x, z));
    }
    // The walls, the core's (ring 0) first, then each ring out; the door of each on the side opposite the one inside it
    const int mid = D / 2;
    for (int r = 0; r <= out.rings; ++r) {
        const int x0 = margin - r * step, z0 = margin - r * step;
        const int x1 = W - 1 - x0, z1 = D - 1 - z0;
        const bool east = (r % 2) == 0;   // the core's door east, the next ring's west, then east again
        std::vector<std::pair<int, int>> doors;
        if (kind == BaseKind::Vault || kind == BaseKind::Keep) doors.push_back({ east ? x1 : x0, mid });
        if (kind == BaseKind::Keep) doors.push_back({ x0, mid });
        if (kind == BaseKind::Hall) doors = { { x1, mid }, { x0, mid }, { (x0 + x1) / 2, z0 }, { (x0 + x1) / 2, z1 } };
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                if (x != x0 && x != x1 && z != z0 && z != z1) continue;
                const bool door = std::find(doors.begin(), doors.end(), std::pair<int, int>{ x, z }) != doors.end();
                plan.pieces.push_back(piece(door ? PropKind::WoodDoor : PropKind::WoodWall, x, z));
            }
        }
        // A Trap on the tile just inside each door
        for (const auto& [dx, dz] : doors) {
            const int tx = dx == x1 ? dx - 1 : dx == x0 ? dx + 1 : dx;
            const int tz = dz == z1 ? dz - 1 : dz == z0 ? dz + 1 : dz;
            plan.pieces.push_back(piece(trapKind(), tx, tz));
            ++out.traps;
        }
        out.doors += (int)doors.size();
    }
    // The barrels in the core, inside its aisle; none where a Trap is
    const int cx0 = margin + 2, cz0 = margin + 2;
    for (int i = 0; i < stores; ++i) {
        const int x = cx0 + i % cols, z = cz0 + i / cols;
        plan.pieces.push_back(piece(PropKind::Barrel, x, z));
        ++out.storeSpots;
    }
    out.bombsToCore = planBombsToCore(plan, material);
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
        else if (p.kind == PropKind::Barrel) core[(size_t)(x + z * W)] = true;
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
