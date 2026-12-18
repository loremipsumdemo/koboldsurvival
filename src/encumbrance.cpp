#include "ghosts.h"
#include "wheelbarrow.h"
#include "encumbrance.h"
#include "combat.h"
#include "inventory.h"
#include "items.h"
#include "mobs.h"
#include "motivation.h"
#include "land_work.h"
#include <algorithm>

float wornWeight(const Equipment& worn) {
    float total = 0.0f;
    for (int item : worn.items) {
        if (const ItemDef* d = findItem(item)) total += d->weight;
    }
    return total;
}

float carriedWeightOf(World& w, ObjectId e) {
    float total = 0.0f;
    if (const Inventory* inv = w.get<Inventory>(e)) total += carriedWeight(*inv);
    if (const Equipment* worn = w.get<Equipment>(e)) total += wornWeight(*worn);
    return total;
}

float encumbranceFor(float carried, const Stats& s) {
    const float limit = carryLimit(s);
    if (limit <= 0.0f) return 1.0f;
    return std::clamp(carried / limit, 0.0f, 1.0f);
}

float encumbranceOf(World& w, ObjectId e) {
    return encumbranceFor(carriedWeightOf(w, e), statsOf(w, e));
}

float walkSpeedOf(World& w, ObjectId e, bool running) {
    const Entity* u = w.get<Entity>(e);
    if (!u || isDowned(w, e)) return 0.0f;
    if (!w.has<Commandable>(e)) running = false;

    const float load = encumbranceOf(w, e);
    // However heavily loaded, a unit still walks at a tenth of its speed, so it reads as slow, not stuck
    float speed = u->speed * std::max(MIN_LOAD_SPEED, 1.0f - load);
    if (isSneaking(w, e)) {
        running = false;
        speed *= SNEAK_SPEED;
    }
    if (running) speed *= 1.0f + RUN_SPEED_BONUS;
    if (hauntedUnit(w, e)) speed *= HAUNTED_SPEED;
    speed *= vehiclePace(w, e);   // pulling a Wagon
    if (const Transform* at = w.get<Transform>(e); at && storeyOf(w, e) == 0) speed *= roadPace(w, at->x, at->z);   // a dug road (land_work.h)
    speed *= motivationSpeedFactor(w, e);   // a motivated faction walks faster in its own claims
    if (const Combat* c = w.get<Combat>(e); c && c->slowedLeft > 0.0f) speed *= DAMAGE_SLOW_FACTOR;
    if (const SpawnHome* home = w.get<SpawnHome>(e); home && home->returning) {
        if (const Mob* m = w.get<Mob>(e); m && mobInfo(m->kind).category == MobCategory::Boss) {
            speed *= BOSS_RETURN_SPEED_FACTOR;
        }
    }
    return std::max(0.0f, speed);
}
