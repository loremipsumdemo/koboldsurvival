#include "raid_mode.h"
#include "alarm.h"
#include "behavior_groups.h"
#include "bombs.h"
#include "build.h"
#include "building.h"
#include "calendar.h"
#include "commerce.h"
#include "factions.h"
#include "game_tables.h"
#include "inventory.h"
#include "items.h"
#include "npc_roles.h"
#include "props.h"
#include "raid.h"
#include "schedule.h"
#include "systems.h"
#include "wheelbarrow.h"
#include <algorithm>
#include <cmath>

namespace {
// Up to `most` of the points, spread out: each next one the point furthest from the ones taken and from `away` (none nearer it than
// awayGap), and none nearer another than gap. The same points in the same order always give the same ones.
std::vector<Vec2> spreadOut(const std::vector<Vec2>& points, int most, float gap, Vec2 away, float awayGap) {
    std::vector<Vec2> out;
    std::vector<float> far(points.size());
    for (size_t i = 0; i < points.size(); ++i) far[i] = std::hypot(points[i].x - away.x, points[i].z - away.z);
    std::vector<bool> allowed(points.size());
    for (size_t i = 0; i < points.size(); ++i) allowed[i] = far[i] >= awayGap;
    while ((int)out.size() < most) {
        int best = -1;
        for (size_t i = 0; i < points.size(); ++i) {
            if (allowed[i] && (best < 0 || far[i] > far[(size_t)best])) best = (int)i;
        }
        if (best < 0 || (!out.empty() && far[(size_t)best] < gap)) break;
        const Vec2 p = points[(size_t)best];
        out.push_back(p);
        for (size_t i = 0; i < points.size(); ++i) far[i] = std::min(far[i], std::hypot(points[i].x - p.x, points[i].z - p.z));
    }
    return out;
}

// Where the town's citizens stand: a free floor tile beside a ground floor barrel (inside its building)
std::vector<Vec2> citizenSpots(const RaidTownLayout& L) {
    std::set<std::pair<int, int>> floor, used;
    std::vector<std::pair<int, int>> barrels;
    for (const PlanPiece& p : L.design.plan.pieces) {
        if (p.level != 0) continue;
        const std::pair<int, int> tile{ (int)std::floor(p.x), (int)std::floor(p.z) };
        if (p.kind == PropKind::Foundation) floor.insert(tile);
        else used.insert(tile);
        if (p.kind == PropKind::Barrel) barrels.push_back(tile);
    }
    std::vector<Vec2> out;
    static const int DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
    for (const auto& [bx, bz] : barrels) {
        for (int k = 0; k < 4; ++k) {
            const std::pair<int, int> n{ bx + DX[k], bz + DZ[k] };
            if (!floor.count(n) || used.count(n)) continue;
            out.push_back(Vec2{ (float)(L.x + n.first) + 0.5f, (float)(L.z + n.second) + 0.5f });
            break;
        }
    }
    return out;
}

void fillWith(Storage& st, int item, int count) {
    for (ItemStack& s : st.slots) {
        if (count <= 0) break;
        if (s.count > 0 && s.item != item) continue;
        const int n = std::min(count, stackLimit(item) - std::max(0, s.count));
        if (n <= 0) continue;
        s = ItemStack{ item, std::max(0, s.count) + n };
        count -= n;
    }
}

ObjectId homeProp(World& w, Terrain& t, PropKind kind, float x, float z) {
    const ObjectId e = makeProp(w, kind, Transform{ x, t.heightAt(x, z), z });
    if (e != NO_OBJECT) w.add(e, Owner{ FACTION_PLAYER });
    return e;
}
}

RaidTownLayout raidTownLayout(unsigned seed) {
    RaidTownLayout L;
    L.seed = seed;
    L.design = designCityBase(seed, L.roads, L.boulders, L.trees);
    L.x = RAID_TOWN_WORLD / 2 - L.design.plan.w / 2;
    L.z = RAID_TOWN_Z;
    L.ground.assign((size_t)RAID_TOWN_WORLD * RAID_TOWN_WORLD, 1);
    auto paint = [&](const std::vector<std::pair<int, int>>& tiles, uint8_t value) {
        for (const auto& [x, z] : tiles) {
            const int gx = L.x + x, gz = L.z + z;
            if (gx >= 0 && gz >= 0 && gx < RAID_TOWN_WORLD && gz < RAID_TOWN_WORLD) L.ground[(size_t)gz * RAID_TOWN_WORLD + gx] = value;
        }
    };
    paint(L.roads, 2);
    paint(L.boulders, 3);   // boulders: rock ground nobody walks on, a Boulder standing on each tile
    L.inX = (float)L.x;
    L.inZ = (float)L.z;
    for (const auto& [x, z] : L.roads) {
        if ((float)(L.z + z) >= L.inZ) L.inX = (float)(L.x + x) + 0.5f, L.inZ = (float)(L.z + z) + 0.5f;
    }
    L.homeX = L.inX;
    L.homeZ = L.inZ + RAID_HOME_SOUTH;
    return L;
}

RaidTownStock stockRaidBase(World& w, int faction, int barrelIngots) {
    RaidTownStock out;
    const int ingot = itemTagged(ITEM_TAG_IRON_INGOT);
    for (ObjectId e : w.view<Prop, Owner>()) {
        if (w.get<Owner>(e)->faction != faction) continue;
        const PropKind k = w.get<Prop>(e)->kind;
        if (k == PropKind::Barrel) {
            ++out.barrels;
            Storage* st = w.get<Storage>(e);
            const Transform* tr = w.get<Transform>(e);
            if (barrelIngots <= 0 || !st || st->slots.empty() || !tr) continue;
            // As many times barrelIngots as its building is tougher than wood (the foundation under it, on any floor)
            const ObjectId ground = foundationAt(w, tileOf(tr->x), tileOf(tr->z));
            const double tough = ground != NO_OBJECT ? materialToughness(materialOf(w, ground)) : 1.0;
            const int n = std::min(stackLimit(ingot), (int)std::lround(barrelIngots * tough));
            st->slots[0] = ItemStack{ ingot, n };
            out.stock += n;
            continue;
        }
        Storage* st = w.get<Storage>(e);
        if (!st || (k != PropKind::WoodStockpile && k != PropKind::StoneStockpile)) continue;
        ++out.piles;
        const int item = k == PropKind::WoodStockpile ? itemTagged(ITEM_TAG_WOOD_LOG) : itemTagged(ITEM_TAG_STONE);
        for (ItemStack& slot : st->slots) {
            slot = ItemStack{ item, stackLimit(item) };
            out.stock += stackLimit(item);
        }
    }
    return out;
}

RaidTownStock placeRaidTown(World& w, Terrain& t, const RaidTownLayout& L, int faction) {
    PropKind boulder{}, tree{};
    propKindNamed("Boulder", boulder);
    propKindNamed("Tree", tree);
    unsigned spin = 12345u;
    auto stand = [&](const std::vector<std::pair<int, int>>& tiles, PropKind kind) {
        for (const auto& [x, z] : tiles) {
            const float gx = (float)(L.x + x) + 0.5f, gz = (float)(L.z + z) + 0.5f;
            if (gx < 0.0f || gz < 0.0f || gx >= (float)RAID_TOWN_WORLD || gz >= (float)RAID_TOWN_WORLD) continue;
            spin = spin * 1103515245u + 12345u;
            makeProp(w, kind, Transform{ gx, t.heightAt(gx, gz), gz }, (float)(spin >> 16) / 65536.0f * 6.2831853f);
        }
    };
    stand(L.trees, tree);   // trees stand on ordinary ground (the prop is in the way, the ground is not)
    stand(L.boulders, boulder);
    const int missed = buildPlanNow(w, t, L.design.plan, L.x, L.z, faction, BuildMaterial::Wood);
    RaidTownStock out = stockRaidBase(w, faction, RAID_TOWN_BARREL_INGOTS);
    out.missed = missed;
    return out;
}

void startRaid(World& w, Terrain& t, Rng& rng, const RaidTownLayout& L, int town, RaidDefenders defenders, int hours, double now) {
    w.resource<EveryoneAtWar>().on = true;   // before anyone is made: the town's units are made hostile to you
    w.resource<RaidState>() = RaidState{};
    w.resource<BombTally>() = BombTally{};
    w.resource<BombedAt>() = BombedAt{};
    w.resource<AlarmAreas>() = AlarmAreas{};
    w.resource<NoLockpicking>().factions.insert(FACTION_PLAYER);
    RaidModeState& rm = w.resource<RaidModeState>();
    rm = RaidModeState{};
    rm.on = true;
    rm.seed = L.seed;
    rm.defenders = defenders;
    rm.hours = hours;
    rm.town = town;
    rm.endClock = now + (double)hours * SECONDS_PER_HOUR;
    rm.x0 = (float)L.x;
    rm.z0 = (float)L.z;
    rm.x1 = (float)(L.x + L.design.plan.w);
    rm.z1 = (float)(L.z + L.design.plan.d);

    // Home: the Raider Barrel with a Standing Torch beside it (so it is easy to find at night) and the barrel of spare Bombs, the
    // bombers before them, the haulers behind, each with a Wagon
    const float hx = L.homeX, hz = L.homeZ;
    PropKind raiderBarrel = PropKind::Barrel;
    propKindNamed("RaiderBarrel", raiderBarrel);
    rm.barrel = homeProp(w, t, raiderBarrel, hx - 1.5f, hz - 2.0f);
    homeProp(w, t, PropKind::StandingTorch, hx - 3.0f, hz - 2.0f);
    // It takes anything brought home, the town's logs and stone too (a store's Allowed Items leave those out at first)
    if (rm.barrel != NO_OBJECT) w.add(rm.barrel, StoreFilter{ STORE_ALL });
    rm.bombBarrel = homeProp(w, t, PropKind::Barrel, hx + 1.5f, hz - 2.0f);
    // Every kind of bomb: the Bombs, then the Mega and Omega Bombs (bombItems(), weakest first)
    const std::vector<int>& kinds = bombItems();
    if (Storage* st = w.get<Storage>(rm.bombBarrel)) {
        for (int b : kinds) fillWith(*st, b, b == bombItem() ? RAID_MODE_SPARE_BOMBS : RAID_MODE_SPARE_BIG_BOMBS);
    }
    for (int k = 0; k < RAID_MODE_BOMBERS + RAID_MODE_HAULERS; ++k) {
        const bool hauler = k >= RAID_MODE_BOMBERS;
        const int col = hauler ? k - RAID_MODE_BOMBERS : k;
        const float x = hx - 3.0f + (float)col * 2.0f, z = hz + (hauler ? 3.0f : 1.0f);
        const ObjectId u = spawnUnit(w, t, rng, FACTION_PLAYER, x, z);
        if (u == NO_OBJECT) continue;
        if (!hauler) {
            if (Inventory* inv = w.get<Inventory>(u)) {
                for (int b : kinds) addToInventory(*inv, b, b == bombItem() ? RAID_MODE_BOMBS : RAID_MODE_BIG_BOMBS);
            }
        } else if (const ObjectId wagon = homeProp(w, t, PropKind::Wagon, x, z + 2.0f); wagon != NO_OBJECT) {
            startPushing(w, u, wagon);   // already holding it
        }
    }
    rm.bombsStart = raidBombsLeft(w);

    // The defenders: never asleep in a raid (every hour a work hour); guards at posts spread over the roads, away from the way in;
    // citizens in buildings spread over the town
    if (defenders == RaidDefenders::Empty) return;
    BehaviorGroups& bg = behaviorGroups(w, town);
    bg.schedule.hours.fill((unsigned char)Activity::Work);
    for (Schedule& s : bg.groupSchedules) s.hours.fill((unsigned char)Activity::Work);
    ++bg.version;
    std::vector<Vec2> roads;
    for (const auto& [x, z] : L.roads) roads.push_back(Vec2{ (float)(L.x + x) + 0.5f, (float)(L.z + z) + 0.5f });
    const Vec2 wayIn{ L.inX, L.inZ };
    for (const Vec2& p : spreadOut(roads, RAID_TOWN_GUARDS, RAID_GUARD_SPACING, wayIn, RAID_GUARD_FROM_HOME)) {
        const ObjectId u = spawnUnit(w, t, rng, town, p.x, p.z);
        if (u != NO_OBJECT) makeNpcFortified(w, u, p);
    }
    if (defenders != RaidDefenders::Awake) return;
    for (const Vec2& p : spreadOut(citizenSpots(L), RAID_TOWN_CITIZENS, 0.0f, wayIn, 0.0f)) {
        const ObjectId u = spawnUnit(w, t, rng, town, p.x, p.z);
        if (u != NO_OBJECT) makeNpcCitizen(w, u, p);
    }
}

int raidBombsLeft(World& w) {
    int n = 0;
    for (ObjectId u : w.view<Entity, Faction, Inventory>()) {
        if (w.get<Faction>(u)->id == FACTION_PLAYER) n += bombsIn(*w.get<Inventory>(u));
    }
    for (ObjectId e : w.view<Prop, Owner, Storage>()) {
        if (w.get<Owner>(e)->faction != FACTION_PLAYER) continue;
        const Storage* st = w.get<Storage>(e);
        for (int b : bombItems()) n += countInSlots(st->slots.data(), (int)st->slots.size(), b);
    }
    return n;
}

void raidModeSystem(World& w, double clock) {
    RaidModeState& rm = w.resource<RaidModeState>();
    if (!rm.on || rm.over) return;
    // Loot in the Raider Barrel is scored and taken out; anything else stays
    if (Storage* st = w.get<Storage>(rm.barrel)) {
        bool any = false;
        for (ItemStack& s : st->slots) {
            if (s.item == 0 || s.count <= 0 || stolenFromOf(s.item) != rm.town) continue;
            rm.score += (long long)valueOf(s.item) * s.count;
            rm.taken[baseItemId(s.item)] += s.count;
            s = ItemStack{};
            any = true;
        }
        if (any) propStorageChanged(w, rm.barrel);
    }
    for (ObjectId u : w.view<Entity, Faction>()) {
        const int f = w.get<Faction>(u)->id;
        if (f != FACTION_PLAYER && f != rm.town) continue;
        if (outCold(w, u)) (f == FACTION_PLAYER ? rm.raidersDowned : rm.defendersDowned).insert(u);
        // The town keeps watch all night, and nobody of it leaves a post for food
        if (Needs* n = w.get<Needs>(u); n && f == rm.town) {
            n->rested = n->maxRested;
            n->hunger = n->maxHunger;
            n->comfort = n->maxComfort;
        }
    }
    // Town awake: once a Bomb has gone off in the town, all of it is the town's village for the alarm
    if (rm.defenders == RaidDefenders::Awake && w.resource<BombedAt>().seconds.count(rm.town)) {
        AlarmAreas& aa = w.resource<AlarmAreas>();
        if (aa.areas.empty()) aa.areas.push_back(AlarmArea{ rm.town, rm.x0, rm.z0, rm.x1, rm.z1 });
    }
    if (clock >= rm.endClock) rm.over = true;
}
