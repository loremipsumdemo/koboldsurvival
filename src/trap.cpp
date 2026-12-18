#include "trap.h"
#include <algorithm>
#include <cmath>
#include "combat.h"
#include "components.h"
#include "factions.h"
#include "game_log.h"
#include "language.h"
#include "sounds.h"
#include "systems_internal.h"
#include "world_labels.h"

using namespace systems_detail;

PropKind trapKind() {
    static PropKind out = PropKind::Wagon;
    static bool found = false;
    if (!found) {
        for (int k = 0; k < propKindCount(); ++k) {
            if (propInfo((PropKind)k).trap) {
                out = (PropKind)k;
                found = true;
                break;
            }
        }
    }
    return out;
}

bool trapShut(World& w, ObjectId trap) {
    const TrapState* s = w.get<TrapState>(trap);
    return s && s->shut;
}

void resetTrap(World& w, ObjectId trap, ObjectId by) {
    TrapState* s = w.get<TrapState>(trap);
    if (!s || !s->shut) return;
    for (ObjectId u : w.view<TrapHeld>()) {
        if (w.get<TrapHeld>(u)->trap == trap) return;   // it is still holding someone
    }
    s->shut = false;
    queueSoundFrom(w, Sfx::PutDown, trap);
    if (by != NO_OBJECT) queueLog(w, langf("MISC_TRAP_RESET", { nameOf(w, by) }), LogKind::Other, LogWho(!w.has<Commandable>(by), by));
}

void orderResetTrap(World& w, ObjectId unit, ObjectId trap) {
    clearOrders(w, unit);
    w.add(unit, ResetTrap{ trap, 0.0f, false });
}

namespace {
int ownerFaction(World& w, ObjectId e) { return w.has<Owner>(e) ? w.get<Owner>(e)->faction : -1; }
}

void trapSystem(World& w, Terrain& t, float dt) {
    // Those held: they stay where they are until it lets go
    for (ObjectId u : w.view<TrapHeld>()) {
        TrapHeld& tp = *w.get<TrapHeld>(u);
        w.remove<SoloMove>(u);
        if ((tp.left -= dt) <= 0.0f || (tp.trap != NO_OBJECT && !w.has<Prop>(tp.trap)) || outCold(w, u)) w.remove<TrapHeld>(u);
    }
    // Units on their way to reset one
    for (ObjectId u : w.view<ResetTrap, Transform>()) {
        ResetTrap& o = *w.get<ResetTrap>(u);
        const Transform* tt = w.get<Transform>(o.trap);
        if (!tt || !trapShut(w, o.trap) || outCold(w, u)) {
            w.remove<ResetTrap>(u);
            continue;
        }
        const Transform* ut = w.get<Transform>(u);
        if (std::hypot(ut->x - tt->x, ut->z - tt->z) <= 1.2f) {
            w.remove<SoloMove>(u);
            resetTrap(w, o.trap, u);
            w.remove<ResetTrap>(u);
            continue;
        }
        if (walkingNow(w, u)) continue;
        if (o.sent && (o.waited += dt) > TRAP_RESET_GIVE_UP_SECONDS) {
            w.remove<ResetTrap>(u);
            continue;
        }
        walkSoloTo(w, t, u, Vec2{ tt->x, tt->z }, storeyOf(w, o.trap));
        o.sent = true;
    }
    TrapLook& look = w.resource<TrapLook>();
    if ((look.left -= dt) > 0.0f) {
        // Snapping can't wait a second: an open Trap is looked at every step (there are few)
    } else {
        look.left = TRAP_LOOK_SECONDS;
    }
    const bool lookNow = look.left == TRAP_LOOK_SECONDS;
    // The Traps, found again only when props come or go (a whole-world look every step was most of this system's time)
    if (look.props != w.revision<Prop>() || look.blueprints != w.revision<Blueprint>()) {
        look.props = w.revision<Prop>();
        look.blueprints = w.revision<Blueprint>();
        look.traps.clear();
        for (ObjectId e : w.view<Prop, Transform>()) {
            if (propInfo(w.get<Prop>(e)->kind).trap && !w.has<Blueprint>(e)) look.traps.push_back(e);
        }
    }
    if (look.traps.empty()) return;
    const std::vector<ObjectId> entities = w.view<Entity, Transform>();
    const std::vector<ObjectId> traps = look.traps;
    for (ObjectId trap : traps) {
        if (!w.has<Prop>(trap) || w.has<Blueprint>(trap)) continue;
        if (!w.has<TrapState>(trap)) w.add(trap, TrapState{});
        const Transform tt = *w.get<Transform>(trap);
        const int owner = ownerFaction(w, trap);
        const int storey = storeyOf(w, trap);
        if (!trapShut(w, trap)) {
            // Open: the first foe of its owner's on it
            for (ObjectId u : entities) {
                const Transform* ut = w.get<Transform>(u);
                if (!ut || std::hypot(ut->x - tt.x, ut->z - tt.z) > TRAP_REACH || storeyOf(w, u) != storey) continue;
                if (outCold(w, u) || w.has<Carried>(u) || w.has<Corpse>(u) || w.has<TrapHeld>(u)) continue;
                if (owner < 0 || !factionsHostile(w, owner, factionOf(w, u))) continue;
                w.get<TrapState>(trap)->shut = true;
                w.remove<SoloMove>(u);
                w.add(u, TrapHeld{ trap, TRAP_HOLD_SECONDS });
                if (Needs* n = w.get<Needs>(u)) {
                    n->hp = std::max(0, n->hp - TRAP_DAMAGE);
                    n->changed |= NEEDS_HP_CHANGED;
                }
                queueSoundFrom(w, Sfx::Hit, trap);
                queueHitSmoke(w, u);
                queueLog(w, langf("MISC_TRAP_SNAPS", { nameOf(w, u) }), LogKind::Seen, LogWho(!w.has<Commandable>(u), u));
                break;
            }
            continue;
        }
        // Shut: an NPC owner sends its nearest free unit to open it again, once no foe is near it
        if (!lookNow || owner < 0 || !runsByItself(w, owner)) continue;   // an NPC owner, or yours with DEMO play on
        bool taken = false, foeNear = false;
        for (ObjectId u : w.view<ResetTrap>()) taken = taken || w.get<ResetTrap>(u)->trap == trap;
        for (ObjectId u : w.view<TrapHeld>()) taken = taken || w.get<TrapHeld>(u)->trap == trap;
        if (taken) continue;
        ObjectId best = NO_OBJECT;
        float bestD = TRAP_RESET_REACH;
        for (ObjectId u : entities) {
            const Transform* ut = w.get<Transform>(u);
            const float d = std::hypot(ut->x - tt.x, ut->z - tt.z);
            const int f = factionOf(w, u);
            if (d <= TRAP_SAFE_REACH && factionsHostile(w, owner, f) && !outCold(w, u)) foeNear = true;
            if (f != owner || w.has<Mob>(u) || w.has<Commandable>(u) || outCold(w, u) || hasPlayerOrder(w, u) || w.has<TrapHeld>(u)) continue;
            const Combat* c = w.get<Combat>(u);
            if ((c && c->target != NO_OBJECT) || d >= bestD) continue;
            bestD = d;
            best = u;
        }
        if (!foeNear && best != NO_OBJECT) orderResetTrap(w, best, trap);
    }
}
