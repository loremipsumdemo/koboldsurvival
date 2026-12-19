#include "wheelbarrow.h"
#include "systems_internal.h"
#include "raid.h"
#include <cmath>

using namespace systems_detail;

bool isWheelbarrow(World& w, ObjectId prop) {
    const Prop* p = w.get<Prop>(prop);
    return p && propInfo(p->kind).wheelbarrow;
}

ObjectId barrowOf(World& w, ObjectId u) {
    const Pushing* p = w.get<Pushing>(u);
    return p ? p->barrow : NO_OBJECT;
}

ObjectId pusherOf(World& w, ObjectId barrow) {
    for (ObjectId u : w.view<Pushing>()) {
        if (w.get<Pushing>(u)->barrow == barrow) return u;
    }
    return NO_OBJECT;
}

bool startPushing(World& w, ObjectId u, ObjectId barrow) {
    if (!isWheelbarrow(w, barrow)) return false;
    if (barrowOf(w, u) == barrow) return true;
    const ObjectId other = pusherOf(w, barrow);
    if (other != NO_OBJECT && other != u) return false;
    const Transform* ut = w.get<Transform>(u);
    const Transform* bt = w.get<Transform>(barrow);
    if (!ut || !bt) return false;
    stopPushing(w, u);
    if (w.has<Carrying>(u)) putDown(w, u);
    w.remove<Occupying>(u);
    w.remove<IdleSpot>(u);
    // It turns to face the way from the unit to the Wheelbarrow, so it is picked up as it stands
    const float dx = bt->x - ut->x, dz = bt->z - ut->z;
    const float yaw = dx * dx + dz * dz > 1e-6f ? std::atan2(dx, dz) : w.get<Prop>(barrow)->yaw + 1.5707963f;
    w.add(u, Pushing{ barrow, yaw, ut->x, ut->z });
    return true;
}

void stopPushing(World& w, ObjectId u, bool logIt) {
    const Pushing* p = w.get<Pushing>(u);
    if (!p) return;
    const ObjectId barrow = p->barrow;
    w.remove<Pushing>(u);
    if (logIt && w.has<Prop>(barrow)) {
        queueLog(w, langf("MISC_LETS_GO_OF", { nameOf(w, u), lang(propInfo(w.get<Prop>(barrow)->kind).nameKey) }), LogKind::Other,
                 npcOnly(w, u));
    }
}

namespace {
// Lets go for a fight; a unit of yours (not one of the raider AI's) will take it again once the fight is over
void letGoToFight(World& w, ObjectId u) {
    const ObjectId barrow = barrowOf(w, u);
    if (barrow == NO_OBJECT) return;
    stopPushing(w, u, true);
    if (factionOf(w, u) == FACTION_PLAYER && !w.has<RaidUnit>(u) && w.has<Prop>(barrow)) w.add(u, LetGoVehicle{ barrow, 0.0f, false });
}
}

void pushingAttacked(World& w, ObjectId attacker, ObjectId target) {
    letGoToFight(w, attacker);
    letGoToFight(w, target);
}

void vehicleRetakeSystem(World& w, Terrain& t, float dt) {
    for (ObjectId u : w.view<LetGoVehicle, Transform>()) {
        LetGoVehicle& lg = *w.get<LetGoVehicle>(u);
        const Transform* bt = w.get<Transform>(lg.barrow);
        const ObjectId holder = bt ? pusherOf(w, lg.barrow) : NO_OBJECT;
        if (!bt || outCold(w, u) || w.has<Carried>(u) || barrowOf(w, u) != NO_OBJECT || (holder != NO_OBJECT && holder != u)) {
            w.remove<LetGoVehicle>(u);
            continue;
        }
        if (w.has<AttackOrder>(u)) {   // still fighting
            lg.calm = 0.0f;
            lg.sent = false;
            continue;
        }
        if (hasPlayerOrder(w, u)) {   // given something else to do since (a walk of yours clears it: clearOrders)
            w.remove<LetGoVehicle>(u);
            continue;
        }
        lg.calm += dt;
        if (lg.calm < RETAKE_CALM_SECONDS) continue;
        const Transform* ut = w.get<Transform>(u);
        const float d = std::hypot(bt->x - ut->x, bt->z - ut->z);
        if (d > RETAKE_REACH) {
            w.remove<LetGoVehicle>(u);
            continue;
        }
        if (d <= 2.0f) {
            w.remove<SoloMove>(u);
            startPushing(w, u, lg.barrow);
            w.remove<LetGoVehicle>(u);
            continue;
        }
        if (!lg.sent) {
            autoWalk(w, t, u, Vec2{ bt->x, bt->z }, 0);
            lg.sent = true;
        } else if (!walkingNow(w, u)) {
            w.remove<LetGoVehicle>(u);   // the walk ended short of it
        }
    }
}

float vehicleOffset(World& w, ObjectId barrow) {
    const Prop* p = w.get<Prop>(barrow);
    return p && propInfo(p->kind).pulled ? -PULLED_BEHIND : WHEELBARROW_AHEAD;
}

bool largeAnimal(World& w, ObjectId u) {
    const Mob* m = w.get<Mob>(u);
    return m && (mobSpriteScale(m->kind) >= LARGE_ANIMAL_SCALE || mobInfo(m->kind).category == MobCategory::Boss);
}

float vehiclePace(World& w, ObjectId u) {
    const Pushing* p = w.get<Pushing>(u);
    const Prop* bp = p ? w.get<Prop>(p->barrow) : nullptr;
    if (!bp || largeAnimal(w, u)) return 1.0f;
    // A Boulder, Ore or crystal loaded in it (land_work.h) is heavy, in a Wheelbarrow too
    if (hasCargo(w, p->barrow)) return PULLED_SPEED;
    if (!propInfo(bp->kind).pulled) return 1.0f;
    // An empty one is no weight to pull
    const Storage* st = w.get<Storage>(p->barrow);
    bool loaded = false;
    if (st)
        for (const ItemStack& s : st->slots) loaded = loaded || s.count > 0;
    return loaded ? PULLED_SPEED : 1.0f;
}

void wheelbarrowSystem(World& w) {
    std::vector<ObjectId> held;
    for (ObjectId u : w.view<Pushing, Transform>()) {
        Pushing& p = *w.get<Pushing>(u);
        const ObjectId barrow = p.barrow;
        const Combat* c = w.get<Combat>(u);
        const bool fighting = w.has<AttackOrder>(u) || (c && c->target != NO_OBJECT);
        if (!isWheelbarrow(w, barrow) || !w.has<Transform>(barrow) || w.has<Blueprint>(barrow) ||
            std::find(held.begin(), held.end(), barrow) != held.end() || fighting) {
            if (fighting && isWheelbarrow(w, barrow) && w.has<Transform>(barrow)) letGoToFight(w, u);
            else stopPushing(w, u, fighting);
            continue;
        }
        // Hands it can't push with: out cold, carried or carrying, sitting or lying in something, aboard, climbing or upstairs
        if (outCold(w, u) || w.has<Carried>(u) || w.has<Carrying>(u) || w.has<Occupying>(u) || w.has<Boarding>(u) ||
            w.has<Climbing>(u) || storeyOf(w, u) != 0) {
            stopPushing(w, u);
            continue;
        }
        held.push_back(barrow);
        const Transform* ut = w.get<Transform>(u);
        const float dx = ut->x - p.lastX, dz = ut->z - p.lastZ;
        if (dx * dx + dz * dz > 0.0025f) {
            p.yaw = std::atan2(dx, dz);
            p.lastX = ut->x;
            p.lastZ = ut->z;
        }
        Transform* bt = w.get<Transform>(barrow);
        const float offset = vehicleOffset(w, barrow);
        bt->x = ut->x + std::sin(p.yaw) * offset;
        bt->z = ut->z + std::cos(p.yaw) * offset;
        bt->y = ut->y;
        w.get<Prop>(barrow)->yaw = p.yaw - 1.5707963f;
        w.remove<Storey>(barrow);
    }
}
