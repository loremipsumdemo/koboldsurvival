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
#include "raid.h"
#include "recipes.h"
#include "trap.h"
#include "base_design.h"
#include "chunk_source.h"
#include "build_plan.h"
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
    BombDoorFour, BombWallEight, BombArea, BombPlant, BombRunClear, BombHurt, StabilityOverhang,
    BossWallReach, BossUnitReach,
    RaidBreach, RaidDefense, RaidAttack,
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
    { "bomb.area", 30, 12, "one bomb by the door of a house with an upper floor: the 9 pieces in its 3x3x3 (3 of the wall and door, 3 foundation, 3 floor) hit, no others" },
    { "bomb.plant", 60, 12, "a unit of yours carrying a Bomb is sent to plant it at a door: planted, the Bomb gone from it, the door hit" },
    { "bomb.dodge", 40, 12, "a lit bomb among 6 citizens at work: all get clear before it goes off, none hurt" },
    { "bomb.hurt", 10, 12, "a bomb set off at once beside 4 units: the 3 in its 3x3 lose 40 health, the one 3 tiles off none" },
    { "stability.overhang", 10, 12, "a 10x3 house with a whole upper floor loses its walls past the 3rd column: the floor within 4 tiles of a wall stays (20), the rest falls (10)" },
    { "boss.wall_reach", 900, 12, "a boss at a whole Perimeter, nobody home: it strikes a piece from its body's edge, breaks it in ~120 s, the Altar falls in ~30 s" },
    { "boss.unit_reach", 120, 12, "a boss against 8 guards with swords: both sides strike, from the boss's body edge, not its middle" },
    { "raid.breach", 300, 12, "4 raiders with 2 bombs each, at war with a house whose door faces away: they pick the door, plant 4, it breaks" },
    { "raid.defense", 21800, 6, "8 defence strategies, each a faction of 10 builders that starts with one barrel and 1,000 wood on one foundation and gets one more barrel and 1,000 wood each morning, growing its base to keep them, against bands of 3 raiders on the same attack; builders 6 am to 2 am, raiders 2 to 6 am, every day till day 20; the side out of turn is penned out cold; the fewest items lost wins" },
    { "raid.attack", 21800, 6, "8 attack strategies, each a band of 3 raiders against its own faction on the same defence; days as raid.defense" },
};

bool up(World& w, ObjectId e) {
    const Needs* n = w.get<Needs>(e);
    return w.has<Entity>(e) && !outCold(w, e) && !inPrisonerCage(w, e) && (!n || n->hp > 0);
}

// raid.defense and raid.attack (docs/raid-defense.md)
constexpr int RAID_SETS = 10, RAID_DEFENDERS = 10, RAID_RAIDERS = 3, RAID_BOMBS = 4;
// Each set's zones, in 5 columns and 2 rows of the 512-tile room: a RAID_BUILD_ZONE square building zone, the raiders' zone east of it
// and open into it, the defenders' waiting zone south of it, apart
constexpr int RAID_BUILD_ZONE = 64, RAID_RAIDER_ZONE_W = 32;
static int raidZoneX(int i) { return 4 + (i % 5) * 101; }
static int raidZoneZ(int i) { return 60 + (i / 5) * 256; }
// A base grows from one barrel on one foundation: each morning one more barrel and RAID_DAILY_WOOD more wood (the first day's too).
// The plan is drawn for RAID_PLAN_BARRELS barrels (every barrel of the run), and laid stage by stage as the wood allows
constexpr int RAID_DAILY_WOOD = 1000, RAID_PLAN_BARRELS = 20, RAID_PLAN_PILES = 6;
constexpr double RAID_FROM_HOUR = 2.0, RAID_TO_HOUR = 6.0;   // the raiders' hours: the last four before daylight; the builders have the other 20
constexpr int RAID_FIRST_DAY = 1, RAID_LAST_DAY = 30;   // a raid every night, from the first, till day 30
constexpr int RAID_BARREL_ITEMS = 100;   // a barrel of loot counts as this many items (a raider's load of stock)
constexpr int RAID_SPEED = 64;
constexpr double RAID_REAL_MOST_MS = 900000.0;   // the raid tests' 30 days: up to 15 real minutes, drawn plain (tests.plain)
constexpr int RAID_BEST_DEFENSE = 3, RAID_BEST_ATTACK = 6;    // what the other side uses: the best so far (a guess until measured)
struct RaidSetRun {
    int faction = -1, defense = 0, attack = 0;
    std::vector<ObjectId> units, raiders;
    ObjectId keeper = NO_OBJECT;
    Vec2 altar{ 0.0f, 0.0f }, home{ 0.0f, 0.0f }, pen{ 0.0f, 0.0f }, raiderPen{ 0.0f, 0.0f };   // pens: where a side is kept out cold out of turn
    std::vector<Vec2> homeSpots;
    bool penned = false, raidersOut = false;
    int days = 0, lostOn = 0, respawns = 0, bombsGiven = 0;
    int stockStart = 0, barrelsStart = 0, claimFit = 0, piecesShort = 0, footprint = 0, floors = 1, bombsToCore = 0;
    int barrelsGiven = 0, woodGiven = 0, lostItems = 0;   // what it was given in all, and what of it is gone (the score: the fewest wins)
    int outOn = 0, given = 0;   // the day a raid left it no barrel at all: it is out of the game (no more barrels, wood or building)
    int startX = 0, startZ = 0;                            // the start foundation's corner (3 by 3): where new barrels wait for a spot
    std::vector<ObjectId> yardPiles, yardBarrels;          // stores not yet in a spot of the plan (on the start foundation, or beside it)
    std::vector<bool> moved;   // by plan piece: a store spot filled (carried in)
    int bx = 0, bz = 0, carriedIn = 0, builtDay5 = 0, kept = 0, itemsLeft = 0, gifted = 0;
    std::vector<int> itemsByRaid;
    std::vector<std::string> log;
};
struct RaidRun {
    std::vector<RaidSetRun> sets;
};
RaidRun raidRun;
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
    invalidateClaims(world);   // the claims cache can outlive the last scene's world (its revisions start over)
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
        // A 5x5 wooden house, walls round it, a door in the middle of its east side, an upper floor over it all (bomb.area); all built
        const int x0 = (int)TEST_X, z0 = (int)TEST_Z;
        tests.faction = f;
        placeFoundation(world, terrain, x0, z0, x0 + 4, z0 + 4, f);
        finishAllBlueprints(world, terrain);
        for (int z = z0; z <= z0 + 4; ++z) {
            for (int x = x0; x <= x0 + 4; ++x) {
                if (x != x0 && x != x0 + 4 && z != z0 && z != z0 + 4) continue;
                const bool door = x == x0 + 4 && z == z0 + 2;
                const ObjectId p = placePiece(world, terrain, door ? PropKind::WoodDoor : PropKind::WoodWall, x, z, f, BuildMaterial::Wood, 0, door ? 1 : 0);
                if (door) tests.state.ids.push_back(p);
                if (id == BombWallEight && x == x0 + 2 && z == z0 + 4) tests.state.ids.insert(tests.state.ids.begin(), p);
            }
        }
        finishAllBlueprints(world, terrain);
        if (id == BombArea) {
            for (int z = z0; z <= z0 + 4; ++z) {
                for (int x = x0; x <= x0 + 4; ++x) placePiece(world, terrain, PropKind::UpperFloor, x, z, f, BuildMaterial::Wood, 0);
            }
            finishAllBlueprints(world, terrain);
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
    case BombRunClear:
    case BombHurt: {
        testBase(f, TEST_X, TEST_Z, 0, 0, false);
        testSettle();
        const float bx = std::floor(TEST_X + 10.0f) + 0.5f, bz = std::floor(TEST_Z) + 0.5f;
        tests.state.spots.push_back(Vec2{ bx, bz });
        const int n = id == BombRunClear ? 6 : 4;
        for (int k = 0; k < n; ++k) {
            // Dodge: round it 1.5 tiles off; hurt: 1 tile east, west and north of it, and one 3 tiles south
            float x = bx, z = bz;
            if (id == BombRunClear) {
                x += 1.5f * std::cos(k * 1.047f);
                z += 1.5f * std::sin(k * 1.047f);
            } else {
                x += k == 0 ? 1.0f : k == 1 ? -1.0f : 0.0f;
                z += k == 2 ? 1.0f : k == 3 ? -3.0f : 0.0f;
            }
            const ObjectId u = spawnUnit(world, terrain, rng, f, x, z);
            if (u == NO_OBJECT) continue;
            makeNpcCitizen(world, u, Vec2{ TEST_X, TEST_Z });
            tests.units.push_back(u);
        }
        spot(bx, bz, 14.0f);
        break;
    }
    case StabilityOverhang: {
        const int x0 = (int)TEST_X, z0 = (int)TEST_Z;
        tests.faction = f;
        placeFoundation(world, terrain, x0, z0, x0 + 9, z0 + 2, f);
        finishAllBlueprints(world, terrain);
        for (int z = z0; z <= z0 + 2; ++z) {
            for (int x = x0; x <= x0 + 9; ++x) {
                if (x == x0 || x == x0 + 9 || z == z0 || z == z0 + 2) placePiece(world, terrain, PropKind::WoodWall, x, z, f, BuildMaterial::Wood, 0);
            }
        }
        finishAllBlueprints(world, terrain);
        for (int z = z0; z <= z0 + 2; ++z) {
            for (int x = x0; x <= x0 + 9; ++x) placePiece(world, terrain, PropKind::UpperFloor, x, z, f, BuildMaterial::Wood, 0);
        }
        finishAllBlueprints(world, terrain);
        spot((float)x0 + 5.0f, (float)z0 + 1.5f, 18.0f);
        break;
    }
    case BossWallReach: {
        // Nobody home: only the ring stands between the boss and the Altar
        testBase(f, TEST_X, TEST_Z, 0, 0, false);
        testSettle();
        layPerimeterWithGaps(world, terrain, f, 0);
        // The Gate shut, as a guarded village's is when a foe comes (with nobody home, an open one lets the boss walk in)
        for (ObjectId g : world.view<Prop, Lock>()) {
            const PropInfo& gi = propInfo(world.get<Prop>(g)->kind);
            if (gi.perimeter && !gi.solid && world.has<Owner>(g) && world.get<Owner>(g)->faction == f) setGateShut(world, g, true);
        }
        // The faction's Altar, found directly (not from the cached claims, which may still be the last scene's)
        ObjectId altar = NO_OBJECT;
        for (ObjectId e : world.view<Prop, Owner>()) {
            if (world.get<Prop>(e)->kind == PropKind::Altar && world.get<Owner>(e)->faction == f) altar = e;
        }
        if (altar == NO_OBJECT) {
            tests.state.why = "set-up: no Altar of faction " + std::to_string(f);
            break;
        }
        const Transform at = *world.get<Transform>(altar);
        invalidateClaims(world);
        float radius = 25.0f;
        for (const Claim& cl : claimsOf(world)) {
            if (cl.altar == altar) radius = cl.radius;
        }
        // West of it, away from the Gate (east), so it has to break through a wall
        const ObjectId b = spawnMob(world, terrain, rng, MobKind::Manticore, -1, at.x - radius - 14.0f, at.z);
        if (b == NO_OBJECT) {
            tests.state.why = "set-up: the boss could not be spawned at " + std::to_string(at.x - radius - 14.0f) + "," + std::to_string(at.z);
            break;
        }
        sendBesieger(world, b, altar);
        tests.state.foes.push_back(b);
        tests.state.ids.push_back(altar);
        spot(at.x - radius, at.z, 40.0f);
        break;
    }
    case RaidBreach: {
        // The raiders' base, and 40 tiles east a 5x5 house of another faction, its door on the far (east) side
        world.resource<EveryoneAtWar>().on = true;
        testBase(f, TEST_X, TEST_Z, 4, 0, false);
        testSettle();
        for (ObjectId u : tests.units) {
            if (Inventory* inv = world.get<Inventory>(u)) addToInventory(*inv, bombItem(), 2);
        }
        const int g = testFaction(1);
        const int x0 = (int)TEST_X + 40, z0 = (int)TEST_Z - 2;   // outside the raiders' claim (25), or its pieces count as theirs
        placeFoundation(world, terrain, x0, z0, x0 + 4, z0 + 4, g);
        finishAllBlueprints(world, terrain);
        for (int z = z0; z <= z0 + 4; ++z) {
            for (int x = x0; x <= x0 + 4; ++x) {
                if (x != x0 && x != x0 + 4 && z != z0 && z != z0 + 4) continue;
                const bool door = x == x0 + 4 && z == z0 + 2;
                const ObjectId p = placePiece(world, terrain, door ? PropKind::WoodDoor : PropKind::WoodWall, x, z, g, BuildMaterial::Wood, 0, door ? 1 : 0);
                if (door) tests.state.ids.push_back(p);
            }
        }
        finishAllBlueprints(world, terrain);
        spot((float)x0 + 2.5f, (float)z0 + 2.5f, 30.0f);
        break;
    }
    case RaidDefense:
    case RaidAttack: {
        // RAID_SETS sets, each in its own three zones of ground, with nothing but black (no ground: not walkable, not seen through)
        // round them: the defenders' building zone (their Altar and base), the raiders' zone beside it and open into it (they wait there
        // out cold, and bring loot back there, where it is destroyed), and the defenders' waiting zone apart (penned there out cold during
        // raids). raid.defense: a defence strategy per set, every band the same attack. raid.attack: an attack per band, the same defence.
        const bool defending = (CaseId)tests.current == RaidDefense;
        {
            std::vector<uint8_t> open((size_t)512 * 512, 0);
            auto zone = [&](int x0, int z0, int w, int d) {
                for (int z = z0; z < z0 + d; ++z) {
                    for (int x = x0; x < x0 + w; ++x) {
                        if (x >= 0 && z >= 0 && x < 512 && z < 512) open[(size_t)z * 512 + x] = 1;
                    }
                }
            };
            for (int i = 0; i < RAID_SETS; ++i) {
                const int ox = raidZoneX(i), oz = raidZoneZ(i);
                zone(ox, oz, RAID_BUILD_ZONE, RAID_BUILD_ZONE);                                            // building
                zone(ox + RAID_BUILD_ZONE, oz + 8, RAID_RAIDER_ZONE_W, RAID_BUILD_ZONE - 16);              // raiders', open into it
                zone(ox + 20, oz + RAID_BUILD_ZONE + 16, 24, 16);                                         // defenders' waiting, apart
            }
            terrain.open(zonedFlatSource(512, open));
            renderer.uploadTerrain(terrain);
            debugRoom.zoned = true;
            for (int z = 0; z < 512; ++z) {
                for (int x = 0; x < 512; ++x) {
                    if (!open[(size_t)z * 512 + x]) terrain.setSightBlock(x, z, 64.0f);
                }
            }
        }
        world.resource<EveryoneAtWar>().on = true;
        raidRun = RaidRun{};
        std::vector<int> factions;
        for (int slot = 0; slot < PALETTE_COUNT; ++slot) {
            if (slot != playerSlot()) factions.push_back(paletteFactionId(slot));
        }
        const int raiders = factions[RAID_SETS];
        for (int i = 0; i < RAID_SETS; ++i) {
            RaidSetRun set;
            set.faction = factions[i];
            set.defense = defending ? i : RAID_BEST_DEFENSE;
            set.attack = defending ? RAID_BEST_ATTACK : i;
            const int ox = raidZoneX(i), oz = raidZoneZ(i);
            const float ax = (float)ox + 12.0f, az = (float)oz + 0.5f * RAID_BUILD_ZONE;   // the Altar: west in the building zone
            const int d = set.faction;
            placeCampKit(world, terrain, d, ax, az, 0.0f, true, 0);
            world.resource<NpcOwnPlansOnly>().factions.insert(d);
            FactionRules rules = factionRules(world, d);
            rules.fortified = 25;
            rules.military = 0;
            setFactionRules(world, d, rules);
            invalidateClaims(world);
            // The base as it will be (for every barrel of the run, with stockpiles for the wood), laid by its keeper stage by stage
            const DefenseStrategy& ds = defenseStrategies()[set.defense];
            BaseDesign design = designRaidBase(ds, RAID_PLAN_BARRELS, RAID_PLAN_PILES);
            for (PlanPiece& p : design.plan.pieces) {
                if (p.kind == PropKind::StoneStockpile || p.kind == PropKind::IronStockpile) p.kind = PropKind::WoodStockpile;   // only wood is given
            }
            const int bx = (int)ax + 2, bz = (int)az - design.plan.d / 2;
            set.claimFit = (int)checkFoundation(world, terrain, bx, bz, bx + design.plan.w - 1, bz + design.plan.d - 1, d);
            // The start: one barrel and RAID_DAILY_WOOD wood in a stockpile, on a finished 3 by 3 foundation in the middle of where the
            // base's core will be. Nothing else: what is built to keep them is the strategy's
            set.startX = bx + design.plan.w / 2 - 1;
            set.startZ = bz + design.plan.d / 2 - 1;
            if (const ObjectId fo = placeFoundation(world, terrain, set.startX, set.startZ, set.startX + 2, set.startZ + 2, d, ds.material); fo != NO_OBJECT) {
                finishBlueprint(world, terrain, fo);
            }
            set.stockStart = 0;
            set.barrelsStart = 0;            set.moved.assign(design.plan.pieces.size(), false);
            set.bx = bx;
            set.bz = bz;            set.footprint = design.plan.w * design.plan.d;
            set.floors = design.floors;
            set.bombsToCore = design.bombsToCore;
            const ObjectId keeper = world.create();
            KeptBase kb;
            kb.design = design;
            kb.x = bx;
            kb.z = bz;
            kb.faction = d;
            world.add(keeper, kb);
            set.keeper = keeper;
            set.altar = Vec2{ ax, az };
            set.pen = Vec2{ (float)ox + 22.0f, (float)(oz + RAID_BUILD_ZONE + 18) };   // the waiting zone
            // The defenders: builders only (citizens), no guards: the test is of the base, not of fighting
            for (int u = 0; u < RAID_DEFENDERS; ++u) {
                const float r = 4.0f + 0.5f * std::sqrt((float)u) * 1.6f, b = (float)u * 2.3999632f;
                const ObjectId e = spawnUnit(world, terrain, rng, d, ax - 2.0f + r * std::cos(b), az + r * std::sin(b));
                if (e == NO_OBJECT) continue;
                set.units.push_back(e);
            }
            // The raiders: 3 who never fight, 4 Bombs each; their drop point in the middle of their zone, their pen at its corner
            set.home = Vec2{ (float)(ox + RAID_BUILD_ZONE + RAID_RAIDER_ZONE_W / 2), az };
            set.raiderPen = Vec2{ (float)(ox + RAID_BUILD_ZONE + 4), (float)(oz + 12) };
            for (int k = 0; k < RAID_RAIDERS; ++k) {
                const ObjectId e = spawnUnit(world, terrain, rng, raiders, set.home.x, set.home.z - 1.5f + 1.5f * (float)k);
                if (e == NO_OBJECT) continue;
                if (Behaviors* b = world.get<Behaviors>(e)) b->passive = true;
                RaidUnit ru;
                ru.band = i;
                ru.target = d;
                ru.strategy = set.attack;
                ru.hasHome = true;
                ru.homeX = set.home.x;
                ru.homeZ = set.home.z;
                world.add(e, ru);
                if (Inventory* inv = world.get<Inventory>(e)) addToInventory(*inv, bombItem(), RAID_BOMBS);
                set.raiders.push_back(e);
                tests.state.foes.push_back(e);
            }
            debugRoom.sides.push_back({ d, factionName(d), RAID_DEFENDERS });
            raidRun.sets.push_back(set);
        }
        debugRoom.sides.push_back({ raiders, factionName(raiders), RAID_SETS * RAID_RAIDERS });
        settleFactionHomes(world, terrain);
        settleClaimOwnership(world);
        for (const RaidSetRun& set : raidRun.sets) {
            for (ObjectId u : set.units) makeNpcCitizen(world, u, set.altar);
        }
        spot(raidRun.sets[0].altar.x + 12.0f, raidRun.sets[0].altar.z, 45.0f);
        break;
    }
    case BossUnitReach: {
        testBase(f, TEST_X, TEST_Z, 8, 8, false);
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
    char line[1600];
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
    case BombDoorFour:
    case BombWallEight: {
        // A bomb at the spot whenever none is lit, until the piece breaks: it must take exactly 4 (a door) or 8 (a wall)
        if (s.ids.empty() || s.spots.empty()) return -1;
        const ObjectId target = s.ids[0];
        const int need = tests.current == BombDoorFour ? 4 : 8;
        const bool lit = !world.view<Fuse>().empty();
        const bool standing = world.has<Prop>(target);
        const int set = (int)s.perHour.size();
        if (standing && !lit && set <= need) {
            if (placeBomb(world, terrain, f, s.spots[0].x, s.spots[0].z, 0) == NO_OBJECT) {
                s.note = "a bomb could not be put down at the spot";
                return -1;
            }
            s.perHour.push_back((int)std::lround(t));
        }
        const Health* h = world.get<Health>(target);
        std::snprintf(line, sizeof line, "%zu bombs set; the %s %s (health %.0f of %.0f)", s.perHour.size(), need == 4 ? "door" : "wall",
                      standing ? "stands" : "broke", h ? h->value : 0.0, h ? h->max : 0.0);
        s.note = line;
        if (!standing && !lit) return set == need ? 1 : -1;
        return set > need ? -1 : 0;
    }
    case BombArea: {
        if (s.spots.empty()) return -1;
        if (!s.at.count("set")) {
            if (placeBomb(world, terrain, f, s.spots[0].x, s.spots[0].z, 0) == NO_OBJECT) return -1;
            mark("set");
            return 0;
        }
        if (!world.view<Fuse>().empty()) return 0;
        // Every piece hit, by what it is and whether it is in the blast's 3x3 (round the tile east of the door)
        const int x0 = (int)TEST_X, z0 = (int)TEST_Z;
        int walls = 0, floors = 0, founds = 0, outside = 0, broken = 0;
        for (ObjectId e : world.view<Prop, Health, Transform>()) {
            const Health* h = world.get<Health>(e);
            const PropInfo& info = propInfo(world.get<Prop>(e)->kind);
            if (!isBuildingPiece(world.get<Prop>(e)->kind) || h->value >= h->max) continue;
            const Transform* tr = world.get<Transform>(e);
            const int tx = tileOf(tr->x), tz = tileOf(tr->z);
            if (tx < x0 + 4 || tx > x0 + 6 || tz < z0 + 1 || tz > z0 + 3) ++outside;
            if (h->value <= 0.0) ++broken;
            (info.foundation ? founds : info.upperFloor ? floors : walls) += 1;
        }
        std::snprintf(line, sizeof line, "hit: %d walls and doors, %d foundation tiles, %d upper floor tiles; %d outside the blast, %d broken",
                      walls, founds, floors, outside, broken);
        s.note = line;
        return walls == 3 && founds == 3 && floors == 3 && outside == 0 && broken == 0 ? 1 : -1;
    }
    case BombPlant: {
        if (tests.units.empty() || s.spots.empty() || s.ids.empty()) return -1;
        const ObjectId u = tests.units[0], door = s.ids[0];
        if (!s.at.count("sent")) {
            orderPlantBomb(world, u, s.spots[0].x, s.spots[0].z, 0);
            mark("sent");
        }
        if (!world.view<Fuse>().empty()) mark("planted");
        const Inventory* inv = world.get<Inventory>(u);
        const int left = inv ? countInSlots(inv->slots.data(), INVENTORY_SLOTS, bombItem()) : -1;
        const Health* h = world.get<Health>(door);
        if (h && h->value < h->max) mark("hit");
        std::snprintf(line, sizeof line, "sent at %.0f s, planted at %.0f s, door hit at %.0f s; bombs left on the unit %d; ordered %s",
                      at("sent"), at("planted"), at("hit"), left, world.has<PlantBomb>(u) ? "still" : "no more");
        s.note = line;
        if (at("hit") >= 0.0) return left == 0 ? 1 : -1;
        return at("planted") < 0.0 && !world.has<PlantBomb>(u) && t > at("sent") + 1.0 ? -1 : 0;
    }
    case BombRunClear:
    case BombHurt: {
        if (s.spots.empty() || tests.units.empty()) return -1;
        if (!s.at.count("set")) {
            for (ObjectId u : tests.units) s.at["hp" + std::to_string(u)] = world.get<Needs>(u)->hp;
            const ObjectId b = placeBomb(world, terrain, f, s.spots[0].x, s.spots[0].z, 0);
            if (b == NO_OBJECT) return -1;
            if (tests.current == BombHurt) blastBomb(world, b);
            mark("set");
            return 0;
        }
        if (!world.view<Fuse>().empty()) return 0;
        int hurt = 0, clear = 0;
        std::string lost;
        for (ObjectId u : tests.units) {
            const Needs* n = world.get<Needs>(u);
            const Transform* tr = world.get<Transform>(u);
            if (!n || !tr) continue;
            const int d = (int)s.at["hp" + std::to_string(u)] - n->hp;
            hurt += d > 0 ? 1 : 0;
            clear += std::hypot(tr->x - s.spots[0].x, tr->z - s.spots[0].z) > 2.2f ? 1 : 0;
            lost += (lost.empty() ? "" : ",") + std::to_string(d);
        }
        std::snprintf(line, sizeof line, "%d of %zu hurt (lost %s); %d clear of the blast", hurt, tests.units.size(), lost.c_str(), clear);
        s.note = line;
        if (tests.current == BombRunClear) return hurt == 0 ? 1 : -1;
        return lost == std::to_string(BOMB_UNIT_DAMAGE) + "," + std::to_string(BOMB_UNIT_DAMAGE) + "," + std::to_string(BOMB_UNIT_DAMAGE) + ",0" ? 1 : -1;
    }
    case StabilityOverhang: {
        // The walls past the 3rd column taken away: the floor within FLOOR_SPAN tiles of what is left stays, the rest falls
        const int x0 = (int)TEST_X;
        if (!s.at.count("cut")) {
            std::vector<ObjectId> cut;
            for (ObjectId e : world.view<Prop, Transform>()) {
                if (!(propInfo(world.get<Prop>(e)->kind).wallRule || propInfo(world.get<Prop>(e)->kind).door) || tileOf(world.get<Transform>(e)->x) <= x0 + 2) continue;
                cut.push_back(e);
            }
            for (ObjectId e : cut) breakBuilding(world, e, false);
            collapseCheck(world);
            mark("cut");
            return 0;
        }
        int near = 0, nearGone = 0, far = 0;
        for (ObjectId e : world.view<Prop, Transform>()) {
            if (!propInfo(world.get<Prop>(e)->kind).upperFloor) continue;
            (tileOf(world.get<Transform>(e)->x) <= x0 + 6 ? near : far) += 1;
        }
        nearGone = 20 - near;
        std::snprintf(line, sizeof line, "floor tiles left: %d of the 20 held up, %d of the 10 past reach", near, far);
        s.note = line;
        return near == 20 && far == 0 && nearGone == 0 ? 1 : -1;
    }
    case BossWallReach: {
        if (s.foes.empty() || s.ids.empty()) {
            s.note = s.why;
            return -1;
        }
        const ObjectId b = s.foes[0], altar = s.ids[0];
        const Transform* bt = world.get<Transform>(b);
        if (!s.at.count("struck") && bt) {
            for (ObjectId e : world.view<Prop, Health, Transform>()) {
                const Health* h = world.get<Health>(e);
                if (!propInfo(world.get<Prop>(e)->kind).perimeter || h->value >= h->max) continue;
                const Transform* tr = world.get<Transform>(e);
                mark("struck");
                s.ids.push_back(e);
                s.at["strikeFrom"] = std::hypot(tr->x - bt->x, tr->z - bt->z);
                break;
            }
        }
        if (s.ids.size() > 1 && !world.has<Prop>(s.ids[1])) mark("broken");
        // The ring: how many pieces stand, how many are damaged, and how hurt the first one struck is
        int ring = 0, damaged = 0;
        for (ObjectId e : world.view<Prop>()) {
            if (!propInfo(world.get<Prop>(e)->kind).perimeter || world.has<Blueprint>(e)) continue;
            ++ring;
            const Health* hh = world.get<Health>(e);
            if (hh && hh->value < hh->max) ++damaged;
        }
        // Where the boss is, every 30 s: how far from the Altar, and on what
        if (bt && (int)t % 30 == 0) {
            const Transform* atr = world.get<Transform>(altar);
            // (D: at a wall or door, with the piece's health)
            char p[120];
            const AtDoor* ad = world.get<AtDoor>(b);
            const Health* dh = ad ? world.get<Health>(ad->door) : nullptr;
            std::snprintf(p, sizeof p, " %.0fs:%.1f%s", t, atr ? std::hypot(bt->x - atr->x, bt->z - atr->z) : -1.0f,
                          ad && dh ? (" D" + std::to_string((int)(100.0 * dh->value / dh->max)) + "%").c_str() : "");
            s.why += p;
        }
        if (!s.at.count("ring0")) s.at["ring0"] = ring;
        if (ring < s.at["ring0"]) mark("breach");
        const Health* fh = s.ids.size() > 1 ? world.get<Health>(s.ids[1]) : nullptr;
        char extra[200];
        std::snprintf(extra, sizeof extra, "; ring %d of %.0f standing, %d damaged, first breach at %.0f s; first piece at %.0f%%", ring, s.at["ring0"],
                      damaged, at("breach"), fh ? 100.0 * fh->value / fh->max : -1.0);
        const AltarStructure* as = world.get<AltarStructure>(altar);
        if (as && as->hp < as->max) mark("altarHit");
        if (!world.has<Prop>(altar)) mark("altarDown");
        const double wallTook = at("broken") - at("struck"), altarTook = at("altarDown") - at("altarHit");
        std::snprintf(line, sizeof line, "first piece struck at %.0f s from %.1f tiles (boss body %.1f), broken %.0f s later; Altar struck at %.0f s, "
                      "down %.0f s later; boss %s", at("struck"), s.at.count("strikeFrom") ? s.at["strikeFrom"] : -1.0, bodyRadius(world, b),
                      at("broken") >= 0.0 ? wallTook : -1.0, at("altarHit"), at("altarDown") >= 0.0 ? altarTook : -1.0, up(world, b) ? "up" : "down");
        s.note = std::string(line) + extra + " | boss from the Altar:" + s.why;
        if (at("altarDown") < 0.0) return up(world, b) ? 0 : -1;
        const bool edge = s.at.count("strikeFrom") && s.at["strikeFrom"] >= bodyRadius(world, b);
        const bool wallOk = wallTook >= BOSS_WALL_SECONDS * 0.8 && wallTook <= BOSS_WALL_SECONDS * 1.3;
        const bool altarOk = altarTook >= ALTAR_HOLD_SECONDS * 0.8 && altarTook <= ALTAR_HOLD_SECONDS * 1.5;
        return edge && wallOk && altarOk ? 1 : -1;
    }
    case RaidBreach: {
        if (s.ids.empty()) return -1;
        const ObjectId door = s.ids[0];
        int left = 0, planting = 0;
        for (ObjectId u : tests.units) {
            if (const Inventory* inv = world.get<Inventory>(u)) left += countInSlots(inv->slots.data(), INVENTORY_SLOTS, bombItem());
            planting += world.has<PlantBomb>(u) ? 1 : 0;
        }
        const int used = 8 - left;
        if (used > 0) mark("first");
        if (!world.has<Prop>(door)) mark("broken");
        const Health* h = world.get<Health>(door);
        std::snprintf(line, sizeof line, "first bomb at %.0f s, door broken at %.0f s; %d bombs used, %d on the way; door health %.0f; raid: %s",
                      at("first"), at("broken"), used, planting, h ? h->value : 0.0, world.resource<RaidState>().last.c_str());
        s.note = line;
        if (at("broken") >= 0.0) return used == 4 ? 1 : -1;
        return used > 4 ? -1 : 0;
    }
    case RaidDefense:
    case RaidAttack: {
        // The day: the builders' from 6 am to 2 am (they build, mend, reset traps, carry stores in), the raiders' from 2 to 6 am. The side
        // whose turn it is not is kept out cold in its pen, a square far from the base. Each morning, a line per set.
        const double hours = CASES[tests.current].hour + t / GAME_HOUR_LIVE;
        const double hourNow = std::fmod(hours, 24.0);
        const int day = (int)((hours - RAID_TO_HOUR) / 24.0) + 1;   // a day runs from 6 am to 6 am; its raid is its last 4 hours
        auto raidDay = [](int d) { return d >= RAID_FIRST_DAY && d <= RAID_LAST_DAY; };
        const bool raidTime = raidDay(day) && hourNow >= RAID_FROM_HOUR && hourNow < RAID_TO_HOUR;
        RaidState& rs = world.resource<RaidState>();
        const int wood = itemTagged(ITEM_TAG_WOOD_LOG), stone = itemTagged(ITEM_TAG_STONE), iron = itemTagged(ITEM_TAG_IRON_INGOT);
        // The Altars are kept fuelled: an unfuelled one wears away in 48 hours and takes the whole claim's ownership with it, which is not
        // what is being tested (the raiders never go for it)
        for (const Claim& c : claimsOf(world)) {
            if (Fuel* fu = world.get<Fuel>(c.altar)) fu->hours = std::max(fu->hours, 24.0);
            else if (!c.camp) world.add(c.altar, Fuel{ 24.0, 0 });
        }
        for (size_t i = 0; i < raidRun.sets.size(); ++i) {
            RaidSetRun& set = raidRun.sets[i];
            const int band = (int)i;
            rs.hold[band] = !raidTime;
            if (KeptBase* kb = world.get<KeptBase>(set.keeper)) kb->building = !raidTime && !set.outOn;
            // Stores carried in: once the floor a stockpile or barrel of the plan goes on is built, one from the yard is put there (a
            // stand-in for carrying it, a few each look); what the raiders took from the yard is not there to carry
            if (const KeptBase* kb = world.get<KeptBase>(set.keeper); kb && !raidTime) {
                int carried = 0;
                const std::vector<PlanPiece>& pieces = kb->design.plan.pieces;
                for (size_t k = 0; k < pieces.size() && carried < 4; ++k) {
                    const PlanPiece& p = pieces[k];
                    const bool barrel = p.kind == PropKind::Barrel;
                    if (set.moved[k]) continue;
                    if (!barrel && p.kind != PropKind::WoodStockpile && p.kind != PropKind::StoneStockpile && p.kind != PropKind::IronStockpile) continue;
                    const int tx = set.bx + (int)std::floor(p.x), tz = set.bz + (int)std::floor(p.z);
                    const ObjectId floor = p.level == 0 ? foundationAt(world, tx, tz) : upperFloorAt(world, tx, tz, p.level);
                    if (floor == NO_OBJECT || world.has<Blueprint>(floor)) continue;
                    // What to carry: a yard barrel, or the yard pile of that kind with the most in it
                    ObjectId from = NO_OBJECT;
                    if (barrel) {
                        for (ObjectId y : set.yardBarrels) {
                            if (world.has<Prop>(y)) from = y;
                        }
                    } else {
                        int most = 0;
                        for (ObjectId y : set.yardPiles) {
                            const Storage* st = world.get<Storage>(y);
                            if (st && world.get<Prop>(y)->kind == p.kind && storedCount(*st) > most) {
                                most = storedCount(*st);
                                from = y;
                            }
                        }
                    }
                    if (from == NO_OBJECT) continue;   // nothing waiting for it yet (barrels come a day at a time)
                    set.moved[k] = true;
                    const ObjectId to = placeBuiltProp(world, terrain, p.kind, (float)tx + 0.5f, (float)tz + 0.5f, 0.0f, set.faction, p.level);
                    if (to == NO_OBJECT) {
                        set.moved[k] = false;
                        continue;
                    }
                    if (!barrel) {
                        Storage* a = world.get<Storage>(from);
                        Storage* b = world.get<Storage>(to);
                        if (a && b) {
                            for (size_t q = 0; q < a->slots.size() && q < b->slots.size(); ++q) {
                                b->slots[q] = a->slots[q];
                                a->slots[q] = ItemStack{};
                            }
                        }
                    }
                    releasePropLinks(world, from);
                    world.destroy(from);
                    ++carried;
                    ++set.carriedIn;
                }
            }
            // Each morning (the first too): one more barrel and RAID_DAILY_WOOD more wood. The barrel waits on the start foundation (or
            // beside it, when that is full) till a barrel spot of the plan is built for it (carried in above); the wood goes into the
            // faction's stockpiles that have room, else into a new one put down the same way
            if (!raidTime && day > set.gifted && !set.outOn) {
                set.gifted = day;
                // Out: the night's raid left it no barrel at all (looked at before the morning's barrel comes)
                if (day > 1) {
                    int have = 0;
                    for (ObjectId e : world.view<Prop, Owner>()) {
                        if (world.get<Owner>(e)->faction == set.faction && world.get<Prop>(e)->kind == PropKind::Barrel) ++have;
                    }
                    if (have == 0) set.outOn = day - 1;
                }
            }
            if (!raidTime && day >= set.gifted && day > set.given && !set.outOn) {
                set.given = day;
                auto putDownNear = [&](PropKind kind) {
                    for (int ring = 0; ring < 6; ++ring) {
                        for (int dz = -ring; dz <= 2 + ring; ++dz) {
                            for (int dx = -ring; dx <= 2 + ring; ++dx) {
                                if (ring > 0 && dx > -ring && dx < 2 + ring && dz > -ring && dz < 2 + ring) continue;
                                const float x = (float)(set.startX + dx) + 0.5f, z = (float)(set.startZ + dz) + 0.5f;
                                if (propInTheWay(world, kind, x, z, 0.0f, 0, NO_OBJECT)) continue;
                                const ObjectId e = placeBuiltProp(world, terrain, kind, x, z, 0.0f, set.faction, 0);
                                if (e != NO_OBJECT) return e;
                            }
                        }
                    }
                    return NO_OBJECT;
                };
                if (const ObjectId b = putDownNear(PropKind::Barrel); b != NO_OBJECT) set.yardBarrels.push_back(b);
                ++set.barrelsGiven;
                int woodLeft = RAID_DAILY_WOOD;
                auto fill = [&](ObjectId pile) {
                    Storage* st = world.get<Storage>(pile);
                    if (!st) return;
                    for (ItemStack& slot : st->slots) {
                        if (woodLeft <= 0) break;
                        if (slot.count > 0 && slot.item != wood) continue;
                        const int room = stackLimit(wood) - (slot.count > 0 ? slot.count : 0);
                        const int n = std::min(room, woodLeft);
                        if (n <= 0) continue;
                        slot = ItemStack{ wood, (slot.count > 0 ? slot.count : 0) + n };
                        woodLeft -= n;
                    }
                };
                for (ObjectId e : world.view<Prop, Owner, Storage>()) {
                    if (woodLeft <= 0) break;
                    if (world.get<Owner>(e)->faction != set.faction || world.get<Prop>(e)->kind != PropKind::WoodStockpile || world.has<Blueprint>(e)) continue;
                    fill(e);
                }
                while (woodLeft > 0) {
                    const ObjectId pile = putDownNear(PropKind::WoodStockpile);
                    if (pile == NO_OBJECT) break;
                    set.yardPiles.push_back(pile);
                    fill(pile);
                }
                set.woodGiven += RAID_DAILY_WOOD - woodLeft;
            }
            // Nobody sleeps in these tests: every hour is work
            for (ObjectId u : set.units) {
                if (Needs* n = world.get<Needs>(u)) n->rested = n->maxRested;
            }
            // Out of turn, each side is knocked out in its pen (a square far from the base, the units on a grid a tile apart), so it does
            // nothing and gets in nobody's way: kept out cold, its health full, till its turn
            auto penAt = [&](ObjectId u, Vec2 pen, size_t k) {
                Transform* tw = world.get<Transform>(u);
                if (!tw) return;
                world.remove<SoloMove>(u);
                tw->x = pen.x + (float)(k % 4);
                tw->z = pen.z + (float)(k / 4);
                tw->y = terrain.standHeight(tw->x, tw->z);
            };
            auto keepOut = [&](ObjectId u) {
                Unconscious* un = world.get<Unconscious>(u);
                if (!un) {
                    world.remove<SoloMove>(u);
                    world.add(u, Unconscious{});
                    un = world.get<Unconscious>(u);
                }
                un->dying = 0.0f;
                un->conscious = 0.0f;
                if (Needs* n = world.get<Needs>(u)) {
                    n->hp = n->maxHp;
                    n->rested = n->maxRested;
                }
            };
            auto wake = [&](ObjectId u) {
                world.remove<Unconscious>(u);
                if (Needs* n = world.get<Needs>(u)) {
                    n->hp = n->maxHp;
                    n->changed |= NEEDS_HP_CHANGED;
                }
            };
            if (!raidTime) {
                for (size_t k = 0; k < set.raiders.size(); ++k) {
                    const ObjectId u = set.raiders[k];
                    if (!world.has<Entity>(u)) continue;
                    if (!set.raidersOut) {   // the raid is over: into their pen, once
                        if (const Carried* cd = world.get<Carried>(u)) putDown(world, cd->by);
                        if (world.has<RaidCarry>(u)) dropRaidLoot(world, terrain, u);
                        world.remove<RaidSteal>(u);
                        world.remove<PlantBomb>(u);
                        penAt(u, set.raiderPen, k);
                        if (Inventory* inv = world.get<Inventory>(u)) {
                            const int have = countInSlots(inv->slots.data(), INVENTORY_SLOTS, bombItem());
                            if (have < RAID_BOMBS) addToInventory(*inv, bombItem(), RAID_BOMBS - have);
                        }
                    }
                    keepOut(u);
                }
                set.raidersOut = true;
            } else if (set.raidersOut) {
                // Their turn: out of the pen to their Altar, awake, Bombs in hand
                set.raidersOut = false;
                for (size_t k = 0; k < set.raiders.size(); ++k) {
                    const ObjectId u = set.raiders[k];
                    if (!world.has<Entity>(u)) continue;
                    wake(u);
                    if (Transform* tw = world.get<Transform>(u)) {
                        tw->x = set.home.x;
                        tw->z = set.home.z - 1.5f + 1.5f * (float)k;
                        tw->y = terrain.standHeight(tw->x, tw->z);
                    }
                }
            }
            if (set.penned) {
                for (ObjectId u : set.units) {
                    if (world.has<Entity>(u)) keepOut(u);
                }
            }
            // Raiders in their hours: downed ones home at once, up with full health and Bombs; ones home without Bombs get more
            for (ObjectId u : set.raiders) {
                if (!world.has<Entity>(u) || !raidTime) continue;
                const Transform* tr = world.get<Transform>(u);
                if (outCold(world, u) || world.has<Carried>(u)) {
                    if (const Carried* cd = world.get<Carried>(u)) putDown(world, cd->by);
                    dropRaidLoot(world, terrain, u);
                    world.remove<Unconscious>(u);
                    world.remove<Corpse>(u);
                    world.remove<PlantBomb>(u);
                    world.remove<RaidSteal>(u);
                    world.remove<SoloMove>(u);
                    if (Needs* n = world.get<Needs>(u)) {
                        n->hp = n->maxHp;
                        n->changed |= NEEDS_HP_CHANGED;
                    }
                    if (Transform* tw = world.get<Transform>(u)) {
                        tw->x = set.home.x;
                        tw->z = set.home.z;
                        tw->y = terrain.standHeight(tw->x, tw->z);
                    }
                    ++set.respawns;
                    continue;
                }
                Inventory* inv = world.get<Inventory>(u);
                const int have = inv ? countInSlots(inv->slots.data(), INVENTORY_SLOTS, bombItem()) : 0;
                if (inv && tr && have < RAID_BOMBS && std::hypot(tr->x - set.home.x, tr->z - set.home.z) < RAID_HOME_REACH) {
                    addToInventory(*inv, bombItem(), RAID_BOMBS - have);
                    set.bombsGiven += RAID_BOMBS - have;
                }
            }
            // The builders into their pen at 2 am, back at 6
            if (raidTime && !set.penned) {
                set.penned = true;
                set.homeSpots.clear();
                for (size_t k = 0; k < set.units.size(); ++k) {
                    const ObjectId u = set.units[k];
                    if (!world.has<Entity>(u)) continue;
                    penAt(u, set.pen, k);
                    keepOut(u);
                    world.add(u, TrapHeld{ NO_OBJECT, (float)((RAID_TO_HOUR - RAID_FROM_HOUR) * GAME_HOUR_LIVE + 10.0) });
                }
            }
            if (!raidTime && set.penned) {
                set.penned = false;
                for (ObjectId u : set.units) {
                    if (const TrapHeld* th = world.get<TrapHeld>(u); th && th->trap == NO_OBJECT) world.remove<TrapHeld>(u);
                    wake(u);
                }
                placeUnitsRoundAltar(world, terrain, set.faction, set.units);
                // What raiders still carry at 6 is dropped where they stand
                for (ObjectId u : set.raiders) {
                    if (world.has<RaidCarry>(u)) dropRaidLoot(world, terrain, u);
                    world.remove<RaidSteal>(u);
                    world.remove<PlantBomb>(u);
                }
            }
            // The day's line, the morning after the building days and after each raid
            if (day > set.days && !raidTime && t > 1.0) {
                set.days = day;
                int barrels = 0, shut = 0;
                for (ObjectId e : world.view<Prop, Owner>()) {
                    if (world.get<Owner>(e)->faction != set.faction) continue;
                    const PropKind k = world.get<Prop>(e)->kind;
                    if (k == PropKind::Barrel) ++barrels;
                    if (propInfo(k).trap && trapShut(world, e)) ++shut;
                }
                const int stock = factionStock(world, set.faction, wood) + factionStock(world, set.faction, stone) + factionStock(world, set.faction, iron);
                const KeptBase* kb = world.get<KeptBase>(set.keeper);
                const RaidState::Haul& h = rs.hauls[set.faction];
                set.itemsLeft = stock + barrels * RAID_BARREL_ITEMS;
                // Lost: the barrels it was given that are gone (a barrel is RAID_BARREL_ITEMS items), and the stock raiders took home.
                // Wood built with is not lost
                set.lostItems = std::max(0, set.barrelsGiven - barrels) * RAID_BARREL_ITEMS + h.items;
                char row[420];
                std::snprintf(row, sizeof row,
                              "d%d: LOST %d; barrels %d of %d given, stock %d (wood given %d); built %d of %d pieces, carried in %d; raiders took home %d barrels, "
                              "%d stock, dropped %d; missing %d, laid %d, hardened %d, traps +%d shut %d; raiders up again %d",
                              day - 1, set.lostItems, barrels, set.barrelsGiven, stock, set.woodGiven, kb ? kb->builtNow : 0, kb ? kb->keptPieces : 0, set.carriedIn,
                              h.barrels, h.items, h.dropped, kb ? kb->missingNow : -1, kb ? kb->relaid : 0, kb ? kb->hardened : 0, kb ? kb->trapsAdded : 0, shut,
                              set.respawns);
                if (raidDay(day - 1)) set.log.push_back(std::string(row) + (kb ? "; storeys built/plan/missing/given up: " + kb->status : std::string()));
                if (barrels == 0 && set.lostOn == 0 && day > 1) set.lostOn = day - 1;
            }
        }
        if (raidRun.sets.empty()) return -1;
        // The note: each set's design and its days
        std::string note = std::string(raidTime ? "RAID " : "BUILD ") + "hour " + std::to_string((int)hourNow) + ", day " + std::to_string(day) + "\n";
        // The ranking: the fewest items lost first; the one that lost the most loses the game
        std::vector<const RaidSetRun*> rank;
        for (const RaidSetRun& set : raidRun.sets) rank.push_back(&set);
        // Those still in first (by items lost, the fewest first), then those out (the later out, the better)
        std::stable_sort(rank.begin(), rank.end(), [](const RaidSetRun* a, const RaidSetRun* b) {
            if ((a->outOn == 0) != (b->outOn == 0)) return a->outOn == 0;
            if (a->outOn != b->outOn) return a->outOn > b->outOn;
            return a->lostItems < b->lostItems;
        });
        int outCount = 0;
        for (const RaidSetRun& set : raidRun.sets) outCount += set.outOn ? 1 : 0;
        note += "  " + std::to_string(outCount) + " of " + std::to_string(raidRun.sets.size()) + " out. Ranking (still in by items lost, then out by day):\n";
        for (size_t k = 0; k < rank.size(); ++k) {
            const RaidSetRun* r = rank[k];
            note += "    " + std::to_string(k + 1) + ". " +
                    ((CaseId)tests.current == RaidDefense ? defenseStrategies()[r->defense].name : attackStrategies()[r->attack].name) + " (" +
                    factionName(r->faction) + "): lost " + std::to_string(r->lostItems) +
                    (r->outOn ? ", OUT on day " + std::to_string(r->outOn) : std::string(", still in")) + "\n";
        }
        for (const RaidSetRun& set : raidRun.sets) {
            const DefenseStrategy& ds = defenseStrategies()[set.defense];
            char head[300];
            std::snprintf(head, sizeof head, "  %-12s vs %-12s  %d floors, %d tiles (%.0f%% of the claim), %d bombs to the core, foundation check %d, %d pieces short; %s\n",
                          ds.name, attackStrategies()[set.attack].name, set.floors, set.footprint,
                          100.0 * set.footprint / (3.14159265 * CLAIM_RADIUS * CLAIM_RADIUS), set.bombsToCore, set.claimFit, set.piecesShort,
                          set.lostOn ? ("no barrels left on day " + std::to_string(set.lostOn)).c_str() : "barrels held");
            note += head;
            for (const std::string& r : set.log) note += "      " + r + "\n";
        }
        note += "raid: " + rs.last;
        s.note = note;
        return day > RAID_LAST_DAY ? 1 : 0;
    }
    case BossUnitReach: {
        if (s.foes.empty()) return -1;
        const ObjectId b = s.foes[0];
        const Transform* bt = world.get<Transform>(b);
        const Needs* bn = world.get<Needs>(b);
        if (!bt || !bn) return -1;
        // Each second: if the boss lost health, how near its middle the nearest one fighting it stands; if a unit it fights lost
        // health, how far off it stood
        double& lastBoss = s.at["bossHp"];
        if (lastBoss == 0.0) lastBoss = bn->hp;
        if (bn->hp < lastBoss) {
            double nearest = 1e9;
            for (ObjectId u : tests.units) {
                const Combat* c = world.get<Combat>(u);
                const Transform* ut = world.get<Transform>(u);
                if (!up(world, u) || !c || c->target != b || !ut) continue;
                nearest = std::min(nearest, (double)std::hypot(ut->x - bt->x, ut->z - bt->z));
            }
            if (nearest < 1e8) {
                mark("bossHit");
                if (!s.at.count("closest") || nearest < s.at["closest"]) s.at["closest"] = nearest;
            }
        }
        lastBoss = bn->hp;
        for (ObjectId u : tests.units) {
            const Needs* n = world.get<Needs>(u);
            const Transform* ut = world.get<Transform>(u);
            if (!n || !ut) continue;
            const std::string k = "hp" + std::to_string(u);
            if (s.at.count(k) && n->hp < s.at[k]) {
                const double d = std::hypot(ut->x - bt->x, ut->z - bt->z);
                mark("unitHit");
                if (!s.at.count("farthest") || d > s.at["farthest"]) s.at["farthest"] = d;
            }
            s.at[k] = n->hp;
        }
        const double body = bodyRadius(world, b);
        std::snprintf(line, sizeof line, "boss body %.1f; it was hit at %.0f s, the nearest fighter %.1f from its middle; it hit a guard at %.0f s, "
                      "the farthest %.1f away", body, at("bossHit"), s.at.count("closest") ? s.at["closest"] : -1.0, at("unitHit"),
                      s.at.count("farthest") ? s.at["farthest"] : -1.0);
        s.note = line;
        if (at("bossHit") < 0.0 || at("unitHit") < 0.0 || t < 30.0) return 0;
        return s.at["closest"] >= body * 0.9 && s.at["farthest"] >= body ? 1 : -1;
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
    // The camera on what the case is about: the foe (a boss, a bear) once there is one, else the unit sent to do it (bomb.plant).
    // Taken once, so moving the camera by hand lets it go.
    if (!tests.state.at.count("focused")) {
        ObjectId focus = NO_OBJECT;
        if (!tests.state.foes.empty() && world.has<Entity>(tests.state.foes[0])) focus = tests.state.foes[0];
        else if (tests.current == BombPlant && !tests.units.empty()) focus = tests.units[0];
        if (focus != NO_OBJECT) {
            followUnit = focus;
            tests.state.at["focused"] = debugRoom.liveSeconds;
        }
    }
    int v = testCheck();
    const double realMs = (double)(SDL_GetTicks() - tests.realStart);
    std::string why;
    if (v == 0 && debugRoom.liveSeconds >= CASES[tests.current].cap) {
        v = -1;
        why = "; ran out of time (cap " + std::to_string((int)CASES[tests.current].cap) + " s)";
    }
    const double realMost = tests.plain ? RAID_REAL_MOST_MS : TEST_REAL_MOST_MS;
    if (v == 0 && realMs >= realMost) {
        v = -1;
        why = "; over " + std::to_string((int)(realMost / 60000.0)) + " real minutes";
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
    tests.plain = tests.current == RaidDefense || tests.current == RaidAttack;
    debugRoom.speed = tests.plain ? RAID_SPEED : TEST_SPEED;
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
