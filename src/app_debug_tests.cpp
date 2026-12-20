// The Debug Room's Tests scene: short test cases, each set out exactly as it needs (pieces built, units placed with their roles,
// timers aged) so that only the thing under test has to happen, checked once a game second, stopped as soon as it passes or can no
// longer pass, with a cap in game seconds and a hard cap of 3 real minutes. docs/test-plan.md has the plan; docs/debug-room.md how
// to run them (`test <name>`, `test <area>`, `test all` on the control channel, or Test-Kobold in tools/kobold_control.ps1).
//
// Also here: the NPC sanity watch, run in every live scene. An NPC unit whose village is on alarm or that has a foe near it, and that
// goes on with something else (a craft, a haul, a dance, a bed) for SANITY_GRACE game seconds, is flagged with what it was doing.
// The tests only set out and measure: any fix goes into the simulation, so real games get it.
#include "debug_log.h"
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
#include "raid_mode.h"
#include "rooms.h"
#include "recipes.h"
#include "wheelbarrow.h"
#include "trap.h"
#include "base_design.h"
#include "building_designs.h"
#include "game_tables.h"
#include "schedule.h"
#include "behavior_groups.h"
#include "chunk_source.h"
#include "build_plan.h"
#include "siege.h"
#include "hostility.h"
#include "inventory.h"
#include "items.h"
#include "mobs.h"
#include "npc_builders.h"
#include "npc_roles.h"
#include "prop_index.h"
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
#include <map>
#include <sstream>
#include <tuple>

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
    BombDoorFour, BombWallEight, BombArea, BombPlant, BombRunClear, BombHurt, BombMake, BombTiers, BombReach, BombSeveral, StabilityOverhang,
    BossWallReach, BossUnitReach,
    RaidBreach, RaidMaterials, RaidDefense, RaidAttack, RaidTunnel, RaidCity,
    BuildingCatalog, ClimbDrop, BuildNeeds, BuildCustom, BuildRepair,
    CaseCount
};
constexpr int CATALOG_TEST_X = 16, CATALOG_TEST_Z = 16;   // building.catalog: the corner of its rows
// bomb.tiers: its rows of doors, and the bombs each kind (bombItems(): Bomb, Mega, Omega) takes to break them
const BuildMaterial TIER_MATERIALS[4] = { BuildMaterial::Wood, BuildMaterial::Stone, BuildMaterial::Iron, BuildMaterial::Crystal };
const char* const TIER_MATERIAL_NAMES[4] = { "wood", "stone", "iron", "crystal" };
constexpr int TIER_BOMBS[4][3] = { { 4, 2, 2 }, { 8, 4, 3 }, { 10, 5, 4 }, { 12, 6, 4 } };
constexpr int TIER_APART = 12;   // tiles between the doors: past an Omega Bomb's blast and the run from it
// bomb.reach: units round each bomb, in tiles from it (1, 1.4, 2, 2.2, 2.8 and 3 off), and how many of them each kind reaches
constexpr int REACH_UNIT_AT[6][2] = { { 1, 0 }, { -1, -1 }, { 0, 2 }, { -2, 1 }, { 2, -2 }, { 0, -3 } };
constexpr int REACH_TILES[3] = { 9, 13, 21 }, REACH_UNITS[3] = { 2, 3, 4 };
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
    { "bomb.door_four", 180, 12, "a unit of yours with 5 Bombs plants one at a time by a wooden door, the next once the last has gone off: it stands after 3, breaks on the 4th" },
    { "bomb.wall_eight", 900, 12, "a unit of yours with 17 Bombs plants one at a time by a wooden wall: it stands after 15, breaks on the 16th (walls are 4 doors)" },
    { "bomb.area", 90, 12, "a unit of yours plants one Bomb by the door of a house with an upper floor: the 9 pieces in its 3x3x3 (3 of the wall and door, 3 foundation, 3 floor) hit, no others" },
    { "bomb.plant", 60, 12, "a unit of yours carrying a Bomb is sent to plant it at a door: planted, the Bomb gone from it, the door hit" },
    { "bomb.dodge", 40, 12, "a lit bomb among 6 citizens at work: all get clear before it goes off, none hurt" },
    { "bomb.hurt", 10, 12, "a bomb set off at once beside 4 units: the 3 in its 3x3 lose 40 health, the one 3 tiles off none" },
    { "bomb.make", 200, 12, "a Forge with 2 Iron Ore and 2 Sulfur Ore smelts 2 Iron Ingots and 2 Sulfur; a Bomb Machine set to Bombs with 4 Sulfur and 2 Stone makes a Bomb from 2 Sulfur and 1 Stone" },
    { "bomb.tiers", 300, 12, "a door of wood, stone, iron and Dragon Crystal for each kind of bomb, each with a unit of yours planting that kind by it one at a time till it breaks: Bombs 4, 8, 10, 12; Mega Bombs 2, 4, 5, 6; Omega Bombs 2, 3, 4, 4" },
    { "bomb.reach", 10, 12, "a Bomb, a Mega Bomb and an Omega Bomb put down (one each, on their own tiles) and set off at once on wide foundations with units round them: 9, 13 and 21 foundation tiles hit; the units 1 to 2.2 tiles off within each one's reach hurt (2, 3 and 4 of them), losing 40, 80 and 120 health, none further" },
    { "bomb.several", 60, 12, "a unit of yours with 4 Bombs sent to plant them one to a tile: the 3 in front of a wooden door and one two tiles out; another on a tile already taken refused, a 5th past the 4 it carries refused, a Bomb put down on a tile with one refused; all 4 lit together once the last is down, the door loses 45 at once (the one two out does not reach it), the unit unhurt with none left" },
    { "stability.overhang", 10, 12, "a 10x3 house with a whole upper floor loses its walls past the 3rd column: the floor within 4 tiles of a wall stays (20), the rest falls (10)" },
    { "boss.wall_reach", 900, 12, "a boss at a whole Perimeter, nobody home: it strikes a piece from its body's edge, breaks it in ~120 s, the Altar falls in ~30 s" },
    { "boss.unit_reach", 120, 12, "a boss against 8 guards with swords: both sides strike, from the boss's body edge, not its middle" },
    { "raid.breach", 300, 12, "4 raiders with 2 bombs each, at war with a house whose door faces away: they pick the door, plant 4, it breaks" },
    { "raid.materials", 240, 12, "a house each of wood, stone, iron and Dragon Crystal, and a raider for each carrying a Raid Mode bomber's 8 Bombs, 4 Mega and 4 Omega Bombs, planting together: each picks the kind its door needs, Bombs on wood (4, in two volleys), Mega Bombs on stone (4), Omega Bombs on iron and crystal (4 each)" },
    { "raid.defense", 21800, 0, "16 base designs from the tournament pool, each a faction of 3 builders that starts with one barrel, 100 wood and 20 stone on one foundation and gets the same again each morning, growing its base to keep them, against bands of 3 raiders on the same attack; the first 48 hours all building, then turns of 12 hours each, raiders (8 Bombs each, refilled at home each wave) then builders, till day 20; everyone works every hour (no sleep, no free time); a run where no raider has taken anything by day 5 is stopped as broken; the side out of turn is penned out cold; the fewest items missed wins, and designs doing 50% worse than the average are replaced" },
    { "raid.attack", 21800, 6, "An attack strategy per set, each a band of 3 raiders against its own faction on the same defence; days as raid.defense" },
    { "raid.tunnel", 7300, 0, "a sprawling base: a main tunnel forking into west and east arms, 32 rooms of their own sizes, 1-4 storeys, doors and kinds (stores, vaults, armories, barracks, workshops, halls, pantries, decoys), nobody home; 3 bombers (8 Bombs, more at home) and 7 loot carriers take all they can in 3 days; stopped as broken if nothing is taken in the first day" },
    { "raid.city", 7300, 0, "a whole town: a main road from the south crossed by 4 streets, 64 buildings along them (5x5 to 20x20, most L, T, U or cross shaped, inner walls and doors, 1-3 storeys, each a kind: stores, vaults, armories, barracks, workshops, halls, pantries, decoys; each of wood, stone, iron or Dragon Crystal), nobody home; 20 bombers (8 Bombs, 4 Mega and 4 Omega Bombs each, more at home) and 12 loot carriers with a Wagon each take all they can in 3 days; stopped as broken if nothing is taken in the first day" },
    { "building.catalog", 10, 12, "the 64 catalog buildings (8 purposes in 8 shapes) built finished: no piece missed, no floor falls, every room lit and reached, and each has the rooms its purpose promises (a Cottage a bedroom, Barracks barracks, a Kitchen a kitchen, a Great Hall a great hall, a Storehouse or Vault storerooms, a Workshop a forge or workshop, a Guardhouse beds)" },
    { "climb.drop", 60, 12, "units of yours upstairs sent to the ground: one with a gap in its upper wall and no ladder drops through it (losing a storey's fall, 15% of its health) and walks on; one behind whole walls stays up, unhurt; one with the gap and a ladder takes the ladder, unhurt; one whose floor breaks under it falls to the ground floor, hurt the same" },
    { "build.needs", 60, 12, "an NPC faction of 12 with no beds under a roof: the first building it lays is a Barracks (beds come first)" },
    { "build.custom", 60, 12, "an NPC faction of 12 whose claim is rock but for its camp and a strip 5 tiles wide: no premade Barracks fits, so it designs its own for the strip, one that is a Barracks by what stands in it, and lays it there" },
    { "build.repair", 120, 12, "an NPC faction's finished Vault (wood) loses its front door: at the builders' hourly look the door is laid again one material tougher, in stone (stone in store), its citizens build it, and a Trap goes on the tile inside it" },
};

bool up(World& w, ObjectId e) {
    const Needs* n = w.get<Needs>(e);
    return w.has<Entity>(e) && !outCold(w, e) && !inPrisonerCage(w, e) && (!n || n->hp > 0);
}

// raid.defense and raid.attack (docs/raid-defense.md, docs/raid-tournament.md)
constexpr int RAID_SETS = 16, RAID_DEFENDERS = 3, RAID_RAIDERS = 3, RAID_BOMBS = 8;   // Bombs a raider carries, filled up again at home each wave (more slows it: 40 weighed 60 against a carry limit of 40, a tenth of its speed)
// What a raid.tunnel or raid.city bomber carries of a kind of bomb, filled up again at home: the tunnel's (all wood) RAID_BOMBS Bombs;
// the town's what a Raid Mode bomber carries, Mega and Omega Bombs too, for its stone, iron and Dragon Crystal doors
int raidLoad(int item, bool city) { return item == bombItem() ? RAID_BOMBS : city ? RAID_MODE_BIG_BOMBS : 0; }
// Each set's zones, in 4 columns and 4 rows of the RAID_WORLD-tile room: a RAID_BUILD_ZONE square building zone, the raiders' zone east
// of it and open into it, the defenders' waiting zone south of it, apart
constexpr int RAID_WORLD = 512, RAID_COLUMNS = 4;
constexpr int RAID_BUILD_ZONE = 64, RAID_RAIDER_ZONE_W = 32;
static int raidZoneX(int i) { return 4 + (i % RAID_COLUMNS) * 101; }
static int raidZoneZ(int i) { return 60 + (i / RAID_COLUMNS) * 120; }
// Whether a spot is in one of set i's three zones: its building zone, its raiders' zone, its defenders' waiting zone (as laid out
// in the test's set-up)
static bool inRaidZones(int i, float x, float z) {
    const float ox = (float)raidZoneX(i), oz = (float)raidZoneZ(i), B = (float)RAID_BUILD_ZONE;
    auto in = [&](float x0, float z0, float w, float d) { return x >= x0 && z >= z0 && x <= x0 + w && z <= z0 + d; };
    return in(ox, oz, B, B) || in(ox + B, oz + 8.0f, (float)RAID_RAIDER_ZONE_W, B - 16.0f) || in(ox + 20.0f, oz + B + 16.0f, 24.0f, 16.0f);
}
// A base grows from one barrel on one foundation: each morning one more barrel, RAID_DAILY_WOOD more wood and RAID_DAILY_STONE more stone
// (the first day's too). Wood is about what 3 builders lay in a day, so the stone (a fifth of it, twice as strong) is short, and where it
// goes is the design's choice (its StonePlan). The plan is drawn for RAID_PLAN_BARRELS barrels, and laid stage by stage
constexpr int RAID_DAILY_WOOD = 100, RAID_DAILY_STONE = RAID_DAILY_WOOD / 5, RAID_PLAN_BARRELS = 20, RAID_PLAN_PILES = 6;
constexpr double RAID_FROM_HOUR = 0.0, RAID_TO_HOUR = 12.0;   // the raiders' hours: midnight to noon; the builders have the other 12
// The run starts at midnight: a day runs from noon to noon and its raid is its last 12 hours, so the first 48 hours (day 0's morning and
// all of day 1) are building, and from hour 48 the sides take turns of 12 hours. RAID_STEAL_BY_DAY: by the end of its raid (the 4th)
// some raider must have taken something, else the run is stopped as broken (raiders who can't steal test nothing)
constexpr int RAID_FIRST_DAY = 2, RAID_LAST_DAY = 20, RAID_STEAL_BY_DAY = 5;
constexpr int RAID_BARREL_ITEMS = 100;   // a barrel of loot counts as this many items (a raider's load of stock)
constexpr int RAID_SPEED = 64;
// raid.city is for watching: drawn, it plays at x4 (the Debug Room's speed buttons still change it), with no real-time limit to speak
// of; stats only, it runs as fast as the others
constexpr bool RAID_CITY_WATCH = true;   // raid.city at x4, to be watched
constexpr double RAID_REAL_MOST_MS = 900000.0;   // the raid tests' 30 days: up to 15 real minutes, drawn plain (tests.plain)
constexpr int RAID_TOWN_DAYS = 3, RAID_TOWN_BROKEN_DAY = 1;   // raid.tunnel and raid.city: 3 days; nothing taken in the first day, broken
constexpr int RAID_TOWN_FIGURE_ROWS = 9;                       // the rows of their stats (drawRaidTownFigures)
constexpr int RAID_BEST_DEFENSE = 2, RAID_BEST_ATTACK = 6;    // what the other side uses: the best so far (vault won the zoned 30-day run)
struct RaidSetRun {
    int faction = -1, defense = 0, attack = 0;
    DefenseStrategy strategy;   // its base's design (raid.defense: from the tournament's pool, poolIndex)
    int poolIndex = -1, stoneGiven = 0, missedNow = 0;
    std::vector<ObjectId> units, raiders;
    ObjectId keeper = NO_OBJECT, altarProp = NO_OBJECT;
    int zoneX = 0, zoneZ = 0;   // the building zone's corner (RAID_BUILD_ZONE square)
    std::string altarTrouble;   // the first thing found wrong with its Altar: not placed, gone, another owner's, out of its zone
    // Warnings: things that may spoil its result without making it useless (the first time each is seen), and what is counted
    std::vector<std::string> warnings;
    int stallHours = 0, lastBuilt = -1, idleRaids = 0, takenAtDusk = 0, brokenAtDusk = 0, repens = 0;
    bool warnedStall = false, warnedOwner = false, warnedWood = false;
    Vec2 altar{ 0.0f, 0.0f }, home{ 0.0f, 0.0f }, pen{ 0.0f, 0.0f }, raiderPen{ 0.0f, 0.0f };   // pens: where a side is kept out cold out of turn
    std::vector<Vec2> homeSpots;
    bool penned = false, raidersOut = false;
    int days = 0, lostOn = 0, respawns = 0, bombsGiven = 0;
    int stockStart = 0, barrelsStart = 0, claimFit = 0, piecesShort = 0, footprint = 0, floors = 1, bombsToCore = 0;
    int barrelsGiven = 0, woodGiven = 0, starterWood = 0, lostItems = 0;   // starterWood: the first morning's wood past the day's (not scored)
      // what it was given in all, and what of it is gone (the score: the fewest wins)
    int outOn = 0, given = 0;   // the day a raid left it no barrel at all: it is out of the game (no more barrels, wood or building)
    int startX = 0, startZ = 0;                            // the start foundation's corner (3 by 3): where new barrels wait for a spot
    std::vector<ObjectId> yardPiles, yardBarrels;          // stores not yet in a spot of the plan (on the start foundation, or beside it)
    std::vector<bool> moved;   // by plan piece: a store spot filled (carried in)
    int bx = 0, bz = 0, carriedIn = 0, builtDay5 = 0, kept = 0, itemsLeft = 0, gifted = 0;
    std::vector<int> itemsByRaid;
    std::vector<std::string> log;
    // The graph's lines, a point each game hour: the defenders' items kept (in the base, and wood spent on building), and the raiders'
    // take (items carried home, and building pieces their bombs broke)
    std::vector<float> keptLine, takenLine;
    // The latest hour's numbers, for the stats table: barrels it has, items lost so far, pieces built of the plan, the raiders' take
    int barrelsNow = 0, lostNow = 0, builtNow = 0, planPieces = 0, takenNow = 0, brokenNow = 0;
};
// raid.tunnel and raid.city, for their stats: the figures now (once a game second), and a point each game hour of the share taken
struct RaidTownRun {
    bool on = false;
    int barrels = 0, barrelsAll = 0, items = 0, itemsAll = 0, piles = 0, doorsStanding = 0, doorsAll = 0, walls = 0, planted = 0, given = 0;
    int bombers = 0, carriers = 0, toStore = 0, carrying = 0, wagonHome = 0, idle = 0, wagonLoads = 0;
    int downed = 0, downedByOwn = 0, dead = 0;   // raiders out cold (by their own side's blows or bombs), and dead
    int buildings = 0, pieces = 0, storeys = 0;
    std::vector<float> barrelsLine, itemsLine, doorsLine;   // per cent of all: barrels and items taken, doors broken
};
struct RaidRun {
    std::vector<RaidSetRun> sets;
    RaidTownRun town;
    int sampledHour = -1;
    int progressDay = 0;   // the last morning the progress file was written
    std::string stopped;   // why the run was stopped as useless: a unit out of its set's zones, an Altar lost or out of its zone
    bool poolSaved = false;   // the tournament's next generation written (once, at the end)
    bool stealChecked = false;   // RAID_STEAL_BY_DAY looked at
    std::string midRaid;      // what each band was doing 4 hours into the last raid (RaidState::last), for the progress file
    std::string poolNote;
};
RaidRun raidRun;
// How fast the current test runs: the real clock (ms) and the game's (live seconds) about once a real second, the last TEST_PACE_KEPT
constexpr size_t TEST_PACE_KEPT = 15;
std::vector<std::pair<uint64_t, double>> testPace;

// The raid tournament's pool (docs/raid-tournament.md): this generation's designs and their scores so far, kept in control/raid-pool.txt
// beside the game. Missed: the items a base was given over the run that it does not have at the end (taken by raiders, or never given
// because it went out), averaged over its runs; then broken pieces; then its plan's pieces. The fewest first.
struct PoolDesign {
    DefenseStrategy strategy;
    int id = 0, born = 1, runs = 0, pieces = 0;
    double missedSum = 0.0, brokenSum = 0.0;
    double missed() const { return runs ? missedSum / runs : 0.0; }
    double broken() const { return runs ? brokenSum / runs : 0.0; }
};
struct RaidPool {
    int generation = 1, nextId = 1;
    uint32_t seed = 20261217u;
    std::vector<PoolDesign> designs;
};
// Each generation only the designs doing much worse than the rest are dropped: items missed at least RAID_POOL_WORSE times the pool's
// average and RAID_POOL_WORSE_BY more (one barrel: so a small average can't drop a design over noise). Each is replaced by a changed copy
// of one of the best RAID_POOL_PARENTS (the better the more often), every RAID_POOL_NEW_EVERY-th by a new random design.
constexpr double RAID_POOL_WORSE = 1.5, RAID_POOL_WORSE_BY = 100.0;
constexpr int RAID_POOL_NEW_EVERY = 4, RAID_POOL_PARENTS = 6;
RaidPool raidPool;

std::string raidPoolPath(const std::string& dir) { return (dir.empty() ? std::string("control") : dir) + "/raid-pool.txt"; }

// The pool as written last, or the first generation (the hand designs, then random ones) when there is none or it can't be read
RaidPool loadRaidPool(const std::string& dir) {
    RaidPool pool;
    std::ifstream in(raidPoolPath(dir));
    std::string line;
    while (in && std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream words(line);
        std::string head;
        words >> head;
        if (head == "generation") {
            std::string k;
            words >> pool.generation >> k >> pool.nextId >> k >> pool.seed;
        } else if (head == "design") {
            PoolDesign d;
            std::string bar;
            words >> d.id >> d.born >> d.runs >> d.missedSum >> d.brokenSum >> d.pieces >> bar;
            std::string genes;
            std::getline(words, genes);
            if (bar == "|" && parseStrategy(genes, d.strategy)) pool.designs.push_back(d);
        }
    }
    if ((int)pool.designs.size() >= RAID_SETS) {
        pool.designs.resize(RAID_SETS);
        return pool;
    }
    pool = RaidPool{};
    for (const DefenseStrategy& s : defenseStrategies()) {
        PoolDesign d;
        d.strategy = s;
        d.id = pool.nextId++;
        pool.designs.push_back(d);
    }
    while ((int)pool.designs.size() < RAID_SETS) {
        PoolDesign d;
        d.strategy = randomStrategy(pool.seed);
        d.id = pool.nextId++;
        pool.designs.push_back(d);
    }
    return pool;
}

void saveRaidPool(const std::string& dir, const RaidPool& pool) {
    std::ofstream out(raidPoolPath(dir), std::ios::trunc);
    out << "# The raid tournament's pool (docs/raid-tournament.md): the designs of the next run and their scores so far. One a line: id,\n"
           "# generation born, runs, missed (sum), broken pieces (sum), plan pieces | its genes. Delete the file to start again.\n";
    out << "generation " << pool.generation << " next " << pool.nextId << " seed " << pool.seed << "\n";
    for (const PoolDesign& d : pool.designs) {
        out << "design " << d.id << " " << d.born << " " << d.runs << " " << (long long)std::llround(d.missedSum) << " " << (long long)std::llround(d.brokenSum)
            << " " << d.pieces << " | " << strategyText(d.strategy) << "\n";
    }
}

// The pool ranked, best first
std::vector<size_t> rankRaidPool(const RaidPool& pool) {
    std::vector<size_t> order;
    for (size_t i = 0; i < pool.designs.size(); ++i) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const PoolDesign &x = pool.designs[a], &y = pool.designs[b];
        if (std::abs(x.missed() - y.missed()) > 0.5) return x.missed() < y.missed();
        if (std::abs(x.broken() - y.broken()) > 0.05) return x.broken() < y.broken();
        return x.pieces < y.pieces;
    });
    return order;
}

// What the pool says about each gene: for each, the designs that have it against those that don't (the average items missed and pieces
// broken over their runs), the gene with the biggest difference first. With 16 designs and few runs each the groups are small, so each
// line says how many designs it is from. Added to control/raid-lessons.txt beside the game, and returned for the run's report.
std::string raidLessons(const std::string& dir) {
    struct Group {
        double missed = 0.0, broken = 0.0;
        int designs = 0, runs = 0;
    };
    using Family = std::map<std::string, Group>;
    std::vector<std::pair<std::string, Family>> families = { { "Perimeter", {} }, { "shape", {} },        { "stone plan", {} },  { "traps", {} },
                                                             { "doors first", {} }, { "harden breaches", {} }, { "trap breaches", {} } };
    const char* const SHAPES[] = { "rings", "halls", "courtyard", "courtyard_low", "maze", "compound", "rooms" };
    for (const PoolDesign& d : raidPool.designs) {
        if (d.runs == 0) continue;
        const DefenseStrategy& s = d.strategy;
        const std::string keys[] = { s.perimeter ? "yes" : "no",
                                     SHAPES[std::clamp(s.shape, 0, 6)],
                                     stonePlanWord(s.stone),
                                     s.traps ? "on" : "off",
                                     s.doorsFirst ? "on" : "off",
                                     s.hardenBreaches ? "on" : "off",
                                     s.trapBreaches ? "on" : "off" };
        for (size_t f = 0; f < families.size(); ++f) {
            Group& g = families[f].second[keys[f]];
            g.missed += d.missed();
            g.broken += d.broken();
            ++g.designs;
            g.runs += d.runs;
        }
    }
    // The difference between a family's best and worst group, both of 2 designs or more
    auto spread = [](const Family& fam) {
        double lo = 1e18, hi = -1e18;
        for (const auto& [k, g] : fam) {
            if (g.designs < 2) continue;
            lo = std::min(lo, g.missed / g.designs);
            hi = std::max(hi, g.missed / g.designs);
        }
        return hi > lo ? hi - lo : 0.0;
    };
    std::stable_sort(families.begin(), families.end(), [&](const auto& a, const auto& b) { return spread(a.second) > spread(b.second); });
    std::string out = "  Lessons of generation " + std::to_string(raidPool.generation) +
                      " (average items missed / pieces broken of the designs with each gene; the gene that made the most difference first):\n";
    for (const auto& [name, fam] : families) {
        std::vector<std::pair<std::string, Group>> groups(fam.begin(), fam.end());
        std::sort(groups.begin(), groups.end(), [](const auto& a, const auto& b) { return a.second.missed / a.second.designs < b.second.missed / b.second.designs; });
        char line[160];
        std::snprintf(line, sizeof line, "    %-16s (best to worst, a difference of %.0f):", name.c_str(), spread(fam));
        std::string row = line;
        for (const auto& [k, g] : groups) {
            std::snprintf(line, sizeof line, " %s %.0f / %.1f (%d design%s)%s", k.c_str(), g.missed / g.designs, g.broken / g.designs, g.designs,
                          g.designs == 1 ? "" : "s", &k == &groups.back().first ? "" : ";");
            row += line;
        }
        out += row + "\n";
    }
    std::ofstream((dir.empty() ? std::string("control") : dir) + "/raid-lessons.txt", std::ios::app) << out;
    return out;
}

// The end of a raid.defense run: each design's numbers added to the pool, the pool ranked (its averages), a line per design added to
// control/raid-history.txt, the designs much worse than the average dropped and replaced (changed copies of the best RAID_POOL_PARENTS, the better the more often,
// and RAID_POOL_NEW new ones; none the same as a design already in), and the next generation written. Returns a note of it.
std::string finishRaidGeneration(const std::string& dir) {
    for (const RaidSetRun& s : raidRun.sets) {
        if (s.poolIndex < 0 || s.poolIndex >= (int)raidPool.designs.size()) continue;
        PoolDesign& d = raidPool.designs[(size_t)s.poolIndex];
        ++d.runs;
        d.missedSum += s.missedNow;
        d.brokenSum += s.brokenNow;
        d.pieces = s.planPieces;
    }
    const std::vector<size_t> order = rankRaidPool(raidPool);
    // Which are dropped: much worse than the average
    double average = 0.0;
    for (const PoolDesign& d : raidPool.designs) average += d.missed() / (double)std::max<size_t>(1, raidPool.designs.size());
    const double cut = std::max(average * RAID_POOL_WORSE, average + RAID_POOL_WORSE_BY);
    std::vector<bool> dropped(raidPool.designs.size(), false);
    for (size_t i = 0; i < raidPool.designs.size(); ++i) dropped[i] = raidPool.designs[i].missed() >= cut;
    std::string note = "  Tournament generation " + std::to_string(raidPool.generation) + ", ranked by items missed (the average of its runs), then pieces broken, then plan pieces:\n";
    std::ofstream hist((dir.empty() ? std::string("control") : dir) + "/raid-history.txt", std::ios::app);
    hist << "generation " << raidPool.generation << "\n";
    for (size_t k = 0; k < order.size(); ++k) {
        const PoolDesign& d = raidPool.designs[order[k]];
        // The nights of this run the raiders attacked it at all (a base never attacked teaches nothing about its walls)
        int attacked = -1;
        for (const RaidSetRun& s : raidRun.sets) {
            if (s.poolIndex == (int)order[k]) attacked = RAID_LAST_DAY - RAID_FIRST_DAY + 1 - s.idleRaids;
        }
        char row[240];
        std::snprintf(row, sizeof row, "  %2d. #%-3d %-22s missed %6.0f, broken %5.1f, %4d pieces, attacked %2d of %d nights, %d run%s%s", (int)k + 1, d.id,
                      d.strategy.name.c_str(), d.missed(), d.broken(), d.pieces, attacked, RAID_LAST_DAY - RAID_FIRST_DAY + 1, d.runs, d.runs == 1 ? "" : "s",
                      dropped[order[k]] ? ", dropped" : "");
        note += std::string("  ") + row + "\n";
        hist << row << " | " << strategyText(d.strategy) << "\n";
    }
    {
        char line[200];
        std::snprintf(line, sizeof line, "  The pool's average: %.0f items missed; dropped: the designs at %.0f or more (1.5 times the average, and a barrel more)\n", average, cut);
        note += line;
        hist << line;
    }
    note += raidLessons(dir);
    std::vector<PoolDesign> next;
    for (size_t k = 0; k < order.size(); ++k) {
        if (!dropped[order[k]]) next.push_back(raidPool.designs[order[k]]);
    }
    const int parents = std::min(RAID_POOL_PARENTS, (int)next.size());
    auto genes = [](const DefenseStrategy& s) {
        DefenseStrategy t = s;
        t.name.clear();
        return strategyText(t);
    };
    for (int made = 0; (int)next.size() < RAID_SETS; ++made) {
        PoolDesign d;
        for (int tries = 0; tries < 20; ++tries) {
            if ((made + 1) % RAID_POOL_NEW_EVERY != 0 && parents > 0) {
                // A parent, the k-th best with weight parents - k
                raidPool.seed = raidPool.seed * 1664525u + 1013904223u;
                int pick = (int)((raidPool.seed >> 8) % (uint32_t)(parents * (parents + 1) / 2)), k = 0;
                while (pick >= parents - k) pick -= parents - k, ++k;
                d.strategy = mutateStrategy(next[(size_t)k].strategy, raidPool.seed);
            } else {
                d.strategy = randomStrategy(raidPool.seed);
            }
            bool same = false;
            for (const PoolDesign& o : next) same = same || genes(o.strategy) == genes(d.strategy);
            if (!same) break;
        }
        d.id = raidPool.nextId++;
        d.born = raidPool.generation + 1;
        bool taken = false;
        for (const PoolDesign& o : next) taken = taken || o.strategy.name == d.strategy.name;
        if (taken) d.strategy.name += "#" + std::to_string(d.id);
        note += "    new: #" + std::to_string(d.id) + " " + d.strategy.name + ((made + 1) % RAID_POOL_NEW_EVERY != 0 && parents > 0 ? " (a changed copy)" : " (random)") + "\n";
        next.push_back(d);
    }
    raidPool.designs = next;
    ++raidPool.generation;
    saveRaidPool(dir, raidPool);
    return note + "  Generation " + std::to_string(raidPool.generation) + " written to " + raidPoolPath(dir) + "\n";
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
    setTestFactions(0);   // a raid test sets its own again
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
    case BombMake: {
        // A Forge given both ores, and a Bomb Machine set to Bombs with its ingredients in it
        tests.faction = f;
        const ObjectId forge = placeBuiltProp(world, terrain, PropKind::Forge, TEST_X, TEST_Z, 0.0f, f, 0);
        PropKind machineKind{};
        const ObjectId machine = propKindNamed("BombMachine", machineKind) ? placeBuiltProp(world, terrain, machineKind, TEST_X + 5.0f, TEST_Z, 0.0f, f, 0) : NO_OBJECT;
        if (forge == NO_OBJECT || machine == NO_OBJECT) break;
        Storage* fs = world.get<Storage>(forge);
        Storage* ms = world.get<Storage>(machine);
        if (!fs || !ms) break;
        const int sulfurOre = 167, sulfur = 165, stone = 161, ironOre = 1;
        addToSlots(fs->slots.data(), (int)fs->slots.size(), ironOre, 2);
        addToSlots(fs->slots.data(), (int)fs->slots.size(), sulfurOre, 2);
        addToSlots(ms->slots.data(), (int)ms->slots.size(), sulfur, 4);
        addToSlots(ms->slots.data(), (int)ms->slots.size(), stone, 2);
        setCraftOrder(world, machine, recipeNamed("Bombs"), 0);
        tests.state.ids = { forge, machine };
        break;
    }
    case BombTiers: {
        // A door on a foundation tile for each material (a row each) and each kind of bomb (a column each), TIER_APART tiles apart,
        // so no blast (nor anyone running from one) reaches another door; each door's bombs go on the tile east of it, planted by a
        // unit of yours standing 3 tiles further east, carrying one more of its kind than the door takes
        const int x0 = (int)TEST_X, z0 = (int)TEST_Z;
        const std::vector<int>& items = bombItems();
        const int kinds = (int)items.size();
        tests.faction = f;
        for (int m = 0; m < 4; ++m) {
            for (int k = 0; k < kinds; ++k) {
                placeFoundation(world, terrain, x0 + TIER_APART * k, z0 + TIER_APART * m, x0 + TIER_APART * k, z0 + TIER_APART * m, f, TIER_MATERIALS[m]);
            }
        }
        finishAllBlueprints(world, terrain);
        for (int m = 0; m < 4; ++m) {
            for (int k = 0; k < kinds; ++k) {
                const int x = x0 + TIER_APART * k, z = z0 + TIER_APART * m;
                tests.state.ids.push_back(placePiece(world, terrain, PropKind::WoodDoor, x, z, f, TIER_MATERIALS[m], 0, 1));
                tests.state.spots.push_back(Vec2{ (float)x + 1.5f, (float)z + 0.5f });
                const ObjectId u = spawnUnit(world, terrain, rng, FACTION_PLAYER, (float)x + 4.5f, (float)z + 0.5f);
                if (Inventory* inv = u != NO_OBJECT ? world.get<Inventory>(u) : nullptr) addToInventory(*inv, items[(size_t)k], TIER_BOMBS[m][k] + 1);
                tests.units.push_back(u);
            }
        }
        finishAllBlueprints(world, terrain);
        spot((float)x0 + 1.5f * TIER_APART, (float)z0 + 1.5f * TIER_APART, 56.0f);
        break;
    }
    case BombReach: {
        // A 9x9 wooden foundation for each kind of bomb, 14 tiles apart, the bomb's spot on its middle tile and units round it
        testBase(f, TEST_X, TEST_Z, 0, 0, false);
        testSettle();
        tests.faction = f;
        const int kinds = (int)bombItems().size();
        for (int k = 0; k < kinds; ++k) {
            const int cx = (int)TEST_X + 12 + 14 * k, cz = (int)TEST_Z;
            placeFoundation(world, terrain, cx - 4, cz - 4, cx + 4, cz + 4, f);
            tests.state.spots.push_back(Vec2{ (float)cx + 0.5f, (float)cz + 0.5f });
        }
        finishAllBlueprints(world, terrain);
        for (const Vec2& c : tests.state.spots) {
            for (const auto& off : REACH_UNIT_AT) {
                const ObjectId u = spawnUnit(world, terrain, rng, f, c.x + (float)off[0], c.z + (float)off[1]);
                if (u == NO_OBJECT) continue;
                makeNpcCitizen(world, u, Vec2{ TEST_X, TEST_Z });
                tests.units.push_back(u);
            }
        }
        spot(TEST_X + 26.0f, TEST_Z, 34.0f);
        break;
    }
    case BombDoorFour:
    case BombWallEight:
    case BombArea:
    case BombPlant:
    case BombSeveral: {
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
        if (id == BombSeveral) {
            // The other two tiles in front of the door, slantwise beside it: a Bomb's blast there reaches it too; then one two tiles
            // straight out, which a Bomb's does not; and one more, past what the unit carries
            tests.state.spots.push_back(Vec2{ (float)x0 + 5.5f, (float)z0 + 1.5f });
            tests.state.spots.push_back(Vec2{ (float)x0 + 5.5f, (float)z0 + 3.5f });
            tests.state.spots.push_back(Vec2{ (float)x0 + 6.5f, (float)z0 + 2.5f });
            tests.state.spots.push_back(Vec2{ (float)x0 + 7.5f, (float)z0 + 2.5f });
        }
        // Every bomb is planted by a unit of yours carrying them, as a player plants them: one more than the piece takes for the
        // door and the wall (bomb.door_four, bomb.wall_eight), one for bomb.area and bomb.plant, 4 for bomb.several
        const int carried = id == BombSeveral ? 4 : id == BombDoorFour ? 5 : id == BombWallEight ? (int)std::lround(WALL_HEALTH / BOMB_DAMAGE) + 1 : 1;
        const ObjectId u = spawnUnit(world, terrain, rng, FACTION_PLAYER, (float)x0 + 14.0f, (float)z0 + 2.5f);
        if (Inventory* inv = u != NO_OBJECT ? world.get<Inventory>(u) : nullptr) addToInventory(*inv, bombItem(), carried);
        if (u != NO_OBJECT) tests.units.push_back(u);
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
    case RaidMaterials: {
        // A 5x5 house of each material in a row (wood, stone, iron, Dragon Crystal), 20 tiles apart, each of a faction of its own, its
        // door on its south side; 8 tiles south of each door a raider of a band of its own (RaidUnit) that raids only that house's
        // faction and plants together, carrying what a Raid Mode bomber does. With nothing to steal, each lays siege to the cheapest
        // piece it can get at: its door.
        world.resource<EveryoneAtWar>().on = true;
        world.resource<RaidState>() = RaidState{};
        world.resource<BombTally>() = BombTally{};
        const int raiders = testFaction(5);
        world.resource<NoLockpicking>().factions.insert(raiders);
        int together = 0;
        for (size_t i = 0; i < attackStrategies().size(); ++i) {
            if (std::string(attackStrategies()[i].name) == "together") together = (int)i;
        }
        for (int m = 0; m < 4; ++m) {
            const int g = testFaction(1 + m), x0 = (int)TEST_X + 20 * m, z0 = (int)TEST_Z;
            placeFoundation(world, terrain, x0, z0, x0 + 4, z0 + 4, g, TIER_MATERIALS[m]);
            finishAllBlueprints(world, terrain);
            for (int z = z0; z <= z0 + 4; ++z) {
                for (int x = x0; x <= x0 + 4; ++x) {
                    if (x != x0 && x != x0 + 4 && z != z0 && z != z0 + 4) continue;
                    const bool door = x == x0 + 2 && z == z0 + 4;
                    const ObjectId p = placePiece(world, terrain, door ? PropKind::WoodDoor : PropKind::WoodWall, x, z, g, TIER_MATERIALS[m], 0, door ? 2 : 0);
                    if (door) tests.state.ids.push_back(p);
                }
            }
            finishAllBlueprints(world, terrain);
            const ObjectId u = spawnUnit(world, terrain, rng, raiders, (float)x0 + 2.5f, (float)z0 + 12.5f);
            if (u != NO_OBJECT) {
                if (Behaviors* b = world.get<Behaviors>(u)) b->passive = true;
                RaidUnit ru;
                ru.band = m;
                ru.target = g;
                ru.strategy = together;
                world.add(u, ru);
                if (Inventory* inv = world.get<Inventory>(u)) {
                    // Exactly a Raid Mode bomber's load: any bombs its starting kit gave it go first, or the count used is off
                    for (ItemStack& slot : inv->slots) {
                        if (slot.count > 0 && isBombItem(slot.item)) slot = ItemStack{};
                    }
                    for (int b : bombItems()) addToInventory(*inv, b, b == bombItem() ? RAID_MODE_BOMBS : RAID_MODE_BIG_BOMBS);
                }
            }
            tests.units.push_back(u);
        }
        spot(TEST_X + 32.5f, TEST_Z + 6.0f, 50.0f);
        break;
    }
    case RaidTunnel:
    case RaidCity: {
        // The base: one faction's, nobody home, no Altar (nothing mends); the raiders' home 30 tiles south of its way in. The town is
        // Raid Mode's (raid_mode.h): the same set-up, on ground of its own with its roads painted on
        const bool city = (CaseId)id == RaidCity;
        raidRun = RaidRun{};   // no sets: the stats are the town's (raidRun.town)
        RaidTownLayout town;
        if (city) {
            town = raidTownLayout(RAID_TOWN_TEST_SEED);
            terrain.open(zonedFlatSource(RAID_TOWN_WORLD, town.ground));
            renderer.uploadTerrain(terrain);
            debugRoom.zoned = true;
        } else {
            town.design = designTunnelBase(7);
            town.x = 200;
            town.z = 120;
        }
        const BaseDesign& design = town.design;
        const int bx = town.x, bz = town.z;
        world.resource<EveryoneAtWar>().on = true;
        world.resource<RaidState>() = RaidState{};
        world.resource<BombTally>() = BombTally{};
        const int g = testFaction(1);
        int raiders = -1;
        for (int slot = 0; slot < PALETTE_COUNT && raiders < 0; ++slot) {
            if (slot != playerSlot() && paletteFactionId(slot) != g) raiders = paletteFactionId(slot);
        }
        world.resource<NoLockpicking>().factions.insert(raiders);
        // The raiders work every hour (no Sleep or Recreation hours), so night doesn't lay them down in a heap at home
        {
            BehaviorGroups& bg = behaviorGroups(world, raiders);
            bg.schedule.hours.fill((unsigned char)Activity::Work);
            for (Schedule& gs : bg.groupSchedules) gs.hours.fill((unsigned char)Activity::Work);
        }
        // In the town a barrel holds a little: 4 iron ingots; stockpiles get a full load of wood or stone
        RaidTownStock stock;
        if (city) {
            stock = placeRaidTown(world, terrain, town, g);
            debuglog::line("test", "raid.city: %d Boulders, %d Trees", (int)town.boulders.size(), (int)town.trees.size());
        } else {
            const int missed = buildPlanNow(world, terrain, design.plan, bx, bz, g, BuildMaterial::Wood);
            stock = stockRaidBase(world, g, 0);
            stock.missed = missed;
        }
        // The way in: the road (the town's) or door furthest south
        float inX = city ? town.inX : (float)bx, inZ = city ? town.inZ : (float)bz;
        for (const PlanPiece& p : design.plan.pieces) {
            if (!city && p.kind == PropKind::WoodDoor && (float)bz + p.z >= inZ) inX = (float)bx + p.x + 0.5f, inZ = (float)bz + p.z + 0.5f;
        }
        const int barrels = stock.barrels, missed = stock.missed;
        tests.state.at["stock"] = stock.stock;
        tests.state.at["piles"] = stock.piles;
        tests.state.at["pieces"] = (double)design.plan.pieces.size();
        tests.state.at["storeys"] = design.floors;
        tests.state.at["buildings"] = city ? std::stoi(design.plan.name.substr(10)) : 32;
        tests.state.at["barrels"] = barrels;
        tests.state.at["missed"] = missed;
        tests.state.at["doors"] = design.doors;
        tests.state.at["faction"] = g;
        const Vec2 home{ inX, inZ + 30.0f };
        tests.state.spots.push_back(home);
        // The Raider Barrel (tests only): what the raiders bring home goes in it, is counted and gone. They come to the spot beside it
        PropKind raiderBarrel = PropKind::Barrel;
        if (propKindNamed("RaiderBarrel", raiderBarrel)) {
            const ObjectId rb = makeProp(world, raiderBarrel, Transform{ home.x, terrain.heightAt(home.x, home.z - 2.0f), home.z - 2.0f });
            world.add(rb, Owner{ raiders });
        }
        // The tunnel: 3 bombers, 7 carriers. The town: 20 bombers, 12 carriers each with a Wagon
        const int count = city ? 32 : 10, bombers = city ? 20 : 3;
        for (int k = 0; k < count; ++k) {
            const ObjectId e = spawnUnit(world, terrain, rng, raiders, home.x - 9.0f + (float)(k % 10) * 2.0f, home.z + (float)(k / 10) * 2.0f);
            if (e == NO_OBJECT) continue;
            if (Behaviors* b = world.get<Behaviors>(e)) b->passive = true;
            RaidUnit ru;
            ru.band = 0;
            ru.target = g;
            ru.strategy = RAID_BEST_ATTACK;
            ru.hasHome = true;
            ru.homeX = home.x;
            ru.homeZ = home.z;
            ru.carrier = k >= bombers;
            if (city && ru.carrier) {
                const Transform* tr = world.get<Transform>(e);
                ru.wagon = makeProp(world, PropKind::Wagon, Transform{ tr->x, tr->y, tr->z + 1.5f });
                world.add(ru.wagon, Owner{ raiders });
            }
            world.add(e, ru);
            if (!ru.carrier) {
                if (Inventory* inv = world.get<Inventory>(e)) {
                    for (int b : bombItems()) {
                        if (raidLoad(b, city) > 0) addToInventory(*inv, b, raidLoad(b, city));
                    }
                }
            }
            tests.units.push_back(e);
        }
        spot((float)bx + design.plan.w * 0.5f, (float)bz + design.plan.d * 0.5f, 80.0f);
        break;
    }
    case RaidDefense:
    case RaidAttack: {
        // RAID_SETS sets, each in its own three zones of ground, with nothing but black (no ground: not walkable, not seen through)
        // round them: the defenders' building zone (their Altar and base), the raiders' zone beside it and open into it (they wait there
        // out cold, and bring loot back there, where it is destroyed), and the defenders' waiting zone apart (penned there out cold during
        // raids). raid.defense: a defence strategy per set, every band the same attack. raid.attack: an attack per band, the same defence.
        const bool defending = (CaseId)tests.current == RaidDefense;
        const int sets = defending ? RAID_SETS : std::min(RAID_SETS, (int)attackStrategies().size());
        if (defending) raidPool = loadRaidPool(control.dir);
        {
            std::vector<uint8_t> open((size_t)RAID_WORLD * RAID_WORLD, 0);
            auto zone = [&](int x0, int z0, int w, int d) {
                for (int z = z0; z < z0 + d; ++z) {
                    for (int x = x0; x < x0 + w; ++x) {
                        if (x >= 0 && z >= 0 && x < RAID_WORLD && z < RAID_WORLD) open[(size_t)z * RAID_WORLD + x] = 1;
                    }
                }
            };
            for (int i = 0; i < sets; ++i) {
                const int ox = raidZoneX(i), oz = raidZoneZ(i);
                zone(ox, oz, RAID_BUILD_ZONE, RAID_BUILD_ZONE);                                            // building
                zone(ox + RAID_BUILD_ZONE, oz + 8, RAID_RAIDER_ZONE_W, RAID_BUILD_ZONE - 16);              // raiders', open into it
                zone(ox + 20, oz + RAID_BUILD_ZONE + 16, 24, 16);                                         // defenders' waiting, apart
            }
            terrain.open(zonedFlatSource(RAID_WORLD, open));
            renderer.uploadTerrain(terrain);
            debugRoom.zoned = true;
            for (int z = 0; z < RAID_WORLD; ++z) {
                for (int x = 0; x < RAID_WORLD; ++x) {
                    if (!open[(size_t)z * RAID_WORLD + x]) terrain.setSightBlock(x, z, 64.0f);
                }
            }
        }
        world.resource<EveryoneAtWar>().on = true;
        world.resource<BrokenTally>() = BrokenTally{};
        world.resource<NoLockpicking>() = NoLockpicking{};
        raidRun = RaidRun{};
        // A test faction for each set (the 15 colored NPC factions are too few for 32), a colored one for every band of raiders
        setTestFactions(sets);
        std::vector<int> factions;
        for (int k = 0; k < sets; ++k) factions.push_back(TEST_FACTION_FIRST_ID + k);
        int raiders = -1;
        for (int slot = 0; slot < PALETTE_COUNT && raiders < 0; ++slot) {
            if (slot != playerSlot()) raiders = paletteFactionId(slot);
        }
        world.resource<NoLockpicking>().factions.insert(raiders);   // they bomb their way in: what is measured is what bombs cost
        for (int i = 0; i < sets; ++i) {
            RaidSetRun set;
            set.faction = factions[i];
            set.defense = defending ? i : RAID_BEST_DEFENSE;
            set.attack = defending ? RAID_BEST_ATTACK : i;
            set.strategy = defending ? raidPool.designs[(size_t)i].strategy : defenseStrategies()[RAID_BEST_DEFENSE];
            set.poolIndex = defending ? i : -1;
            const int ox = raidZoneX(i), oz = raidZoneZ(i);
            const int d = set.faction;
            // The base as it will be (for every barrel of the run, with stockpiles for the wood), laid by its keeper stage by stage
            const DefenseStrategy& ds = set.strategy;
            BaseDesign design = designRaidBase(ds, RAID_PLAN_BARRELS, RAID_PLAN_PILES);
            // Every room has a way out: doors the design was given for it, or tiles still shut in (its result is then no use)
            if (design.doorsAdded) set.log.push_back("design: " + std::to_string(design.doorsAdded) + " walls made doors so every room has a way out");
            if (design.shutIn) set.warnings.push_back("design: " + std::to_string(design.shutIn) + " floor tiles shut in with no way out");
            // The Altar: in the middle of the building zone when the base is built round it, else west in it with the base east of it
            const bool roundAltar = design.altarX >= 0;
            const float ax = (float)ox + (roundAltar ? 0.5f * RAID_BUILD_ZONE : 12.0f), az = (float)oz + 0.5f * RAID_BUILD_ZONE;
            const CampKit kit = placeCampKit(world, terrain, d, ax, az, 0.0f, true, 0);
            set.altarProp = kit.altar;
            set.zoneX = ox;
            set.zoneZ = oz;
            if (!kit.placed) set.altarTrouble = "its Altar could not be placed";
            world.resource<NpcOwnPlansOnly>().factions.insert(d);
            FactionRules rules = factionRules(world, d);
            rules.fortified = 25;
            rules.military = 0;
            setFactionRules(world, d, rules);
            invalidateClaims(world);
            for (PlanPiece& p : design.plan.pieces) {
                if (p.kind == PropKind::IronStockpile) p.kind = PropKind::WoodStockpile;   // wood and stone are given, no iron
            }
            const int bx = roundAltar ? (int)ax - design.altarX : (int)ax + 2, bz = roundAltar ? (int)az - design.altarZ : (int)az - design.plan.d / 2;
            set.claimFit = (int)checkFoundation(world, terrain, bx, bz, bx + design.plan.w - 1, bz + design.plan.d - 1, d);
            // The start: one barrel and RAID_DAILY_WOOD wood in a stockpile, on a finished 3 by 3 foundation in the middle of where the
            // base's core will be. Nothing else: what is built to keep them is the strategy's
            set.startX = bx + (design.startX >= 0 ? design.startX : design.plan.w / 2 - 1);
            set.startZ = bz + (design.startZ >= 0 ? design.startZ : design.plan.d / 2 - 1);
            if (const ObjectId fo = placeFoundation(world, terrain, set.startX, set.startZ, set.startX + 2, set.startZ + 2, d, ds.material); fo != NO_OBJECT) {
                finishBlueprint(world, terrain, fo);
            }
            set.stockStart = 0;
            set.barrelsStart = 0;            set.moved.assign(design.plan.pieces.size(), false);
            set.bx = bx;
            set.bz = bz;            set.footprint = design.plan.w * design.plan.d;
            set.floors = design.floors;
            // The plan's ground floor as text, for the note: # wall, D door, T trap, L ladder, b barrel, s stockpile, . floor
            {
                std::vector<std::string> rows((size_t)design.plan.d, std::string((size_t)design.plan.w, ' '));
                auto mark = [&](const PlanPiece& p, char c, bool over) {
                    if (p.x < 0.0f || p.z < 0.0f || p.x >= (float)design.plan.w || p.z >= (float)design.plan.d) return;   // a Perimeter piece
                    char& at = rows[(size_t)(int)p.z][(size_t)(int)p.x];
                    if (over || at == ' ') at = c;
                };
                for (const PlanPiece& p : design.plan.pieces) {
                    if (p.level != 0 && p.kind != PropKind::Barrel) continue;
                    if (p.kind == PropKind::Foundation) mark(p, '.', false);
                    else if (p.kind == PropKind::WoodWall) mark(p, '#', true);
                    else if (p.kind == PropKind::WoodDoor) mark(p, 'D', true);
                    else if (p.kind == PropKind::Ladder) mark(p, 'L', true);
                    else if (p.kind == PropKind::Barrel) mark(p, p.level > 0 ? 'B' : 'b', true);
                    else if (p.kind == PropKind::WoodStockpile) mark(p, 's', true);
                    else if (propInfo(p.kind).trap) mark(p, 'T', true);
                    else if (p.kind == PropKind::Bed) mark(p, 'B', true);
                    else if (p.kind == PropKind::Forge) mark(p, 'F', true);
                    else if (p.kind == PropKind::Stove) mark(p, 'K', true);
                    else if (p.kind == PropKind::WaterPump) mark(p, 'P', true);
                    else if (p.kind == PropKind::Table) mark(p, 'Y', true);
                    else if (p.kind == PropKind::Chair) mark(p, 'h', true);
                    else if (p.kind == PropKind::StandingTorch) mark(p, 'i', true);
                }
                set.log.push_back("plan " + std::to_string(design.plan.w) + "x" + std::to_string(design.plan.d) + ", " + std::to_string(design.doors) +
                                  " doors, " + std::to_string(design.bombsToCore) + " bombs to the core (B: a barrel upstairs):");
                for (const std::string& r : rows) set.log.push_back("  " + r);
            }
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
            // Everyone works every hour: the faction's schedule (and any group's) all Work, no Sleep or Recreation hours
            {
                BehaviorGroups& g = behaviorGroups(world, d);
                g.schedule.hours.fill((unsigned char)Activity::Work);
                for (Schedule& gs : g.groupSchedules) gs.hours.fill((unsigned char)Activity::Work);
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
        debugRoom.sides.push_back({ raiders, factionName(raiders), sets * RAID_RAIDERS });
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
    case BuildingCatalog: {
        // Every catalog building built finished in rows (a purpose a row, a shape a column) for one faction, nobody home. perHour keeps
        // what the set-up counted, for the check: pieces missed, doors a second connectRooms pass would add, tiles it finds shut in,
        // floor tiles the plans leave unheld, the plans' floor pieces, buildings with fewer storeys than meant (no room for a ladder), and
        // doors the catalog's own connectRooms pass had to add (designBuilding should leave every room reachable by itself)
        tests.faction = f;
        const std::vector<CatalogBuilding>& catalog = buildingCatalog();
        const std::vector<std::pair<int, int>> corners = catalogLayout(CATALOG_TEST_X, CATALOG_TEST_Z);
        int missed = 0, added = 0, shut = 0, unheld = 0, floors = 0, low = 0, cut = 0, x1 = 0, z1 = 0;
        for (size_t k = 0; k < catalog.size(); ++k) {
            int doorsCut = 0;
            const BuildPlan plan = catalogPlan(catalog[k], &doorsCut);
            cut += doorsCut;
            if (doorsCut > 0 && tests.state.why.size() < 400) tests.state.why += " | " + catalog[k].name + ": " + std::to_string(doorsCut) + " doors added to reach its rooms";
            if (plan.floors < catalog[k].storeys) {
                ++low;
                if (tests.state.why.size() < 400) tests.state.why += " | " + catalog[k].name + ": " + std::to_string(plan.floors) + " storeys of " + std::to_string(catalog[k].storeys);
            }
            BuildPlan again = plan;
            int shutIn = 0;
            added += connectPlanRooms(again, shutIn);
            shut += shutIn;
            unheld += planUnheldFloors(plan);
            for (const PlanPiece& p : plan.pieces) floors += propInfo(p.kind).upperFloor ? 1 : 0;
            const int m = buildPlanNow(world, terrain, plan, corners[k].first, corners[k].second, f, BuildMaterial::Wood);
            if (m > 0 && tests.state.why.size() < 400) tests.state.why += " | " + catalog[k].name + ": " + std::to_string(m) + " pieces missed";
            missed += m;
            x1 = std::max(x1, corners[k].first + plan.w);
            z1 = std::max(z1, corners[k].second + plan.d);
        }
        tests.state.perHour = { missed, added, shut, unheld, floors, low, cut };
        spot((float)(CATALOG_TEST_X + x1) * 0.5f, (float)(CATALOG_TEST_Z + z1) * 0.5f, (float)(x1 - CATALOG_TEST_X) * 0.6f);
        break;
    }
    case ClimbDrop: {
        // Houses of yours, each with a unit of yours on its upper floor: A a gap in its upper east wall and no other way down, B whole upper
        // walls and no way down, D the gap and a ladder, C (3x3, no upper walls) whose floor is broken under its unit at the start. Each
        // house's ground floor has a door on its east side. tests.units and spots in that order: A, B, D, C.
        const int x0 = (int)TEST_X, z0 = (int)TEST_Z;
        tests.faction = FACTION_PLAYER;
        auto house = [&](int hx, int hz, int size, bool gap, bool ladder, bool upperWalls) {
            const int last = size - 1, mid = size / 2;
            auto ring = [&](int x, int z) { return x == hx || x == hx + last || z == hz || z == hz + last; };
            placeFoundation(world, terrain, hx, hz, hx + last, hz + last, FACTION_PLAYER);
            finishAllBlueprints(world, terrain);
            for (int z = hz; z <= hz + last; ++z) {
                for (int x = hx; x <= hx + last; ++x) {
                    if (!ring(x, z)) continue;
                    const bool door = x == hx + last && z == hz + mid;
                    placePiece(world, terrain, door ? PropKind::WoodDoor : PropKind::WoodWall, x, z, FACTION_PLAYER, BuildMaterial::Wood, 0, door ? 1 : 0);
                }
            }
            if (ladder) placePiece(world, terrain, PropKind::Ladder, hx + 1, hz + 1, FACTION_PLAYER, BuildMaterial::Wood, 0, 0);
            finishAllBlueprints(world, terrain);
            for (int z = hz; z <= hz + last; ++z) {
                for (int x = hx; x <= hx + last; ++x) {
                    if (!(ladder && x == hx + 1 && z == hz + 1)) placePiece(world, terrain, PropKind::UpperFloor, x, z, FACTION_PLAYER, BuildMaterial::Wood, 0);
                }
            }
            finishAllBlueprints(world, terrain);
            if (!upperWalls) return;
            for (int z = hz; z <= hz + last; ++z) {
                for (int x = hx; x <= hx + last; ++x) {
                    if (ring(x, z) && !(gap && x == hx + last && z == hz + mid)) placePiece(world, terrain, PropKind::WoodWall, x, z, FACTION_PLAYER, BuildMaterial::Wood, 1);
                }
            }
            finishAllBlueprints(world, terrain);
        };
        auto upstairs = [&](float x, float z) {
            const ObjectId u = spawnUnit(world, terrain, rng, FACTION_PLAYER, x + 12.0f, z);
            if (u == NO_OBJECT) return;
            Transform* tr = world.get<Transform>(u);
            tr->x = x;
            tr->z = z;
            tr->y = terrain.heightAt(x, z) + storeyBaseHeight(1);
            world.add(u, Upstairs{ foundationAt(world, tileOf(x), tileOf(z)), 1 });
            tests.units.push_back(u);
        };
        house(x0, z0, 5, true, false, true);
        house(x0, z0 + 10, 5, false, false, true);
        house(x0, z0 + 20, 5, true, true, true);
        house(x0 + 20, z0, 3, false, false, false);
        upstairs((float)x0 + 2.5f, (float)z0 + 2.5f);
        upstairs((float)x0 + 2.5f, (float)z0 + 12.5f);
        upstairs((float)x0 + 2.5f, (float)z0 + 22.5f);
        upstairs((float)x0 + 21.5f, (float)z0 + 1.5f);
        for (int k = 0; k < 3; ++k) tests.state.spots.push_back(Vec2{ (float)x0 + 12.5f, (float)z0 + 2.5f + 10.0f * k });
        tests.state.spots.push_back(Vec2{ (float)x0 + 21.5f, (float)z0 + 1.5f });
        spot((float)x0 + 10.0f, (float)z0 + 11.0f, 34.0f);
        break;
    }
    case BuildNeeds:
    case BuildCustom: {
        // An NPC base of 12 citizens with no beds under a roof (the camp's bedrolls lie in the open), building its houses before its
        // Perimeter. build.custom: its claim is rock but for the camp and a strip 5 tiles wide running east from it, too narrow for any
        // premade Barracks (the narrowest, the Inn, is 6 by 7); its 12 stand in the strip.
        const bool custom = id == BuildCustom;
        const int cx = (int)TEST_X, cz = (int)TEST_Z;
        if (custom) {
            std::vector<uint8_t> open((size_t)RAID_WORLD * RAID_WORLD, 1);
            for (int z = 0; z < RAID_WORLD; ++z) {
                for (int x = 0; x < RAID_WORLD; ++x) {
                    const int dx = x - cx, dz = z - cz;
                    if (dx * dx + dz * dz > 34 * 34) continue;
                    const bool camp = dx >= -7 && dx <= 5 && dz >= -5 && dz <= 5;
                    const bool strip = dx >= 6 && dx <= 23 && dz >= -2 && dz <= 2;
                    if (!camp && !strip) open[(size_t)z * RAID_WORLD + x] = 3;
                }
            }
            terrain.open(zonedFlatSource(RAID_WORLD, open));
            renderer.uploadTerrain(terrain);
            debugRoom.zoned = true;
        }
        testBase(f, TEST_X, TEST_Z, custom ? 0 : 12, 0, false);
        if (custom) {
            for (int k = 0; k < 12; ++k) {
                const ObjectId u = spawnUnit(world, terrain, rng, f, TEST_X + 8.5f + (float)k, TEST_Z + (k % 2 ? 1.5f : -0.5f));
                if (u != NO_OBJECT) tests.units.push_back(u);
            }
            debugRoom.sides.back().brought = (int)tests.units.size();
        }
        FactionRules rules = factionRules(world, f);
        rules.buildOrder = BuildOrder::BaseFirst;
        setFactionRules(world, f, rules);
        testSettle();
        spot(TEST_X + (custom ? 10.0f : 0.0f), TEST_Z, 44.0f);
        break;
    }
    case BuildRepair: {
        // An NPC base of 6 with a finished Vault east of its camp (the catalog's first, built in wood), kept as its finished building
        // (a PlanSite, done) and all but an hour old, so it is looked over at the builders' next look. It lays nothing new and no
        // Perimeter (NpcOwnPlansOnly), so only repairs happen. The Vault's front door is broken: tests.state.spots has its tile, then
        // the tile inside it.
        testBase(f, TEST_X, TEST_Z, 6, 0, false);
        world.resource<NpcOwnPlansOnly>().factions.insert(f);
        testSettle();
        const CatalogBuilding* vault = nullptr;
        for (const CatalogBuilding& b : buildingCatalog()) {
            if (b.purpose == BuildingPurpose::Vault) {
                vault = &b;
                break;
            }
        }
        if (!vault) break;
        const BuildPlan plan = catalogPlan(*vault);
        const int x0 = (int)TEST_X + 7, z0 = (int)TEST_Z - plan.d / 2;
        const int missed = buildPlanNow(world, terrain, plan, x0, z0, f, BuildMaterial::Wood);
        const std::vector<PlanRect> rects = planFoundationRects(plan);
        const ObjectId anchor = rects.empty() ? NO_OBJECT : foundationAt(world, x0 + rects[0].x0, z0 + rects[0].z0);
        if (anchor == NO_OBJECT) break;
        PlanSite site;
        site.plan = plan.name;
        site.x = x0;
        site.z = z0;
        site.material = (int)BuildMaterial::Wood;
        site.hours = 0.95;
        site.done = true;
        world.add(anchor, site);
        const std::vector<bool> foot = planFootprint(plan);
        auto inFoot = [&](int i, int j) { return i >= 0 && j >= 0 && i < plan.w && j < plan.d && foot[(size_t)(i + j * plan.w)]; };
        const int sx[4] = { 1, -1, 0, 0 }, sz[4] = { 0, 0, 1, -1 };
        for (const PlanPiece& p : plan.pieces) {
            if (!propInfo(p.kind).door || p.level != 0) continue;
            const int i = (int)std::floor(p.x), j = (int)std::floor(p.z);
            int out = -1;
            for (int k = 0; k < 4 && out < 0; ++k) {
                if (!inFoot(i + sx[k], j + sz[k])) out = k;
            }
            if (out < 0) continue;
            ObjectId door = NO_OBJECT;
            for (ObjectId e : world.view<Prop, Transform>()) {
                const Transform* tr = world.get<Transform>(e);
                if (propInfo(world.get<Prop>(e)->kind).door && tileOf(tr->x) == x0 + i && tileOf(tr->z) == z0 + j && storeyOf(world, e) == 0) door = e;
            }
            if (door == NO_OBJECT) continue;
            breakBuilding(world, door, false);
            const int ix = x0 + i - sx[out], iz = z0 + j - sz[out];
            for (ObjectId e : propsOfKind(world, trapKind())) {   // a Trap the Vault had there goes, so the one there at the end is the repair's
                const Transform* tr = world.get<Transform>(e);
                if (tr && tileOf(tr->x) == ix && tileOf(tr->z) == iz && storeyOf(world, e) == 0) {
                    world.destroy(e);
                    break;
                }
            }
            tests.state.spots.push_back(Vec2{ (float)(x0 + i) + 0.5f, (float)(z0 + j) + 0.5f });
            tests.state.spots.push_back(Vec2{ (float)ix + 0.5f, (float)iz + 0.5f });
            break;
        }
        debuglog::line("test", "build.repair: %s (%dx%d) at %d,%d, %d pieces missed; door broken: %s", plan.name.c_str(), plan.w, plan.d, x0, z0, missed,
                       tests.state.spots.empty() ? "none" : "yes");
        spot((float)x0 + (float)plan.w * 0.5f, (float)z0 + (float)plan.d * 0.5f, 30.0f);
        break;
    }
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
        // As felling.cpp counts them: a tree the faction planted itself stands for its wood, and only the ground floor is looked at
        int marked = 0, kept = 0, planted = 0;
        std::string keptKinds;
        for (ObjectId e : world.view<Prop, Transform>()) {
            const PropInfo& info = propInfo(world.get<Prop>(e)->kind);
            const Transform* tr = world.get<Transform>(e);
            if ((!info.fellable && !info.stump) || std::hypot(tr->x - c->x, tr->z - c->z) > c->radius || storeyOf(world, e) != 0) continue;
            if (const Owner* o = world.get<Owner>(e); o && o->faction == f && info.fellable) {
                ++planted;
                continue;
            }
            if (world.has<FellMark>(e)) ++marked;
            else {
                ++kept;
                keptKinds += std::string(keptKinds.empty() ? "" : ",") + info.key;
            }
        }
        std::snprintf(line, sizeof line, "%d marked, %d kept (%s), %d planted by it, claim radius %.0f", marked, kept, keptKinds.c_str(), planted,
                      c->radius);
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
    case BombMake: {
        if (s.ids.size() < 2) return -1;
        const ObjectId forge = s.ids[0], machine = s.ids[1];
        const Output* fo = world.get<Output>(forge);
        const Output* mo = world.get<Output>(machine);
        const Storage* ms = world.get<Storage>(machine);
        if (!fo || !mo || !ms) return -1;
        // The machine's batch: made at once by hand (its worker is not what is tested), once, when nothing blocks it
        if (!s.at.count("made")) {
            const char* why = craftBlock(world, machine);
            if (why) {
                s.note = std::string("the Bomb Machine can't work: ") + why;
                return -1;
            }
            finishCraft(world, machine, NO_OBJECT);
            mark("made");
        }
        const int ingots = countInSlots(fo->slots.data(), STORAGE_SLOTS, 92), sulfur = countInSlots(fo->slots.data(), STORAGE_SLOTS, 165);
        const int bombs = countInSlots(mo->slots.data(), STORAGE_SLOTS, bombItem());
        const int sulfurLeft = countInSlots(ms->slots.data(), (int)ms->slots.size(), 165), stoneLeft = countInSlots(ms->slots.data(), (int)ms->slots.size(), 161);
        std::snprintf(line, sizeof line, "Forge made %d Iron Ingots and %d Sulfur; the Bomb Machine made %d Bomb, %d Sulfur and %d Stone left in it", ingots, sulfur,
                      bombs, sulfurLeft, stoneLeft);
        s.note = line;
        if (bombs != 1 || sulfurLeft != 2 || stoneLeft != 1) return -1;
        return ingots >= 2 && sulfur >= 2 ? 1 : 0;
    }
    case BombTiers: {
        // Each door's unit plants the next bomb of its kind on the tile east of it once the last one there has gone off, as a player
        // would, till the door breaks: it must take TIER_BOMBS
        const std::vector<int>& kinds = bombItems();
        const size_t n = 4 * kinds.size();
        if (kinds.size() != 3 || s.ids.size() != n || s.spots.size() != n || tests.units.size() != n) return -1;
        bool going = false, wrong = false;
        std::string got = "bombs planted to break a door (Bomb/Mega/Omega):";
        for (size_t i = 0; i < n; ++i) {
            const int m = (int)i / 3, k = (int)i % 3, need = TIER_BOMBS[m][k];
            const ObjectId u = tests.units[i];
            const Inventory* inv = u != NO_OBJECT ? world.get<Inventory>(u) : nullptr;
            if (!inv) return -1;
            const int used = need + 1 - countInSlots(inv->slots.data(), INVENTORY_SLOTS, kinds[(size_t)k]);
            const bool standing = world.has<Prop>(s.ids[i]), down = bombOnTile(world, s.spots[i].x, s.spots[i].z, 0);
            if (standing && !down && !world.has<PlantBomb>(u) && used <= need) orderPlantBomb(world, u, s.spots[i].x, s.spots[i].z, 0, kinds[(size_t)k]);
            going = going || standing || down || world.has<PlantBomb>(u);
            if (used > need || (!standing && !down && used != need)) wrong = true;
            if (k == 0) got += std::string(" ") + TIER_MATERIAL_NAMES[m] + " ";
            got += std::to_string(used) + (standing ? "+" : "") + (k < 2 ? "/" : ",");
        }
        s.note = got + " want wood 4/2/2, stone 8/4/3, iron 10/5/4, crystal 12/6/4 (+: still standing)";
        if (wrong) return -1;
        return going ? 0 : 1;
    }
    case BombReach: {
        // All three set off at once, the loss taken at once (as in bomb.hurt); then the foundation tiles and units each one hit
        const std::vector<int>& kinds = bombItems();
        if (kinds.size() != 3 || s.spots.size() != 3 || tests.units.size() != 18) return -1;
        if (!s.at.count("set")) {
            for (ObjectId u : tests.units) s.at["hp" + std::to_string(u)] = world.get<Needs>(u)->hp;
            for (size_t k = 0; k < 3; ++k) {
                const ObjectId b = placeBomb(world, terrain, f, s.spots[k].x, s.spots[k].z, 0, bombKindOf(kinds[k]));
                if (b == NO_OBJECT) {
                    s.note = "a bomb could not be put down on a foundation";
                    return -1;
                }
                blastBomb(world, b);
            }
            for (ObjectId u : tests.units) s.at["lost" + std::to_string(u)] = s.at["hp" + std::to_string(u)] - world.get<Needs>(u)->hp;
            mark("set");
        }
        bool ok = true;
        std::string got;
        for (size_t k = 0; k < 3; ++k) {
            const int cx = tileOf(s.spots[k].x), cz = tileOf(s.spots[k].z);
            int tiles = 0, hurt = 0;
            std::string lost;
            for (ObjectId e : world.view<Prop, Health, Transform>()) {
                const Health* h = world.get<Health>(e);
                if (!propInfo(world.get<Prop>(e)->kind).foundation || h->value >= h->max) continue;
                const Transform* tr = world.get<Transform>(e);
                if (std::abs(tileOf(tr->x) - cx) <= 4 && std::abs(tileOf(tr->z) - cz) <= 4) ++tiles;
            }
            const int power = propInfo(bombKindOf(kinds[k])).bombPower;
            for (size_t j = 0; j < 6; ++j) {
                const ObjectId u = tests.units[k * 6 + j];
                const int was = (int)s.at["hp" + std::to_string(u)], loss = (int)s.at["lost" + std::to_string(u)];
                const bool within = (int)j < REACH_UNITS[k];
                hurt += loss > 0 ? 1 : 0;
                lost += (lost.empty() ? "" : ",") + std::to_string(loss);
                if (loss != (within ? std::min(was, BOMB_UNIT_DAMAGE * power) : 0)) ok = false;
            }
            if (tiles != REACH_TILES[k]) ok = false;
            got += std::string(k ? "; " : "") + itemNameOf(kinds[k]) + ": " + std::to_string(tiles) + " tiles, " + std::to_string(hurt) + " units hurt (lost " + lost + ")";
        }
        s.note = got + "; want 9, 13 and 21 tiles, 2, 3 and 4 units";
        return ok ? 1 : -1;
    }
    case BombDoorFour:
    case BombWallEight: {
        // The unit plants one Bomb at the spot whenever none is down there, as a player would, until the piece breaks: it must take
        // exactly 4 (a door) or 16 (a wall)
        if (s.ids.empty() || s.spots.empty() || tests.units.empty()) return -1;
        const ObjectId target = s.ids[0], u = tests.units[0];
        const int need = tests.current == BombDoorFour ? 4 : (int)std::lround(WALL_HEALTH / BOMB_DAMAGE);
        const Inventory* inv = world.get<Inventory>(u);
        if (!inv) return -1;
        const int used = need + 1 - countInSlots(inv->slots.data(), INVENTORY_SLOTS, bombItem());
        const bool down = bombOnTile(world, s.spots[0].x, s.spots[0].z, 0);
        const bool standing = world.has<Prop>(target);
        if (standing && !down && !world.has<PlantBomb>(u) && used <= need) orderPlantBomb(world, u, s.spots[0].x, s.spots[0].z, 0, bombItem());
        const Health* h = world.get<Health>(target);
        std::snprintf(line, sizeof line, "%d bombs planted one after another by a unit of yours; the %s %s (health %.0f of %.0f)", used,
                      need == 4 ? "door" : "wall", standing ? "stands" : "broke", h ? h->value : 0.0, h ? h->max : 0.0);
        s.note = line;
        if (!standing && !down) return used == need ? 1 : -1;
        return used > need ? -1 : 0;
    }
    case BombArea: {
        if (s.spots.empty() || tests.units.empty()) return -1;
        const ObjectId u = tests.units[0];
        if (!s.at.count("set")) {
            // The unit plants its one Bomb by the door, as a player would
            if (!orderPlantBomb(world, u, s.spots[0].x, s.spots[0].z, 0, bombItem())) return -1;
            mark("set");
            return 0;
        }
        if (bombOnTile(world, s.spots[0].x, s.spots[0].z, 0)) {
            mark("down");
            return 0;
        }
        if (at("down") < 0.0) return world.has<PlantBomb>(u) ? 0 : -1;   // never planted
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
    case BombSeveral: {
        if (tests.units.empty() || s.spots.size() < 5 || s.ids.empty()) return -1;
        const ObjectId u = tests.units[0], door = s.ids[0];
        if (!s.at.count("sent")) {
            s.at["hp"] = world.get<Needs>(u)->hp;
            bool ok = true;
            for (size_t k = 0; k < 3; ++k) ok = orderPlantBomb(world, u, s.spots[k].x, s.spots[k].z, 0, bombItem(), k > 0) && ok;
            // Another on the first's tile, already that order's spot: refused (one bomb to a tile) though it carries a 4th
            s.at["fourth"] = orderPlantBomb(world, u, s.spots[0].x, s.spots[0].z, 0, bombItem(), true) ? 1.0 : 0.0;
            // The 4th on a free tile two straight out (its blast short of the door): taken; then a 5th, past the 4 it carries: refused
            ok = orderPlantBomb(world, u, s.spots[3].x, s.spots[3].z, 0, bombItem(), true) && ok;
            s.at["ordered"] = ok ? 1.0 : 0.0;
            s.at["fifth"] = orderPlantBomb(world, u, s.spots[4].x, s.spots[4].z, 0, bombItem(), true) ? 1.0 : 0.0;
            mark("sent");
        }
        int laid = 0, lit = 0;
        for (ObjectId e : world.view<Prop>()) {
            if (!propInfo(world.get<Prop>(e)->kind).bomb) continue;
            laid += world.has<BombLaid>(e) ? 1 : 0;
            lit += world.has<Fuse>(e) ? 1 : 0;
        }
        if (laid + lit > 0 && !s.at.count("stack")) {
            // A Bomb put down on the first spot, which has one now: refused
            s.at["stack"] = placeBomb(world, terrain, f, s.spots[0].x, s.spots[0].z, 0) == NO_OBJECT ? 1.0 : 0.0;
        }
        s.at["mostLit"] = std::max(at("mostLit"), (double)lit);
        const Health* h = world.get<Health>(door);
        if (h && h->value < h->max) mark("hit");
        if (h && h->value <= h->max - 3.0 * BOMB_DAMAGE + 0.01) mark("three");
        const Inventory* inv = world.get<Inventory>(u);
        const int left = inv ? countInSlots(inv->slots.data(), INVENTORY_SLOTS, bombItem()) : -1;
        const int lost = (int)s.at["hp"] - world.get<Needs>(u)->hp;
        std::snprintf(line, sizeof line, "4 spots ordered %s; another on a taken tile %s; a 5th past the 4 carried %s; a Bomb put down on a taken tile %s; "
                      "most lit at once %d; door hit at %.0f s, 45 down at %.0f s (health %.0f of %.0f); the unit lost %d, %d Bombs left",
                      at("ordered") > 0.5 ? "yes" : "NO", at("fourth") > 0.5 ? "TAKEN" : "refused", at("fifth") > 0.5 ? "TAKEN" : "refused",
                      at("stack") > 0.5 ? "refused" : at("stack") < 0.0 ? "untried" : "TAKEN", (int)at("mostLit"), at("hit"), at("three"), h ? h->value : -1.0,
                      h ? h->max : -1.0, lost, left);
        s.note = line;
        if (at("three") >= 0.0 && laid + lit == 0) {
            // The three in front of the door hit it (45), the one two out does not: it stands at 15
            const bool ok = at("ordered") > 0.5 && at("fourth") < 0.5 && at("fifth") < 0.5 && at("stack") > 0.5 && (int)at("mostLit") == 4 &&
                            at("three") - at("hit") <= 1.0 && lost == 0 && left == 0 && h && std::abs(h->value - (h->max - 3.0 * BOMB_DAMAGE)) < 0.01;
            return ok ? 1 : -1;
        }
        return 0;
    }
    case BombRunClear:
    case BombHurt: {
        if (s.spots.empty() || tests.units.empty()) return -1;
        if (!s.at.count("set")) {
            for (ObjectId u : tests.units) s.at["hp" + std::to_string(u)] = world.get<Needs>(u)->hp;
            const ObjectId b = placeBomb(world, terrain, f, s.spots[0].x, s.spots[0].z, 0);
            if (b == NO_OBJECT) return -1;
            if (tests.current == BombHurt) {
                // The loss is taken at once: a citizen with something to heal with (the Heal behavior) uses it within the game second
                blastBomb(world, b);
                for (ObjectId u : tests.units) {
                    s.at["hp" + std::to_string(u)] -= world.get<Needs>(u)->hp;   // now what it lost
                    s.at["lost" + std::to_string(u)] = 1;
                }
            }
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
            const int d = s.at.count("lost" + std::to_string(u)) ? (int)s.at["hp" + std::to_string(u)] : (int)s.at["hp" + std::to_string(u)] - n->hp;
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
    case BuildingCatalog: {
        if (s.perHour.size() < 7) {
            s.note = "set-up: nothing counted";
            return -1;
        }
        // First the game's own look for floors with nothing under them; a second later, what stands
        if (!s.at.count("looked")) {
            collapseCheck(world);
            mark("looked");
            return 0;
        }
        const int missed = s.perHour[0], added = s.perHour[1], shut = s.perHour[2], unheld = s.perHour[3], planFloors = s.perHour[4], low = s.perHour[5];
        const int cut = s.perHour[6];
        int standing = 0;
        for (ObjectId e : world.view<Prop, Owner>()) {
            if (world.get<Owner>(e)->faction == f && propInfo(world.get<Prop>(e)->kind).upperFloor && !world.has<Blueprint>(e)) ++standing;
        }
        // Each building's rooms: those inside its box
        const std::vector<Room> rooms = roomsOf(world, f);
        const std::vector<CatalogBuilding>& catalog = buildingCatalog();
        const std::vector<std::pair<int, int>> corners = catalogLayout(CATALOG_TEST_X, CATALOG_TEST_Z);
        int good = 0, roomsAll = 0, litAll = 0, named = 0;
        std::string wrong;
        for (size_t k = 0; k < catalog.size(); ++k) {
            const CatalogBuilding& b = catalog[k];
            // What NPC builders take it for (planPurposeOf, from what stands in it): its own purpose
            if (const int p = planPurposeOf(catalogPlan(b)); p == (int)b.purpose) {
                ++named;
            } else if (wrong.size() < 900) {
                wrong += " | " + b.name + " taken for a " + (p < 0 ? std::string("nothing") : std::string(purposeName((BuildingPurpose)p)));
            }
            const int x0 = corners[k].first, z0 = corners[k].second, x1 = x0 + b.w - 1, z1 = z0 + b.d - 1;
            std::vector<Room> mine;
            for (const Room& r : rooms) {
                if (r.x0 >= x0 && r.z0 >= z0 && r.x1 <= x1 && r.z1 <= z1) mine.push_back(r);
            }
            auto has = [&](RoomKind a, RoomKind b2) {
                for (const Room& r : mine)
                    if (r.kind == a || r.kind == b2) return true;
                return false;
            };
            bool promised = true;
            switch (b.purpose) {
            case BuildingPurpose::Cottage: promised = has(RoomKind::Bedroom, RoomKind::Bedroom); break;
            case BuildingPurpose::Barracks: promised = has(RoomKind::Barracks, RoomKind::Barracks); break;
            case BuildingPurpose::Kitchen: promised = has(RoomKind::Kitchen, RoomKind::Kitchen); break;
            case BuildingPurpose::Hall: promised = has(RoomKind::GreatHall, RoomKind::GreatHall); break;
            case BuildingPurpose::Store:
            case BuildingPurpose::Vault: promised = has(RoomKind::Storeroom, RoomKind::Storeroom); break;
            case BuildingPurpose::Workshop: promised = has(RoomKind::Forge, RoomKind::Workshop); break;
            case BuildingPurpose::Guardhouse: promised = has(RoomKind::Barracks, RoomKind::Bedroom); break;
            default: break;
            }
            int lit = 0;
            for (const Room& r : mine) lit += r.lit ? 1 : 0;
            roomsAll += (int)mine.size();
            litAll += lit;
            if (promised && !mine.empty() && lit == (int)mine.size()) {
                ++good;
            } else if (wrong.size() < 900) {
                wrong += " | " + b.name + ": " + roomSummary(mine) + (promised ? "" : ", not what it promises");
                for (const Room& r : mine) {   // where each unlit one is, in the building's own tiles
                    if (r.lit) continue;
                    std::snprintf(line, sizeof line, "; unlit on storey %d, tiles %d,%d to %d,%d", r.storey, r.x0 - x0, r.z0 - z0, r.x1 - x0, r.z1 - z0);
                    wrong += line;
                }
            }
        }
        std::snprintf(line, sizeof line,
                      "%d of %zu buildings have what their purpose promises, every room lit (%d rooms, %d lit); %d taken for their own purpose; %d "
                      "short of their storeys; %d pieces missed; floors %d of %d standing; plans: %d floor tiles unheld, %d doors added to reach rooms "
                      "(then %d more), %d tiles shut in",
                      good, catalog.size(), roomsAll, litAll, named, low, missed, standing, planFloors, unheld, cut, added, shut);
        s.note = line + wrong + s.why;
        return good == (int)catalog.size() && named == (int)catalog.size() && low == 0 && missed == 0 && standing == planFloors && unheld == 0 &&
                       cut == 0 && added == 0 && shut == 0
                   ? 1
                   : -1;
    }
    case ClimbDrop: {
        if (tests.units.size() < 4 || s.spots.size() < 4) {
            s.note = "set-up: " + std::to_string(tests.units.size()) + " units";
            return -1;
        }
        // At the start: A, B and D sent to the ground east of their houses, C's floor broken under it
        if (!s.at.count("sent")) {
            for (size_t k = 0; k < 4; ++k) {
                if (const Needs* n = world.get<Needs>(tests.units[k])) s.at["hp" + std::to_string(k)] = n->hp;
                if (k < 3) moveToFloor(world, terrain, tests.units[k], s.spots[k], 0);
            }
            const Vec2 c = s.spots[3];
            for (ObjectId e : world.view<Prop, Transform>()) {
                const Transform* tr = world.get<Transform>(e);
                if (propInfo(world.get<Prop>(e)->kind).upperFloor && tileOf(tr->x) == tileOf(c.x) && tileOf(tr->z) == tileOf(c.z)) {
                    breakBuilding(world, e, false);
                    break;
                }
            }
            mark("sent");
            return 0;
        }
        const char* names[4] = { "A", "B", "D", "C" };
        std::string how;
        int lost[4] = {}, storey[4] = {}, hurt[4] = {};
        float off[4] = {};
        for (size_t k = 0; k < 4; ++k) {
            const ObjectId u = tests.units[k];
            const Needs* n = world.get<Needs>(u);
            const Transform* tr = world.get<Transform>(u);
            if (!n || !tr) return -1;
            lost[k] = (int)s.at["hp" + std::to_string(k)] - n->hp;
            storey[k] = world.has<Climbing>(u) ? -1 : storeyOf(world, u);
            hurt[k] = fallDamage(world, u, 1);
            off[k] = std::hypot(tr->x - s.spots[k].x, tr->z - s.spots[k].z);
            // What it lost is taken when it is first down on the ground: health comes back over the game hours the case runs
            const std::string down = std::string("down") + names[k];
            if (storey[k] == 0 && !s.at.count(down)) s.at[down] = lost[k];
            if (s.at.count(down)) lost[k] = (int)s.at[down];
            const bool there = storey[k] == 0 && (k == 3 || off[k] < 1.5f);
            if (there) mark(names[k]);
            std::snprintf(line, sizeof line, "%s%s storey %d, %.1f from its spot, lost %d (a storey's fall %d), there at %.0f s", k ? "; " : "", names[k],
                          storey[k], off[k], lost[k], hurt[k], at(names[k]));
            how += line;
        }
        s.note = how;
        // A dropped (hurt) and walked on, D took the ladder (unhurt), C fell (hurt), B stayed up (unhurt)
        if (lost[1] != 0 || lost[2] != 0 || storey[1] == 0) return -1;
        if (at("A") < 0.0 || at("D") < 0.0 || at("C") < 0.0) return 0;
        if (t < std::max({ at("A"), at("D"), at("C") }) + 2.0) return 0;
        return lost[0] == hurt[0] && lost[3] == hurt[3] && storey[1] == 1 ? 1 : -1;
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
        // Where the Bombs are: put down (on a fuse or not), lying on the ground, in stores
        int down = 0, lying = 0, stored = 0;
        for (ObjectId e : world.view<Prop>()) down += propInfo(world.get<Prop>(e)->kind).bomb ? 1 : 0;
        for (ObjectId e : world.view<GroundItem>()) lying += world.get<GroundItem>(e)->item == bombItem() ? world.get<GroundItem>(e)->count : 0;
        for (ObjectId e : world.view<Storage>()) {
            const Storage* st = world.get<Storage>(e);
            stored += countInSlots(st->slots.data(), (int)st->slots.size(), bombItem());
        }
        int planted = 0;   // by the planters' own count (BombTally)
        for (const auto& [pu, n] : world.resource<BombTally>().byUnit) planted += n[0];
        std::snprintf(line, sizeof line, "first bomb at %.0f s, door broken at %.0f s; %d bombs used (%d planted), %d on the way; door health %.0f; bombs put down %d, on the ground %d, in stores %d; raid: %s",
                      at("first"), at("broken"), used, planted, planting, h ? h->value : 0.0, down, lying, stored, world.resource<RaidState>().last.c_str());
        s.note = line;
        if (at("broken") >= 0.0) return used == 4 ? 1 : -1;
        return used > 4 ? -1 : 0;
    }
    case RaidMaterials: {
        // What each raider has used (Bomb/Mega/Omega) when its door breaks, read before its next look sends it at a wall: Bombs on
        // wood (4: three tiles in front reach it, so two volleys), Mega Bombs on stone (4, one volley), Omega Bombs on iron and
        // Dragon Crystal (4 each: iron would take 5 Mega, more than one raider carries)
        const std::vector<int>& kinds = bombItems();
        if (kinds.size() != 3 || s.ids.size() != 4 || tests.units.size() != 4) return -1;
        static const int WANT[4][3] = { { 4, 0, 0 }, { 0, 4, 0 }, { 0, 0, 4 }, { 0, 0, 4 } };
        bool all = true, wrong = false;
        std::string got = "used when the door broke (Bomb/Mega/Omega):";
        for (int m = 0; m < 4; ++m) {
            const ObjectId u = tests.units[(size_t)m];
            const Inventory* inv = u != NO_OBJECT ? world.get<Inventory>(u) : nullptr;
            if (!inv) return -1;
            const std::string key = "door" + std::to_string(m);
            int used[3];
            for (int k = 0; k < 3; ++k) {
                used[k] = (k == 0 ? RAID_MODE_BOMBS : RAID_MODE_BIG_BOMBS) - countInSlots(inv->slots.data(), INVENTORY_SLOTS, kinds[(size_t)k]);
            }
            const bool standing = world.has<Prop>(s.ids[(size_t)m]);
            if (!standing && !s.at.count(key)) {
                mark(key);
                for (int k = 0; k < 3; ++k) s.at[key + "_" + std::to_string(k)] = used[k];
            }
            if (s.at.count(key)) {
                for (int k = 0; k < 3; ++k) used[k] = (int)s.at[key + "_" + std::to_string(k)];
            }
            const Health* h = world.get<Health>(s.ids[(size_t)m]);
            // Its health each second it changed, to tell bombs from other blows (a raider smashing it by hand)
            if (h) {
                const std::string hk = "hp" + std::to_string(m);
                if (!s.at.count(hk) || (int)s.at[hk] != (int)h->value) {
                    s.at[hk] = (double)(int)h->value;
                    s.trail[(size_t)m] += " " + std::to_string((int)t) + "s:" + std::to_string((int)h->value) + "/" + std::to_string((int)h->max);
                }
            }
            const std::string state = standing ? " (stands at " + std::to_string(h ? (int)h->value : 0) + ")" : " at " + std::to_string((int)at(key)) + " s";
            got += std::string(" ") + TIER_MATERIAL_NAMES[m] + " " + std::to_string(used[0]) + "/" + std::to_string(used[1]) + "/" +
                   std::to_string(used[2]) + state;
            all = all && !standing;
            for (int k = 0; k < 3; ++k) wrong = wrong || used[k] > WANT[m][k] || (!standing && used[k] != WANT[m][k]);
        }
        s.note = got + "; want wood 4/0/0, stone 0/4/0, iron 0/0/4, crystal 0/0/4; door health:";
        for (int m = 0; m < 4; ++m) s.note += std::string(" ") + TIER_MATERIAL_NAMES[m] + "[" + s.trail[(size_t)m] + " ]";
        s.note += "; raid: " + world.resource<RaidState>().last;
        if (wrong) return -1;
        return all ? 1 : 0;
    }
    case RaidTunnel:
    case RaidCity: {
        if (s.spots.empty() || !s.at.count("faction")) return -1;
        const int g = (int)s.at["faction"];
        const Vec2 home = s.spots[0];
        // Nobody sleeps or starves: every hour is raiding. Bombers home get their bombs back (raidLoad)
        const bool city = (CaseId)tests.current == RaidCity;
        for (ObjectId u : tests.units) {
            if (Needs* n = world.get<Needs>(u)) n->rested = n->maxRested, n->hunger = n->maxHunger, n->comfort = n->maxComfort;
            const RaidUnit* ru = world.get<RaidUnit>(u);
            const Transform* tr = world.get<Transform>(u);
            Inventory* inv = world.get<Inventory>(u);
            if (!ru || ru->carrier || !tr || !inv || std::hypot(tr->x - home.x, tr->z - home.z) >= RAID_HOME_REACH) continue;
            for (int b : bombItems()) {
                const int have = countInSlots(inv->slots.data(), INVENTORY_SLOTS, b), want = raidLoad(b, city);
                if (have >= want) continue;
                addToInventory(*inv, b, want - have);
                s.at["bombsGiven"] += want - have;
            }
        }
        const RaidState& rs = world.resource<RaidState>();
        const auto hit = rs.hauls.find(g);
        const int taken = hit != rs.hauls.end() ? hit->second.barrels : 0;
        const int items = hit != rs.hauls.end() ? hit->second.items : 0;
        const int day = (int)(t / (GAME_HOUR_LIVE * 24.0)) + 1;
        // Each day's end: the barrels taken so far
        const std::string dk = "day" + std::to_string(day - 1);
        if (day > 1 && !s.at.count(dk)) s.at[dk] = taken, s.at[dk + "i"] = items;
        int planted = 0;
        for (const auto& [u, n] : world.resource<BombTally>().byUnit) planted += n[0];
        int doors = 0, walls = 0, emptied = (int)world.view<RaidEmptied>().size();
        int wagonItems = 0, pulling = 0, goingHome = 0, wagonSteal = 0, wagonCarry = 0, wagonIdle = 0;
        for (ObjectId u : tests.units) {
            const RaidUnit* ru = world.get<RaidUnit>(u);
            if (!ru || ru->wagon == NO_OBJECT) continue;
            if (const Storage* ws = world.get<Storage>(ru->wagon)) wagonItems += storedCount(*ws);
            pulling += barrowOf(world, u) == ru->wagon ? 1 : 0;
            goingHome += world.has<RaidWagonHome>(u) ? 1 : 0;
            wagonSteal += world.has<RaidSteal>(u) ? 1 : 0;
            wagonCarry += world.has<RaidCarry>(u) ? 1 : 0;
            wagonIdle += !world.has<RaidSteal>(u) && !world.has<RaidCarry>(u) && !world.has<RaidWagonHome>(u) ? 1 : 0;
        }
        for (ObjectId e : world.view<Prop, Owner>()) {
            if (world.get<Owner>(e)->faction != g) continue;
            const PropInfo& info = propInfo(world.get<Prop>(e)->kind);
            doors += info.door ? 1 : 0;
            walls += info.wallRule ? 1 : 0;
        }
        // For the stats: the figures now, and each game hour a point of the share taken
        RaidTownRun& tw = raidRun.town;
        tw.on = true;
        // (barrels: the tunnel's raiders carry them off whole, the town's empty them where they stand, their ingots counted with the items)
        tw.barrels = taken + emptied, tw.barrelsAll = (int)s.at["barrels"], tw.items = items, tw.itemsAll = (int)s.at["stock"], tw.piles = (int)s.at["piles"];
        tw.doorsStanding = doors, tw.doorsAll = (int)s.at["doors"], tw.walls = walls, tw.planted = planted, tw.given = (int)s.at["bombsGiven"];
        tw.wagonLoads = rs.wagonLoads, tw.buildings = (int)s.at["buildings"], tw.pieces = (int)s.at["pieces"], tw.storeys = (int)s.at["storeys"];
        tw.bombers = tw.carriers = tw.toStore = tw.carrying = tw.wagonHome = tw.idle = 0;
        tw.downed = tw.downedByOwn = tw.dead = 0;
        for (ObjectId u : tests.units) {
            const RaidUnit* ru = world.get<RaidUnit>(u);
            if (!ru || !world.has<Entity>(u)) continue;
            if (world.has<Corpse>(u)) ++tw.dead;
            else if (const Unconscious* un = world.get<Unconscious>(u)) {
                ++tw.downed;
                tw.downedByOwn += un->koFaction == factionOf(world, u) ? 1 : 0;
            }
            if (!ru->carrier) {
                ++tw.bombers;
                continue;
            }
            ++tw.carriers;
            if (world.has<RaidWagonHome>(u)) ++tw.wagonHome;
            else if (world.has<RaidCarry>(u)) ++tw.carrying;
            else if (world.has<RaidSteal>(u)) ++tw.toStore;
            else ++tw.idle;
        }
        auto share = [](int n, int all) { return all > 0 ? 100.0f * (float)std::clamp(n, 0, all) / (float)all : 0.0f; };
        while ((int)tw.barrelsLine.size() <= (int)(t / GAME_HOUR_LIVE)) {
            tw.barrelsLine.push_back(share(tw.barrels, tw.barrelsAll));
            tw.itemsLine.push_back(share(items, tw.itemsAll));
            tw.doorsLine.push_back(share(tw.doorsAll - doors, tw.doorsAll));
        }
        std::string days;
        for (int d = 1; d < day && d <= RAID_TOWN_DAYS; ++d) days += " " + std::to_string((int)s.at["day" + std::to_string(d)]) + "/" + std::to_string((int)s.at["day" + std::to_string(d) + "i"]);
        std::snprintf(line, sizeof line, "day %d: %d of %d barrels and %d of %d items (%d stockpiles) taken (barrels/items by day:%s); %d pieces, %d storeys; %d Bombs planted, %d given at home; doors standing %d of %d, walls %d; set-up missed %d pieces",
                      day, taken, (int)s.at["barrels"], items, (int)s.at["stock"], (int)s.at["piles"], days.c_str(), (int)s.at["pieces"], (int)s.at["storeys"], planted, (int)s.at["bombsGiven"], doors, (int)s.at["doors"], walls, (int)s.at["missed"]);
        s.note = std::string(line) + "; barrels emptied " + std::to_string(emptied) + ", Wagon loads home " + std::to_string(rs.wagonLoads) + " (in Wagons now " + std::to_string(wagonItems) + " items; wagoners pulling " + std::to_string(pulling) + ", going home " + std::to_string(goingHome) + ", to a store " + std::to_string(wagonSteal) + ", carrying " + std::to_string(wagonCarry) + ", idle " + std::to_string(wagonIdle) + ")" + ", raiders " + std::to_string(tests.units.size()) + " (out cold " + std::to_string(tw.downed) + ", " + std::to_string(tw.downedByOwn) + " by their own side; dead " + std::to_string(tw.dead) + ")" + ", buildings " + std::to_string((int)s.at["buildings"]) + "; raid: " + rs.last;
        // Each game hour, a line in the log (Debug logging on) to follow a long watched run by: how far, and what the bands are doing
        if (const int hour = (int)(t / GAME_HOUR_LIVE); hour > (int)s.at["loggedHour"]) {
            s.at["loggedHour"] = hour;
            debuglog::line("test", "raid hour %d: %s; %s", hour, s.note.substr(0, 600).c_str(), rs.last.substr(0, 400).c_str());
        }
        if (day > RAID_TOWN_BROKEN_DAY && taken + items == 0) return -1;   // nothing in the first day: broken
        if (day > RAID_TOWN_DAYS || (taken + emptied >= (int)s.at["barrels"] && items >= (int)s.at["stock"])) return 1;
        return 0;
    }
    case RaidDefense:
    case RaidAttack: {
        // The day: the builders' from noon to midnight (they build, mend, reset traps, carry stores in), the raiders' from midnight to noon. The side
        // whose turn it is not is kept out cold in its pen, a square far from the base. Each morning, a line per set.
        const double hours = CASES[tests.current].hour + t / GAME_HOUR_LIVE;
        const double hourNow = std::fmod(hours, 24.0);
        const int day = (int)((hours - RAID_TO_HOUR) / 24.0) + 1;   // a day runs from noon to noon; its raid is its last 12 hours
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
            if (KeptBase* kb = world.get<KeptBase>(set.keeper)) {
                kb->building = !raidTime && !set.outOn;
                kb->upgrading = kb->building && hourNow >= RAID_TO_HOUR && hourNow < 22.0;   // rebuilding in stone: done 2 hours before the raiders'
            }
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
                // Wood and stone: into its stockpiles of the kind that have room, else into a new one put down the same way
                auto give = [&](int item, PropKind pileKind, int amount) {
                    int left = amount;
                    auto fill = [&](ObjectId pile) {
                        Storage* st = world.get<Storage>(pile);
                        if (!st) return;
                        for (ItemStack& slot : st->slots) {
                            if (left <= 0) break;
                            if (slot.count > 0 && slot.item != item) continue;
                            const int room = stackLimit(item) - (slot.count > 0 ? slot.count : 0);
                            const int n = std::min(room, left);
                            if (n <= 0) continue;
                            slot = ItemStack{ item, (slot.count > 0 ? slot.count : 0) + n };
                            left -= n;
                        }
                    };
                    for (ObjectId e : world.view<Prop, Owner, Storage>()) {
                        if (left <= 0) break;
                        if (world.get<Owner>(e)->faction != set.faction || world.get<Prop>(e)->kind != pileKind || world.has<Blueprint>(e)) continue;
                        fill(e);
                    }
                    while (left > 0) {
                        const ObjectId pile = putDownNear(pileKind);
                        if (pile == NO_OBJECT) break;
                        set.yardPiles.push_back(pile);
                        fill(pile);
                    }
                    return amount - left;
                };
                // The first morning: enough for the starter (its pieces' wood and a fifth more for what is lost on the way), at least the
                // day's wood; then the day's wood each morning
                int woodToday = RAID_DAILY_WOOD;
                if (set.woodGiven == 0) {
                    if (const KeptBase* kb0 = world.get<KeptBase>(set.keeper)) woodToday = std::max(woodToday, starterMaterial(kb0->design) * 6 / 5);
                    set.starterWood = woodToday - RAID_DAILY_WOOD;
                }
                set.woodGiven += give(wood, PropKind::WoodStockpile, woodToday);
                set.stoneGiven += give(stone, PropKind::StoneStockpile, RAID_DAILY_STONE);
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
            // The builders into their pen when the raiders' hours begin, back when they end
            if (raidTime && !set.penned) {
                set.penned = true;
                // Its Perimeter Gates shut for the night (an NPC faction leaves its gates open; the test shuts them as a player would)
                for (ObjectId g : world.view<Prop, Owner>()) {
                    const PropInfo& gi = propInfo(world.get<Prop>(g)->kind);
                    if (world.get<Owner>(g)->faction == set.faction && gi.perimeter && !gi.solid) setGateShut(world, g, true);
                }
                set.homeSpots.clear();
                for (size_t k = 0; k < set.units.size(); ++k) {
                    const ObjectId u = set.units[k];
                    if (!world.has<Entity>(u)) continue;
                    // Off any floor or work it was on: down on the ground of the pen
                    if (const Carried* cd = world.get<Carried>(u)) putDown(world, cd->by);
                    world.remove<Working>(u);
                    world.remove<Storey>(u);
                    world.remove<Upstairs>(u);
                    penAt(u, set.pen, k);
                    keepOut(u);
                    world.add(u, TrapHeld{ NO_OBJECT, (float)((RAID_TO_HOUR - RAID_FROM_HOUR) * GAME_HOUR_LIVE + 10.0) });
                }
            }
            // Penned builders stay penned, out cold, the whole night: one found out of the waiting zone is put back (and the first
            // time, what it was doing is noted)
            if (raidTime && set.penned) {
                const float px0 = set.pen.x - 2.0f, pz0 = set.pen.z - 2.0f;
                for (size_t k = 0; k < set.units.size(); ++k) {
                    const ObjectId u = set.units[k];
                    const Transform* tr = world.get<Transform>(u);
                    if (!tr || !world.has<Entity>(u)) continue;
                    const bool inPen = tr->x >= px0 && tr->z >= pz0 && tr->x <= px0 + 20.0f && tr->z <= pz0 + 14.0f;
                    if (inPen && outCold(world, u)) continue;
                    if (set.repens++ == 0) {
                        char why[220];
                        std::snprintf(why, sizeof why, "day %d hour %d: a builder (unit %u) got loose from its pen: at %.0f, %.0f, storey %d, %s%s%s; put back", day,
                                      (int)hourNow, (unsigned)u, tr->x, tr->z, storeyOf(world, u), outCold(world, u) ? "out cold" : "awake",
                                      world.has<Carried>(u) ? ", carried" : "", world.has<Working>(u) ? ", working" : "");
                        set.warnings.push_back(why);
                    }
                    if (const Carried* cd = world.get<Carried>(u)) putDown(world, cd->by);
                    world.remove<Working>(u);
                    world.remove<Storey>(u);
                    world.remove<Upstairs>(u);
                    penAt(u, set.pen, k);
                    keepOut(u);
                }
            }
            if (!raidTime && set.penned) {
                set.penned = false;
                for (ObjectId g : world.view<Prop, Owner>()) {
                    const PropInfo& gi = propInfo(world.get<Prop>(g)->kind);
                    if (world.get<Owner>(g)->faction == set.faction && gi.perimeter && !gi.solid) setGateShut(world, g, false);
                }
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
            // Its Altar: where it was put, still its own, in its own zone
            if (set.altarTrouble.empty() && set.altarProp != NO_OBJECT) {
                const Transform* at = world.get<Transform>(set.altarProp);
                const Owner* ow = world.get<Owner>(set.altarProp);
                char why[160] = "";
                if (!at || !world.has<Prop>(set.altarProp)) std::snprintf(why, sizeof why, "its Altar is gone (day %d)", day);
                else if (!ow || ow->faction != set.faction) std::snprintf(why, sizeof why, "its Altar is now faction %d's (day %d)", ow ? ow->faction : -1, day);
                else if (at->x < set.zoneX || at->z < set.zoneZ || at->x > set.zoneX + RAID_BUILD_ZONE || at->z > set.zoneZ + RAID_BUILD_ZONE)
                    std::snprintf(why, sizeof why, "its Altar stands at %.0f, %.0f, out of its zone (day %d)", at->x, at->z, day);
                if (why[0]) set.altarTrouble = why;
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
                char row[520];
                std::snprintf(row, sizeof row,
                              "d%d: LOST %d; barrels %d of %d given, stock %d (wood given %d, stone %d; stone laid %d, rebuilt in stone %d); built %d of %d pieces, carried in %d; raiders took home %d barrels, "
                              "%d stock, dropped %d; missing %d, laid %d, hardened %d, traps +%d shut %d; raiders up again %d",
                              day - 1, set.lostItems, barrels, set.barrelsGiven, stock, set.woodGiven, set.stoneGiven, kb ? kb->stoneLaid : 0, kb ? kb->upgraded : 0, kb ? kb->builtNow : 0, kb ? kb->keptPieces : 0, set.carriedIn,
                              h.barrels, h.items, h.dropped, kb ? kb->missingNow : -1, kb ? kb->relaid : 0, kb ? kb->hardened : 0, kb ? kb->trapsAdded : 0, shut,
                              set.respawns);
                if (raidDay(day - 1) || day == RAID_FIRST_DAY) {
                    set.log.push_back(std::string(row) + (kb ? "; storeys built/plan/missing/given up: " + kb->status : std::string()) + "; " +
                                      roomSummary(roomsOf(world, set.faction)));
                }
                if (barrels == 0 && set.lostOn == 0 && day > 1) set.lostOn = day - 1;
            }
        }
        // The graph's points, once a game hour from the start (an hour skipped by a long frame repeats the point)
        if (const int hourIn = (int)(t / GAME_HOUR_LIVE); hourIn > raidRun.sampledHour) {
            raidRun.sampledHour = hourIn;
            // By the end of day RAID_STEAL_BY_DAY's raid, some raider has taken something somewhere, or the raiders can't steal and the run
            // tests nothing: stopped as broken
            if (!raidRun.stealChecked && day > RAID_STEAL_BY_DAY && raidRun.stopped.empty()) {
                raidRun.stealChecked = true;
                int taken = 0;
                for (const RaidSetRun& s : raidRun.sets) {
                    const RaidState::Haul& h = rs.hauls[s.faction];
                    taken += h.items + h.barrels;
                }
                if (taken == 0) {
                    raidRun.stopped = "unbalanced or broken: by the end of day " + std::to_string(RAID_STEAL_BY_DAY) + " (" +
                                      std::to_string(RAID_STEAL_BY_DAY - RAID_FIRST_DAY + 1) + " raids) no raider has taken anything from any base";
                }
            }            if (raidTime && (int)hourNow == (int)RAID_FROM_HOUR + 4) raidRun.midRaid = rs.last;
            // Every unit of a set in its own zones, every Altar where it was put: otherwise the run tells nothing, and stops
            for (size_t i = 0; i < raidRun.sets.size() && raidRun.stopped.empty(); ++i) {
                const RaidSetRun& s = raidRun.sets[i];
                if (!s.altarTrouble.empty()) {
                    raidRun.stopped = s.strategy.name + " (" + factionName(s.faction) + "): " + s.altarTrouble;
                    break;
                }
                const Transform* at = world.get<Transform>(s.altarProp);
                if (at && !(at->x >= s.zoneX && at->z >= s.zoneZ && at->x <= s.zoneX + RAID_BUILD_ZONE && at->z <= s.zoneZ + RAID_BUILD_ZONE)) {
                    char why[160];
                    std::snprintf(why, sizeof why, "its Altar is at %.0f, %.0f, out of its building zone", at->x, at->z);
                    raidRun.stopped = s.strategy.name + " (" + factionName(s.faction) + "): " + why;
                    break;
                }
                // Out of turn, a side stays in its pen: builders in their waiting zone through the raiders' hours, raiders in their own
                // zone through the builders' (an hour's grace after each change, while they are moved)
                const float ox = (float)raidZoneX((int)i), oz = (float)raidZoneZ((int)i), B = (float)RAID_BUILD_ZONE;
                const bool settled = !(hourNow >= RAID_FROM_HOUR && hourNow < RAID_FROM_HOUR + 1.0) && !(hourNow >= RAID_TO_HOUR && hourNow < RAID_TO_HOUR + 1.0) &&
                                     raidDay(day) | raidDay(day - 1);
                for (int side = 0; side < 2 && settled && raidRun.stopped.empty(); ++side) {
                    for (ObjectId u : side == 0 ? s.units : s.raiders) {
                        const Transform* tr = world.get<Transform>(u);
                        if (!tr || !world.has<Entity>(u)) continue;
                        const bool builder = side == 0;
                        if (builder != raidTime) continue;   // only the side out of turn
                        const bool home = builder ? (tr->x >= ox + 20.0f && tr->z >= oz + B + 16.0f && tr->x <= ox + 44.0f && tr->z <= oz + B + 32.0f)
                                                  : (tr->x >= ox + B && tr->z >= oz + 8.0f && tr->x <= ox + B + (float)RAID_RAIDER_ZONE_W && tr->z <= oz + B - 8.0f);
                        if (home) continue;
                        char why[200];
                        std::snprintf(why, sizeof why, "a %s (unit %u) is out of its pen at %.0f, %.0f in the other side's hours (day %d, hour %d)",
                                      builder ? "builder" : "raider", (unsigned)u, tr->x, tr->z, day, (int)hourNow);
                        raidRun.stopped = s.strategy.name + " (" + factionName(s.faction) + "): " + why;
                        break;
                    }
                }
                // A builder lost: the base is short of hands, and its result is not like the others'
                for (ObjectId u : s.units) {
                    if (!raidRun.stopped.empty()) break;
                    if (world.has<Entity>(u) && !world.has<Corpse>(u)) continue;
                    raidRun.stopped = s.strategy.name + " (" + factionName(s.faction) + "): a builder (unit " +
                                      std::to_string(u) + ") died on day " + std::to_string(day);
                }
                for (int side = 0; side < 2 && raidRun.stopped.empty(); ++side) {
                    for (ObjectId u : side == 0 ? s.units : s.raiders) {
                        const Transform* tr = world.get<Transform>(u);
                        if (!tr || !world.has<Entity>(u) || inRaidZones((int)i, tr->x, tr->z)) continue;
                        char why[200];
                        std::snprintf(why, sizeof why, "a %s (unit %u) is at %.0f, %.0f, outside its set's zones (day %d, hour %d)", side == 0 ? "builder" : "raider",
                                      (unsigned)u, tr->x, tr->z, day, (int)hourNow);
                        raidRun.stopped = s.strategy.name + " (" + factionName(s.faction) + "): " + why;
                        break;
                    }
                }
            }
            const BrokenTally& tally = world.resource<BrokenTally>();
            for (RaidSetRun& set : raidRun.sets) {
                int barrels = 0;
                for (ObjectId e : world.view<Prop, Owner>()) {
                    if (world.get<Owner>(e)->faction == set.faction && world.get<Prop>(e)->kind == PropKind::Barrel) ++barrels;
                }
                const int stock = factionStock(world, set.faction, wood) + factionStock(world, set.faction, stone);
                const RaidState::Haul& h = rs.hauls[set.faction];
                const auto broke = tally.brokenOf.find(set.faction);
                const int broken = broke == tally.brokenOf.end() ? 0 : broke->second;
                const int spent = std::max(0, set.woodGiven + set.stoneGiven - stock - h.items);
                // Missed: of all a base still in would have been given by now (a barrel, the wood and the stone each morning), what it does
                // not have: taken, or never given because it went out. Built with is had. The tournament's score: the fewest first
                const int dayValue = RAID_BARREL_ITEMS + RAID_DAILY_WOOD + RAID_DAILY_STONE;
                set.missedNow = std::max(0, std::min(day, RAID_LAST_DAY + 1) * dayValue - (barrels * RAID_BARREL_ITEMS + set.woodGiven - set.starterWood + set.stoneGiven - h.items));
                const KeptBase* kb = world.get<KeptBase>(set.keeper);
                set.barrelsNow = barrels;
                set.lostNow = std::max(0, set.barrelsGiven - barrels) * RAID_BARREL_ITEMS + h.items;
                set.builtNow = kb ? kb->builtNow : 0;
                set.planPieces = kb ? kb->keptPieces : 0;
                set.takenNow = h.items + h.barrels * RAID_BARREL_ITEMS;
                set.brokenNow = broken;
                // Warnings. Building stalled a whole day with pieces missing and wood in stock
                if (set.outOn == 0 && kb) {
                    if (kb->builtNow == set.lastBuilt && kb->missingNow > 0 && stock >= 50 && !raidTime) ++set.stallHours;
                    else set.stallHours = 0;
                    set.lastBuilt = kb->builtNow;
                    if (set.stallHours >= 20 && !set.warnedStall) {
                        set.warnedStall = true;
                        set.warnings.push_back("day " + std::to_string(day) + ": building stalled 20 builder hours with " + std::to_string(kb->missingNow) +
                                               " pieces missing and " + std::to_string(stock) + " wood in stock");
                    }
                }
                // More wood spent than it was given (wood from somewhere else, or counted twice)
                if (set.woodGiven + set.stoneGiven - stock - h.items < -5 && !set.warnedWood) {
                    set.warnedWood = true;
                    set.warnings.push_back("day " + std::to_string(day) + ": wood does not add up: given " + std::to_string(set.woodGiven) + ", in stock " +
                                           std::to_string(stock) + ", taken " + std::to_string(h.items));
                }
                // Barrels in its building zone that are not its own (their owner lost: they would not count as its loot)
                if (!set.warnedOwner) {
                    int strays = 0;
                    for (ObjectId e : world.view<Prop, Transform>()) {
                        if (world.get<Prop>(e)->kind != PropKind::Barrel) continue;
                        const Transform* bt = world.get<Transform>(e);
                        if (bt->x < set.zoneX || bt->z < set.zoneZ || bt->x > set.zoneX + RAID_BUILD_ZONE || bt->z > set.zoneZ + RAID_BUILD_ZONE) continue;
                        const Owner* bo = world.get<Owner>(e);
                        if (!bo || bo->faction != set.faction) ++strays;
                    }
                    if (strays > 0) {
                        set.warnedOwner = true;
                        set.warnings.push_back("day " + std::to_string(day) + ": " + std::to_string(strays) + " barrels in its zone are not its own");
                    }
                }
                // A raid night the raiders did nothing (took nothing, broke nothing) while there was loot: stuck, or the base unbreakable
                if (raidTime && hourNow >= RAID_FROM_HOUR && hourNow < RAID_FROM_HOUR + 1.0) {
                    set.takenAtDusk = h.items + h.barrels * RAID_BARREL_ITEMS;
                    set.brokenAtDusk = broken;
                }
                if (!raidTime && hourNow >= RAID_TO_HOUR && hourNow < RAID_TO_HOUR + 1.0 && raidDay(day - 1) && set.outOn == 0 && barrels > 0 &&
                    h.items + h.barrels * RAID_BARREL_ITEMS == set.takenAtDusk && broken == set.brokenAtDusk) {
                    ++set.idleRaids;
                }
                while ((int)set.keptLine.size() <= hourIn) {
                    set.keptLine.push_back((float)(stock + barrels * RAID_BARREL_ITEMS + spent));
                    set.takenLine.push_back((float)(h.items + h.barrels * RAID_BARREL_ITEMS + broken));
                }
            }
        }
        // Each morning, the standing so far to control/raid-progress.txt: a run closed early still leaves what it found
        if (control.on && day > raidRun.progressDay && !raidTime && t > 1.0) {
            raidRun.progressDay = day;
            std::vector<const RaidSetRun*> order;
            for (const RaidSetRun& s : raidRun.sets) order.push_back(&s);
            std::stable_sort(order.begin(), order.end(), [](const RaidSetRun* a, const RaidSetRun* b) {
                if ((a->outOn == 0) != (b->outOn == 0)) return a->outOn == 0;
                if (a->outOn != b->outOn) return a->outOn > b->outOn;
                return a->lostNow < b->lostNow;
            });
            std::ofstream out(control.dir + "/raid-progress.txt", std::ios::trunc);
            if (!raidRun.stopped.empty()) out << "STOPPED: " << raidRun.stopped << "\n";
            out << CASES[tests.current].name << ": morning of day " << day << ", " << (int)((SDL_GetTicks() - tests.realStart) / 1000) << " real s\n";
            int rank = 0;
            for (const RaidSetRun* s : order) {
                const bool defend = (CaseId)tests.current == RaidDefense;
                char row[240];
                std::snprintf(row, sizeof row, "%2d. %-14s barrels %2d of %2d, lost %5d, built %4d of %4d, raiders took %5d + broke %4d pieces, %s\n", ++rank,
                              (defend ? s->strategy.name : std::string(attackStrategies()[s->attack].name)).c_str(), s->barrelsNow, s->barrelsGiven, s->lostNow,
                              s->builtNow, s->planPieces, s->takenNow, s->brokenNow, s->outOn ? ("OUT day " + std::to_string(s->outOn)).c_str() : "in");
                out << row;
                if (!s->altarTrouble.empty()) out << "    Altar trouble: " << s->altarTrouble << "\n";
                for (const std::string& wr : s->warnings) out << "    WARNING " << wr << "\n";
                if (s->idleRaids > 0) out << "    raids with nothing done: " << s->idleRaids << "\n";
            }
            if (!raidRun.midRaid.empty()) {
                out << "The bands 4 hours into the last raid:\n";
                std::string line;
                std::istringstream parts(raidRun.midRaid);
                while (std::getline(parts, line, ';')) {
                    if (line.find_first_not_of(' ') != std::string::npos) out << "  " << line.substr(line.find_first_not_of(' ')) << "\n";
                }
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
                    ((CaseId)tests.current == RaidDefense ? r->strategy.name : std::string(attackStrategies()[r->attack].name)) + " (" +
                    factionName(r->faction) + "): lost " + std::to_string(r->lostItems) +
                    (r->outOn ? ", OUT on day " + std::to_string(r->outOn) : std::string(", still in")) + "\n";
        }
        for (const RaidSetRun& set : raidRun.sets) {
            const DefenseStrategy& ds = set.strategy;
            char head[300];
            std::snprintf(head, sizeof head, "  %-12s vs %-12s  %d floors, %d tiles (%.0f%% of the claim), %d bombs to the core, foundation check %d, %d pieces short; %s\n",
                          ds.name.c_str(), attackStrategies()[set.attack].name, set.floors, set.footprint,
                          100.0 * set.footprint / (3.14159265 * CLAIM_RADIUS * CLAIM_RADIUS), set.bombsToCore, set.claimFit, set.piecesShort,
                          set.lostOn ? ("no barrels left on day " + std::to_string(set.lostOn)).c_str() : "barrels held");
            note += head;
            if (set.idleRaids > 0) note += "      raids where the raiders took and broke nothing (loot there): " + std::to_string(set.idleRaids) + "\n";
            for (const std::string& wr : set.warnings) note += "      WARNING " + wr + "\n";
            note += "      Altar: " + (set.altarTrouble.empty() ? std::string("in its zone, its own, all run") : "TROUBLE: " + set.altarTrouble) + "\n";
            for (const std::string& r : set.log) note += "      " + r + "\n";
        }
        note += "raid: " + rs.last;
        if (!raidRun.stopped.empty()) note = "STOPPED, the run is no use: " + raidRun.stopped + "\n" + note;
        // The run done: the tournament's next generation (raid.defense)
        if (raidRun.stopped.empty() && day > RAID_LAST_DAY && (CaseId)tests.current == RaidDefense && !raidRun.poolSaved) {
            raidRun.poolSaved = true;
            raidRun.poolNote = finishRaidGeneration(control.dir);
        }
        note += raidRun.poolNote;
        s.note = note;
        if (!raidRun.stopped.empty()) return -1;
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
    case BuildNeeds:
    case BuildCustom: {
        // The first building the faction lays: what it is taken for (planPurposeOf), and for build.custom whether it designed it
        // ("Custom ...") and laid it in the strip
        for (ObjectId e : world.view<PlanSite, Prop, Owner>()) {
            if (world.get<Owner>(e)->faction != f) continue;
            const PlanSite* site = world.get<PlanSite>(e);
            const BuildPlan* plan = npcPlanNamed(site->plan);
            const int purpose = plan ? planPurposeOf(*plan) : -1;
            const BuildPlan turned = plan ? planTurned(*plan, site->turns) : BuildPlan{};
            const bool designed = site->plan.rfind("Custom ", 0) == 0;
            // A save keeps only the name: the plan made again from it must be the one laid
            BuildPlan again;
            const bool remade = designed && plan && customPlanFromName(site->plan, again) && again.w == plan->w && again.d == plan->d &&
                                again.floors == plan->floors && again.pieces.size() == plan->pieces.size();
            const int cx = (int)TEST_X, cz = (int)TEST_Z;
            const bool inStrip = site->x >= cx + 6 && site->x + turned.w <= cx + 24 && site->z >= cz - 2 && site->z + turned.d <= cz + 3;
            std::snprintf(line, sizeof line, "at %.0f s it laid %s (%dx%d, %d storeys, at %d,%d%s), taken for a %s%s; now %s", t, site->plan.c_str(),
                          turned.w, turned.d, turned.floors, site->x - cx, site->z - cz, inStrip ? ", in the strip" : "",
                          purpose < 0 ? "nothing" : purposeName((BuildingPurpose)purpose), remade ? ", made the same again from its name" : "",
                          npcBuildingNeeds(world, f).c_str());
            s.note = line;
            const bool ok = purpose == (int)BuildingPurpose::Barracks && (tests.current != BuildCustom || (designed && inStrip && remade));
            return ok ? 1 : -1;
        }
        s.note = "nothing laid yet; " + npcBuildingNeeds(world, f);
        return 0;
    }
    case BuildRepair: {
        if (s.spots.size() < 2) {
            s.note = "set-up: no outside door found to break";
            return -1;
        }
        // The door's tile: a door there again, of what material, built or not; and a Trap on the tile inside it
        const Vec2 d = s.spots[0], in = s.spots[1];
        ObjectId door = NO_OBJECT, trap = NO_OBJECT;
        for (ObjectId e : world.view<Prop, Transform>()) {
            const Transform* tr = world.get<Transform>(e);
            if (storeyOf(world, e) != 0) continue;
            const PropKind kind = world.get<Prop>(e)->kind;
            if (propInfo(kind).door && tileOf(tr->x) == tileOf(d.x) && tileOf(tr->z) == tileOf(d.z)) door = e;
            if (kind == trapKind() && tileOf(tr->x) == tileOf(in.x) && tileOf(tr->z) == tileOf(in.z)) trap = e;
        }
        const BuildMaterial m = door != NO_OBJECT ? materialOf(world, door) : BuildMaterial::Wood;
        if (door != NO_OBJECT) mark("door");
        if (door != NO_OBJECT && !world.has<Blueprint>(door)) mark("built");
        if (trap != NO_OBJECT) mark("trap");
        const auto& laid = world.resource<NpcRepairs>().laid;
        std::snprintf(line, sizeof line, "door laid again at %.0f s (%s), built at %.0f s; trap inside at %.0f s (%s); %d pieces laid by repairs", at("door"),
                      door == NO_OBJECT ? "none" : m == BuildMaterial::Stone ? "stone" : m == BuildMaterial::Iron ? "metal" : "wood", at("built"), at("trap"),
                      trap == NO_OBJECT ? "none" : world.has<Blueprint>(trap) ? "laid" : "built", laid.count(f) ? laid.at(f) : 0);
        s.note = line;
        if (door != NO_OBJECT && m != BuildMaterial::Stone) return -1;
        return door != NO_OBJECT && trap != NO_OBJECT && !world.has<Blueprint>(door) ? 1 : 0;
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

namespace {
// Every case, whoever put its bombs down (a unit of yours, NPC raiders, the case itself): never two on one tile and floor, the rule
// a player plants by. "" when none are, else where
std::string bombsStacked(World& w) {
    std::map<std::tuple<int, int, int>, int> on;
    std::vector<ObjectId> bombs = w.view<Fuse>();
    for (ObjectId e : w.view<BombLaid>()) bombs.push_back(e);
    for (ObjectId e : bombs) {
        const Transform* tr = w.get<Transform>(e);
        if (!tr || !w.has<Prop>(e)) continue;
        const int tx = tileOf(tr->x), tz = tileOf(tr->z), storey = storeyOf(w, e);
        if (++on[std::make_tuple(tx, tz, storey)] == 2) {
            return "two bombs on one tile (" + std::to_string(tx) + ", " + std::to_string(tz) + ", floor " + std::to_string(storey) + ")";
        }
    }
    return "";
}
}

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
        else if ((tests.current == BombPlant || tests.current == BombSeveral || tests.current == BombDoorFour || tests.current == BombWallEight ||
                  tests.current == BombArea) && !tests.units.empty()) focus = tests.units[0];
        if (focus != NO_OBJECT) {
            followUnit = focus;
            tests.state.at["focused"] = debugRoom.liveSeconds;
        }
    }
    int v = testCheck();
    const double realMs = (double)(SDL_GetTicks() - tests.realStart);
    // The pace, for the time to go: the two clocks about once a real second
    if (testPace.empty() || SDL_GetTicks() - testPace.back().first >= 1000) {
        testPace.emplace_back(SDL_GetTicks(), debugRoom.liveSeconds);
        if (testPace.size() > TEST_PACE_KEPT) testPace.erase(testPace.begin());
    }
    std::string why;
    if (const std::string two = bombsStacked(world); !two.empty()) {
        v = -1;
        why = "; " + two;
    }
    if (v == 0 && debugRoom.liveSeconds >= CASES[tests.current].cap) {
        v = -1;
        why = "; ran out of time (cap " + std::to_string((int)CASES[tests.current].cap) + " s)";
    }
    const double realMost = testRealMostMs();
    if (v == 0 && realMs >= realMost) {
        v = -1;
        why = "; over " + std::to_string((int)(realMost / 1000.0)) + " real s";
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
    testPace.clear();
    sanity = SanityWatch{};
    const int scene = debugTestsScene();
    if (debugRoom.active) buildDebugScene(scene, 0);
    else openDebugRoom(scene, 0);
    debugRoom.autoSpeed = false;
    tests.plain = tests.current == RaidDefense || tests.current == RaidAttack || tests.current == RaidTunnel || tests.current == RaidCity;
    debugRoom.speed = tests.plain ? RAID_SPEED : TEST_SPEED;
    if (RAID_CITY_WATCH && tests.current == RaidCity) debugRoom.speed = 4;
    debugRoom.started = true;
    debugRoom.running = true;
    debugRoom.runUntil = -1.0;
    // The camera follows one of the case's units from the start (a random one; U picks another), so there is something to watch
    std::vector<ObjectId> alive;
    for (ObjectId u : tests.units)
        if (world.has<Entity>(u) && world.has<Transform>(u)) alive.push_back(u);
    if (!alive.empty()) followUnit = alive[(size_t)(SDL_GetTicksNS() / 1000) % alive.size()];
}

// Each frame: once a case has stopped, the next one is set out
void App::testFrame() {
    if (tests.running && tests.caseDone) startNextTest();
}

std::string App::testCommand(const std::string& which, double realMostSeconds) {
    if (which.empty() || which == "list") {
        std::string out = "test cases (test <name>, test <area>, test all; test <name> <seconds>: each stops once it has run that many real seconds):\n";
        for (const Case& c : CASES) out += std::string("  ") + c.name + "  " + c.what + "\n";
        return out;
    }
    tests.realMostMs = realMostSeconds * 1000.0;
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

// When a test is over, in live seconds, if nothing stops it sooner: raid.tunnel and raid.city after day RAID_TOWN_DAYS, the sets' runs
// after their last raid day, any other case at its cap
static double testEndSeconds(int c) {
    if (c == RaidTunnel || c == RaidCity) return RAID_TOWN_DAYS * 24.0 * GAME_HOUR_LIVE;
    if (c == RaidDefense || c == RaidAttack) return ((double)RAID_LAST_DAY * 24.0 + RAID_TO_HOUR - CASES[c].hour) * GAME_HOUR_LIVE;
    return CASES[c].cap;
}

// The days a test's heading counts to: the town's, the sets' last raid day, else as many as its end takes
static int testLastDay(int c) {
    if (c == RaidTunnel || c == RaidCity) return RAID_TOWN_DAYS;
    if (c == RaidDefense || c == RaidAttack) return RAID_LAST_DAY;
    return std::max(1, (int)std::ceil(testEndSeconds(c) / (GAME_HOUR_LIVE * 24.0) - 1e-9));
}

// Live seconds a real second: over the samples kept (about the last TEST_PACE_KEPT real seconds), else since the case was set out
static double testPaceNow(double live, Uint64 realStart) {
    if (testPace.size() >= 2 && testPace.back().first > testPace.front().first) {
        return (testPace.back().second - testPace.front().second) * 1000.0 / (double)(testPace.back().first - testPace.front().first);
    }
    const double realS = (double)(SDL_GetTicks() - realStart) / 1000.0;
    return realS > 0.0 ? live / realS : 0.0;
}

// A stretch of real time as the stats show it: 45 s, 3 min 05 s, 2 h 10 min
static std::string realTimeText(double seconds) {
    const long s = std::max(0L, std::lround(seconds));
    char two[8];
    if (s < 60) return langf("UILABEL_DEBUG_TIME_S", { std::to_string(s) });
    if (s < 3600) {
        std::snprintf(two, sizeof two, "%02ld", s % 60);
        return langf("UILABEL_DEBUG_TIME_MIN_S", { std::to_string(s / 60), std::string(two) });
    }
    std::snprintf(two, sizeof two, "%02ld", s / 60 % 60);
    return langf("UILABEL_DEBUG_TIME_H_MIN", { std::to_string(s / 3600), std::string(two) });
}

// The real time the current test may take: what `test <name> <seconds>` gave; raid.city drawn, hours (it is there to be watched at x4);
// the other raid tests, and raid.city stats only, RAID_REAL_MOST_MS; any other case 3 minutes
double App::testRealMostMs() const {
    if (tests.realMostMs > 0.0) return tests.realMostMs;
    if (RAID_CITY_WATCH && tests.current == RaidCity && !tests.statsOnly) return 4.0 * 3600000.0;
    return tests.plain ? RAID_REAL_MOST_MS : TEST_REAL_MOST_MS;
}

// Real seconds the test still has: to its end at the pace of the last few real seconds, or to its real-time limit if that comes first
double App::testToGoSeconds() {
    const double realS = (double)(SDL_GetTicks() - tests.realStart) / 1000.0;
    const double toLimit = std::max(0.0, testRealMostMs() / 1000.0 - realS);
    const double pace = testPaceNow(debugRoom.liveSeconds, tests.realStart);
    if (pace <= 0.0) return toLimit;
    return std::min(toLimit, std::max(0.0, testEndSeconds(tests.current) - debugRoom.liveSeconds) / pace);
}

std::string App::testProgress() {
    if (!tests.running) return "no test running";
    const double realS = (double)(SDL_GetTicks() - tests.realStart) / 1000.0;
    char line[360];
    std::snprintf(line, sizeof line, "%s: %.1f of %.0f game h, %.0f real s, %.1f game h a real minute; about %.0f real s to go (it stops at %.0f real s at most): ",
                  CASES[tests.current].name, debugRoom.liveSeconds / GAME_HOUR_LIVE, testEndSeconds(tests.current) / GAME_HOUR_LIVE, realS,
                  testPaceNow(debugRoom.liveSeconds, tests.realStart) * 60.0 / GAME_HOUR_LIVE, testToGoSeconds(), testRealMostMs() / 1000.0);
    return line + tests.state.note;
}

float App::raidProgressHeight(bool statsLine) { return ((statsLine ? 4.2f : 2.8f) + 0.5f) * renderer.uiTextHeight("Ag"); }

// The heading of a raid test's stats: the case, its day of its days, its real time and pace; about how long it has to go and the most it
// may take; with statsLine, what stats only does; then a bar of how far through its days it is, a mark at each day. The y under it
float App::drawRaidProgress(float x, float y, float w, bool statsLine) {
    const float th = renderer.uiTextHeight("Ag");
    const RGBA grey{ 0.7f, 0.7f, 0.7f, 1.0f };
    const double dayS = GAME_HOUR_LIVE * 24.0, end = testEndSeconds(tests.current);
    const double realS = (double)(SDL_GetTicks() - tests.realStart) / 1000.0;
    const int lastDay = testLastDay(tests.current), day = std::min(lastDay, (int)(debugRoom.liveSeconds / dayS) + 1);
    char speed[32];
    std::snprintf(speed, sizeof speed, "%.1f", testPaceNow(debugRoom.liveSeconds, tests.realStart) * 60.0 / dayS);
    renderer.drawUiText(langf("UILABEL_DEBUG_RAID_PROGRESS", { std::string(CASES[tests.current].name), std::to_string(day), std::to_string(lastDay),
                                                               std::to_string((int)realS), std::string(speed) }), x, y, theme::TEXT);
    renderer.drawUiText(langf("UILABEL_DEBUG_RAID_TO_GO", { realTimeText(testToGoSeconds()), realTimeText(testRealMostMs() / 1000.0) }), x, y + 1.4f * th, grey);
    if (statsLine) renderer.drawUiText(lang("UILABEL_DEBUG_RAID_STATS_ONLY"), x, y + 2.8f * th, grey);
    const float by = y + (statsLine ? 4.2f : 2.8f) * th, bh = 0.5f * th;
    renderer.drawRect(Rect{ x, by, w, bh }, RGBA{ 1.0f, 1.0f, 1.0f, 0.1f });
    renderer.drawRect(Rect{ x, by, w * (float)std::clamp(debugRoom.liveSeconds / end, 0.0, 1.0), bh }, RGBA{ 0.45f, 0.72f, 0.38f, 1.0f });
    for (int d = 1; d * dayS < end; ++d) {
        const float lx = x + w * (float)(d * dayS / end);
        renderer.drawLine2D(lx, by, lx, by + bh, 1.0f, RGBA{ 0.0f, 0.0f, 0.0f, 0.7f });
    }
    return by + bh;
}

// raid.tunnel and raid.city: a line each for the share of barrels and of items taken and of doors broken, a point each game hour over the
// run's days, each named down the right with its figures now
void App::drawRaidTown(float x, float y, float w, float h) {
    const RaidTownRun& tw = raidRun.town;
    const float pad = 6.0f;
    const RGBA grey{ 0.7f, 0.7f, 0.7f, 1.0f };
    renderer.drawRect(Rect{ x, y, w, h }, RGBA{ 0.0f, 0.0f, 0.0f, 0.85f });
    const std::string title = lang("UILABEL_DEBUG_RAID_TOWN_GRAPH");
    const float th = renderer.uiTextHeight(title);
    renderer.drawUiText(title, x + pad, y + pad, theme::TEXT);
    struct Series {
        const std::vector<float>* line;
        RGBA c;
        std::string name;
    };
    const Series series[] = {
        { &tw.barrelsLine, RGBA{ 0.96f, 0.76f, 0.3f, 1.0f }, langf("UILABEL_DEBUG_RAID_TOWN_BARRELS", { std::to_string(tw.barrels), std::to_string(tw.barrelsAll) }) },
        { &tw.itemsLine, RGBA{ 0.42f, 0.76f, 0.96f, 1.0f },
          langf("UILABEL_DEBUG_RAID_TOWN_ITEMS", { std::to_string(tw.items), std::to_string(tw.itemsAll), std::to_string(tw.piles) }) },
        { &tw.doorsLine, RGBA{ 0.95f, 0.42f, 0.36f, 1.0f },
          langf("UILABEL_DEBUG_RAID_TOWN_DOORS", { std::to_string(std::max(0, tw.doorsAll - tw.doorsStanding)), std::to_string(tw.doorsAll), std::to_string(tw.walls) }) },
    };
    float legendW = 0.0f;
    for (const Series& s : series) legendW = std::max(legendW, renderer.uiTextWidth(s.name));
    const float axisW = renderer.uiTextWidth("100%") + 6.0f;
    const float gx = x + pad + axisW, gy = y + 2.0f * pad + th, gw = std::max(40.0f, w - 4.0f * pad - axisW - legendW), gh = h - 3.0f * pad - 2.0f * th;
    const float hoursAll = (float)(RAID_TOWN_DAYS * 24);
    renderer.drawRect(Rect{ gx, gy, gw, gh }, RGBA{ 1.0f, 1.0f, 1.0f, 0.06f });
    for (int pc = 0; pc <= 100; pc += 25) {   // a line each quarter; none, half and all named
        const float ly = gy + gh * (1.0f - (float)pc / 100.0f);
        renderer.drawLine2D(gx, ly, gx + gw, ly, 1.0f, RGBA{ 1.0f, 1.0f, 1.0f, pc % 50 == 0 ? 0.15f : 0.07f });
        if (pc % 50 != 0) continue;
        const std::string label = std::to_string(pc) + "%";
        renderer.drawUiText(label, gx - 4.0f - renderer.uiTextWidth(label), ly - 0.5f * th, grey);
    }
    // Each day named under its middle (every other day when they don't fit), a line at its end
    const float dayW = gw / (float)RAID_TOWN_DAYS;
    const int every = dayW >= renderer.uiTextWidth(langf("UILABEL_DEBUG_RAID_DAY", { std::to_string(RAID_TOWN_DAYS) })) + 10.0f ? 1 : 2;
    for (int d = 1; d <= RAID_TOWN_DAYS; ++d) {
        const float x0 = gx + dayW * (float)(d - 1), x1 = x0 + dayW;
        if (d < RAID_TOWN_DAYS) renderer.drawLine2D(x1, gy, x1, gy + gh, 1.0f, RGBA{ 1.0f, 1.0f, 1.0f, 0.12f });
        if ((d - 1) % every != 0) continue;
        const std::string label = langf("UILABEL_DEBUG_RAID_DAY", { std::to_string(d) });
        renderer.drawUiText(label, 0.5f * (x0 + x1) - 0.5f * renderer.uiTextWidth(label), gy + gh + 2.0f, grey);
    }
    // The lines, each a little off the next so equal ones (none of each at the start) show as a band of both colors
    float ly = gy;
    for (size_t si = 0; si < std::size(series); ++si) {
        const Series& s = series[si];
        const std::vector<float>& line = *s.line;
        const float off = 2.0f * ((float)si - 1.0f);
        for (size_t k = 1; k < line.size(); ++k) {
            const float xa = gx + gw * (float)(k - 1) / hoursAll, xb = gx + gw * (float)k / hoursAll;
            renderer.drawLine2D(xa, gy + gh * (1.0f - line[k - 1] / 100.0f) + off, xb, gy + gh * (1.0f - line[k] / 100.0f) + off, 2.0f, s.c);
        }
        renderer.drawUiText(s.name, gx + gw + 2.0f * pad, ly, s.c);
        ly += 1.3f * th;
    }
}

// raid.tunnel and raid.city: their figures now, a row each, and when the run ends
void App::drawRaidTownFigures(float x, float y, float w) {
    const RaidTownRun& tw = raidRun.town;
    const float pad = 6.0f, rowH = 1.35f * renderer.uiTextHeight("Ag");
    auto n = [](int v) { return std::to_string(v); };
    const std::string rows[] = {
        langf("UILABEL_DEBUG_RAID_TOWN_BARRELS", { n(tw.barrels), n(tw.barrelsAll) }),
        langf("UILABEL_DEBUG_RAID_TOWN_ITEMS", { n(tw.items), n(tw.itemsAll), n(tw.piles) }),
        langf("UILABEL_DEBUG_RAID_TOWN_DOORS", { n(std::max(0, tw.doorsAll - tw.doorsStanding)), n(tw.doorsAll), n(tw.walls) }),
        langf("UILABEL_DEBUG_RAID_TOWN_BOMBS", { n(tw.planted), n(tw.given) }),
        langf("UILABEL_DEBUG_RAID_TOWN_RAIDERS", { n(tw.bombers), n(tw.carriers), n(tw.downed), n(tw.downedByOwn), n(tw.dead) }),
        langf("UILABEL_DEBUG_RAID_TOWN_CARRIERS", { n(tw.toStore), n(tw.carrying), n(tw.wagonHome), n(tw.idle) }),
        langf("UILABEL_DEBUG_RAID_TOWN_WAGONS", { n(tw.wagonLoads) }),
        langf("UILABEL_DEBUG_RAID_TOWN_TARGET", { n(tw.buildings), n(tw.pieces), n(tw.storeys) }),
        langf("UILABEL_DEBUG_RAID_TOWN_ENDS", { n(RAID_TOWN_DAYS), n(RAID_TOWN_BROKEN_DAY) }),
    };
    static_assert(sizeof rows / sizeof rows[0] == RAID_TOWN_FIGURE_ROWS, "a row each");
    renderer.drawRect(Rect{ x, y, w, rowH * (float)RAID_TOWN_FIGURE_ROWS + 2.0f * pad }, RGBA{ 0.0f, 0.0f, 0.0f, 0.85f });
    for (int r = 0; r < RAID_TOWN_FIGURE_ROWS; ++r) {
        const bool last = r == RAID_TOWN_FIGURE_ROWS - 1;
        renderer.drawUiText(rows[r], x + pad, y + pad + rowH * (float)r, last ? RGBA{ 0.7f, 0.7f, 0.7f, 1.0f } : theme::TEXT);
    }
}

// The raid graph: two panels side by side in the box given, each set's line in its faction's color, a point each game hour, the
// strategies named down the right. The left one, the defenders' items kept; the right one, the raiders' take
void App::drawRaidPanels(float x, float y, float w, float h) {
    const bool defending = (CaseId)tests.current == RaidDefense;
    const float pad = 6.0f, gap = 8.0f, panelW = 0.5f * (w - gap);
    const float hoursAll = (float)(RAID_LAST_DAY * 24);
    auto panel = [&](float x0, const char* titleKey, bool kept) {
        renderer.drawRect(Rect{ x0, y, panelW, h }, RGBA{ 0.0f, 0.0f, 0.0f, 0.85f });
        const std::string title = lang(titleKey);
        const float th = renderer.uiTextHeight(title);
        renderer.drawUiText(title, x0 + pad, y + pad, theme::TEXT);
        float legendW = 0.0f;
        for (const RaidSetRun& s : raidRun.sets) {
            const std::string name = defending ? s.strategy.name : std::string(attackStrategies()[s.attack].name);
            legendW = std::max(legendW, renderer.uiTextWidth(name));
        }
        const float gx = x0 + pad, gy = y + 2.0f * pad + th, gw = panelW - 3.0f * pad - legendW, gh = h - 3.0f * pad - 2.0f * th;
        float most = 1.0f;
        for (const RaidSetRun& s : raidRun.sets) {
            for (float v : kept ? s.keptLine : s.takenLine) most = std::max(most, v);
        }
        renderer.drawRect(Rect{ gx, gy, gw, gh }, RGBA{ 1.0f, 1.0f, 1.0f, 0.06f });
        for (int d = 5; d <= RAID_LAST_DAY; d += 5) {
            const float lx = gx + gw * (float)(d * 24) / hoursAll;
            renderer.drawLine2D(lx, gy, lx, gy + gh, 1.0f, RGBA{ 1.0f, 1.0f, 1.0f, 0.15f });
            const std::string label = langf("UILABEL_DEBUG_RAID_DAY", { std::to_string(d) });
            renderer.drawUiText(label, lx - 0.5f * renderer.uiTextWidth(label), gy + gh + 2.0f, RGBA{ 0.7f, 0.7f, 0.7f, 1.0f });
        }
        renderer.drawUiText(std::to_string((int)most), gx + 2.0f, gy + 2.0f, RGBA{ 0.7f, 0.7f, 0.7f, 1.0f });
        float ly = gy;
        // Sets with the same numbers (every set is given the same, and a base the raiders never get into keeps it all) would draw one
        // line over another, leaving the last one's color: each line is moved a little off the next, so equal lines show as a band of
        // every set's color
        const float fan = std::min(2.0f, 0.12f * gh / (float)std::max<size_t>(1, raidRun.sets.size()));
        for (size_t si = 0; si < raidRun.sets.size(); ++si) {
            const RaidSetRun& s = raidRun.sets[si];
            const FactionColor fc = factionColor(s.faction);
            const RGBA c{ fc.r, fc.g, fc.b, 1.0f };
            const std::vector<float>& line = kept ? s.keptLine : s.takenLine;
            const float off = fan * ((float)si - 0.5f * (float)(raidRun.sets.size() - 1));
            for (size_t k = 1; k < line.size(); ++k) {
                const float xa = gx + gw * (float)(k - 1) / hoursAll, xb = gx + gw * (float)k / hoursAll;
                renderer.drawLine2D(xa, gy + gh * (1.0f - line[k - 1] / most) + off, xb, gy + gh * (1.0f - line[k] / most) + off, std::max(1.0f, fan), c);
            }
            // The legend: only while every name has a line of its own (32 don't fit; the table names them)
            if (th * (float)raidRun.sets.size() <= gh + th) {
                const std::string name = defending ? s.strategy.name : std::string(attackStrategies()[s.attack].name);
                renderer.drawUiText(name, gx + gw + pad, ly, c);
                ly += th;
            }
        }
    };
    panel(x, "UILABEL_DEBUG_RAID_KEPT", true);
    panel(x + panelW + gap, "UILABEL_DEBUG_RAID_TAKEN", false);
}

// While a raid test is drawn: how far it is and how long it has to go with a Stats Only button, and its graph along the bottom, over the
// world (F3 or the button: stats only)
constexpr float RAID_GRAPH_H = 220.0f;
void App::drawRaidGraph() {
    if (raidRun.sets.empty() && !raidRun.town.on) return;
    const Rect box = raidHeadingBox();
    renderer.drawRect(box, RGBA{ 0.0f, 0.0f, 0.0f, 0.85f });
    const Rect stats = raidStatsButton();
    drawRaidProgress(box.x + 6.0f, box.y + 6.0f, box.w - 12.0f, false);
    drawRaidButton(stats, lang("UILABEL_DEBUG_RAID_STATS_BUTTON"), false);
    const float gy = box.y + box.h + 4.0f;
    if (raidRun.sets.empty()) drawRaidTown(box.x, gy, box.w, RAID_GRAPH_H);
    else drawRaidPanels(box.x, gy, box.w, RAID_GRAPH_H);
}

Rect App::raidHeadingBox() {
    const float w = std::min(1120.0f, (float)winW - 16.0f), h = raidProgressHeight(false) + 12.0f;
    return Rect{ 8.0f, (float)winH - RAID_GRAPH_H - 44.0f - 4.0f - h, w, h };
}

// The heading's text is on the left; the button in its top right corner, clear of the bar under the text
Rect App::raidStatsButton() {
    const Rect box = raidHeadingBox();
    const std::string label = lang("UILABEL_DEBUG_RAID_STATS_BUTTON");
    const float w = renderer.uiTextWidth(label) + 24.0f, h = renderer.uiTextHeight(label) + 10.0f;
    return Rect{ box.x + box.w - 6.0f - w, box.y + 6.0f, w, h };
}

// Stats only's buttons along the top right: Designs (the sets' runs only) at the edge, then Show the World, then Sound
Rect App::raidWorldButton() {
    const std::string label = lang("UILABEL_DEBUG_RAID_SHOW_WORLD");
    const float w = renderer.uiTextWidth(label) + 24.0f, h = renderer.uiTextHeight(label) + 12.0f;
    const float right = raidRun.sets.empty() ? (float)winW - 12.0f : raidDesignsButton().x - 8.0f;
    return Rect{ right - w, 12.0f, w, h };
}

Rect App::raidSoundButton() {
    const std::string a = lang("UILABEL_DEBUG_RAID_SOUND_OFF"), b = lang("UILABEL_DEBUG_RAID_SOUND_ON");
    const float w = std::max(renderer.uiTextWidth(a), renderer.uiTextWidth(b)) + 24.0f, h = renderer.uiTextHeight(a) + 12.0f;
    return Rect{ raidWorldButton().x - 8.0f - w, 12.0f, w, h };
}

void App::drawRaidButton(const Rect& b, const std::string& label, bool on) {
    renderer.drawRect(b, on ? RGBA{ 0.35f, 0.45f, 0.25f, 1.0f } : RGBA{ 0.2f, 0.22f, 0.28f, 1.0f });
    renderer.drawUiText(label, b.x + 0.5f * (b.w - renderer.uiTextWidth(label)), b.y + 0.5f * (b.h - renderer.uiTextHeight(label)), theme::TEXT);
}

bool App::pressOnRaidButtons(float x, float y) {
    if (!tests.running || !tests.plain || !debugRoom.active) return false;
    if (statsOnlyNow()) {
        if (raidSoundButton().contains(x, y)) tests.statsSound = !tests.statsSound;
        else if (raidWorldButton().contains(x, y)) tests.statsOnly = false;
        else if (!raidRun.sets.empty() && raidDesignsButton().contains(x, y)) tests.showDesigns = !tests.showDesigns;
        else return false;
    } else {
        if ((raidRun.sets.empty() && !raidRun.town.on) || !raidStatsButton().contains(x, y)) return false;
        tests.statsOnly = true;
    }
    playSfx(Sfx::UiClick);
    return true;
}

// Stats only: no world. How far the run is and how long it has to go, from the first frame; then the sets' graph across the top half
// and a row for each set, best first, or the town's (raid.tunnel, raid.city) graph and its figures
void App::drawRaidStats() {
    const float m = 12.0f, th = renderer.uiTextHeight("Ag");
    const float top = drawRaidProgress(m, m, (float)winW - 2.0f * m, true) + m;
    // Sound (off until turned on) and Show the World, top right, from the first frame
    drawRaidButton(raidSoundButton(), lang(tests.statsSound ? "UILABEL_DEBUG_RAID_SOUND_ON" : "UILABEL_DEBUG_RAID_SOUND_OFF"), tests.statsSound);
    drawRaidButton(raidWorldButton(), lang("UILABEL_DEBUG_RAID_SHOW_WORLD"), false);
    if (raidRun.sets.empty()) {
        if (!raidRun.town.on) return;   // still being set out
        const float figuresH = 1.35f * th * (float)RAID_TOWN_FIGURE_ROWS + 12.0f;
        const float graphH = std::clamp((float)winH - top - figuresH - 2.0f * m, 140.0f, 0.55f * (float)winH);
        drawRaidTown(m, top, (float)winW - 2.0f * m, graphH);
        drawRaidTownFigures(m, top + graphH + m, (float)winW - 2.0f * m);
        return;
    }
    const bool defending = (CaseId)tests.current == RaidDefense;
    const float graphH = std::max(140.0f, (raidRun.sets.size() > 12 ? 0.3f : 0.45f) * (float)winH);
    drawRaidPanels(m, top, (float)winW - 2.0f * m, graphH);
    // The table: best first (still in by items lost, then out, the later the better)
    std::vector<const RaidSetRun*> order;
    for (const RaidSetRun& s : raidRun.sets) order.push_back(&s);
    std::stable_sort(order.begin(), order.end(), [](const RaidSetRun* a, const RaidSetRun* b) {
        if ((a->outOn == 0) != (b->outOn == 0)) return a->outOn == 0;
        if (a->outOn != b->outOn) return a->outOn > b->outOn;
        return a->lostNow < b->lostNow;
    });
    const char* cols[] = { "UILABEL_DEBUG_RAID_COL_STRATEGY", "UILABEL_DEBUG_RAID_COL_BARRELS", "UILABEL_DEBUG_RAID_COL_LOST", "UILABEL_DEBUG_RAID_COL_BUILT",
                           "UILABEL_DEBUG_RAID_COL_TAKEN", "UILABEL_DEBUG_RAID_COL_BROKEN", "UILABEL_DEBUG_RAID_COL_OUT" };
    const int COLS = 7;
    const float y0 = top + graphH + m;
    const float rowH = 1.3f * th;
    // As many tables side by side as it takes for every row to fit under the graph (32 sets: two)
    const int fit = std::max(1, (int)(((float)winH - y0 - 8.0f) / rowH) - 1);
    const int tables = std::clamp(((int)order.size() + fit - 1) / fit, 1, 3), perTable = ((int)order.size() + tables - 1) / tables;
    const float tableW = ((float)winW - 2.0f * m - (float)(tables - 1) * m) / (float)tables, colW = tableW / (float)COLS;
    for (int k = 0; k < tables; ++k) {
        const float tx = m + (float)k * (tableW + m);
        const int rows = std::min(perTable, (int)order.size() - k * perTable);
        renderer.drawRect(Rect{ tx, y0 - 4.0f, tableW, rowH * (float)(rows + 1) + 8.0f }, RGBA{ 0.0f, 0.0f, 0.0f, 0.85f });
        for (int c = 0; c < COLS; ++c) renderer.drawUiText(lang(cols[c]), tx + 6.0f + colW * (float)c, y0, RGBA{ 0.8f, 0.8f, 0.6f, 1.0f });
    }
    for (size_t r = 0; r < order.size(); ++r) {
        const RaidSetRun* s = order[r];
        const int k = (int)r / perTable;
        const float tx = m + (float)k * (tableW + m), y = y0 + rowH * (float)((int)r % perTable + 1);
        if (y + rowH > (float)winH) continue;
        const FactionColor fc = factionColor(s->faction);
        const RGBA c{ fc.r, fc.g, fc.b, 1.0f };
        const std::string cells[] = { defending ? s->strategy.name : std::string(attackStrategies()[s->attack].name),
                                      std::to_string(s->barrelsNow) + " / " + std::to_string(s->barrelsGiven), std::to_string(s->lostNow),
                                      std::to_string(s->builtNow) + " / " + std::to_string(s->planPieces), std::to_string(s->takenNow),
                                      std::to_string(s->brokenNow), s->outOn ? std::to_string(s->outOn) : std::string("-") };
        for (int col = 0; col < COLS; ++col) renderer.drawUiText(cells[col], tx + 6.0f + colW * (float)col, y, col == 0 ? c : theme::TEXT);
    }
    // The Designs button, and the plans over the right half when it is on
    if (tests.showDesigns) drawRaidDesigns();
    drawRaidButton(raidDesignsButton(), lang(tests.showDesigns ? "UILABEL_DEBUG_RAID_DESIGNS_HIDE" : "UILABEL_DEBUG_RAID_DESIGNS"), tests.showDesigns);
}

Rect App::raidDesignsButton() {
    const std::string a = lang("UILABEL_DEBUG_RAID_DESIGNS"), b = lang("UILABEL_DEBUG_RAID_DESIGNS_HIDE");
    const float w = std::max(renderer.uiTextWidth(a), renderer.uiTextWidth(b)) + 24.0f, h = renderer.uiTextHeight(a) + 12.0f;
    return Rect{ (float)winW - 12.0f - w, 12.0f, w, h };
}

constexpr uint64_t RAID_DESIGN_CYCLE_MS = 5000, RAID_DESIGN_HOLD_MS = 20000;

Rect App::raidDesignsPanel() {
    const float m = 12.0f, top = m + raidProgressHeight(true) + m;   // under the heading (drawRaidProgress)
    return Rect{ 0.5f * (float)winW, top, 0.5f * (float)winW - m, (float)winH - top - m };
}

std::vector<Rect> App::raidDesignChips() {
    std::vector<Rect> out;
    const Rect p = raidDesignsPanel();
    const int n = (int)raidRun.sets.size(), cols = 4;
    const float h = renderer.uiTextHeight("Ag") + 6.0f, w = (p.w - 8.0f) / (float)cols;
    for (int i = 0; i < n; ++i) out.push_back(Rect{ p.x + 4.0f + w * (float)(i % cols), p.y + 4.0f + h * (float)(i / cols), w - 4.0f, h - 2.0f });
    return out;
}

Rect App::raidDesignView() {
    const Rect p = raidDesignsPanel();
    const std::vector<Rect> chips = raidDesignChips();
    const float th = renderer.uiTextHeight("Ag");
    const float top = (chips.empty() ? p.y : chips.back().y + chips.back().h) + 8.0f + 2.0f * (th + 4.0f) + th + 12.0f;
    return Rect{ p.x + 8.0f, top, p.w - 16.0f, std::max(1.0f, p.y + p.h - top - 8.0f) };
}

// One set's base in a small 3D view (every floor, each piece a box colored by kind; stone where its stone plan puts stone first),
// with a name for every set above it to pick another. It moves on to the next every RAID_DESIGN_CYCLE_MS, unless one was picked or
// the view moved in the last RAID_DESIGN_HOLD_MS.
void App::drawRaidDesigns() {
    if (raidRun.sets.empty()) return;
    const int n = (int)raidRun.sets.size();
    const uint64_t now = SDL_GetTicks();
    if (tests.designShownAt == 0) tests.designShownAt = now;
    if (now - tests.designPickedAt >= RAID_DESIGN_HOLD_MS && now - tests.designShownAt >= RAID_DESIGN_CYCLE_MS) {
        tests.designShown = (tests.designShown + 1) % n;
        tests.designShownAt = now;
        tests.viewPanX = tests.viewPanY = 0.0f;
        tests.viewFloor = -1;
    }
    tests.designShown = std::clamp(tests.designShown, 0, n - 1);
    const Rect panel = raidDesignsPanel();
    renderer.drawRect(panel, RGBA{ 0.03f, 0.03f, 0.05f, 0.96f });
    const float th = renderer.uiTextHeight("Ag");
    const std::vector<Rect> chips = raidDesignChips();
    for (int i = 0; i < n; ++i) {
        const RaidSetRun& s = raidRun.sets[(size_t)i];
        const FactionColor fc = factionColor(s.faction);
        renderer.drawRect(chips[(size_t)i], i == tests.designShown ? RGBA{ 0.3f, 0.32f, 0.4f, 1.0f } : RGBA{ 0.12f, 0.12f, 0.15f, 1.0f });
        renderer.drawUiText(s.strategy.name, chips[(size_t)i].x + 4.0f, chips[(size_t)i].y + 2.0f, RGBA{ fc.r, fc.g, fc.b, 1.0f });
    }
    const RGBA WOOD{ 0.62f, 0.42f, 0.22f, 1.0f }, STONE{ 0.62f, 0.66f, 0.74f, 1.0f }, DOOR{ 0.95f, 0.55f, 0.1f, 1.0f }, LOOT{ 0.95f, 0.85f, 0.2f, 1.0f },
        PILE{ 0.3f, 0.75f, 0.3f, 1.0f }, LADDER{ 0.7f, 0.4f, 0.85f, 1.0f }, TRAP{ 0.9f, 0.2f, 0.2f, 1.0f }, PERIM{ 0.92f, 0.92f, 0.92f, 1.0f },
        GATE{ 0.3f, 0.85f, 0.95f, 1.0f }, GROUND{ 0.25f, 0.25f, 0.28f, 1.0f }, FLOOR{ 0.45f, 0.4f, 0.35f, 0.55f };
    float kx = panel.x + 8.0f, ky = (chips.empty() ? panel.y : chips.back().y + chips.back().h) + 8.0f;
    const std::pair<const char*, RGBA> key[] = { { "UILABEL_DEBUG_RAID_KEY_WOOD", WOOD }, { "UILABEL_DEBUG_RAID_KEY_STONE", STONE },
                                                 { "UILABEL_DEBUG_RAID_KEY_DOOR", DOOR },  { "UILABEL_DEBUG_RAID_KEY_LOOT", LOOT },
                                                 { "UILABEL_DEBUG_RAID_KEY_PILE", PILE },  { "UILABEL_DEBUG_RAID_KEY_LADDER", LADDER },
                                                 { "UILABEL_DEBUG_RAID_KEY_TRAP", TRAP },  { "UILABEL_DEBUG_RAID_KEY_PERIMETER", PERIM },
                                                 { "UILABEL_DEBUG_RAID_KEY_GATE", GATE } };
    for (const auto& [k, c] : key) {
        const std::string word = lang(k);
        const float ww = th + 4.0f + renderer.uiTextWidth(word) + 12.0f;
        if (kx + ww > panel.x + panel.w) kx = panel.x + 8.0f, ky += th + 4.0f;
        renderer.drawRect(Rect{ kx, ky + 2.0f, th - 4.0f, th - 4.0f }, c);
        renderer.drawUiText(word, kx + th, ky, theme::TEXT);
        kx += ww;
    }
    const Rect view = raidDesignView();
    const RaidSetRun& s = raidRun.sets[(size_t)tests.designShown];
    const FactionColor fc = factionColor(s.faction);
    const float ny = view.y - th - 6.0f;
    renderer.drawUiText(s.strategy.name, view.x, ny, RGBA{ fc.r, fc.g, fc.b, 1.0f });
    const KeptBase* kb = world.get<KeptBase>(s.keeper);
    if (!kb) return;
    const BaseDesign& d = kb->design;
    int floors = 1;
    float x0 = 1e9f, z0 = 1e9f, x1 = -1e9f, z1 = -1e9f;
    for (const PlanPiece& p : d.plan.pieces) {
        floors = std::max(floors, p.level + 1);
        x0 = std::min(x0, std::floor(p.x)), z0 = std::min(z0, std::floor(p.z));
        x1 = std::max(x1, std::floor(p.x) + 1.0f), z1 = std::max(z1, std::floor(p.z) + 1.0f);
    }
    const std::string info = langf("UILABEL_DEBUG_RAID_DESIGN_INFO", { std::to_string(kb->builtNow), std::to_string(kb->keptPieces), std::to_string(floors) });
    renderer.drawUiText(info, view.x + 8.0f + renderer.uiTextWidth(s.strategy.name), ny, RGBA{ 0.7f, 0.7f, 0.7f, 1.0f });
    if (x1 <= x0 || z1 <= z0) return;
    renderer.drawRect(view, RGBA{ 0.07f, 0.08f, 0.1f, 1.0f });
    // The view: turned by yaw round the plan's middle, tilted by pitch (straight down at a quarter turn), fitted to the box and zoomed
    constexpr float STOREY = 1.3f;
    const float mx = 0.5f * (x0 + x1), mz = 0.5f * (z0 + z1), across = std::sqrt((x1 - x0) * (x1 - x0) + (z1 - z0) * (z1 - z0)) + 1.0f;
    const float scale = std::min(view.w, view.h) / across * tests.viewZoom;
    const float cy = std::cos(tests.viewYaw), sy = std::sin(tests.viewYaw), sp = std::sin(tests.viewPitch), cp = std::cos(tests.viewPitch);
    const float vx = view.x + 0.5f * view.w + tests.viewPanX, vy = view.y + 0.5f * view.h + tests.viewPanY + 0.25f * (float)floors * STOREY * cp * scale;
    struct Face {
        float depth;
        float sx[4], sy[4];
        RGBA c;
    };
    std::vector<Face> faces;
    auto project = [&](float X, float Y, float Z, float& ox, float& oy, float& depth) {
        const float x = X - mx, z = Z - mz;
        const float rx = x * cy - z * sy, rz = x * sy + z * cy;
        ox = vx + rx * scale;
        oy = vy + (rz * sp - Y * cp) * scale;
        depth = rz * cp + Y * sp;
    };
    // A box from (ax, ay, az) to (bx, by, bz): its top and four sides, each lit by which way it faces
    auto box = [&](float ax, float ay, float az, float bx, float by, float bz, RGBA c) {
        const float P[8][3] = { { ax, ay, az }, { bx, ay, az }, { bx, ay, bz }, { ax, ay, bz }, { ax, by, az }, { bx, by, az }, { bx, by, bz }, { ax, by, bz } };
        float X[8], Y[8], D[8];
        for (int k = 0; k < 8; ++k) project(P[k][0], P[k][1], P[k][2], X[k], Y[k], D[k]);
        static const int F[5][4] = { { 4, 5, 6, 7 }, { 0, 1, 5, 4 }, { 1, 2, 6, 5 }, { 2, 3, 7, 6 }, { 3, 0, 4, 7 } };
        static const float LIGHT[5] = { 1.0f, 0.62f, 0.78f, 0.7f, 0.86f };
        for (int f = 0; f < 5; ++f) {
            Face face;
            face.depth = 0.0f;
            for (int k = 0; k < 4; ++k) {
                face.sx[k] = X[F[f][k]];
                face.sy[k] = Y[F[f][k]];
                face.depth += 0.25f * D[F[f][k]];
            }
            // A side seen from behind is left out (its winding turns the other way on screen)
            const float cross = (face.sx[1] - face.sx[0]) * (face.sy[2] - face.sy[0]) - (face.sy[1] - face.sy[0]) * (face.sx[2] - face.sx[0]);
            if (cross <= 0.0f) continue;
            face.c = RGBA{ c.r * LIGHT[f], c.g * LIGHT[f], c.b * LIGHT[f], c.a };
            faces.push_back(face);
        }
    };
    std::vector<bool> stone(d.plan.pieces.size(), false);
    for (int k : d.stoneOrder) {
        if (k >= 0 && k < (int)stone.size()) stone[(size_t)k] = true;
    }
    // Floors over the one asked for are left out, and its own ceiling, to see in
    const int shownFloor = tests.viewFloor >= floors ? -1 : tests.viewFloor;
    for (size_t k = 0; k < d.plan.pieces.size(); ++k) {
        const PlanPiece& p = d.plan.pieces[k];
        const PropInfo& pi = propInfo(p.kind);
        if (shownFloor >= 0 && (p.level > shownFloor || (pi.upperFloor && p.level >= shownFloor))) continue;
        const float tx = std::floor(p.x), tz = std::floor(p.z), base = (float)p.level * STOREY;
        auto inset = [&](float g, float y0, float y1, RGBA c) { box(tx + g, y0, tz + g, tx + 1.0f - g, y1, tz + 1.0f - g, c); };
        if (pi.foundation) inset(0.0f, -0.12f, 0.0f, GROUND);
        else if (pi.upperFloor) inset(0.0f, base + STOREY - 0.08f, base + STOREY, FLOOR);
        else if (pi.perimeter) inset(0.0f, 0.0f, (pi.solid ? 1.6f : 1.3f) * STOREY, pi.solid ? PERIM : GATE);
        else if (pi.door) inset(0.1f, base, base + 0.8f * STOREY, stone[k] ? STONE : DOOR);
        else if (pi.wallRule) inset(0.0f, base, base + STOREY, stone[k] ? STONE : WOOD);
        else if (p.kind == PropKind::Barrel) inset(0.25f, base, base + 0.45f, LOOT);
        else if (p.kind == PropKind::WoodStockpile || p.kind == PropKind::StoneStockpile || p.kind == PropKind::IronStockpile) inset(0.1f, base, base + 0.15f, PILE);
        else if (pi.ladder) inset(0.35f, base, base + STOREY, LADDER);
        else if (pi.trap) inset(0.3f, base, base + 0.06f, TRAP);
    }
    // Far first; drawn only inside the view
    std::sort(faces.begin(), faces.end(), [](const Face& a, const Face& b) { return a.depth < b.depth; });
    std::vector<UiVert> tris;
    tris.reserve(faces.size() * 6);
    for (const Face& f : faces) {
        bool inside = false;
        for (int k = 0; k < 4 && !inside; ++k) inside = view.contains(f.sx[k], f.sy[k]);
        if (!inside) continue;
        auto v = [&](int k) { return UiVert{ std::clamp(f.sx[k], view.x, view.x + view.w), std::clamp(f.sy[k], view.y, view.y + view.h), f.c }; };
        tris.insert(tris.end(), { v(0), v(1), v(2), v(0), v(2), v(3) });
    }
    renderer.drawUiTris(tris);
    renderer.drawUiText(lang("UILABEL_DEBUG_RAID_VIEW_HELP"), view.x + 4.0f, view.y + view.h - th - 4.0f, RGBA{ 0.6f, 0.6f, 0.6f, 1.0f });
    // The floor buttons, and which floors show
    for (const bool up : { true, false }) {
        const Rect b = raidFloorButton(up);
        renderer.drawRect(b, RGBA{ 0.2f, 0.22f, 0.28f, 1.0f });
        const std::string word = lang(up ? "UILABEL_DEBUG_RAID_FLOOR_UP" : "UILABEL_DEBUG_RAID_FLOOR_DOWN");
        renderer.drawUiText(word, b.x + 0.5f * (b.w - renderer.uiTextWidth(word)), b.y + 3.0f, theme::TEXT);
    }
    const std::string shown = shownFloor < 0 ? lang("UILABEL_DEBUG_RAID_FLOOR_ALL")
                                             : langf("UILABEL_DEBUG_RAID_FLOOR_SHOWN", { std::to_string(shownFloor + 1), std::to_string(floors) });
    const Rect down = raidFloorButton(false);
    renderer.drawUiText(shown, down.x - 8.0f - renderer.uiTextWidth(shown), down.y + 3.0f, theme::TEXT);
}

Rect App::raidFloorButton(bool up) {
    const Rect v = raidDesignView();
    const std::string a = lang("UILABEL_DEBUG_RAID_FLOOR_UP"), b = lang("UILABEL_DEBUG_RAID_FLOOR_DOWN");
    const float w = std::max(renderer.uiTextWidth(a), renderer.uiTextWidth(b)) + 16.0f, h = renderer.uiTextHeight(a) + 6.0f;
    return Rect{ v.x + v.w - 4.0f - w - (up ? 0.0f : w + 4.0f), v.y + 4.0f, w, h };
}

int App::raidDesignFloors() {
    if (raidRun.sets.empty()) return 1;
    const KeptBase* kb = world.get<KeptBase>(raidRun.sets[(size_t)std::clamp(tests.designShown, 0, (int)raidRun.sets.size() - 1)].keeper);
    int floors = 1;
    if (kb) {
        for (const PlanPiece& p : kb->design.plan.pieces) floors = std::max(floors, p.level + 1);
    }
    return floors;
}
