#include "diplomats.h"
#include "building.h"
#include "siege.h"
#include "gates.h"
#include "npc_builders.h"
#include "profile.h"
#include "prop_index.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <set>
#include <unordered_set>
#include "airship.h"
#include "stuck.h"
#include "encumbrance.h"
#include "experience.h"
#include "factions.h"
#include "hostility.h"
#include "inventory.h"
#include "items.h"
#include "calendar.h"
#include "recipes.h"
#include "squads.h"
#include "systems_internal.h"
#include "world_labels.h"
#include "building_internal.h"

using namespace systems_detail;

// Helpers shared with building_climb.cpp are declared in building_internal.h
namespace building_detail {
int keyX(long long k) { return (int)(k % 1000003LL); }
int keyZ(long long k) { return (int)(k / 1000003LL); }

const PropInfo* infoOf(World& w, ObjectId e) {
    const Prop* p = w.get<Prop>(e);
    return p ? &propInfo(p->kind) : nullptr;
}

// 1 at Carpentry 1, up to 2 at the top level
double carpentryPace(World& w, ObjectId u) {
    return 2.0 / workHoursFor(levelOf(statsOf(w, u), StatId::Carpentry));
}

// The floor a builder works a piece from: an upper floor is built from the floor under it
int workStorey(World& w, ObjectId prop) {
    const PropInfo* info = infoOf(w, prop);
    const int level = storeyOf(w, prop);
    return info && info->upperFloor ? std::max(0, level - 1) : level;
}

// How far u is from the piece's tile, or very far if it is on another floor than the piece is worked from
float gapTo(World& w, ObjectId u, ObjectId prop) {
    const Transform* ut = w.get<Transform>(u);
    const Transform* pt = w.get<Transform>(prop);
    if (!ut || !pt) return 1e9f;
    // From its own floor, or the one above or below it: building reaches a floor either way, so a builder need not stand on the
    // stairs or the floor beside a piece to finish it
    const int su = storeyOf(w, u);
    const PropInfo* info = infoOf(w, prop);
    if (std::abs(su - workStorey(w, prop)) > 1 && !(info && info->upperFloor && su == storeyOf(w, prop))) return 1e9f;
    if (const Foundation* f = w.get<Foundation>(prop)) {
        const float cx = std::clamp(ut->x, (float)f->x0, (float)(f->x0 + f->w));
        const float cz = std::clamp(ut->z, (float)f->z0, (float)(f->z0 + f->h));
        return std::hypot(ut->x - cx, ut->z - cz);
    }
    return std::max(0.0f, std::hypot(ut->x - pt->x, ut->z - pt->z) - 0.5f);
}

// Where to walk to reach the piece
Vec2 approachOf(World& w, ObjectId u, ObjectId prop) {
    const Transform* ut = w.get<Transform>(u);
    const Transform* pt = w.get<Transform>(prop);
    if (const Foundation* f = w.get<Foundation>(prop); f && ut) {
        return Vec2{ std::clamp(ut->x, (float)f->x0 + 0.5f, (float)(f->x0 + f->w) - 0.5f),
                     std::clamp(ut->z, (float)f->z0 + 0.5f, (float)(f->z0 + f->h) - 0.5f) };
    }
    return pt ? Vec2{ pt->x, pt->z } : Vec2{ 0.0f, 0.0f };
}

// Where to walk to build the piece: not up to it, but to BUILD_STAND_OFF short of how far it can be reached from, in line with it, so a
// builder never stands on what it builds or on the stairs by it. Where it already is when it is near enough.
Vec2 standOffOf(World& w, ObjectId u, ObjectId prop) {
    const Transform* ut = w.get<Transform>(u);
    const Vec2 at = approachOf(w, u, prop);
    if (!ut) return at;
    const float dx = ut->x - at.x, dz = ut->z - at.z;
    const float d = std::hypot(dx, dz);
    const float stay = BLUEPRINT_REACH - BUILD_STAND_OFF;
    if (d <= stay) return Vec2{ ut->x, ut->z };
    return Vec2{ at.x + dx / d * stay, at.z + dz / d * stay };
}

bool walking(World& w, ObjectId u) {
    if (w.has<Route>(u) || w.has<Climbing>(u)) return true;
    const SoloMove* so = w.get<SoloMove>(u);
    return so && so->next < so->waypoints.size();
}

ObjectId mapGet(const std::unordered_map<long long, ObjectId>& m, long long key) {
    const auto it = m.find(key);
    return it == m.end() ? NO_OBJECT : it->second;
}

bool isWallOrDoor(World& w, ObjectId p) {
    const PropInfo* info = p != NO_OBJECT ? infoOf(w, p) : nullptr;
    return info && (info->wallRule || info->door);
}

// A finished floor of owner's on this tile and level: the foundation for level 0, else an upper floor or a stairs' top
bool mapFloorSurface(World& w, const BuildingMap& m, int x, int z, int level, int owner) {
    ObjectId f = level <= 0 ? mapGet(m.foundation, tileKey(x, z)) : mapGet(m.floor, levelKey(x, z, level));
    if (f == NO_OBJECT && level > 0) f = mapGet(m.stairTop, levelKey(x, z, level));
    if (f == NO_OBJECT && level == 1) f = mapGet(m.perimTop, levelKey(x, z, 1));
    return f != NO_OBJECT && !w.has<Blueprint>(f) && (owner < 0 || ownerOf(w, f) == owner);
}

// Whether a unit on this floor can stand on this tile: a finished floor with no finished wall or stairs' step on it
bool floorWalkable(World& w, const BuildingMap& m, int x, int z, int level) {
    if (!mapFloorSurface(w, m, x, z, level, -1)) return false;
    const ObjectId p = mapGet(m.piece, levelKey(x, z, level));
    if (p == NO_OBJECT || w.has<Blueprint>(p)) return true;
    const PropInfo* info = infoOf(w, p);
    return !(info && (info->wallRule || info->stairs));
}

bool anyFloorOn(World& w, const BuildingMap& m, const std::vector<long long>& tiles, int level, int owner) {
    for (long long k : tiles) {
        if (mapFloorSurface(w, m, keyX(k), keyZ(k), level, owner)) return true;
    }
    return false;
}

bool isStairs(World& w, ObjectId e) {
    const PropInfo* info = infoOf(w, e);
    return info && info->stairs;
}

// Stairs' tiles from the foot up (the middle one where the prop stands), and the tile past the top
void stairsTiles(World& w, ObjectId e, int xs[4], int zs[4]) {
    const Transform* tr = w.get<Transform>(e);
    const Prop* p = w.get<Prop>(e);
    const int d = p ? dirOfYaw(p->yaw) : 0;
    const int mx = tr ? tileOf(tr->x) : 0, mz = tr ? tileOf(tr->z) : 0;
    for (int i = 0; i < 4; ++i) {
        xs[i] = mx + (i - 1) * STAIRS_DX[d];
        zs[i] = mz + (i - 1) * STAIRS_DZ[d];
    }
}

// Whether a unit can stand on this tile of this floor, to step onto stairs from: on the ground, a foundation tile with
// no finished wall or stairs' step; up a floor, a floor it can walk
bool stairsFootOpen(World& w, const BuildingMap& m, int x, int z, int level, bool ground) {
    if (level > 0) return floorWalkable(w, m, x, z, level);
    if (!ground && mapGet(m.foundation, tileKey(x, z)) == NO_OBJECT) return false;
    const ObjectId p = mapGet(m.piece, levelKey(x, z, 0));
    const PropInfo* info = p != NO_OBJECT && !w.has<Blueprint>(p) ? infoOf(w, p) : nullptr;
    return !(info && (info->wallRule || info->stairs));
}

// Where units get on and off stairs on the floor they stand on: the middles of the open floor tiles beside their bottom
// step (in front of it first, then its sides)
std::vector<Vec2> stairsLandings(World& w, const BuildingMap& m, ObjectId e) {
    int xs[4], zs[4];
    stairsTiles(w, e, xs, zs);
    const int d = dirOfYaw(w.get<Prop>(e) ? w.get<Prop>(e)->yaw : 0.0f), lv = storeyOf(w, e);
    const int dx = STAIRS_DX[d], dz = STAIRS_DZ[d];
    const int side[3][2] = { { -dx, -dz }, { dz, -dx }, { -dz, dx } };
    const PropInfo* sinfo = infoOf(w, e);
    const bool onGround = sinfo && sinfo->slope;
    std::vector<Vec2> out;
    for (const auto& s : side) {
        const int x = xs[0] + s[0], z = zs[0] + s[1];
        if (stairsFootOpen(w, m, x, z, lv, onGround)) out.push_back(Vec2{ x + 0.5f, z + 0.5f });
    }
    return out;
}

// The landing nearest to a spot, or the tile in front of the bottom step if none is open
Vec2 nearestLanding(World& w, const BuildingMap& m, ObjectId e, Vec2 near) {
    const std::vector<Vec2> spots = stairsLandings(w, m, e);
    if (spots.empty()) {
        int xs[4], zs[4];
        stairsTiles(w, e, xs, zs);
        return Vec2{ 2.0f * xs[0] - xs[1] + 0.5f, 2.0f * zs[0] - zs[1] + 0.5f };
    }
    Vec2 best = spots.front();
    for (const Vec2& s : spots) {
        if (std::hypot(s.x - near.x, s.z - near.z) < std::hypot(best.x - near.x, best.z - near.z)) best = s;
    }
    return best;
}

// Where a unit coming up a ladder steps off: the nearest floor tile beside it on the floor above. Stairs: their top
// step, which is a tile of the floor above; they can't be used with no open tile beside their bottom step.
bool ladderTop(World& w, const BuildingMap& m, ObjectId ladder, Vec2& out) {
    const Transform* lt = w.get<Transform>(ladder);
    if (!lt) return false;
    if (isStairs(w, ladder)) {
        int xs[4], zs[4];
        stairsTiles(w, ladder, xs, zs);
        if (stairsLandings(w, m, ladder).empty()) return false;
        out = Vec2{ xs[2] + 0.5f, zs[2] + 0.5f };
        return true;
    }
    const int x = tileOf(lt->x), z = tileOf(lt->z), up = storeyOf(w, ladder) + 1;
    float best = -1.0f;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            if ((dx == 0 && dz == 0) || !floorWalkable(w, m, x + dx, z + dz, up)) continue;
            const float d = (float)(dx * dx + dz * dz);
            if (best < 0.0f || d < best) {
                best = d;
                out = Vec2{ x + dx + 0.5f, z + dz + 0.5f };
            }
        }
    }
    return best >= 0.0f;
}

// A walk on one upper floor, tile to tile: empty if the goal can't be reached
std::vector<Vec2> floorPath(World& w, const BuildingMap& m, int level, Vec2 from, Vec2 to) {
    PROFILE_SCOPE("path: floor");
    const int sx = tileOf(from.x), sz = tileOf(from.z), gx = tileOf(to.x), gz = tileOf(to.z);
    if (!floorWalkable(w, m, gx, gz, level)) return {};
    if (sx == gx && sz == gz) return { to };
    std::unordered_map<long long, long long> parent;
    std::deque<long long> open;
    const long long start = tileKey(sx, sz), goal = tileKey(gx, gz);
    parent[start] = start;
    open.push_back(start);
    bool found = false;
    while (!open.empty() && parent.size() < 8192) {
        const long long k = open.front();
        open.pop_front();
        if (k == goal) {
            found = true;
            break;
        }
        const int x = keyX(k), z = keyZ(k);
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dz == 0) continue;
                const int nx = x + dx, nz = z + dz;
                if (!floorWalkable(w, m, nx, nz, level)) continue;
                if (dx != 0 && dz != 0 && (!floorWalkable(w, m, x + dx, z, level) || !floorWalkable(w, m, x, z + dz, level))) continue;
                const long long nk = tileKey(nx, nz);
                if (parent.count(nk)) continue;
                parent[nk] = k;
                open.push_back(nk);
            }
        }
    }
    if (!found) return {};
    std::vector<Vec2> tiles;
    for (long long k = goal; k != start; k = parent[k]) tiles.push_back(Vec2{ keyX(k) + 0.5f, keyZ(k) + 0.5f });
    std::reverse(tiles.begin(), tiles.end());
    // Keep only the turns, and end on the goal itself
    std::vector<Vec2> out;
    for (size_t i = 0; i < tiles.size(); ++i) {
        if (i + 1 < tiles.size() && i > 0) {
            const Vec2 a = tiles[i - 1], b = tiles[i], c = tiles[i + 1];
            if (std::fabs((b.x - a.x) - (c.x - b.x)) < 1e-3f && std::fabs((b.z - a.z) - (c.z - b.z)) < 1e-3f) continue;
        }
        out.push_back(tiles[i]);
    }
    if (!out.empty()) out.back() = to;
    return out;
}

// Which part of a floor a tile is in: tiles that can be walked between share a number
std::unordered_map<long long, int> floorParts(World& w, const BuildingMap& m, int level) {
    std::unordered_map<long long, int> part;
    int next = 1;
    std::vector<long long> seeds;
    for (const auto& [lk, e] : m.floor) seeds.push_back(lk);
    for (const auto& [lk, e] : m.stairTop) seeds.push_back(lk);
    for (const auto& [lk, e] : m.perimTop) seeds.push_back(lk);
    for (const long long lk : seeds) {
        if ((int)(lk % 16) != level) continue;
        const long long tk = lk / 16;
        if (part.count(tk) || !floorWalkable(w, m, keyX(tk), keyZ(tk), level)) continue;
        std::deque<long long> open{ tk };
        part[tk] = next;
        while (!open.empty()) {
            const long long k = open.front();
            open.pop_front();
            const int x = keyX(k), z = keyZ(k);
            const int dxs[4] = { 1, -1, 0, 0 }, dzs[4] = { 0, 0, 1, -1 };
            for (int i = 0; i < 4; ++i) {
                const long long nk = tileKey(x + dxs[i], z + dzs[i]);
                if (part.count(nk) || !floorWalkable(w, m, x + dxs[i], z + dzs[i], level)) continue;
                part[nk] = next;
                open.push_back(nk);
            }
        }
        ++next;
    }
    return part;
}

bool planRouteTo(World& w, const Terrain& t, ObjectId u, Vec2 goal, int goalStorey, Route& out);

// The ways between floors, kept until the buildings change (a piece added, removed or moved between floors, a blueprint finished or
// placed): every finished Ladder, Stairs and Slope, with each spot it is got onto from below (an open tile beside stairs' or a Slope's
// bottom step, a ladder's own tile) and where it comes out above. A Slope stands on open ground and comes out on the walkway of a
// Perimeter Wall or Gate (BuildingMap::perimTop), so it joins the ground to the walkways as stairs join floors. Also the parts of each
// upper floor (the walkways are floor 1), made the first time a floor is asked about. Path planning asks for these on every walk between
// floors, which used to work the buildings and the parts of the floors out again each time.
RouteLinks& routeLinks(World& w) {
    static thread_local RouteLinks c;
    const BuildingStamp now = buildingStamp(w);
    const std::uint64_t bps = w.revision<Blueprint>();
    if (c.filled && c.world == &w && c.stamp == now && c.blueprints == bps) return c;
    c = RouteLinks{};
    c.world = &w;
    c.stamp = now;
    c.blueprints = bps;
    c.filled = true;
    const BuildingMap& m = cachedBuildingMap(w);
    for (ObjectId e : propsWhere(w, [](PropKind k) { return propInfo(k).ladder; })) {
        const PropInfo& info = propInfo(w.get<Prop>(e)->kind);
        if (!info.ladder || w.has<Blueprint>(e)) continue;
        Vec2 top{ 0.0f, 0.0f };
        const bool topOpen = ladderTop(w, m, e, top);
        const std::vector<Vec2> feet = info.stairs ? stairsLandings(w, m, e) : std::vector<Vec2>{ climbFoot(w, e) };
        for (const Vec2& foot : feet) c.links.push_back(ClimbLink{ e, storeyOf(w, e), foot, topOpen, top, info.stairs });
    }
    return c;
}

const std::unordered_map<long long, int>& cachedFloorParts(World& w, int level) {
    RouteLinks& c = routeLinks(w);
    auto it = c.parts.find(level);
    if (it == c.parts.end()) it = c.parts.emplace(level, floorParts(w, cachedBuildingMap(w), level)).first;
    return it->second;
}

// The edges of each part of a floor (DropEdge), worked out for the whole floor the first time one is asked for, in a fixed order: the first
// a few times DROP_SPOTS_PER_PART of them each the furthest from those before it, so the first few are spread over the part, then the rest
const std::vector<DropEdge>& cachedDropEdges(World& w, int level, int part) {
    static const std::vector<DropEdge> NONE;
    RouteLinks& c = routeLinks(w);
    auto it = c.drops.find(level);
    if (it == c.drops.end()) {
        const BuildingMap& m = cachedBuildingMap(w);
        const std::unordered_map<long long, int>& parts = cachedFloorParts(w, level);
        std::map<int, std::vector<std::pair<long long, DropEdge>>> found;
        for (const auto& [tk, p] : parts) {
            const int x = keyX(tk), z = keyZ(tk);
            const int dxs[4] = { 1, -1, 0, 0 }, dzs[4] = { 0, 0, 1, -1 };
            for (int i = 0; i < 4; ++i) {
                const int nx = x + dxs[i], nz = z + dzs[i];
                if (mapFloorSurface(w, m, nx, nz, level, -1) || dropBlocked(w, m, nx, nz, level)) continue;
                found[p].push_back({ tk * 4 + i, DropEdge{ Vec2{ x + 0.5f, z + 0.5f }, Vec2{ nx + 0.5f, nz + 0.5f } } });
            }
        }
        std::unordered_map<int, std::vector<DropEdge>> byPart;
        for (auto& [p, list] : found) {
            std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            std::vector<DropEdge> edges;
            std::vector<char> taken(list.size(), 0);
            std::vector<float> apart(list.size(), 1e30f);
            const size_t spread = std::min(list.size(), (size_t)DROP_SPOTS_PER_PART * 4);
            size_t pick = 0;
            while (edges.size() < spread) {
                taken[pick] = 1;
                edges.push_back(list[pick].second);
                size_t next = list.size();
                for (size_t i = 0; i < list.size(); ++i) {
                    if (taken[i]) continue;
                    const DropEdge& a = list[i].second;
                    const DropEdge& b = list[pick].second;
                    apart[i] = std::min(apart[i], (a.edge.x - b.edge.x) * (a.edge.x - b.edge.x) + (a.edge.z - b.edge.z) * (a.edge.z - b.edge.z));
                    if (next == list.size() || apart[i] > apart[next]) next = i;
                }
                if (next == list.size()) break;
                pick = next;
            }
            for (size_t i = 0; i < list.size(); ++i) {
                if (!taken[i]) edges.push_back(list[i].second);
            }
            byPart.emplace(p, std::move(edges));
        }
        it = c.drops.emplace(level, std::move(byPart)).first;
    }
    const auto p = it->second.find(part);
    return p == it->second.end() ? NONE : p->second;
}

// Plans a walk from the unit to goal on goalStorey by way of ladders. False if there is no way. A goal on an upper floor
// that can't be reached, as a corner tile walled in, is swapped for the nearest tile that can, near enough to work from.
bool planRoute(World& w, const Terrain& t, ObjectId u, Vec2 goal, int goalStorey, Route& out) {
    if (PROFILED("path: route", planRouteTo(w, t, u, goal, goalStorey, out))) return true;
    if (goalStorey <= 0) return false;
    const std::unordered_map<long long, int>& parts = cachedFloorParts(w, goalStorey);
    // The parts of this floor a ladder comes to
    std::unordered_set<int> reached;
    for (const ClimbLink& link : routeLinks(w).links) {
        std::vector<Vec2> spots{ link.foot };
        if (link.level == goalStorey - 1) {
            if (!link.topOpen) continue;
            spots = { link.top };
        } else if (link.level != goalStorey) {
            continue;
        }
        for (const Vec2& spot : spots) {
            const auto it = parts.find(tileKey(tileOf(spot.x), tileOf(spot.z)));
            if (it != parts.end()) reached.insert(it->second);
        }
    }
    if (const Upstairs* up = w.get<Upstairs>(u); up && up->level == goalStorey) {
        const Transform* ut = w.get<Transform>(u);
        const auto it = parts.find(tileKey(tileOf(ut->x), tileOf(ut->z)));
        if (it != parts.end()) reached.insert(it->second);
    }
    Vec2 best = goal;
    float bestD2 = -1.0f;
    for (const auto& [tk, part] : parts) {
        if (!reached.count(part)) continue;
        const float x = keyX(tk) + 0.5f, z = keyZ(tk) + 0.5f;
        const float d2 = (x - goal.x) * (x - goal.x) + (z - goal.z) * (z - goal.z);
        if (bestD2 < 0.0f || d2 < bestD2) {
            bestD2 = d2;
            best = Vec2{ x, z };
        }
    }
    if (bestD2 < 0.0f || bestD2 < 1e-4f) return false;
    return planRouteTo(w, t, u, best, goalStorey, out);
}

bool planRouteTo(World& w, const Terrain& t, ObjectId u, Vec2 goal, int goalStorey, Route& out) {
    const Transform* ut = w.get<Transform>(u);
    if (!ut) return false;
    struct Node {
        int level;
        Vec2 p;
        ObjectId ladder;
    };
    // 0 the start, 1 the goal, then each usable ladder's foot and head, side by side. Stairs and Slopes have a pair for each open
    // tile beside their bottom step, so a walk can come at them from any side; flights on floor after floor chain up.
    std::vector<Node> nodes = { { storeyOf(w, u), Vec2{ ut->x, ut->z }, NO_OBJECT }, { goalStorey, goal, NO_OBJECT } };
    for (const ClimbLink& link : routeLinks(w).links) {
        if (!link.topOpen) continue;
        nodes.push_back({ link.level, link.foot, link.ladder });
        nodes.push_back({ link.level + 1, link.top, link.ladder });
    }
    // Which spots can be walked between on their floor. On the ground that is the navigation regions' pieces, which count the tiles
    // buildings close: a Perimeter Wall, a shut Gate, a wall or a step parts the ground, so a walk from outside a closed Perimeter to
    // inside it goes up a Slope, along the walkway and down another, where there are Slopes, rather than straight at the wall.
    auto partOf = [&](const Node& n) -> long long {
        const int x = tileOf(n.p.x), z = tileOf(n.p.z);
        if (n.level == 0) {
            int piece = t.navPieceAt(x, z);
            if (piece == 0) {
                // Standing where a unit can't (in a doorway being shut, on a wall just built): the open tile it would step to
                const Vec2 s = t.snap(n.p);
                piece = t.navPieceAt(tileOf(s.x), tileOf(s.z));
            }
            return piece;
        }
        const std::unordered_map<long long, int>& parts = cachedFloorParts(w, n.level);
        const auto p = parts.find(tileKey(x, z));
        return p == parts.end() ? 0 : p->second;
    };
    // Past the ladders' nodes, drops (DropEdge): each the floor tile stepped off and where it lands, side by side, gone down only. A walk is
    // given them only when it is stranded upstairs, nothing else it can get to coming to the ground: then the floors' parts it can get to
    // give their edges, and it is planned again, round by round as it gets lower. Never a drop that would knock it out.
    const size_t linkNodes = nodes.size();
    std::vector<float> dropCost;
    std::vector<long long> part;
    for (const Node& node : nodes) part.push_back(partOf(node));
    auto climbPair = [&](size_t a, size_t b) { return a >= 2 && b >= 2 && a < linkNodes && b < linkNodes && a / 2 == b / 2 && a != b; };
    auto dropPair = [&](size_t a, size_t b) { return a >= linkNodes && (a - linkNodes) % 2 == 0 && b == a + 1; };
    auto linked = [&](size_t a, size_t b, float& cost) {
        if (climbPair(a, b)) {
            cost = isStairs(w, nodes[a].ladder) ? 3.0f : CLIMB_SECONDS * 2.0f;
            return true;
        }
        if (dropPair(a, b)) {
            cost = dropCost[(a - linkNodes) / 2];
            return true;
        }
        if (nodes[a].level != nodes[b].level) return false;
        const bool sameTile = tileOf(nodes[a].p.x) == tileOf(nodes[b].p.x) && tileOf(nodes[a].p.z) == tileOf(nodes[b].p.z);
        if (!sameTile && (part[a] == 0 || part[a] != part[b])) return false;
        cost = std::hypot(nodes[a].p.x - nodes[b].p.x, nodes[a].p.z - nodes[b].p.z);
        return true;
    };
    std::vector<float> dist;
    std::vector<int> prev;
    std::vector<char> done;
    auto search = [&]() {
        const size_t n = nodes.size();
        dist.assign(n, 1e30f);
        prev.assign(n, -1);
        done.assign(n, 0);
        dist[0] = 0.0f;
        for (size_t round = 0; round < n; ++round) {
            size_t best = n;
            for (size_t i = 0; i < n; ++i) {
                if (!done[i] && dist[i] < 1e29f && (best == n || dist[i] < dist[best])) best = i;
            }
            if (best == n || best == 1) break;
            done[best] = 1;
            for (size_t j = 0; j < n; ++j) {
                float cost = 0.0f;
                if (done[j] || !linked(best, j, cost)) continue;
                if (dist[best] + cost < dist[j]) {
                    dist[j] = dist[best] + cost;
                    prev[j] = (int)best;
                }
            }
        }
    };
    search();
    const Needs* needs = w.get<Needs>(u);
    std::set<std::pair<int, long long>> given;
    for (int round = 0; prev[1] < 0 && round <= STOREY_MAX; ++round) {
        bool ground = false;
        std::vector<std::pair<int, long long>> parts;
        for (size_t i = 0; i < nodes.size() && !ground; ++i) {
            if (dist[i] >= 1e29f) continue;
            if (nodes[i].level <= 0) ground = true;
            else if (part[i] != 0 && given.insert({ nodes[i].level, part[i] }).second) parts.push_back({ nodes[i].level, part[i] });
        }
        if (ground || parts.empty()) break;
        size_t added = 0;
        for (const auto& [level, onPart] : parts) {
            const std::vector<DropEdge>& edges = cachedDropEdges(w, level, (int)onPart);
            auto offer = [&](const DropEdge& d) {
                int landing = 0;
                if (!dropLanding(w, t, tileOf(d.below.x), tileOf(d.below.z), level, landing)) return false;
                if (needs && fallDamage(w, u, level - landing) >= needs->hp) return false;
                nodes.push_back({ level, d.edge, NO_OBJECT });
                nodes.push_back({ landing, d.below, NO_OBJECT });
                part.push_back(onPart);
                part.push_back(partOf(nodes.back()));
                dropCost.push_back(DROP_COST * (float)(level - landing));
                ++added;
                return true;
            };
            // On the part it stands on, the edge nearest it first; then edges spread over the part
            if (nodes[0].level == level && part[0] == onPart && !edges.empty()) {
                const DropEdge* nearest = nullptr;
                float bestD2 = 0.0f;
                for (const DropEdge& d : edges) {
                    const float d2 = (d.edge.x - ut->x) * (d.edge.x - ut->x) + (d.edge.z - ut->z) * (d.edge.z - ut->z);
                    if (!nearest || d2 < bestD2) nearest = &d, bestD2 = d2;
                }
                offer(*nearest);
            }
            int offered = 0;
            for (const DropEdge& d : edges) {
                if (offered >= DROP_SPOTS_PER_PART) break;
                if (offer(d)) ++offered;
            }
        }
        if (added == 0) break;
        search();
    }
    if (prev[1] < 0) return false;
    std::vector<size_t> path;
    for (int k = 1; k >= 0; k = prev[(size_t)k]) path.push_back((size_t)k);
    std::reverse(path.begin(), path.end());
    out = Route{};
    out.goal = goal;
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        const Node& a = nodes[path[i]];
        const Node& b = nodes[path[i + 1]];
        const bool drop = dropPair(path[i], path[i + 1]);
        if (drop || climbPair(path[i], path[i + 1])) {
            if (out.legs.empty() || out.legs.back().ladder != NO_OBJECT || out.legs.back().drop) out.legs.push_back(RouteLeg{ a.level, a.p, NO_OBJECT });
            RouteLeg& leg = out.legs.back();
            leg.ladder = a.ladder;
            leg.off = b.p;
            leg.drop = drop;
            leg.landing = b.level;
        } else {
            out.legs.push_back(RouteLeg{ a.level, b.p, NO_OBJECT });
        }
    }
    return !out.legs.empty();
}
}
using namespace building_detail;

void navFloorsNear(World& w, int x, int z, int reach, std::vector<NavFloorTile>& tiles, std::vector<NavClimb>& climbs) {
    tiles.clear();
    climbs.clear();
    const BuildingMap& m = cachedBuildingMap(w);
    std::unordered_set<long long> seen;
    auto take = [&](long long lk) {
        const int level = (int)(lk % 16);
        const long long tk = lk / 16;
        const int tx = keyX(tk), tz = keyZ(tk);
        if (level <= 0 || std::abs(tx - x) > reach || std::abs(tz - z) > reach || !seen.insert(lk).second) return;
        if (!floorWalkable(w, m, tx, tz, level)) return;
        const std::unordered_map<long long, int>& parts = cachedFloorParts(w, level);
        const auto it = parts.find(tk);
        tiles.push_back(NavFloorTile{ tx, tz, level, it != parts.end() ? it->second : 0 });
    };
    for (const auto& [lk, e] : m.floor) take(lk);
    for (const auto& [lk, e] : m.stairTop) take(lk);
    for (const auto& [lk, e] : m.perimTop) take(lk);
    for (const ClimbLink& link : routeLinks(w).links) {
        if (std::abs(tileOf(link.foot.x) - x) > reach || std::abs(tileOf(link.foot.z) - z) > reach) continue;
        climbs.push_back(NavClimb{ link.foot, link.top, link.level, link.topOpen, link.stairs });
    }
}

const char* pieceRefusalKey(PieceCheck c) {
    switch (c) {
    case PieceCheck::TooSmall: return "MISC_FOUNDATION_TOO_SMALL";
    case PieceCheck::TooBig: return "MISC_FOUNDATION_TOO_BIG";
    case PieceCheck::Unwalkable: return "MISC_BUILD_UNWALKABLE";
    case PieceCheck::Blocked: return "MISC_BUILD_BLOCKED";
    case PieceCheck::OutsideClaim: return "MISC_BUILD_OUTSIDE_CLAIM";
    case PieceCheck::NeedsFoundation: return "MISC_BUILD_NEEDS_FOUNDATION";
    case PieceCheck::FoundationUnfinished: return "MISC_BUILD_FOUNDATION_UNFINISHED";
    case PieceCheck::Taken: return "MISC_BUILD_TILE_TAKEN";
    case PieceCheck::NeedsFloor: return "MISC_BUILD_NEEDS_FLOOR";
    case PieceCheck::TooSteep: return "MISC_FOUNDATION_TOO_STEEP";
    case PieceCheck::NearPerimeter: return "MISC_BUILD_NEAR_PERIMETER";
    case PieceCheck::Ok: break;
    }
    return "";
}

int woodLogItem() {
    static const int item = itemTagged(ITEM_TAG_WOOD_LOG);
    return item;
}

bool takesMaterial(PropKind kind) {
    const PropInfo& i = propInfo(kind);
    return i.foundation || i.wallRule || i.door || i.upperFloor || i.ladder || i.stairs || i.perimeter;
}

Sfx pieceHitSound(World& w, ObjectId prop) {
    const Prop* p = w.get<Prop>(prop);
    if (!p || (!takesMaterial(p->kind) && !propInfo(p->kind).perimeter)) return Sfx::Hit;
    switch (materialOf(w, prop)) {
    case BuildMaterial::Stone: return Sfx::HitStone;
    case BuildMaterial::Iron: return Sfx::HitMetal;
    case BuildMaterial::Crystal: return Sfx::HitCrystal;
    default: return Sfx::HitWood;
    }
}

BuildMaterial materialOf(World& w, ObjectId prop) {
    const Material* m = w.get<Material>(prop);
    return m ? m->kind : BuildMaterial::Wood;
}

int materialItem(BuildMaterial m) {
    static const int iron = itemTagged(ITEM_TAG_IRON_INGOT), crystal = itemTagged(ITEM_TAG_DRAGON_CRYSTAL);
    static const int stone = itemTagged(ITEM_TAG_STONE);
    switch (m) {
    case BuildMaterial::Stone: return stone;
    case BuildMaterial::Iron: return iron;
    case BuildMaterial::Crystal: return crystal;
    default: return woodLogItem();
    }
}

double materialToughness(BuildMaterial m) {
    switch (m) {
    case BuildMaterial::Stone: return 2.0;   // twice wood
    case BuildMaterial::Iron: return 2.5;
    case BuildMaterial::Crystal: return 3.0;
    default: return 1.0;
    }
}

const char* materialNameKey(BuildMaterial m) {
    switch (m) {
    case BuildMaterial::Stone: return "UILABEL_MATERIAL_STONE";
    case BuildMaterial::Iron: return "UILABEL_MATERIAL_IRON";
    case BuildMaterial::Crystal: return "UILABEL_MATERIAL_CRYSTAL";
    default: return "UILABEL_MATERIAL_WOOD";
    }
}

namespace {
// Whether rectangle q is on rectangle r or directly beside one of its sides
bool rectsTouch(int qx0, int qz0, int qx1, int qz1, int rx0, int rz0, int rx1, int rz1) {
    auto overlap = [](int ax0, int az0, int ax1, int az1, int bx0, int bz0, int bx1, int bz1) {
        return ax0 <= bx1 && ax1 >= bx0 && az0 <= bz1 && az1 >= bz0;
    };
    return overlap(qx0, qz0, qx1, qz1, rx0 - 1, rz0, rx1 + 1, rz1) || overlap(qx0, qz0, qx1, qz1, rx0, rz0 - 1, rx1, rz1 + 1);
}

// The props round a rectangle of tiles whose footprint could reach into it or beside it (prop_index.h): a superset, the caller measures
void propsRoundRect(World& w, int x0, int z0, int x1, int z1, std::vector<ObjectId>& out) {
    const float cx = (float)(x0 + x1 + 1) * 0.5f, cz = (float)(z0 + z1 + 1) * 0.5f;
    const float half = (float)std::max(x1 - x0 + 1, z1 - z0 + 1) * 0.5f;
    propsNear(w, cx, cz, half + propIndex(w).widestReach + 2.0f, out);
}
}

bool touchesPerimeterPiece(World& w, int x0, int z0, int x1, int z1) {
    if (x1 < x0) std::swap(x0, x1);
    if (z1 < z0) std::swap(z0, z1);
    // Only the props round the rectangle can touch it, not every prop in the world
    std::vector<ObjectId> nearby;
    propsRoundRect(w, x0, z0, x1, z1, nearby);
    for (ObjectId e : nearby) {
        const Prop* p = w.get<Prop>(e);
        if (!p || !propInfo(p->kind).perimeter || storeyOf(w, e) != 0) continue;
        int px0 = 0, pz0 = 0, px1 = 0, pz1 = 0;
        pieceTiles(w, e, px0, pz0, px1, pz1);
        if (rectsTouch(x0, z0, x1, z1, px0, pz0, px1, pz1)) return true;
    }
    return false;
}

bool touchesFoundation(World& w, int x0, int z0, int x1, int z1) {
    if (x1 < x0) std::swap(x0, x1);
    if (z1 < z0) std::swap(z0, z1);
    // The rectangle's tiles and those beside its sides (not its corners), looked up in the building map
    const BuildingMap& m = cachedBuildingMap(w);
    if (m.foundation.empty()) return false;
    for (int z = z0 - 1; z <= z1 + 1; ++z) {
        const bool rowOut = z < z0 || z > z1;
        for (int x = x0 - 1; x <= x1 + 1; ++x) {
            if (rowOut && (x < x0 || x > x1)) continue;   // a corner
            if (m.foundation.count(tileKey(x, z))) return true;
        }
    }
    return false;
}

bool isBuildingPiece(PropKind kind) {
    const PropInfo& i = propInfo(kind);
    return i.foundation || i.onFoundation;
}

// One unit of material per tile: a foundation tile or an upper floor tile takes one
int materialsNeeded(World& w, ObjectId prop) {
    const PropInfo* info = infoOf(w, prop);
    if (!info || info->materials <= 0.0) return 0;
    double tiles = 1.0;
    if (const Foundation* f = w.get<Foundation>(prop)) tiles = (double)f->w * (double)f->h;
    return std::max(1, (int)std::ceil(info->materials * tiles - 1e-9));
}

double buildSecondsNeeded(World& w, ObjectId prop) {
    const PropInfo* info = infoOf(w, prop);
    if (!info) return 1.0;
    double tiles = 1.0;
    if (const Foundation* f = w.get<Foundation>(prop)) tiles = (double)f->w * (double)f->h;
    return std::max(0.5 / BUILD_SPEED, info->buildSeconds * tiles / BUILD_SPEED);
}

bool isFinished(World& w, ObjectId prop) { return w.has<Prop>(prop) && !w.has<Blueprint>(prop); }

void pieceTiles(World& w, ObjectId prop, int& x0, int& z0, int& x1, int& z1) {
    if (const Foundation* f = w.get<Foundation>(prop)) {
        x0 = f->x0;
        z0 = f->z0;
        x1 = f->x0 + f->w - 1;
        z1 = f->z0 + f->h - 1;
        return;
    }
    const Transform* tr = w.get<Transform>(prop);
    x0 = x1 = tr ? tileOf(tr->x) : 0;
    z0 = z1 = tr ? tileOf(tr->z) : 0;
    if (const PropInfo* pi = infoOf(w, prop); tr && pi && (pi->perimeter || pi->tower)) {
        propTileRect(*pi, tr->x, tr->z, w.get<Prop>(prop)->yaw, x0, z0, x1, z1);
        return;
    }
    if (tr && isStairs(w, prop)) {
        int xs[4], zs[4];
        stairsTiles(w, prop, xs, zs);
        x0 = std::min(xs[0], xs[2]);
        x1 = std::max(xs[0], xs[2]);
        z0 = std::min(zs[0], zs[2]);
        z1 = std::max(zs[0], zs[2]);
    }
}

int stairsDir(World& w, ObjectId stairs) {
    const Prop* p = w.get<Prop>(stairs);
    return p ? dirOfYaw(p->yaw) : 0;
}

int perimeterOpenSides(const std::function<bool(int, int)>& has, int x0, int z0, int x1, int z1) {
    int beside = 0;
    for (int x = x0; x <= x1; ++x) {
        if (has(x, z0 - 1)) beside |= 1;
        if (has(x, z1 + 1)) beside |= 4;
    }
    for (int z = z0; z <= z1; ++z) {
        if (has(x1 + 1, z)) beside |= 2;
        if (has(x0 - 1, z)) beside |= 8;
    }
    return 15 & ~beside;
}

void notePerimeterGround(World& w, const Terrain& t, ObjectId piece) {
    const Prop* p = w.get<Prop>(piece);
    const Transform* tr = w.get<Transform>(piece);
    if (!p || !tr || !propInfo(p->kind).perimeter) return;
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    propTileRect(propInfo(p->kind), tr->x, tr->z, p->yaw, x0, z0, x1, z1);
    PerimGaps& gaps = w.resource<PerimGaps>();
    for (int z = z0; z <= z1; ++z) {
        for (int x = x0; x <= x1; ++x) {
            bool walk = false;
            float h = 0.0f;
            if (t.tileGround(x, z, walk, h) && walk) gaps.tiles.erase(tileKey(x, z));
            else gaps.tiles.insert(tileKey(x, z));
        }
    }
}

namespace {
// Every prop of the kinds the test passes, from the prop index's lists by kind (prop_index.h), so the thousands of trees and boulders
// on a map are never looked at. fn must not add or remove props.
template <typename Test, typename Fn>
void forPropsOfKinds(World& w, Test test, Fn fn) {
    const PropIndex& ix = propIndex(w);
    for (size_t k = 0; k < ix.byKind.size(); ++k) {
        if (ix.byKind[k].empty() || !test(propInfo((PropKind)k))) continue;
        for (ObjectId e : ix.byKind[k]) {
            if (w.has<Prop>(e) && w.has<Transform>(e)) fn(e);
        }
    }
}

// What a building map is made from: foundations, the pieces on them, Slopes and Perimeter pieces
bool buildingMapKind(const PropInfo& pi) { return pi.foundation || pi.onFoundation || pi.slope || pi.perimeter; }
// What can close ground or deck it (blockFootprint, and a foundation's deck)
bool closesGroundKind(const PropInfo& pi) { return pi.foundation || pi.wallRule || pi.perimeter || pi.tower || pi.stairs; }
}

BuildingMap buildingMap(World& w) {
    PROFILE_SCOPE("build: buildingMap");
    BuildingMap m;
    // Only the building kinds are gathered: a map's trees and boulders are never looked at
    std::vector<ObjectId> pieces;
    if (propIndexFresh(w)) {
        forPropsOfKinds(w, buildingMapKind, [&](ObjectId e) { pieces.push_back(e); });
    } else {
        // A piece has just been added or taken away, as when a run of them is laid and this is made again after each: walking the props
        // costs less than making the index again for every one of them (whoever next asks the index makes it once)
        for (ObjectId e : w.view<Prop, Transform>()) {
            const PropKind kind = w.get<Prop>(e)->kind;
            if (idx(kind) >= 0 && idx(kind) < propKindCount() && buildingMapKind(propInfo(kind))) pieces.push_back(e);
        }
    }
    std::sort(pieces.begin(), pieces.end());   // by id, so a tile two pieces share (ghosts laid with no rules) always keeps the same one
    // The Perimeter pieces' walkways: each piece's tiles but its spike rows (the open sides but the one behind it)
    struct PerimPiece {
        ObjectId e;
        int x0, z0, x1, z1, facing;
    };
    std::vector<PerimPiece> perim;
    std::unordered_set<long long> perimTiles;
    for (ObjectId e : pieces) {
        const PropInfo& pi = propInfo(w.get<Prop>(e)->kind);
        if (!pi.perimeter) continue;
        const Transform* tr = w.get<Transform>(e);
        PerimPiece p{ e, 0, 0, 0, 0, dirOfYaw(w.get<Prop>(e)->yaw) };
        propTileRect(pi, tr->x, tr->z, w.get<Prop>(e)->yaw, p.x0, p.z0, p.x1, p.z1);
        for (int z = p.z0; z <= p.z1; ++z) {
            for (int x = p.x0; x <= p.x1; ++x) perimTiles.insert(tileKey(x, z));
        }
        perim.push_back(p);
    }
    const PerimGaps& gaps = w.resource<PerimGaps>();
    for (const PerimPiece& p : perim) {
        const int spikes = perimeterSpikeSides(perimeterOpenSides([&](int x, int z) { return perimTiles.count(tileKey(x, z)) > 0; },
                                                                  p.x0, p.z0, p.x1, p.z1), p.facing);
        for (int z = p.z0; z <= p.z1; ++z) {
            for (int x = p.x0; x <= p.x1; ++x) {
                if (((spikes & 1) && z == p.z0) || ((spikes & 2) && x == p.x1) || ((spikes & 4) && z == p.z1) || ((spikes & 8) && x == p.x0)) continue;
                if (gaps.tiles.count(tileKey(x, z))) continue;   // over ground that cannot be walked: no walkway either
                m.perimTop[levelKey(x, z, 1)] = p.e;
            }
        }
    }
    for (ObjectId e : pieces) {
        const PropInfo& info = propInfo(w.get<Prop>(e)->kind);
        if (const Foundation* f = w.get<Foundation>(e)) {
            for (int z = f->z0; z < f->z0 + f->h; ++z) {
                for (int x = f->x0; x < f->x0 + f->w; ++x) m.foundation[tileKey(x, z)] = e;
            }
            continue;
        }
        if (!info.onFoundation && !info.slope) continue;
        const Transform* tr = w.get<Transform>(e);
        const long long k = levelKey(tileOf(tr->x), tileOf(tr->z), storeyOf(w, e));
        if (info.stairs) {
            int xs[4], zs[4];
            stairsTiles(w, e, xs, zs);
            for (int i = 0; i < 3; ++i) m.piece[levelKey(xs[i], zs[i], storeyOf(w, e))] = e;
            m.stairTop[levelKey(xs[2], zs[2], storeyOf(w, e) + 1)] = e;
            continue;
        }
        if (info.upperFloor) m.floor[k] = e;
        else m.piece[k] = e;
    }
    return m;
}

BuildingStamp buildingStamp(World& w) {
    return BuildingStamp{ w.revision<Prop>(), w.revision<Foundation>(), w.revision<Storey>() };
}

namespace {
struct MapCache {
    const World* world = nullptr;
    BuildingStamp stamp;
    bool filled = false;
    BuildingMap map;
    std::unordered_map<long long, size_t> clusterOf;   // tileKey of a foundation tile -> its building in clusters
    std::deque<std::vector<long long>> clusters;       // a deque: what cachedBuildingTiles gave stays put as more are added
};
MapCache& mapCache() {
    static thread_local MapCache c;
    return c;
}
MapCache& freshMapCache(World& w) {
    MapCache& c = mapCache();
    const BuildingStamp now = buildingStamp(w);
    if (c.filled && c.world == &w && c.stamp == now) return c;
    c.map = buildingMap(w);
    c.clusterOf.clear();
    c.clusters.clear();
    c.world = &w;
    c.stamp = now;
    c.filled = true;
    return c;
}
}

const BuildingMap& cachedBuildingMap(World& w) {
    return freshMapCache(w).map;
}

BuildingMapMark markBuildingMap(World& w) {
    freshMapCache(w);
    return BuildingMapMark{ buildingStamp(w), w.count<Prop>() };
}

// One piece laid since the mark, and nothing else changed: it is put into the kept map as buildingMap would put it, instead of the
// whole map being made again from every piece (laying a building of hundreds of pieces at once, in a scene of thousands, did that
// for each one). Anything else (a Perimeter piece, whose walkways depend on its neighbours; more than one prop added; one taken away)
// leaves the map to be made again as before.
void addToBuildingMap(World& w, ObjectId e, const BuildingMapMark& mark) {
    MapCache& c = mapCache();
    if (e == NO_OBJECT || !c.filled || c.world != &w || c.stamp != mark.stamp || w.count<Prop>() != mark.props + 1) return;
    const Prop* prop = w.get<Prop>(e);
    const Transform* tr = w.get<Transform>(e);
    if (!prop || !tr || idx(prop->kind) < 0 || idx(prop->kind) >= propKindCount()) return;
    const PropInfo& info = propInfo(prop->kind);
    if (info.perimeter) return;
    BuildingMap& m = c.map;
    // As in buildingMap, a tile two pieces share keeps the one with the higher id
    auto put = [&](std::unordered_map<long long, ObjectId>& into, long long k) {
        const auto it = into.find(k);
        if (it == into.end() || it->second < e) into[k] = e;
    };
    if (buildingMapKind(info)) {
        if (const Foundation* f = w.get<Foundation>(e)) {
            for (int z = f->z0; z < f->z0 + f->h; ++z) {
                for (int x = f->x0; x < f->x0 + f->w; ++x) put(m.foundation, tileKey(x, z));
            }
        } else if (info.onFoundation || info.slope) {
            const int lv = storeyOf(w, e);
            if (info.stairs) {
                int xs[4], zs[4];
                stairsTiles(w, e, xs, zs);
                for (int i = 0; i < 3; ++i) put(m.piece, levelKey(xs[i], zs[i], lv));
                put(m.stairTop, levelKey(xs[2], zs[2], lv + 1));
            } else if (info.upperFloor) {
                put(m.floor, levelKey(tileOf(tr->x), tileOf(tr->z), lv));
            } else {
                put(m.piece, levelKey(tileOf(tr->x), tileOf(tr->z), lv));
            }
        }
        c.clusterOf.clear();
        c.clusters.clear();
    }
    c.stamp = buildingStamp(w);
}

const std::vector<long long>& cachedBuildingTiles(World& w, int x, int z) {
    static const std::vector<long long> none;
    MapCache& c = freshMapCache(w);
    const long long k = tileKey(x, z);
    if (!c.map.foundation.count(k)) return none;
    if (const auto it = c.clusterOf.find(k); it != c.clusterOf.end()) return c.clusters[it->second];
    c.clusters.push_back(buildingTiles(c.map, x, z));
    for (long long t : c.clusters.back()) c.clusterOf[t] = c.clusters.size() - 1;
    return c.clusters.back();
}

bool floorSurfaceOn(World& w, const BuildingMap& m, int x, int z, int level, int owner) {
    return mapFloorSurface(w, m, x, z, level, owner);
}

int stairsStepAt(World& w, const BuildingMap& m, int x, int z, int level, ObjectId& stairs) {
    stairs = mapGet(m.piece, levelKey(x, z, level));
    if (stairs == NO_OBJECT || !isStairs(w, stairs)) {
        stairs = NO_OBJECT;
        return -1;
    }
    int xs[4], zs[4];
    stairsTiles(w, stairs, xs, zs);
    for (int i = 0; i < 3; ++i) {
        if (xs[i] == x && zs[i] == z) return i;
    }
    stairs = NO_OBJECT;
    return -1;
}

// The tile lookups below read the cached building map (one hash lookup each), not every prop in the world: they are asked for
// every sample of a footprint, every wall's neighbours and every tile of a preview
ObjectId foundationAt(World& w, int x, int z) {
    return mapGet(cachedBuildingMap(w).foundation, tileKey(x, z));
}

ObjectId groundPieceAt(World& w, int x, int z, int level) {
    const ObjectId e = mapGet(cachedBuildingMap(w).piece, levelKey(x, z, level));
    const PropInfo* info = e != NO_OBJECT ? infoOf(w, e) : nullptr;
    return info && info->onFoundation && !info->upperFloor ? e : NO_OBJECT;
}

ObjectId upperFloorAt(World& w, int x, int z, int level) {
    const ObjectId e = mapGet(cachedBuildingMap(w).floor, levelKey(x, z, level));
    return e != NO_OBJECT && !w.has<Blueprint>(e) ? e : NO_OBJECT;
}

bool floorSurfaceAt(World& w, int x, int z, int level, int owner) {
    const ObjectId f = level <= 0 ? foundationAt(w, x, z) : upperFloorAt(w, x, z, level);
    return f != NO_OBJECT && !w.has<Blueprint>(f) && (owner < 0 || ownerOf(w, f) == owner);
}

std::vector<long long> buildingTiles(const BuildingMap& map, int x, int z) {
    std::vector<long long> out;
    const long long start = tileKey(x, z);
    if (!map.foundation.count(start)) return out;
    std::unordered_set<long long> seen{ start };
    std::deque<long long> open{ start };
    while (!open.empty()) {
        const long long k = open.front();
        open.pop_front();
        out.push_back(k);
        const int kx = keyX(k), kz = keyZ(k);
        const long long next[4] = { tileKey(kx + 1, kz), tileKey(kx - 1, kz), tileKey(kx, kz + 1), tileKey(kx, kz - 1) };
        for (long long nk : next) {
            if (seen.count(nk) || !map.foundation.count(nk)) continue;
            seen.insert(nk);
            open.push_back(nk);
        }
    }
    return out;
}

std::vector<BuildingCluster> buildingClusters(World& w, const BuildingMap& m) {
    std::vector<BuildingCluster> out;
    std::unordered_set<long long> seen;
    // In tile order, so the same world always gives the same list
    std::vector<long long> keys;
    keys.reserve(m.foundation.size());
    for (const auto& [k, fe] : m.foundation) keys.push_back(k);
    std::sort(keys.begin(), keys.end());
    for (long long k : keys) {
        if (seen.count(k)) continue;
        BuildingCluster c;
        c.tiles = buildingTiles(m, keyX(k), keyZ(k));
        seen.insert(c.tiles.begin(), c.tiles.end());
        const ObjectId first = mapGet(m.foundation, k);
        c.owner = ownerOf(w, first);
        c.material = materialOf(w, first);
        c.x0 = c.x1 = keyX(k);
        c.z0 = c.z1 = keyZ(k);
        c.foundationBuilt = true;
        const std::unordered_set<long long> in(c.tiles.begin(), c.tiles.end());
        bool closed = true;
        int doors = 0;
        for (long long tk : c.tiles) {
            const int x = keyX(tk), z = keyZ(tk);
            c.x0 = std::min(c.x0, x);
            c.x1 = std::max(c.x1, x);
            c.z0 = std::min(c.z0, z);
            c.z1 = std::max(c.z1, z);
            if (w.has<Blueprint>(mapGet(m.foundation, tk))) c.foundationBuilt = false;
            const bool edge = !in.count(tileKey(x + 1, z)) || !in.count(tileKey(x - 1, z)) || !in.count(tileKey(x, z + 1)) ||
                              !in.count(tileKey(x, z - 1));
            if (!edge) continue;
            const ObjectId p = mapGet(m.piece, levelKey(x, z, 0));
            if (!isWallOrDoor(w, p) || w.has<Blueprint>(p)) closed = false;
            else if (infoOf(w, p)->door) ++doors;
        }
        c.complete = c.foundationBuilt && closed && doors > 0 && c.x1 - c.x0 >= 2 && c.z1 - c.z0 >= 2;
        out.push_back(std::move(c));
    }
    return out;
}

PieceCheck checkFoundation(World& w, const Terrain& t, int x0, int z0, int x1, int z1, int owner) {
    if (x1 < x0) std::swap(x0, x1);
    if (z1 < z0) std::swap(z0, z1);
    const int fw = x1 - x0 + 1, fh = z1 - z0 + 1;
    if (fw > FOUNDATION_MAX || fh > FOUNDATION_MAX) return PieceCheck::TooBig;
    // The cached map (not one made afresh from every prop): this is asked every frame a foundation is dragged out, and for every
    // corner an NPC faction or the plan preview tries
    const BuildingMap& m = cachedBuildingMap(w);
    // Props in the way, on the ground: only those round the rectangle can be, and only the tiles of the rectangle matter. A
    // Perimeter Wall or Gate touching it at all says so, beside it too.
    std::unordered_set<long long> propTiles;
    bool nearPerimeter = false;
    {
        std::vector<ObjectId> nearby;
        propsRoundRect(w, x0, z0, x1, z1, nearby);
        auto inRect = [&](int x, int z) { return x >= x0 && x <= x1 && z >= z0 && z <= z1; };
        for (ObjectId e : nearby) {
            const Prop* p = w.get<Prop>(e);
            const Transform* tr = w.get<Transform>(e);
            if (!p || !tr) continue;
            const PropInfo& info = propInfo(p->kind);
            if (info.airship || info.foundation || storeyOf(w, e) != 0) continue;
            if (info.perimeter || info.tower) {
                int px0 = 0, pz0 = 0, px1 = 0, pz1 = 0;
                pieceTiles(w, e, px0, pz0, px1, pz1);
                if (info.perimeter && rectsTouch(x0, z0, x1, z1, px0, pz0, px1, pz1)) nearPerimeter = true;
                for (int z = std::max(pz0, z0); z <= std::min(pz1, z1); ++z) {
                    for (int x = std::max(px0, x0); x <= std::min(px1, x1); ++x) propTiles.insert(tileKey(x, z));
                }
                continue;
            }
            const int tx = tileOf(tr->x), tz = tileOf(tr->z);
            if (inRect(tx, tz)) propTiles.insert(tileKey(tx, tz));
        }
    }
    if (nearPerimeter) return PieceCheck::NearPerimeter;
    const std::vector<Claim> claims = claimsOf(w);
    bool touches = false;
    int fresh = 0;
    for (int z = z0; z <= z1; ++z) {
        for (int x = x0; x <= x1; ++x) {
            if (const ObjectId f = mapGet(m.foundation, tileKey(x, z)); f != NO_OBJECT) {
                if (ownerOf(w, f) != owner) return PieceCheck::Blocked;
                touches = true;
                continue;
            }
            ++fresh;
            const long long side[4] = { tileKey(x + 1, z), tileKey(x - 1, z), tileKey(x, z + 1), tileKey(x, z - 1) };
            for (long long k : side) {
                const ObjectId f = mapGet(m.foundation, k);
                if (f != NO_OBJECT && ownerOf(w, f) == owner) touches = true;
            }
            if (!t.walkable(x, z)) return PieceCheck::Unwalkable;
            if (propTiles.count(tileKey(x, z))) return PieceCheck::Blocked;
            const Claim* c = claimAt(claims, x + 0.5f, z + 0.5f);
            if (!c || c->owner != owner) return PieceCheck::OutsideClaim;
        }
    }
    if (fresh == 0) return PieceCheck::Taken;
    // A new building starts at least 3 by 3; from there it can be extended by any shape that touches it
    if (!touches && (fw < FOUNDATION_MIN || fh < FOUNDATION_MIN)) return PieceCheck::TooSmall;
    // The ground must be flat enough to level: the rectangle's corners and the buildings it joins (their level where
    // finished, else their ground) all within the spread
    float lo = 1e30f, hi = -1e30f;
    auto take = [&](float h) { lo = std::min(lo, h); hi = std::max(hi, h); };
    for (int z = z0; z <= z1 + 1; ++z) {
        for (int x = x0; x <= x1 + 1; ++x) take(t.heightAt((float)x, (float)z));
    }
    if (touches) {
        std::unordered_set<long long> seen;
        for (int z = z0 - 1; z <= z1 + 1; ++z) {
            for (int x = x0 - 1; x <= x1 + 1; ++x) {
                const long long k = tileKey(x, z);
                const ObjectId f = mapGet(m.foundation, k);
                if (f == NO_OBJECT || ownerOf(w, f) != owner || seen.count(k)) continue;
                // The building's tiles, flooded once and kept until the buildings change (not again for every check)
                for (long long bk : cachedBuildingTiles(w, x, z)) {
                    if (!seen.insert(bk).second) continue;
                    const int bx = keyX(bk), bz = keyZ(bk);
                    if (!w.has<Blueprint>(mapGet(m.foundation, bk))) {
                        take(t.heightAt(bx + 0.5f, bz + 0.5f));
                        continue;
                    }
                    for (int cz = bz; cz <= bz + 1; ++cz) {
                        for (int cx = bx; cx <= bx + 1; ++cx) take(t.heightAt((float)cx, (float)cz));
                    }
                }
            }
        }
    }
    if (hi - lo > FOUNDATION_LEVEL_SPREAD) return PieceCheck::TooSteep;
    return PieceCheck::Ok;
}

void editGroundCorner(World& w, Terrain& t, int x, int z, float h) {
    w.resource<GroundEdits>().corners[Terrain::cornerKey(x, z)] = h;
    t.setCornerHeight(x, z, h);
}

void levelFoundationGround(World& w, Terrain& t, ObjectId foundation) {
    const Foundation* fd = w.get<Foundation>(foundation);
    if (!fd) return;
    const BuildingMap& m = cachedBuildingMap(w);   // only looked up in: the ground is reshaped below, no prop is added or taken away
    const std::vector<long long> tiles = cachedBuildingTiles(w, fd->x0, fd->z0);
    if (tiles.empty()) return;
    // The level: a finished tile's, else the average of the building's ground at its corners
    bool haveLevel = false;
    float level = 0.0f;
    for (long long k : tiles) {
        const ObjectId f = mapGet(m.foundation, k);
        if (f == foundation || w.has<Blueprint>(f)) continue;
        level = t.heightAt(keyX(k) + 0.5f, keyZ(k) + 0.5f);
        haveLevel = true;
        break;
    }
    // The corners to set: those of the unfinished tiles, but not one a finished foundation tile (of any building) has,
    // which stays as it is
    std::unordered_set<long long> corners;
    for (long long k : tiles) {
        if (!w.has<Blueprint>(mapGet(m.foundation, k))) continue;
        const int x = keyX(k), z = keyZ(k);
        for (int cz = z; cz <= z + 1; ++cz) {
            for (int cx = x; cx <= x + 1; ++cx) corners.insert(Terrain::cornerKey(cx, cz));
        }
    }
    for (auto it = corners.begin(); it != corners.end();) {
        const int cx = keyX(*it), cz = keyZ(*it);
        bool finishedHasIt = false;
        for (int dz = -1; dz <= 0 && !finishedHasIt; ++dz) {
            for (int dx = -1; dx <= 0 && !finishedHasIt; ++dx) {
                const ObjectId f = mapGet(m.foundation, tileKey(cx + dx, cz + dz));
                finishedHasIt = f != NO_OBJECT && f != foundation && !w.has<Blueprint>(f);
            }
        }
        it = finishedHasIt ? corners.erase(it) : std::next(it);
    }
    if (corners.empty()) return;
    if (!haveLevel) {
        double sum = 0.0;
        for (long long c : corners) sum += t.heightAt((float)keyX(c), (float)keyZ(c));
        level = (float)(sum / (double)corners.size());
    }
    // What stands on or beside the reshaped ground, and the ground's height under it before
    int x0 = 1 << 30, z0 = 1 << 30, x1 = -(1 << 30), z1 = -(1 << 30);
    for (long long c : corners) {
        x0 = std::min(x0, keyX(c) - 1); x1 = std::max(x1, keyX(c));
        z0 = std::min(z0, keyZ(c) - 1); z1 = std::max(z1, keyZ(c));
    }
    std::vector<std::pair<ObjectId, float>> standing;
    for (ObjectId e : w.view<Transform>()) {
        if (w.has<Carried>(e)) continue;
        const Transform* tr = w.get<Transform>(e);
        if (tr->x < x0 || tr->x >= x1 + 1 || tr->z < z0 || tr->z >= z1 + 1) continue;
        standing.push_back({ e, t.heightAt(tr->x, tr->z) });
    }
    for (long long c : corners) editGroundCorner(w, t, keyX(c), keyZ(c), level);
    for (const auto& [e, before] : standing) {
        Transform* tr = w.get<Transform>(e);
        tr->y += t.heightAt(tr->x, tr->z) - before;
    }
    buildingTilesChanged(w, x0, z0, x1, z1);
}

ObjectId placeFoundation(World& w, const Terrain& t, int x0, int z0, int x1, int z1, int owner, BuildMaterial material) {
    if (x1 < x0) std::swap(x0, x1);
    if (z1 < z0) std::swap(z0, z1);
    // Which tiles have a foundation already, read off the cached map before any is laid (laying one changes the map)
    std::vector<char> had((size_t)(x1 - x0 + 1) * (size_t)(z1 - z0 + 1), 0);
    {
        const BuildingMap& m = cachedBuildingMap(w);
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) had[(size_t)(x - x0) + (size_t)(z - z0) * (size_t)(x1 - x0 + 1)] = m.foundation.count(tileKey(x, z)) ? 1 : 0;
        }
    }
    ObjectId first = NO_OBJECT;
    for (int z = z0; z <= z1; ++z) {
        for (int x = x0; x <= x1; ++x) {
            if (had[(size_t)(x - x0) + (size_t)(z - z0) * (size_t)(x1 - x0 + 1)]) continue;
            const ObjectId e = placeBuiltProp(w, t, PropKind::Foundation, x + 0.5f, z + 0.5f, 0.0f, owner);
            w.add(e, Foundation{ x, z, 1, 1 });
            w.add(e, Blueprint{});
            if (material != BuildMaterial::Wood) w.add(e, Material{ material });
            if (first == NO_OBJECT) first = e;
        }
    }
    return first;
}

PieceCheck checkPiece(World& w, PropKind kind, int x, int z, int owner, int level, int dir) {
    const PropInfo& info = propInfo(kind);
    const BuildingMap& m = cachedBuildingMap(w);   // checked for many tiles in a frame by the placement preview
    if (info.stairs) {
        // Three tiles of this floor in a row, with nothing on them and no floor over them, in one building of yours. The
        // bottom step is stepped onto from the floor beside it; the top step is a tile of the floor above.
        if (level < 0 || level + 1 > STOREY_MAX) return PieceCheck::NeedsFloor;
        dir = ((dir % 4) + 4) % 4;
        const ObjectId mid = mapGet(m.foundation, tileKey(x, z));
        if (mid == NO_OBJECT || ownerOf(w, mid) != owner) return PieceCheck::NeedsFoundation;
        const std::vector<long long>& tiles = cachedBuildingTiles(w, x, z);
        const std::unordered_set<long long> in(tiles.begin(), tiles.end());
        for (int i = -1; i <= 1; ++i) {
            const int tx = x + i * STAIRS_DX[dir], tz = z + i * STAIRS_DZ[dir];
            const ObjectId f = mapGet(m.foundation, tileKey(tx, tz));
            if (f == NO_OBJECT || !in.count(tileKey(tx, tz))) return PieceCheck::NeedsFoundation;
            if (w.has<Blueprint>(f)) return PieceCheck::FoundationUnfinished;
            if (level > 0 && !mapFloorSurface(w, m, tx, tz, level, owner)) return PieceCheck::NeedsFloor;
            if (mapGet(m.piece, levelKey(tx, tz, level)) != NO_OBJECT) return PieceCheck::Taken;
            if (mapGet(m.floor, levelKey(tx, tz, level + 1)) != NO_OBJECT) return PieceCheck::Taken;
            if (mapGet(m.stairTop, levelKey(tx, tz, level)) != NO_OBJECT) return PieceCheck::Taken;
        }
        return PieceCheck::Ok;
    }
    const ObjectId f = mapGet(m.foundation, tileKey(x, z));
    if (f == NO_OBJECT || ownerOf(w, f) != owner) return PieceCheck::NeedsFoundation;
    if (w.has<Blueprint>(f)) return PieceCheck::FoundationUnfinished;
    if (level < 0 || level > STOREY_MAX) return PieceCheck::NeedsFloor;
    if (info.upperFloor) {
        // A floor over this one, on the level above
        if (level + 1 > STOREY_MAX) return PieceCheck::NeedsFloor;
        // It may span a hole in this floor, as over a ladder from the floor below: the walls round it hold it up
        if (level > 0 && !mapFloorSurface(w, m, x, z, level, owner) && !anyFloorOn(w, m, cachedBuildingTiles(w, x, z), level, owner)) {
            return PieceCheck::NeedsFloor;
        }
        if (mapGet(m.floor, levelKey(x, z, level + 1)) != NO_OBJECT) return PieceCheck::Taken;
        const ObjectId under = mapGet(m.piece, levelKey(x, z, level));
        if (under != NO_OBJECT && propInfo(w.get<Prop>(under)->kind).ladder) return PieceCheck::Taken;
        return PieceCheck::Ok;
    }
    if (level > 0 && !mapFloorSurface(w, m, x, z, level, owner)) return PieceCheck::NeedsFloor;
    if (mapGet(m.piece, levelKey(x, z, level)) != NO_OBJECT) return PieceCheck::Taken;
    // Stairs' top step is walked on
    if (level > 0 && mapGet(m.stairTop, levelKey(x, z, level)) != NO_OBJECT) return PieceCheck::Taken;
    if (info.ladder) {
        if (level + 1 > STOREY_MAX) return PieceCheck::NeedsFloor;
        // A floor (or roof) tile of its owner's over it is opened up as the ladder is placed (ladderHatch), so a finished building can
        // still be built higher; one with something standing on it is not
        const ObjectId above = mapGet(m.floor, levelKey(x, z, level + 1));
        if (above != NO_OBJECT && ladderHatch(w, m, x, z, level, owner) != above) return PieceCheck::Taken;
    }
    return PieceCheck::Ok;
}

ObjectId ladderHatch(World& w, const BuildingMap& m, int x, int z, int level, int owner) {
    const ObjectId above = mapGet(m.floor, levelKey(x, z, level + 1));
    if (above == NO_OBJECT || ownerOf(w, above) != owner) return NO_OBJECT;
    if (mapGet(m.piece, levelKey(x, z, level + 1)) != NO_OBJECT) return NO_OBJECT;      // a wall, door or ladder stands on it
    if (mapGet(m.stairTop, levelKey(x, z, level + 1)) != NO_OBJECT) return NO_OBJECT;   // stairs come out on it
    return above;
}

void collapseCheck(World& w) {
    // Floor by floor up each building: a finished upper floor tile is held up by a finished wall, door, ladder or stairs under it on the
    // floor below, or by such a tile of its own floor at most FLOOR_SPAN tiles away across floor tiles (finished ones, or ones still
    // being laid). One that is not falls in, with everything on it and above it on that tile. Then it is looked at again, as what stood
    // on it held up the floors above. Floors not built yet never fall (they wait for their walls).
    for (int pass = 0; pass < STOREY_MAX + 1; ++pass) {
        const BuildingMap& m = cachedBuildingMap(w);   // nothing is taken away until it has been read through
        std::unordered_set<long long> seen;
        std::unordered_set<long long> fallen;   // levelKey of each fallen floor tile: what is on it at that level and above goes
        for (const auto& [k, fe] : m.foundation) {
            if (seen.count(k)) continue;
            const std::vector<long long> tiles = buildingTiles(m, keyX(k), keyZ(k));
            seen.insert(tiles.begin(), tiles.end());
            for (int level = 1; level <= STOREY_MAX; ++level) {
                std::unordered_map<long long, int> reach;   // floor tile -> tiles from a held-up one (-1: not reached)
                std::unordered_set<long long> unbuilt;      // of those, the ones not built yet
                std::vector<long long> frontier;
                bool any = false;
                for (long long tk : tiles) {
                    const ObjectId fl = mapGet(m.floor, levelKey(keyX(tk), keyZ(tk), level));
                    if (fl == NO_OBJECT) continue;
                    // Only a finished floor falls. One not built yet (a blueprint, or a ghost waiting for its stage) never does, but it
                    // carries the hold across to its finished neighbours, as the scaffolding of a floor being laid would: a floor is built
                    // a tile at a time in any order, and a finished tile in its middle is not yet joined to the walls by finished ones.
                    // Without this, every building laid from a plan with an upper floor lost it, and all above it, as it was built.
                    if (w.has<Blueprint>(fl)) unbuilt.insert(tk);
                    else any = true;
                    const ObjectId p = mapGet(m.piece, levelKey(keyX(tk), keyZ(tk), level - 1));
                    const bool holds = p != NO_OBJECT && !w.has<Blueprint>(p) &&
                                       (isWallOrDoor(w, p) || propInfo(w.get<Prop>(p)->kind).ladder || propInfo(w.get<Prop>(p)->kind).stairs);
                    reach[tk] = holds ? 0 : -1;
                    if (holds) frontier.push_back(tk);
                }
                if (!any) continue;   // the floors above are still looked at: one left over a level that has none is held by nothing
                for (size_t i = 0; i < frontier.size(); ++i) {
                    const long long tk = frontier[i];
                    const int d = reach[tk];
                    if (d >= FLOOR_SPAN) continue;
                    const int x = keyX(tk), z = keyZ(tk);
                    for (const auto& [dx, dz] : { std::pair{ 1, 0 }, std::pair{ -1, 0 }, std::pair{ 0, 1 }, std::pair{ 0, -1 } }) {
                        const auto it = reach.find(tileKey(x + dx, z + dz));
                        if (it == reach.end() || it->second >= 0) continue;
                        it->second = d + 1;
                        frontier.push_back(it->first);
                    }
                }
                bool fell = false;
                for (const auto& [tk, d] : reach) {
                    if (d >= 0 || unbuilt.count(tk)) continue;
                    fallen.insert(levelKey(keyX(tk), keyZ(tk), level));
                    fell = true;
                }
                if (fell) break;   // the floors above are looked at on the next pass, with these gone
            }
        }
        if (fallen.empty()) return;
        auto under = [&](float x, float z, int s) {
            for (int level = 1; level <= s; ++level) {
                if (fallen.count(levelKey(tileOf(x), tileOf(z), level))) return true;
            }
            return false;
        };
        std::vector<ObjectId> doomed;
        std::vector<std::pair<ObjectId, int>> drop;   // props on fallen floors, and the floor they were on
        int x0 = 1 << 30, z0 = 1 << 30, x1 = -(1 << 30), z1 = -(1 << 30);
        for (ObjectId e : w.view<Prop, Transform>()) {
            const Transform* tr = w.get<Transform>(e);
            const int s = storeyOf(w, e);
            if (s < 1 || !under(tr->x, tr->z, s)) continue;
            if (isBuildingPiece(w.get<Prop>(e)->kind)) doomed.push_back(e);
            else drop.push_back({ e, s });
            x0 = std::min(x0, tileOf(tr->x)), z0 = std::min(z0, tileOf(tr->z)), x1 = std::max(x1, tileOf(tr->x)), z1 = std::max(z1, tileOf(tr->z));
        }
        // What lay on those floors falls too
        for (ObjectId e : w.view<GroundItem, Transform>()) {
            const Transform* tr = w.get<Transform>(e);
            const int s = storeyOf(w, e);
            if (s >= 1 && under(tr->x, tr->z, s)) drop.push_back({ e, s });
        }
        for (ObjectId e : doomed) {
            releasePropLinks(w, e);
            w.destroy(e);
        }
        for (const auto& [e, s] : drop) {
            if (Transform* tr = w.get<Transform>(e)) tr->y -= storeyBaseHeight(s);
            w.remove<Storey>(e);
        }
        if (x1 >= x0) buildingTilesChanged(w, x0, z0, x1, z1);
        queueLog(w, lang("MISC_FLOORS_COLLAPSE"), LogKind::Seen);
    }
}
bool evacuateBuilding(World& w, Terrain& t, const std::vector<long long>& tiles) {
    const std::unordered_set<long long> in(tiles.begin(), tiles.end());
    bool inside = false;
    for (ObjectId u : w.view<Entity, Transform>()) {
        if (w.has<Corpse>(u) || w.has<Carried>(u) || storeyOf(w, u) != 0) continue;
        const Transform* ut = w.get<Transform>(u);
        const int ux = tileOf(ut->x), uz = tileOf(ut->z);
        if (!in.count(tileKey(ux, uz))) continue;
        inside = true;
        if (outCold(w, u) || w.has<Occupying>(u) || walking(w, u)) continue;
        bool moved = false;
        for (int ring = 1; ring <= FOUNDATION_MAX && !moved; ++ring) {
            for (int dz = -ring; dz <= ring && !moved; ++dz) {
                for (int dx = -ring; dx <= ring && !moved; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dz)) != ring) continue;
                    const int x = ux + dx, z = uz + dz;
                    if (in.count(tileKey(x, z)) || !t.walkable(x, z)) continue;
                    leaveSquad(w, u);
                    w.remove<IdleSpot>(u);
                    walkSoloTo(w, t, u, Vec2{ x + 0.5f, z + 0.5f }, 0);
                    moved = true;
                }
            }
        }
    }
    return inside;
}

void pullDownBuilding(World& w, Terrain& t, const std::vector<long long>& tiles) {
    if (tiles.empty()) return;
    const std::unordered_set<long long> in(tiles.begin(), tiles.end());
    auto within = [&](const Transform* tr) { return in.count(tileKey(tileOf(tr->x), tileOf(tr->z))) > 0; };
    int x0 = keyX(tiles[0]), z0 = keyZ(tiles[0]), x1 = x0, z1 = z0;
    for (long long k : tiles) {
        x0 = std::min(x0, keyX(k));
        x1 = std::max(x1, keyX(k));
        z0 = std::min(z0, keyZ(k));
        z1 = std::max(z1, keyZ(k));
    }
    std::vector<ObjectId> doomed, dropped;
    for (ObjectId e : w.view<Prop, Transform>()) {
        if (!within(w.get<Transform>(e))) continue;
        w.remove<Condemned>(e);
        if (isBuildingPiece(w.get<Prop>(e)->kind)) doomed.push_back(e);
        else if (storeyOf(w, e) > 0) dropped.push_back(e);   // what stood above the ground floor, and what it holds, comes down
    }
    for (ObjectId e : w.view<GroundItem, Transform>()) {
        if (within(w.get<Transform>(e)) && storeyOf(w, e) > 0) dropped.push_back(e);
    }
    for (ObjectId e : dropped) {
        Transform* tr = w.get<Transform>(e);
        tr->y = t.heightAt(tr->x, tr->z);
        w.remove<Storey>(e);
    }
    // A unit somehow above the ground floor of it is put down on the ground floor
    for (ObjectId u : w.view<Entity, Transform>()) {
        Transform* ut = w.get<Transform>(u);
        if (storeyOf(w, u) <= 0 || !within(ut)) continue;
        ut->y = t.heightAt(ut->x, ut->z);
        w.remove<Upstairs>(u);
        w.remove<Climbing>(u);
        w.remove<Route>(u);
        w.remove<SoloMove>(u);
    }
    for (ObjectId e : doomed) {
        // Material brought to a piece and not spent yet is left where it stood
        if (const Blueprint* bp = w.get<Blueprint>(e); bp && !bp->ghost && bp->progress <= 0.0 && bp->supplied > 0) {
            Transform at = *w.get<Transform>(e);
            at.y = t.heightAt(at.x, at.z);
            spawnGroundItem(w, at, materialItem(materialOf(w, e)), bp->supplied);
        }
        releasePropLinks(w, e);
        w.destroy(e);
    }
    buildingTilesChanged(w, x0, z0, x1, z1);
    w.resource<BuildingsChanged>().dirty = true;
}

ObjectId placeCostedProp(World& w, const Terrain& t, PropKind kind, float x, float z, float yaw, int owner, int storey) {
    // A prop with nothing to bring is a free blueprint: it finishes itself in an in-game hour (freeBuildSystem)
    if (propInfo(kind).materials <= 0.0) return placeFreeBlueprint(w, t, kind, x, z, yaw, owner, storey);
    const ObjectId e = placeBuiltProp(w, t, kind, x, z, yaw, owner, storey);
    // Whoever places it is who builds it, so it is theirs while it is a blueprint
    if (Owner* own = w.get<Owner>(e)) own->faction = owner;
    else w.add(e, Owner{ owner });
    w.add(e, Blueprint{});
    return e;
}

namespace {
// ghostStage -1: a piece placed as the game's rules allow. Otherwise a ghost of that stage: an Auto Placed Blueprint laid with no
// rules at all, ahead of the foundation or floor it stands on.
ObjectId layPiece(World& w, const Terrain& t, PropKind kind, int x, int z, int owner, BuildMaterial material, int level, int dir,
                  int ghostStage) {
    const PropInfo& info = propInfo(kind);
    if (ghostStage >= 0 && (info.materials <= 0.0 || level < 0 || level > STOREY_MAX)) return NO_OBJECT;
    float yaw = info.stairs ? (float)(((dir % 4) + 4) % 4) * 1.5707963f : 0.0f;
    if (info.door) {
        // Only a door needs the map of the buildings (read before the door is laid, which changes it)
        const BuildingMap& m = cachedBuildingMap(w);
        // Across the doorway: in line with the walls beside it, or along the building's edge
        // Its two ends go to walls: the line (north-south or east-west) with the walls beside it, a wall counting for more than another
        // door. With as many on both lines, or none, it lies along the building's edge.
        auto pull = [&](int ax, int az) {
            const ObjectId p = mapGet(m.piece, levelKey(ax, az, level));
            const PropInfo* pi = p != NO_OBJECT ? infoOf(w, p) : nullptr;
            return pi ? (pi->wallRule ? 3 : (pi->door ? 1 : 0)) : 0;
        };
        const int ns = pull(x, z - 1) + pull(x, z + 1), ew = pull(x - 1, z) + pull(x + 1, z);
        const bool westOrEastEdge = !m.foundation.count(tileKey(x - 1, z)) || !m.foundation.count(tileKey(x + 1, z));
        if (ns > ew || (ns == ew && westOrEastEdge)) yaw = 1.5707963f;
    }
    const int storey = info.upperFloor ? level + 1 : level;
    if (info.ladder && ghostStage < 0) {
        // The floor tile over a new ladder goes at once, leaving nothing behind: the way up (checkPiece allowed it)
        const ObjectId hatch = ladderHatch(w, cachedBuildingMap(w), x, z, level, owner);
        if (hatch != NO_OBJECT) removeProp(w, hatch);
    }
    const ObjectId e = placeBuiltProp(w, t, kind, x + 0.5f, z + 0.5f, yaw, owner);
    if (Transform* tr = w.get<Transform>(e)) {
        const float ground = t.heightAt(x + 0.5f, z + 0.5f);
        // An upper floor's slab sits under its top; anything else stands on its floor's top
        if (info.upperFloor) tr->y = ground + floorSlabHeight(storey);
        else if (storey > 0) tr->y = ground + storeyBaseHeight(storey);
    }
    if (storey > 0) w.add(e, Storey{ storey });
    w.remove<Lock>(e);   // a door locks once it is built
    if (takesMaterial(kind) && material != BuildMaterial::Wood) w.add(e, Material{ material });
    if (ghostStage >= 0) {
        Blueprint bp;
        bp.autoPlaced = true;
        bp.ghost = true;
        bp.stage = ghostStage;
        w.add(e, bp);
    } else if (info.materials > 0.0) {
        w.add(e, Blueprint{});
    } else {
        finishBlueprint(w, const_cast<Terrain&>(t), e);
    }
    return e;
}
}

ObjectId placePiece(World& w, const Terrain& t, PropKind kind, int x, int z, int owner, BuildMaterial material, int level, int dir) {
    return layPiece(w, t, kind, x, z, owner, material, level, dir, -1);
}

ObjectId placeGhostPiece(World& w, const Terrain& t, PropKind kind, int x, int z, int owner, BuildMaterial material, int level, int dir,
                         int stage) {
    return layPiece(w, t, kind, x, z, owner, material, level, dir, std::max(0, stage));
}

int supplyBlueprint(World& w, ObjectId blueprint, int logs) {
    Blueprint* bp = w.get<Blueprint>(blueprint);
    if (!bp || logs <= 0) return 0;
    const int took = std::clamp(materialsNeeded(w, blueprint) - bp->supplied, 0, logs);
    bp->supplied += took;
    return took;
}

void finishAllBlueprints(World& w, Terrain& t) {
    for (int pass = 0; pass < 16; ++pass) {
        bool any = false;
        for (ObjectId e : w.view<Blueprint, Prop, Transform>()) {
            if (!w.has<Blueprint>(e)) continue;
            Blueprint* bp = w.get<Blueprint>(e);
            bp->supplied = std::max(bp->supplied, materialsNeeded(w, e));
            bp->progress = 1.0;
            bp->retryIn = 0.0f;
            if (finishBlueprint(w, t, e)) any = true;
        }
        // What stands on a floor stands at its height, which the terrain learns of here
        refreshBuildingTiles(w, t);
        if (!any) break;
    }
}

bool finishBlueprint(World& w, Terrain& t, ObjectId prop) {
    const PropInfo* info = infoOf(w, prop);
    if (!info) return false;
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    pieceTiles(w, prop, x0, z0, x1, z1);
    const int level = storeyOf(w, prop);
    // Units standing where it goes, on its floor, are asked to step away, and it waits. (A unit beside it doesn't stop it:
    // Auto-Construct finishes corners first, so a unit isn't walled into a corner tile.)
    const int bx0 = x0, bz0 = z0, bx1 = x1, bz1 = z1;
    std::vector<ObjectId> inTheWay;
    if (!info->upperFloor) {
        for (ObjectId u : w.view<Entity, Transform>()) {
            if (w.has<Corpse>(u) || outCold(w, u) || w.has<Carried>(u) || w.has<Occupying>(u) || storeyOf(w, u) != level) continue;
            const Transform* ut = w.get<Transform>(u);
            const int ux = tileOf(ut->x), uz = tileOf(ut->z);
            if (ux >= bx0 && ux <= bx1 && uz >= bz0 && uz <= bz1) inTheWay.push_back(u);
        }
    }
    if (!inTheWay.empty()) {
        const BuildingMap& m = cachedBuildingMap(w);
        for (ObjectId u : inTheWay) {
            if (walking(w, u)) continue;
            const Transform* ut = w.get<Transform>(u);
            const int ux = tileOf(ut->x), uz = tileOf(ut->z);
            bool moved = false;
            for (int ring = 1; ring <= FOUNDATION_MAX && !moved; ++ring) {
                for (int dz = -ring; dz <= ring && !moved; ++dz) {
                    for (int dx = -ring; dx <= ring && !moved; ++dx) {
                        if (std::max(std::abs(dx), std::abs(dz)) != ring) continue;
                        const int x = ux + dx, z = uz + dz;
                        if (x >= bx0 && x <= bx1 && z >= bz0 && z <= bz1) continue;
                        if (level == 0 ? !t.walkable(x, z) : !floorWalkable(w, m, x, z, level)) continue;
                        leaveSquad(w, u);
                        w.remove<IdleSpot>(u);
                        walkSoloTo(w, t, u, Vec2{ x + 0.5f, z + 0.5f }, level);
                        moved = true;
                    }
                }
            }
        }
        if (Blueprint* bp = w.get<Blueprint>(prop)) bp->retryIn = BLOCKED_RETRY_SECONDS;
        return false;
    }
    // A foundation's ground is levelled, with the rest of its building's, before it is finished
    if (info->foundation) levelFoundationGround(w, t, prop);
    w.remove<Blueprint>(prop);
    const double tough = materialToughness(materialOf(w, prop));
    buildingTilesChanged(w, x0, z0, x1, z1);
    if (info->wallRule) {
        w.add(prop, Health{ WALL_HEALTH * tough, WALL_HEALTH * tough });
    }
    // Floors can be blown up (bombs.h): a foundation tile is as strong as a wall, an upper floor tile as a door
    if (info->foundation) w.add(prop, Health{ WALL_HEALTH * tough, WALL_HEALTH * tough });
    if (info->upperFloor) w.add(prop, Health{ DOOR_HEALTH * tough, DOOR_HEALTH * tough });
    if (info->perimeter) {
        // Ten times as strong as a wall or door; a gate is built open (its Lock is locked when it is shut)
        const double hp = (info->solid ? WALL_HEALTH : DOOR_HEALTH) * tough * PERIMETER_STRENGTH;
        w.add(prop, Health{ hp, hp });
        if (!info->solid) w.add(prop, Lock{ false, std::max(1, info->lockLevel), ownerOf(w, prop) });   // a gate is built open
    }
    if (info->tower) w.add(prop, Health{ WALL_HEALTH * 4.0, WALL_HEALTH * 4.0 });
    if (info->door) {
        // Shut, unless the plan it was put down from has it unlocked
        w.add(prop, Lock{ !w.has<StartsUnlocked>(prop), std::max(1, info->lockLevel), ownerOf(w, prop) });
        w.add(prop, Health{ DOOR_HEALTH * tough, DOOR_HEALTH * tough });
    }
    // Stairs and ladders can be broken too, by units walled in (stuck.h)
    if (info->stairs) w.add(prop, Health{ WALL_HEALTH * tough, WALL_HEALTH * tough });
    else if (info->ladder) w.add(prop, Health{ DOOR_HEALTH * tough, DOOR_HEALTH * tough });
    queueSoundFrom(w, Sfx::DoneTree, prop);
    queueLog(w, langf("MISC_BUILT", { lang(info->nameKey) }), LogKind::Other, LogWho(ownerOf(w, prop) != FACTION_PLAYER, prop));
    return true;
}

ObjectId placeFreeBlueprint(World& w, const Terrain& t, PropKind kind, float x, float z, float yaw, int owner, int storey) {
    const ObjectId e = placeBuiltProp(w, t, kind, x, z, yaw, owner, storey);
    if (Owner* own = w.get<Owner>(e)) own->faction = owner;
    else w.add(e, Owner{ owner });
    w.add(e, Blueprint{});
    w.add(e, FreeBuild{});
    return e;
}

void freeBuildSystem(World& w, Terrain& t, double gameHours) {
    for (ObjectId e : w.view<FreeBuild>()) {
        FreeBuild* fb = w.get<FreeBuild>(e);
        Blueprint* bp = w.get<Blueprint>(e);
        if (!bp) {
            w.remove<FreeBuild>(e);   // finished some other way
            continue;
        }
        fb->hours += gameHours;
        bp->progress = std::min(1.0, fb->hours / FREE_BUILD_HOURS);
        if (bp->progress >= 1.0 && bp->retryIn <= 0.0f && finishBlueprint(w, t, e)) {
            w.remove<FreeBuild>(e);
            continue;
        }
        // Held up so long that it is let go: whoever stood on it never stepped away
        if (fb->hours >= FREE_BUILD_EXPIRE_HOURS) {
            releasePropLinks(w, e);
            w.destroy(e);
        }
    }
}

bool floorTileOpen(World& w, const BuildingMap& m, int x, int z, int level) { return floorWalkable(w, m, x, z, level); }

bool blockFootprint(World& w, ObjectId e, BlockFootprint& out, bool blueprints) {
    out.tiles.clear();
    out.sight = 0.0f;
    const Prop* p = w.get<Prop>(e);
    const Transform* tr = w.get<Transform>(e);
    if (!p || !tr || w.has<Foundation>(e) || (!blueprints && w.has<Blueprint>(e)) || storeyOf(w, e) != 0) return false;
    const PropInfo& pi = propInfo(p->kind);
    if (isStairs(w, e)) {
        // Stairs' steps are walked up from their foot, not across
        int xs[4], zs[4];
        stairsTiles(w, e, xs, zs);
        for (int i = 0; i < 3; ++i) out.tiles.push_back({ xs[i], zs[i] });
        return true;
    }
    if (pi.perimeter || pi.tower) {
        // A Perimeter Wall or Watchtower closes every tile it covers; a Gate is walked through while it lets you
        if (!pi.solid && !gateShut(w, e)) return false;
        int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
        pieceTiles(w, e, x0, z0, x1, z1);
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) out.tiles.push_back({ x, z });
        }
        out.sight = SIGHT_BLOCK_PERIMETER;
        return true;
    }
    if (!pi.wallRule) return false;
    out.tiles.push_back({ tileOf(tr->x), tileOf(tr->z) });
    out.sight = FLOOR_HEIGHT;
    return true;
}

void rebuildBlocking(World& w, Terrain& t) {
    PROFILE_SCOPE("build: rebuildBlocking");
    t.clearBlocked();
    t.clearDecks();
    BlockFootprint fp;
    // Only the kinds that deck or close ground (blockFootprint says no for every other)
    forPropsOfKinds(w, closesGroundKind, [&](ObjectId e) {
        if (w.has<Blueprint>(e)) return;
        if (const Foundation* f = w.get<Foundation>(e)) {
            for (int z = f->z0; z < f->z0 + f->h; ++z) {
                for (int x = f->x0; x < f->x0 + f->w; ++x) t.setDeck(x, z, true);
            }
            return;
        }
        if (!blockFootprint(w, e, fp)) return;
        for (const auto& [x, z] : fp.tiles) {
            t.setBlocked(x, z, true);
            if (fp.sight > 0.0f) t.setSightBlock(x, z, fp.sight);
        }
    });
    t.settleBlocked();   // the navigation regions redo only the clusters where a tile ended up different
    t.prepareNav();
    w.resource<BuildingsChanged>().dirty = false;
    w.resource<BuildingsChanged>().tiles.clear();
    collapseCheck(w);
}

void buildingTilesChanged(World& w, int x0, int z0, int x1, int z1) {
    std::vector<std::pair<int, int>>& tiles = w.resource<BuildingsChanged>().tiles;
    for (int z = std::min(z0, z1); z <= std::max(z0, z1); ++z) {
        for (int x = std::min(x0, x1); x <= std::max(x0, x1); ++x) tiles.push_back({ x, z });
    }
}

namespace {
// Whether a walk from a through the rest of its waypoints passes near any of the tiles
bool routeNear(Vec2 from, const std::vector<Vec2>& waypoints, size_t next, const std::vector<std::pair<int, int>>& tiles) {
    constexpr float NEAR = 1.25f;
    auto segNear = [&](Vec2 a, Vec2 b) {
        const float dx = b.x - a.x, dz = b.z - a.z, len2 = dx * dx + dz * dz;
        for (const auto& [tx, tz] : tiles) {
            const float cx = tx + 0.5f, cz = tz + 0.5f;
            const float s = len2 > 1e-6f ? std::clamp(((cx - a.x) * dx + (cz - a.z) * dz) / len2, 0.0f, 1.0f) : 0.0f;
            const float ex = a.x + dx * s - cx, ez = a.z + dz * s - cz;
            if (ex * ex + ez * ez <= NEAR * NEAR) return true;
        }
        return false;
    };
    Vec2 at = from;
    for (size_t i = next; i < waypoints.size(); ++i) {
        if (segNear(at, waypoints[i])) return true;
        at = waypoints[i];
    }
    return false;
}
}

void refreshBuildingTiles(World& w, Terrain& t) {
    PROFILE_SCOPE("build: refreshTiles");
    BuildingsChanged& bc = w.resource<BuildingsChanged>();
    if (bc.tiles.empty()) return;
    std::vector<std::pair<int, int>> tiles;
    tiles.swap(bc.tiles);
    std::sort(tiles.begin(), tiles.end());
    tiles.erase(std::unique(tiles.begin(), tiles.end()), tiles.end());
    std::unordered_set<long long> changed;
    int x0 = tiles.front().first, x1 = x0, z0 = tiles.front().second, z1 = z0;
    for (const auto& [x, z] : tiles) {
        changed.insert(tileKey(x, z));
        t.setBlocked(x, z, false);
        t.setSightBlock(x, z, 0.0f);
        t.setDeck(x, z, false);
        x0 = std::min(x0, x); x1 = std::max(x1, x);
        z0 = std::min(z0, z); z1 = std::max(z1, z);
    }
    // Only the changed tiles are worked out again: a finished ground-floor wall closes its tile, a finished foundation
    // tile decks its own. Only the kinds that can close ground are looked at (a map has thousands of trees and boulders).
    BlockFootprint fp;
    forPropsOfKinds(w, closesGroundKind, [&](ObjectId e) {
        if (w.has<Blueprint>(e)) return;
        if (const Foundation* f = w.get<Foundation>(e)) {
            if (f->x0 > x1 || f->x0 + f->w - 1 < x0 || f->z0 > z1 || f->z0 + f->h - 1 < z0) return;
            for (const auto& [x, z] : tiles) {
                if (f->contains(x, z)) t.setDeck(x, z, true);
            }
            return;
        }
        if (!blockFootprint(w, e, fp)) return;
        for (const auto& [x, z] : fp.tiles) {
            if (!changed.count(tileKey(x, z))) continue;
            t.setBlocked(x, z, true);
            if (fp.sight > 0.0f) t.setSightBlock(x, z, fp.sight);
        }
    });
    // Walks that pass near a changed tile are planned again, around a new wall or through a gap left by a lost one
    for (ObjectId u : w.view<SoloMove, Transform>()) {
        if (w.has<Upstairs>(u) || w.has<Climbing>(u)) continue;
        SoloMove* so = w.get<SoloMove>(u);
        const Transform* ut = w.get<Transform>(u);
        if (so->next >= so->waypoints.size() || !routeNear(Vec2{ ut->x, ut->z }, so->waypoints, so->next, tiles)) continue;
        planSoloMove(w, t, u, so->waypoints.back());
    }
    for (ObjectId sq : w.view<ActiveSquad>()) {
        ActiveSquad* a = w.get<ActiveSquad>(sq);
        if (a->arrived || a->next >= a->waypoints.size() || !routeNear(Vec2{ a->cx, a->cz }, a->waypoints, a->next, tiles)) continue;
        planActiveSquad(w, t, sq, a->waypoints.back());
    }
    for (ObjectId u : w.view<ChaseRoute>()) {
        ChaseRoute* r = w.get<ChaseRoute>(u);
        r->checkIn = 0.0f;
        r->planIn = 0.0f;
        r->waypoints.clear();
        r->next = 0;
    }
    // Units on the changed tiles take its new height (onto a new deck, or down off a lost one)
    for (ObjectId u : w.view<Entity, Transform>()) {
        if (w.has<Upstairs>(u) || w.has<Carried>(u) || w.has<Occupying>(u) || w.has<Climbing>(u)) continue;
        Transform* ut = w.get<Transform>(u);
        if (changed.count(tileKey(tileOf(ut->x), tileOf(ut->z)))) ut->y = t.standHeight(ut->x, ut->z);
    }
    // So do the ground floor's props: one laid as a blueprint before its foundation was built stands on the deck once it is, and
    // comes down with it. Only the props in the prop index's cells that the changed tiles are in (and the vehicles) can be on one.
    {
        const PropIndex& ix = propIndex(w);
        std::unordered_set<long long> cellsSeen;
        auto settle = [&](ObjectId e) {
            const Prop* p = w.get<Prop>(e);
            Transform* pt = w.get<Transform>(e);
            if (!p || !pt) return;
            const PropInfo& info = propInfo(p->kind);
            if (info.foundation || info.onFoundation || w.has<Storey>(e) || w.has<Carried>(e)) return;
            if (changed.count(tileKey(tileOf(pt->x), tileOf(pt->z)))) pt->y = t.standHeight(pt->x, pt->z);
        };
        for (ObjectId e : ix.movers) settle(e);
        for (const auto& [x, z] : tiles) {
            const int cx = PropIndex::cellOf((float)x + 0.5f), cz = PropIndex::cellOf((float)z + 0.5f);
            if (!cellsSeen.insert(PropIndex::cellKey(cx, cz)).second) continue;
            if (const PropIndex::Cell* c = ix.cell(cx, cz)) {
                for (ObjectId e : c->props) settle(e);
            }
        }
    }
    collapseCheck(w);
}

WallShape wallShapeFor(int mask) {
    static const int BASE[6] = { 0, 2, 10, 6, 14, 15 };   // east; east and west; east and south; and west too; all four
    auto turn = [](int m) { return ((m << 1) | (m >> 3)) & 15; };   // north to east, east to south, and so on
    int bits = 0;
    for (int b = 0; b < 4; ++b) bits += (mask >> b) & 1;
    int shape = 0;
    if (bits == 1) shape = 1;
    else if (bits == 2) shape = (mask == 10 || mask == 5) ? 2 : 3;
    else if (bits == 3) shape = 4;
    else if (bits == 4) shape = 5;
    int m = BASE[shape];
    for (int k = 0; k < 4; ++k) {
        if (m == mask) return WallShape{ shape, -1.5707963f * (float)k };
        m = turn(m);
    }
    return WallShape{ shape, 0.0f };
}

WallShape wallShapeOf(World& w, ObjectId wall) {
    const Transform* tr = w.get<Transform>(wall);
    if (!tr) return {};
    const int x = tileOf(tr->x), z = tileOf(tr->z), level = storeyOf(w, wall);
    auto joins = [&](int nx, int nz) { return isWallOrDoor(w, groundPieceAt(w, nx, nz, level)); };
    const int mask = (joins(x, z - 1) ? 1 : 0) | (joins(x + 1, z) ? 2 : 0) | (joins(x, z + 1) ? 4 : 0) | (joins(x - 1, z) ? 8 : 0);
    return wallShapeFor(mask);
}

namespace {
int materialTier(BuildMaterial m) {
    switch (m) {
    case BuildMaterial::Stone: return 1;
    case BuildMaterial::Iron: return 2;
    case BuildMaterial::Crystal: return 3;
    default: return 0;
    }
}
}

bool canUpgradePiece(World& w, ObjectId piece) {
    const Prop* p = w.get<Prop>(piece);
    if (!p || w.has<Blueprint>(piece) || !takesMaterial(p->kind)) return false;
    const PropInfo& info = propInfo(p->kind);
    return !info.foundation && !info.upperFloor && ownerOf(w, piece) == FACTION_PLAYER && materialTier(materialOf(w, piece)) < 3;
}

std::vector<BuildMaterial> upgradesFor(World& w, ObjectId piece) {
    std::vector<BuildMaterial> out;
    if (!canUpgradePiece(w, piece)) return out;
    const int now = materialTier(materialOf(w, piece));
    for (BuildMaterial m : { BuildMaterial::Stone, BuildMaterial::Iron, BuildMaterial::Crystal }) {
        if (materialTier(m) > now) out.push_back(m);
    }
    return out;
}

void upgradePiece(World& w, ObjectId piece, BuildMaterial to) {
    if (!canUpgradePiece(w, piece) || materialTier(to) <= materialTier(materialOf(w, piece))) return;
    rebuildPieceIn(w, piece, to);
}

void rebuildPieceIn(World& w, ObjectId piece, BuildMaterial to) {
    if (!w.has<Prop>(piece) || w.has<Blueprint>(piece)) return;
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    pieceTiles(w, piece, x0, z0, x1, z1);
    w.add(piece, Material{ to });
    w.remove<Health>(piece);
    w.remove<Lock>(piece);   // a door or gate is fitted again when it is finished
    w.add(piece, Blueprint{});
    buildingTilesChanged(w, x0, z0, x1, z1);
}

bool gateShut(World& w, ObjectId gate) {
    const Prop* p = w.get<Prop>(gate);
    if (!p || w.has<Blueprint>(gate)) return false;
    const PropInfo& info = propInfo(p->kind);
    const Lock* l = w.get<Lock>(gate);
    return info.perimeter && !info.solid && l && l->locked;
}

void setGateShut(World& w, ObjectId gate, bool shut) {
    Lock* l = w.get<Lock>(gate);
    if (!l || gateShut(w, gate) == shut) return;
    // Taken off and put back, so what reads the walls (steering's tiles) sees it change
    Lock now = *l;
    now.locked = shut;
    w.remove<Lock>(gate);
    w.add(gate, now);
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    pieceTiles(w, gate, x0, z0, x1, z1);
    buildingTilesChanged(w, x0, z0, x1, z1);
}

bool doorLets(World& w, ObjectId door, ObjectId u) {
    if (w.has<Prop>(door) && propInfo(w.get<Prop>(door)->kind).perimeter && !propInfo(w.get<Prop>(door)->kind).solid) return !gateShut(w, door);
    const Lock* l = w.get<Lock>(door);
    if (!l || !l->locked || w.has<Blueprint>(door)) return true;
    const int f = factionOf(w, u);
    return f == l->faction || factionsAllied(w, f, l->faction);
}

void doorSystem(World& w, float dt) {
    PROFILE_SCOPE("build: doorSystem");
    for (ObjectId u : w.view<AtDoor>()) {
        AtDoor& at = *w.get<AtDoor>(u);
        at.since += dt;
        const Lock* l = w.get<Lock>(at.door);
        const PropInfo* info = infoOf(w, at.door);
        const bool wall = info && (info->wallRule || info->solid);   // a shut gate is picked or smashed like a locked door
        const bool barrier = wall ? w.has<Prop>(at.door) : (l && l->locked);
        if (at.since > AT_DOOR_FORGET_SECONDS || !barrier || w.has<Commandable>(u) || outCold(w, u)) {
            if (at.since > AT_DOOR_FORGET_SECONDS || !barrier) w.remove<AtDoor>(u);
            continue;
        }
        const int owner = wall ? ownerOf(w, at.door) : l->faction;
        if (owner < 0) continue;
        const bool hostile = owner == FACTION_PLAYER ? hostileToPlayer(w, u) : factionsHostile(w, factionOf(w, u), owner);
        if (!hostile) continue;
        if (const Working* wk = w.get<Working>(u); wk && wk->prop == at.door) continue;
        if (!wall && levelOf(statsOf(w, u), StatId::Lockpicking) >= l->level && !w.has<Mob>(u) &&
            !w.resource<NoLockpicking>().factions.count(factionOf(w, u))) {
            tryStartUnlock(w, u, at.door);
            continue;
        }
        Combat* c = w.get<Combat>(u);
        if (!c || c->swingLeft > 0.0f) continue;
        // A piece put down without health (laid whole, as a test or a level does) gets it the first time it is struck
        if (!w.has<Health>(at.door)) {
            const double hp = pieceDefaultHealth(w, at.door);
            w.add(at.door, Health{ hp, hp });
        }
        Health* h = w.get<Health>(at.door);
        const CombatNumbers n = numbersOf(w, u);
        c->swingLeft = n.swingTime;
        // A boss smashes a Perimeter Wall or Gate in BOSS_WALL_SECONDS of strikes, however strong, and any other piece in
        // BOSS_PIECE_SECONDS; anyone else by its attack
        const Mob* mob = w.get<Mob>(u);
        const float bossSeconds = info && info->perimeter ? BOSS_WALL_SECONDS : BOSS_PIECE_SECONDS;
        h->value -= mob && isBossMob(mob->kind) ? h->max * (double)n.swingTime / (double)bossSeconds : std::max(1.0, (double)n.attack);
        diplomatEvent(w, DiplomatEvent::Damage, factionOf(w, u), owner);
        queueSoundFrom(w, pieceHitSound(w, at.door), at.door);
        queueHitSmoke(w, at.door);
        if (h->value <= 0.0) {
            queueLog(w, langf("MISC_DOOR_SMASHED", { nameOf(w, u), info ? lang(info->nameKey) : std::string() }), LogKind::Seen, LogWho(false, u));
            const ObjectId door = at.door;
            destroyBuilding(w, door);
            for (ObjectId o : w.view<AtDoor>()) {
                if (w.get<AtDoor>(o)->door == door) w.remove<AtDoor>(o);
            }
            return;
        }
    }
}

int bedHouseOwner(World& w, ObjectId bed) {
    const Transform* tr = w.get<Transform>(bed);
    if (!tr) return -1;
    const ObjectId f = foundationAt(w, tileOf(tr->x), tileOf(tr->z));
    return f != NO_OBJECT && !w.has<Blueprint>(f) ? ownerOf(w, f) : -1;
}

bool bedOpenTo(World& w, ObjectId bed, ObjectId u) {
    if (w.has<Blueprint>(bed)) return false;
    if (w.has<BedPublic>(bed)) return true;
    const int owner = bedHouseOwner(w, bed);
    return owner < 0 || owner == factionOf(w, u);
}

bool isUpstairs(World& w, ObjectId u) { return w.has<Upstairs>(u); }

void foundationLost(World& w, ObjectId foundation) {
    const Foundation* f = w.get<Foundation>(foundation);
    if (!f) return;
    const Foundation keep = *f;
    std::vector<ObjectId> pieces;
    std::vector<std::pair<ObjectId, int>> drop;
    for (ObjectId e : w.view<Prop, Transform>()) {
        if (e == foundation) continue;
        const Transform* tr = w.get<Transform>(e);
        if (!keep.contains(tileOf(tr->x), tileOf(tr->z))) continue;
        if (propInfo(w.get<Prop>(e)->kind).onFoundation) pieces.push_back(e);
        else if (const int s = storeyOf(w, e); s > 0) drop.push_back({ e, s });
    }
    // Things lying on its upper floors come down with them
    for (ObjectId e : w.view<GroundItem, Transform>()) {
        const Transform* tr = w.get<Transform>(e);
        if (const int s = storeyOf(w, e); s > 0 && keep.contains(tileOf(tr->x), tileOf(tr->z))) drop.push_back({ e, s });
    }
    for (ObjectId e : pieces) {
        Transform at = *w.get<Transform>(e);
        // The logs brought to a piece upstairs fall to the ground, the building gone from under them
        if (const int s = storeyOf(w, e); s > 0) at.y -= propInfo(w.get<Prop>(e)->kind).upperFloor ? floorSlabHeight(s) : storeyBaseHeight(s);
        int logs = 0;
        if (const Blueprint* bp = w.get<Blueprint>(e); bp && bp->progress <= 0.0) logs = bp->supplied;
        const int material = materialItem(materialOf(w, e));
        releasePropLinks(w, e);
        w.destroy(e);
        if (logs > 0) spawnGroundItem(w, at, material, logs);
    }
    for (const auto& [e, s] : drop) {
        if (Transform* tr = w.get<Transform>(e)) tr->y -= storeyBaseHeight(s);
        w.remove<Storey>(e);
    }
    buildingTilesChanged(w, keep.x0, keep.z0, keep.x0 + keep.w - 1, keep.z0 + keep.h - 1);
}

void settleBuildingsAfterLoad(World& w, Terrain& t) {
    // Foundations from before they were laid tile by tile: one foundation tile for each tile of the rectangle
    for (ObjectId e : w.view<Foundation>()) {
        const Foundation f = *w.get<Foundation>(e);
        if (f.w * f.h <= 1) continue;
        const int owner = ownerOf(w, e);
        const BuildMaterial material = materialOf(w, e);
        const Blueprint* bp = w.get<Blueprint>(e);
        const bool planned = bp != nullptr;
        const int supplied = bp && bp->progress <= 0.0 ? bp->supplied : 0;
        const Transform at = *w.get<Transform>(e);
        for (int z = f.z0; z < f.z0 + f.h; ++z) {
            for (int x = f.x0; x < f.x0 + f.w; ++x) {
                const ObjectId n = owner >= 0 ? placeBuiltProp(w, t, PropKind::Foundation, x + 0.5f, z + 0.5f, 0.0f, owner)
                                              : makeProp(w, PropKind::Foundation, Transform{ x + 0.5f, t.heightAt(x + 0.5f, z + 0.5f), z + 0.5f });
                w.add(n, Foundation{ x, z, 1, 1 });
                if (planned) w.add(n, Blueprint{});
                if (material != BuildMaterial::Wood) w.add(n, Material{ material });
            }
        }
        if (supplied > 0) spawnGroundItem(w, at, materialItem(material), supplied);
        releasePropLinks(w, e);
        w.destroy(e);
    }
    // Where a Perimeter piece stands over ground that cannot be walked
    for (ObjectId e : w.view<Prop, Transform>()) notePerimeterGround(w, t, e);
    // The floor everything above the ground stands on, from its height
    for (ObjectId e : w.view<Prop, Transform>()) {
        const PropInfo& info = propInfo(w.get<Prop>(e)->kind);
        if (info.airship || w.has<Foundation>(e)) continue;
        Transform* tr = w.get<Transform>(e);
        const float ground = t.heightAt(tr->x, tr->z);
        const int level = storeyAtHeight(tr->y - ground);
        if (level > 0) {
            w.add(e, Storey{ level });
            // Set to its floor's height as this game spaces floors (older saves stacked them a slab short)
            tr->y = ground + (info.upperFloor ? floorSlabHeight(level) : storeyBaseHeight(level));
        } else {
            w.remove<Storey>(e);
        }
    }
    for (ObjectId e : w.view<GroundItem, Transform>()) {
        Transform* tr = w.get<Transform>(e);
        const float ground = t.heightAt(tr->x, tr->z);
        const int level = storeyAtHeight(tr->y - ground);
        if (level > 0) {
            w.add(e, Storey{ level });
            tr->y = ground + storeyBaseHeight(level);
        }
    }
    // A unit standing high on a floor without a record of it (a save from before a walkway's floor was kept, or one made mid-climb) is put back
    // on that floor from its height, rather than being found inside a wall or gate and moved off it
    {
        const BuildingMap& m = cachedBuildingMap(w);
        for (ObjectId u : w.view<Entity, Transform>()) {
            if (w.has<Upstairs>(u) || w.has<Occupying>(u) || w.has<Carried>(u) || w.has<Climbing>(u) || w.has<Mob>(u)) continue;
            const Transform* tr = w.get<Transform>(u);
            const int level = storeyAtHeight(tr->y - t.heightAt(tr->x, tr->z));
            if (level <= 0 || !mapFloorSurface(w, m, tileOf(tr->x), tileOf(tr->z), level, -1)) continue;
            w.add(u, Upstairs{ NO_OBJECT, level });
        }
    }
    for (ObjectId u : w.view<Upstairs, Transform>()) {
        const Transform* tr = w.get<Transform>(u);
        Upstairs& up = *w.get<Upstairs>(u);
        up.level = std::max(1, storeyAtHeight(tr->y - t.heightAt(tr->x, tr->z)));
        up.foundation = foundationAt(w, tileOf(tr->x), tileOf(tr->z));
    }
    // A walk up or down stairs isn't saved, so a unit saved partway is loaded standing on a step, which is no floor it can
    // walk off: it is handed to the stairs' stopped-partway check, which sets it down at the nearer end on the next step
    // of the game. Standing on the top step from the floor above is all right.
    std::vector<ObjectId> stairs;
    for (ObjectId e : w.view<Prop, Transform>()) {
        if (isStairs(w, e) && !w.has<Blueprint>(e)) stairs.push_back(e);
    }
    if (!stairs.empty()) {
        StairWalkers& sw = w.resource<StairWalkers>();
        for (ObjectId u : w.view<Entity, Transform>()) {
            if (w.has<Occupying>(u) || w.has<Carried>(u) || w.has<Climbing>(u)) continue;
            const Transform* ut = w.get<Transform>(u);
            const int ux = tileOf(ut->x), uz = tileOf(ut->z);
            const float above = ut->y - t.heightAt(ut->x, ut->z);
            const Upstairs* up = w.get<Upstairs>(u);
            for (ObjectId s : stairs) {
                const int ls = storeyOf(w, s);
                if (above < storeyBaseHeight(ls) - 0.5f || above > storeyBaseHeight(ls + 1) + 0.5f) continue;
                int xs[4], zs[4];
                stairsTiles(w, s, xs, zs);
                int step = -1;
                for (int i = 0; i < 3; ++i) {
                    if (xs[i] == ux && zs[i] == uz) step = i;
                }
                if (step < 0 || (step == 2 && up && up->level == ls + 1)) continue;
                sw.units.push_back({ u, s });
                break;
            }
        }
    }
    w.resource<BuildingsChanged>().dirty = true;
}

bool startBuildStep(World& w, Terrain& t, ObjectId u, Behaviors& b, BehaviorRule& r, ObjectId only) {
    const Transform* ut = w.get<Transform>(u);
    Inventory* inv = w.get<Inventory>(u);
    if (!ut || w.has<Mob>(u)) return false;
    const int faction = factionOf(w, u);
    // A Fortified unit builds only the Perimeter's pieces, and, once its Perimeter is secure, not while it holds a gate or a Guard Post
    // (they come first then; until the ring is whole there is nothing to keep shut, and every hand builds it). An order of yours to build
    // one blueprint is not held to that.
    const bool fortified = w.has<Fortified>(u);
    if (only == NO_OBJECT && fortified && (w.has<GateKeeper>(u) || w.has<GuardPostDuty>(u) || w.has<TowerDuty>(u)) && perimeterState(w, factionOf(w, u)) == 1) return false;
    // An NPC faction builds in the order its Build Priority rule says (Faction Rules): its Perimeter before anything else while any piece of it
    // waits to be built, or the base before the Perimeter
    bool perimeterOnly = fortified && only == NO_OBJECT, baseOnly = false;
    if (only == NO_OBJECT && faction != FACTION_PLAYER && !fortified && !factionPlayerControlled(faction)) {
        const BuildOrder order = factionRules(w, faction).buildOrder;
        if (order != BuildOrder::Balanced) {
            bool perimeter = false, other = false;
            for (ObjectId e : w.view<Blueprint, Prop>()) {
                if (ownerOf(w, e) != faction || w.get<Blueprint>(e)->ghost || w.has<Condemned>(e) || w.has<FreeBuild>(e)) continue;
                (isPerimeterWork(w, e) ? perimeter : other) = true;
            }
            perimeterOnly = order == BuildOrder::PerimeterFirst && perimeter;
            baseOnly = order == BuildOrder::BaseFirst && other;
        }
    }
    // Auto-Construct: build the nearest blueprint of its faction that has everything it needs; failing that, bring the
    // nearest one that still wants materials what it wants, carried or fetched from a store of its faction
    // Corners first: a wall or door with walls or doors (planned or built) beside it both across and along. Finished
    // before the walls either side of it, it never shuts a unit into its tile, as only a unit on a piece's own tile holds
    // it up. Nearest first among the corners, then among the rest.
    const BuildingMap& pieces = cachedBuildingMap(w);   // read only in the loop below, before anything is changed (a fresh copy here
                                                        // for every unit looking for work was a third of a big map's step at x8)
    auto corner = [&](ObjectId e) {
        const PropInfo* info = infoOf(w, e);
        if (!info || !(info->wallRule || info->door)) return false;
        const Transform* tr = w.get<Transform>(e);
        const int x = tileOf(tr->x), z = tileOf(tr->z), lv = storeyOf(w, e);
        auto wallAt = [&](int ax, int az) { return isWallOrDoor(w, mapGet(pieces.piece, levelKey(ax, az, lv))); };
        return (wallAt(x - 1, z) || wallAt(x + 1, z)) && (wallAt(x, z - 1) || wallAt(x, z + 1));
    };
    // The Build Priority rule is an order of work, not a bar to it: with nothing it can build or bring anything to of what comes first
    // (none of it in reach, or nothing to make it of), the unit looks again at all of its faction's blueprints
    const bool fortifiedOnly = fortified && only == NO_OBJECT;
    const bool byOrder = perimeterOnly != fortifiedOnly || baseOnly;
    BuildJob job;
    bool hungry = false;
    for (int pass = 0; pass < (byOrder ? 2 : 1) && job.target == NO_OBJECT; ++pass) {
        if (pass == 1) {
            perimeterOnly = fortifiedOnly;
            baseOnly = false;
        }
        std::vector<std::pair<float, ObjectId>> wanted, rest;
        for (ObjectId e : w.view<Blueprint, Prop, Transform>()) {
            // A ghost waits for its stage; nobody builds what is being pulled down
            if (only != NO_OBJECT && e != only) continue;
            if (ownerOf(w, e) != faction || w.get<Blueprint>(e)->ghost || w.has<Condemned>(e) || w.has<FreeBuild>(e)) continue;
            if (perimeterOnly && !isPerimeterWork(w, e)) continue;
            if (baseOnly && isPerimeterWork(w, e)) continue;
            const Vec2 at = approachOf(w, u, e);
            const float floors = (float)std::abs(workStorey(w, e) - storeyOf(w, u)) * 20.0f;
            const float d2 = (at.x - ut->x) * (at.x - ut->x) + (at.z - ut->z) * (at.z - ut->z) + floors * floors;
            (corner(e) ? wanted : rest).push_back({ d2, e });
        }
        // Builders are spread: a blueprint nobody else is working comes before one that has builders, the nearest first among
        // equals. The count is of live units' jobs, so a unit that dies, is ordered away, gives up or whose blueprint is gone
        // frees its claim with no clean-up.
        std::unordered_map<ObjectId, int> builders;
        for (ObjectId o : w.view<BuildJob>()) {
            const BuildJob* j = w.get<BuildJob>(o);
            if (o == u || w.has<Corpse>(o) || j->target == NO_OBJECT || !w.has<Blueprint>(j->target)) continue;
            ++builders[j->target];
        }
        auto spread = [&](const std::pair<float, ObjectId>& a, const std::pair<float, ObjectId>& b) {
            const auto ca = builders.find(a.second), cb = builders.find(b.second);
            const int na = ca == builders.end() ? 0 : ca->second, nb = cb == builders.end() ? 0 : cb->second;
            if (na != nb) return na < nb;
            return a < b;
        };
        std::sort(wanted.begin(), wanted.end(), spread);
        std::sort(rest.begin(), rest.end(), spread);
        wanted.insert(wanted.end(), rest.begin(), rest.end());
        // Blueprints on another floor than the unit's are left out when no ladders or stairs lead there (a few checks at most)
        {
            int checks = 0;
            std::vector<std::pair<float, ObjectId>> reachable;
            for (const auto& pe : wanted) {
                const int ws = workStorey(w, pe.second), us = storeyOf(w, u);
                if (ws == 0 && us == 0) {
                    reachable.push_back(pe);
                    continue;
                }
                if (gapTo(w, u, pe.second) <= BLUEPRINT_REACH) {
                    reachable.push_back(pe);
                    continue;
                }
                if (checks >= 12) continue;
                ++checks;
                Route r;
                if (planRoute(w, t, u, approachOf(w, u, pe.second), ws, r)) reachable.push_back(pe);
            }
            wanted.swap(reachable);
        }
        for (const auto& [d2, e] : wanted) {
            const Blueprint* bp = w.get<Blueprint>(e);
            if (bp->supplied < materialsNeeded(w, e) || bp->retryIn > 0.0f) continue;
            job.phase = BuildJob::Phase::Build;
            job.target = e;
            break;
        }
        if (job.target == NO_OBJECT) {
            const std::vector<Claim> claims = claimsOf(w);
            for (const auto& [d2, e] : wanted) {
                if (w.get<Blueprint>(e)->supplied >= materialsNeeded(w, e)) continue;
                hungry = true;
                const int item = materialItem(materialOf(w, e));
                if (inv && carriedCount(*inv, item) > 0) {
                    job.phase = BuildJob::Phase::Deliver;
                    job.target = e;
                    job.item = item;
                    break;
                }
                ObjectId source = NO_OBJECT;
                float sourceD2 = 0.0f;
                for (ObjectId s : w.view<Storage, Prop, Transform>()) {
                    const PropInfo& info = propInfo(w.get<Prop>(s)->kind);
                    if (info.claimsLand || info.stall || w.has<Blueprint>(s) || lockShutFor(w, claims, s, u)) continue;
                    const Transform* st = w.get<Transform>(s);
                    if (ownerOf(w, s) != faction && !claimAt(claims, st->x, st->z, faction)) continue;
                    const Storage* sto = w.get<Storage>(s);
                    if (countInSlots(sto->slots.data(), (int)sto->slots.size(), item) <= 0) continue;
                    const float sd2 = (st->x - ut->x) * (st->x - ut->x) + (st->z - ut->z) * (st->z - ut->z);
                    if (source == NO_OBJECT || sd2 < sourceD2) {
                        source = s;
                        sourceD2 = sd2;
                    }
                }
                if (source == NO_OBJECT) continue;
                job.phase = BuildJob::Phase::Fetch;
                job.target = e;
                job.source = source;
                job.item = item;
                break;
            }
        }
    }
    if (job.target == NO_OBJECT) {
        r.why = hungry ? BehaviorWait::NoLogs : BehaviorWait::NoBlueprint;
        return false;
    }
    const ObjectId target = job.target;
    r.why = BehaviorWait::None;
    clearOrdersButFight(w, u);
    w.remove<IdleSpot>(u);
    b.busy = true;
    b.step = r;
    b.stepProp = target;
    const ObjectId first = job.phase == BuildJob::Phase::Fetch ? job.source : target;
    const float reach = job.phase == BuildJob::Phase::Fetch ? PROP_REACH : BLUEPRINT_REACH;
    const float gap = job.phase == BuildJob::Phase::Fetch ? flatGap(w, u, first) : gapTo(w, u, first);
    const int storey = job.phase == BuildJob::Phase::Fetch ? storeyOf(w, first) : workStorey(w, first);
    if (gap > reach) walkSoloTo(w, t, u, job.phase == BuildJob::Phase::Fetch ? approachOf(w, u, first) : standOffOf(w, u, first), storey);
    w.add(u, job);
    return true;
}

namespace {
// The next job of a unit's order to construct this blueprint (the same jobs Auto-Construct does, kept to this one). False if there is none to
// start: the blueprint wants materials that no store of the faction has, or cannot be built just now.
bool startConstructStep(World& w, Terrain& t, ObjectId u, ObjectId blueprint) {
    Behaviors* b = w.get<Behaviors>(u);
    if (!b || !w.has<Blueprint>(blueprint)) return false;
    BehaviorRule rule;
    rule.kind = BehaviorKind::AutoConstruct;
    if (!startBuildStep(w, t, u, *b, rule, blueprint)) return false;
    // Starting the job gave up the order it was on, this one too: it is put back. It is not a step of the unit's task list, which stays
    // clear of it (hasPlayerOrder).
    b->busy = false;
    w.add(u, ConstructOrder{ blueprint });
    return true;
}
}

int issueConstructOrder(World& w, Terrain& t, const std::vector<ObjectId>& units, ObjectId blueprint) {
    int started = 0;
    for (ObjectId u : units) {
        if (w.has<Mob>(u) || !w.has<Behaviors>(u)) continue;
        if (startConstructStep(w, t, u, blueprint)) ++started;
    }
    return started;
}

void constructOrderSystem(World& w, Terrain& t, float dt) {
    PROFILE_SCOPE("build: constructOrderSystem");
    for (ObjectId u : w.view<ConstructOrder>()) {
        ConstructOrder* co = w.get<ConstructOrder>(u);
        if (!co) continue;
        if (w.has<Corpse>(u) || !w.has<Blueprint>(co->blueprint)) {
            w.remove<ConstructOrder>(u);   // it stands now, or is gone
            continue;
        }
        if (w.has<BuildJob>(u)) {
            co->idle = 0.0f;
            continue;
        }
        if (outCold(w, u) || w.has<Carried>(u)) continue;
        if (startConstructStep(w, t, u, co->blueprint)) continue;
        co = w.get<ConstructOrder>(u);
        if (!co) continue;
        co->idle += dt;
        if (co->idle >= CONSTRUCT_WAIT_SECONDS) {
            w.remove<ConstructOrder>(u);
            noteTaskFailed(w, u, lang("UILABEL_CONSTRUCT"));
        }
    }
}

void buildJobSystem(World& w, Terrain& t, float dt) {
    PROFILE_SCOPE("build: buildJobSystem");
    for (ObjectId e : w.view<Blueprint>()) {
        Blueprint* bp = w.get<Blueprint>(e);
        bp->retryIn = std::max(0.0f, bp->retryIn - dt);
    }
    for (ObjectId u : w.view<BuildJob, Transform>()) {
        BuildJob& job = *w.get<BuildJob>(u);
        const int log = job.item;
        Behaviors* b = w.get<Behaviors>(u);
        auto end = [&](float cooldown, bool keepWalk = false) {
            w.remove<BuildJob>(u);
            if (!keepWalk) {
                w.remove<SoloMove>(u);
                w.remove<Route>(u);
            }
            if (!b) return;
            const BehaviorKind kind = b->step.kind;
            b->busy = false;
            if (BehaviorRule* r = ruleOf(*b, kind)) r->cooldown = std::max(r->cooldown, cooldown);
        };
        if (!b || outCold(w, u) || w.has<Carried>(u)) {
            end(BEHAVIOR_RETRY_SECONDS);
            continue;
        }
        if (!w.has<Blueprint>(job.target)) {
            end(0.0f);
            continue;
        }
        const ObjectId goal = job.phase == BuildJob::Phase::Fetch ? job.source : job.target;
        const float reach = job.phase == BuildJob::Phase::Fetch ? PROP_REACH + 0.3f : BLUEPRINT_REACH;
        const float gap = job.phase == BuildJob::Phase::Fetch ? flatGap(w, u, goal) : gapTo(w, u, goal);
        if (gap > reach) {
            if (!walking(w, u)) {
                job.stuck += dt;
                const int storey = job.phase == BuildJob::Phase::Fetch ? storeyOf(w, goal) : workStorey(w, goal);
                if (job.stuck > BUILD_GIVE_UP_SECONDS) {
                    // An order of yours is given up by its own name; a task of the unit's list, by the behavior's
                    noteTaskFailed(w, u, w.has<ConstructOrder>(u) ? lang("UILABEL_CONSTRUCT") : behaviorName(b->step));
                    w.remove<ConstructOrder>(u);
                    end(BEHAVIOR_RETRY_SECONDS * 3.0f);
                }
                else if (job.stuck > 1.0f && job.stuck - dt <= 1.0f) walkSoloTo(w, t, u, job.phase == BuildJob::Phase::Fetch ? approachOf(w, u, goal) : standOffOf(w, u, goal), storey);
            }
            continue;
        }
        if (w.has<Climbing>(u)) continue;
        job.stuck = 0.0f;
        w.remove<SoloMove>(u);
        w.remove<Route>(u);
        Inventory* inv = w.get<Inventory>(u);
        switch (job.phase) {
        case BuildJob::Phase::Fetch: {
            Storage* s = w.get<Storage>(job.source);
            const Blueprint* bp = w.get<Blueprint>(job.target);
            if (!s || !inv) {
                end(BEHAVIOR_RETRY_SECONDS);
                break;
            }
            const ItemDef* def = findItem(log);
            const float each = def ? std::max(0.01f, def->weight) : 1.0f;
            const float spare = ENCUMBERED_SHARE * carryLimit(statsOf(w, u)) - carriedWeightOf(w, u);
            const int byWeight = std::max(0, (int)std::floor(spare / each));
            int want = std::min({ materialsNeeded(w, job.target) - bp->supplied, byWeight,
                                  slotsRoomFor(inv->slots.data(), INVENTORY_SLOTS, log) });
            // An NPC faction saving up to arm a tower guard (gates.h TowerArming): what that needs stays in its stores
            if (const int keep = armingKeeps(w, u, log); keep > 0) want = std::min(want, factionStock(w, factionOf(w, u), log) - keep);
            const int took = takeFromSlots(s->slots.data(), (int)s->slots.size(), log, std::max(0, want));
            if (took <= 0) {
                end(BEHAVIOR_RETRY_SECONDS);
                break;
            }
            addToInventory(*inv, log, took);
            queueItemMove(w, job.source, u, log, took);
            queueSoundFrom(w, Sfx::ItemMove, job.source);
            job.phase = BuildJob::Phase::Deliver;
            if (gapTo(w, u, job.target) > BLUEPRINT_REACH) walkSoloTo(w, t, u, standOffOf(w, u, job.target), workStorey(w, job.target));
            break;
        }
        case BuildJob::Phase::Deliver: {
            const int carried = inv ? carriedCount(*inv, log) : 0;
            const int took = supplyBlueprint(w, job.target, carried);
            if (took > 0) {
                takeFromSlots(inv->slots.data(), INVENTORY_SLOTS, log, took);
                queueItemMove(w, u, job.target, log, took);
                queueSoundFrom(w, Sfx::ItemMove, job.target);
            }
            end(0.0f);
            break;
        }
        case BuildJob::Phase::Build: {
            Blueprint* bp = w.get<Blueprint>(job.target);
            if (bp->supplied < materialsNeeded(w, job.target) || bp->retryIn > 0.0f) {
                end(0.0f);
                break;
            }
            // The materials brought to it are spent the moment building begins
            if (bp->progress <= 0.0) queueSoundFrom(w, Sfx::ItemMove, job.target);
            bp->progress += (double)dt * carpentryPace(w, u) / buildSecondsNeeded(w, job.target);
            if (bp->progress < 1.0) break;
            bp->progress = 1.0;
            // A unit in the way (the builder itself, too, when it stands beside it): it is asked to move, and this one
            // goes on to something else meanwhile, keeping any walk away it was just given
            const bool built = finishBlueprint(w, t, job.target);
            end(built ? 0.0f : BLOCKED_RETRY_SECONDS, !built);
            break;
        }
        }
    }
}

void buildingSystem(World& w, Terrain& t, float dt) {
    constructOrderSystem(w, t, dt);
    buildJobSystem(w, t, dt);
    climbSystem(w, t, dt);
    routeSystem(w, t, dt);
    doorSystem(w, dt);
    if (w.resource<BuildingsChanged>().dirty) rebuildBlocking(w, t);
    else refreshBuildingTiles(w, t);
}

std::vector<ObjectId> connectedBlueprints(World& w, ObjectId start) {
    std::vector<ObjectId> out;
    if (!w.has<Blueprint>(start) || !w.has<Prop>(start)) return out;
    struct Node {
        ObjectId e;
        int x0, z0, x1, z1, level;
        std::vector<long long> clusters;
    };
    const int owner = ownerOf(w, start);
    const BuildingMap& map = cachedBuildingMap(w);
    std::unordered_map<long long, long long> clusterOfTile;
    // A foundation tile's building, named by its lowest tile; -1 where there is no foundation
    auto clusterId = [&](int x, int z) -> long long {
        const long long k = tileKey(x, z);
        if (const auto it = clusterOfTile.find(k); it != clusterOfTile.end()) return it->second;
        long long id = -1;
        if (map.foundation.count(k)) {
            const std::vector<long long>& tiles = cachedBuildingTiles(w, x, z);
            if (!tiles.empty()) id = *std::min_element(tiles.begin(), tiles.end());
            for (long long tk : tiles) clusterOfTile[tk] = id;
        }
        clusterOfTile[k] = id;
        return id;
    };
    std::vector<Node> nodes;
    size_t first = 0;
    for (ObjectId e : w.view<Prop, Transform, Blueprint>()) {
        if (ownerOf(w, e) != owner) continue;
        Node n;
        n.e = e;
        const Transform* tr = w.get<Transform>(e);
        n.x0 = n.x1 = tileOf(tr->x);
        n.z0 = n.z1 = tileOf(tr->z);
        if (propInfo(w.get<Prop>(e)->kind).stairs) pieceTiles(w, e, n.x0, n.z0, n.x1, n.z1);
        n.level = storeyOf(w, e);
        for (int z = n.z0 - 1; z <= n.z1 + 1; ++z) {
            for (int x = n.x0 - 1; x <= n.x1 + 1; ++x) {
                const long long id = clusterId(x, z);
                if (id >= 0 && std::find(n.clusters.begin(), n.clusters.end(), id) == n.clusters.end()) n.clusters.push_back(id);
            }
        }
        if (e == start) first = nodes.size();
        nodes.push_back(std::move(n));
    }
    // Indexed both ways a blueprint is joined to another, so each one only looks at those it could be joined to (not every other
    // blueprint, which a big plan's hundreds of ghosts made slow): the buildings it touches, and the tiles it covers
    std::unordered_map<long long, std::vector<size_t>> byCluster, byTile;
    for (size_t i = 0; i < nodes.size(); ++i) {
        for (long long c : nodes[i].clusters) byCluster[c].push_back(i);
        for (int z = nodes[i].z0; z <= nodes[i].z1; ++z) {
            for (int x = nodes[i].x0; x <= nodes[i].x1; ++x) byTile[tileKey(x, z)].push_back(i);
        }
    }
    std::vector<char> seen(nodes.size(), 0);
    std::vector<size_t> open{ first };
    seen[first] = 1;
    auto reach = [&](size_t j) {
        if (seen[j]) return;
        seen[j] = 1;
        open.push_back(j);
    };
    std::unordered_set<long long> clustersDone;
    while (!open.empty()) {
        const size_t i = open.back();
        open.pop_back();
        out.push_back(nodes[i].e);
        const Node& a = nodes[i];
        // The same building: every blueprint of it at once, and each building only once
        for (long long c : a.clusters) {
            if (!clustersDone.insert(c).second) continue;
            for (size_t j : byCluster[c]) reach(j);
        }
        // Side by side or corner to corner, on the same floor or the one above or below
        for (int z = a.z0 - 1; z <= a.z1 + 1; ++z) {
            for (int x = a.x0 - 1; x <= a.x1 + 1; ++x) {
                const auto it = byTile.find(tileKey(x, z));
                if (it == byTile.end()) continue;
                for (size_t j : it->second) {
                    if (std::abs(a.level - nodes[j].level) <= 1) reach(j);
                }
            }
        }
    }
    return out;
}
