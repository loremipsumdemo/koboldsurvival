#include "raid_mode.h"
#include "building.h"
#include "calendar.h"
#include "claims.h"
#include "combat.h"
#include "game_log.h"
#include "hostility.h"
#include "language.h"
#include "mobs.h"
#include "props.h"
#include "spatial.h"
#include "systems.h"
#include "systems_internal.h"
#include "world_labels.h"
#include <algorithm>
#include <cmath>
#include <vector>

// Titan Invasion in Raid Mode: the rules are in raid_mode.h, above TITAN_MOST.

using namespace systems_detail;

namespace {
bool titanUp(World& w, ObjectId e) {
    const Needs* n = w.get<Needs>(e);
    return n && n->hp > 0 && !outCold(w, e);
}

int titansUp(World& w) {
    int n = 0;
    for (ObjectId e : w.view<Titan>()) n += titanUp(w, e) ? 1 : 0;
    return n;
}

// Open ground inside the town for a titan to come down on: walkable, free, and not inside a building. False if none was found.
bool landingSpot(World& w, const Terrain& t, Rng& rng, const RaidModeState& rm, float& x, float& z) {
    for (int k = 0; k < 80; ++k) {
        const int tx = rng.range((int)rm.x0, std::max((int)rm.x0, (int)rm.x1 - 1));
        const int tz = rng.range((int)rm.z0, std::max((int)rm.z0, (int)rm.z1 - 1));
        x = (float)tx + 0.5f;
        z = (float)tz + 0.5f;
        if (!t.walkable(tx, tz) || !t.isFree(x, z) || foundationAt(w, tx, tz) != NO_OBJECT) continue;
        return true;
    }
    return false;
}

// The day's titan: a boss of any kind, of no faction, given up its haunts so it stays on the town
void sendTitan(World& w, Terrain& t, Rng& rng, RaidModeState& rm) {
    std::vector<MobKind> bosses;
    for (int i = 1; i <= mobKindCount(); ++i) {
        if (isBossMob((MobKind)i)) bosses.push_back((MobKind)i);
    }
    float x = 0.0f, z = 0.0f;
    if (bosses.empty() || !landingSpot(w, t, rng, rm, x, z)) return;
    const MobKind kind = bosses[(size_t)rng.range(0, (int)bosses.size() - 1)];
    const ObjectId boss = spawnMob(w, t, rng, kind, -1, x, z);
    if (boss == NO_OBJECT) return;
    w.add(boss, Titan{});
    w.remove<SpawnHome>(boss);
    if (Behaviors* b = w.get<Behaviors>(boss)) {
        b->rules.clear();
        b->passive = false;
    }
    ++rm.titansSent;
    queueLog(w, langf("MISC_TITAN_ARRIVES", { nameOf(w, boss) }), LogKind::Seen, LogWho(false, boss));
}

// What a titan goes for: the town's nearest store, or with none left its nearest wall or door
ObjectId titanTarget(World& w, const RaidModeState& rm, const Transform& at) {
    ObjectId best = NO_OBJECT;
    float bestD2 = 0.0f;
    for (int pass = 0; pass < 2 && best == NO_OBJECT; ++pass) {
        for (ObjectId p : w.view<Prop, Transform>()) {
            if (ownerOf(w, p) != rm.town || w.has<Blueprint>(p)) continue;
            const PropInfo& info = propInfo(w.get<Prop>(p)->kind);
            const bool wanted = pass == 0 ? (w.has<Storage>(p) && info.use == PropUse::Storage) : (info.wallRule || info.door);
            if (!wanted) continue;
            const Transform* pt = w.get<Transform>(p);
            const float d2 = (pt->x - at.x) * (pt->x - at.x) + (pt->z - at.z) * (pt->z - at.z);
            if (best != NO_OBJECT && d2 >= bestD2) continue;
            best = p;
            bestD2 = d2;
        }
    }
    return best;
}

// One strike on the target; true once it is down (a store taken down with everything in it)
bool strike(World& w, ObjectId titan, ObjectId target, float swing) {
    const bool store = w.has<Storage>(target);
    if (!w.has<Health>(target)) w.add(target, Health{ 100.0, 100.0 });
    Health* h = w.get<Health>(target);
    h->value -= h->max * (double)swing / (double)(store ? TITAN_STORE_SECONDS : TITAN_PIECE_SECONDS);
    queueSoundFrom(w, store ? Sfx::Hit : pieceHitSound(w, target), target);
    queueHitSmoke(w, target, 1.5f);
    if (h->value > 0.0) return false;
    const PropInfo& info = propInfo(w.get<Prop>(target)->kind);
    if (store) {
        // What it held is lost with it
        for (ItemStack& s : w.get<Storage>(target)->slots) s = ItemStack{};
        if (Output* o = w.get<Output>(target)) o->slots.fill(ItemStack{});
        queueLog(w, langf("MISC_TITAN_SMASHES_STORE", { nameOf(w, titan), lang(info.nameKey) }), LogKind::Seen, LogWho(false, titan));
        breakBuilding(w, target);
    } else {
        queueLog(w, langf("MISC_DOOR_SMASHED", { nameOf(w, titan), lang(info.nameKey) }), LogKind::Seen, LogWho(false, titan));
        destroyBuilding(w, target);
    }
    return true;
}
}

void titanSystem(World& w, Terrain& t, Rng& rng, float dt) {
    RaidModeState& rm = w.resource<RaidModeState>();
    if (!rm.on || rm.over || !rm.setup.titans) return;
    // The day's titan: one at the start, and one each day after, unless TITAN_MOST are up
    const double clock = w.resource<WorldClock>().seconds;
    const int day = (int)std::floor(std::max(0.0, clock - rm.startClock) / (24.0 * SECONDS_PER_HOUR));
    while (rm.titanDays <= day) {
        ++rm.titanDays;
        if (titansUp(w) < TITAN_MOST) sendTitan(w, t, rng, rm);
    }
    for (ObjectId e : w.view<Titan, Transform>()) {
        if (!titanUp(w, e)) continue;
        Titan& ti = *w.get<Titan>(e);
        Combat* c = w.get<Combat>(e);
        // A foe to both sides: kept provoked by the town and by your raiders, so each fights it and it fights each
        provoke(w, e, rm.town);
        provoke(w, e, FACTION_PLAYER);
        const Transform* me = w.get<Transform>(e);
        // One it downed is left lying: back to the stores
        if (c && c->target != NO_OBJECT && (!w.has<Entity>(c->target) || outCold(w, c->target))) c->target = NO_OBJECT;
        if (c && c->target == NO_OBJECT) {
            // Anyone standing near it, raider or townsfolk, is fought before the stores
            ObjectId foe = NO_OBJECT;
            float foeGap = TITAN_FIGHT_REACH;
            for (ObjectId o : w.view<Entity, Transform>()) {
                if (o == e || w.has<Titan>(o) || outCold(w, o) || w.has<Mob>(o)) continue;
                const int f = factionOf(w, o);
                if (f != rm.town && f != FACTION_PLAYER) continue;
                const float gap = flatGap(w, e, o);
                if (gap >= foeGap) continue;
                foe = o;
                foeGap = gap;
            }
            if (foe != NO_OBJECT) c->target = foe;
        }
        if (c && c->target != NO_OBJECT) continue;   // fighting a raider or one of the town
        if (!w.has<Prop>(ti.target) || w.has<Blueprint>(ti.target)) {
            ti.target = titanTarget(w, rm, *me);
            ti.marchIn = 0.0f;
            if (ti.target == NO_OBJECT) continue;   // nothing of the town left standing
        }
        const Transform* at = w.get<Transform>(ti.target);
        const float reach = 1.0f + bodyRadius(w, e) + TITAN_STRIKE_REACH;
        if (std::hypot(at->x - me->x, at->z - me->z) <= reach) {
            // There: it stands and strikes
            w.remove<SoloMove>(e);
            if (!c || c->swingLeft > 0.0f) continue;
            const float swing = numbersOf(w, e).swingTime;
            c->swingLeft = swing;
            if (strike(w, e, ti.target, swing)) ti.target = NO_OBJECT;
            continue;
        }
        // On its way: straight at it, renewed now and then, through the walls between (building.cpp smashes them)
        if ((ti.marchIn -= dt) > 0.0f && w.has<SoloMove>(e)) continue;
        ti.marchIn = TITAN_MARCH_SECONDS;
        SoloMove m;
        m.waypoints.push_back(Vec2{ at->x, at->z });
        w.add(e, m);
    }
}
