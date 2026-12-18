#include "felling.h"

#include "build.h"
#include "calendar.h"
#include "claims.h"
#include "components.h"
#include "experience.h"
#include "factions.h"
#include "mobs.h"
#include "prop_index.h"
#include "sounds.h"
#include "spatial.h"

#include <cmath>

namespace {
PropKind firstKind(bool (*test)(const PropInfo&), PropKind fallback) {
    for (int k = 0; k < propKindCount(); ++k) {
        if (test(propInfo((PropKind)k))) return (PropKind)k;
    }
    return fallback;
}
}

ObjectId replaceProp(World& w, ObjectId e, PropKind kind) {
    const Transform at = *w.get<Transform>(e);
    const float yaw = w.get<Prop>(e)->yaw;
    const int storey = storeyOf(w, e);
    const bool marked = w.has<FellMark>(e);
    const FellMark mark = marked ? *w.get<FellMark>(e) : FellMark{};
    const Owner* own = w.get<Owner>(e);
    const int owner = own ? own->faction : -1;
    releasePropLinks(w, e);
    w.destroy(e);
    const ObjectId out = makeProp(w, kind, at, yaw);
    if (storey > 0) w.add(out, Storey{ storey });
    if (marked) w.add(out, mark);
    if (owner >= 0) {
        if (Owner* o = w.get<Owner>(out)) o->faction = owner;
        else w.add(out, Owner{ owner });
    }
    return out;
}

PropKind stumpKind() {
    static const PropKind out = firstKind([](const PropInfo& i) { return i.stump; }, PropKind::Debris);
    return out;
}

PropKind treeKind() {
    static const PropKind out = firstKind([](const PropInfo& i) { return i.fellable; }, PropKind::Tree);
    return out;
}

bool markedNotBroken(PropKind kind) {
    const PropInfo& info = propInfo(kind);
    return info.fellable || info.debris;
}

bool markToFell(World& w, ObjectId prop, int faction, bool inWay) {
    const Prop* p = w.get<Prop>(prop);
    if (!p || !markedNotBroken(p->kind)) return false;
    if (FellMark* m = w.get<FellMark>(prop)) {
        if (m->faction != faction) return false;
        m->inWay = m->inWay || inWay;
        return true;
    }
    w.add(prop, FellMark{ faction, inWay });
    return true;
}

void fellTree(World& w, ObjectId tree, const std::vector<ObjectId>& workers) {
    const Prop* p = w.get<Prop>(tree);
    if (!p || !w.has<Transform>(tree)) return;
    const Transform at = *w.get<Transform>(tree);
    const int storey = storeyOf(w, tree);
    const int logs = propInfo(p->kind).item;
    for (ObjectId u : workers) w.remove<Working>(u);
    if (!workers.empty()) grantXp(w, workers[0], StatId::Woodcutting, FELL_XP, w.has<Commandable>(workers[0]) ? "MISC_REASON_GATHERING" : nullptr);
    queueSoundFrom(w, Sfx::Drop, tree);
    const ObjectId stump = replaceProp(w, tree, stumpKind());
    w.add(stump, StumpSince{ w.resource<WorldClock>().seconds });
    // A tree you felled on your order (land_work.h) leaves a Stump of no one's mark: dug up for a Sapling, or left to grow back
    if (const FellMark* m = w.get<FellMark>(stump); m && m->faction == FACTION_PLAYER && !m->inWay) w.remove<FellMark>(stump);
    if (logs > 0) spawnGroundItem(w, Transform{ at.x + 0.6f, at.y, at.z }, logs, FELL_LOGS, storey);
}

void fellingSystem(World& w) {
    const double now = w.resource<WorldClock>().seconds;
    const long long hour = (long long)std::floor(now / SECONDS_PER_HOUR);
    FellingClock& clock = w.resource<FellingClock>();
    if (clock.hour == hour) return;
    clock.hour = hour;

    // Stumps left standing grow back (one still marked is about to be cleared, and does not)
    const PropKind stump = stumpKind();
    for (ObjectId e : w.view<Prop, Transform>()) {
        if (w.get<Prop>(e)->kind != stump) continue;
        const StumpSince* since = w.get<StumpSince>(e);
        if (!since) {
            w.add(e, StumpSince{ now });
            continue;
        }
        if (w.has<FellMark>(e) || now - since->at < STUMP_REGROW_HOURS * SECONDS_PER_HOUR) continue;
        replaceProp(w, e, treeKind());
    }

    // Each NPC faction clears the trees and stumps from its claim to build on, but keeps one to harvest
    std::vector<ObjectId> nearby;
    for (const Claim& c : cachedClaims(w)) {
        if (c.camp || c.owner == FACTION_PLAYER || !factionCanClaim(c.owner) || isMobFaction(c.owner)) continue;
        nearby.clear();
        propsNear(w, c.x, c.z, c.radius, nearby);
        std::vector<ObjectId> wood;
        for (ObjectId p : nearby) {
            const Prop* pp = w.get<Prop>(p);
            const Transform* tr = w.get<Transform>(p);
            if (!pp || !tr || storeyOf(w, p) != 0) continue;
            const PropInfo& info = propInfo(pp->kind);
            if (!info.fellable && !info.stump) continue;
            if (std::hypot(tr->x - c.x, tr->z - c.z) > c.radius) continue;
            if (const FellMark* m = w.get<FellMark>(p); m && m->faction != c.owner) continue;
            // A tree the faction planted itself (land_work.h) stands where it was put, for its wood
            if (const Owner* o = w.get<Owner>(p); o && o->faction == c.owner && info.fellable) continue;
            wood.push_back(p);
        }
        if (wood.empty()) continue;
        // The one kept: one already kept (unmarked) if there is one, else the one not in the way nearest KEPT_TREE_AT of the
        // way out, a tree before a stump
        ObjectId kept = NO_OBJECT;
        for (ObjectId p : wood) {
            if (!w.has<FellMark>(p)) {
                kept = p;
                break;
            }
        }
        if (kept == NO_OBJECT) {
            float best = 1e9f;
            for (ObjectId p : wood) {
                if (w.get<FellMark>(p)->inWay) continue;
                const Transform* tr = w.get<Transform>(p);
                const float off = std::fabs(std::hypot(tr->x - c.x, tr->z - c.z) - KEPT_TREE_AT * c.radius) +
                                  (propInfo(w.get<Prop>(p)->kind).stump ? 2.0f : 0.0f);
                if (off < best) {
                    best = off;
                    kept = p;
                }
            }
            if (kept != NO_OBJECT) w.remove<FellMark>(kept);
        }
        for (ObjectId p : wood) {
            if (p != kept) markToFell(w, p, c.owner, false);
        }
    }
}
