#include "land_work.h"

#include "biome.h"
#include "build.h"
#include "building.h"
#include "calendar.h"
#include "claims.h"
#include "equip.h"
#include "experience.h"
#include "felling.h"
#include "factions.h"
#include "prop_index.h"
#include "game_log.h"
#include "game_tables.h"
#include "hostility.h"
#include "items.h"
#include "language.h"
#include "sounds.h"
#include "systems_internal.h"
#include "systems.h"
#include "wheelbarrow.h"
#include "recipes.h"
#include "npc_steward.h"

#include <algorithm>
#include <cmath>

using namespace systems_detail;

namespace {
const char* toolTag(ToolKind kind) {
    switch (kind) {
    case ToolKind::Shovel: return "shovel";
    case ToolKind::Pickaxe: return "pickaxe";
    default: return "hatchet";
    }
}

float itemToolSpeed(int item, ToolKind kind) {
    if (item <= 0) return 0.0f;
    const ItemDef* d = findItem(item);
    if (!d || !hasTag(*d, toolTag(kind))) return 0.0f;
    return hasTag(*d, "stone_tool") ? STONE_TOOL_SPEED : IRON_TOOL_SPEED;
}

double now(World& w) { return w.resource<WorldClock>().seconds; }

double jobHours(LandJob job) {
    switch (job) {
    case LandJob::DigUp: return DIG_UP_HOURS;
    case LandJob::Load: return LOAD_HOURS;
    case LandJob::FeedStone: return FEED_HOURS;
    case LandJob::DigMound: return DIG_MOUND_HOURS;
    default: return DIG_ROAD_HOURS;
    }
}

StatId jobStat(LandJob job) { return job == LandJob::Load ? StatId::Mining : StatId::Strength; }

int stoneItem() {
    static const int out = [] {
        PropKind boulder{};
        return propKindNamed("Boulder", boulder) ? propInfo(boulder).item : 161;
    }();
    return out;
}

// Stone the unit can feed: in its pack and in the vehicle it holds
int stoneAtHand(World& w, ObjectId u) {
    int n = 0;
    if (const Inventory* inv = w.get<Inventory>(u)) n += countInSlots(inv->slots.data(), INVENTORY_SLOTS, stoneItem());
    if (const Storage* st = w.get<Storage>(barrowOf(w, u))) n += countInSlots(st->slots.data(), (int)st->slots.size(), stoneItem());
    return n;
}

void takeStone(World& w, ObjectId u, int count) {
    if (Inventory* inv = w.get<Inventory>(u)) {
        while (count > 0 && takeOne(inv->slots.data(), INVENTORY_SLOTS, stoneItem())) --count;
    }
    const ObjectId barrow = barrowOf(w, u);
    if (Storage* st = w.get<Storage>(barrow)) {
        bool took = false;
        while (count > 0 && takeOne(st->slots.data(), (int)st->slots.size(), stoneItem())) {
            --count;
            took = true;
        }
        if (took) propStorageChanged(w, barrow);
    }
}

PropKind kindKeyed(const std::string& key, PropKind fallback) {
    PropKind k{};
    return !key.empty() && propKindNamed(key, k) ? k : fallback;
}


void stopWorkers(World& w, const std::vector<ObjectId>& workers) {
    for (ObjectId u : workers) {
        w.remove<Working>(u);
        w.remove<WorkPlace>(u);
    }
}

// Where a vehicle's load goes down: free spots round it, its front first, none closer than a tile and a half to another taken
bool unloadSpots(World& w, const Terrain& t, ObjectId vehicle, const std::vector<CargoNode>& nodes, std::vector<Vec2>& out) {
    const Transform* vt = w.get<Transform>(vehicle);
    const Prop* vp = w.get<Prop>(vehicle);
    if (!vt || !vp || storeyOf(w, vehicle) != 0) return false;
    // Put down as its holder's faction would build there (an NPC's own claim is open to it), else its owner's, else yours
    const ObjectId holder = pusherOf(w, vehicle);
    const Owner* own = w.get<Owner>(vehicle);
    const int faction = holder != NO_OBJECT ? factionOf(w, holder) : own ? own->faction : FACTION_PLAYER;
    out.clear();
    for (const CargoNode& n : nodes) {
        bool found = false;
        for (float r : { 1.4f, 2.2f, 3.0f }) {
            for (int k = 0; k < 12 && !found; ++k) {
                const float a = vp->yaw + (float)((k + 1) / 2) * (k % 2 ? 1.0f : -1.0f) * 0.5236f;
                const float x = vt->x + std::sin(a) * r, z = vt->z + std::cos(a) * r;
                bool apart = true;
                for (const Vec2& o : out) apart = apart && (o.x - x) * (o.x - x) + (o.z - z) * (o.z - z) >= 2.25f;
                if (!apart || !t.inBounds((int)std::floor(x), (int)std::floor(z))) continue;
                if (checkBuildSpot(w, t, n.kind, x, z, 0, faction) != BuildCheck::Ok) continue;
                out.push_back(Vec2{ x, z });
                found = true;
            }
            if (found) break;
        }
        if (!found) return false;
    }
    return true;
}

struct LandClock {
    long long hour = -1;
    double last = -1.0;
    float tidy = 0.0f;
};
}

float toolSpeed(World& w, ObjectId u, ToolKind kind) {
    float best = 0.0f;
    if (const Inventory* inv = w.get<Inventory>(u)) {
        for (const ItemStack& s : inv->slots) {
            if (s.count > 0) best = std::max(best, itemToolSpeed(s.item, kind));
        }
    }
    if (const Equipment* eq = w.get<Equipment>(u)) {
        for (int item : eq->items) best = std::max(best, itemToolSpeed(item, kind));
    }
    return best;
}

float toolWorkFactor(World& w, ObjectId u, PropKind kind, StatId stat) {
    float s = 0.0f;
    if (stat == StatId::Mining) s = toolSpeed(w, u, ToolKind::Pickaxe);
    else if (stat == StatId::Woodcutting) s = toolSpeed(w, u, ToolKind::Hatchet);
    else if (propInfo(kind).stump) s = toolSpeed(w, u, ToolKind::Shovel);
    return s > 0.0f ? s : 1.0f;
}

float toolOrBareSpeed(World& w, ObjectId u, ToolKind kind) {
    const float s = toolSpeed(w, u, kind);
    return s > 0.0f ? s : NO_TOOL_SPEED;
}

ObjectId unitWithTool(World& w, const std::vector<ObjectId>& units, ToolKind kind) {
    for (ObjectId u : units) {
        if (hasTool(w, u, kind)) return u;
    }
    return NO_OBJECT;
}

PropKind runsOutKind(PropKind kind) { return kindKeyed(propInfo(kind).runsOutInto, kind); }
PropKind regrowsKind(PropKind kind) { return kindKeyed(propInfo(kind).regrowsInto, kind); }

bool propTakesLandJob(World& w, ObjectId prop, LandJob job) {
    const Prop* p = w.get<Prop>(prop);
    if (!p || w.has<Blueprint>(prop)) return false;
    const PropInfo& info = propInfo(p->kind);
    switch (job) {
    case LandJob::DigUp: return info.stump;
    case LandJob::Load: return info.movable && storeyOf(w, prop) == 0;
    case LandJob::FeedStone: return !info.regrowsInto.empty() && info.regrowStone > 0 && !w.has<Regrow>(prop);
    case LandJob::DigMound: return info.mound;
    default: return info.roadMark;
    }
}

bool landJobFits(World& w, ObjectId u, ObjectId prop, LandJob job, const char** whyKey) {
    auto no = [&](const char* key) {
        if (whyKey) *whyKey = key;
        return false;
    };
    if (!propTakesLandJob(w, prop, job)) return no("MISC_LAND_JOB_GONE");
    if (!w.has<Inventory>(u) || w.has<Mob>(u)) return no("MISC_SELECT_UNIT_FIRST");
    switch (job) {
    case LandJob::DigUp:
    case LandJob::DigRoad:
        break;   // by hand, very slowly, with no Shovel
    case LandJob::DigMound:
        if (!hasTool(w, u, ToolKind::Shovel)) return no("MISC_NEEDS_SHOVEL");
        break;
    case LandJob::Load:
        if (cargoRoom(w, barrowOf(w, u)) <= 0) return no("MISC_NEEDS_EMPTY_VEHICLE");
        break;
    case LandJob::FeedStone:
        if (stoneAtHand(w, u) < propInfo(w.get<Prop>(prop)->kind).regrowStone) return no("MISC_NEEDS_STONE_TO_FEED");
        break;
    }
    return true;
}

bool orderLandJob(World& w, Terrain& t, ObjectId u, ObjectId prop, LandJob job, const char** whyKey) {
    if (!landJobFits(w, u, prop, job, whyKey)) return false;
    if (LandJobMark* m = w.get<LandJobMark>(prop)) *m = LandJobMark{ job, factionOf(w, u) };
    else w.add(prop, LandJobMark{ job, factionOf(w, u) });
    // As issuePropOrder sends a unit to work a prop, for any unit (the NPC factions' too)
    clearOrders(w, u);
    WorkPlace place;
    const Vec2 to = workTarget(w, t, u, prop, PropAction::Use, place);
    walkSolo(w, t, u, to, storeyOf(w, prop));
    w.add(u, PropOrder{ prop, PropAction::Use, !w.has<Commandable>(u) });
    if (place.prop != NO_OBJECT) w.add(u, place);
    return true;
}

bool landWorkable(World& w, ObjectId prop) { return w.has<LandJobMark>(prop); }

bool landJobWork(World& w, ObjectId prop, std::vector<ObjectId>& workers, double gameSeconds) {
    const LandJobMark* mark = w.get<LandJobMark>(prop);
    if (!mark) return false;
    const LandJob job = mark->job;
    // Only those fit for the job work it; anyone else at the prop (harvesting it, say) is let go
    std::vector<ObjectId> fit, unfit;
    for (ObjectId u : workers) (landJobFits(w, u, prop, job) ? fit : unfit).push_back(u);
    stopWorkers(w, unfit);
    workers = fit;
    PropWork& pw = w.has<PropWork>(prop) ? *w.get<PropWork>(prop) : w.add(prop, PropWork{});
    pw.workers = (int)workers.size();
    if (workers.empty()) {
        if (!propTakesLandJob(w, prop, job)) w.remove<LandJobMark>(prop);
        return true;
    }
    double perHour = 0.0;
    for (ObjectId u : workers) {
        // Prying a node loose goes at a Pickaxe's pace, or very slowly by hand
        const double pace = job == LandJob::Load ? toolOrBareSpeed(w, u, ToolKind::Pickaxe)
                          : job == LandJob::FeedStone ? 1.0 : toolOrBareSpeed(w, u, ToolKind::Shovel);
        perHour += pace / workHoursFor(levelOf(statsOf(w, u), jobStat(job)));
    }
    pw.progress += gameSeconds / 3600.0 * perHour / jobHours(job);
    if (pw.progress < 1.0) return true;

    const ObjectId doer = workers[0];
    const Prop* p = w.get<Prop>(prop);
    const PropKind kind = p->kind;
    const Transform at = *w.get<Transform>(prop);
    stopWorkers(w, workers);
    grantXp(w, doer, jobStat(job), LAND_JOB_XP, w.has<Commandable>(doer) ? "MISC_REASON_LAND_WORK" : nullptr);
    const LogWho who = npcOnly(w, doer);
    switch (job) {
    case LandJob::DigUp:
        giveOrDrop(w, doer, saplingItem(), 1);
        if (w.has<ReplantAt>(doer)) w.resource<RoadsNext>().planters.push_back(doer);
        queueLog(w, langf("MISC_DIGS_UP", { nameOf(w, doer) }), LogKind::Pickup, who);
        queueSoundFrom(w, Sfx::Drop, prop);
        removeProp(w, prop);
        break;
    case LandJob::Load: {
        const ObjectId barrow = barrowOf(w, doer);
        CargoNode n;
        n.kind = kind;
        if (const NodeTaken* nt = w.get<NodeTaken>(prop)) n.taken = nt->count;
        if (const Regrow* r = w.get<Regrow>(prop)) n.regrowLeft = std::max(0.0, r->left);
        VehicleCargo& cargo = w.has<VehicleCargo>(barrow) ? *w.get<VehicleCargo>(barrow) : w.add(barrow, VehicleCargo{});
        cargo.nodes.push_back(n);
        queueLog(w, langf("MISC_LOADS", { nameOf(w, doer), lang(propInfo(kind).nameKey) }), LogKind::Other, who);
        queueSoundFrom(w, Sfx::ItemMove, prop);
        removeProp(w, prop);
        break;
    }
    case LandJob::FeedStone: {
        const PropInfo& info = propInfo(kind);
        takeStone(w, doer, info.regrowStone);
        w.add(prop, Regrow{ info.regrowHours * SECONDS_PER_HOUR });
        w.remove<LandJobMark>(prop);
        pw.progress = 0.0;
        pw.workers = 0;
        queueLog(w, langf("MISC_FEEDS_STONE", { nameOf(w, doer), std::to_string(info.regrowStone), lang(info.nameKey) }), LogKind::Other, who);
        queueSoundFrom(w, Sfx::ItemMove, prop);
        break;
    }
    case LandJob::DigMound: {
        const int n = moundWidgets(prop, now(w));
        giveOrDrop(w, doer, widgetItem(), n);
        queueLog(w, langf("MISC_DIGS_WIDGETS", { nameOf(w, doer), std::to_string(n) }), LogKind::Pickup, who, n >= 20 ? Tint::Green : Tint::Gray);
        queueSoundFrom(w, n >= 20 ? Sfx::Unlocked : Sfx::Drop, prop);
        removeProp(w, prop);
        break;
    }
    case LandJob::DigRoad: {
        w.resource<RoadsToLay>().tiles.push_back({ (int)std::floor(at.x), (int)std::floor(at.z) });
        queueSoundFrom(w, Sfx::Drop, prop);
        const int owner = w.has<Owner>(prop) ? w.get<Owner>(prop)->faction : factionOf(w, doer);
        removeProp(w, prop);
        // On to the nearest mark of the same road not yet taken, so one order digs a whole drag of them
        ObjectId next = NO_OBJECT;
        float best = 12.0f * 12.0f;
        for (ObjectId m : w.view<Prop, Transform>()) {
            if (!propInfo(w.get<Prop>(m)->kind).roadMark || w.has<LandJobMark>(m)) continue;
            if (const Owner* o = w.get<Owner>(m); !o || o->faction != owner) continue;
            const Transform* mt = w.get<Transform>(m);
            const float d2 = (mt->x - at.x) * (mt->x - at.x) + (mt->z - at.z) * (mt->z - at.z);
            if (d2 < best) {
                best = d2;
                next = m;
            }
        }
        if (next != NO_OBJECT) w.resource<RoadsNext>().orders.push_back({ doer, next });
        break;
    }
    }
    return true;
}

bool nodeGaveItem(World& w, ObjectId prop) {
    const Prop* p = w.get<Prop>(prop);
    if (!p || propInfo(p->kind).runsOutAfter <= 0) return false;
    NodeTaken& nt = w.has<NodeTaken>(prop) ? *w.get<NodeTaken>(prop) : w.add(prop, NodeTaken{});
    return ++nt.count >= propInfo(p->kind).runsOutAfter;
}

void runOutNode(World& w, ObjectId prop) {
    const Prop* p = w.get<Prop>(prop);
    if (!p) return;
    const PropKind into = runsOutKind(p->kind);
    if (into == p->kind) return;
    queueSoundFrom(w, Sfx::Drop, prop);
    replaceProp(w, prop, into);
}

int cargoRoom(World& w, ObjectId vehicle) {
    const Prop* p = w.get<Prop>(vehicle);
    if (!p || !propInfo(p->kind).wheelbarrow) return 0;
    if (const Storage* st = w.get<Storage>(vehicle)) {
        for (const ItemStack& s : st->slots) {
            if (s.count > 0) return 0;
        }
    }
    const int most = propInfo(p->kind).pulled ? 2 : 1;
    const VehicleCargo* c = w.get<VehicleCargo>(vehicle);
    return most - (c ? (int)c->nodes.size() : 0);
}

bool hasCargo(World& w, ObjectId vehicle) {
    const VehicleCargo* c = w.get<VehicleCargo>(vehicle);
    return c && !c->nodes.empty();
}

bool unloadCargo(World& w, const Terrain& t, ObjectId vehicle) {
    VehicleCargo* c = w.get<VehicleCargo>(vehicle);
    if (!c || c->nodes.empty()) return false;
    std::vector<Vec2> spots;
    if (!unloadSpots(w, t, vehicle, c->nodes, spots)) return false;
    const std::vector<CargoNode> nodes = c->nodes;
    w.remove<VehicleCargo>(vehicle);
    for (size_t i = 0; i < nodes.size(); ++i) {
        const Vec2 s = spots[i];
        const ObjectId e = makeProp(w, nodes[i].kind, Transform{ s.x, t.heightAt(s.x, s.z), s.z });
        if (nodes[i].taken > 0) w.add(e, NodeTaken{ nodes[i].taken });
        if (nodes[i].regrowLeft >= 0.0) w.add(e, Regrow{ nodes[i].regrowLeft });
    }
    queueSoundFrom(w, Sfx::Drop, vehicle);
    return true;
}

PropKind saplingKind() {
    static const PropKind out = [] {
        for (int k = 0; k < propKindCount(); ++k) {
            if (propInfo((PropKind)k).sapling) return (PropKind)k;
        }
        return treeKind();
    }();
    return out;
}

int saplingItem() {
    static const int out = [] {
        for (int id = 1; id < 1000; ++id) {
            const ItemDef* d = findItem(id);
            if (d && (d->name == "Sapling" || d->baseName == "Sapling")) return id;
        }
        return 0;
    }();
    return out;
}

bool setsDownKind(int item, PropKind& kind) {
    const ItemDef* d = findItem(item);
    return d && !d->setsDown.empty() && propKindNamed(d->setsDown, kind);
}

bool plantSpotOk(World& w, const Terrain& t, float x, float z, int item, int faction) {
    PropKind kind = saplingKind();
    if (item > 0 && !setsDownKind(item, kind)) return false;
    const int tx = (int)std::floor(x), tz = (int)std::floor(z);
    if (!t.inBounds(tx, tz) || !t.walkable(tx, tz) || foundationAt(w, tx, tz) != NO_OBJECT) return false;
    if (w.resource<DugRoads>().tiles.count(Terrain::cornerKey(tx, tz))) return false;
    return checkBuildSpot(w, t, kind, x, z, 0, faction) == BuildCheck::Ok;
}

bool orderPlant(World& w, Terrain& t, ObjectId u, float x, float z, int item) {
    const Inventory* inv = w.get<Inventory>(u);
    const int what = item > 0 ? item : saplingItem();
    if (!inv || what <= 0 || countInSlots(inv->slots.data(), INVENTORY_SLOTS, what) <= 0) return false;
    if (!plantSpotOk(w, t, x, z, item, factionOf(w, u))) return false;
    clearOrders(w, u);
    walkSolo(w, t, u, Vec2{ x, z }, 0);
    w.add(u, PlantOrder{ x, z, 0.0f, true, item });
    return true;
}

PropKind roadMarkKind() {
    static const PropKind out = [] {
        for (int k = 0; k < propKindCount(); ++k) {
            if (propInfo((PropKind)k).roadMark) return (PropKind)k;
        }
        return PropKind::Debris;
    }();
    return out;
}

bool roadMarkOk(World& w, const Terrain& t, int x, int z) {
    if (!t.inBounds(x, z) || !t.walkable(x, z) || foundationAt(w, x, z) != NO_OBJECT) return false;
    if (w.resource<DugRoads>().tiles.count(Terrain::cornerKey(x, z))) return false;
    return checkBuildSpot(w, t, roadMarkKind(), (float)x + 0.5f, (float)z + 0.5f, 0, FACTION_PLAYER) == BuildCheck::Ok;
}

int placeRoadMarks(World& w, const Terrain& t, int x0, int z0, int x1, int z1, int owner) {
    if (x0 > x1) std::swap(x0, x1);
    if (z0 > z1) std::swap(z0, z1);
    int laid = 0;
    for (int z = z0; z <= z1; ++z) {
        for (int x = x0; x <= x1 && laid < 400; ++x) {
            if (!roadMarkOk(w, t, x, z)) continue;
            placeBuiltProp(w, t, roadMarkKind(), (float)x + 0.5f, (float)z + 0.5f, 0.0f, owner, 0);
            ++laid;
        }
    }
    return laid;
}

void setRoadTile(World& w, Terrain& t, int x, int z, bool road) {
    DugRoads& dug = w.resource<DugRoads>();
    if (road) {
        t.setTileBiome(x, z, (uint8_t)Biome::Road);
        dug.tiles.insert(Terrain::cornerKey(x, z));
    } else {
        t.clearTileBiome(x, z);
        dug.tiles.erase(Terrain::cornerKey(x, z));
    }
}

void restoreRoads(World& w, Terrain& t) {
    std::unordered_map<long long, uint8_t> edits;
    for (long long key : w.resource<DugRoads>().tiles) edits[key] = (uint8_t)Biome::Road;
    t.setTileEdits(edits);
}

float roadPace(World& w, float x, float z) {
    const DugRoads& dug = w.resource<DugRoads>();
    if (dug.tiles.empty()) return 1.0f;
    return dug.tiles.count(Terrain::cornerKey((int)std::floor(x), (int)std::floor(z))) ? ROAD_SPEED : 1.0f;
}

// Once a game hour, each faction that runs by itself (the NPC factions, and yours in DEMO play) keeps wood growing in its
// claim: while it has fewer than REPLANT_TREES trees and Saplings of its own there, a Stump it is clearing is dug up for its
// Sapling by one of its idle units, which plants it in the outer part of the claim, out of the way of the buildings.
constexpr int REPLANT_TREES = 3;
void replantClaims(World& w, Terrain& t) {
    std::vector<ObjectId> nearby;
    for (const Claim& c : cachedClaims(w)) {
        if (c.camp || isMobFaction(c.owner) || !runsByItself(w, c.owner)) continue;
        nearby.clear();
        propsNear(w, c.x, c.z, c.radius, nearby);
        int own = 0;
        ObjectId stump = NO_OBJECT;
        for (ObjectId p : nearby) {
            const Prop* pp = w.get<Prop>(p);
            if (!pp || storeyOf(w, p) != 0) continue;
            const PropInfo& info = propInfo(pp->kind);
            const Owner* o = w.get<Owner>(p);
            if ((info.fellable || info.sapling) && o && o->faction == c.owner) ++own;
            if (info.stump && stump == NO_OBJECT && !w.has<LandJobMark>(p)) stump = p;
        }
        for (ObjectId u : w.view<PlantOrder>()) {
            if (factionOf(w, u) == c.owner) ++own;   // one on its way already
        }
        for (ObjectId u : w.view<ReplantAt>()) {
            if (factionOf(w, u) == c.owner) ++own;
        }
        if (own >= REPLANT_TREES || stump == NO_OBJECT) continue;
        // An idle unit of the faction, in the claim
        ObjectId planter = NO_OBJECT;
        for (ObjectId u : w.view<Entity, Transform, Inventory>()) {
            if (w.has<Mob>(u) || factionOf(w, u) != c.owner || w.has<Working>(u) || w.has<PropOrder>(u) || hasPlayerOrder(w, u)) continue;
            const Transform* ut = w.get<Transform>(u);
            if (std::hypot(ut->x - c.x, ut->z - c.z) > c.radius) continue;
            if (planter == NO_OBJECT || (hasTool(w, u, ToolKind::Shovel) && !hasTool(w, planter, ToolKind::Shovel))) planter = u;   // one with a Shovel first
        }
        if (planter == NO_OBJECT) continue;
        // A spot in the outer ring, tried round the claim from the hour
        const unsigned seed = (unsigned)(long long)(w.resource<WorldClock>().seconds / SECONDS_PER_HOUR) * 2654435761u + (unsigned)c.owner * 97u;
        for (int k = 0; k < 24; ++k) {
            const float turn = (float)((seed + (unsigned)k * 2399u) % 6283u) * 0.001f;
            const float r = c.radius * (0.78f + 0.04f * (float)(k % 4));
            const float x = std::floor(c.x + std::cos(turn) * r) + 0.5f, z = std::floor(c.z + std::sin(turn) * r) + 0.5f;
            if (!plantSpotOk(w, t, x, z, 0, c.owner)) continue;
            // It digs the Stump up (a Shovel's job, slow by hand), then plants the Sapling there
            if (orderLandJob(w, t, planter, stump, LandJob::DigUp)) {
                if (PropOrder* po = w.get<PropOrder>(planter)) po->automatic = false;   // its own tasks wait for it
                w.add(planter, ReplantAt{ x, z });
            }
            break;
        }
    }
}
namespace {
bool autoConstructs(World& w, ObjectId u) {
    const Behaviors* b = w.get<Behaviors>(u);
    if (!b || b->busy) return false;
    for (const BehaviorRule& r : b->rules) {
        if (r.kind == BehaviorKind::AutoConstruct && r.on) return true;
    }
    return false;
}
}

// Once a second: Road Marks nobody is digging are taken by units of their faction on Auto-Construct with nothing else to do,
// one with a Shovel first (by hand is slow), within ROAD_DIGGER_REACH tiles; a few a second
constexpr float ROAD_DIGGER_REACH = 40.0f;
void autoDigRoads(World& w, Terrain& t) {
    int sent = 0;
    for (ObjectId m : w.view<Prop, Transform, Owner>()) {
        if (sent >= 4) return;
        if (!propInfo(w.get<Prop>(m)->kind).roadMark || w.has<LandJobMark>(m)) continue;
        const int faction = w.get<Owner>(m)->faction;
        const Transform* mt = w.get<Transform>(m);
        ObjectId best = NO_OBJECT;
        float bestScore = 1e30f;
        for (ObjectId u : w.view<Entity, Transform, Behaviors>()) {
            if (w.has<Mob>(u) || factionOf(w, u) != faction || w.has<Working>(u) || w.has<PropOrder>(u) || hasPlayerOrder(w, u)) continue;
            if (w.has<Commandable>(u) && !w.has<Citizen>(u)) continue;   // your military take orders, not tasks
            if (!autoConstructs(w, u)) continue;
            const Transform* ut = w.get<Transform>(u);
            const float d = std::hypot(ut->x - mt->x, ut->z - mt->z);
            if (d > ROAD_DIGGER_REACH) continue;
            const float score = d + (hasTool(w, u, ToolKind::Shovel) ? 0.0f : 1000.0f);
            if (score < bestScore) {
                bestScore = score;
                best = u;
            }
        }
        if (best == NO_OBJECT || !orderLandJob(w, t, best, m, LandJob::DigRoad)) continue;
        if (PropOrder* po = w.get<PropOrder>(best)) po->automatic = false;   // its own tasks wait while it digs
        ++sent;
    }
}

// Once a game day, a faction that runs by itself (an NPC faction, or yours in DEMO play) lays a road from each Gate of its
// Perimeter toward its Altar, stopping short of the Altar's spot, on the tiles that may take one; its units on Auto-Construct
// dig it (autoDigRoads)
constexpr int NPC_ROAD_TILES = 40;
void layNpcRoads(World& w, Terrain& t) {
    for (const Claim& c : cachedClaims(w)) {
        if (c.camp || isMobFaction(c.owner) || !runsByItself(w, c.owner)) continue;
        int marks = 0;
        for (ObjectId m : w.view<Prop, Owner>()) {
            if (propInfo(w.get<Prop>(m)->kind).roadMark && w.get<Owner>(m)->faction == c.owner) ++marks;
        }
        if (marks > 0) continue;   // the last road is not dug yet
        for (ObjectId g : w.view<Prop, Transform, Owner>()) {
            const PropInfo& gi = propInfo(w.get<Prop>(g)->kind);
            if (!gi.perimeter || gi.solid || w.has<Blueprint>(g) || w.get<Owner>(g)->faction != c.owner) continue;
            const Transform* gt = w.get<Transform>(g);
            const float dx = c.x - gt->x, dz = c.z - gt->z, len = std::hypot(dx, dz);
            if (len < 4.0f || len > c.radius * 1.5f) continue;
            const int steps = std::min(NPC_ROAD_TILES, (int)len - 3);
            for (int i = 1; i <= steps; ++i) {
                const int x = (int)std::floor(gt->x + dx / len * (float)i), z = (int)std::floor(gt->z + dz / len * (float)i);
                if (roadMarkOk(w, t, x, z)) placeRoadMarks(w, t, x, z, x, z, c.owner);
            }
        }
    }
}
void landWorkSystem(World& w, Terrain& t, float dt) {
    const double clock = now(w);
    // Dug roads laid on the ground
    RoadsToLay& lay = w.resource<RoadsToLay>();
    for (const auto& [x, z] : lay.tiles) setRoadTile(w, t, x, z, true);
    lay.tiles.clear();
    RoadsNext& next = w.resource<RoadsNext>();
    for (const auto& [u, mark] : next.orders) {
        if (w.has<Entity>(u) && w.has<Prop>(mark) && !hasPlayerOrder(w, u)) orderLandJob(w, t, u, mark, LandJob::DigRoad);
    }
    next.orders.clear();
    for (ObjectId u : next.planters) {
        const ReplantAt* at = w.get<ReplantAt>(u);
        if (at && w.has<Entity>(u)) orderPlant(w, t, u, at->x, at->z);
        w.remove<ReplantAt>(u);
    }
    next.planters.clear();

    // Mounds sink back after their minute (counted in seconds of play)
    // (only those with a MoundLife: Prospecting gives one, and the hourly pass below gives one to a Mound loaded or placed otherwise)
    for (ObjectId m : w.view<MoundLife, Prop>()) {
        MoundLife& life = *w.get<MoundLife>(m);
        life.left -= dt;
        if (life.left <= 0.0f) {
            queueLog(w, lang("MISC_MOUND_GONE"), LogKind::Other, false);
            removeProp(w, m);
        }
    }

    // Plant orders: walked to, then planted
    for (ObjectId u : w.view<PlantOrder, Transform>()) {
        PlantOrder& o = *w.get<PlantOrder>(u);
        const Transform& ut = *w.get<Transform>(u);
        const float dx = ut.x - o.x, dz = ut.z - o.z;
        if (dx * dx + dz * dz <= 1.3f * 1.3f) {
            Inventory* inv = w.get<Inventory>(u);
            PropKind kind = saplingKind();
            const bool sapling = o.item <= 0;
            if (!sapling && !setsDownKind(o.item, kind)) inv = nullptr;
            if (plantSpotOk(w, t, o.x, o.z, o.item, factionOf(w, u)) && inv && takeOne(inv->slots.data(), INVENTORY_SLOTS, sapling ? saplingItem() : o.item)) {
                const ObjectId e = makeProp(w, kind, Transform{ o.x, t.heightAt(o.x, o.z), o.z });
                w.add(e, Owner{ factionOf(w, u) });
                if (sapling) w.add(e, Regrow{ propInfo(kind).regrowHours * SECONDS_PER_HOUR });
                queueLog(w, sapling ? langf("MISC_PLANTS", { nameOf(w, u) }) : langf("MISC_SETS_DOWN", { nameOf(w, u), lang(propInfo(kind).nameKey) }),
                         LogKind::Other, npcOnly(w, u));
                queueSoundFrom(w, Sfx::ItemMove, u);
            } else {
                queueLog(w, langf("MISC_PLANT_FAILS", { nameOf(w, u) }), LogKind::Other, npcOnly(w, u));
            }
            w.remove<PlantOrder>(u);
            w.remove<SoloMove>(u);
            continue;
        }
        if (w.has<SoloMove>(u)) continue;
        // Stopped short: walks again, and gives up after a few tries
        o.waited += dt;
        if (o.waited > 6.0f) {
            queueLog(w, langf("MISC_PLANT_FAILS", { nameOf(w, u) }), LogKind::Other, npcOnly(w, u));
            w.remove<PlantOrder>(u);
        } else if (std::fmod(o.waited, 2.0f) < dt) {
            walkSolo(w, t, u, Vec2{ o.x, o.z }, 0);
        }
    }

    // Grown back: a fed spent prop, a planted Sapling. The game time since the last step is counted off (none on the first step after
    // a load, and none when the clock is set back)
    LandClock& lc = w.resource<LandClock>();
    const double passed = lc.last >= 0.0 && clock > lc.last ? clock - lc.last : 0.0;
    lc.last = clock;
    for (ObjectId e : w.view<Regrow, Prop>()) {
        Regrow& r = *w.get<Regrow>(e);
        r.left -= passed;
        if (r.left > 0.0 || w.has<LandJobMark>(e)) continue;
        const PropKind into = regrowsKind(w.get<Prop>(e)->kind);
        if (into == w.get<Prop>(e)->kind) {
            w.remove<Regrow>(e);
            continue;
        }
        for (ObjectId u : w.view<Working>()) {
            if (w.get<Working>(u)->prop == e) w.remove<Working>(u);
        }
        replaceProp(w, e, into);
    }

    // Once a second: job marks nobody is sent to or works any more are taken off
    lc.tidy += dt;
    if (lc.tidy >= 1.0f) {
        lc.tidy = 0.0f;
        std::set<ObjectId> meant;
        for (ObjectId u : w.view<Working>()) meant.insert(w.get<Working>(u)->prop);
        for (ObjectId u : w.view<PropOrder>()) meant.insert(w.get<PropOrder>(u)->prop);
        for (ObjectId p : w.view<LandJobMark>()) {
            if (!meant.count(p)) w.remove<LandJobMark>(p);
        }
        // A replanter whose dig was cut short (called away, its Stump gone) forgets the spot, so its faction may send another
        for (ObjectId u : w.view<ReplantAt>()) {
            if (!w.has<PropOrder>(u) && !w.has<Working>(u)) w.remove<ReplantAt>(u);
        }
        autoDigRoads(w, t);
    }
    // Once a game hour: a Sapling put down some other way (a level, the Developer panel) starts growing
    const long long hour = (long long)std::floor(clock / SECONDS_PER_HOUR);
    if (lc.hour != hour) {
        lc.hour = hour;
        const PropKind sapling = saplingKind();
        for (ObjectId e : w.view<Prop>()) {
            if (propInfo(w.get<Prop>(e)->kind).mound && !w.has<MoundLife>(e)) w.add(e, MoundLife{});
            if (w.get<Prop>(e)->kind == sapling && !w.has<Regrow>(e)) {
                w.add(e, Regrow{ propInfo(sapling).regrowHours * SECONDS_PER_HOUR });
            }
        }
        replantClaims(w, t);
        if (hour % 24 == 6) layNpcRoads(w, t);   // once a day, in the morning
        stewardHour(w, t);   // benches, orders, research, prospecting, tools, feeding and hauling (npc_steward.h)
    }
    stewardTripSystem(w, t, dt);
}

float toolSpeedOfItem(int item, ToolKind kind) { return itemToolSpeed(item, kind); }
int landStoneItem() { return stoneItem(); }

std::string landInfoLine(World& w, ObjectId prop) {
    const Prop* p = w.get<Prop>(prop);
    if (!p) return std::string();
    const PropInfo& info = propInfo(p->kind);
    if (info.mound) return langf("MISC_MOUND_LEFT", { std::to_string(std::max(0, (int)std::ceil(w.has<MoundLife>(prop) ? w.get<MoundLife>(prop)->left : MOUND_SECONDS))) });
    if (const VehicleCargo* c = w.get<VehicleCargo>(prop); c && !c->nodes.empty()) {
        std::string names;
        for (const CargoNode& n : c->nodes) names += (names.empty() ? "" : ", ") + lang(propInfo(n.kind).nameKey);
        return langf("MISC_CARGO", { names });
    }
    if (const Regrow* r = w.get<Regrow>(prop)) {
        const int hours = std::max(1, (int)std::ceil(r->left / SECONDS_PER_HOUR));
        return langf(info.sapling ? "MISC_SAPLING_GROWS" : "MISC_GROWS_BACK_IN", { std::to_string(hours) });
    }
    if (!info.regrowsInto.empty() && info.regrowStone > 0) return langf("MISC_FEED_TO_GROW", { std::to_string(info.regrowStone) });
    if (info.runsOutAfter > 0) {
        const NodeTaken* nt = w.get<NodeTaken>(prop);
        return langf("MISC_NODE_LEFT", { std::to_string(info.runsOutAfter - (nt ? nt->count : 0)) });
    }
    return std::string();
}

bool shovelInHand(World& w, ObjectId u) {
    const Equipment* eq = w.get<Equipment>(u);
    return eq && itemToolSpeed(eq->items[GearSlot::MainHand], ToolKind::Shovel) > 0.0f;
}

const char* prospectBlock(World& w, ObjectId u, int* minutesLeft) {
    if (!w.has<Entity>(u) || w.has<Mob>(u)) return "MISC_SELECT_UNIT_FIRST";
    if (!shovelInHand(w, u)) return "MISC_PROSPECT_NEEDS_SHOVEL";
    if (const ProspectedAt* at = w.get<ProspectedAt>(u)) {
        const double left = at->seconds + PROSPECT_COOLDOWN_HOURS * SECONDS_PER_HOUR - now(w);
        if (left > 0.0) {
            if (minutesLeft) *minutesLeft = std::max(1, (int)std::ceil(left / 60.0));
            return "MISC_PROSPECT_WAIT";
        }
    }
    return nullptr;
}

int widgetItem() {
    static const int out = [] {
        for (int id = 1; id < 1000; ++id) {
            if (isGizmo(id)) return id;
        }
        return 0;
    }();
    return out;
}

int moundWidgets(ObjectId mound, double clock) {
    unsigned h = (unsigned)mound * 2654435761u ^ (unsigned)(long long)(clock * 7.0) * 40503u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    if (h % 100u < 5u) return 20;
    return 1 + (int)((h >> 8) % 5u);
}

ObjectId prospect(World& w, Terrain& t, ObjectId u) {
    if (prospectBlock(w, u)) return NO_OBJECT;
    const Transform* ut = w.get<Transform>(u);
    PropKind mound{};
    bool found = false;
    for (int k = 0; k < propKindCount() && !found; ++k) {
        if (propInfo((PropKind)k).mound) {
            mound = (PropKind)k;
            found = true;
        }
    }
    if (!found || !ut) return NO_OBJECT;
    // Spots tried round the unit at random-looking turns and distances, from its id and the clock
    unsigned h = (unsigned)u * 747796405u + (unsigned)(long long)now(w) * 2891336453u;
    for (int tries = 0; tries < 60; ++tries) {
        h = h * 1664525u + 1013904223u;
        const float turn = (float)(h % 3600u) * 0.0017453293f;
        h = h * 1664525u + 1013904223u;
        const float dist = PROSPECT_MIN_TILES + (float)(h % 1000u) * 0.001f * (PROSPECT_MAX_TILES - PROSPECT_MIN_TILES);
        const float x = std::floor(ut->x + std::cos(turn) * dist) + 0.5f, z = std::floor(ut->z + std::sin(turn) * dist) + 0.5f;
        const int tx = (int)std::floor(x), tz = (int)std::floor(z);
        if (!t.inBounds(tx, tz) || !t.walkable(tx, tz) || foundationAt(w, tx, tz) != NO_OBJECT) continue;
        if (checkBuildSpot(w, t, mound, x, z, 0, FACTION_PLAYER) != BuildCheck::Ok) continue;
        const ObjectId m = makeProp(w, mound, Transform{ x, t.heightAt(x, z), z });
        w.add(m, MoundLife{});
        if (ProspectedAt* at = w.get<ProspectedAt>(u)) at->seconds = now(w);
        else w.add(u, ProspectedAt{ now(w) });
        // Which way, as the compass is read on the map (north is -z)
        static const char* WAYS[8] = { "MISC_WAY_E", "MISC_WAY_SE", "MISC_WAY_S", "MISC_WAY_SW", "MISC_WAY_W", "MISC_WAY_NW", "MISC_WAY_N", "MISC_WAY_NE" };
        const int way = ((int)std::lround(std::atan2(z - ut->z, x - ut->x) / 0.785398163f) + 8) % 8;
        queueLog(w, langf("MISC_PROSPECT_FOUND", { nameOf(w, u), std::to_string((int)std::lround(dist)), lang(WAYS[way]) }), LogKind::Other, npcOnly(w, u), Tint::Green);
        queueSoundFrom(w, Sfx::Drop, u);
        orderLandJob(w, t, u, m, LandJob::DigMound);
        return m;
    }
    return NO_OBJECT;
}