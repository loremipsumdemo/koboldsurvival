// The Debug Room's Tests scene: short test cases, each set out exactly as it needs (pieces built, units placed with their roles,
// timers aged) so that only the thing under test has to happen, checked once a game second, stopped as soon as it passes or can no
// longer pass, with a cap in game seconds and a hard cap of 3 real minutes. docs/test-plan.md has the plan; docs/debug-room.md how
// to run them (`test <name>`, `test <area>`, `test all` on the control channel, or Test-Kobold in tools/kobold_control.ps1).
//
// Also here: the NPC sanity watch, run in every live scene. An NPC unit whose village is on alarm or that has a foe near it, and that
// goes on with something else (a craft, a haul, a dance, a bed) for SANITY_GRACE game seconds, is flagged with what it was doing.
// The tests only set out and measure: any fix goes into the simulation, so real games get it.
#include "app.h"
#include "alarm.h"
#include "behavior.h"
#include "build.h"
#include "building.h"
#include "calendar.h"
#include "camp_kit.h"
#include "claims.h"
#include "combat.h"
#include "factions.h"
#include "felling.h"
#include "bombs.h"
#include "siege.h"
#include "hostility.h"
#include "inventory.h"
#include "items.h"
#include "mobs.h"
#include "npc_builders.h"
#include "npc_roles.h"
#include "props.h"
#include "squads.h"
#include "systems.h"
#include "airship.h"
#include "gates.h"
#include "language.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>

int debugTestsScene();   // app_debug_room.cpp

namespace {
constexpr double TEST_REAL_MOST_MS = 180000.0;   // 3 real minutes, set-up included
constexpr int TEST_SPEED = 16;
constexpr int SANITY_GRACE = 5;                  // game seconds an NPC may go on with something else under threat
constexpr float TEST_X = 96.0f, TEST_Z = 96.0f;  // the base's Altar
constexpr int TEST_STOCK = 3000;
constexpr int TEST_FOE_HP_TIMES = 25;
constexpr double GAME_HOUR_LIVE = SECONDS_PER_HOUR / GAME_SECONDS_PER_REAL_SECOND;   // live seconds a game hour takes

enum CaseId {
    FellChop, FellClaimSweep, FellRegrow, FellInWay, FellGuardsChop,
    PerimeterGaps, PerimeterRate, RolesBuildFirst,
    AlarmOnOff, AlarmGuards, AlarmCitizensHide, AlarmStaysOn,
    SanityRecreation, SanityNight,
    BombDoorFour, BombWallEight, BombArea, BombPlant, StabilityOverhang,
    BossWallReach, BossUnitReach,
    CaseCount
};
struct Case {
    const char* name;
    double cap;    // live seconds (a game hour is GAME_HOUR_LIVE of them)
    double hour;   // the hour the scene starts at: noon, unless the case is about night, sleep or free time
    const char* what;
};
const Case CASES[CaseCount] = {
    { "felling.chop", 240, 12, "one tree marked: felled to a stump, the stump cleared" },
    { "felling.claim_sweep", 90, 12, "20 trees in a claim: all but one marked at the hourly look" },
    { "felling.regrow", 120, 12, "an unmarked stump felled 23.5 game hours ago: a tree again at the next hourly look" },
    { "felling.in_way", 900, 12, "a finished ring with one gap and trees beside it: the trees in the way are felled, the gap built" },
    { "felling.guards_chop", 900, 12, "only guards, a tree on the one gap: the guards fell it and close the ring" },
    { "perimeter.gaps", 900, 12, "a finished ring with 6 gaps: laid every quarter hour and built until secure" },
    { "perimeter.rate", 1500, 12, "an empty claim, 24 units, walls-all-hands: the whole ring, pieces built per game hour" },
    { "roles.build_first", 900, 12, "8 guards and 8 citizens, a ring with 6 gaps: every guard builds until it is secure" },
    { "alarm.on_off", 300, 12, "a bear in the village: alarm on, the bear downed, alarm off" },
    { "alarm.guards", 300, 12, "a bear inside a whole ring: guards target it, hit it and down it" },
    { "alarm.citizens_hide", 120, 12, "a bear in the village: the citizens hide within 15 s" },
    { "alarm.stays_on", 120, 12, "the alarm's end rules: caged counts gone, inside the edge keeps it on, beyond it does not" },
    { "sanity.recreation", 180, 15, "a bear arrives in free time: nobody plays, dances or sits on while it is about" },
    { "sanity.night", 180, 23, "a bear arrives at night: nobody sleeps on or works on while it is about" },
    { "bomb.door_four", 120, 12, "bombs one after another at a wooden door: it stands after 3, breaks on the 4th" },
    { "bomb.wall_eight", 200, 12, "bombs one after another at a wooden wall: it stands after 7, breaks on the 8th" },
    { "bomb.area", 30, 12, "one bomb by a door of a house with an upper floor: the 9 pieces in its 3x3x3 are hit, nothing else" },
    { "bomb.plant", 60, 12, "a unit of yours carrying a Bomb is sent to plant it at a door: planted, the Bomb gone from it, the door hit" },
    { "stability.overhang", 10, 12, "a 10x3 house with a whole upper floor loses its walls past the 3rd column: floor within 4 tiles stays, beyond falls" },
    { "boss.wall_reach", 600, 12, "a boss at a built Perimeter: it strikes the wall from the front of its body, breaks in, strikes the Altar" },
    { "boss.unit_reach", 120, 12, "a boss against 8 swordsmen: it strikes from its body's edge, they strike its edge, not its middle" },
};

bool up(World& w, ObjectId e) {
    const Needs* n = w.get<Needs>(e);
    return w.has<Entity>(e) && !outCold(w, e) && !inPrisonerCage(w, e) && (!n || n->hp > 0);
}

int testFaction(int n) {
    int slot = 2 * n + 2;
    if (slot == playerSlot()) ++slot;
    return paletteFactionId(slot);
}

const Claim* claimOf(World& w, int faction) {
    for (const Claim& c : cachedClaims(w)) {
        if (!c.camp && c.owner == faction) return &c;
    }
    return nullptr;
}

ObjectId tree(App& a, float x, float z) {
    return makeProp(a.world, treeKind(), Transform{ x, a.terrain.standHeight(x, z), z });
}

// Perimeter pieces of a faction: built, and laid but not built
void perimeterPieces(World& w, int faction, int& built, int& laid) {
    built = laid = 0;
    for (ObjectId p : w.view<Prop, Owner>()) {
        if (!propInfo(w.get<Prop>(p)->kind).perimeter || w.get<Owner>(p)->faction != faction) continue;
        (w.has<Blueprint>(p) ? laid : built) += 1;
    }
}

const char* roleName(World& w, ObjectId u) {
    if (w.has<Fortified>(u)) return "guard";
    if (w.has<SquadMember>(u) && !w.has<Citizen>(u)) return "soldier";
    return "citizen";
}
}

// ---- Setting a case out

void App::testBase(int faction, float x, float z, int units, int guards, bool bows, int military) {
    placeCampKit(world, terrain, faction, x, z, 0.0f, false, TEST_STOCK);
    FactionRules rules = factionRules(world, faction);
    rules.buildOrder = BuildOrder::PerimeterFirst;
    rules.fortified = units > 0 ? (int)std::lround(100.0 * guards / units) : 0;
    rules.military = units > 0 ? (int)std::lround(100.0 * military / units) : 0;
    setFactionRules(world, faction, rules);
    const int bow = itemTagged("bow_long"), arrow = itemTagged("arrow");
    for (int u = 0; u < units; ++u) {
        const float r = 5.0f + 0.9f * std::sqrt((float)u) * 1.6f, b = (float)u * 2.3999632f;
        const ObjectId e = spawnUnit(world, terrain, rng, faction, x + r * std::cos(b), z + r * std::sin(b));
        if (e == NO_OBJECT) continue;
        tests.units.push_back(e);
        if (bows) {
            if (Equipment* q = world.get<Equipment>(e)) {
                q->items[GearSlot::MainHand] = bow;
                q->items[GearSlot::OffHand] = 0;
            }
            if (Inventory* inv = world.get<Inventory>(e)) addToInventory(*inv, arrow, 150);
        }
    }
    debugRoom.sides.push_back({ faction, factionName(faction), units });
    tests.faction = faction;
    tests.cx = x;
    tests.cz = z;
    tests.guards = guards;
    tests.military = military;
}

// Homes and claims settled, then the roles given at once (the hourly look keeps them, as the rules say the same shares)
void App::testSettle() {
    settleFactionHomes(world, terrain);
    settleClaimOwnership(world);
    int k = 0;
    for (ObjectId u : tests.units) {
        if (!world.has<Entity>(u)) continue;
        if (k < tests.guards) makeNpcFortified(world, u, Vec2{ tests.cx, tests.cz });
        else if (k < tests.guards + tests.military) makeNpcMilitary(world, u);
        else makeNpcCitizen(world, u, Vec2{ tests.cx, tests.cz });
        ++k;
    }
}

// A bear with TEST_FOE_HP_TIMES its health, so a threat lasts long enough (about a game minute against a dozen archers) for the
// alarm, the hiding and the sanity watch to be seen at work, not over in two seconds
ObjectId App::toughBear(float x, float z) {
    const ObjectId b = spawnMob(world, terrain, rng, MobKind::Bear, mobFaction(MobKind::Bear), x, z);
    if (b == NO_OBJECT) return b;
    world.add(b, HealthScale{ (float)TEST_FOE_HP_TIMES });
    if (Needs* n = world.get<Needs>(b)) n->maxHp = n->hp = n->maxHp * TEST_FOE_HP_TIMES;
    return b;
}

void App::buildTestScene() {
    const int id = std::clamp(tests.current, 0, CaseCount - 1);
    tests.state = TestRun::State{};
    tests.units.clear();
    tests.hour = CASES[id].hour;
    world.resource<EveryoneAtPeace>().on = false;
    const int f = testFaction(0);
    auto spot = [&](float x, float z, float distance) { debugRoom.spots.push_back(DebugRoom::Spot{ CASES[id].name, x, z, distance }); };
    auto bear = [&](float x, float z) {
        const ObjectId b = toughBear(x, z);
        tests.state.foes.push_back(b);
        return b;
    };
    switch ((CaseId)id) {
    case FellChop: {
        testBase(f, TEST_X, TEST_Z, 12, 0, false);
        testSettle();
        const ObjectId t = tree(*this, TEST_X + 8.5f, TEST_Z + 3.5f);
        markToFell(world, t, f, true);
        tests.state.ids.push_back(t);
        tests.state.spots.push_back(Vec2{ TEST_X + 8.5f, TEST_Z + 3.5f });
        spot(TEST_X + 8.5f, TEST_Z + 3.5f, 18.0f);
        break;
    }
    case FellClaimSweep: {
        testBase(f, TEST_X, TEST_Z, 12, 0, false);
        testSettle();
        for (int k = 0; k < 20; ++k) {
            const float r = 6.0f + 12.0f * (float)k / 19.0f, b = (float)k * 2.3999632f;
            tree(*this, std::floor(TEST_X + r * std::cos(b)) + 0.5f, std::floor(TEST_Z + r * std::sin(b)) + 0.5f);
        }
        spot(TEST_X, TEST_Z, 40.0f);
        break;
    }
    case FellRegrow: {
        const float x = TEST_X + 0.5f, z = TEST_Z + 0.5f;
        tests.state.ids.push_back(makeProp(world, stumpKind(), Transform{ x, terrain.standHeight(x, z), z }));
        tests.state.spots.push_back(Vec2{ x, z });
        spot(x, z, 12.0f);
        break;
    }
    case FellInWay:
    case FellGuardsChop: {
        const bool guardsOnly = id == FellGuardsChop;
        testBase(f, TEST_X, TEST_Z, guardsOnly ? 8 : 16, guardsOnly ? 8 : 4, false);
        testSettle();
        const std::vector<Vec2> gaps = layPerimeterWithGaps(world, terrain, f, 1);
        if (gaps.empty()) break;
        const Vec2 g = gaps[0];
        const float dx = g.x - TEST_X, dz = g.z - TEST_Z, d = std::max(0.01f, std::hypot(dx, dz));
        if (guardsOnly) {
            tests.state.ids.push_back(tree(*this, std::floor(g.x) + 0.5f, std::floor(g.z) + 0.5f));
        } else {
            // Beside the gap, out and in: in the way only by their footprints
            for (float s : { 1.7f, -1.7f }) tests.state.ids.push_back(tree(*this, std::floor(g.x + s * dx / d) + 0.5f, std::floor(g.z + s * dz / d) + 0.5f));
        }
        tests.state.spots.push_back(g);
        spot(g.x, g.z, 20.0f);
        break;
    }
    case PerimeterGaps:
    case RolesBuildFirst: {
        const bool roles = id == RolesBuildFirst;
        testBase(f, TEST_X, TEST_Z, roles ? 16 : 24, roles ? 8 : 6, false);
        testSettle();
        tests.state.spots = layPerimeterWithGaps(world, terrain, f, 6);
        spot(TEST_X, TEST_Z, 50.0f);
        break;
    }
    case PerimeterRate:
        testBase(f, TEST_X, TEST_Z, 24, 19, false);
        testSettle();
        spot(TEST_X, TEST_Z, 50.0f);
        break;
    case AlarmOnOff:
    case AlarmCitizensHide:
        testBase(f, TEST_X, TEST_Z, id == AlarmOnOff ? 12 : 16, 4, true);
        testSettle();
        bear(TEST_X + (id == AlarmOnOff ? 10.0f : 12.0f), TEST_Z);
        spot(TEST_X, TEST_Z, 30.0f);
        break;
    case AlarmGuards:
        testBase(f, TEST_X, TEST_Z, 12, 6, true);
        testSettle();
        layPerimeterWithGaps(world, terrain, f, 0);
        bear(TEST_X + 6.0f, TEST_Z);
        spot(TEST_X, TEST_Z, 30.0f);
        break;
    case AlarmStaysOn: {
        testBase(f, TEST_X, TEST_Z, 12, 0, false);
        testSettle();
        bear(TEST_X + 10.0f, TEST_Z);
        const ObjectId cage = placeBuiltProp(world, terrain, PropKind::PrisonerCage, TEST_X - 8.0f, TEST_Z, 0.0f);
        tests.state.ids.push_back(cage);
        spot(TEST_X, TEST_Z, 40.0f);
        break;
    }
    case BombDoorFour:
    case BombWallEight:
    case BombArea:
    case BombPlant: {
        // A 5x5 wooden house, walls round it, a door in the middle of its east side, an upper floor over it all (bomb.area)
        const int x0 = (int)TEST_X, z0 = (int)TEST_Z;
        placeFoundation(world, terrain, x0, z0, x0 + 4, z0 + 4, f);
        for (int z = z0; z <= z0 + 4; ++z) {
            for (int x = x0; x <= x0 + 4; ++x) {
                if (x != x0 && x != x0 + 4 && z != z0 && z != z0 + 4) continue;
                const bool door = x == x0 + 4 && z == z0 + 2;
                const ObjectId p = placePiece(world, terrain, door ? PropKind::WoodDoor : PropKind::WoodWall, x, z, f, BuildMaterial::Wood, 0, door ? 1 : 0);
                if (door) tests.state.ids.push_back(p);
                if (id == BombWallEight && x == x0 + 2 && z == z0 + 4) tests.state.ids.insert(tests.state.ids.begin(), p);
            }
        }
        if (id == BombArea) {
            for (int z = z0; z <= z0 + 4; ++z) {
                for (int x = x0; x <= x0 + 4; ++x) placePiece(world, terrain, PropKind::UpperFloor, x, z, f, BuildMaterial::Wood, 0);
            }
        }
        // Where the bombs go: just outside the door, or the wall in the middle of the south side
        tests.state.spots.push_back(id == BombWallEight ? Vec2{ (float)x0 + 2.5f, (float)z0 + 5.5f } : Vec2{ (float)x0 + 5.5f, (float)z0 + 2.5f });
        if (id == BombPlant) {
            const ObjectId u = spawnUnit(world, terrain, rng, FACTION_PLAYER, (float)x0 + 14.0f, (float)z0 + 2.5f);
            if (Inventory* inv = world.get<Inventory>(u)) addToInventory(*inv, bombItem(), 1);
            tests.units.push_back(u);
        }
        spot((float)x0 + 2.5f, (float)z0 + 2.5f, 16.0f);
        break;
    }
    case StabilityOverhang: {
        const int x0 = (int)TEST_X, z0 = (int)TEST_Z;
        placeFoundation(world, terrain, x0, z0, x0 + 9, z0 + 2, f);
        for (int z = z0; z <= z0 + 2; ++z) {
            for (int x = x0; x <= x0 + 9; ++x) {
                if (x == x0 || x == x0 + 9 || z == z0 || z == z0 + 2) placePiece(world, terrain, PropKind::WoodWall, x, z, f, BuildMaterial::Wood, 0);
                placePiece(world, terrain, PropKind::UpperFloor, x, z, f, BuildMaterial::Wood, 0);
            }
        }
        spot((float)x0 + 5.0f, (float)z0 + 1.5f, 18.0f);
        break;
    }
    case BossWallReach:
        testBase(f, TEST_X, TEST_Z, 0, 0, false);
        testSettle();
        layPerimeterWithGaps(world, terrain, f, 0);
        spot(TEST_X, TEST_Z, 60.0f);
        break;
    case BossUnitReach: {
        testBase(f, TEST_X, TEST_Z, 8, 0, false);
        testSettle();
        int shortSword = 0;
        for (const ItemDef& d : itemDatabase()) {
            if (d.name == "Short Sword" && shortSword == 0) shortSword = d.id;
        }
        for (ObjectId u : tests.units) {
            if (Equipment* q = world.get<Equipment>(u)) q->items[GearSlot::MainHand] = shortSword;
        }
        const ObjectId b = spawnMob(world, terrain, rng, MobKind::Manticore, -1, TEST_X + 14.0f, TEST_Z);
        tests.state.foes.push_back(b);
        spot(TEST_X + 7.0f, TEST_Z, 30.0f);
        break;
    }
    case SanityRecreation:
    case SanityNight:
        testBase(f, TEST_X, TEST_Z, 20, 6, true);
        testSettle();
        spot(TEST_X, TEST_Z, 30.0f);
        break;
    case CaseCount:
        break;
    }
}

// ---- Checking a case, once a game second: 1 passed, -1 failed, 0 still going (tests.state.note says how it stands)

int App::testCheck() {
    TestRun::State& s = tests.state;
    const double t = debugRoom.liveSeconds;
    auto mark = [&](const std::string& k) {
        if (!s.at.count(k)) s.at[k] = t;
    };
    auto at = [&](const std::string& k) { return s.at.count(k) ? s.at[k] : -1.0; };
    char line[400];
    const int f = tests.faction;
    switch ((CaseId)tests.current) {
    case FellChop: {
        if (s.ids.empty()) return -1;
        const Vec2 p = s.spots[0];
        bool stump = false;
        ObjectId stumpId = NO_OBJECT;
        for (ObjectId e : world.view<Prop, Transform>()) {
            const Transform* tr = world.get<Transform>(e);
            if (propInfo(world.get<Prop>(e)->kind).stump && std::hypot(tr->x - p.x, tr->z - p.z) < 0.6f) {
                stump = true;
                stumpId = e;
            }
        }
        if (!world.has<Prop>(s.ids[0])) mark("felled");
        if (stump) mark("stump");
        // Who is at the stump: working it, or on a Clear Junk step for it
        int working = 0, going = 0;
        for (ObjectId u : tests.units) {
            const Working* wk = world.get<Working>(u);
            if (wk && wk->prop == stumpId && stumpId != NO_OBJECT) ++working;
            const Behaviors* b = world.get<Behaviors>(u);
            if (b && b->busy && b->stepProp == stumpId && stumpId != NO_OBJECT) ++going;
        }
        const PropWork* pw = stumpId != NO_OBJECT ? world.get<PropWork>(stumpId) : nullptr;
        std::snprintf(line, sizeof line, "felled at %.0f s, stump cleared at %.0f s; stump marked %d, %d working it, %d going, progress %.2f",
                      at("felled"), at("felled") >= 0.0 && !stump ? t : -1.0, stumpId != NO_OBJECT && world.has<FellMark>(stumpId) ? 1 : 0,
                      working, going, pw ? pw->progress : -1.0);
        s.note = line;
        return at("felled") >= 0.0 && !stump ? 1 : 0;
    }
    case FellClaimSweep: {
        const Claim* c = claimOf(world, f);
        if (!c) return -1;
        int marked = 0, kept = 0;
        for (ObjectId e : world.view<Prop, Transform>()) {
            const PropInfo& info = propInfo(world.get<Prop>(e)->kind);
            const Transform* tr = world.get<Transform>(e);
            if ((!info.fellable && !info.stump) || std::hypot(tr->x - c->x, tr->z - c->z) > c->radius) continue;
            (world.has<FellMark>(e) ? marked : kept) += 1;
        }
        std::snprintf(line, sizeof line, "%d marked, %d kept, claim radius %.0f", marked, kept, c->radius);
        s.note = line;
        return kept == 1 && marked >= 15 ? 1 : 0;
    }
    case FellRegrow: {
        if (!s.at.count("aged")) {
            for (ObjectId e : s.ids) {
                if (world.has<Prop>(e)) world.add(e, StumpSince{ world.resource<WorldClock>().seconds - 23.5 * SECONDS_PER_HOUR });
            }
            mark("aged");
        }
        const Vec2 p = s.spots[0];
        for (ObjectId e : world.view<Prop, Transform>()) {
            const Transform* tr = world.get<Transform>(e);
            if (propInfo(world.get<Prop>(e)->kind).fellable && std::hypot(tr->x - p.x, tr->z - p.z) < 0.6f) mark("tree");
        }
        std::snprintf(line, sizeof line, "a tree again at %.0f s (%.1f game h)", at("tree"), at("tree") / GAME_HOUR_LIVE);
        s.note = line;
        return at("tree") >= 0.0 ? 1 : 0;
    }
    case FellInWay:
    case FellGuardsChop:
    case PerimeterGaps:
    case PerimeterRate:
    case RolesBuildFirst: {
        int built = 0, laid = 0;
        perimeterPieces(world, f, built, laid);
        int marked = 0, gone = 0;
        for (ObjectId e : s.ids) {
            if (!world.has<Prop>(e)) ++gone;
            else if (world.has<FellMark>(e)) ++marked;
        }
        // Who builds or clears: the guards, and the gate's keepers and posts' guards among them
        int guards = 0, keepers = 0;
        for (ObjectId u : tests.units) {
            if (!world.has<Fortified>(u)) continue;
            ++guards;
            if (world.has<GateKeeper>(u) || world.has<GuardPostDuty>(u)) ++keepers;
            const bool working = world.has<BuildJob>(u) || world.has<Working>(u);
            if (working) s.worked.insert(u);
            if (working && (world.has<GateKeeper>(u) || world.has<GuardPostDuty>(u))) s.keepersWorked.insert(u);
        }
        // The pieces built each game hour
        const int hourNow = (int)(t / GAME_HOUR_LIVE);
        if (s.hour < 0) {
            s.builtAtHour = built;
            s.hour = hourNow;
        } else if (hourNow != s.hour) {
            s.perHour.push_back(built - s.builtAtHour);
            s.builtAtHour = built;
            s.hour = hourNow;
        }
        const bool secure = perimeterState(world, f) == 1;
        if (secure) mark("secure");
        int peak = 0;
        for (int n : s.perHour) peak = std::max(peak, n);
        std::snprintf(line, sizeof line, "ring %d built, %d laid; secure at %.0f s (%.1f game h); trees %d marked, %d gone of %zu; "
                      "guards %zu of %d worked, keepers %d (%zu worked); peak %d pieces a game hour",
                      built, laid, at("secure"), at("secure") / GAME_HOUR_LIVE, marked, gone, s.ids.size(), s.worked.size(), guards, keepers,
                      s.keepersWorked.size(), peak);
        s.note = line;
        if (!secure) return 0;
        if (tests.current == RolesBuildFirst) return (int)s.worked.size() * 4 >= guards * 3 ? 1 : -1;
        return 1;
    }
    case AlarmOnOff:
    case AlarmGuards:
    case AlarmCitizensHide: {
        if (s.foes.empty()) return -1;
        const ObjectId b = s.foes[0];
        const bool alarm = villageAlarm(world, f);
        if (alarm) mark("on");
        if (!up(world, b) && !s.at.count("down")) {
            const Needs* n = world.get<Needs>(b);
            s.why = std::string("entity ") + (world.has<Entity>(b) ? "yes" : "gone") + ", out cold " + (outCold(world, b) ? "yes" : "no") +
                    ", caged " + (inPrisonerCage(world, b) ? "yes" : "no") + ", hp " + (n ? std::to_string(n->hp) + "/" + std::to_string(n->maxHp) : "-");
            mark("down");
        }
        if (at("down") >= 0.0 && !alarm) mark("off");
        int target = 0, citizens = 0, hiding = 0, fighting = 0;
        for (ObjectId u : tests.units) {
            if (!up(world, u)) continue;
            const Combat* c = world.get<Combat>(u);
            const bool onIt = c && c->target == b;
            if (world.has<Fortified>(u) && onIt) ++target;
            if (world.has<Citizen>(u) && !world.has<Fortified>(u)) {
                ++citizens;
                hiding += world.has<Sheltering>(u) ? 1 : 0;
                fighting += onIt ? 1 : 0;
            }
        }
        if (target > 0) mark("targeted");
        const Needs* bn = world.get<Needs>(b);
        if (bn && bn->hp < bn->maxHp) mark("hit");
        if (tests.current == AlarmCitizensHide && at("on") >= 0.0 && citizens > 0 && hiding * 10 >= citizens * 9) mark("hidden");
        std::snprintf(line, sizeof line, "alarm on at %.0f s, bear targeted at %.0f s, hit at %.0f s, down at %.0f s, alarm off at %.0f s; "
                      "citizens %d up, %d hiding (all hid at %.0f s), %d fighting; bear down: %s",
                      at("on"), at("targeted"), at("hit"), at("down"), at("off"), citizens, hiding, at("hidden"), fighting, s.why.c_str());
        s.note = line;
        if (tests.current == AlarmOnOff) return at("off") >= 0.0 ? (at("on") >= 0.0 && at("on") <= 3.0 && at("off") - at("down") <= 3.0 ? 1 : -1) : 0;
        if (tests.current == AlarmGuards) return at("down") >= 0.0 ? (at("targeted") >= 0.0 ? 1 : -1) : 0;
        if (at("hidden") >= 0.0) return at("hidden") - at("on") <= 15.0 ? 1 : -1;
        return at("on") >= 0.0 && t - at("on") > 20.0 ? -1 : 0;
    }
    case AlarmStaysOn: {
        if (s.foes.empty() || s.ids.empty()) return -1;
        const Claim* c = claimOf(world, f);
        if (!c) return -1;
        const bool alarm = villageAlarm(world, f);
        // A bear inside: the alarm goes on; it is caged: off; another just inside the edge (claim + ALARM_MARGIN): on; past it: off
        auto putAt = [&](ObjectId e, float r) {
            if (Transform* tr = world.get<Transform>(e)) {
                tr->x = c->x + r;
                tr->z = c->z;
                tr->y = terrain.standHeight(tr->x, tr->z);
            }
            world.remove<SoloMove>(e);
            if (Combat* cb = world.get<Combat>(e)) cb->target = NO_OBJECT;
        };
        if (alarm && !s.at.count("on1")) mark("on1");
        if (s.at.count("on1") && !s.at.count("caged")) {
            const ObjectId b = s.foes[0], cage = s.ids[0];
            if (Transform* tr = world.get<Transform>(b)) *tr = *world.get<Transform>(cage);
            world.remove<SoloMove>(b);
            world.add(b, Occupying{ cage });
            if (Lock* lk = world.get<Lock>(cage)) {
                lk->locked = true;
                lk->faction = f;
            }
            mark("caged");
        }
        if (s.at.count("caged") && !alarm) mark("off1");
        if (s.at.count("off1") && s.foes.size() < 2) {
            s.foes.push_back(toughBear(c->x + c->radius + 2.0f, c->z));
            mark("edge");
        }
        if (s.foes.size() >= 2) {
            if (!s.at.count("on2")) putAt(s.foes[1], c->radius + 2.0f);
            if (alarm && s.at.count("edge")) mark("on2");
            if (s.at.count("on2")) {
                if (!s.at.count("out")) mark("out");
                putAt(s.foes[1], c->radius + ALARM_MARGIN + 6.0f);
                if (!alarm) mark("off2");
            }
        }
        std::snprintf(line, sizeof line, "on at %.0f s, caged at %.0f s, off at %.0f s; at the edge at %.0f s, on at %.0f s; past it at %.0f s, off at %.0f s",
                      at("on1"), at("caged"), at("off1"), at("edge"), at("on2"), at("out"), at("off2"));
        s.note = line;
        if (at("off2") >= 0.0) {
            const bool fast = at("off1") - at("caged") <= 3.0 && at("on2") - at("edge") <= 3.0 && at("off2") - at("out") <= 3.0;
            return fast ? 1 : -1;
        }
        return 0;
    }
    case SanityRecreation:
    case SanityNight: {
        if (t >= 20.0 && s.foes.empty()) {
            s.foes.push_back(toughBear(tests.cx + 10.0f, tests.cz));
            mark("bear");
        }
        if (!s.foes.empty() && !up(world, s.foes[0])) mark("down");
        std::snprintf(line, sizeof line, "bear in at %.0f s, down at %.0f s", at("bear"), at("down"));
        s.note = line;
        if (at("down") >= 0.0 && t - at("down") >= SANITY_GRACE + 2.0) return sanity.flaggedCount == 0 ? 1 : -1;
        return 0;
    }
    case CaseCount:
        break;
    }
    return -1;
}

// ---- The NPC sanity watch

void App::sanityTick() {
    if (debugRoom.liveSeconds < sanity.nextLook) return;
    sanity.nextLook = std::floor(debugRoom.liveSeconds) + 1.0;
    for (ObjectId u : world.view<Entity, Behaviors, Transform>()) {
        if (world.has<Mob>(u) || world.has<Commandable>(u) || !up(world, u)) {
            sanity.badFor.erase(u);
            continue;
        }
        const int f = factionOf(world, u);
        const bool alarm = villageAlarm(world, f);
        const bool near = !alarm && hostileNear(world, u);
        if (!alarm && !near) {
            sanity.badFor.erase(u);
            continue;
        }
        const Combat* c = world.get<Combat>(u);
        const bool fighting = c && c->target != NO_OBJECT && world.has<Entity>(c->target) && up(world, c->target);
        if (fighting || world.has<Sheltering>(u) || world.has<Fleeing>(u) || world.has<PlayingDead>(u) || world.has<Carrying>(u)) {
            sanity.badFor.erase(u);
            continue;
        }
        const Behaviors* b = world.get<Behaviors>(u);
        const bool guard = world.has<Fortified>(u) || (world.has<SquadMember>(u) && !world.has<Citizen>(u));
        std::string doing;
        if (const Occupying* o = world.get<Occupying>(u)) {
            doing = world.has<Prop>(o->prop) ? std::string("in a ") + lang(propInfo(world.get<Prop>(o->prop)->kind).nameKey) : "in a prop";
        } else if (const Working* wk = world.get<Working>(u)) {
            doing = world.has<Prop>(wk->prop) ? std::string("working a ") + lang(propInfo(world.get<Prop>(wk->prop)->kind).nameKey) : "working";
        } else if (b && b->busy && b->step.kind != BehaviorKind::Rescue && b->step.kind != BehaviorKind::DealWithDowned) {
            doing = behaviorKey(b->step.kind);
        } else if (alarm && guard && !world.has<SoloMove>(u)) {
            doing = "standing idle (a guard or soldier)";
        } else if (alarm && !guard) {
            doing = "not hiding";
        }
        if (doing.empty()) {
            sanity.badFor.erase(u);
            continue;
        }
        if (++sanity.badFor[u] != SANITY_GRACE) continue;
        ++sanity.flaggedCount;
        if (sanity.flagged.size() < 40) {
            char line[300];
            std::snprintf(line, sizeof line, "%.0f s  %s (%s, %s): %s while %s", debugRoom.liveSeconds, nameOf(world, u).c_str(),
                          factionName(f).c_str(), roleName(world, u), doing.c_str(), alarm ? "its village is on alarm" : "a foe is near");
            sanity.flagged.push_back(line);
        }
    }
}

std::string App::sanityReport() {
    std::string out = "sanity: " + std::to_string(sanity.flaggedCount) + " units flagged (went on with something else for " +
                      std::to_string(SANITY_GRACE) + " game s under threat)\n";
    for (const std::string& l : sanity.flagged) out += "  " + l + "\n";
    return out;
}

// ---- Running the cases

void App::testStep() {
    if (!tests.running || tests.caseDone) return;
    sanityTick();
    if (debugRoom.liveSeconds < tests.state.nextLook) return;
    tests.state.nextLook = std::floor(debugRoom.liveSeconds) + 1.0;
    int v = testCheck();
    const double realMs = (double)(SDL_GetTicks() - tests.realStart);
    std::string why;
    if (v == 0 && debugRoom.liveSeconds >= CASES[tests.current].cap) {
        v = -1;
        why = "; ran out of time (cap " + std::to_string((int)CASES[tests.current].cap) + " s)";
    }
    if (v == 0 && realMs >= TEST_REAL_MOST_MS) {
        v = -1;
        why = "; over 3 real minutes";
    }
    if (v == 0) return;
    char head[200];
    std::snprintf(head, sizeof head, "%s %-22s %5.0f s (%4.1f game h, %3.0f real s): ", v > 0 ? "PASS" : "FAIL", CASES[tests.current].name,
                  debugRoom.liveSeconds, debugRoom.liveSeconds / GAME_HOUR_LIVE, realMs / 1000.0);
    std::string result = head + tests.state.note + why + "; sanity " + std::to_string(sanity.flaggedCount) + " flagged";
    for (size_t k = 0; k < sanity.flagged.size() && k < 5; ++k) result += "\n      " + sanity.flagged[k];
    tests.results.push_back(result);
    if (control.on) std::ofstream(control.dir + "/tests.txt", std::ios::app) << result << "\n";
    tests.caseDone = true;
    debugRoom.running = false;
}

void App::startNextTest() {
    if (tests.queue.empty()) {
        tests.running = false;
        return;
    }
    tests.current = tests.queue.front();
    tests.queue.erase(tests.queue.begin());
    tests.caseDone = false;
    tests.realStart = SDL_GetTicks();
    sanity = SanityWatch{};
    const int scene = debugTestsScene();
    if (debugRoom.active) buildDebugScene(scene, 0);
    else openDebugRoom(scene, 0);
    debugRoom.autoSpeed = false;
    debugRoom.speed = TEST_SPEED;
    debugRoom.started = true;
    debugRoom.running = true;
    debugRoom.runUntil = -1.0;
}

// Each frame: once a case has stopped, the next one is set out
void App::testFrame() {
    if (tests.running && tests.caseDone) startNextTest();
}

std::string App::testCommand(const std::string& which) {
    if (which.empty() || which == "list") {
        std::string out = "test cases (test <name>, test <area>, test all):\n";
        for (const Case& c : CASES) out += std::string("  ") + c.name + "  " + c.what + "\n";
        return out;
    }
    tests.queue.clear();
    for (int i = 0; i < CaseCount; ++i) {
        const std::string name = CASES[i].name;
        const std::string area = name.substr(0, name.find('.'));
        if (which == "all" || which == name || which == area || which == area + ".*") tests.queue.push_back(i);
    }
    if (tests.queue.empty()) return "no test case or area called '" + which + "' (test list)";
    tests.results.clear();
    tests.running = true;
    startNextTest();
    return std::string();
}

std::string App::testSummary() {
    int passed = 0;
    std::string out;
    for (const std::string& r : tests.results) {
        passed += r.rfind("PASS", 0) == 0 ? 1 : 0;
        out += r + "\n";
    }
    return out + std::to_string(passed) + " of " + std::to_string(tests.results.size()) + " passed";
}

const char* testCaseName(int i) { return CASES[std::clamp(i, 0, CaseCount - 1)].name; }
