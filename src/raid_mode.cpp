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
#include "combat.h"
#include "equip.h"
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
    auto G = [&](int x, int z) -> uint8_t& { return L.ground[(size_t)z * RAID_TOWN_WORLD + x]; };
    const int bx0 = std::max(1, L.x), bz0 = std::max(1, L.z);
    const int bx1 = std::min(RAID_TOWN_WORLD - 2, L.x + L.design.plan.w), bz1 = std::min(RAID_TOWN_WORLD - 2, L.z + L.design.plan.d);
    {   // A one-tile gap in a road (road on both sides of it, across or along) is road too, so the roads read as one
        std::vector<std::pair<int, int>> gaps;
        for (int z = bz0; z < bz1; ++z)
            for (int x = bx0; x < bx1; ++x)
                if (G(x, z) == 1 && ((G(x - 1, z) == 2 && G(x + 1, z) == 2) || (G(x, z - 1) == 2 && G(x, z + 1) == 2))) gaps.push_back({ x, z });
        for (const auto& [x, z] : gaps) G(x, z) = 2;
    }
    // The way in: the southernmost tile of the biggest road network (corners touching count as joined), not a stub cut off from it
    {
        std::vector<int> net((size_t)RAID_TOWN_WORLD * RAID_TOWN_WORLD, -1);
        int bestSize = 0;
        L.inX = (float)L.x;
        L.inZ = (float)L.z;
        for (int z = bz0; z < bz1; ++z)
            for (int x = bx0; x < bx1; ++x) {
                if (G(x, z) != 2 || net[(size_t)z * RAID_TOWN_WORLD + x] >= 0) continue;
                const int id = z * RAID_TOWN_WORLD + x;
                std::vector<std::pair<int, int>> todo{ { x, z } };
                net[(size_t)id] = id;
                int size = 0, sx = x, sz = z;
                while (!todo.empty()) {
                    const auto [cx, cz] = todo.back();
                    todo.pop_back();
                    ++size;
                    if (cz > sz) sx = cx, sz = cz;
                    for (int dz = -1; dz <= 1; ++dz)
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int nx = cx + dx, nz = cz + dz;
                            if (nx < bx0 || nz < bz0 || nx >= bx1 || nz >= bz1 || G(nx, nz) != 2) continue;
                            int& n = net[(size_t)nz * RAID_TOWN_WORLD + nx];
                            if (n >= 0) continue;
                            n = id;
                            todo.push_back({ nx, nz });
                        }
                }
                if (size > bestSize) bestSize = size, L.inX = (float)sx + 0.5f, L.inZ = (float)sz + 0.5f;
            }
    }
    // Roads out of the town, so it sits on roads that come from somewhere: west, north and east from its furthest road tile that way,
    // and always south from its way in, straight past the raiders' home first (RAID_HOME_SOUTH), then on. Each winds (its heading
    // drifts, kept within about 50 degrees of straight out) to the edge of the ground, and puts out a short side road partway along.
    // Three tiles wide, as the town's own; only the ground is painted (no tiles join L.roads).
    if (!L.roads.empty()) {
        std::pair<int, int> ends[3] = { L.roads[0], L.roads[0], L.roads[0] };   // west, north, east
        for (const auto& r : L.roads) {
            if (r.first < ends[0].first) ends[0] = r;
            if (r.second < ends[1].second) ends[1] = r;
            if (r.first > ends[2].first) ends[2] = r;
        }
        unsigned spin = seed * 2654435761u + 977u;
        auto frand = [&](float lo, float hi) {
            spin = spin * 1664525u + 1013904223u;
            return lo + (hi - lo) * (float)((spin >> 8) & 0xFFFF) / 65535.0f;
        };
        auto mark = [&](int cx, int cz) {
            for (int oz = -1; oz <= 1; ++oz)
                for (int ox = -1; ox <= 1; ++ox) {
                    const int gx = cx + ox, gz = cz + oz;
                    if (gx < 0 || gz < 0 || gx >= RAID_TOWN_WORLD || gz >= RAID_TOWN_WORLD) continue;
                    L.ground[(size_t)gz * RAID_TOWN_WORLD + gx] = 2;   // over a Boulder's rock too: the road comes first
                }
        };
        // A winding road from (x, z) heading `out` (radians; 0 east, pi/2 south), `straight` tiles straight first, `most` tiles at most
        // (0: to the edge). Returns where it was after `branchAt` tiles, for a side road (or no branch when branchAt is 0).
        auto wind = [&](float x, float z, float out, int straight, int most, int branchAt, float& bx, float& bz, float& bAngle) {
            float a = out, turn = 0.0f;
            int nextTurn = straight;
            for (int k = 0; most == 0 || k < most; ++k) {
                const int cx = (int)std::floor(x), cz = (int)std::floor(z);
                if (cx < 0 || cz < 0 || cx >= RAID_TOWN_WORLD || cz >= RAID_TOWN_WORLD) break;
                mark(cx, cz);
                if (k == branchAt && branchAt > 0) bx = x, bz = z, bAngle = a;
                if (k >= straight) {
                    if (k >= nextTurn) {
                        turn = frand(-0.07f, 0.07f);
                        nextTurn = k + (int)frand(12.0f, 32.0f);
                    }
                    a += turn;
                    const float off = std::remainder(a - out, 6.2831853f);
                    if (std::fabs(off) > 0.9f) a = out + (off > 0.0f ? 0.9f : -0.9f), turn = -turn;   // never back toward the town
                }
                x += std::cos(a);
                z += std::sin(a);
            }
        };
        const float OUT[3] = { 3.14159265f, -1.5707963f, 0.0f };   // west, north, east
        auto road = [&](float x, float z, float out, int straight) {
            float bx = x, bz = z, ba = out;
            const int branchAt = straight + (int)frand(20.0f, 50.0f);
            wind(x, z, out, straight, 0, branchAt, bx, bz, ba);
            if (bx != x || bz != z) {
                float ux = 0, uz = 0, ua = 0;
                const float side = frand(0.0f, 1.0f) < 0.5f ? -1.0f : 1.0f;
                wind(bx, bz, ba + side * frand(0.8f, 1.3f), 3, (int)frand(15.0f, 35.0f), 0, ux, uz, ua);
            }
        };
        for (int d = 0; d < 3; ++d) road((float)(L.x + ends[d].first) + 0.5f, (float)(L.z + ends[d].second) + 0.5f, OUT[d], 6);
        road(L.inX, L.inZ, 1.5707963f, (int)RAID_HOME_SOUTH + 8);   // south, through the raiders' home
        // The roads were laid first: no Tree, Boulder, Standing Torch or other loose prop of the plan stands on one (a building's
        // pieces stay, the road running under it)
        auto onRoad = [&](int px, int pz) {
            const int gx = L.x + px, gz = L.z + pz;
            return gx >= 0 && gz >= 0 && gx < RAID_TOWN_WORLD && gz < RAID_TOWN_WORLD && L.ground[(size_t)gz * RAID_TOWN_WORLD + gx] == 2;
        };
        auto offRoads = [&](std::vector<std::pair<int, int>>& tiles) {
            tiles.erase(std::remove_if(tiles.begin(), tiles.end(), [&](const std::pair<int, int>& p) { return onRoad(p.first, p.second); }),
                        tiles.end());
        };
        offRoads(L.trees);
        offRoads(L.boulders);
        std::set<long long> built;
        for (const PlanPiece& p : L.design.plan.pieces) {
            if (propInfo(p.kind).foundation) built.insert((long long)std::floor(p.z) * 100000LL + (long long)std::floor(p.x));
        }
        auto& pieces = L.design.plan.pieces;
        pieces.erase(std::remove_if(pieces.begin(), pieces.end(), [&](const PlanPiece& p) {
                         const PropInfo& info = propInfo(p.kind);
                         const int px = (int)std::floor(p.x), pz = (int)std::floor(p.z);
                         if (p.level != 0 || info.foundation || info.wallRule || info.door || built.count((long long)pz * 100000LL + px)) return false;
                         return onRoad(px, pz);
                     }),
                     pieces.end());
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

// Each a town of its own, harder as they go: the first two empty (wood, then stone and iron behind the doors), then the Watch, then
// the town awake. The scores to reach are a few wooden barrels' worth of Iron Ingots (30 each) up to a Vault's; checked by DEMO play, each won in 1 to 4 minutes at x1
const RaidMission RAID_MISSIONS[RAID_MISSION_COUNT] = {
    { "UILABEL_RAID_MISSION_1", "UILABEL_RAID_MISSION_1_BRIEF", 11, RaidDefenders::Empty, 2, 2, 8, 0, 360 },
    { "UILABEL_RAID_MISSION_2", "UILABEL_RAID_MISSION_2_BRIEF", 23, RaidDefenders::Empty, 2, 2, 4, 4, 720 },
    { "UILABEL_RAID_MISSION_3", "UILABEL_RAID_MISSION_3_BRIEF", 37, RaidDefenders::Watch, 4, 2, 8, 2, 600 },
    { "UILABEL_RAID_MISSION_4", "UILABEL_RAID_MISSION_4_BRIEF", 51, RaidDefenders::Watch, 4, 4, 8, 4, 5000 },
    { "UILABEL_RAID_MISSION_5", "UILABEL_RAID_MISSION_5_BRIEF", 64, RaidDefenders::Awake, 4, 4, 8, 4, 1000 },
};

RaidSetup missionSetup(int mission) {
    const RaidMission& m = RAID_MISSIONS[std::clamp(mission, 0, RAID_MISSION_COUNT - 1)];
    RaidSetup s;
    s.kind = RaidKind::Mission;
    s.mission = std::clamp(mission, 0, RAID_MISSION_COUNT - 1);
    s.seed = m.seed;
    s.defenders = m.defenders;
    s.hours = RAID_MISSION_LIMIT_HOURS;
    s.bombers = m.bombers, s.haulers = m.haulers, s.bombs = m.bombs, s.bigBombs = m.bigBombs;
    s.target = m.target;
    return s;
}

void startRaid(World& w, Terrain& t, Rng& rng, const RaidTownLayout& L, int town, const RaidSetup& setup, double now) {
    const RaidDefenders defenders = setup.defenders;
    const int hours = setup.kind == RaidKind::Endless ? 0 : std::max(1, setup.hours);
    w.resource<EveryoneAtWar>().on = true;   // before anyone is made: the town's units are made hostile to you
    w.resource<RaidState>() = RaidState{};
    w.resource<BombTally>() = BombTally{};
    w.resource<BombedAt>() = BombedAt{};
    w.resource<AlarmAreas>() = AlarmAreas{};
    w.resource<NoLockpicking>().factions.insert(FACTION_PLAYER);
    RaidModeState& rm = w.resource<RaidModeState>();
    rm = RaidModeState{};
    rm.on = true;
    rm.setup = setup;
    rm.seed = L.seed;
    rm.defenders = defenders;
    rm.hours = hours;
    rm.town = town;
    rm.startClock = now;
    rm.endClock = hours > 0 ? now + (double)hours * SECONDS_PER_HOUR : 1e300;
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
        // The spares go with the raid's own load: the usual barrel for the usual load, none beside a mission's or a custom load of none
        const bool usual = setup.kind == RaidKind::Timed || setup.kind == RaidKind::Endless;
        for (int b : kinds) {
            const int each = b == bombItem() ? setup.bombs : setup.bigBombs;
            const int spare = usual ? (b == bombItem() ? RAID_MODE_SPARE_BOMBS : RAID_MODE_SPARE_BIG_BOMBS) : each * setup.bombers;
            if (spare > 0) fillWith(*st, b, spare);
        }
    }
    const int bombers = std::clamp(setup.bombers, 0, RAID_CUSTOM_MOST_RAIDERS), haulers = std::clamp(setup.haulers, 0, RAID_CUSTOM_MOST_RAIDERS);
    for (int k = 0; k < bombers + haulers; ++k) {
        const bool hauler = k >= bombers;
        const int col = hauler ? k - bombers : k;
        // Rows of up to 8, bombers before, haulers behind with their Wagons
        const float x = hx - 7.0f + (float)(col % 8) * 2.0f, z = hz + (hauler ? 4.0f + (float)(col / 8) * 4.0f : 1.0f - (float)(col / 8) * 1.5f);
        const ObjectId u = spawnUnit(w, t, rng, FACTION_PLAYER, x, z);
        if (u == NO_OBJECT) continue;
        // Fighting gear of the kind the town's own folk are given (randomHostileGear; arrows with a bow), so a raider hit can fight back
        // (raid.h, RAID_FIGHT_REACH); with no gear at all it could not, and every fight was lost
        if (Equipment* q = w.get<Equipment>(u)) {
            *q = randomHostileGear(rng);
            if (const RangedProfile* rp = rangedProfileOf(q->items[GearSlot::MainHand]); rp && w.get<Inventory>(u)) {
                for (const ItemDef& d : itemDatabase()) {
                    if (hasTag(d, rp->ammoTag)) {
                        addToInventory(*w.get<Inventory>(u), d.id, 30);
                        break;
                    }
                }
            }
        }
        if (!hauler) {
            if (Inventory* inv = w.get<Inventory>(u)) {
                for (int b : kinds) {
                    const int n = b == bombItem() ? setup.bombs : setup.bigBombs;
                    if (n > 0) addToInventory(*inv, b, n);
                }
            }
        } else if (const ObjectId wagon = homeProp(w, t, PropKind::Wagon, x, z + 2.0f); wagon != NO_OBJECT) {
            startPushing(w, u, wagon);   // already holding it
        }
    }
    rm.bombsStart = raidBombsLeft(w);

    // DEMO play: every raider of yours is one of a band of the raider AI (raid.h), the bombers with their bombs, the haulers with the
    // Wagons they hold; home is the Raider Barrel, where what they bring is scored
    RaidDemoPlay& demo = w.resource<RaidDemoPlay>();
    demo = RaidDemoPlay{ setup.demo, rm.barrel, rm.bombBarrel, {} };
    for (int b : kinds) demo.load[b] = b == bombItem() ? setup.bombs : setup.bigBombs;
    rm.homeX = hx;
    rm.homeZ = hz;
    rm.demoLevel = -1;
    rm.haulers.clear();
    for (ObjectId u : w.view<Entity, Faction>()) {
        if (w.get<Faction>(u)->id == FACTION_PLAYER && barrowOf(w, u) != NO_OBJECT) rm.haulers.insert(u);
    }
    raidDemoSync(w);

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

void raidDemoSync(World& w) {
    RaidModeState& rm = w.resource<RaidModeState>();
    const int rule = std::clamp(factionRules(w, FACTION_PLAYER).demo, 0, 2);
    if (rule >= 2) rm.setup.demo = true;   // the game plays the whole raid: a DEMO raid, never on a table
    const int level = rm.setup.demo ? 2 : rule;
    if (level == rm.demoLevel) return;
    rm.demoLevel = level;
    w.resource<RaidDemoPlay>().on = level > 0;
    int strategy = 0;
    for (size_t i = 0; i < attackStrategies().size(); ++i) {
        if (attackStrategies()[i].name == std::string("together_two")) strategy = (int)i;   // the best attack of the raid tests
    }
    for (ObjectId u : w.view<Entity, Faction, Transform>()) {
        if (w.get<Faction>(u)->id != FACTION_PLAYER) continue;
        const bool wants = level >= 2 || (level == 1 && rm.haulers.count(u));
        if (wants && !w.has<RaidUnit>(u)) {
            // One of a band of the raider AI (raid.h): the bombers with their bombs, the haulers with the Wagons they hold; home is
            // the Raider Barrel, where what they bring is scored
            if (Behaviors* b = w.get<Behaviors>(u)) b->passive = true;
            RaidUnit ru;
            ru.band = 0;
            ru.target = rm.town;
            ru.strategy = strategy;
            ru.hasHome = true;
            ru.homeX = rm.homeX;
            ru.homeZ = rm.homeZ;
            ru.wagon = rm.haulers.count(u) ? barrowOf(w, u) : NO_OBJECT;
            const Inventory* inv = w.get<Inventory>(u);
            ru.carrier = rm.haulers.count(u) || !inv || bombsIn(*inv) <= 0;
            w.add(u, ru);
        } else if (!wants && w.has<RaidUnit>(u)) {
            // Yours again: what the raider AI had it doing stops (loot it carried is lost), and it stands for your orders
            w.remove<RaidSteal>(u);
            w.remove<PlantBomb>(u);
            w.remove<RaidCarry>(u);
            w.remove<RaidWagonHome>(u);
            w.remove<RaidAfraid>(u);
            w.remove<SoloMove>(u);
            w.remove<RaidUnit>(u);
            if (Behaviors* b = w.get<Behaviors>(u)) b->passive = false;
        }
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
    raidDemoSync(w);   // DEMO play turned on or off mid-raid (Faction tab, Settings)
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
    // A mission is won the moment its score is reached
    if (rm.setup.kind == RaidKind::Mission && rm.setup.target > 0 && rm.score >= rm.setup.target) {
        rm.wonClock = clock;
        rm.over = true;
    }
    // Endless: over once every raider is down (out cold or dead)
    if (rm.hours == 0) {
        bool anyUp = false, any = false;
        for (ObjectId u : w.view<Entity, Faction>()) {
            if (w.get<Faction>(u)->id != FACTION_PLAYER) continue;
            any = true;
            anyUp = anyUp || !outCold(w, u);
        }
        if (any && !anyUp) rm.over = true;
    }
    if (rm.ended) rm.over = true;
}
