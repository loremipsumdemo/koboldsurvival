#pragma once
#include "ecs.h"
#include "terrain.h"
#include <map>
#include <string>
#include <vector>

// Raiding with Bombs (bombs.h; docs/bombs-and-raiding.md, docs/raid-defense.md). Every RAID_LOOK_SECONDS each raiding band picks
// what to break into. A band is an NPC faction's bomb carriers, or a band of raiders (RaidUnit) of one faction sent against one
// faction, from a home of their own.
//  - With loot in reach (a store of a hostile faction: a barrel, a stockpile), the piece to break is the one on the cheapest way to
//    it from the raider nearest it (stuckBlocker: by health, so doors first), or the one on the straight way by the band's plan.
//    The bomb goes on a spot that raider can walk to, beside the piece (the plan may prefer a spot whose blast hits two pieces).
//    Once the way is open, its free raiders go for a store each (RaidSteal) and carry the loot home (RaidCarry): what is in a barrel
//    (an empty one whole), or up to RAID_CARRY_ITEMS from a stockpile; a carrier with a Wagon brings it to the Wagon (RaidWagonHome). At home it is theirs (counted, and gone). One downed drops what it carries.
//  - With none, the cheapest hostile wall, door or Perimeter piece near them (RAID_MOST_BOMBS at most), even one that takes more Bombs
//    than they carry: they lay siege to it, wave after wave.
//  - Raiders go in waves: they gather at home until every one is up, home and carrying Bombs, then go together; the wave is over
//    when none is up with Bombs or on the way to a store, and they gather again. A band on hold (RaidState::hold) stays home.
// Units of yours never raid by themselves.
inline constexpr float RAID_LOOK_SECONDS = 3.0f;
inline constexpr float RAID_REACH = 80.0f;
inline constexpr int RAID_MOST_BOMBS = 100;   // a stone Perimeter Gate takes 80
// How near a raider must be to take from a store: up to two tiles off, like any unit working a prop. At 1.7, carriers whose way ended
// 2.2 from a store packed among others waited there for good, and the town raid stopped on day 3
inline constexpr float RAID_STEAL_REACH = 2.5f;
inline constexpr int RAID_CARRY_ITEMS = 100;
inline constexpr float RAID_HOME_REACH = 8.0f;
inline constexpr float RAID_PROBE_SECONDS = 12.0f;

// A way of raiding (a band's plan): conditional choices made at each look
struct AttackStrategy {
    const char* name = "";
    bool straight = false;      // break the piece on the straight way to the loot, not the cheapest way round
    bool storesFirst = false;   // go for the stockpiles (what the defenders rebuild with) before the barrels
    bool together = false;      // every raider with Bombs plants at once, round the piece, not one at a time
    bool twoInOne = false;      // a spot whose blast hits two of the pieces in the way is taken first
    bool probeTraps = false;    // once the way is open, one goes in first to set off any Trap, the rest follow
};
const std::vector<AttackStrategy>& attackStrategies();

// A unit sent raiding. Not saved. `band` groups raiders that go together (by default their faction); `target` is the faction they
// raid (-1: any hostile one); `home` where they gather and bring the loot (else their faction's claim).
// A world resource: Raid Mode's DEMO play. Your raiders (given RaidUnit) are run by raidSystem as an NPC band's are, and what they
// bring home goes into the Raider Barrel (`barrel`), marked stolen from where it came, so it scores as yours would. Not saved.
// How near the one hitting a raider must be for it to turn and fight (and how far it chases, plus 2, before it goes back to raid)
constexpr float RAID_FIGHT_REACH = 6.0f;
// Below this share of its health a raider being hit does not fight: it is afraid and runs home (RaidAfraid), its task dropped,
// until it is home or RAID_AFRAID_SECONDS have passed
constexpr float RAID_AFRAID_HEALTH = 0.5f;
constexpr float RAID_AFRAID_SECONDS = 20.0f;
struct RaidAfraid {
    float left = RAID_AFRAID_SECONDS;
};

struct RaidDemoPlay {
    bool on = false;
    ObjectId barrel = NO_OBJECT;
    ObjectId bombs = NO_OBJECT;   // the barrel of spare bombs: a bomber home with none takes a load from it
    std::map<int, int> load;      // a load: how many of each kind of bomb (as each bomber set out with)
};
struct RaidUnit {
    bool inWave = false;
    int band = -1;
    int target = -1;
    int strategy = 0;
    bool hasHome = false;
    float homeX = 0.0f, homeZ = 0.0f;
    bool carrier = false;   // carries loot only, never Bombs: ready at home without any, and goes for stores once a way is open
    ObjectId wagon = NO_OBJECT;   // a carrier's Wagon (wheelbarrow.h): see RaidWagonHome
};
// A carrier with a Wagon pulls it to the road outside the store it is sent to (within RAID_WAGON_PARK of it), leaves it there, and
// carries the loot out to it instead of home; once it holds RAID_WAGON_LOAD items it pulls it home (RaidWagonHome), where the load is
// theirs, and is free again. Pulling one goes at PULLED_SPEED.
inline constexpr float RAID_WAGON_PARK = 14.0f;
inline constexpr int RAID_WAGON_LOAD = 160;
struct RaidWagonHome {};
// On a Wagon: the faction its load was taken from
struct RaidWagonLoad {
    int from = -1;
    float loading = 0.0f;   // seconds since its first load went in: at RAID_WAGON_MOST_SECONDS it goes home however full it is
};
// A Wagon being loaded goes home after this long even if not full (a town of small stores never filled one, and nothing scored)
inline constexpr float RAID_WAGON_MOST_SECONDS = 90.0f;
// On a barrel the raiders emptied: no longer loot (a barrel with nothing stored in it is loot whole, carried off)
struct RaidEmptied {};
// An order: walk to a store of a hostile faction and take its loot. Not saved.
struct RaidSteal {
    ObjectId store = NO_OBJECT;
    float waited = 0.0f;
    bool sent = false;
    float nearest = 1e9f, stale = 0.0f;   // the nearest it has been to the store, and for how long it has come no nearer
};
// A raider on its way that comes no nearer a store for this long leaves it, and the band leaves it for RAID_OUT_OF_REACH_SECONDS:
// one walled in, packed among others, or behind a door still locked, is no use waiting by (its door is for the bombers; carriers
// stood at such doors for 20 s, so 10)
inline constexpr float RAID_STALE_SECONDS = 10.0f, RAID_OUT_OF_REACH_SECONDS = 120.0f;
// Loot being carried home. Not saved.
struct RaidCarry {
    int barrels = 0;
    int item = 0, count = 0;
    int from = -1;   // the faction it was taken from
};

struct RaidState {
    float left = 0.0f;
    struct Target {
        int band = -1;
        unsigned target = 0;   // ObjectId
        float x = 0.0f, z = 0.0f;
    };
    std::vector<Target> raids;
    std::string last;   // what the last look found, for the Debug Room's tests
    int stolen = 0;     // stores taken
    std::map<int, bool> waveOut;   // by band: out on a wave, not gathering at home
    std::map<int, bool> hold;      // by band: kept home
    std::map<int, float> probe;    // by band: seconds since the one going in first set off
    std::map<int, float> gathering;   // by band: seconds it has been gathering at home for its next wave
    int waves = 0;
    int wagonLoads = 0;   // full Wagons brought home
    std::map<unsigned, float> outOfReach;   // stores (ObjectId) a raider could not get to, and the seconds till they are tried again
    struct Haul {
        int barrels = 0, items = 0, dropped = 0;
    };
    std::map<int, Haul> hauls;     // by faction robbed: what reached the raiders' homes
};
int bombsToBreak(World& w, ObjectId piece);
// A raider downed (or put back home) drops what it carries where it is
void dropRaidLoot(World& w, Terrain& t, ObjectId u);
void raidSystem(World& w, Terrain& t, float dt);
