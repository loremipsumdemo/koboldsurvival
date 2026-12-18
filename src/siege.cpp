#include "siege.h"
#include "world_labels.h"
#include "systems_internal.h"
#include "claims.h"
#include "combat.h"
#include "inventory.h"
#include "language.h"
#include "diplomats.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace systems_detail;

void sendBesieger(World& w, ObjectId boss, ObjectId altar) {
    w.add(boss, Besieging{ altar, 0.0f });
    w.remove<SpawnHome>(boss);
    if (Behaviors* b = w.get<Behaviors>(boss)) {
        b->rules.clear();
        b->passive = false;
    }
}

void siegeSystem(World& w, Terrain& t, float dt) {
    (void)t;
    for (ObjectId e : w.view<Besieging>()) {
        Besieging& b = *w.get<Besieging>(e);
        const Needs* n = w.get<Needs>(e);
        if (!n || n->hp <= 0 || outCold(w, e) || w.has<Corpse>(e)) continue;
        const Transform* me = w.get<Transform>(e);
        const Transform* at = w.get<Transform>(b.altar);
        AltarStructure* wall = w.get<AltarStructure>(b.altar);
        if (!me || !at || !wall || !w.has<Prop>(b.altar)) {
            w.remove<Besieging>(e);
            continue;
        }
        Combat* c = w.get<Combat>(e);
        const float d = std::hypot(at->x - me->x, at->z - me->z);
        const float reach = 1.0f + bodyRadius(w, e) + SIEGE_ALTAR_REACH;
        if (d <= reach) {
            // There: it stands and strikes the Altar, unless someone next to it is being fought
            w.remove<SoloMove>(e);
            if (!c || c->target != NO_OBJECT || c->swingLeft > 0.0f) continue;
            const CombatNumbers num = numbersOf(w, e);
            c->swingLeft = num.swingTime;
            // A boss strikes the Altar as it does a wall, off the Altar's own health: ALTAR_HOLD_SECONDS of strikes back to back bring
            // it down, times how much stronger offerings have made it (its structure over the first one)
            const float strength = std::max(1.0f, wall->max / ALTAR_STRUCTURE_HP);
            Health* ah = w.get<Health>(b.altar);
            if (!ah) {
                w.add(b.altar, Health{ ALTAR_HEALTH, ALTAR_HEALTH });
                ah = w.get<Health>(b.altar);
            }
            ah->value -= ah->max * num.swingTime / (ALTAR_HOLD_SECONDS * strength);
            wall->hp = (float)(wall->max * std::max(0.0, ah->value / ah->max));
            diplomatEvent(w, DiplomatEvent::Damage, factionOf(w, e), ownerOf(w, b.altar));
            queueSoundFrom(w, Sfx::Hit, b.altar);
            queueHitSmoke(w, b.altar);
            if (ah->value <= 0.0) {
                const int owner = ownerOf(w, b.altar);
                queueLog(w, langf("MISC_ALTAR_DESTROYED", { nameOf(w, e), factionName(owner) }), LogKind::Claim, LogWho(false, e));
                breakBuilding(w, b.altar);
                w.remove<Besieging>(e);
            }
            continue;
        }
        if (c && c->target != NO_OBJECT) continue;   // fighting one in its way
        // On its way: straight at the Altar, renewed now and then, through whatever stands between
        if ((b.marchIn -= dt) > 0.0f && w.has<SoloMove>(e)) continue;
        b.marchIn = SIEGE_MARCH_SECONDS;
        SoloMove m;
        m.waypoints.push_back(Vec2{ at->x, at->z });
        w.add(e, m);
    }
}

namespace {
bool bossCorpse(World& w, ObjectId e) {
    const Mob* m = w.get<Mob>(e);
    return m && isBossMob(m->kind) && w.has<Corpse>(e);
}

bool emptied(World& w, ObjectId e) {
    const Inventory* inv = w.get<Inventory>(e);
    if (!inv) return true;
    for (const ItemStack& s : inv->slots) {
        if (s.count > 0) return false;
    }
    return true;
}

// The corpse's items into the unit's pack (what does not fit is left on the corpse)
void harvest(World& w, ObjectId unit, ObjectId corpse) {
    Inventory* from = w.get<Inventory>(corpse);
    Inventory* to = w.get<Inventory>(unit);
    if (!from || !to) return;
    for (ItemStack& s : from->slots) {
        if (s.count <= 0) continue;
        const int left = addToInventory(*to, s.item, s.count);
        s.count = left;
        if (s.count <= 0) s = ItemStack{};
    }
}

void burnOffering(World& w, ObjectId carrier, ObjectId corpse, ObjectId altar) {
    AltarStructure* as = w.get<AltarStructure>(altar);
    if (!as) return;
    w.remove<Carrying>(carrier);
    w.remove<Carried>(corpse);
    const float most = ALTAR_STRUCTURE_HP * ALTAR_MOST_STRENGTH;
    as->max = std::min(most, as->max + ALTAR_STRUCTURE_HP);
    as->hp = std::min(as->max, as->hp + ALTAR_STRUCTURE_HP);
    char times[16];
    std::snprintf(times, sizeof times, "%.0f", as->max / ALTAR_STRUCTURE_HP);
    queueLog(w, langf("MISC_BOSS_OFFERED", { nameOf(w, carrier), nameOf(w, corpse), factionName(ownerOf(w, altar)), times }), LogKind::Claim,
             LogWho(false, carrier));
    queueSoundFrom(w, Sfx::PutDown, altar);
    w.destroy(corpse);
}
}

void bossOfferingSystem(World& w, Terrain& t, float dt) {
    // Carried to an Altar of the carrier's own faction, emptied: into the fire
    for (ObjectId u : w.view<Carrying>()) {
        const ObjectId c = w.get<Carrying>(u)->unit;
        if (!bossCorpse(w, c) || !emptied(w, c)) continue;
        const Transform* tu = w.get<Transform>(u);
        if (!tu) continue;
        for (ObjectId a : w.view<AltarStructure, Transform>()) {
            const Transform* ta = w.get<Transform>(a);
            if (ownerOf(w, a) != factionOf(w, u) || std::hypot(ta->x - tu->x, ta->z - tu->z) > OFFERING_REACH) continue;
            burnOffering(w, u, c, a);
            w.remove<BossOffering>(u);
            break;
        }
    }
    // Those taking a boss there: to the corpse, its items, then carry it to the Altar
    for (ObjectId u : w.view<BossOffering>()) {
        BossOffering& o = *w.get<BossOffering>(u);
        const bool carrying = w.has<Carrying>(u) && w.get<Carrying>(u)->unit == o.corpse;
        if ((o.left -= dt) <= 0.0f || cannotAct(w, u) || !w.has<Transform>(o.altar) || (!carrying && !canBeCarried(w, o.corpse))) {
            if (carrying) putDown(w, u);
            w.remove<BossOffering>(u);
            w.remove<SoloMove>(u);
            continue;
        }
        const Transform* ta = w.get<Transform>(o.altar);
        if (carrying) {
            if (!w.has<SoloMove>(u)) walkSolo(w, t, u, Vec2{ ta->x, ta->z });
            continue;
        }
        if (flatGap(w, u, o.corpse) <= CARRY_REACH + 1.0f) {
            harvest(w, u, o.corpse);
            w.remove<SoloMove>(u);
            w.add(o.corpse, Carried{ u });
            w.add(u, Carrying{ o.corpse });
            queueLog(w, langf("MISC_PICKS_UP_UNIT", { nameOf(w, u), nameOf(w, o.corpse) }), LogKind::Other, LogWho(false, u));
            walkSolo(w, t, u, Vec2{ ta->x, ta->z });
            continue;
        }
        if (!w.has<SoloMove>(u)) {
            const Transform* tc = w.get<Transform>(o.corpse);
            walkSolo(w, t, u, Vec2{ tc->x, tc->z });
        }
    }
    // A boss fallen in or near an NPC faction's claim, nobody yet taking it: the nearest of that faction free to go
    std::vector<Claim> claims;
    for (ObjectId c : w.view<Corpse, Mob>()) {
        if (!bossCorpse(w, c) || w.has<Carried>(c)) continue;
        bool taken = false;
        for (ObjectId u : w.view<BossOffering>()) taken = taken || w.get<BossOffering>(u)->corpse == c;
        if (taken) continue;
        if (claims.empty()) claims = claimsOf(w);
        const Transform* tc = w.get<Transform>(c);
        const Claim* best = nullptr;
        float bestGap = 0.0f;
        for (const Claim& cl : claims) {
            if (cl.camp || cl.owner == FACTION_PLAYER || !w.has<AltarStructure>(cl.altar)) continue;
            const float gap = std::hypot(cl.x - tc->x, cl.z - tc->z);
            if (gap > cl.radius + OFFERING_CLAIM_MARGIN || (best && gap >= bestGap)) continue;
            best = &cl;
            bestGap = gap;
        }
        if (!best) continue;
        ObjectId who = NO_OBJECT;
        float whoGap = 0.0f;
        for (ObjectId u : w.view<Entity, Transform>()) {
            if (factionOf(w, u) != best->owner || w.has<Mob>(u) || w.has<Commandable>(u) || w.has<Carrying>(u) || w.has<BossOffering>(u) ||
                cannotAct(w, u)) {
                continue;
            }
            if (const Combat* cb = w.get<Combat>(u); cb && cb->target != NO_OBJECT) continue;
            const Transform* tu = w.get<Transform>(u);
            const float gap = std::hypot(tu->x - tc->x, tu->z - tc->z);
            if (who != NO_OBJECT && gap >= whoGap) continue;
            who = u;
            whoGap = gap;
        }
        if (who == NO_OBJECT) continue;
        clearOrders(w, who);
        w.add(who, BossOffering{ c, best->altar, OFFERING_SECONDS });
        walkSolo(w, t, who, Vec2{ tc->x, tc->z });
    }
}