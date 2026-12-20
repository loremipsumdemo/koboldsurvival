#include "felling.h"
#include "profile.h"
#include "npc_builders.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <unordered_set>
#include "behavior.h"
#include "behavior_groups.h"
#include "bombs.h"
#include "build.h"
#include "building.h"
#include "building_designs.h"
#include "calendar.h"
#include "claims.h"
#include "components.h"
#include "factions.h"
#include "items.h"
#include "npc_camps.h"
#include "npc_roles.h"
#include "prop_index.h"
#include "recipes.h"
#include "rooms.h"
#include "spatial.h"
#include "systems_internal.h"
#include "trap.h"
#include <map>
#include <queue>
#include <set>

using namespace systems_detail;

namespace {
struct BuilderClock {
    float timer = 0.0f;
    double hours = 0.0;
};

// A claim whose faction builds by itself: an NPC faction's Altar claim, or yours with DEMO play on (runsByItself)
bool npcAltarClaim(World& w, const Claim& c) {
    return !c.camp && factionCanClaim(c.owner) && !isMobFaction(c.owner) && runsByItself(w, c.owner);
}

// How much of an item a faction has in its stores (its own, or in its claim)
int stockOf(World& w, const std::vector<Claim>& claims, int faction, int item) {
    int total = 0;
    for (ObjectId p : w.view<Prop, Storage>()) {
        if (w.has<Blueprint>(p) || !propOfFaction(w, claims, p, faction)) continue;
        for (const ItemStack& s : w.get<Storage>(p)->slots) {
            if (s.item > 0 && baseItemId(s.item) == item) total += s.count;
        }
    }
    return total;
}

// Whether a point is in the turned plan's box, from where it is
bool inBox(const PlanSite& s, const BuildPlan& turned, float x, float z) {
    return x >= (float)s.x && z >= (float)s.z && x < (float)(s.x + turned.w) && z < (float)(s.z + turned.d);
}

// Plans made in memory, by name: catalog buildings with no file in MAP/BLUEPRINT, and those NPC factions designed for themselves
std::map<std::string, BuildPlan>& madePlans() {
    static std::map<std::string, BuildPlan> made;
    return made;
}

// A plan by its name: a file in MAP/BLUEPRINT first, then the catalog's, then one an NPC faction designed (made from its name, once)
const BuildPlan* findPlan(const std::string& name) {
    for (const BuildPlan& p : planLibrary()) {
        if (p.name == name) return &p;
    }
    std::map<std::string, BuildPlan>& made = madePlans();
    if (const auto it = made.find(name); it != made.end()) return &it->second;
    BuildPlan plan;
    if (!catalogPlanNamed(name, plan) && !customPlanFromName(name, plan)) return nullptr;
    return &made.emplace(name, std::move(plan)).first->second;
}

// What a plan is for (planPurposeOf), worked out once for each (and again if its pieces change)
int purposeOfPlan(const BuildPlan& plan) {
    static std::map<std::string, std::pair<size_t, int>> known;   // name: pieces, purpose
    const auto it = known.find(plan.name);
    if (it != known.end() && it->second.first == plan.pieces.size()) return it->second.second;
    const int p = planPurposeOf(plan);
    known[plan.name] = { plan.pieces.size(), p };
    return p;
}

// ---- What a base needs (part 3 of docs/npc-bases-raid-mode-plan.md) ------------------------------------------------------------
struct BaseNeeds {
    int units = 0, beds = 0, slots = 0, used = 0, fortified = 0;
    bool kitchen = false, workshop = false, greatHall = false, guardhouse = false, vault = false, raided = false, craftStock = false;
};

BaseNeeds measureNeeds(World& w, const std::vector<Claim>& claims, int faction) {
    BaseNeeds n;
    for (ObjectId u : w.view<Entity, Transform>()) {
        if (!w.has<Mob>(u) && !w.has<Corpse>(u) && factionOf(w, u) == faction) ++n.units;
    }
    // Beds in rooms (under a roof, a bedroll in the open is not one), and the rooms it has
    for (const Room& r : roomsOf(w, faction)) {
        n.beds += r.beds;
        n.kitchen = n.kitchen || r.kind == RoomKind::Kitchen;
        n.workshop = n.workshop || r.kind == RoomKind::Workshop || r.kind == RoomKind::Forge;
        n.greatHall = n.greatHall || r.kind == RoomKind::GreatHall;
    }
    // The buildings laid from plans, built or under way: a Guardhouse, a Vault
    for (ObjectId e : w.view<PlanSite, Prop>()) {
        if (ownerOf(w, e) != faction) continue;
        const BuildPlan* plan = findPlan(w.get<PlanSite>(e)->plan);
        const int p = plan ? purposeOfPlan(*plan) : -1;
        n.guardhouse = n.guardhouse || p == (int)BuildingPurpose::Guardhouse;
        n.vault = n.vault || p == (int)BuildingPurpose::Vault;
    }
    // Its general stores (barrels and chests, those with a filter): how full; and whether any store of it, stockpiles too, holds
    // what a Workshop works (ore, ingots, Sulfur)
    for (ObjectId p : w.view<Prop, Storage>()) {
        if (w.has<Blueprint>(p) || !propOfFaction(w, claims, p, faction)) continue;
        const bool general = hasStoreFilter(w.get<Prop>(p)->kind);
        for (const ItemStack& s : w.get<Storage>(p)->slots) {
            if (general) ++n.slots;
            if (s.item <= 0 || s.count <= 0) continue;
            if (general) ++n.used;
            const ItemDef* d = findItem(s.item);
            n.craftStock = n.craftStock || (d && (hasTag(*d, "ore") || hasTag(*d, ITEM_TAG_IRON_ORE) || hasTag(*d, ITEM_TAG_IRON_INGOT) ||
                                                  hasTag(*d, "sulfur")));
        }
    }
    const auto& bombed = w.resource<BombedAt>().seconds;
    const auto at = bombed.find(faction);
    n.raided = at != bombed.end() && w.resource<WorldClock>().seconds - at->second <= NPC_RAIDED_HOURS * 3600.0;
    n.fortified = factionRules(w, faction).fortified;
    return n;
}

// The first need not met decides what it builds next, or -1 for nothing
int needOf(const BaseNeeds& n) {
    if (n.raided && !n.vault) return (int)BuildingPurpose::Vault;
    if (n.beds < n.units) return (int)(n.units < NPC_BARRACKS_UNITS ? BuildingPurpose::Cottage : BuildingPurpose::Barracks);
    if (!n.kitchen) return (int)BuildingPurpose::Kitchen;
    if (n.slots > 0 && n.used * 100 >= n.slots * NPC_STORES_FULL_PERCENT) return (int)BuildingPurpose::Store;
    if (n.fortified > 0 && !n.guardhouse) return (int)BuildingPurpose::Guardhouse;
    if (n.craftStock && !n.workshop) return (int)BuildingPurpose::Workshop;
    if (n.units >= NPC_GREAT_HALL_UNITS && !n.greatHall) return (int)BuildingPurpose::Hall;
    return -1;
}

std::string needsText(const BaseNeeds& n) {
    const int need = needOf(n);
    return std::string("needs ") + (need < 0 ? "nothing" : purposeName((BuildingPurpose)need)) + " (units " + std::to_string(n.units) + ", beds " +
           std::to_string(n.beds) + ", stores " + std::to_string(n.used) + "/" + std::to_string(n.slots) + (n.kitchen ? ", kitchen" : "") +
           (n.workshop ? ", workshop" : "") + (n.greatHall ? ", great hall" : "") + (n.guardhouse ? ", guardhouse" : "") + (n.vault ? ", vault" : "") +
           (n.raided ? ", raided" : "") + (n.craftStock ? ", ore in store" : "") + ")";
}

// The plans of a purpose an NPC faction may build: the files in MAP/BLUEPRINT that are for it (their NPC toggle on), and the catalog's
// buildings of it that have no file
std::vector<const BuildPlan*> plansFor(int purpose) {
    std::vector<const BuildPlan*> out;
    std::set<std::string> names;
    for (const BuildPlan& p : planLibrary()) {
        names.insert(p.name);
        if (p.npcAllowed && purposeOfPlan(p) == purpose) out.push_back(&p);
    }
    for (const CatalogBuilding& b : buildingCatalog()) {
        if ((int)b.purpose != purpose || names.count(b.name)) continue;
        if (const BuildPlan* p = findPlan(b.name)) out.push_back(p);
    }
    return out;
}

// The biggest box of tiles a building could take (both sides at least NPC_CUSTOM_LEAST): inside the circle of `room` round (cx, cz),
// off the Perimeter's reserve, a tile clear of every foundation, on walkable ground with no prop on it (as checkFoundation asks: a
// tree, a boulder, a bedroll; a Perimeter piece or tower on every tile it covers). Corner and size in tiles.
bool largestFreeBox(World& w, const Terrain& t, const BuildingMap& map, const std::unordered_set<long long>& reserve, float cx, float cz, float room,
                    int& bx, int& bz, int& bw, int& bd) {
    const int x0 = (int)std::floor(cx - room), z0 = (int)std::floor(cz - room);
    const int W = (int)std::ceil(cx + room) - x0, D = (int)std::ceil(cz + room) - z0;
    if (W <= 0 || D <= 0) return false;
    std::unordered_set<long long> props;
    {
        std::vector<ObjectId> near;
        propsInRange(w, cx, cz, room + 2.0f, near);
        for (ObjectId e : near) {
            const Prop* p = w.get<Prop>(e);
            const Transform* tr = w.get<Transform>(e);
            if (!p || !tr || storeyOf(w, e) != 0) continue;
            const PropInfo& info = propInfo(p->kind);
            if (info.airship || info.foundation) continue;
            if (info.perimeter || info.tower) {
                int px0 = 0, pz0 = 0, px1 = 0, pz1 = 0;
                pieceTiles(w, e, px0, pz0, px1, pz1);
                for (int z = pz0; z <= pz1; ++z)
                    for (int x = px0; x <= px1; ++x) props.insert(tileKey(x, z));
                continue;
            }
            props.insert(tileKey(tileOf(tr->x), tileOf(tr->z)));
        }
    }
    auto free = [&](int x, int z) {
        for (int k = 0; k < 4; ++k) {
            const float qx = (float)(x + (k & 1)), qz = (float)(z + (k >> 1));
            if ((qx - cx) * (qx - cx) + (qz - cz) * (qz - cz) > room * room) return false;
        }
        if (reserve.count(tileKey(x, z)) || props.count(tileKey(x, z)) || !t.walkable(x, z)) return false;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx)
                if (map.foundation.count(tileKey(x + dx, z + dz))) return false;
        return true;
    };
    // Row by row, each column's run of free tiles up to this row; the biggest rectangle under that skyline, by a stack
    std::vector<int> run((size_t)W, 0);
    int best = 0;
    for (int j = 0; j < D; ++j) {
        for (int i = 0; i < W; ++i) run[(size_t)i] = free(x0 + i, z0 + j) ? run[(size_t)i] + 1 : 0;
        std::vector<int> stack;
        for (int i = 0; i <= W; ++i) {
            const int h = i < W ? run[(size_t)i] : 0;
            while (!stack.empty() && run[(size_t)stack.back()] >= h) {
                const int top = run[(size_t)stack.back()];
                stack.pop_back();
                const int left = stack.empty() ? 0 : stack.back() + 1, width = i - left;
                if (top >= NPC_CUSTOM_LEAST && width >= NPC_CUSTOM_LEAST && top * width > best) {
                    best = top * width;
                    bx = x0 + left;
                    bz = z0 + j - top + 1;
                    bw = width;
                    bd = top;
                }
            }
            stack.push_back(i);
        }
    }
    return best > 0;
}

BuildMaterial tougherThan(BuildMaterial m) {
    return m == BuildMaterial::Wood ? BuildMaterial::Stone : m == BuildMaterial::Stone ? BuildMaterial::Iron : m;
}

// A finished NPC building's pieces that are gone (Bombs, blows) laid again as blueprints for its builders: its foundation, then each
// storey's walls, doors and ladders, then the floor over them. A ground-floor wall or door on its outside comes back one material
// tougher while the stock lasts (NPC_HARDEN_STOCK of it), and a Trap goes on the tile inside it if none is there. At most `most`.
int repairSite(World& w, const Terrain& t, const BuildingMap& map, const PlanSite& site, const BuildPlan& turned, int faction, int most) {
    const std::vector<bool> foot = planFootprint(turned);
    auto inFoot = [&](int i, int j) { return i >= 0 && j >= 0 && i < turned.w && j < turned.d && foot[(size_t)(i + j * turned.w)]; };
    std::vector<std::pair<int, size_t>> gone;
    for (size_t k = 0; k < turned.pieces.size(); ++k) {
        const PlanPiece& p = turned.pieces[k];
        const PropInfo& info = propInfo(p.kind);
        const int tx = site.x + (int)std::floor(p.x), tz = site.z + (int)std::floor(p.z);
        int rank = -1;
        bool there = true;
        if (info.foundation) {
            rank = 0;
            there = map.foundation.count(tileKey(tx, tz)) > 0;
        } else if (info.upperFloor) {
            rank = p.level * 10 + 5;
            there = map.floor.count(levelKey(tx, tz, p.level + 1)) > 0;
        } else if (info.wallRule || info.door || info.ladder || info.stairs) {
            rank = p.level * 10 + (info.door ? 2 : info.wallRule ? 1 : 3);
            there = map.piece.count(levelKey(tx, tz, p.level)) > 0;
        }
        if (rank >= 0 && !there) gone.push_back({ rank, k });
    }
    std::sort(gone.begin(), gone.end());
    int laid = 0;
    const BuildMaterial own = (BuildMaterial)site.material;
    for (const auto& [rank, k] : gone) {
        if (laid >= most) break;
        const PlanPiece& p = turned.pieces[k];
        const PropInfo& info = propInfo(p.kind);
        const int i = (int)std::floor(p.x), j = (int)std::floor(p.z);
        // On the outside: a side of it off the foundation (then the tile opposite is inside)
        int outside = -1;
        const int sx[4] = { 1, -1, 0, 0 }, sz[4] = { 0, 0, 1, -1 };
        for (int s = 0; s < 4 && outside < 0 && p.level == 0 && (info.wallRule || info.door); ++s) {
            if (!inFoot(i + sx[s], j + sz[s])) outside = s;
        }
        BuildMaterial m = own;
        if (const BuildMaterial tough = tougherThan(own); outside >= 0 && tough != own && factionStock(w, faction, materialItem(tough)) >= NPC_HARDEN_STOCK) {
            m = tough;
        }
        if (info.foundation) {   // a foundation tile by the game's own foundation rule (it joins the tiles still there)
            const int tx = site.x + i, tz = site.z + j;
            if (checkFoundation(w, t, tx, tz, tx, tz, faction) != PieceCheck::Ok || placeFoundation(w, t, tx, tz, tx, tz, faction, own) == NO_OBJECT) continue;
            ++laid;
            continue;
        }
        if (placePlanPiece(w, t, p, site.x, site.z, faction, m) == NO_OBJECT) continue;
        ++laid;
        const int ix = i - (outside >= 0 ? sx[outside] : 0), iz = j - (outside >= 0 ? sz[outside] : 0);
        if (outside < 0 || !inFoot(ix, iz)) continue;
        const float cx = (float)(site.x + ix) + 0.5f, cz = (float)(site.z + iz) + 0.5f;
        bool trapped = false;
        for (ObjectId e : propsOfKind(w, trapKind())) {
            const Transform* tr = w.get<Transform>(e);
            trapped = trapped || (tr && std::abs(tr->x - cx) < 0.5f && std::abs(tr->z - cz) < 0.5f && storeyOf(w, e) == 0);
        }
        if (!trapped) placeCostedProp(w, t, trapKind(), cx, cz, 0.0f, faction, 0);
    }
    return laid;
}

// Whether a ghost may become a blueprint now: a piece on an upper floor needs that floor built under it
bool ghostReady(World& w, ObjectId g, int faction) {
    const Prop* p = w.get<Prop>(g);
    const Transform* tr = w.get<Transform>(g);
    if (!p || !tr) return false;
    const int level = storeyOf(w, g);
    if (level <= 0 || propInfo(p->kind).upperFloor) return true;
    return floorSurfaceAt(w, (int)std::floor(tr->x), (int)std::floor(tr->z), level, faction);
}

// A faction's building material in store
struct MaterialStock {
    int wood = 0, stone = 0, iron = 0;
    int of(BuildMaterial m) const { return m == BuildMaterial::Wood ? wood : m == BuildMaterial::Stone ? stone : m == BuildMaterial::Iron ? iron : 0; }
    // Whether it pays for a plan in this material: its pieces, and in wood the Wood Logs of its props too (in stone or metal the
    // shell goes up while the props wait for logs)
    bool covers(const PlanCost& cost, BuildMaterial m) const { return of(m) >= cost.material + (m == BuildMaterial::Wood ? cost.logs : 0); }
    bool pays(const PlanCost& cost) const { return covers(cost, BuildMaterial::Wood) || covers(cost, BuildMaterial::Stone); }
};

// The material a plan is laid in: the one wanted if the stores pay for it; else the first they pay for of wood and stone (of stone,
// metal and wood for a Vault or Guardhouse: metal is otherwise kept for the forge, used on a plain building only at the metal step);
// else wood or stone, whichever there is more of, the rest gathered as it is built. So a faction out of wood with stone in store
// builds in stone.
BuildMaterial affordableMaterial(const PlanCost& cost, BuildMaterial wanted, bool toughFirst, const MaterialStock& stock) {
    if (stock.covers(cost, wanted)) return wanted;
    static const BuildMaterial plain[3] = { BuildMaterial::Wood, BuildMaterial::Stone, BuildMaterial::Stone };
    static const BuildMaterial tough[3] = { BuildMaterial::Stone, BuildMaterial::Iron, BuildMaterial::Wood };
    const BuildMaterial* order = toughFirst ? tough : plain;
    for (int k = 0; k < 3; ++k) {
        if (stock.covers(cost, order[k])) return order[k];
    }
    return stock.stone > stock.wood ? BuildMaterial::Stone : BuildMaterial::Wood;
}

// Factions that found no room for the building they need, and the game hours until they look again. Not saved (after a load they
// look at once).
struct NpcBuildRetry {
    std::unordered_map<int, double> hours;
};
constexpr double NPC_RETRY_HOURS = 1.0;

// Where a site's building stands, for the ghosts that no site owns
struct SiteBox {
    int faction, x, z, w, d;
};

// ---- The Perimeter, looked at once a game day --------------------------------------------------------------------------------
struct PerimeterDays {
    std::unordered_map<int, double> since;   // faction -> game hours since it last looked
    std::unordered_map<int, int> said;       // faction -> what was last said of its Perimeter: 1 secure, 2 exposed
};

constexpr double PERIMETER_LOOK_HOURS = 1.0;   // looked at once an in-game hour once it is secure
constexpr double PERIMETER_LOOK_HOURS_OPEN = 0.25;   // and every quarter hour while it is not: its builders finish what was laid well within
                                                    // an hour (16 pieces), and stood idle waiting for more
constexpr float PERIMETER_MIN_RADIUS = 10.0f;   // a claim this small or smaller has no Perimeter
constexpr int PERIMETER_MOST_LAID = 24;         // pieces laid in one look
constexpr float PERIMETER_EXPAND = 8.0f;        // a claim this much bigger than its finished ring gets another
constexpr int PERIMETER_MOST_PENDING = 16;      // Perimeter blueprints waiting to be built at once
constexpr int PERIMETER_LOW_WOOD_PIECES = 4;    // wood in store for fewer pieces than this, and stone in store: it builds in stone
// The defences laid once a ring is whole, built, gated and secure (layDefences)
constexpr int DEFENCE_MOST_PENDING = 2;         // defence blueprints waiting to be built at once
constexpr float GATE_POST_IN = 3.0f;            // a Gate's Guard Post: this far inside the Gate,
constexpr float GATE_POST_SIDE = 3.0f;          // and this far to one side of its middle, clear of the way through

struct RingCell {
    int i, j;      // the cell, in 2 by 2 tiles from the Altar
    int dx, dz;    // the way it faces: out
    bool corner;   // no open side, only an open diagonal
};

// The ring of cells round an Altar: a cell counts if its farthest corner is inside the radius, the ones joined to the middle are
// filled, and the ring is every filled cell with an unfilled one among its eight neighbours. A ring cell faces the open side that
// points furthest from the middle (a corner, the two sides that make up its open diagonal).
// The filled cells of a ring's radius, as a grid of yes and no with a cell to spare all round. A cell counts if its farthest corner is
// inside the radius, and every such cell is joined to the middle (the cell next to it toward the middle is nearer, so it counts too):
// the filled cells are exactly the ones that count, and need no flood to find. Both perimeterRing and activeRing read their rings from
// this, so they always agree.
struct RingGrid {
    int reach = 0, side = 0;
    std::vector<char> cells;
    // False for a radius that has no ring
    bool fill(float claimRadius) {
        const float rc = (claimRadius - 3.0f) * 0.5f;
        if (claimRadius <= PERIMETER_MIN_RADIUS || rc < 1.0f) return false;
        reach = (int)std::floor(rc) + 1;   // no cell this far out counts
        side = 2 * reach + 3;
        cells.assign((size_t)side * side, 0);
        for (int i = -reach; i <= reach; ++i) {
            for (int j = -reach; j <= reach; ++j) {
                const float a = (float)std::abs(i) + 0.5f, b = (float)std::abs(j) + 0.5f;
                cells[index(i, j)] = a * a + b * b <= rc * rc ? 1 : 0;
            }
        }
        return true;
    }
    size_t index(int i, int j) const { return (size_t)(i + reach + 1) * (size_t)side + (size_t)(j + reach + 1); }
    bool filled(int i, int j) const { return cells[index(i, j)] != 0; }
    // A filled cell with an unfilled one among its eight neighbours
    bool onRing(int i, int j) const {
        if (!filled(i, j)) return false;
        for (int a = -1; a <= 1; ++a) {
            for (int b = -1; b <= 1; ++b) {
                if (!filled(i + a, j + b)) return true;
            }
        }
        return false;
    }
};

std::vector<RingCell> perimeterRing(float claimRadius) {
    std::vector<RingCell> ring;
    RingGrid grid;
    if (!grid.fill(claimRadius)) return ring;
    const int N4[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    // In the order of i, then j: the order the pieces are laid in
    for (int i = -grid.reach; i <= grid.reach; ++i) {
        for (int j = -grid.reach; j <= grid.reach; ++j) {
            if (!grid.onRing(i, j)) continue;
            std::vector<std::pair<int, int>> cand;
            for (const auto& d : N4) {
                if (!grid.filled(i + d[0], j + d[1])) cand.push_back({ d[0], d[1] });
            }
            const bool corner = cand.empty();
            if (corner) {
                for (int a = -1; a <= 1; a += 2) {
                    for (int b = -1; b <= 1; b += 2) {
                        if (!grid.filled(i + a, j + b)) {
                            cand.push_back({ a, 0 });
                            cand.push_back({ 0, b });
                        }
                    }
                }
            }
            std::pair<int, int> best = cand.front();
            int bestV = -(1 << 20);
            for (const auto& c : cand) {
                const int v = c.first * i + c.second * j;
                if (v > bestV) {
                    bestV = v;
                    best = c;
                }
            }
            ring.push_back(RingCell{ i, j, best.first, best.second, corner });
        }
    }
    return ring;
}

// The way a facing (dx, dz) is turned, as the placement turns a piece (STAIRS_DX, STAIRS_DZ)
float facingYaw(int dx, int dz) {
    for (int d = 0; d < 4; ++d) {
        if (STAIRS_DX[d] == dx && STAIRS_DZ[d] == dz) return (float)d * 1.5707963f;
    }
    return 0.0f;
}

// Whether a prop may be cleared from a Perimeter's way: nothing of anyone's building, nothing of another faction's
bool clearable(World& w, ObjectId p, int faction) {
    if (w.has<Blueprint>(p) || w.has<Foundation>(p)) return false;
    const PropInfo& info = propInfo(w.get<Prop>(p)->kind);
    if (info.foundation || info.wallRule || info.door || info.perimeter || info.tower || info.claimsLand || info.upperFloor || info.stairs ||
        info.ladder || info.onFoundation) {
        return false;
    }
    if (!breakableKind(w.get<Prop>(p)->kind)) return false;
    const Owner* o = w.get<Owner>(p);
    return !o || o->faction == faction;
}

// Where a ring cell's piece stands, snapped as the placement snaps it
void cellSpot(PropKind kind, float ax, float az, const RingCell& cell, float& x, float& z) {
    snapBuildSpot(kind, ax + 2.0f * cell.i, az + 2.0f * cell.j, x, z);
}

PropKind perimeterKind(bool wall) {
    PropKind out = PropKind::Wagon;
    for (int k = 0; k < propKindCount(); ++k) {
        const PropInfo& info = propInfo((PropKind)k);
        if (info.perimeter && info.solid == wall) out = (PropKind)k;
    }
    return out;
}

// Whether any tile of the 2 by 2 piece at a ring spot is covered
bool cellCovered(const std::set<long long>& covered, float x, float z) {
    const int bx = (int)std::floor(x - 0.5f), bz = (int)std::floor(z - 0.5f);
    return covered.count(tileKey(bx, bz)) || covered.count(tileKey(bx + 1, bz)) || covered.count(tileKey(bx, bz + 1)) ||
           covered.count(tileKey(bx + 1, bz + 1));
}

// The tiles of every Perimeter piece a faction has, built or laid
std::set<long long> perimeterCovered(World& w, int owner, float cx, float cz, float claimRadius) {
    std::set<long long> covered;
    // Its pieces stand on the ring inside the claim: only the props round the claim need looking at (prop_index.h)
    std::vector<ObjectId> nearby;
    propsNear(w, cx, cz, claimRadius + propIndex(w).widestReach + 2.0f, nearby);
    for (ObjectId p : nearby) {
        const Prop* pp = w.get<Prop>(p);
        const PropInfo& info = propInfo(pp->kind);
        if (!info.perimeter || ownerOf(w, p) != owner) continue;
        const Transform* tr = w.get<Transform>(p);
        int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
        propTileRect(info, tr->x, tr->z, pp->yaw, x0, z0, x1, z1);
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) covered.insert(tileKey(x, z));
        }
    }
    return covered;
}

// The ring a faction is working on, worked out from what it has laid (nothing is remembered): of the rings the claim's radius or
// any smaller one makes, the one most of whose cells have a piece, the biggest of equals. With nothing laid, the claim's own.
float activeRing(const std::set<long long>& covered, float cx, float cz, float claimRadius) {
    if (covered.empty() || claimRadius <= PERIMETER_MIN_RADIUS) return claimRadius;
    const PropKind wall = perimeterKind(true);
    float ax = 0.0f, az = 0.0f;
    snapBuildSpot(wall, cx, cz, ax, az);
    float best = claimRadius;
    int bestN = 0;
    // Every ring takes its cells from the same lattice round the Altar, so whether a cell's piece has a tile covered is asked once a
    // cell (when a ring first has it), and each ring is counted off the grid of its radius. This used to make each ring's whole list
    // of cells afresh and ask about every one of them, for a few hundred radii: tens of milliseconds a faction, every game hour.
    RingGrid grid;
    if (!grid.fill(claimRadius)) return best;   // the widest ring: no narrower one reaches further out
    const int reach = grid.reach, side = 2 * reach + 1;
    std::vector<signed char> cover((size_t)side * side, (signed char)-1);   // -1 not asked yet
    auto coveredCell = [&](int i, int j) {
        signed char& c = cover[(size_t)(i + reach) * side + (size_t)(j + reach)];
        if (c < 0) {
            float x = 0.0f, z = 0.0f;
            cellSpot(wall, ax, az, RingCell{ i, j, 0, 0, false }, x, z);
            c = cellCovered(covered, x, z) ? 1 : 0;
        }
        return c != 0;
    };
    for (float p = claimRadius; p > PERIMETER_MIN_RADIUS + 1.0f; p -= 0.25f) {
        int n = 0;
        if (grid.fill(p)) {
            for (int i = -grid.reach; i <= grid.reach; ++i) {
                for (int j = -grid.reach; j <= grid.reach; ++j) {
                    if (grid.onRing(i, j) && coveredCell(i, j)) ++n;
                }
            }
        }
        if (n > bestN) {
            bestN = n;
            best = p;
        }
    }
    return best;
}

// The tiles a faction's new buildings keep out of: the ring its Perimeter would stand on, and a tile round it (a Perimeter piece
// may not touch a foundation). Nothing for a claim of 10 radius or less.
std::unordered_set<long long> perimeterReserve(float cx, float cz, float radius, float other) {
    std::unordered_set<long long> out;
    const PropKind wall = perimeterKind(true);
    float ax = 0.0f, az = 0.0f;
    snapBuildSpot(wall, cx, cz, ax, az);
    for (const float r : { radius, other }) {
        for (const RingCell& cell : perimeterRing(r)) {
            float x = 0.0f, z = 0.0f;
            cellSpot(wall, ax, az, cell, x, z);
            const int bx = (int)std::floor(x - 0.5f), bz = (int)std::floor(z - 0.5f);
            for (int tz = bz - 1; tz <= bz + 2; ++tz) {
                for (int tx = bx - 1; tx <= bx + 2; ++tx) out.insert(tileKey(tx, tz));
            }
        }
    }
    return out;
}

// A blueprint of a kind laid where the rules allow, after clearing any breakable props that are all that is in the way
ObjectId placeClearing(World& w, Terrain& t, const std::vector<Claim>& claims, int owner, PropKind kind, float x, float z, float yaw) {
    BuildCheck check = checkBuildSpot(w, t, kind, x, z, 0, owner, &claims, yaw);
    if (check == BuildCheck::Blocked) {
        int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
        propTileRect(propInfo(kind), x, z, yaw, x0, z0, x1, z1);
        std::vector<ObjectId> away, nearby;
        bool marked = false;
        propsNear(w, x, z, (float)std::max(x1 - x0, z1 - z0) + 2.0f + propIndex(w).widestReach, nearby);
        for (ObjectId p : nearby) {
            // What the check found in the way: any prop whose footprint overlaps (a tree's is wider than its tile)
            if (!propInTheWay(w, kind, x, z, yaw, 0, p)) continue;
            // A tree or stump is marked for the citizens to clear (felling.h), and the piece waits for its ground
            if (markedNotBroken(w.get<Prop>(p)->kind)) marked = markToFell(w, p, owner, true) || marked;
            else if (clearable(w, p, owner)) away.push_back(p);
        }
        for (ObjectId p : away) {
            releasePropLinks(w, p);
            w.destroy(p);
        }
        if (marked) return NO_OBJECT;
        if (!away.empty()) check = checkBuildSpot(w, t, kind, x, z, 0, owner, &claims, yaw);
    }
    return check == BuildCheck::Ok ? placeCostedProp(w, t, kind, x, z, yaw, owner) : NO_OBJECT;
}

PropKind slopeKind() {
    PropKind out = PropKind::Wagon;
    for (int k = 0; k < propKindCount(); ++k) {
        if (propInfo((PropKind)k).slope) out = (PropKind)k;
    }
    return out;
}


// A faction keeps a Slope up to the wall top at the east-most, west-most, north-most and south-most of its Perimeter Walls that
// can still be reached from inside: the Slope's top beside a tile of the wall's inner (back) row, rising toward the wall. If it has
// more than four Slopes, those that are not at one of those four places are pulled down.
void slopeUpkeep(World& w, Terrain& t, const std::vector<Claim>& claims, const Claim& c) {
    const PropKind slope = slopeKind();
    if (!propInfo(slope).slope) return;
    struct Wall {
        float x, z;
        int d;
    };
    std::vector<Wall> walls;
    struct Existing {
        ObjectId e;
        float x, z;
        int d;
    };
    std::vector<Existing> have;
    // Its walls and Slopes stand inside the claim: only the props round it need looking at (prop_index.h)
    std::vector<ObjectId> nearby;
    propsNear(w, c.x, c.z, c.radius + propIndex(w).widestReach + 2.0f, nearby);
    for (ObjectId p : nearby) {
        if (!w.has<Prop>(p) || ownerOf(w, p) != c.owner) continue;
        const Prop* pp = w.get<Prop>(p);
        const PropInfo& info = propInfo(pp->kind);
        const Transform* tr = w.get<Transform>(p);
        if (info.perimeter && info.solid && !w.has<Blueprint>(p)) walls.push_back(Wall{ tr->x, tr->z, dirOfYaw(pp->yaw) });
        else if (info.slope) have.push_back(Existing{ p, tr->x, tr->z, dirOfYaw(pp->yaw) });
    }
    if (walls.empty()) return;
    std::vector<bool> keep(have.size(), false);
    auto existingAt = [&](float x, float z, int d) {
        for (size_t i = 0; i < have.size(); ++i) {
            if (have[i].d == d && std::abs(have[i].x - x) < 0.6f && std::abs(have[i].z - z) < 0.6f) {
                keep[i] = true;
                return true;
            }
        }
        return false;
    };
    for (int side = 0; side < 4; ++side) {
        std::vector<const Wall*> order;
        // The walls on that side of the claim's middle, nearest first to the point on the claim's edge in that direction: the
        // far-out ones that are also the most in line with it. Each is tried until a Slope fits (breakable props are cleared).
        const float tipX = c.x + (side == 0 ? c.radius : side == 1 ? -c.radius : 0.0f);
        const float tipZ = c.z + (side == 3 ? c.radius : side == 2 ? -c.radius : 0.0f);
        for (const Wall& wl : walls) {
            const bool onSide = side == 0 ? wl.x > c.x : side == 1 ? wl.x < c.x : side == 2 ? wl.z < c.z : wl.z > c.z;
            if (onSide) order.push_back(&wl);
        }
        std::sort(order.begin(), order.end(), [&](const Wall* a, const Wall* b) {
            return distSq(a->x, a->z, tipX, tipZ) < distSq(b->x, b->z, tipX, tipZ);
        });
        bool done = false;
        for (const Wall* wl : order) {
            if (done) break;
            const int fx = STAIRS_DX[wl->d], fz = STAIRS_DZ[wl->d];
            const int bx = (int)std::floor(wl->x - 0.5f), bz = (int)std::floor(wl->z - 0.5f);
            for (int a = 0; a < 2 && !done; ++a) {
                for (int b = 0; b < 2 && !done; ++b) {
                    const float relX = bx + a + 0.5f - wl->x, relZ = bz + b + 0.5f - wl->z;
                    if (relX * fx + relZ * fz >= 0.0f) continue;   // not on the wall's inner (back) row
                    const float x = (float)(bx + a - 2 * fx) + 0.5f, z = (float)(bz + b - 2 * fz) + 0.5f;   // middle of the three tiles
                    const float yaw = (float)wl->d * 1.5707963f;
                    if (existingAt(x, z, wl->d)) {
                        done = true;
                    } else if (const ObjectId e = placeClearing(w, t, claims, c.owner, slope, x, z, yaw); e != NO_OBJECT) {
                        if (takesMaterial(slope)) w.add(e, Material{ BuildMaterial::Wood });
                        done = true;
                    }
                }
            }
        }
    }
    if (have.size() > 4) {
        for (size_t i = 0; i < have.size(); ++i) {
            if (!keep[i] && w.has<Prop>(have[i].e)) destroyBuilding(w, have[i].e);
        }
    }
}

PropKind towerKind() {
    PropKind out = PropKind::Wagon;
    for (int k = 0; k < propKindCount(); ++k) {
        if (propInfo((PropKind)k).tower) out = (PropKind)k;
    }
    return out;
}

// A faction's defences, laid once its ring is whole, built, gated and secure: a Guard Post just inside each Gate, to one side of the
// way through; a Watchtower just inside each of the ring's four diagonal corners, where it overlooks two runs of wall, and a Guard Post
// at its foot. Its Fortified man them (gates.h: the posts, and the towers for those that shoot). At most DEFENCE_MOST_PENDING wait to be
// built at once. place lays a piece as the ring's own are laid, clearing what is in its way. Nothing is remembered: one lost is laid
// again at the next look.
void layDefences(World& w, const Claim& c, const std::vector<RingCell>& ring, float ax, float az, const std::vector<ObjectId>& gates,
                 const std::vector<ObjectId>& nearby, const std::function<bool(PropKind, float, float, float)>& place) {
    PropKind postKind = PropKind::Wagon;
    const bool posts = propKindNamed("GuardPost", postKind);
    const PropKind tower = towerKind();
    const bool towers = propInfo(tower).tower;
    // What it has of them already, and how many of those wait to be built
    int pending = 0;
    std::vector<std::pair<PropKind, Vec2>> have;
    for (ObjectId p : nearby) {
        const Prop* pp = w.get<Prop>(p);
        if (!pp || ownerOf(w, p) != c.owner) continue;
        if (!(posts && pp->kind == postKind) && !(towers && pp->kind == tower)) continue;
        const Transform* tr = w.get<Transform>(p);
        have.push_back({ pp->kind, Vec2{ tr->x, tr->z } });
        if (w.has<Blueprint>(p)) ++pending;
    }
    auto haveNear = [&](PropKind kind, float x, float z, float reach) -> const Vec2* {
        for (const auto& [k, at] : have) {
            if (k == kind && std::abs(at.x - x) <= reach && std::abs(at.z - z) <= reach) return &at;
        }
        return nullptr;
    };
    // Lays one at (x, z), snapped, unless one is there already; false if it could not
    auto lay = [&](PropKind kind, float x, float z, float yaw, Vec2* at = nullptr) {
        float sx = 0.0f, sz = 0.0f;
        snapBuildSpot(kind, x, z, sx, sz);
        if (at) *at = Vec2{ sx, sz };
        if (haveNear(kind, sx, sz, 1.5f)) return true;
        if (pending >= DEFENCE_MOST_PENDING || !place(kind, sx, sz, yaw)) return false;
        have.push_back({ kind, Vec2{ sx, sz } });
        ++pending;
        return true;
    };
    if (posts) {
        for (ObjectId g : gates) {
            const Transform* gt = w.get<Transform>(g);
            const Prop* gp = w.get<Prop>(g);
            if (!gt || !gp) continue;
            const int d = dirOfYaw(gp->yaw);
            const float fx = (float)STAIRS_DX[d], fz = (float)STAIRS_DZ[d];   // out through the Gate
            for (const float side : { GATE_POST_SIDE, -GATE_POST_SIDE }) {
                if (lay(postKind, gt->x - fx * GATE_POST_IN - fz * side, gt->z - fz * GATE_POST_IN + fx * side, gp->yaw)) break;
            }
        }
    }
    if (!towers) return;
    for (const int sx : { 1, -1 }) {
        for (const int sz : { 1, -1 }) {
            // The ring's cell furthest out that way, and the tower a cell or two in from it along the diagonal
            const RingCell* far = nullptr;
            for (const RingCell& cell : ring) {
                if (!far || sx * cell.i + sz * cell.j > sx * far->i + sz * far->j) far = &cell;
            }
            if (!far) continue;
            Vec2 spots[2];
            for (int in = 1; in <= 2; ++in) {
                float x = 0.0f, z = 0.0f;
                cellSpot(tower, ax, az, RingCell{ far->i - sx * in, far->j - sz * in, far->dx, far->dz, false }, x, z);
                spots[in - 1] = Vec2{ x, z };
            }
            Vec2 at{ 0.0f, 0.0f };
            if (const Vec2* there = haveNear(tower, spots[0].x, spots[0].z, 4.5f)) {
                at = *there;
            } else {
                bool laid = false;
                for (const Vec2& s : spots) {
                    if ((laid = lay(tower, s.x, s.z, facingYaw(far->dx, far->dz), &at))) break;
                }
                if (!laid) continue;
            }
            if (posts) lay(postKind, at.x - sx * 2.0f, at.z - sz * 2.0f, 0.0f);
        }
    }
}

// What each faction's Perimeter pieces were as last looked at, so that a piece added, finished or taken away (any prop with the perimeter_part tag) is
// seen at once rather than at the next hour
struct PerimeterWatch {
    std::uint64_t props = 0, blueprints = 0;
    std::unordered_map<int, unsigned long long> pieces;   // faction -> a sum over its finished pieces
};

void perimeterHour(World& w, Terrain& t, const std::vector<Claim>& claims, double hours) {
    {
        PerimeterWatch& watch = w.resource<PerimeterWatch>();
        if (watch.props != w.revision<Prop>() || watch.blueprints != w.revision<Blueprint>()) {
            watch.props = w.revision<Prop>();
            watch.blueprints = w.revision<Blueprint>();
            std::unordered_map<int, unsigned long long> now;
            for (ObjectId p : w.view<Prop, Owner>()) {
                if (!propInfo(w.get<Prop>(p)->kind).perimeterPart || w.has<Blueprint>(p)) continue;
                now[w.get<Owner>(p)->faction] += (unsigned long long)p * 2654435761ULL + 1ULL;
            }
            for (const Claim& c : claims) {
                if (c.camp || !factionCanClaim(c.owner) || isMobFaction(c.owner)) continue;
                const unsigned long long was = watch.pieces.count(c.owner) ? watch.pieces[c.owner] : 0ULL;
                const unsigned long long is = now.count(c.owner) ? now[c.owner] : 0ULL;
                if (was != is || !watch.pieces.count(c.owner)) refreshAutoPerimeter(w, t, c.altar);
            }
            watch.pieces = std::move(now);
        }
    }
    PerimeterDays& days = w.resource<PerimeterDays>();
    // Every faction's hour comes up at the same moment. One faction looks a call (a call a second): the others stay due and take the
    // next calls in turn, so the looks are spread over as many seconds instead of all landing in one step.
    bool looked = false;
    for (const Claim& c : claims) {
        if (c.camp || !factionCanClaim(c.owner) || isMobFaction(c.owner) || c.radius <= PERIMETER_MIN_RADIUS) continue;
        if (w.resource<NpcOwnPlansOnly>().factions.count(c.owner)) continue;
        double& since = days.since[c.owner];
        since += hours;
        if (since < (perimeterState(w, c.owner) == 1 ? PERIMETER_LOOK_HOURS : PERIMETER_LOOK_HOURS_OPEN) || looked) continue;
        since = 0.0;
        looked = true;
        PROFILE_SCOPE("perimeter: one claim");
        const bool npc = runsByItself(w, c.owner);   // an NPC faction's, or yours with DEMO play on

        // The faction's Perimeter pieces: built ones close tiles, and all of them (laid ones too) are in the way of more
        std::set<long long> closed, covered;
        int gates = 0, built = 0, laidBefore = 0;
        std::map<int, int> byMaterial;
        struct Piece {
            ObjectId e;
            bool gate, pending;
            std::vector<long long> tiles;
        };
        std::vector<Piece> pieces;
        // Only the props round the claim matter (its Perimeter stands inside its radius): found once, and kept up as pieces are laid
        std::vector<ObjectId> nearby;
        propsNear(w, c.x, c.z, c.radius + propIndex(w).widestReach + 2.0f, nearby);
        for (ObjectId p : nearby) {
            const Prop* pp = w.get<Prop>(p);
            if (!pp) continue;
            const PropInfo& info = propInfo(pp->kind);
            if (!info.perimeter || ownerOf(w, p) != c.owner) continue;
            const Transform* tr = w.get<Transform>(p);
            int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
            propTileRect(info, tr->x, tr->z, pp->yaw, x0, z0, x1, z1);
            const bool done = !w.has<Blueprint>(p);
            Piece piece{ p, !info.solid, !done, {} };
            for (int z = z0; z <= z1; ++z) {
                for (int x = x0; x <= x1; ++x) {
                    covered.insert(tileKey(x, z));
                    piece.tiles.push_back(tileKey(x, z));
                    if (done) closed.insert(tileKey(x, z));
                }
            }
            pieces.push_back(std::move(piece));
            if (done) {
                ++built;
                ++byMaterial[(int)materialOf(w, p)];
            } else {
                ++laidBefore;
            }
            if (!info.solid) ++gates;
        }
        if (built == 0 && !npc) {
            w.resource<AutoPerimeters>().by.erase(c.altar);
            continue;   // yours with no Perimeter at all: nothing to say
        }

        // Whether anything can walk out of the claim from the Altar: walls and gates count as shut, as a gate can be
        bool escaped = false;
        {
        PROFILE_SCOPE("perimeter: floodFill");
        std::unordered_set<long long> seen;
        std::queue<std::pair<int, int>> q;
        const int sx = (int)std::floor(c.x), sz = (int)std::floor(c.z);
        q.push({ sx, sz });
        seen.insert(tileKey(sx, sz));
        while (!q.empty() && !escaped) {
            const auto [x, z] = q.front();
            q.pop();
            const float dx = x + 0.5f - c.x, dz = z + 0.5f - c.z;
            if (dx * dx + dz * dz > c.radius * c.radius) {
                escaped = true;
                break;
            }
            const int step[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
            for (const auto& d : step) {
                const int nx = x + d[0], nz = z + d[1];
                const long long k = tileKey(nx, nz);
                if (seen.count(k) || closed.count(k) || !t.walkable(nx, nz) || t.blockedByBuilding(nx, nz)) continue;
                seen.insert(k);
                q.push({ nx, nz });
            }
        }
        }

        // Its Perimeter, kept automatically (unless it was drawn by hand): to its walls and gates where they close a ring, else the default
        PROFILED("perimeter: refreshAuto", refreshAutoPerimeter(w, t, c.altar));

        // An NPC faction keeps its Perimeter to the ring its claim has now (nothing is remembered of how it was laid: the ring is
        // worked out again each look, so a claim that has grown gets its new ring), with a Gate, and clears what is in the way
        int laid = 0, missing = 0;
        bool ringUnbuilt = false;   // a piece of the ring only laid, not built yet: not secure
        if (npc) {
            // It starts once it has a foundation of its own down, and is not laid faster than it can be built
            bool housed = built > 0;
            for (ObjectId p : w.view<Prop, Foundation>()) {
                if (housed) break;
                housed = !w.has<Blueprint>(p) && ownerOf(w, p) == c.owner;
            }
            BuildMaterial material = BuildMaterial::Wood;
            int most = -1;
            for (const auto& [m, n] : byMaterial) {
                if (n > most) {
                    most = n;
                    material = (BuildMaterial)m;
                }
            }
            const PropKind wallKind = perimeterKind(true), gateKind = perimeterKind(false);
            // The ring in hand is finished first. Only when it is, and the claim has grown more than 8 beyond it, is a bigger one begun.
            float ringP = PROFILED("perimeter: activeRing", activeRing(covered, c.x, c.z, c.radius));
            std::vector<RingCell> ring = perimeterRing(ringP);
            float ax = 0.0f, az = 0.0f;
            snapBuildSpot(wallKind, c.x, c.z, ax, az);
            auto isCovered = [&](float x, float z) { return cellCovered(covered, x, z); };
            auto countMissing = [&]() {
                int n = 0;
                for (const RingCell& cell : ring) {
                    float x = 0.0f, z = 0.0f;
                    cellSpot(wallKind, ax, az, cell, x, z);
                    if (!isCovered(x, z)) ++n;
                }
                return n;
            };
            missing = countMissing();
            if (missing == 0 && c.radius - ringP > PERIMETER_EXPAND) {
                ringP = c.radius;
                ring = perimeterRing(ringP);
                missing = countMissing();
            }
            // Which pieces are on this ring, whether it has a Gate, and whether all its pieces are built
            std::unordered_set<long long> ringTiles;
            for (const RingCell& cell : ring) {
                float x = 0.0f, z = 0.0f;
                cellSpot(wallKind, ax, az, cell, x, z);
                const int bx = (int)std::floor(x - 0.5f), bz = (int)std::floor(z - 0.5f);
                for (int tz = bz; tz <= bz + 1; ++tz) {
                    for (int tx = bx; tx <= bx + 1; ++tx) ringTiles.insert(tileKey(tx, tz));
                }
            }
            int gatesIn = 0;
            bool unbuilt = false;
            std::vector<ObjectId> stale, ringGates;
            for (const Piece& pc : pieces) {
                const bool on = std::any_of(pc.tiles.begin(), pc.tiles.end(), [&](long long k) { return ringTiles.count(k) > 0; });
                if (!on) stale.push_back(pc.e);
                else {
                    if (pc.gate) {
                        ++gatesIn;
                        ringGates.push_back(pc.e);
                    }
                    if (pc.pending) unbuilt = true;
                }
            }
            ringUnbuilt = unbuilt;
            // Short of wood with stone in its stores: what it lays now is stone, and so are its pieces laid that nothing has been brought
            // to yet and nobody is bringing anything to, so the ring is finished with what it has (and a stone wall holds longer)
            if (material == BuildMaterial::Wood && (missing > 0 || unbuilt)) {
                const int per = std::max(1, (int)std::lround(propInfo(wallKind).materials));
                const int wood = stockOf(w, claims, c.owner, materialItem(BuildMaterial::Wood));
                const int stone = stockOf(w, claims, c.owner, materialItem(BuildMaterial::Stone));
                if (wood < per * PERIMETER_LOW_WOOD_PIECES && stone >= per) {
                    material = BuildMaterial::Stone;
                    std::unordered_set<ObjectId> brought;
                    for (ObjectId o : w.view<BuildJob>()) brought.insert(w.get<BuildJob>(o)->target);
                    for (const Piece& pc : pieces) {
                        Blueprint* bp = pc.pending ? w.get<Blueprint>(pc.e) : nullptr;
                        Material* m = w.get<Material>(pc.e);
                        if (bp && m && bp->supplied == 0 && m->kind == BuildMaterial::Wood && !brought.count(pc.e)) m->kind = BuildMaterial::Stone;
                    }
                }
            }
            auto place = [&](PropKind kind, float x, float z, float yaw) {
                PROFILE_SCOPE("perimeter: place");
                BuildCheck check = checkBuildSpot(w, t, kind, x, z, 0, c.owner, &claims, yaw, &nearby);
                if (check == BuildCheck::Blocked) {
                    // Props in the way that can be broken are cleared, and it is tried again
                    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
                    propTileRect(propInfo(kind), x, z, yaw, x0, z0, x1, z1);
                    std::vector<ObjectId> away;
                    bool marked = false;
                    for (ObjectId p : nearby) {
                        const Transform* pt = w.get<Transform>(p);
                        if (!pt || !w.has<Prop>(p)) continue;   // taken down since the list was made
                        // What the check found in the way: any prop whose footprint overlaps (a tree's is wider than its tile)
                        if (!propInTheWay(w, kind, x, z, yaw, 0, p)) continue;
                        // A tree or stump is marked for the citizens to clear (felling.h); the piece is laid once it is gone
                        if (markedNotBroken(w.get<Prop>(p)->kind)) marked = markToFell(w, p, c.owner, true) || marked;
                        else if (clearable(w, p, c.owner)) away.push_back(p);
                    }
                    for (ObjectId p : away) {
                        releasePropLinks(w, p);
                        w.destroy(p);
                    }
                    if (marked) return false;
                    if (!away.empty()) check = checkBuildSpot(w, t, kind, x, z, 0, c.owner, &claims, yaw, &nearby);
                }
                if (check != BuildCheck::Ok) return false;
                const ObjectId e = PROFILED("perimeter: placeCostedProp", placeCostedProp(w, t, kind, x, z, yaw, c.owner));
                if (e == NO_OBJECT) return false;
                nearby.push_back(e);
                if (takesMaterial(kind)) w.add(e, Material{ material });
                int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
                propTileRect(propInfo(kind), x, z, yaw, x0, z0, x1, z1);
                for (int tz = z0; tz <= z1; ++tz) {
                    for (int tx = x0; tx <= x1; ++tx) covered.insert(tileKey(tx, tz));
                }
                ++laid;
                return true;
            };
            // Whether a walk from (sx, sz) gets to where goal says, over ground that is open (not closed by a built piece, nor on the
            // ring, which will be). Out past the claim is far from its middle; in is the Altar's side.
            auto walkReaches = [&](int sx, int sz, const std::function<bool(int, int)>& goal) {
                if (!t.walkable(sx, sz) || ringTiles.count(tileKey(sx, sz)) || closed.count(tileKey(sx, sz))) return false;
                std::unordered_set<long long> seen{ tileKey(sx, sz) };
                std::queue<std::pair<int, int>> q;
                q.push({ sx, sz });
                while (!q.empty()) {
                    const auto [x, z] = q.front();
                    q.pop();
                    if (goal(x, z)) return true;
                    if (seen.size() > 20000) return true;   // a wide open land: no doubt
                    const int step[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
                    for (const auto& d : step) {
                        const int nx = x + d[0], nz = z + d[1];
                        const long long k = tileKey(nx, nz);
                        if (seen.count(k) || ringTiles.count(k) || closed.count(k) || !t.walkable(nx, nz)) continue;
                        seen.insert(k);
                        q.push({ nx, nz });
                    }
                }
                return false;
            };
            // A Gate is worth laying where it can be walked out through: its inner side joins the Altar, its outer side the land beyond
            auto gateLeads = [&](float gx, float gz, int fx, int fz) {
                const float far = c.radius + 10.0f;
                for (float s : { -0.5f, 0.5f }) {
                    const int ox = (int)std::floor(gx + fx * 1.5f + (fx == 0 ? s : 0.0f)), oz = (int)std::floor(gz + fz * 1.5f + (fz == 0 ? s : 0.0f));
                    const int ix = (int)std::floor(gx - fx * 1.5f + (fx == 0 ? s : 0.0f)), iz = (int)std::floor(gz - fz * 1.5f + (fz == 0 ? s : 0.0f));
                    const bool out = walkReaches(ox, oz, [&](int x, int z) {
                        const float dx = x + 0.5f - c.x, dz = z + 0.5f - c.z;
                        return dx * dx + dz * dz > far * far;
                    });
                    if (!out) continue;
                    const int ax0 = (int)std::floor(c.x), az0 = (int)std::floor(c.z);
                    if (walkReaches(ix, iz, [&](int x, int z) { return x == ax0 && z == az0; })) return true;
                }
                return false;
            };
            if (housed && missing > 0 && laidBefore < PERIMETER_MOST_PENDING) {
                PROFILE_SCOPE("perimeter: laying");
                // The Gate first: two cells beside each other on a straight run facing the same way, nearest the middle of that side. It
                // is of stone when the stores have enough (the raid tests: the Gate is where a stone piece is worth the most).
                if (gatesIn == 0) {
                    const BuildMaterial ringMaterial = material;
                    if (stockOf(w, claims, c.owner, materialItem(BuildMaterial::Stone)) >= (int)std::lround(propInfo(gateKind).materials)) {
                        material = BuildMaterial::Stone;
                    }
                    const int faces[4][2] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
                    for (const auto& f : faces) {
                        if (gatesIn > 0) break;
                        std::vector<std::pair<int, std::pair<const RingCell*, const RingCell*>>> pairs;
                        for (const RingCell& a : ring) {
                            if (a.corner || a.dx != f[0] || a.dz != f[1]) continue;
                            for (const RingCell& b : ring) {
                                if (b.corner || b.dx != f[0] || b.dz != f[1]) continue;
                                const bool beside = f[0] != 0 ? (a.i == b.i && b.j == a.j + 1) : (a.j == b.j && b.i == a.i + 1);
                                if (beside) pairs.push_back({ std::abs(f[0] != 0 ? a.j : a.i), { &a, &b } });
                            }
                        }
                        std::sort(pairs.begin(), pairs.end(), [](const auto& l, const auto& r) { return l.first < r.first; });
                        for (const auto& pr : pairs) {
                            float x1 = 0.0f, z1 = 0.0f, x2 = 0.0f, z2 = 0.0f, gx = 0.0f, gz = 0.0f;
                            cellSpot(wallKind, ax, az, *pr.second.first, x1, z1);
                            cellSpot(wallKind, ax, az, *pr.second.second, x2, z2);
                            snapBuildSpot(gateKind, (x1 + x2) * 0.5f, (z1 + z2) * 0.5f, gx, gz);
                            if (!gateLeads(gx, gz, f[0], f[1])) continue;   // not where it would get out
                            if (place(gateKind, gx, gz, facingYaw(f[0], f[1]))) {
                                ++gatesIn;
                                break;
                            }
                        }
                    }
                    material = ringMaterial;
                }
                // No walls before a Gate that can be walked out of: they would only wall the faction in
                for (const RingCell& cell : ring) {
                    if (gatesIn == 0) break;
                    if (laid >= PERIMETER_MOST_LAID || laidBefore + laid >= PERIMETER_MOST_PENDING) break;
                    float x = 0.0f, z = 0.0f;
                    cellSpot(wallKind, ax, az, cell, x, z);
                    if (isCovered(x, z)) continue;
                    place(wallKind, x, z, facingYaw(cell.dx, cell.dz));
                }
            }
            // What is still missing, after what was just laid
            missing = countMissing();
            // Once the ring is whole, built and has a Gate, and the Perimeter is secure, an older inner ring is taken down
            if (missing == 0 && !unbuilt && !escaped && gatesIn > 0) {
                PROFILE_SCOPE("perimeter: stale");
                for (ObjectId e : stale) {
                    if (!w.has<Prop>(e)) continue;
                    if (w.has<Blueprint>(e)) destroyBuilding(w, e);
                    else deconstructBuilding(w, e);
                }
                // And its defences: Guard Posts, and Watchtowers at the corners
                PROFILED("perimeter: defences", layDefences(w, c, ring, ax, az, ringGates, nearby, place));
            }
            PROFILED("perimeter: slopeUpkeep", slopeUpkeep(w, t, claims, c));
            if (!housed && built == 0) continue;   // nothing built yet: nothing said
        }

        // Said when it changes (and once, the first time), not every look
        const int state = !escaped && missing == 0 && !ringUnbuilt ? 1 : 2;
        int& before = days.said[c.owner];
        const std::string name = factionName(c.owner);
        if (laid > 0) {
            queueLog(w, langf("MISC_PERIMETER_MENDING", { name, std::to_string(laid) }), LogKind::Claim, LogWho(npc, c.altar));
            before = 2;
        } else if (before != state) {
            queueLog(w, langf(state == 1 ? "MISC_PERIMETER_SECURE" : "MISC_PERIMETER_EXPOSED", { name }), LogKind::Claim, LogWho(npc, c.altar));
            before = state;
        }
    }
}
}

int perimeterState(World& w, int faction) {
    const auto& said = w.resource<PerimeterDays>().said;
    const auto it = said.find(faction);
    return it == said.end() ? 0 : it->second;
}

bool npcNextMaterial(const NpcBuildCount& have, BuildMaterial& out, int most) {
    if (have.total >= most) return false;
    out = BuildMaterial::Wood;
    if (have.wood < NPC_BUILDINGS_WOOD) return true;
    if (have.woodComplete < NPC_BUILDINGS_WOOD) return false;
    if (have.stone < NPC_BUILDINGS_STONE) out = BuildMaterial::Stone;
    else if (have.metal < NPC_BUILDINGS_METAL) out = BuildMaterial::Iron;
    return true;
}

int npcBuildingLimit(int units) { return std::max(NPC_BUILDINGS_LEAST, (units + NPC_UNITS_PER_BUILDING - 1) / NPC_UNITS_PER_BUILDING); }

std::string npcBuildingNeeds(World& w, int faction) {
    const std::vector<Claim>& claims = cachedClaims(w);
    const BaseNeeds n = measureNeeds(w, claims, faction);
    const auto it = w.resource<NpcRepairs>().laid.find(faction);
    std::string sites;
    for (ObjectId e : w.view<PlanSite, Prop, Owner>()) {
        if (w.get<Owner>(e)->faction != faction) continue;
        const PlanSite* s = w.get<PlanSite>(e);
        const BuildMaterial m = (BuildMaterial)s->material;
        sites += std::string(sites.empty() ? "" : "; ") + s->plan + " (" +
                 (m == BuildMaterial::Stone ? "stone" : m == BuildMaterial::Iron ? "metal" : "wood") +
                 (s->done ? ", done" : s->demolishHours >= 0.0 ? ", condemned" : ", stage " + std::to_string(s->stage)) + ")";
    }
    return needsText(n) + ", most buildings " + std::to_string(npcBuildingLimit(n.units)) + ", pieces laid again " +
           std::to_string(it == w.resource<NpcRepairs>().laid.end() ? 0 : it->second) + "; sites: " + (sites.empty() ? "none" : sites);
}

const BuildPlan* npcPlanNamed(const std::string& name) { return findPlan(name); }

void npcBuilderSystem(World& w, Terrain& t, Rng& rng, float realSeconds, double gameSeconds) {
    BuilderClock& clock = w.resource<BuilderClock>();
    clock.timer += realSeconds;
    clock.hours += gameSeconds / 3600.0;
    // The Perimeters are looked at on every call (a call a second), one faction at a time (see perimeterHour)
    {
        const std::vector<Claim> claimsNow = claimsOf(w);
        PROFILED("npcBuilder: perimeterHour", perimeterHour(w, t, claimsNow, gameSeconds / 3600.0));
    }
    if (clock.timer < NPC_BUILDERS_LOOK_SECONDS) return;
    const double hours = clock.hours;
    clock.timer = 0.0f;
    clock.hours = 0.0;
    const std::vector<Claim> claims = claimsOf(w);
    PROFILED("npcBuilder: rolesHour", npcRolesHour(w, hours));   // each NPC faction's share of citizens, military and Fortified (npc_roles.h)
    PROFILE_SCOPE("npcBuilder: sites");

    // The buildings under way, NPC factions' and yours (laid from the Build tab's Building Blueprint): when what is laid of one is
    // built, the ghosts of its next stage become blueprints. An NPC building that makes no progress is condemned, then pulled down.
    std::unordered_set<int> building;
    std::vector<SiteBox> boxes;
    std::vector<ObjectId> repairs;   // finished NPC buildings whose hour has come to be looked over
    // Auto Placed pieces of the world's blueprints, by faction, read once
    std::vector<ObjectId> autoPlaced;
    for (ObjectId b : w.view<Blueprint, Prop, Transform>()) {
        if (w.get<Blueprint>(b)->autoPlaced) autoPlaced.push_back(b);
    }
    for (ObjectId e : w.view<PlanSite, Prop>()) {
        const int faction = ownerOf(w, e);
        PlanSite* sitePtr = w.get<PlanSite>(e);
        if (!sitePtr) continue;
        PlanSite& site = *sitePtr;
        const BuildPlan* plan = findPlan(site.plan);
        if (!plan || faction < 0) {
            w.remove<PlanSite>(e);
            continue;
        }
        // Finished (an NPC faction's): looked over once a game hour for what broke
        if (site.done) {
            const double before = site.hours;
            site.hours += hours;
            if (std::floor(site.hours) > std::floor(before)) repairs.push_back(e);
            continue;
        }
        const BuildPlan turned = planTurned(*plan, site.turns);
        site.hours += hours;
        boxes.push_back(SiteBox{ faction, site.x, site.z, turned.w, turned.d });
        building.insert(faction);

        // Condemned: its units are asked to leave, and once the day is up and nobody is on its ground floor it comes down
        if (site.demolishHours >= 0.0) {
            site.demolishHours += hours;
            const Transform* at = w.get<Transform>(e);
            const std::vector<long long> tiles = cachedBuildingTiles(w, (int)std::floor(at->x), (int)std::floor(at->z));   // a copy: it is pulled down
            const bool inside = evacuateBuilding(w, t, tiles);
            if (site.demolishHours >= NPC_DEMOLISH_HOURS && !inside) pullDownBuilding(w, t, tiles);
            continue;
        }

        // What is left of it to build: its Auto Placed pieces in its box, those laid and those still ghosts
        int remaining = 0, supplied = 0, lowestGhost = 1 << 20, ghostCount = 0;
        bool laid = false;
        for (ObjectId b : autoPlaced) {
            if (!w.has<Blueprint>(b)) continue;   // built, or cancelled, since the list was made
            const Transform* bt = w.get<Transform>(b);
            if (ownerOf(w, b) != faction || !inBox(site, turned, bt->x, bt->z)) continue;
            const Blueprint* bp = w.get<Blueprint>(b);
            ++remaining;
            if (bp->ghost) {
                ++ghostCount;
                lowestGhost = std::min(lowestGhost, bp->stage);
            } else {
                laid = true;
                supplied += bp->supplied;
            }
        }
        if (remaining == 0) {
            // Built (or what is left of it cancelled). An NPC faction keeps it, to lay again what breaks of it (yours too with DEMO play
            // on); yours is let go.
            if (runsByItself(w, faction)) {
                site.done = true;
                site.idleHours = 0.0;
                site.mark = -1;
            } else {
                w.remove<PlanSite>(e);
            }
            boxes.pop_back();
            continue;
        }
        // Everything before the next stage is built: its ghosts become blueprints, and what costs nothing is put down
        if (!laid && ghostCount > 0) {
            int made = 0;
            for (ObjectId b : autoPlaced) {
                if (!w.has<Blueprint>(b)) continue;
                Blueprint* bp = w.get<Blueprint>(b);
                const Transform* bt = w.get<Transform>(b);
                if (!bp->ghost || bp->stage != lowestGhost || ownerOf(w, b) != faction || !inBox(site, turned, bt->x, bt->z)) continue;
                if (!ghostReady(w, b, faction)) continue;
                bp->ghost = false;
                ++made;
            }
            if (made > 0 && lowestGhost > site.stage) {
                for (const PlanPiece* p : planStagePieces(turned, lowestGhost)) {
                    if (propInfo(p->kind).materials <= 0.0) placePlanPiece(w, t, *p, site.x, site.z, faction, (BuildMaterial)site.material);
                }
                site.stage = lowestGhost;
            }
            supplied += made * 7919;   // a ghost made a blueprint is progress
        }
        // Progress, or not: an NPC building that stands idle for NPC_STALL_HOURS is condemned. Yours never are.
        const int mark = remaining * 10007 + supplied;
        if (mark != site.mark) {
            site.mark = mark;
            site.idleHours = 0.0;
        } else {
            site.idleHours += hours;
        }
        if (runsByItself(w, faction) && site.idleHours >= NPC_STALL_HOURS) {
            const Transform* at = w.get<Transform>(e);
            const std::vector<long long> tiles = cachedBuildingTiles(w, (int)std::floor(at->x), (int)std::floor(at->z));   // a copy: it is pulled down
            const std::unordered_set<long long> in(tiles.begin(), tiles.end());
            for (ObjectId p : w.view<Prop, Transform>()) {
                const Transform* pt = w.get<Transform>(p);
                if (in.count(tileKey((int)std::floor(pt->x), (int)std::floor(pt->z)))) w.add(p, Condemned{});
            }
            site.demolishHours = 0.0;
        }
    }
    PROFILED("sites: claimBedSystem", claimBedSystem(w, t));
    // Ghosts that no building owns any more (the first tile of its foundation was cancelled) go
    for (ObjectId b : autoPlaced) {
        if (!w.has<Blueprint>(b) || !w.get<Blueprint>(b)->ghost) continue;
        const Transform* bt = w.get<Transform>(b);
        const int faction = ownerOf(w, b);
        const bool owned = std::any_of(boxes.begin(), boxes.end(), [&](const SiteBox& s) {
            return s.faction == faction && bt->x >= (float)s.x && bt->z >= (float)s.z && bt->x < (float)(s.x + s.w) && bt->z < (float)(s.z + s.d);
        });
        if (owned) continue;
        releasePropLinks(w, b);
        w.destroy(b);
    }
    // Finished NPC buildings, once a game hour: what broke of them laid again (repairSite), while their faction keeps its Altar
    if (!repairs.empty()) {
        PROFILE_SCOPE("sites: repairs");
        const BuildingMap now = cachedBuildingMap(w);   // a copy: the pieces laid change the world
        for (ObjectId e : repairs) {
            const PlanSite* site = w.get<PlanSite>(e);
            const int faction = ownerOf(w, e);
            const BuildPlan* plan = site ? findPlan(site->plan) : nullptr;
            const bool home = std::any_of(claims.begin(), claims.end(), [&](const Claim& c) { return npcAltarClaim(w, c) && c.owner == faction; });
            if (!plan || !home) continue;
            const int laid = repairSite(w, t, now, *site, planTurned(*plan, site->turns), faction, NPC_REPAIRS_PER_HOUR);
            w.resource<NpcRepairs>().laid[faction] += laid;
        }
    }

    // A faction that is not building looks for a house it could start (one that found no room for any waits NPC_RETRY_HOURS)
    BuildingMap map;
    bool mapped = false;
    std::vector<BuildingCluster> clusters;
    std::unordered_map<int, double>& retry = w.resource<NpcBuildRetry>().hours;
    for (auto it = retry.begin(); it != retry.end();) {
        it->second -= hours;
        it = it->second <= 0.0 ? retry.erase(it) : std::next(it);
    }
    for (const Claim& c : claims) {
        if (!npcAltarClaim(w, c)) continue;
        if (building.count(c.owner) || retry.count(c.owner) || w.resource<NpcOwnPlansOnly>().factions.count(c.owner)) continue;
        // Perimeter first: no new building is begun while its Perimeter is not whole (once it has a home to build it from)
        if (factionRules(w, c.owner).buildOrder == BuildOrder::PerimeterFirst && c.radius > PERIMETER_MIN_RADIUS &&
            w.resource<PerimeterDays>().said[c.owner] == 2) {
            continue;
        }
        if (!mapped) {
            PROFILE_SCOPE("sites: buildingMap+clusters");
            map = cachedBuildingMap(w);   // a copy: the houses laid below change the world
            clusters = buildingClusters(w, map);
            mapped = true;
        }
        // What it needs most decides what it builds (needOf); with nothing needed it builds nothing more
        const BaseNeeds needs = PROFILED("sites: measureNeeds", measureNeeds(w, claims, c.owner));
        const int need = needOf(needs);
        if (need < 0) continue;
        NpcBuildCount have;
        for (const BuildingCluster& b : clusters) {
            if (b.owner != c.owner || distSq(b.centerX(), b.centerZ(), c.x, c.z) > c.radius * c.radius) continue;
            ++have.total;
            if (b.material == BuildMaterial::Stone) ++have.stone;
            else if (b.material == BuildMaterial::Iron) ++have.metal;
            else ++have.wood;
            if (b.material == BuildMaterial::Wood && b.complete) ++have.woodComplete;
        }
        BuildMaterial wanted = BuildMaterial::Wood;
        if (!npcNextMaterial(have, wanted, npcBuildingLimit(needs.units))) continue;
        // A Vault or Guardhouse is wanted in stone (what the raid tests taught: stone first on what is raided). Each plan is then laid
        // in what its stores can pay for (affordableMaterial), so a faction out of wood with stone in store builds in stone.
        const bool toughFirst = need == (int)BuildingPurpose::Vault || need == (int)BuildingPurpose::Guardhouse;
        if (toughFirst && wanted == BuildMaterial::Wood) wanted = BuildMaterial::Stone;
        const MaterialStock stock{ stockOf(w, claims, c.owner, materialItem(BuildMaterial::Wood)),
                                   stockOf(w, claims, c.owner, materialItem(BuildMaterial::Stone)),
                                   stockOf(w, claims, c.owner, materialItem(BuildMaterial::Iron)) };

        const std::set<long long> coveredNow = PROFILED("sites: perimeterCovered", perimeterCovered(w, c.owner, c.x, c.z, c.radius));
        const float ringNow = PROFILED("sites: activeRing", activeRing(coveredNow, c.x, c.z, c.radius));
        const std::unordered_set<long long> reserve = PROFILED("sites: perimeterReserve", perimeterReserve(c.x, c.z, ringNow, c.radius));
        const float room = c.radius > PERIMETER_MIN_RADIUS ? ringNow - 7.0f : c.radius;   // inside the ring its Perimeter stands on

        // Whether the plan, given this many quarter turns, may go at the corner (x, z): all of its box inside the room, off the ring's
        // reserve, a tile clear all round of any other foundation (so it is a building of its own), and the game allows its foundation
        auto fits = [&](const BuildPlan& turned, const std::vector<PlanRect>& rects, int x, int z) {
            const float cx[2] = { (float)x, (float)(x + turned.w) }, cz[2] = { (float)z, (float)(z + turned.d) };
            for (int i = 0; i < 2; ++i) {
                for (int j = 0; j < 2; ++j) {
                    if (distSq(cx[i], cz[j], c.x, c.z) > room * room) return false;
                }
            }
            for (int tz = z; tz < z + turned.d; ++tz) {
                for (int tx = x; tx < x + turned.w; ++tx) {
                    if (reserve.count(tileKey(tx, tz))) return false;
                }
            }
            for (int tz = z - 1; tz <= z + turned.d; ++tz) {
                for (int tx = x - 1; tx <= x + turned.w; ++tx) {
                    if (map.foundation.count(tileKey(tx, tz))) return false;
                }
            }
            return planFoundationFits(w, t, rects, x, z, c.owner);
        };
        auto lay = [&](const BuildPlan& plan, const BuildPlan& turned, const std::vector<PlanRect>& rects, int x, int z, int turns) {
            const BuildMaterial material = affordableMaterial(planCost(plan), wanted, toughFirst, stock);
            const ObjectId anchor = PROFILED("sites: placePlanAll", placePlanAll(w, t, turned, rects, x, z, c.owner, material));
            if (anchor == NO_OBJECT) return false;
            PlanSite site;
            site.plan = plan.name;
            site.x = x;
            site.z = z;
            site.turns = turns;
            site.material = (int)material;
            w.add(anchor, site);
            return true;
        };

        // Premade first: the plans for the need, in a random order (so bases differ), those its stores can pay for in some material
        // first, each tried at NPC_PLACE_TRIES_EACH spots
        std::vector<const BuildPlan*> plans = plansFor(need);
        for (size_t k = plans.size(); k > 1; --k) std::swap(plans[k - 1], plans[(size_t)rng.range(0, (int)k - 1)]);
        std::stable_partition(plans.begin(), plans.end(), [&](const BuildPlan* p) { return stock.pays(planCost(*p)); });
        bool started = false;
        for (const BuildPlan* plan : plans) {
            const BuildPlan turnedBy[4] = { planTurned(*plan, 0), planTurned(*plan, 1), planTurned(*plan, 2), planTurned(*plan, 3) };
            const std::vector<PlanRect> rectsBy[4] = { planFoundationRects(turnedBy[0]), planFoundationRects(turnedBy[1]),
                                                       planFoundationRects(turnedBy[2]), planFoundationRects(turnedBy[3]) };
            for (int attempt = 0; attempt < NPC_PLACE_TRIES_EACH && !started; ++attempt) {
                const int turns = rng.range(0, 3);
                const BuildPlan& turned = turnedBy[turns];
                const float angle = rng.unit() * 6.2831853f, radius = std::sqrt(rng.unit()) * c.radius;
                const int x = (int)std::floor(c.x + std::cos(angle) * radius - (float)turned.w * 0.5f);
                const int z = (int)std::floor(c.z + std::sin(angle) * radius - (float)turned.d * 0.5f);
                if (fits(turned, rectsBy[turns], x, z)) started = lay(*plan, turned, rectsBy[turns], x, z, turns);
            }
            if (started) break;
        }
        if (started) continue;

        // None fits: it designs its own for the need, as big as the biggest free box in its claim allows (up to the purpose's size),
        // in a shape that suits the box: a long narrow one a box, an oval, two ovals or a compound (its long patterns); a squarer one an L, T, U, cross, round one or compound
        int bx = 0, bz = 0, bw = 0, bd = 0;
        if (!PROFILED("sites: largestFreeBox", largestFreeBox(w, t, map, reserve, c.x, c.z, room, bx, bz, bw, bd))) {
            retry[c.owner] = NPC_RETRY_HOURS;
            continue;
        }
        int lo = NPC_CUSTOM_LEAST, hi = PLAN_SIZE_MAX, storeysLo = 1, storeysHi = 1;
        purposeSizes((BuildingPurpose)need, lo, hi, storeysLo, storeysHi);
        const int W = std::min(std::max(bw, bd), hi), D = std::min(std::min(bw, bd), hi);   // its long side first: turned to the box below
        std::vector<BuildingShape> shapes;
        for (int s = 0; s < (int)BuildingShape::Count; ++s) {
            const BuildingShape shape = (BuildingShape)s;
            const bool narrow = (float)W >= (float)D * NPC_CUSTOM_NARROW;
            const bool suits = narrow ? (shape == BuildingShape::Box || shape == BuildingShape::Oval || shape == BuildingShape::Twin || shape == BuildingShape::Compound)
                                      : (shape != BuildingShape::Oval && shape != BuildingShape::Twin);
            if (suits && shapeFits(shape, W, D)) shapes.push_back(shape);
        }
        if (shapes.empty()) shapes.push_back(BuildingShape::Box);
        const BuildingShape shape = shapes[(size_t)rng.range(0, (int)shapes.size() - 1)];
        const int storeys = rng.range(storeysLo, storeysHi);
        const unsigned seed = (unsigned)rng.range(1, 1 << 30);
        const std::string name = customPlanName((BuildingPurpose)need, shape, W, D, storeys, seed);
        BuildPlan plan = designPlan((BuildingPurpose)need, shape, W, D, storeys, seed, name);
        if (planProblem(plan).empty()) {
            // Its long side along the box's: no turn or a half turn when the box is wider than deep, else a quarter or three. Kept
            // in memory only once it is laid (a save names it, and makes it again from the name)
            const int along = bw >= bd ? 0 : 1;
            for (int turns : { along, along + 2 }) {
                const BuildPlan turned = planTurned(plan, turns);
                const std::vector<PlanRect> rects = planFoundationRects(turned);
                const int x = bx + (bw - turned.w) / 2, z = bz + (bd - turned.d) / 2;
                if (fits(turned, rects, x, z) && lay(plan, turned, rects, x, z, turns)) {
                    madePlans().insert_or_assign(name, std::move(plan));
                    started = true;
                    break;
                }
            }
        }
        if (!started) retry[c.owner] = NPC_RETRY_HOURS;
    }
}

std::vector<Vec2> layPerimeterWithGaps(World& w, Terrain& t, int faction, int gaps) {
    std::vector<Vec2> out;
    const Claim* claim = nullptr;
    const std::vector<Claim>& claims = cachedClaims(w);
    for (const Claim& c : claims) {
        if (!c.camp && c.owner == faction) claim = &c;
    }
    if (!claim) return out;
    const Claim c = *claim;
    const PropKind wallKind = perimeterKind(true), gateKind = perimeterKind(false);
    const std::vector<RingCell> ring = perimeterRing(c.radius);
    float ax = 0.0f, az = 0.0f;
    snapBuildSpot(wallKind, c.x, c.z, ax, az);
    auto lay = [&](PropKind kind, float x, float z, float yaw) {
        const ObjectId e = placeCostedProp(w, t, kind, x, z, yaw, faction);
        if (e != NO_OBJECT) w.add(e, Material{ BuildMaterial::Wood });
        return e != NO_OBJECT;
    };
    // The Gate: the two cells facing east beside each other nearest the middle of that side
    const RingCell* g1 = nullptr;
    const RingCell* g2 = nullptr;
    for (const RingCell& a : ring) {
        if (a.corner || a.dx != 1 || a.dz != 0) continue;
        for (const RingCell& b : ring) {
            if (b.corner || b.dx != 1 || b.dz != 0 || a.i != b.i || b.j != a.j + 1) continue;
            if (!g1 || std::abs(a.j) < std::abs(g1->j)) {
                g1 = &a;
                g2 = &b;
            }
        }
    }
    if (g1) {
        float x1 = 0.0f, z1 = 0.0f, x2 = 0.0f, z2 = 0.0f, gx = 0.0f, gz = 0.0f;
        cellSpot(wallKind, ax, az, *g1, x1, z1);
        cellSpot(wallKind, ax, az, *g2, x2, z2);
        snapBuildSpot(gateKind, (x1 + x2) * 0.5f, (z1 + z2) * 0.5f, gx, gz);
        lay(gateKind, gx, gz, facingYaw(1, 0));
    }
    // The walls, but for the gaps: every n-th cell that is not a corner nor the Gate's, spread round the ring
    std::vector<size_t> walls;
    for (size_t k = 0; k < ring.size(); ++k) {
        if (&ring[k] != g1 && &ring[k] != g2) walls.push_back(k);
    }
    std::vector<size_t> skip;
    for (int n = 0; n < gaps && !walls.empty(); ++n) {
        size_t k = walls[(size_t)((n * 2 + 1) * walls.size() / (size_t)(2 * gaps))];
        while (ring[k].corner && k + 1 < ring.size()) ++k;
        skip.push_back(k);
    }
    for (size_t k : walls) {
        float x = 0.0f, z = 0.0f;
        cellSpot(wallKind, ax, az, ring[k], x, z);
        if (std::find(skip.begin(), skip.end(), k) != skip.end()) {
            out.push_back(Vec2{ x, z });
            continue;
        }
        lay(wallKind, x, z, facingYaw(ring[k].dx, ring[k].dz));
    }
    return out;
}
