#include "alarm.h"
#include "systems_internal.h"
#include "airship.h"
#include "building.h"
#include "claims.h"
#include "combat.h"
#include "factions.h"
#include "hostility.h"
#include "language.h"
#include "squads.h"
#include <algorithm>
#include <cmath>

using namespace systems_detail;

bool villageAlarm(World& w, int faction) {
    const VillageAlarm& a = w.resource<VillageAlarm>();
    const auto it = a.byFaction.find(faction);
    return it != a.byFaction.end() && it->second.on;
}

bool tooScaredToSleep(World& w, ObjectId u) {
    return villageAlarm(w, factionOf(w, u)) || hostileNear(w, u);
}

namespace {
bool counts(World& w, ObjectId u) {
    return !outCold(w, u) && !w.has<Corpse>(u) && !w.has<PlayingDead>(u) && !w.has<Carried>(u) && !inPrisonerCage(w, u);
}

// A guard or a soldier: the game-run units whose task a fight in the village is
bool defenderOf(World& w, ObjectId u) {
    if (w.has<Commandable>(u)) return false;   // the player's own fighters take the player's orders
    return w.has<Fortified>(u) || (w.has<SquadMember>(u) && !w.has<Citizen>(u));
}

ObjectId nearestOf(World& w, ObjectId u, const std::vector<ObjectId>& foes, float& gapOut) {
    const Transform* tu = w.get<Transform>(u);
    ObjectId best = NO_OBJECT;
    float bestGap = 0.0f;
    for (ObjectId f : foes) {
        const Transform* tf = w.get<Transform>(f);
        if (!tf || !counts(w, f)) continue;
        const float gap = std::hypot(tf->x - tu->x, tf->z - tu->z);
        if (best != NO_OBJECT && gap >= bestGap) continue;
        best = f;
        bestGap = gap;
    }
    gapOut = bestGap;
    return best;
}

// Where a citizen hides: a floor tile inside the nearest finished building of its faction (spread over the building's tiles
// so they do not all stand on one), or, with none, a spot away from the nearest foe inside the claim
bool shelterSpot(World& w, Terrain& t, ObjectId u, const std::vector<BuildingCluster>& buildings, const Claim* home, ObjectId foe, float& x,
                 float& z) {
    const Transform* tu = w.get<Transform>(u);
    const int faction = factionOf(w, u);
    const BuildingCluster* best = nullptr;
    float bestGap = 0.0f;
    for (const BuildingCluster& b : buildings) {
        if (!b.complete || b.owner != faction) continue;
        const float gap = std::hypot(b.centerX() - tu->x, b.centerZ() - tu->z);
        if (best && gap >= bestGap) continue;
        best = &b;
        bestGap = gap;
    }
    if (best) {
        std::vector<long long> floor;
        for (long long key : best->tiles) {
            const int tz = (int)(key / 1000003LL), tx = (int)(key % 1000003LL);
            if (t.walkable(tx, tz)) floor.push_back(key);
        }
        if (!floor.empty()) {
            const long long key = floor[(size_t)(u % (ObjectId)floor.size())];
            x = (float)(key % 1000003LL) + 0.5f;
            z = (float)(key / 1000003LL) + 0.5f;
            return true;
        }
    }
    const Transform* tf = foe != NO_OBJECT ? w.get<Transform>(foe) : nullptr;
    if (!tf) return false;
    float dx = tu->x - tf->x, dz = tu->z - tf->z;
    const float len = std::max(0.01f, std::hypot(dx, dz));
    x = tu->x + dx / len * SHELTER_KEEP_AWAY;
    z = tu->z + dz / len * SHELTER_KEEP_AWAY;
    if (home) {
        // Kept inside its claim: pulled back toward the middle when the spot is outside
        const float hx = x - home->x, hz = z - home->z, hl = std::hypot(hx, hz), most = home->radius * 0.8f;
        if (hl > most) {
            x = home->x + hx / hl * most;
            z = home->z + hz / hl * most;
        }
    }
    return true;
}
}

void villageAlarmSystem(World& w, Terrain& t, float dt) {
    VillageAlarm& alarm = w.resource<VillageAlarm>();
    if ((alarm.clock -= dt) > 0.0f) return;
    alarm.clock += ALARM_LOOK_SECONDS;
    if (alarm.clock < 0.0f) alarm.clock = ALARM_LOOK_SECONDS;
    // The claims of Altars (a camp is not a village), in the order they are listed
    const std::vector<Claim>& all = cachedClaims(w);
    std::vector<const Claim*> villages;
    for (const Claim& c : all) {
        if (!c.camp && w.has<Prop>(c.altar)) villages.push_back(&c);
    }
    for (auto& [faction, e] : alarm.byFaction) e.threats.clear();
    const std::vector<ObjectId> everyone = w.view<Entity, Transform>();
    const std::vector<AlarmArea>& areas = w.resource<AlarmAreas>().areas;
    if (!villages.empty() || !areas.empty()) {
        for (ObjectId u : everyone) {
            if (!counts(w, u)) continue;
            const Transform* tu = w.get<Transform>(u);
            const int f = factionOf(w, u);
            auto threatTo = [&](int owner) {
                std::vector<ObjectId>& th = alarm.byFaction[owner].threats;
                if (std::find(th.begin(), th.end(), u) == th.end()) th.push_back(u);
            };
            for (const Claim* c : villages) {
                if (c->owner == f || std::hypot(tu->x - c->x, tu->z - c->z) > c->radius + ALARM_MARGIN) continue;
                if (!factionsHostile(w, c->owner, f)) continue;
                threatTo(c->owner);
            }
            for (const AlarmArea& a : areas) {
                if (a.faction == f || tu->x < a.x0 - ALARM_MARGIN || tu->x > a.x1 + ALARM_MARGIN || tu->z < a.z0 - ALARM_MARGIN ||
                    tu->z > a.z1 + ALARM_MARGIN) {
                    continue;
                }
                if (!factionsHostile(w, a.faction, f)) continue;
                threatTo(a.faction);
            }
        }
    }
    // On at the first foe, off at the first look with none left standing in the village
    for (auto it = alarm.byFaction.begin(); it != alarm.byFaction.end(); ++it) {
        AlarmEntry& e = it->second;
        const bool npc = it->first != FACTION_PLAYER;
        if (!e.threats.empty()) {
            if (!e.on) {
                e.on = true;
                queueLog(w, langf("MISC_VILLAGE_ALARM", { factionName(it->first) }), LogKind::Claim, LogWho(npc));
            }
        } else if (e.on) {
            e.on = false;
            queueLog(w, langf("MISC_VILLAGE_CALM", { factionName(it->first) }), LogKind::Claim, LogWho(npc));
        }
    }
    // What each unit of a village on alarm does; those of a village no longer on alarm stop hiding
    std::vector<BuildingCluster> buildings;
    bool buildingsRead = false;
    for (ObjectId u : everyone) {
        const int f = factionOf(w, u);
        const auto it = alarm.byFaction.find(f);
        const bool on = it != alarm.byFaction.end() && it->second.on;
        if (!on || !counts(w, u) || w.has<Mob>(u)) {
            if (w.has<Sheltering>(u)) {
                w.remove<Sheltering>(u);
                w.remove<SoloMove>(u);
            }
            continue;
        }
        const std::vector<ObjectId>& foes = it->second.threats;
        Combat* c = w.get<Combat>(u);
        w.remove<GroundSleep>(u);
        // Too scared to stay in bed
        if (const Occupying* oc = w.get<Occupying>(u); oc && w.has<Prop>(oc->prop) && isBed(w.get<Prop>(oc->prop)->kind) && !w.has<RousedByAttack>(u)) {
            w.add(u, RousedByAttack{});
        }
        if (defenderOf(w, u)) {
            if (!c || isPassive(w, u) || w.has<Fleeing>(u) || foes.empty()) continue;
            if (c->target != NO_OBJECT && counts(w, c->target) && unitsHostile(w, u, c->target)) {
                c->battleLeft = BATTLE_MEMORY_SECONDS;
                continue;
            }
            float gap = 0.0f;
            const ObjectId foe = nearestOf(w, u, foes, gap);
            if (foe == NO_OBJECT) continue;
            c->battleLeft = BATTLE_MEMORY_SECONDS;
            if (canStrike(w, u, foe)) {
                c->target = foe;
            } else if (!w.has<SoloMove>(u)) {
                // On a walkway with only a melee weapon: down to the ground and at it
                const Transform* tf = w.get<Transform>(foe);
                walkSolo(w, t, u, Vec2{ tf->x, tf->z }, storeyOf(w, foe));
            }
            continue;
        }
        if (!w.has<Citizen>(u) || w.has<Commandable>(u)) continue;
        // A citizen hides: it leaves the fight to the guards unless a foe is right on it
        float gap = 0.0f;
        const ObjectId foe = nearestOf(w, u, foes, gap);
        if (c && c->target != NO_OBJECT) {
            const float reach = reachOf(w, u) + CORNERED_MARGIN;
            const Transform* tt = w.get<Transform>(c->target);
            const Transform* tu = w.get<Transform>(u);
            if (!tt || std::hypot(tt->x - tu->x, tt->z - tu->z) > reach) c->target = NO_OBJECT;
            else continue;
        }
        if (Sheltering* s = w.get<Sheltering>(u)) {
            const Transform* tu = w.get<Transform>(u);
            if (std::hypot(tu->x - s->x, tu->z - s->z) <= SHELTER_REACH) w.remove<SoloMove>(u);
            else if (!w.has<SoloMove>(u)) walkSolo(w, t, u, Vec2{ s->x, s->z }, 0);
            continue;
        }
        if (!buildingsRead) {
            buildingsRead = true;
            buildings = buildingClusters(w, cachedBuildingMap(w));
        }
        const Transform* tu = w.get<Transform>(u);
        const Claim* home = claimAt(all, tu->x, tu->z, f);
        float x = 0.0f, z = 0.0f;
        if (!shelterSpot(w, t, u, buildings, home, foe, x, z)) continue;
        w.add(u, Sheltering{ x, z });
        walkSolo(w, t, u, Vec2{ x, z }, 0);
    }
}
