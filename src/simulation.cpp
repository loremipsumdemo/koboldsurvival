#include "commerce.h"
#include "behavior_groups.h"
#include "squads.h"
#include "ghosts.h"
#include "airship.h"
#include "wheelbarrow.h"
#include "building.h"
#include "simulation.h"
#include "motivation.h"
#include "schedule.h"
#include "calendar.h"
#include "claims.h"
#include "npc_camps.h"
#include "npc_builders.h"
#include "stuck.h"
#include "taming.h"
#include "faction_rules.h"
#include "recipes.h"
#include "combat.h"
#include "light.h"
#include "factions.h"
#include "hostility.h"
#include "need_behaviors.h"
#include "profile.h"
#include "siege.h"
#include "raid_mode.h"
#include "alarm.h"
#include "felling.h"
#include "land_work.h"
#include "bombs.h"
#include "raid.h"
#include "trap.h"
#include "base_design.h"

namespace {
SimEvents& events(World& w) { return w.resource<SimEvents>(); }

struct ClaimRefresh {
    int steps = 0;
};
constexpr int CLAIM_REFRESH_STEPS = 60;

template <typename T>
void append(std::vector<T>& to, std::vector<T>&& more) {
    if (to.empty()) to = std::move(more);
    else to.insert(to.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
}
}

SimEvents takeEvents(World& w) {
    SimEvents out;
    std::swap(out, events(w));
    return out;
}

void queueSound(World& w, Sfx s) {
    std::vector<QueuedSound>& sounds = events(w).sounds;
    for (const QueuedSound& q : sounds) {
        if (q.sfx == s && !q.placed) return;
    }
    sounds.push_back(QueuedSound{ s, false });
}

void queueSoundAt(World& w, Sfx s, float x, float y, float z) {
    events(w).sounds.push_back(QueuedSound{ s, true, x, y, z });
}

void queueSoundFrom(World& w, Sfx s, ObjectId e) {
    if (const Transform* t = w.get<Transform>(e)) queueSoundAt(w, s, t->x, t->y + 0.5f, t->z);
    else queueSound(w, s);
}

void queueLog(World& w, const std::string& text, LogKind kind, LogWho who, Tint tint) {
    events(w).log.push_back(makeLogLine(w, text, kind, who, tint));
}

void queueUnitLabel(World& w, ObjectId unit, const std::string& text, bool red) {
    if (unit == NO_OBJECT || text.empty()) return;
    events(w).labels.push_back(TradeLabel{ unit, text, 0.0f, red });
}

void queuePuff(World& w, float x, float y, float z, PuffKind kind, float scale) {
    events(w).puffs.push_back(Puff{ x, y, z, 0.0f, kind, NO_OBJECT, scale });
}

void queueHitSmoke(World& w, ObjectId e, float scale) {
    const Transform* tr = w.get<Transform>(e);
    if (!tr) return;
    events(w).puffs.push_back(Puff{ tr->x, tr->y, tr->z, 0.0f, PuffKind::Hit, e, scale });
}

void queueItemMove(World& w, ObjectId from, ObjectId to, int item, int count) {
    if (item <= 0 || count <= 0) return;
    queueUnitLabel(w, from, itemLossLabelFor(count, item), true);
    queueUnitLabel(w, to, itemGainLabelFor(count, item));
}

void queueFloatingNumber(World& w, const FloatingNumber& number) {
    events(w).floats.push_back(number);
}

void simStep(World& w, Terrain& t, Rng& rng, GameState& gs, float dt, bool running) {
    w.resource<WorldClock>().seconds = gs.clockSeconds;
    // The kept claims follow every change made through the components; once a second they are worked out again besides, in case one
    // was changed in place without a word (they used to be worked out again every step)
    if (++w.resource<ClaimRefresh>().steps >= CLAIM_REFRESH_STEPS) {
        w.resource<ClaimRefresh>().steps = 0;
        invalidateClaims(w);
    }
    // Walks planned from here to the end of the step are the game's own, and paced (stuck.h); an order of yours is not
    struct Stepping {
        World& w;
        explicit Stepping(World& world) : w(world) { w.resource<SimStepping>().on = true; }
        ~Stepping() { w.resource<SimStepping>().on = false; }
    } stepping(w);
    PROFILED("pathPaceSystem", pathPaceSystem(w, t, dt));
    // Fighting first, so a unit that dies this frame is gone before the others move. One sound covers the
    // swings of the frame: a hit if any landed, otherwise a miss if any were missed or dodged.
    PROFILED("factionSystem", factionSystem(w, dt));
    PROFILED("villageAlarmSystem", villageAlarmSystem(w, t, dt));
    PROFILED("defendSystem", defendSystem(w));
    PROFILED("combatSystem", combatSystem(w, t, rng, dt));
    PROFILED("siegeSystem", siegeSystem(w, t, dt));
    PROFILED("titanSystem", titanSystem(w, t, rng, dt));
    PROFILED("bossOfferingSystem", bossOfferingSystem(w, t, dt));
    PROFILED("patrolSpawnSystem", patrolSpawnSystem(w, t, dt));
    PROFILED("fleeSystem", fleeSystem(w, t, dt));
    // Behaviors after the fight, so a unit hit this frame can drink in the same frame
    PROFILED("behaviorSystem", behaviorSystem(w, dt));
    PROFILED("downedSystem", downedSystem(w));
    PROFILED("squadSystem", squadSystem(w, dt, running));
    PROFILED("steeringSystem", steeringSystem(w, t, dt, running));
    PROFILED("airshipSystem", airshipSystem(w, t, dt));
    PROFILED("wheelbarrowSystem", wheelbarrowSystem(w));
    PROFILED("vehicleRetakeSystem", vehicleRetakeSystem(w, t, dt));
    PROFILED("landWorkSystem", landWorkSystem(w, t, dt));
    PROFILED("pickupSystem", pickupSystem(w, t));
    append(events(w).arrivals, PROFILED("propOrderSystem", propOrderSystem(w, t)));
    PROFILED("wildMobSystem", wildMobSystem(w, t, rng, dt));
    PROFILED("behaviorGroupSystem", behaviorGroupSystem(w));
    PROFILED("automationSystem", automationSystem(w, t, dt, rng));
    PROFILED("buildingSystem", buildingSystem(w, t, dt));
    PROFILED("bombSystem", bombSystem(w, t, dt));
    PROFILED("raidSystem", raidSystem(w, t, dt));
    PROFILED("trapSystem", trapSystem(w, t, dt));
    PROFILED("keptBaseSystem", keptBaseSystem(w, t, dt));
    PROFILED("tamingSystem", tamingSystem(w, dt * GAME_SECONDS_PER_REAL_SECOND));
    PROFILED("dealJobSystem", dealJobSystem(w, t, dt));
    PROFILED("craftJobSystem", craftJobSystem(w, t, dt));
    PROFILED("factionRulesSystem", factionRulesSystem(w, dt));
    PROFILED("campPropSystem", campPropSystem(w, dt));
    PROFILED("lightSystem", lightSystem(w, t, gs.clockSeconds, dt));
    PROFILED("commerceSystem", commerceSystem(w, t, rng, dt));
    PROFILED("npcCampSystem", npcCampSystem(w, t, dt, dt * GAME_SECONDS_PER_REAL_SECOND));
    CarryEvents carried = PROFILED("carrySystem", carrySystem(w));
    append(events(w).lootOpened, std::move(carried.loot));
    PROFILED("leaveOpenLocksSystem", leaveOpenLocksSystem(w, t));
    PROFILED("occupyBanSystem", occupyBanSystem(w, dt));
    PROFILED("cleanupActiveSquads", cleanupActiveSquads(w));
    PROFILED("settleSquads", settleSquads(w));
    const double gameSecs = dt * GAME_SECONDS_PER_REAL_SECOND;
    PROFILED("freeBuildSystem", freeBuildSystem(w, t, gameSecs / 3600.0));
    PROFILED("stuckSystem", stuckSystem(w, t, rng, dt));
    PROFILED("motivationSystem", motivationSystem(w, dt, gameSecs));
    PROFILED("npcScheduleSystem", npcScheduleSystem(w, dt));
    const int hoursPassed = advanceClock(gs.clockSeconds, dt);
    PROFILED("gateSystem", gateSystem(w, gs.clockSeconds, dt));
    PROFILED("needsSystem", needsSystem(w, hoursPassed, gameSecs));
    PROFILED("ghostSystem", ghostSystem(w, gameSecs));
    PROFILED("downedSystem (2nd)", downedSystem(w));
    WakeChanges wakes = PROFILED("unconsciousSystem", unconsciousSystem(w, gameSecs));
    append(events(w).wakes.woke, std::move(wakes.woke));
    append(events(w).wakes.died, std::move(wakes.died));
    PROFILED("playDeadSystem", playDeadSystem(w));
    PROFILED("corpseDecaySystem", corpseDecaySystem(w, gameSecs));
    PROFILED("bonesDecaySystem", bonesDecaySystem(w, gameSecs));
    PROFILED("groundFoodSystem", groundFoodSystem(w, gameSecs));
    append(events(w).gains, PROFILED("workSystem", workSystem(w, gameSecs, rng)));
    PROFILED("passiveCraftSystem", passiveCraftSystem(w, gameSecs));
    gs.claimDecayDue += gameSecs;
    if (gs.claimDecayDue >= GAME_SECONDS_PER_REAL_SECOND) {
        PROFILED("claimDecaySystem", claimDecaySystem(w, gs.claimDecayDue));
        PROFILED("claimGrowthSystem", claimGrowthSystem(w, (float)(gs.claimDecayDue / GAME_SECONDS_PER_REAL_SECOND)));
        PROFILED("fellingSystem", fellingSystem(w));
        PROFILED("npcBuilderSystem", npcBuilderSystem(w, t, rng, (float)(gs.claimDecayDue / GAME_SECONDS_PER_REAL_SECOND), gs.claimDecayDue));
        PROFILED("outdoorDecaySystem", outdoorDecaySystem(w, gs.claimDecayDue));
        gs.claimDecayDue = 0.0;
    }
}
