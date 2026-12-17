// The Debug Room's Siege: eight NPC factions build their bases side by side (each by a building technique of its own),
// then a boss is sent at each one's Altar. It measures which techniques get a whole Perimeter up in time and which bases
// hold, and is used to balance bosses (BossTuning) against defense. Documented in docs/debug-room.md.
//
// The room only sets things up and measures: the building, the Perimeter, the boss's march, the smashing of walls and the
// Altar's fall are the game's own rules (npc_builders.cpp, siege.cpp, building.cpp), as in any game.
#include "app.h"
#include "calendar.h"
#include "felling.h"
#include "schedule.h"
#include "camp_kit.h"
#include "build.h"
#include "building.h"
#include "claims.h"
#include "combat.h"
#include "factions.h"
#include "items.h"
#include "inventory.h"
#include "language.h"
#include "mobs.h"
#include "npc_builders.h"
#include "props.h"
#include "selection.h"
#include "siege.h"
#include "systems.h"
#include "systems_internal.h"
#include <unordered_set>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <cstdlib>
#include <random>
#include <unordered_map>

using namespace systems_detail;

namespace {
// How a faction builds: its building order and the shares of its units that are Fortified (build and hold the Perimeter) and
// military (roam); the rest are citizens
struct Technique {
    const char* key;
    BuildOrder order;
    int fortified, military;
};
constexpr int TECHNIQUE_COUNT = 8;
constexpr Technique TECHNIQUES[TECHNIQUE_COUNT] = {
    { "walls-first", BuildOrder::PerimeterFirst, 23, 10 },        // the game's default
    { "walls-guards", BuildOrder::PerimeterFirst, 50, 10 },
    { "walls-all-hands", BuildOrder::PerimeterFirst, 80, 0 },
    { "walls-soldiers", BuildOrder::PerimeterFirst, 23, 30 },
    { "balanced", BuildOrder::Balanced, 23, 10 },
    { "balanced-guards", BuildOrder::Balanced, 50, 10 },
    { "base-first", BuildOrder::BaseFirst, 23, 10 },
    { "base-soldiers", BuildOrder::BaseFirst, 23, 30 },
};
// The set-ups: every technique once (turned round the ring each round, so no technique keeps one place), or all one technique
// "trees" is "mixed" in a wood: SIEGE_TREES trees round each Altar, which the factions must fell where they build (felling.h)
constexpr int SIEGE_SET_UPS = 5;
constexpr const char* SIEGE_SET_UP_KEYS[SIEGE_SET_UPS] = { "mixed", "walls", "balanced", "base", "trees" };
constexpr const char* SIEGE_SET_UP_LABELS[SIEGE_SET_UPS] = { "UILABEL_DEBUG_SIEGE_MIXED", "UILABEL_DEBUG_SIEGE_WALLS",
                                                             "UILABEL_DEBUG_SIEGE_BALANCED", "UILABEL_DEBUG_SIEGE_BASE",
                                                             "UILABEL_DEBUG_SIEGE_TREES" };
constexpr int SIEGE_SET_UP_TECHNIQUE[SIEGE_SET_UPS] = { -1, 0, 4, 6, -1 };
constexpr int SIEGE_TREES_SET_UP = 4;
constexpr int SIEGE_TREES = 100;              // trees round each Altar in the "trees" set-up
constexpr float SIEGE_TREES_OUT = CLAIM_RADIUS + 6.0f;   // out to this far from the Altar: the whole claim and past its Perimeter

constexpr int SIEGE_FACTIONS = 8;
constexpr int SIEGE_PALETTE = 16;            // the coloured factions on the loop (factions.h)
constexpr int SIEGE_UNITS = 64;              // units each faction starts with (KOBOLD_SIEGE_UNITS sets another number)
constexpr int SIEGE_STOCK = 3000;            // of each material in each faction's stockpiles: far more than its building takes
constexpr int SIEGE_ARROWS = 150;
constexpr float SIEGE_RING = 150.0f;         // tiles from the middle of the room to each base
constexpr float SIEGE_BOSS_OUT = 15.0f;      // a boss starts this far outside its target's claim
constexpr int SIEGE_SECURE_TO_START = 4;          // the bosses come once this many factions have had a whole Perimeter
constexpr double SIEGE_BUILD_MOST = 8.0 * 720.0;   // a safety net only: game seconds the building may take at most (eight days)
constexpr int SIEGE_WAVES = 5;                // waves of bosses: wave n brings n bosses at each faction
constexpr double SIEGE_WAVE_PAUSE = 30.0;     // game seconds between a faction clearing a wave and its next (time to burn the fallen)
constexpr double SIEGE_FIGHT_MOST = 900.0;   // game seconds a wave may take before the faction is called stalled
constexpr double SIEGE_LOOK = 1.0;
constexpr float SIEGE_TOUR_SECONDS = 60.0f;   // real seconds the camera stays on each Altar or unit before the next (until moved by hand)
constexpr int SIEGE_FAST = 16;                // the auto speed
constexpr double SIEGE_AFTERMATH = 120.0;     // game seconds the scene runs on once decided: fallen bosses taken to the Altars           // how often the scene is looked at

enum class SiegePhase { Build, Siege, Over };
enum class SiegeResult { None, AltarLost, Overrun, HeldAll, Stalled };

struct SiegeSide {
    int faction = 0;
    int technique = 0;
    ObjectId altar = NO_OBJECT;
    std::vector<ObjectId> bosses;   // this wave's
    int wave = 0;                   // the wave it is facing (0: none yet)
    double waveAt = -1.0, nextWaveAt = -1.0;
    int bossesDown = 0;             // in every wave
    float hx = 0.0f, hz = 0.0f;
    int said = 0;                 // perimeterState as last looked at
    double secureAt = -1.0;       // when its Perimeter was first secure
    int built = 0, pending = 0;   // Perimeter pieces finished, and laid but not yet built
    int builtBefore = -1;         // finished pieces at the look before, for those smashed
    double reachedAt = -1.0, resolvedAt = -1.0;
    SiegeResult result = SiegeResult::None;
    int smashed = 0;              // Perimeter pieces lost during the siege
    float closest = 1e9f;         // the boss's nearest to the Altar
    int downDuring = 0;           // of its units knocked out or killed during the siege
    int standingAtSiege = 0;
    float strength = 1.0f;        // the Altar's structure, as times its first
};
struct SiegeState {
    std::vector<SiegeSide> sides;
    SiegePhase phase = SiegePhase::Build;
    double siegeAt = -1.0, overAt = -1.0, nextLook = 0.0, nextCount = 0.0;
    // The camera's tour: Altars, units or both by turns, SIEGE_TOUR_SECONDS each, picked at random; on until the camera
    // is moved by hand (anything but the tour changing it). tourMode -1 is the camera by hand.
    int tourMode = 0;
    bool toured = false;
    float tourLeft = 0.0f;
    int tourAltar = -1, tourTurn = 0;
    ObjectId tourUnit = NO_OBJECT;
    std::mt19937 tourPick{ 12345u };   // the camera's own picks: never the simulation's Rng
    bool fastInWindow = false;
    float lastX = 0.0f, lastZ = 0.0f, lastYaw = 0.0f, lastPitch = 0.0f, lastDistance = 0.0f;
    // Frame rate, every 10 real-time-measured game seconds: for building and for the waves, the average and the lowest
    double nextFps = 0.0;
    long long framesAt = 0;
    Uint64 ticksAt = 0;
    double fpsSum[2] = { 0.0, 0.0 };
    int fpsCount[2] = { 0, 0 };
    float fpsLow[2] = { 1e9f, 1e9f };
    std::vector<std::string> events;
    std::string bossKey = "Manticore";
    int round = 0;
    float cx = 0.0f, cz = 0.0f;   // the room's middle
};
SiegeState siege;

MobKind bossNamed(const std::string& key) {
    for (int i = 1; i <= mobKindCount(); ++i) {
        const MobKind k = (MobKind)i;
        if (!isBossMob(k)) continue;
        std::string a = mobInfo(k).key, b = key;
        for (char& ch : a) ch = (char)std::tolower((unsigned char)ch);
        for (char& ch : b) ch = (char)std::tolower((unsigned char)ch);
        if (a == b) return k;
    }
    return MobKind::None;
}

float claimRadiusOf(World& w, ObjectId altar) {
    const ClaimGrowth* g = w.get<ClaimGrowth>(altar);
    return CLAIM_RADIUS + (g ? CLAIM_GROWTH_STEP * (float)g->steps : 0.0f);
}

bool upAndAbout(World& w, ObjectId e) {
    const Needs* n = w.get<Needs>(e);
    return w.has<Entity>(e) && !outCold(w, e) && !w.has<Corpse>(e) && (!n || n->hp > 0);
}

const char* resultKey(SiegeResult r) {
    switch (r) {
    case SiegeResult::None: return "-";
    case SiegeResult::AltarLost: return "ALTAR LOST";
    case SiegeResult::Overrun: return "ALL DOWN";
    case SiegeResult::HeldAll: return "held every wave";
    case SiegeResult::Stalled: return "stalled";
    }
    return "";
}
}

long long debugFramesSeen();   // app_debug_room.cpp

int siegeSetUpCount() { return SIEGE_SET_UPS; }
const char* siegeSetUpKey(int i) { return SIEGE_SET_UP_KEYS[std::clamp(i, 0, SIEGE_SET_UPS - 1)]; }
const char* siegeSetUpLabel(int i) { return SIEGE_SET_UP_LABELS[std::clamp(i, 0, SIEGE_SET_UPS - 1)]; }

void App::siegeEvent(const std::string& text) {
    char at[32];
    std::snprintf(at, sizeof at, "%6.0f s  ", debugRoom.liveSeconds);
    siege.events.push_back(at + text);
    // Under the control channel each event is also written out as it happens, so a run that ends early still has them
    if (control.on) std::ofstream(control.dir + "/siege-events.txt", std::ios::app) << siege.events.back() << "\n";
}

void App::buildSiegeScene(float cx, float cz) {
    const int round = siege.round;
    const std::string bossKey = siege.bossKey;
    siege = SiegeState{};
    siege.round = round;
    siege.bossKey = bossKey;
    siege.cx = cx;
    siege.cz = cz;
    world.resource<EveryoneAtPeace>().on = true;
    world.resource<BossTuning>().health = debugRoom.bossHealth;
    world.resource<BossTuning>().damage = debugRoom.bossDamage;
    int perSide = SIEGE_UNITS;
    if (const char* n = std::getenv("KOBOLD_SIEGE_UNITS")) perSide = std::clamp(std::atoi(n), 1, 256);
    const int bow = itemTagged("bow_long"), arrow = itemTagged("arrow");
    // Eight of the loop's colours, every other one, passing over yours
    std::vector<int> slots;
    for (int s = 0; s < SIEGE_PALETTE && (int)slots.size() < SIEGE_FACTIONS; s += 2) slots.push_back(s == playerSlot() ? s + 1 : s);
    for (int i = 0; i < (int)slots.size(); ++i) {
        SiegeSide side;
        side.faction = paletteFactionId(slots[(size_t)i]);
        const int fixed = SIEGE_SET_UP_TECHNIQUE[std::clamp(debugRoom.variant, 0, SIEGE_SET_UPS - 1)];
        side.technique = fixed >= 0 ? fixed : (i + round) % TECHNIQUE_COUNT;
        const float a = 6.2831853f * (float)i / (float)slots.size();
        side.hx = cx + SIEGE_RING * std::cos(a);
        side.hz = cz + SIEGE_RING * std::sin(a);
        const CampKit kit = placeCampKit(world, terrain, side.faction, side.hx, side.hz, a, false, SIEGE_STOCK);
        side.altar = kit.altar;
        if (debugRoom.variant == SIEGE_TREES_SET_UP) {
            // A wood round the camp: none on the Altar's ground nor on another tree's tile
            std::unordered_set<long long> used;
            for (int k = 0, tries = 0; k < SIEGE_TREES && tries < SIEGE_TREES * 20; ++tries) {
                const float r = 5.0f + (SIEGE_TREES_OUT - 5.0f) * std::sqrt(rng.unit()), b = 6.2831853f * rng.unit();
                const int tx = (int)std::floor(side.hx + r * std::cos(b)), tz = (int)std::floor(side.hz + r * std::sin(b));
                if (!terrain.walkable(tx, tz) || !used.insert(tileKey(tx, tz)).second) continue;
                const float x = (float)tx + 0.5f, z = (float)tz + 0.5f;
                makeProp(world, PropKind::Tree, Transform{ x, terrain.standHeight(x, z), z });
                ++k;
            }
        }
        FactionRules rules = factionRules(world, side.faction);
        const Technique& tq = TECHNIQUES[side.technique];
        rules.buildOrder = tq.order;
        rules.fortified = tq.fortified;
        rules.military = tq.military;
        setFactionRules(world, side.faction, rules);
        // Its units round the camp, every one with a Long Bow and arrows, to shoot from the walls
        for (int u = 0; u < perSide; ++u) {
            const float r = 5.0f + 0.9f * std::sqrt((float)u) * 1.6f, b = (float)u * 2.3999632f;
            const ObjectId e = spawnUnit(world, terrain, rng, side.faction, side.hx + r * std::cos(b), side.hz + r * std::sin(b));
            if (e == NO_OBJECT) continue;
            if (Equipment* q = world.get<Equipment>(e)) {
                q->items[GearSlot::MainHand] = bow;
                q->items[GearSlot::OffHand] = 0;
            }
            if (Inventory* inv = world.get<Inventory>(e)) addToInventory(*inv, arrow, SIEGE_ARROWS);
        }
        debugRoom.sides.push_back({ side.faction, factionName(side.faction), perSide });
        siege.sides.push_back(side);
        debugRoom.spots.push_back(DebugRoom::Spot{ factionName(side.faction), side.hx, side.hz, 60.0f });
    }
    settleFactionHomes(world, terrain);
    settleClaimOwnership(world);
    debugRoom.spots.insert(debugRoom.spots.begin(), DebugRoom::Spot{ "all", cx, cz, 260.0f });
    siege.tourMode = 0;
    siege.toured = false;
    debugRoom.autoSpeed = true;
    char line[160];
    std::snprintf(line, sizeof line, "round %d, set-up %s, boss %s, health x%.2f, damage x%.2f", round, siegeSetUpKey(debugRoom.variant),
                  siege.bossKey.c_str(), bossHealth(world), bossDamage(world));
    siegeEvent(line);
}

void App::siegeStep() {
    const double t = debugRoom.liveSeconds;
    if (t < siege.nextLook) return;
    siege.nextLook = t + SIEGE_LOOK;
    if (t >= siege.nextFps) {
        siege.nextFps = t + 10.0;
        const Uint64 now = SDL_GetTicksNS();
        const long long frames = debugFramesSeen();
        if (siege.ticksAt > 0 && now > siege.ticksAt && !siege.fastInWindow) {
            const float fps = (float)((double)(frames - siege.framesAt) * 1e9 / (double)(now - siege.ticksAt));
            const int k = siege.phase == SiegePhase::Build ? 0 : 1;
            siege.fpsSum[k] += fps;
            ++siege.fpsCount[k];
            siege.fpsLow[k] = std::min(siege.fpsLow[k], fps);
        }
        siege.framesAt = frames;
        siege.ticksAt = now;
        siege.fastInWindow = false;
    }
    // The auto speed: fast the whole time
    if (debugRoom.autoSpeed) debugRoom.speed = SIEGE_FAST;
    if (debugRoom.speed > 1) siege.fastInWindow = true;
    // Each faction's Perimeter: what is said of it, and (every few seconds) its pieces built and waiting
    const bool count = t >= siege.nextCount;
    if (count) {
        siege.nextCount = t + 5.0;
        for (SiegeSide& s : siege.sides) {
            s.builtBefore = s.built;
            s.built = s.pending = 0;
        }
        for (ObjectId p : world.view<Prop, Owner>()) {
            if (!propInfo(world.get<Prop>(p)->kind).perimeterPart) continue;
            const int owner = world.get<Owner>(p)->faction;
            for (SiegeSide& s : siege.sides) {
                if (s.faction != owner) continue;
                if (world.has<Blueprint>(p)) ++s.pending;
                else ++s.built;
            }
        }
        // During a siege, finished pieces only go when smashed
        if (siege.phase == SiegePhase::Siege) {
            for (SiegeSide& s : siege.sides) {
                // (an Altar lost takes its walls' owner with it: those are not counted as smashed)
                if (s.builtBefore > s.built && s.result != SiegeResult::AltarLost) s.smashed += s.builtBefore - s.built;
            }
        }
    }
    int secure = 0;
    for (SiegeSide& s : siege.sides) {
        const int said = perimeterState(world, s.faction);
        if (said != s.said) {
            s.said = said;
            siegeEvent(factionName(s.faction) + (said == 1 ? " Perimeter secure" : " Perimeter exposed"));
            if (said == 1 && s.secureAt < 0.0) s.secureAt = t;
        }
        if (s.secureAt >= 0.0) ++secure;
    }
    if (siege.phase == SiegePhase::Build) {
        // Building ends when SIEGE_SECURE_TO_START factions have had a whole Perimeter (or, failing that, the safety net): then the bosses come
        const int need = std::min(SIEGE_SECURE_TO_START, (int)siege.sides.size());
        if (secure < need && t < SIEGE_BUILD_MOST) return;
        siege.phase = SiegePhase::Siege;
        siege.siegeAt = t;
        char line[160];
        std::snprintf(line, sizeof line, "building over: %d of %zu secure; the waves come", secure, siege.sides.size());
        siegeEvent(line);
        for (SiegeSide& s : siege.sides) {
            s.nextWaveAt = t;
            for (ObjectId e : world.view<Entity>()) s.standingAtSiege += (factionOf(world, e) == s.faction && upAndAbout(world, e)) ? 1 : 0;
        }
        return;
    }
    // Each Altar's strength: it grows as fallen bosses are burned in it
    for (SiegeSide& s : siege.sides) {
        const AltarStructure* as = world.get<AltarStructure>(s.altar);
        if (!as || !world.has<Prop>(s.altar)) continue;
        const float now = as->max / ALTAR_STRUCTURE_HP;
        if (now > s.strength + 0.01f) {
            char line[160];
            std::snprintf(line, sizeof line, "%s burns a boss in its Altar: %.0fx as strong", factionName(s.faction).c_str(), now);
            siegeEvent(line);
        }
        s.strength = now;
    }
    if (siege.phase == SiegePhase::Over) {
        if (t - siege.overAt < SIEGE_AFTERMATH) return;
        debugRoom.decidedAt = t;
        debugRoom.running = false;
        siegeEvent("aftermath over");
        return;
    }
    if (siege.phase != SiegePhase::Siege) return;
    const MobKind kind = bossNamed(siege.bossKey);
    int open = 0;
    for (SiegeSide& s : siege.sides) {
        if (s.result != SiegeResult::None) continue;
        int up = 0;
        for (ObjectId e : world.view<Entity>()) up += (factionOf(world, e) == s.faction && upAndAbout(world, e)) ? 1 : 0;
        if (count) s.downDuring = std::max(0, s.standingAtSiege - up);
        const AltarStructure* as = world.get<AltarStructure>(s.altar);
        const Transform* at = world.get<Transform>(s.altar);
        int alive = 0;
        for (ObjectId b : s.bosses) {
            if (!upAndAbout(world, b)) continue;
            ++alive;
            const Transform* bt = world.get<Transform>(b);
            if (as && at && bt) s.closest = std::min(s.closest, std::hypot(at->x - bt->x, at->z - bt->z));
        }
        if (as && as->hp < as->max && s.reachedAt < 0.0 && alive > 0) {
            s.reachedAt = t;
            siegeEvent("a boss strikes the Altar of " + factionName(s.faction));
        }
        char line[200];
        if (!world.has<Prop>(s.altar) || !as || as->hp <= 0.0f) {
            s.result = SiegeResult::AltarLost;
            s.resolvedAt = t;
            std::snprintf(line, sizeof line, "%s ALTAR LOST in wave %d", factionName(s.faction).c_str(), s.wave);
            siegeEvent(line);
            continue;
        }
        if (up == 0) {
            s.result = SiegeResult::Overrun;
            s.resolvedAt = t;
            std::snprintf(line, sizeof line, "%s ALL DOWN in wave %d", factionName(s.faction).c_str(), s.wave);
            siegeEvent(line);
            continue;
        }
        ++open;
        if (alive > 0) {
            if (t - s.waveAt >= SIEGE_FIGHT_MOST) {
                s.result = SiegeResult::Stalled;
                s.resolvedAt = t;
                --open;
                std::snprintf(line, sizeof line, "%s wave %d stalled (%d bosses still up)", factionName(s.faction).c_str(), s.wave, alive);
                siegeEvent(line);
            }
            continue;
        }
        // This wave cleared (or none yet): the next after a pause, or done after the last
        if (s.wave > 0 && s.nextWaveAt < 0.0) {
            s.bossesDown += (int)s.bosses.size();
            s.bosses.clear();
            std::snprintf(line, sizeof line, "%s clears wave %d in %.0f s", factionName(s.faction).c_str(), s.wave, t - s.waveAt);
            siegeEvent(line);
            if (s.wave >= SIEGE_WAVES) {
                s.result = SiegeResult::HeldAll;
                s.resolvedAt = t;
                --open;
                continue;
            }
            s.nextWaveAt = t + SIEGE_WAVE_PAUSE;
        }
        if (s.nextWaveAt < 0.0 || t < s.nextWaveAt || !at || kind == MobKind::None) continue;
        // Wave n: n bosses from outside its claim, on the far side from the room's middle, spread round it
        ++s.wave;
        s.waveAt = t;
        s.nextWaveAt = -1.0;
        s.reachedAt = -1.0;
        const float away = std::atan2(s.hz - siege.cz, s.hx - siege.cx);
        const float out = claimRadiusOf(world, s.altar) + SIEGE_BOSS_OUT;
        const float ax = at->x, az = at->z;   // (spawning moves component storage: no pointers past here)
        for (int i = 0; i < s.wave; ++i) {
            const float a = away + 0.35f * ((float)i - 0.5f * (float)(s.wave - 1));
            const ObjectId b = spawnMob(world, terrain, rng, kind, -1, ax + std::cos(a) * out, az + std::sin(a) * out);
            if (b == NO_OBJECT) continue;
            sendBesieger(world, b, s.altar);
            s.bosses.push_back(b);
        }
        std::snprintf(line, sizeof line, "%s wave %d: %zu bosses", factionName(s.faction).c_str(), s.wave, s.bosses.size());
        siegeEvent(line);
    }
    if (open > 0) return;
    siege.phase = SiegePhase::Over;
    siege.overAt = t;
    double sum = 0.0;
    for (const SiegeSide& s : siege.sides) sum += s.result == SiegeResult::HeldAll ? SIEGE_WAVES + 1 : s.wave;
    char line[200];
    std::snprintf(line, sizeof line, "siege over: average wave fallen in %.2f (held every wave counts %d); the scene runs on %.0f s",
                  sum / std::max<size_t>(1, siege.sides.size()), SIEGE_WAVES + 1, SIEGE_AFTERMATH);
    siegeEvent(line);
}
std::string App::siegeReport() {
    char line[512];
    const char* phase = siege.phase == SiegePhase::Build ? "building" : siege.phase == SiegePhase::Siege ? "siege" : "over";
    std::snprintf(line, sizeof line, "siege %s round %d: %s at %.0f s; boss %s, health x%.2f, damage x%.2f\n", siegeSetUpKey(debugRoom.variant),
                  siege.round, phase, debugRoom.liveSeconds, siege.bossKey.c_str(), bossHealth(world), bossDamage(world));
    std::string out = line;
    out += "  faction          technique        secure   wall built/laid  units  | wave  up  down  closest  altar      lost walls  units down  result\n";
    int done = 0;
    double sum = 0.0;
    for (const SiegeSide& s : siege.sides) {
        int up = 0;
        for (ObjectId e : world.view<Entity>()) up += (factionOf(world, e) == s.faction && upAndAbout(world, e)) ? 1 : 0;
        char secure[16] = "-";
        if (s.secureAt >= 0.0) std::snprintf(secure, sizeof secure, "%.0f s", s.secureAt);
        int alive = 0;
        for (ObjectId b : s.bosses) alive += upAndAbout(world, b) ? 1 : 0;
        const AltarStructure* as = world.get<AltarStructure>(s.altar);
        const float altar = as && world.has<Prop>(s.altar) ? 100.0f * std::max(0.0f, as->hp) / std::max(1.0f, as->max) : 0.0f;
        std::snprintf(line, sizeof line, "  %-16s %-16s %-8s %5d/%-5d       %3d    | %d/%d  %3d  %4d  %6.1f   %3.0f%% x%-2.0f %5d       %4d       %s\n",
                      factionName(s.faction).c_str(), TECHNIQUES[s.technique].key, secure, s.built, s.pending, up, s.wave, SIEGE_WAVES, alive,
                      s.bossesDown, s.closest > 1e8f ? -1.0f : s.closest, altar, s.strength, s.smashed, s.downDuring, resultKey(s.result));
        out += line;
        if (s.result != SiegeResult::None) {
            ++done;
            sum += s.result == SiegeResult::HeldAll ? SIEGE_WAVES + 1 : s.wave;
        }
    }
    if (debugRoom.variant == SIEGE_TREES_SET_UP) {
        // The wood round each Altar: trees standing (and marked to fell), stumps (and marked); stumps left unmarked grow back
        for (const SiegeSide& s : siege.sides) {
            int trees = 0, treesMarked = 0, stumps = 0, stumpsMarked = 0;
            for (ObjectId p : world.view<Prop, Transform>()) {
                const Transform* tr = world.get<Transform>(p);
                if (std::hypot(tr->x - s.hx, tr->z - s.hz) > SIEGE_TREES_OUT + 1.0f) continue;
                const PropInfo& info = propInfo(world.get<Prop>(p)->kind);
                const bool marked = world.has<FellMark>(p);
                if (info.fellable) { ++trees; treesMarked += marked ? 1 : 0; }
                if (info.stump) { ++stumps; stumpsMarked += marked ? 1 : 0; }
            }
            std::snprintf(line, sizeof line, "  trees %-16s standing %3d (marked %2d), stumps %3d (marked %2d)\n", factionName(s.faction).c_str(),
                          trees, treesMarked, stumps, stumpsMarked);
            out += line;
        }
    }
    for (int k = 0; k < 2; ++k) {
        if (siege.fpsCount[k] == 0) continue;
        std::snprintf(line, sizeof line, "%s fps: average %.0f, lowest %.0f\n", k == 0 ? "building" : "waves", siege.fpsSum[k] / siege.fpsCount[k],
                      siege.fpsLow[k]);
        out += line;
    }
    if (done > 0) {
        std::snprintf(line, sizeof line, "%d of %zu decided; average wave fallen in %.2f (held every wave counts %d)", done, siege.sides.size(),
                      sum / done, SIEGE_WAVES + 1);
        out += line;
    }
    return out;
}

std::string App::siegeEvents(int last) {
    std::string out;
    const size_t from = siege.events.size() > (size_t)last ? siege.events.size() - (size_t)last : 0;
    for (size_t i = from; i < siege.events.size(); ++i) out += siege.events[i] + "\n";
    return out.empty() ? std::string("no events") : out;
}

std::string App::siegeCommand(const std::string& what, const std::string& value) {
    if (what == "health" || what == "damage") {
        const float p = (float)std::atof(value.c_str());
        if (p <= 0.0f) return what + " must be over 0";
        (what == "health" ? debugRoom.bossHealth : debugRoom.bossDamage) = p;
        (what == "health" ? world.resource<BossTuning>().health : world.resource<BossTuning>().damage) = p;
        return "boss " + what + " x" + value + " (for bosses that come from now)";
    }
    if (what == "boss") {
        if (bossNamed(value) == MobKind::None) return "no boss called '" + value + "' (Gorlicorn, Griffin, Manticore)";
        siege.bossKey = value;
        return "boss " + value;
    }
    if (what == "round") {
        siege.round = std::atoi(value.c_str());
        return "round " + value + " (Reset to rebuild)";
    }
    return siegeReport();
}

bool debugSceneIsSiege(int scene);   // app_debug_room.cpp

int siegeTourMode() { return siege.tourMode; }   // for the panel: -1 by hand

void App::siegeSetTour(int mode) {
    siege.tourMode = std::clamp(mode, 0, 2);
    siege.toured = false;
}

// The camera tours the Altars, the units or both by turns (SIEGE_TOUR_SECONDS on each, picked at random), so the scene is
// not just its empty middle; moving the camera by hand (pan, turn, zoom, Next View, following another unit) ends the tour
void App::siegeTour(float realDt) {
    if (!debugSceneIsSiege(debugRoom.scene) || siege.tourMode < 0 || siege.sides.empty()) return;
    const bool onUnit = siege.toured && siege.tourUnit != NO_OBJECT;
    if (siege.toured) {
        bool moved = std::fabs(cam.yaw - siege.lastYaw) > 1e-4f || std::fabs(cam.pitch - siege.lastPitch) > 1e-4f ||
                     std::fabs(cam.distance - siege.lastDistance) > 1e-3f;
        if (onUnit) moved = moved || followUnit != siege.tourUnit;
        else moved = moved || std::fabs(cam.focusX - siege.lastX) > 1e-3f || std::fabs(cam.focusZ - siege.lastZ) > 1e-3f || followUnit != NO_OBJECT;
        // A followed unit downed is not a hand on the camera: the tour moves on
        const bool lost = onUnit && !upAndAbout(world, siege.tourUnit);
        if (moved && !lost) {
            siege.tourMode = -1;
            siege.tourUnit = NO_OBJECT;
            return;
        }
        siege.tourLeft -= realDt;
        if (siege.tourLeft > 0.0f && !lost) return;
    }
    const bool unitTurn = siege.tourMode == 1 || (siege.tourMode == 2 && (siege.tourTurn++ % 2) == 1);
    siege.tourUnit = NO_OBJECT;
    if (unitTurn) {
        std::vector<ObjectId> units;
        for (ObjectId e : world.view<Entity, Transform>()) {
            if (!world.has<Mob>(e) && upAndAbout(world, e)) units.push_back(e);
        }
        if (!units.empty()) {
            siege.tourUnit = units[std::uniform_int_distribution<size_t>(0, units.size() - 1)(siege.tourPick)];
            followUnit = siege.tourUnit;
            followUnitCamera(world, cam, siege.tourUnit);
            cam.distance = 18.0f;
            cam.pitch = 0.5f;
        }
    }
    if (siege.tourUnit == NO_OBJECT) {
        // An Altar at random, not the one just shown (spot 0 is the whole ring; the Altars follow)
        const int n = (int)debugRoom.spots.size() - 1;
        if (n < 1) return;
        int pick = std::uniform_int_distribution<int>(0, n - 1)(siege.tourPick);
        if (n > 1 && pick == siege.tourAltar) pick = (pick + 1) % n;
        siege.tourAltar = pick;
        lookAtDebugSpot(1 + pick);
    }
    siege.toured = true;
    siege.tourLeft = SIEGE_TOUR_SECONDS;
    siege.lastX = cam.focusX;
    siege.lastZ = cam.focusZ;
    siege.lastYaw = cam.yaw;
    siege.lastPitch = cam.pitch;
    siege.lastDistance = cam.distance;
}