#include "airship.h"
#include "building.h"
#include "items.h"
#include "claims.h"
#include "bombs.h"
#include "spatial.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include "build.h"
#include "factions.h"
#include "hostility.h"
#include "language.h"
#include "game_log.h"
#include "prop_index.h"
#include "land_work.h"
#include "dungeon.h"

namespace {
bool makesClaims(PropKind kind) { return propInfo(kind).claimsLand || kind == PropKind::Campfire; }

// The claims as the world stands, worked out from its Altars and Campfires (cachedClaims keeps them)
std::vector<Claim> computeClaims(World& w, const std::vector<ObjectId>& sources) {
    std::vector<Claim> out;
    std::vector<ObjectId> altarProps, campfires;
    for (ObjectId e : sources) {
        const Prop* p = w.get<Prop>(e);
        if (!p) continue;
        if (propInfo(p->kind).claimsLand) altarProps.push_back(e);
        else if (p->kind == PropKind::Campfire) campfires.push_back(e);
    }
    for (ObjectId e : altarProps) {
        if (!w.has<Transform>(e) || !w.has<Owner>(e)) continue;
        if (w.has<Blueprint>(e) || !factionCanClaim(w.get<Owner>(e)->faction)) continue;
        Claim c;
        c.altar = e;
        c.x = w.get<Transform>(e)->x;
        c.z = w.get<Transform>(e)->z;
        c.owner = w.get<Owner>(e)->faction;
        if (const ClaimGrowth* g = w.get<ClaimGrowth>(e)) c.radius = CLAIM_RADIUS + CLAIM_GROWTH_STEP * (float)g->steps;
        out.push_back(c);
    }
    // The Altar claims of two factions never overlap. New ones can't (an Altar is placed clear of every claim, and a claim grows only
    // where there is room), but a save or level made when claims began smaller can have Altars nearer than two claims now reach: each
    // then gives up its share of the overlap, in proportion to its size, so the two just meet
    std::vector<float> fits(out.size());
    for (size_t i = 0; i < out.size(); ++i) {
        fits[i] = out[i].radius;
        for (size_t j = 0; j < out.size(); ++j) {
            if (j == i || out[j].owner == out[i].owner) continue;
            const float apart = std::sqrt(distSq(out[i].x, out[i].z, out[j].x, out[j].z)), both = out[i].radius + out[j].radius;
            if (apart < both) fits[i] = std::min(fits[i], out[i].radius * apart / both);
        }
    }
    for (size_t i = 0; i < out.size(); ++i) out[i].radius = fits[i];
    // Camps: a campfire (yours or another faction's) that stands outside its own faction's Altar claim
    const size_t altars = out.size();
    for (ObjectId e : campfires) {
        if (!w.has<Transform>(e) || !w.has<Owner>(e) || w.has<Blueprint>(e)) continue;
        const int faction = w.get<Owner>(e)->faction;
        if (!factionCanClaim(faction)) continue;
        const Transform* t = w.get<Transform>(e);
        bool atHome = false;
        for (size_t i = 0; i < altars && !atHome; ++i) {
            atHome = out[i].owner == faction && distSq(t->x, t->z, out[i].x, out[i].z) <= out[i].radius * out[i].radius;
        }
        if (atHome) continue;
        // Another faction's Altar claim takes priority: a campfire standing in it holds no claim of its own
        bool underAltar = false;
        for (size_t i = 0; i < altars && !underAltar; ++i) {
            underAltar = out[i].owner != faction && distSq(t->x, t->z, out[i].x, out[i].z) <= out[i].radius * out[i].radius;
        }
        if (underAltar) continue;
        Claim c;
        c.altar = e;
        c.x = t->x;
        c.z = t->z;
        c.owner = faction;
        c.radius = CAMP_CLAIM_RADIUS;
        c.camp = true;
        out.push_back(c);
    }
    // Altars first: where an Altar's claim and a camp's overlap, the Altar's land is the one found
    std::sort(out.begin(), out.end(), [](const Claim& a, const Claim& b) {
        if (a.camp != b.camp) return !a.camp;
        return a.altar < b.altar;
    });
    return out;
}

// What a claim depends on in one Altar or Campfire, as it was when the claims were last worked out
struct SourceState {
    ObjectId id = NO_OBJECT;
    bool alive = false, blueprint = false;
    PropKind kind{};
    float x = 0.0f, z = 0.0f;
    int owner = -1, steps = 0;
    bool operator==(const SourceState& o) const {
        return id == o.id && alive == o.alive && blueprint == o.blueprint && kind == o.kind && x == o.x && z == o.z && owner == o.owner &&
               steps == o.steps;
    }
};

SourceState sourceState(World& w, ObjectId e) {
    SourceState s;
    s.id = e;
    const Prop* p = w.get<Prop>(e);
    const Transform* t = w.get<Transform>(e);
    if (!p || !t) return s;
    s.alive = true;
    s.kind = p->kind;
    s.blueprint = w.has<Blueprint>(e);
    s.x = t->x;
    s.z = t->z;
    if (const Owner* own = w.get<Owner>(e)) s.owner = own->faction;
    if (const ClaimGrowth* g = w.get<ClaimGrowth>(e)) s.steps = g->steps;
    return s;
}

// The claims, and the few props they come from. Placing anything else (a wall, a foundation tile) never touches them: only the
// Altars and Campfires are looked at again, never the whole map. A new one is added to the list by makeProp (claimMakerAdded).
struct ClaimCache {
    std::vector<Claim> claims;
    std::vector<SourceState> sources;
    bool scanned = false;   // the sources have been found once from the props
    bool stale = true;
};
}

const std::vector<Claim>& cachedClaims(World& w) {
    ClaimCache& c = w.resource<ClaimCache>();
    if (!c.scanned) {
        // Once per world: every Altar and Campfire there is (blueprints and ownerless ones too, which may become claims)
        c.sources.clear();
        for (int k = 0; k < propKindCount(); ++k) {
            if (!makesClaims((PropKind)k)) continue;
            for (ObjectId e : propsOfKind(w, (PropKind)k)) c.sources.push_back(SourceState{ e });
        }
        c.scanned = true;
        c.stale = true;
    }
    // Any source gone, moved, finished, grown or changed hands?
    for (SourceState& s : c.sources) {
        const SourceState now = sourceState(w, s.id);
        if (!(now == s)) {
            s = now;
            c.stale = true;
        }
    }
    if (c.stale) {
        c.sources.erase(std::remove_if(c.sources.begin(), c.sources.end(), [](const SourceState& s) { return !s.alive || !makesClaims(s.kind); }), c.sources.end());
        std::vector<ObjectId> ids;
        ids.reserve(c.sources.size());
        for (const SourceState& s : c.sources) ids.push_back(s.id);
        c.claims = computeClaims(w, ids);
        c.stale = false;
    }
    return c.claims;
}

// A copy of the kept claims: about sixty places ask for the claims, many of them every step, and each used to work them out from every prop
std::vector<Claim> claimsOf(World& w) { return cachedClaims(w); }

void invalidateClaims(World& w) {
    w.resource<ClaimCache>().stale = true;
}

void claimMakerAdded(World& w, ObjectId prop) {
    const Prop* p = w.get<Prop>(prop);
    if (!p || !makesClaims(p->kind)) return;
    ClaimCache& c = w.resource<ClaimCache>();
    c.stale = true;
    if (!c.scanned) return;   // the first scan will find it
    for (const SourceState& s : c.sources) {
        if (s.id == prop) return;
    }
    c.sources.push_back(SourceState{ prop });   // looked at (and so taken in) on the next ask
}

bool campSheltered(World& w, const std::vector<Claim>& claims, float x, float z, int faction) {
    if (claimAt(claims, x, z, faction)) return true;
    for (ObjectId e : w.view<Prop, Transform>()) {
        if (w.get<Prop>(e)->kind != PropKind::Campfire || w.has<Blueprint>(e)) continue;
        if (const Owner* own = w.get<Owner>(e); own && own->faction != faction) continue;
        const Transform* t = w.get<Transform>(e);
        if (distSq(t->x, t->z, x, z) <= CAMP_CLAIM_RADIUS * CAMP_CLAIM_RADIUS) return true;
    }
    return false;
}

namespace {
struct CampPropClock {
    float since = 0.0f;
};
}

void campPropSystem(World& w, float dt) {
    CampPropClock& clock = w.resource<CampPropClock>();
    clock.since += dt;
    if (clock.since < 1.0f) return;
    clock.since = 0.0f;
    std::vector<ObjectId> lost;
    std::vector<Claim> claims;
    bool read = false;
    for (ObjectId e : w.view<Prop, Transform, Owner>()) {
        if (!propInfo(w.get<Prop>(e)->kind).needsCamp || w.has<Blueprint>(e)) continue;
        if (!read) claims = claimsOf(w);
        read = true;
        const Transform* t = w.get<Transform>(e);
        if (!campSheltered(w, claims, t->x, t->z, w.get<Owner>(e)->faction)) lost.push_back(e);
    }
    for (ObjectId e : lost) {
        queueLog(w, langf("MISC_CAMP_PROP_LOST", { lang(propInfo(w.get<Prop>(e)->kind).nameKey) }), LogKind::Other,
                 LogWho(w.get<Owner>(e)->faction != FACTION_PLAYER, e));
        breakBuilding(w, e);
    }
}

const Claim* claimAt(const std::vector<Claim>& claims, float x, float z, int owner) {
    for (const Claim& c : claims) {
        if (owner >= 0 && c.owner != owner) continue;
        if (distSq(x, z, c.x, c.z) <= c.radius * c.radius) return &c;
    }
    return nullptr;
}

bool claimsOverlap(float ax, float az, float ar, float bx, float bz, float br) {
    const float reach = ar + br;
    return distSq(ax, az, bx, bz) < reach * reach;
}

const Claim* claimOf(const std::vector<Claim>& claims, ObjectId prop) {
    for (const Claim& c : claims) {
        if (c.altar == prop) return &c;
    }
    return nullptr;
}

bool altarHasUpkeep(World& w, ObjectId altar) {
    const Prop* p = w.get<Prop>(altar);
    const Storage* st = w.get<Storage>(altar);
    if (!p || !st) return false;
    for (const ItemStack& s : st->slots) {
        if (inputMatches(propInfo(p->kind), s.item) && s.count > 0) return true;
    }
    return false;
}

bool altarFueled(World& w, ObjectId altar) {
    if (const Fuel* f = w.get<Fuel>(altar); f && f->hours > 1e-9) return true;
    return altarHasUpkeep(w, altar);
}

std::string propDisplayName(World& w, ObjectId prop) {
    const Prop* p = w.get<Prop>(prop);
    if (!p) return std::string();
    if (propInfo(p->kind).claimsLand) {
        if (const Owner* own = w.get<Owner>(prop)) return langf("MISC_ALTAR_OF", { factionName(own->faction) });
    }
    return lang(propInfo(p->kind).nameKey);
}

bool lockShutFor(World& w, ObjectId prop, ObjectId unit) {
    return lockShutForFaction(w, prop, factionOf(w, unit));
}

bool lockShutFor(World& w, const std::vector<Claim>& claims, ObjectId prop, ObjectId unit) {
    return lockShutForFaction(w, claims, prop, factionOf(w, unit));
}

bool lockShutForFaction(World& w, ObjectId prop, int faction) {
    const Lock* lock = w.get<Lock>(prop);
    const Prop* p = w.get<Prop>(prop);
    if ((p && propInfo(p->kind).claimsLand) || (lock && lock->locked)) return lockShutForFaction(w, cachedClaims(w), prop, faction);
    return false;
}

bool lockShutForFaction(World& w, const std::vector<Claim>& claims, ObjectId prop, int faction) {
    if (const Prop* p = w.get<Prop>(prop); p && propInfo(p->kind).claimsLand) {
        const Owner* own = w.get<Owner>(prop);
        return !own || own->faction != faction;
    }
    const Lock* lock = w.get<Lock>(prop);
    if (!lock || !lock->locked) return false;
    if (lock->faction >= 0 && lock->faction == faction) return false;
    const Transform* t = w.get<Transform>(prop);
    return !(t && claimAt(claims, t->x, t->z, faction));
}

void claimOwnership(World& w, ObjectId prop) {
    const Prop* p = w.get<Prop>(prop);
    const Transform* t = w.get<Transform>(prop);
    if (!p || !t || propInfo(p->kind).claimsLand) return;
    const std::vector<Claim> claims = claimsOf(w);
    const Claim* c = claimAt(claims, t->x, t->z);
    if (!c) return;
    const int faction = c->owner;
    if (Owner* own = w.get<Owner>(prop)) own->faction = faction;
    else w.add(prop, Owner{ faction });
    invalidateClaims(w);
    // A camp's claim owns what is in it, but locks none of it
    if (c->camp) return;
    if (Lock* lock = w.get<Lock>(prop)) lock->faction = faction;
    else if (propInfo(p->kind).use == PropUse::Storage) w.add(prop, Lock{ !w.has<StartsUnlocked>(prop), BUILT_LOCK_LEVEL, faction });
}

namespace {
void releaseProp(World& w, ObjectId prop) {
    for (ObjectId u : w.view<Occupying>()) {
        if (w.get<Occupying>(u)->prop == prop) w.remove<Occupying>(u);
    }
    for (ObjectId u : w.view<Working>()) {
        if (w.get<Working>(u)->prop == prop) w.remove<Working>(u);
    }
    for (ObjectId u : w.view<PropOrder>()) {
        if (w.get<PropOrder>(u)->prop != prop) continue;
        w.remove<PropOrder>(u);
        w.remove<SoloMove>(u);
    }
    for (ObjectId u : w.view<Behaviors>()) {
        Behaviors* b = w.get<Behaviors>(u);
        if (b->busy && b->stepProp == prop) {
            b->busy = false;
            // A dancer, or one on its way to dance, round a Campfire or Altar that is going: its place on the circle is
            // given up, and it stops walking to where the circle was. (A dancer is put on open ground by automationSystem.)
            if (b->step.kind == BehaviorKind::Dance) {
                b->began = false;
                b->slot = -1;
                w.remove<SoloMove>(u);
            }
        }
        b->rules.erase(std::remove_if(b->rules.begin(), b->rules.end(), [&](const BehaviorRule& r) {
                           return ruleNamesProp(r.kind) && r.prop == prop;
                       }),
                       b->rules.end());
    }
}

void abandonClaim(World& w, float x, float z, float radius, int faction) {
    for (ObjectId e : w.view<Prop, Transform, Owner>()) {
        if (w.get<Owner>(e)->faction != faction) continue;
        const Transform* t = w.get<Transform>(e);
        if (distSq(t->x, t->z, x, z) > radius * radius) continue;
        w.remove<Owner>(e);
        if (Lock* lock = w.get<Lock>(e); lock && lock->faction == faction) lock->faction = -1;
    }
}

// Where what a broken prop leaves lies, and on which floor: its own floor's top, or for a floor itself (which held
// it up), the top of the floor under it
Transform remainsAt(World& w, ObjectId e, int& storey) {
    Transform at = *w.get<Transform>(e);
    storey = storeyOf(w, e);
    if (storey <= 0) return at;
    const PropInfo& info = propInfo(w.get<Prop>(e)->kind);
    const float ground = at.y - (info.upperFloor ? floorSlabHeight(storey) : storeyBaseHeight(storey));
    if (info.upperFloor) --storey;
    at.y = ground + storeyBaseHeight(storey);
    return at;
}
}

void breakBuilding(World& w, ObjectId e, bool leaveDebris) {
    if (!w.has<Prop>(e) || !w.has<Transform>(e)) return;
    const PropKind kind = w.get<Prop>(e)->kind;
    if (const Owner* o = w.get<Owner>(e); o && !propInfo(kind).debris) ++w.resource<BrokenTally>().brokenOf[o->faction];
    int storey = 0;
    const Transform at = remainsAt(w, e, storey);
    if (propInfo(kind).debris) {
        releaseProp(w, e);
        w.destroy(e);
        return;
    }
    // A blueprint goes with nothing left behind but the logs brought to it; a foundation takes its pieces with it
    if (const Blueprint* bp = w.get<Blueprint>(e)) {
        const int logs = bp->progress > 0.0 ? 0 : bp->supplied;   // spent once building began
        const int material = materialItem(materialOf(w, e));
        if (propInfo(kind).foundation) foundationLost(w, e);
        releaseProp(w, e);
        w.destroy(e);
        if (logs > 0) spawnGroundItem(w, at, material, logs, storey);
        return;
    }
    if (propInfo(kind).foundation) foundationLost(w, e);
    if (propInfo(kind).wallRule || propInfo(kind).door) buildingTilesChanged(w, (int)std::floor(at.x), (int)std::floor(at.z), (int)std::floor(at.x), (int)std::floor(at.z));
    if (propInfo(kind).perimeter || propInfo(kind).tower) {
        int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
        pieceTiles(w, e, x0, z0, x1, z1);
        buildingTilesChanged(w, x0, z0, x1, z1);
    }
    if (propInfo(kind).stairs) {
        // Their steps open up to walk across again
        int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
        pieceTiles(w, e, x0, z0, x1, z1);
        buildingTilesChanged(w, x0, z0, x1, z1);
    }
    const std::vector<ItemStack> held = propHoldings(w, e);
    airshipLost(w, e);
    if (destroyedByHand(kind)) {
        const float yaw = w.get<Prop>(e) ? w.get<Prop>(e)->yaw : 0.0f;
        releaseProp(w, e);
        w.destroy(e);
        dropStacks(w, at, held, storey);
        // Broken: it leaves its item (a Dragon Crystal's crystals), or bones. One that runs out (land_work.h) gives one and leaves
        // its spent prop, to grow back when it is fed Stone.
        const int left = propInfo(kind).item > 0 ? propInfo(kind).item : itemTagged(ITEM_TAG_COMMON_BONES);
        const bool spends = runsOutKind(kind) != kind;
        spawnGroundItem(w, at, left, spends ? 1 : BONES_ITEM_COUNT, storey);
        if (spends) {
            const ObjectId stub = makeProp(w, runsOutKind(kind), at, yaw);
            if (storey > 0) w.add(stub, Storey{ storey });
        }
        return;
    }
    releaseProp(w, e);
    const std::vector<Claim> claims = claimsOf(w);
    const Claim* heldClaim = claimOf(claims, e);
    const bool heldAltar = heldClaim && !heldClaim->camp;
    const int altarOwner = heldAltar ? heldClaim->owner : -1;
    const float heldRadius = heldAltar ? heldClaim->radius : 0.0f;
    w.destroy(e);
    // A camp's campfire claims what is in it but never strips its owners: what it sheltered falls on its own
    if (altarOwner >= 0) abandonClaim(w, at.x, at.z, heldRadius, altarOwner);
    dropStacks(w, at, held, storey);
    if (!leaveDebris) return;
    // The debris stands on the floor the remains are on, as if it had been placed there
    const ObjectId debris = makeProp(w, PropKind::Debris, at);
    if (storey > 0) w.add(debris, Storey{ storey });
    claimOwnership(w, debris);
}

bool inPerimeterCore(World& w, ObjectId altar, int x, int z) {
    const Transform* t = w.get<Transform>(altar);
    if (!t) return false;
    return std::abs(x - (int)std::floor(t->x)) <= PERIMETER_CORE_RADIUS && std::abs(z - (int)std::floor(t->z)) <= PERIMETER_CORE_RADIUS;
}

std::set<std::pair<int, int>> defaultPerimeter(World& w, ObjectId altar) {
    std::set<std::pair<int, int>> out;
    for (const Claim& c : cachedClaims(w)) {
        if (c.altar != altar) continue;
        const int r = (int)std::ceil(c.radius);
        const int cx = (int)std::floor(c.x), cz = (int)std::floor(c.z);
        for (int z = cz - r; z <= cz + r; ++z) {
            for (int x = cx - r; x <= cx + r; ++x) {
                const float dx = (float)x + 0.5f - c.x, dz = (float)z + 0.5f - c.z;
                if (dx * dx + dz * dz <= c.radius * c.radius && !inPerimeterCore(w, altar, x, z)) out.insert({ x, z });
            }
        }
    }
    return out;
}

std::set<std::pair<int, int>> autoPerimeter(World& w, ObjectId altar) {
    const auto& by = w.resource<AutoPerimeters>().by;
    if (const auto it = by.find(altar); it != by.end() && !it->second.empty()) return it->second;
    return defaultPerimeter(w, altar);
}

bool refreshAutoPerimeter(World& w, const Terrain& t, ObjectId altar) {
    auto& autos = w.resource<AutoPerimeters>().by;
    autos.erase(altar);
    const Claim* held = nullptr;
    const std::vector<Claim> claims = claimsOf(w);
    for (const Claim& c : claims) {
        if (c.altar == altar) held = &c;
    }
    if (!held) return false;
    const Claim& c = *held;
    const int owner = c.owner;
    // The finished walls and gates of its owner close tiles
    std::unordered_set<long long> closed;
    std::vector<std::pair<int, int>> closedTiles;
    for (ObjectId p : w.view<Prop, Transform, Owner>()) {
        const Prop* pp = w.get<Prop>(p);
        const PropInfo& info = propInfo(pp->kind);
        if (!info.perimeter || w.has<Blueprint>(p) || w.get<Owner>(p)->faction != owner) continue;
        const Transform* tr = w.get<Transform>(p);
        int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
        propTileRect(info, tr->x, tr->z, pp->yaw, x0, z0, x1, z1);
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                if (closed.insert(tileKey(x, z)).second) closedTiles.push_back({ x, z });
            }
        }
    }
    if (closedTiles.empty()) return false;
    // Whether anything can walk out of the claim from the Altar: walls and gates count as shut, as a gate can be
    std::unordered_set<long long> seen;
    std::vector<std::pair<int, int>> reached;
    size_t next = 0;
    const int sx = (int)std::floor(c.x), sz = (int)std::floor(c.z);
    reached.push_back({ sx, sz });
    seen.insert(tileKey(sx, sz));
    while (next < reached.size()) {
        const auto [x, z] = reached[next++];
        const float dx = x + 0.5f - c.x, dz = z + 0.5f - c.z;
        if (dx * dx + dz * dz > c.radius * c.radius) return false;   // it got out: no ring
        const int step[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        for (const auto& d : step) {
            const int nx = x + d[0], nz = z + d[1];
            const long long k = tileKey(nx, nz);
            if (seen.count(k) || closed.count(k) || !t.walkable(nx, nz) || t.blockedByBuilding(nx, nz)) continue;
            seen.insert(k);
            reached.push_back({ nx, nz });
        }
    }
    std::set<std::pair<int, int>> tiles;
    auto take = [&](const std::pair<int, int>& tile) {
        const float dx = (float)tile.first + 0.5f - c.x, dz = (float)tile.second + 0.5f - c.z;
        if (dx * dx + dz * dz <= c.radius * c.radius && !inPerimeterCore(w, altar, tile.first, tile.second)) tiles.insert(tile);
    };
    for (const auto& tile : reached) take(tile);
    for (const auto& tile : closedTiles) take(tile);
    autos[altar] = std::move(tiles);
    return true;
}

std::set<std::pair<int, int>> perimeterOf(World& w, ObjectId altar) {
    std::set<std::pair<int, int>> out;
    if (const Perimeter* p = w.get<Perimeter>(altar)) out = p->tiles;
    else out = autoPerimeter(w, altar);
    if (const Transform* t = w.get<Transform>(altar)) {
        const int ax = (int)std::floor(t->x), az = (int)std::floor(t->z);
        for (int z = az - PERIMETER_CORE_RADIUS; z <= az + PERIMETER_CORE_RADIUS; ++z) {
            for (int x = ax - PERIMETER_CORE_RADIUS; x <= ax + PERIMETER_CORE_RADIUS; ++x) out.insert({ x, z });
        }
    }
    return out;
}

bool destroyBuilding(World& w, ObjectId e) {
    if (!w.has<Prop>(e)) return false;
    breakBuilding(w, e);
    return true;
}

bool deconstructBuilding(World& w, ObjectId e) {
    if (!w.has<Prop>(e) || !w.has<Transform>(e) || w.has<Blueprint>(e)) return false;
    const PropKind kind = w.get<Prop>(e)->kind;
    int storey = 0;
    const Transform at = remainsAt(w, e, storey);
    int logs = 0, material = 0;
    if (isBuildingPiece(kind)) {
        logs = materialsNeeded(w, e);
        material = materialItem(materialOf(w, e));
    }
    breakBuilding(w, e, false);
    if (logs > 0 && material > 0) spawnGroundItem(w, at, material, logs, storey);
    return true;
}

void claimDecaySystem(World& w, double gameSeconds) {
    if (w.resource<DungeonState>().on) return;   // the Dungeon Lobby's claim never fades (dungeon.h)
    const double hours = gameSeconds / 3600.0;
    if (hours <= 0.0) return;
    for (const Claim& c : claimsOf(w)) {
        Health* hp = w.get<Health>(c.altar);
        if (!hp) continue;
        if (altarFueled(w, c.altar)) hp->value = std::min(hp->max, hp->value + ALTAR_RECOVER_PER_HOUR * hours);
        else hp->value -= hours / ALTAR_DECAY_HOURS * ALTAR_HEALTH;
    }
    // Every prop with health mends by itself, a tenth of its health an hour, inside an Altar's claim (not a camp's), unless
    // someone is smashing it now, or a Bomb hurt it in the last BOMB_NO_MEND_HOURS
    const std::vector<Claim> claims = claimsOf(w);
    std::unordered_set<ObjectId> struck;
    for (ObjectId u : w.view<AtDoor>()) struck.insert(w.get<AtDoor>(u)->door);
    for (ObjectId e : w.view<BombStruck>()) {
        BombStruck* bs = w.get<BombStruck>(e);
        if ((bs->hours -= hours) <= 0.0) w.remove<BombStruck>(e);
        else struck.insert(e);
    }
    for (ObjectId e : w.view<Health, Prop, Transform>()) {
        Health* h = w.get<Health>(e);
        if (h->value <= 0.0 || h->value >= h->max || propInfo(w.get<Prop>(e)->kind).claimsLand || struck.count(e)) continue;
        const Transform* tr = w.get<Transform>(e);
        const Claim* c = claimAt(claims, tr->x, tr->z);
        if (c && !c->camp) h->value = std::min(h->max, h->value + PROP_MEND_SHARE_PER_HOUR * h->max * hours);
    }
    for (ObjectId e : w.view<Health>()) {
        if (w.get<Health>(e)->value <= 0.0 && w.has<Prop>(e)) breakBuilding(w, e);
    }
}

void settleClaimOwnership(World& w) {
    for (ObjectId e : w.view<Prop, Transform>()) claimOwnership(w, e);
}

bool propDecaying(World& w, ObjectId e) {
    const Prop* p = w.get<Prop>(e);
    return p && propInfo(p->kind).claimsLand && w.has<Health>(e) && !altarFueled(w, e);
}

// Units let go of a prop that is going: they stop occupying, working or heading for it
void releasePropLinks(World& w, ObjectId prop) { releaseProp(w, prop); }

void removeProp(World& w, ObjectId e) {
    const Transform* tr = w.get<Transform>(e);
    if (!tr || !w.has<Prop>(e)) return;
    int storey = 0;
    const Transform at = remainsAt(w, e, storey);
    const std::vector<ItemStack> held = propHoldings(w, e);
    const std::vector<Claim> claims = claimsOf(w);
    const Claim* c = claimOf(claims, e);
    const bool altar = c && !c->camp;
    const int owner = altar ? c->owner : -1;
    const float radius = altar ? c->radius : 0.0f;
    releaseProp(w, e);
    w.destroy(e);
    if (owner >= 0) abandonClaim(w, at.x, at.z, radius, owner);
    dropStacks(w, at, held, storey);
}

namespace {
// What claim growth remembers between looks. Not saved: a loaded game looks again.
struct ClaimWatch {
    float timer = 0.0f;
    std::unordered_map<ObjectId, unsigned long long> noRoomSeen;   // an Altar, and the claims as they were when it had no room
};

// The claims as they stand, in one number: any claim-making prop added, lost, moved or grown changes it
unsigned long long claimsSignature(const std::vector<Claim>& claims) {
    unsigned long long h = 1469598103934665603ULL;
    auto mix = [&](unsigned long long v) { h = (h ^ v) * 1099511628211ULL; };
    for (const Claim& c : claims) {
        mix((unsigned long long)c.altar);
        mix((unsigned long long)std::lround(c.x * 4.0f));
        mix((unsigned long long)std::lround(c.z * 4.0f));
        mix((unsigned long long)std::lround(c.radius * 4.0f));
        mix(c.camp ? 1ULL : 0ULL);
        mix((unsigned long long)(c.owner + 1));
    }
    return h;
}
}

void claimGrowthSystem(World& w, float dt) {
    ClaimWatch& watch = w.resource<ClaimWatch>();
    watch.timer += dt;
    constexpr float LOOK_EVERY_SECONDS = 4.0f;
    if (watch.timer < LOOK_EVERY_SECONDS) return;
    watch.timer = 0.0f;
    std::vector<Claim> claims = claimsOf(w);
    bool anyAltar = false;
    for (const Claim& c : claims) anyAltar = anyAltar || !c.camp;
    if (!anyAltar) return;
    const std::vector<BuildingCluster> buildings = buildingClusters(w, cachedBuildingMap(w));
    std::vector<ObjectId> altars;
    for (const Claim& c : claims) {
        if (!c.camp) altars.push_back(c.altar);
    }
    for (ObjectId altar : altars) {
        for (;;) {
            const std::vector<Claim> standing = claimsOf(w);
            const Claim* held = claimOf(standing, altar);
            if (!held) break;
            const Claim c = *held;   // as it stands after any growth
            int steps = 0;
            if (const ClaimGrowth* g = w.get<ClaimGrowth>(altar)) steps = g->steps;
            int earned = 0;
            for (const BuildingCluster& b : buildings) {
                if (b.complete && b.owner == c.owner && distSq(b.centerX(), b.centerZ(), c.x, c.z) <= c.radius * c.radius) ++earned;
            }
            if (earned <= steps || steps >= CLAIM_GROWTH_MOST) break;
            const std::vector<Claim> now = claimsOf(w);
            const unsigned long long sig = claimsSignature(now);
            auto seen = watch.noRoomSeen.find(altar);
            if (seen != watch.noRoomSeen.end() && seen->second == sig) break;   // nothing has changed since it found no room
            const float bigger = c.radius + CLAIM_GROWTH_STEP;
            bool room = true;
            for (const Claim& k : now) {
                if (k.altar == altar || k.camp) continue;
                if (claimsOverlap(c.x, c.z, bigger, k.x, k.z, k.radius)) room = false;
            }
            if (!room) {
                watch.noRoomSeen[altar] = sig;
                break;
            }
            watch.noRoomSeen.erase(altar);
            if (ClaimGrowth* g = w.get<ClaimGrowth>(altar)) ++g->steps;
            else w.add(altar, ClaimGrowth{ 1 });
            invalidateClaims(w);
            // A camp of another faction that the larger claim reaches is destroyed: an Altar's land comes first
            for (const Claim& k : now) {
                if (!k.camp || k.owner == c.owner) continue;
                if (claimsOverlap(c.x, c.z, bigger, k.x, k.z, k.radius)) breakBuilding(w, k.altar);
            }
            if (c.owner == FACTION_PLAYER) queueLog(w, langf("MISC_CLAIM_GROWS", { factionName(c.owner), std::to_string((int)bigger) }), LogKind::Other, LogWho(false, c.altar));
        }
    }
}
