#include "bombs.h"
#include "felling.h"
#include "recipes.h"
#include "systems_internal.h"
#include "ghosts.h"
#include "wheelbarrow.h"

using namespace systems_detail;

namespace {
void stopWorkersAt(World& w, ObjectId prop) {
    for (ObjectId u : w.view<Working>()) {
        if (w.get<Working>(u)->prop != prop) continue;
        queueLog(w, langf("MISC_CRAFT_STOPS", { nameOf(w, u) }), LogKind::Other, npcOnly(w, u));
        w.remove<Working>(u);
    }
    if (PropWork* pw = w.get<PropWork>(prop)) {
        pw->progress = 0.0;
        pw->workers = 0;
    }
}
}

CraftState craftStateOf(World& w, ObjectId prop) {
    const Prop* p = w.get<Prop>(prop);
    const Storage* st = w.get<Storage>(prop);
    if (!p || propInfo(p->kind).use != PropUse::Crafting) return CraftState::NoInput;
    const PropInfo& info = propInfo(p->kind);
    if (info.advanced) return craftBlock(w, prop) ? CraftState::NoInput : CraftState::Ready;
    if (info.input == 0) return CraftState::Ready;
    if (!st) return CraftState::NoInput;
    for (const ItemStack& stack : st->slots) {
        if (stack.count > 0 && recipeOutput(p->kind, stack.item) > 0) return CraftState::Ready;
    }
    return CraftState::NoInput;
}

bool propInTheWay(World& w, ObjectId unit, ObjectId prop) {
    const Transform* a = w.get<Transform>(unit);
    const Transform* b = w.get<Transform>(prop);
    if (!a || !b) return false;
    const float abx = b->x - a->x, abz = b->z - a->z;
    const float len2 = abx * abx + abz * abz;
    const int level = storeyOf(w, prop);
    for (ObjectId p : w.view<Prop, Transform>()) {
        const PropInfo& pi = propInfo(w.get<Prop>(p)->kind);
        // An Airship floats over the way, and a Wheelbarrow is pushed out of it
        if (p == prop || pi.airship || pi.wheelbarrow) continue;
        // What is on another floor is not in the way. A foundation or floor is ground to stand on, not an obstacle, and the walls and
        // other pieces of a building that the prop was moved into do not shut it off from itself.
        if (storeyOf(w, p) != level || pi.foundation || pi.upperFloor) continue;
        const Transform* c = w.get<Transform>(p);
        // A door the unit may pass is an opening, not a wall: standing in its tile, or looking through it, is no reason to refuse
        if (pi.door && doorLets(w, p, unit)) continue;
        if (pi.onFoundation && distSq(c->x, c->z, b->x, b->z) < PROP_BLOCK_RADIUS * PROP_BLOCK_RADIUS) continue;
        float t = len2 > 1e-8f ? ((c->x - a->x) * abx + (c->z - a->z) * abz) / len2 : 0.0f;
        t = std::clamp(t, 0.0f, 1.0f);
        const float nx = a->x + abx * t - c->x, nz = a->z + abz * t - c->z;
        if (nx * nx + nz * nz < PROP_BLOCK_RADIUS * PROP_BLOCK_RADIUS) return true;
    }
    return false;
}

ObjectId propOccupant(World& w, ObjectId prop) {
    for (ObjectId u : w.view<Occupying>()) {
        if (w.get<Occupying>(u)->prop == prop) return u;
    }
    return pusherOf(w, prop);
}

namespace {
constexpr float WORK_SPOT_HELD = 0.5f;   // a spot this near where another unit works, or walks to work, is taken

// How far a point (measured from the prop's middle) is out of a footprint: 0 in it
float outOfFootprint(const Footprint& f, float dx, float dz, float yaw) {
    if (f.radius > 0.0f) return std::max(0.0f, std::sqrt(dx * dx + dz * dz) - f.radius);
    const float c = std::cos(yaw), s = std::sin(yaw);
    const float u = std::max(0.0f, std::fabs(dx * c - dz * s) - f.halfW);
    const float v = std::max(0.0f, std::fabs(dx * s + dz * c) - f.halfD);
    return std::sqrt(u * u + v * v);
}
}

bool systems_detail::standsOffFor(World& w, ObjectId prop, PropAction action) {
    const Prop* p = w.get<Prop>(prop);
    if (!p || w.has<Blueprint>(prop)) return false;
    const PropInfo& info = propInfo(p->kind);
    if (info.airship || info.wheelbarrow || info.foundation || info.upperFloor) return false;
    switch (action) {
    // A job of the land work (land_work.h) is done from beside the prop too, but a road is dug standing on its tile
    case PropAction::Use: return info.use == PropUse::Resource || info.use == PropUse::Crafting || (landWorkable(w, prop) && !info.roadMark);
    case PropAction::Store:
    case PropAction::Deposit:
    case PropAction::Inventory: return hasStorage(info);
    case PropAction::Unlock: return w.has<Lock>(prop);
    default: return false;
    }
}

bool systems_detail::standsOnProp(World& w, ObjectId u, ObjectId prop) {
    const Transform* ut = w.get<Transform>(u);
    const Transform* pt = w.get<Transform>(prop);
    const Prop* p = w.get<Prop>(prop);
    if (!ut || !pt || !p || storeyOf(w, u) != storeyOf(w, prop)) return false;
    return outOfFootprint(propInfo(p->kind).foot, ut->x - pt->x, ut->z - pt->z, p->yaw) <= WORK_ON_PROP;
}

bool systems_detail::workSpot(World& w, const Terrain& t, ObjectId u, ObjectId prop, Vec2& out) {
    const Transform* ut = w.get<Transform>(u);
    const Transform* pt = w.get<Transform>(prop);
    const Prop* pp = w.get<Prop>(prop);
    if (!ut || !pt || !pp) return false;
    const PropInfo& info = propInfo(pp->kind);
    const Footprint& foot = info.foot;
    const int level = storeyOf(w, prop);
    const BuildingMap* bm = level > 0 ? &cachedBuildingMap(w) : nullptr;
    // A tile a unit can stand on, on the prop's floor
    auto open = [&](int x, int z) { return bm ? floorTileOpen(w, *bm, x, z, level) : t.walkable(x, z); };
    // Nothing closed from the prop's side to the spot, and no squeeze between two closed corners: not worked through a wall
    auto reachable = [&](float x, float z) {
        const float dx = x - pt->x, dz = z - pt->z;
        const int n = std::max(2, (int)std::ceil(std::sqrt(dx * dx + dz * dz) / 0.25f));
        int lx = tileOf(pt->x), lz = tileOf(pt->z);
        for (int i = 1; i <= n; ++i) {
            const float s = (float)i / (float)n;
            const float sx = pt->x + dx * s, sz = pt->z + dz * s;
            const int tx = tileOf(sx), tz = tileOf(sz);
            if (tx == lx && tz == lz) continue;
            if (!insideFootprint(foot, sx - pt->x, sz - pt->z, pp->yaw)) {
                if (!open(tx, tz)) return false;
                if (tx != lx && tz != lz && !open(lx, tz) && !open(tx, lz)) return false;
            }
            lx = tx;
            lz = tz;
        }
        return true;
    };
    // Another prop on the spot. A floor is ground to stand on, a door a way through; what moves, or hangs on a wall, is not in the way.
    static std::vector<ObjectId> near;
    const float widest = propIndex(w).widestReach + 0.5f;
    auto onOtherProp = [&](float x, float z) {
        propsNear(w, x, z, widest, near);
        for (ObjectId o : near) {
            if (o == prop) continue;
            const Prop* op = w.get<Prop>(o);
            const Transform* ot = w.get<Transform>(o);
            if (!op || !ot) continue;
            const PropInfo& oi = propInfo(op->kind);
            if (oi.airship || oi.wheelbarrow || oi.foundation || oi.upperFloor || oi.door || oi.wallDecor) continue;
            if (storeyOf(w, o) != level) continue;
            if (outOfFootprint(oi.foot, x - ot->x, z - ot->z, op->yaw) < WORK_ON_PROP) return true;
        }
        return false;
    };
    // The spots others hold: where they work from, or walk to work from, and where those with none stand working
    const float around = footprintReach(foot) + PROP_REACH + 1.0f;
    std::vector<Vec2> taken;
    for (ObjectId o : w.view<WorkPlace>()) {
        const WorkPlace* op = w.get<WorkPlace>(o);
        if (o == u || op->none || std::fabs(op->spot.x - pt->x) > around || std::fabs(op->spot.z - pt->z) > around) continue;
        taken.push_back(op->spot);
    }
    for (ObjectId o : w.view<Working, Transform>()) {
        if (o == u) continue;
        if (const WorkPlace* op = w.get<WorkPlace>(o); op && !op->none) continue;
        const Transform* ot = w.get<Transform>(o);
        if (std::fabs(ot->x - pt->x) > around || std::fabs(ot->z - pt->z) > around || storeyOf(w, o) != level) continue;
        taken.push_back(Vec2{ ot->x, ot->z });
    }
    // The tile in front of a prop that faces a way (its model's front is +z)
    const bool faces = !info.randomYaw;
    const float frontOut = (foot.radius > 0.0f ? foot.radius : foot.halfD) + 0.5f;
    const Vec2 front{ pt->x + std::sin(pp->yaw) * frontOut, pt->z + std::cos(pp->yaw) * frontOut };
    // On the ground, a spot on the unit's side of a wall before one it would have to go round to
    const bool ground = level == 0 && storeyOf(w, u) == 0;
    const int ux = tileOf(ut->x), uz = tileOf(ut->z);
    const int cx = tileOf(pt->x), cz = tileOf(pt->z);
    const int reach = (int)std::ceil(footprintReach(foot) + 2.0f);
    bool found = false;
    float best = 0.0f;
    for (int z = cz - reach; z <= cz + reach; ++z) {
        for (int x = cx - reach; x <= cx + reach; ++x) {
            const float sx = (float)x + 0.5f, sz = (float)z + 0.5f;
            const float dx = sx - pt->x, dz = sz - pt->z;
            if (dx * dx + dz * dz > PROP_REACH * PROP_REACH) continue;
            const float off = outOfFootprint(foot, dx, dz, pp->yaw);
            if (off < WORK_SPOT_MARGIN) continue;
            float score = std::hypot(sx - ut->x, sz - ut->z);
            if (faces && std::hypot(sx - front.x, sz - front.z) < 0.6f) score -= 10000.0f;
            else if (off >= 1.0f) score += 1000.0f;   // two tiles off: only with none beside it free
            if (ground && !t.connected(ux, uz, x, z)) score += 500.0f;
            if (found && score >= best) continue;
            if (!open(x, z) || !reachable(sx, sz) || onOtherProp(sx, sz)) continue;
            bool held = false;
            for (const Vec2& h : taken) {
                if (std::fabs(h.x - sx) < WORK_SPOT_HELD && std::fabs(h.z - sz) < WORK_SPOT_HELD) {
                    held = true;
                    break;
                }
            }
            if (held) continue;
            found = true;
            best = score;
            out = Vec2{ sx, sz };
        }
    }
    return found;
}

Vec2 systems_detail::workTarget(World& w, const Terrain& t, ObjectId u, ObjectId prop, PropAction action, WorkPlace& place) {
    place = WorkPlace{};
    const Transform* pt = w.get<Transform>(prop);
    if (!pt) return Vec2{ 0.0f, 0.0f };
    const Vec2 middle{ pt->x, pt->z };
    if (!standsOffFor(w, prop, action)) return middle;
    place.prop = prop;
    if (workSpot(w, t, u, prop, place.spot)) return place.spot;
    place.none = true;
    return middle;
}

bool systems_detail::cameToWork(World& w, ObjectId u, ObjectId prop, float reach) {
    const float gap = flatGap(w, u, prop);
    const WorkPlace* wp = w.get<WorkPlace>(u);
    if (!wp || wp->prop != prop || wp->none) return gap <= reach;
    if (gap > reach + WORK_SPOT_SLACK) return false;
    const Transform* ut = w.get<Transform>(u);
    if (std::hypot(ut->x - wp->spot.x, ut->z - wp->spot.z) <= WORK_SPOT_ARRIVE) return true;
    // Its walk is over near enough (others stood on the spot, or it could not get onto it): it works from there
    const SoloMove* so = w.get<SoloMove>(u);
    return !(so && (so->held || so->next < so->waypoints.size())) && !w.has<Route>(u) && !w.has<Climbing>(u);
}

void issuePropOrder(World& w, Terrain& t, const std::vector<ObjectId>& units, ObjectId prop, PropAction action) {
    const Transform* pt = w.get<Transform>(prop);
    if (!pt || !w.has<Prop>(prop)) return;
    for (ObjectId u : units) {
        if (!w.has<Commandable>(u) || !w.get<Transform>(u)) continue;
        if (w.has<PlayingDead>(u)) breakFree(w, u);
        if (outCold(w, u) || w.has<Carried>(u)) continue;
        if (lockedIn(w, u)) {
            if (action == PropAction::Unlock && occupiedProp(w, u) == prop) w.add(u, PropOrder{ prop, action });
            continue;
        }
        // Up the outside of a Perimeter Wall: to its foot, if the unit has a way there
        Vec2 wallBase{ 0.0f, 0.0f };
        if (action == PropAction::ClimbWall && !wallFoot(w, t, u, prop, wallBase)) continue;
        clearOrders(w, u);
        // Climbing: to the foot of the ladder or stairs, or down from their head, on the floor the unit is on. Working, harvesting,
        // picking a lock or using a store: to the work spot beside the prop.
        const bool down = action == PropAction::Climb && storeyOf(w, u) == storeyOf(w, prop) + 1;
        WorkPlace place;
        Vec2 to{ pt->x, pt->z };
        if (action == PropAction::Climb) {
            to = climbFoot(w, prop);
            if (down) climbTop(w, prop, to);
        } else if (action == PropAction::ClimbWall) {
            to = wallBase;
        } else {
            to = workTarget(w, t, u, prop, action, place);
        }
        walkSolo(w, t, u, to, down ? storeyOf(w, u) : storeyOf(w, prop));
        w.add(u, PropOrder{ prop, action });
        if (place.prop != NO_OBJECT) w.add(u, place);
    }
}

std::vector<PropArrival> propOrderSystem(World& w, Terrain& t) {
    std::vector<PropArrival> out;
    // A work spot is held while the unit is on its way to do something at the prop, works it, or is on an Auto-Craft trip to it
    for (ObjectId u : w.view<WorkPlace>()) {
        const ObjectId prop = w.get<WorkPlace>(u)->prop;
        const PropOrder* po = w.get<PropOrder>(u);
        const Working* wk = w.get<Working>(u);
        const CraftJob* cj = w.get<CraftJob>(u);
        if ((po && po->prop == prop) || (wk && wk->prop == prop) || (cj && (cj->prop == prop || cj->source == prop))) continue;
        w.remove<WorkPlace>(u);
    }
    // One found working from inside its prop (a game opened, or a start no walk came before) is given a spot, which steering takes it to
    for (ObjectId u : w.view<Working, Transform>()) {
        if (w.has<WorkPlace>(u) || w.has<SoloMove>(u) || w.has<Occupying>(u)) continue;
        const Working* wk = w.get<Working>(u);
        const ObjectId prop = wk->prop;
        if (!standsOffFor(w, prop, wk->unlocking ? PropAction::Unlock : PropAction::Use) || !standsOnProp(w, u, prop)) continue;
        WorkPlace place{ prop };
        place.none = !workSpot(w, t, u, prop, place.spot);
        w.add(u, place);
    }
    for (ObjectId u : w.view<PropOrder, Transform>()) {
        // An earlier unit's order this pass (a prop broken, a unit freed or killed) may have taken this one's order off already
        const PropOrder* order = w.get<PropOrder>(u);
        if (!order) continue;
        const ObjectId prop = order->prop;
        const Transform* pt = w.get<Transform>(prop);
        if (!pt || !w.has<Prop>(prop)) {
            w.remove<PropOrder>(u);
            w.remove<SoloMove>(u);
            continue;
        }
        const bool climbing = w.get<PropOrder>(u)->action == PropAction::Climb;
        const Transform* utr = w.get<Transform>(u);
        bool climbReach = false;
        if (climbing && utr) {
            Vec2 spot = climbFoot(w, prop);
            if (storeyOf(w, u) == storeyOf(w, prop) + 1) climbTop(w, prop, spot);
            const SoloMove* so = w.get<SoloMove>(u);
            const bool stopped = !so || so->next >= so->waypoints.size();
            climbReach = atClimbSpot(w, u, prop) && (stopped || std::hypot(utr->x - spot.x, utr->z - spot.z) <= 0.9f);
        }
        if (climbing ? climbReach : cameToWork(w, u, prop, PROP_REACH)) {
            const PropAction action = w.get<PropOrder>(u)->action;
            const bool automatic = w.get<PropOrder>(u)->automatic;
            w.remove<PropOrder>(u);
            w.remove<SoloMove>(u);
            // Its walk ended off its work spot: steering takes it the rest of the way while it works, unless there is no straight way
            // there (it could not get onto it), when it works from where it got to
            if (WorkPlace* wp = w.get<WorkPlace>(u); wp && wp->prop == prop && !wp->none) {
                const Transform* at = w.get<Transform>(u);
                const float off = std::hypot(at->x - wp->spot.x, at->z - wp->spot.z);
                const bool straight = storeyOf(w, u) > 0 ? off <= 1.0f : t.lineClear(Vec2{ at->x, at->z }, wp->spot);
                if (off > WORK_SPOT_SLACK && !straight) wp->none = true;
            }
            if (action == PropAction::Store) {
                if (!lockShutFor(w, prop, u)) storeCarried(w, u, prop, 0, automatic);
                continue;
            }
            if (action == PropAction::Deposit) {
                if (!lockShutFor(w, prop, u)) depositAll(w, u, prop);
                continue;
            }
            if (action == PropAction::Climb) {
                if (!startClimb(w, t, u, prop)) queueLog(w, langf("MISC_CANT_CLIMB", { nameOf(w, u) }), LogKind::Other, npcOnly(w, u));
                continue;
            }
            if (action == PropAction::ClimbWall) {
                if (!startWallClimb(w, t, u, prop)) queueLog(w, langf("MISC_CANT_CLIMB_WALL", { nameOf(w, u) }), LogKind::Other, npcOnly(w, u));
                continue;
            }
            if (action == PropAction::Destroy) {
                const PropKind broken = w.get<Prop>(prop)->kind;
                if (breakableKind(broken) && !w.has<Blueprint>(prop)) {
                    // Another faction's prop, broken by one of yours: it costs you with them, as the Destroy tool does
                    const Owner* own = destroyedByHand(broken) ? nullptr : w.get<Owner>(prop);
                    const int owner = own ? own->faction : -1;
                    queueSoundFrom(w, Sfx::Drop, prop);
                    queueLog(w, langf("MISC_BREAKS", { nameOf(w, u), lang(propInfo(broken).nameKey) }), LogKind::Other, npcOnly(w, u));
                    destroyBuilding(w, prop);
                    if (owner >= 0 && owner != FACTION_PLAYER && !isMobFaction(owner) && factionOf(w, u) == FACTION_PLAYER) {
                        changePlayerReputation(w, owner, -REP_DESTROY_PENALTY);
                    }
                }
                continue;
            }
            PropArrival a;
            a.unit = u;
            a.prop = prop;
            a.action = action;
            a.automatic = automatic;
            const PropInfo& info = propInfo(w.get<Prop>(prop)->kind);
            const Lock* lock = w.get<Lock>(prop);
            if (action == PropAction::Evacuate) {
                const ObjectId inside = propOccupant(w, prop);
                if (lockShutFor(w, prop, u)) {
                    a.locked = true;
                } else if (inside != NO_OBJECT && inside != u) {
                    endPropTasks(w, inside);
                    stepOffProp(w, t, inside, prop);
                    w.add(inside, OccupyBan{ EVACUATE_OCCUPY_BAN_SECONDS });
                    a.started = true;
                    queueSoundFrom(w, Sfx::PutDown, prop);
                    queueLog(w, langf("MISC_EVACUATES", { nameOf(w, u), nameOf(w, inside), lang(info.nameKey) }), LogKind::Other, npcOnly(w, u, inside));
                }
                out.push_back(a);
                continue;
            }
            if (action == PropAction::Lock) {
                if (Lock* lk = w.get<Lock>(prop); lk && !lk->locked && !w.has<Mob>(u)) {
                    lk->locked = true;
                    if (lk->faction < 0) {
                        const Faction* f = w.get<Faction>(u);
                        lk->faction = f ? f->id : FACTION_PLAYER;
                    }
                    a.started = true;
                    queueSoundFrom(w, Sfx::LockedIn, prop);
                    queueLog(w, langf("MISC_LOCKS", { nameOf(w, u), lang(info.nameKey) }), LogKind::Other, npcOnly(w, u));
                    const ObjectId inside = propOccupant(w, prop);
                    if (inside != NO_OBJECT && lockedIn(w, inside)) {
                        queueLog(w, langf("MISC_LOCKED_IN", { nameOf(w, inside), lang(info.nameKey) }), LogKind::Other, npcOnly(w, inside));
                    }
                }
                out.push_back(a);
                continue;
            }
            if (action == PropAction::Unlock && lock && lock->locked && !lockShutFor(w, prop, u) && !w.has<Mob>(u)) {
                w.get<Lock>(prop)->locked = false;
                w.get<Lock>(prop)->pickFailed = false;   // opened with a key: it may be picked again once locked
                a.started = true;
                queueSoundFrom(w, Sfx::Unlocked, prop);
                queueLog(w, langf("MISC_UNLOCKS", { nameOf(w, u), lang(info.nameKey) }), LogKind::Other, npcOnly(w, u));
                out.push_back(a);
                continue;
            }
            if (action == PropAction::Unlock) {
                a.craft = tryStartUnlock(w, u, prop);
                a.started = a.craft == WorkStart::Started;
                out.push_back(a);
                continue;
            }
            if (lockShutFor(w, prop, u)) {
                a.locked = true;
                out.push_back(a);
                continue;
            }
            if (action == PropAction::Place && propInfo(w.get<Prop>(prop)->kind).burnsCorpses) {
                const Carrying* cr = w.get<Carrying>(u);
                if (cr && w.has<Corpse>(cr->unit)) {
                    const ObjectId corpse = cr->unit;
                    const Transform at = *pt;
                    queueLog(w, langf("MISC_PLACES_IN", { nameOf(w, u), nameOf(w, corpse), lang(info.nameKey) }), LogKind::Other, npcOnly(w, u, corpse));
                    queueSoundFrom(w, Sfx::Drop, prop);
                    const std::vector<ItemStack> belongings = unitBelongings(w, corpse);
                    w.remove<Carrying>(u);
                    w.destroy(corpse);
                    dropStacks(w, at, belongings, storeyOf(w, prop));
                    a.placed = true;
                    a.started = true;
                }
                out.push_back(a);
                continue;
            }
            if (action == PropAction::Inventory) {
                if (hasStorage(info) && !w.has<Blueprint>(prop)) out.push_back(a);
                continue;
            }
            // A spent Ore or Crystal fed Stone, a Road Mark dug (land_work.h): props with no use of their own, worked as a job
            if (action == PropAction::Use && (info.use == PropUse::None || info.use == PropUse::Storage) && landWorkable(w, prop)) {
                a.craft = tryStartWork(w, u, prop);
                a.started = a.craft == WorkStart::Started;
                a.taken = a.craft == WorkStart::Full;
                out.push_back(a);
                continue;
            }
            switch (info.use) {
            case PropUse::Storage:
                break;
            case PropUse::Occupy: {
                if (action == PropAction::Place) {
                    const Carrying* cr = w.get<Carrying>(u);
                    if (!cr) break;
                    const ObjectId carried = cr->unit;
                    const ObjectId occupant = propOccupant(w, prop);
                    if (w.has<Corpse>(carried)) {
                        a.corpse = true;
                    } else if (info.taming && !w.has<Mob>(carried)) {
                        a.notAnimal = true;
                    } else if (propInTheWay(w, u, prop)) {
                        a.unreachable = true;
                    } else if (occupant != NO_OBJECT && occupantCount(w, prop) >= occupyCapacity(w, prop)) {
                        a.taken = true;
                    } else if (Transform* ct = w.get<Transform>(carried)) {
                        w.remove<Carrying>(u);
                        w.remove<Carried>(carried);
                        w.remove<PlayingDead>(carried);
                        ct->x = pt->x;
                        ct->y = pt->y;
                        ct->z = pt->z;
                        w.remove<IdleSpot>(carried);
                        w.add(carried, Occupying{ prop });
                        a.placed = true;
                        a.started = true;
                        queueSoundFrom(w, w.has<Lock>(prop) ? Sfx::LockedIn : Sfx::Occupy, prop);
                        queueLog(w, langf("MISC_PLACES_IN", { nameOf(w, u), nameOf(w, carried), lang(info.nameKey) }), LogKind::Other, npcOnly(w, u, carried));
                        if (Lock* lk = w.get<Lock>(prop)) {
                            lk->locked = true;
                            queueLog(w, langf("MISC_LOCKED_IN", { nameOf(w, carried), lang(info.nameKey) }), LogKind::Other, npcOnly(w, carried));
                        }
                    }
                    break;
                }
                if (w.has<OccupyBan>(u)) {
                    a.occupyBanned = true;
                    break;
                }
                // A Wheelbarrow is taken hold of, and goes where its pusher walks
                if (isWheelbarrow(w, prop)) {
                    if (barrowOf(w, u) == prop) break;
                    if (startPushing(w, u, prop)) {
                        a.started = true;
                        queueSoundFrom(w, Sfx::Occupy, prop);
                    } else {
                        a.taken = true;
                    }
                    break;
                }
                // Getting on an Airship takes a while, and there must still be room once it is done
                if (isAirship(w, prop)) {
                    if (airshipOf(w, u) == prop) break;
                    if (startBoarding(w, u, prop)) a.started = true;
                    else a.taken = true;
                    break;
                }
                const ObjectId occupant = propOccupant(w, prop);
                if (propInTheWay(w, u, prop)) {
                    a.unreachable = true;
                } else if (occupant != NO_OBJECT && occupant != u && w.get<Occupying>(u) == nullptr &&
                           occupantCount(w, prop) >= occupyCapacity(w, prop)) {
                    a.taken = true;
                } else {
                    const bool newOccupant = occupant != u;
                    Transform* ut = w.get<Transform>(u);
                    ut->x = pt->x;
                    ut->y = pt->y;
                    ut->z = pt->z;
                    if (w.has<Carrying>(u)) putDown(w, u);
                    w.remove<IdleSpot>(u);
                    w.add(u, Occupying{ prop });
                    a.started = true;
                    queueSoundFrom(w, w.has<Lock>(prop) && newOccupant ? Sfx::LockedIn : Sfx::Occupy, prop);
                    if (Lock* lk = newOccupant ? w.get<Lock>(prop) : nullptr) {
                        lk->locked = true;
                        queueLog(w, langf("MISC_LOCKED_IN", { nameOf(w, u), lang(info.nameKey) }), LogKind::Other, npcOnly(w, u));
                    }
                }
                break;
            }
            case PropUse::Resource:
                if (w.has<Mob>(u)) break;
                if (workersAt(w, prop) >= info.workers) {
                    a.taken = true;
                } else {
                    w.add(u, Working{ prop });
                    a.started = true;
                }
                break;
            case PropUse::Crafting:
                a.craft = tryStartWork(w, u, prop);
                a.started = a.craft == WorkStart::Started;
                a.taken = a.craft == WorkStart::Full;
                break;
            case PropUse::PassiveCrafting:
            case PropUse::None:
                break;
            }
            if (info.use != PropUse::None && info.use != PropUse::Storage && info.use != PropUse::PassiveCrafting) out.push_back(a);
            continue;
        }
        const SoloMove* so = w.get<SoloMove>(u);
        if (!so || so->next >= so->waypoints.size()) {
            noteTaskFailed(w, u, propDisplayName(w, prop));   // stopped short of the prop
            w.remove<PropOrder>(u);
            w.remove<SoloMove>(u);
        }
    }

    std::vector<ObjectId> lying = w.view<Occupying, Transform>();
    std::sort(lying.begin(), lying.end());
    std::vector<ObjectId> bedsTaken;
    for (ObjectId u : lying) {
        const ObjectId bed = w.get<Occupying>(u)->prop;
        const Transform* pt = w.get<Transform>(bed);
        const Prop* bp = w.get<Prop>(bed);
        if (!pt || !bp || propInfo(bp->kind).use != PropUse::Occupy || w.has<Carried>(u) ||
            std::find(bedsTaken.begin(), bedsTaken.end(), bed) != bedsTaken.end()) {
            w.remove<Occupying>(u);
            continue;
        }
        bedsTaken.push_back(bed);
        Transform* ut = w.get<Transform>(u);
        ut->x = pt->x;
        ut->y = pt->y;
        ut->z = pt->z;
    }
    return out;
}

std::vector<WorkGain> workSystem(World& w, double gameSeconds, Rng& rng) {
    std::vector<WorkGain> gains;
    std::map<ObjectId, std::vector<ObjectId>> workersOf;
    for (ObjectId u : w.view<Working, Transform>()) {
        const Working* wk = w.get<Working>(u);
        const ObjectId prop = wk->prop;
        const bool shut = lockShutFor(w, prop, u);
        const bool valid = wk->unlocking ? shut : ((isWorkProp(useOf(w, prop)) || landWorkable(w, prop)) && !shut);
        if (!valid) {
            w.remove<Working>(u);
            continue;
        }
        if (const Needs* n = w.get<Needs>(u); n && n->hp <= 0) {
            w.remove<Working>(u);
            continue;
        }
        if (flatGap(w, u, prop) > PROP_REACH + 0.5f) continue;
        workersOf[prop].push_back(u);
    }
    for (ObjectId e : w.view<PropWork>()) w.get<PropWork>(e)->workers = 0;

    for (auto& [prop, workers] : workersOf) {
        std::sort(workers.begin(), workers.end());
        const PropKind propKind = w.get<Prop>(prop)->kind;
        auto addGain = [&](WorkGain g) {
            g.propKind = idx(propKind);
            gains.push_back(g);
        };
        const PropInfo& info = propInfo(w.get<Prop>(prop)->kind);
        if (w.get<Working>(workers[0])->unlocking) {
            PropWork& pw = w.has<PropWork>(prop) ? *w.get<PropWork>(prop) : w.add(prop, PropWork{});
            pw.workers = (int)workers.size();
            double perHour = 0.0;
            for (ObjectId u : workers) {
                perHour += 1.0 / (LOCKPICK_SHARE * workHoursFor(levelOf(statsOf(w, u), StatId::Lockpicking)));
            }
            // An Advanced Crafting prop's batch takes its recipe's hours
        if (info.advanced) {
            const CraftOrder* order = w.get<CraftOrder>(prop);
            const double hours = order && order->recipe >= 0 && order->recipe < (int)recipes().size() ? recipes()[(size_t)order->recipe].hours : 1.0;
            perHour /= std::max(0.05, hours);
        }
        pw.progress += gameSeconds / 3600.0 * perHour;
            Lock* lock = w.get<Lock>(prop);
            while (pw.progress >= 1.0 && lock->locked) {
                pw.progress -= 1.0;
                ++pw.made;
                const ObjectId picker = workers[pw.turn % workers.size()];
                ++pw.turn;
                const int level = levelOf(statsOf(w, picker), StatId::Lockpicking);
                if ((double)rng.unit() < lockpickChance(level, lock->level)) {
                    lock->locked = false;
                    if (info.perimeter && !info.solid) {
                        // A gate picked open frees the ground under it
                        int gx0 = 0, gz0 = 0, gx1 = 0, gz1 = 0;
                        pieceTiles(w, prop, gx0, gz0, gx1, gz1);
                        buildingTilesChanged(w, gx0, gz0, gx1, gz1);
                    }
                    addGain(WorkGain{ picker, 0, WorkGain::Kind::Unlocked });
                    queueLog(w, langf("MISC_UNLOCKS", { nameOf(w, picker), lang(info.nameKey) }), LogKind::Other, npcOnly(w, picker));
                    grantXp(w, picker, StatId::Lockpicking, LOCKPICK_XP_SUCCESS, "MISC_REASON_LOCKPICKING");
                } else {
                    // One try: it stays shut to picking until a key opens it or it is broken
                    lock->pickFailed = true;
                    for (ObjectId u : workers) w.remove<Working>(u);
                    addGain(WorkGain{ picker, 0, WorkGain::Kind::LockpickFailed });
                    grantXp(w, picker, StatId::Lockpicking, LOCKPICK_XP_FAIL, "MISC_REASON_LOCKPICKING");
                }
            }
            if (!lock->locked) {
                for (ObjectId u : workers) w.remove<Working>(u);
                pw.progress = 0.0;
                pw.workers = 0;
            }
            continue;
        }
        // A job of the land work meant here (dig up, load, feed Stone, dig a road): land_work.h does it
        if (landJobWork(w, prop, workers, gameSeconds)) continue;
        if (propInfo(propKind).fellable && w.has<FellMark>(prop)) {
            // A tree marked to clear away (felling.h) is chopped down to a stump, not harvested
            PropWork& pw = w.has<PropWork>(prop) ? *w.get<PropWork>(prop) : w.add(prop, PropWork{});
            pw.workers = (int)workers.size();
            double hands = 0.0;
            // A tree felled on your order goes at a Hatchet's pace, or very slowly by hand (land_work.h); one cleared from a
            // build's way, or by an NPC faction, at the plain pace unless a Hatchet speeds it
            const FellMark* fm = w.get<FellMark>(prop);
            const bool ordered = fm->faction == FACTION_PLAYER && !fm->inWay;
            for (ObjectId u : workers) hands += ordered ? toolOrBareSpeed(w, u, ToolKind::Hatchet) : toolWorkFactor(w, u, propKind, StatId::Woodcutting);
            pw.progress += gameSeconds / 3600.0 * hands / FELL_HOURS;
            if (pw.progress >= 1.0) fellTree(w, prop, workers);
            continue;
        }
        if (propInfo(propKind).debris) {
            PropWork& pw = w.has<PropWork>(prop) ? *w.get<PropWork>(prop) : w.add(prop, PropWork{});
            pw.workers = (int)workers.size();
            double hands = 0.0;
            for (ObjectId u : workers) hands += toolWorkFactor(w, u, propKind, StatId::Strength);   // a Shovel on a Stump
            pw.progress += gameSeconds / 3600.0 * hands / DEBRIS_CLEAR_HOURS;
            if (pw.progress >= 1.0) {
                for (ObjectId u : workers) {
                    w.remove<Working>(u);
                    grantXp(w, u, StatId::Strength, DEBRIS_CLEAR_XP, w.has<Commandable>(u) ? "MISC_REASON_CLEARING" : nullptr);
                }
                if (w.has<Commandable>(workers[0])) queueLog(w, langf("MISC_CLEARS_DEBRIS", { nameOf(w, workers[0]) }), LogKind::Other, LogWho(false, workers[0]));
                queueSoundFrom(w, Sfx::Drop, prop);
                breakBuilding(w, prop);
            }
            continue;
        }
        const bool crafting = info.use == PropUse::Crafting;
        auto stopAll = [&]() {
            stopWorkersAt(w, prop);
            workers.clear();
        };
        if (crafting && craftStateOf(w, prop) != CraftState::Ready) {
            stopAll();
            continue;
        }
        PropWork& pw = w.has<PropWork>(prop) ? *w.get<PropWork>(prop) : w.add(prop, PropWork{});
        pw.workers = (int)workers.size();

        double perHour = 0.0;
        for (ObjectId u : workers) {
            perHour += propInfo(w.get<Prop>(prop)->kind).speed / workHoursFor(levelOf(statsOf(w, u), info.stat)) *
                       restedWorkFactor(w.get<Needs>(u)) * (crafting ? 1.0f : toolWorkFactor(w, u, propKind, info.stat));
        }
        pw.progress += gameSeconds / 3600.0 * perHour;

        bool ranOut = false;   // a node with runs_out gave its last (land_work.h)
        while (pw.progress >= 1.0 && !workers.empty() && !ranOut) {
            if (info.advanced) {
                // One batch into its output, and no more until that is carried out
                const ObjectId maker = workers[pw.turn % workers.size()];
                finishCraft(w, prop, maker);
                grantXp(w, maker, info.stat, WORK_XP_PER_ITEM, "MISC_REASON_CRAFTING");
                queueSoundFrom(w, Sfx::ItemMove, prop);
                pw.progress = 0.0;
                ++pw.made;
                ++pw.turn;
                stopAll();
                break;
            }
            if (crafting) {
                int inItem = 0, outItem = info.item;
                if (info.input != 0) {
                    outItem = 0;
                    if (const Storage* st = w.get<Storage>(prop)) {
                        for (const ItemStack& stack : st->slots) {
                            if (stack.count <= 0) continue;
                            if (const int made = recipeOutput(w.get<Prop>(prop)->kind, stack.item); made > 0) {
                                inItem = stack.item;
                                outItem = made;
                                break;
                            }
                        }
                    }
                }
                const std::string outName = itemNameOf(outItem);
                if (craftStateOf(w, prop) != CraftState::Ready) {
                    stopAll();
                    break;
                }
                ObjectId got = outItem <= 0 ? workers[pw.turn % workers.size()] : NO_OBJECT;
                for (size_t k = 0; k < workers.size() && got == NO_OBJECT; ++k) {
                    const ObjectId cand = workers[(pw.turn + k) % workers.size()];
                    const Inventory* inv = w.get<Inventory>(cand);
                    if (inv && slotsCanTake(inv->slots.data(), INVENTORY_SLOTS, outItem, 1)) got = cand;
                }
                if (got == NO_OBJECT) {
                    for (ObjectId u : workers) {
                        queueLog(w, langf("MISC_GATHER_NO_ROOM", { nameOf(w, u), outName }), LogKind::Other, npcOnly(w, u));
                        w.remove<Working>(u);
                    }
                    workers.clear();
                    pw.progress = 1.0;
                    break;
                }
                if (info.input != 0) {
                    Storage* st = w.get<Storage>(prop);
                    if (!st || inItem <= 0 || !takeOne(st->slots.data(), (int)st->slots.size(), inItem)) {
                        stopAll();
                        break;
                    }
                    queueItemMove(w, prop, NO_OBJECT, inItem, 1);
                }
                pw.progress -= 1.0;
                ++pw.made;
                ++pw.turn;
                if (outItem > 0) {
                    giveOrDrop(w, got, outItem, 1);
                    addGain(WorkGain{ got, outItem });
                    queueLog(w, langf("MISC_CRAFTS", { nameOf(w, got), outName }), LogKind::Pickup, npcOnly(w, got));
                    grantXp(w, got, info.stat, WORK_XP_PER_ITEM, "MISC_REASON_CRAFTING");
                } else {
                    addGain(WorkGain{ got, idx(info.stat), WorkGain::Kind::Trained, WORK_XP_PER_ITEM });
                    grantXp(w, got, info.stat, WORK_XP_PER_ITEM, "MISC_REASON_TRAINING");
                }
                if (craftStateOf(w, prop) != CraftState::Ready) {
                    stopAll();
                    break;
                }
                continue;
            }
            pw.progress -= 1.0;
            ++pw.made;
            const size_t pick = pw.turn % workers.size();
            ++pw.turn;
            const ObjectId got = workers[pick];
            int gives = info.item;
            if (info.altItem > 0 && info.altOneIn > 0 && rng.range(1, info.altOneIn) == 1) gives = info.altItem;
            const std::string itemName = itemNameOf(gives);
            Inventory* inv = w.get<Inventory>(got);
            if (inv && addToInventory(*inv, gives, 1) == 0) {
                const bool yours = w.has<Commandable>(got);
                if (yours) {
                    addGain(WorkGain{ got, gives });
                    queueLog(w, langf("MISC_GATHERS", { nameOf(w, got), itemName }), LogKind::Pickup, npcOnly(w, got));
                }
                grantXp(w, got, info.stat, WORK_XP_PER_ITEM, yours ? "MISC_REASON_GATHERING" : nullptr);
                ranOut = nodeGaveItem(w, prop);
            } else {
                if (const Transform* ut = w.get<Transform>(got)) {
                    spawnGroundItem(w, Transform{ ut->x, ut->y, ut->z }, gives, 1, storeyOf(w, got));
                }
                queueLog(w, langf("MISC_GATHER_NO_ROOM", { nameOf(w, got), itemName }), LogKind::Drop, npcOnly(w, got));
                queueUnitLabel(w, got, itemLossLabel(1, itemName), true);
                queueSoundFrom(w, Sfx::Drop, got);
                w.remove<Working>(got);
                workers.erase(workers.begin() + (long)pick);
            }
        }
        pw.workers = (int)workers.size();
        if (workers.empty() && !crafting) pw.progress = std::min(pw.progress, 0.999);
        if (ranOut) {
            for (ObjectId u : workers) w.remove<Working>(u);
            runOutNode(w, prop);
        }
    }
    return gains;
}

bool keptOnHand(World& w, ObjectId unit, int item) {
    if (item <= 0) return false;
    if (isBombItem(item)) return true;
    const Equipment* q = w.get<Equipment>(unit);
    const RangedProfile* rp = q ? rangedProfileOf(q->items[GearSlot::MainHand]) : nullptr;
    const ItemDef* d = rp && rp->ammoTag && *rp->ammoTag ? findItem(item) : nullptr;
    return d && hasTag(*d, rp->ammoTag);
}

int storeCarried(World& w, ObjectId unit, ObjectId prop, int item, bool automatic) {
    Inventory* inv = w.get<Inventory>(unit);
    Storage* st = w.get<Storage>(prop);
    const Prop* p = w.get<Prop>(prop);
    if (!inv || !st || !p) return 0;
    int moved = 0;
    int movedItem = 0;
    for (ItemStack& s : inv->slots) {
        if (s.item <= 0 || s.count <= 0) continue;
        if (item != 0 && s.item != item) continue;
        if (!propTakesItem(w, prop, s.item) || (automatic && keptOnHand(w, unit, s.item))) continue;
        const int left = addToStore(*st, s.item, s.count);
        queueItemMove(w, unit, prop, s.item, s.count - left);
        moved += s.count - left;
        if (s.count - left > 0) movedItem = s.item;
        s.count = left;
        if (left <= 0) s = ItemStack{};
    }
    if (moved > 0) {
        propStorageChanged(w, prop);
        if (w.has<Commandable>(unit)) {
            queueLog(w, langf("MISC_AUTO_HAUL_STORES", { nameOf(w, unit), std::to_string(moved), itemNameOf(movedItem),
                                                    propDisplayName(w, prop) }), LogKind::Pickup, npcOnly(w, unit));
        }
    }
    return moved;
}

namespace {
// The stacks Deposit all puts in the store: what the unit carries but keeps on hand, then what is in the Wheelbarrow or Wagon it
// holds (not when that is the store itself), each only if the store takes it
template <class F>
void depositSources(World& w, ObjectId unit, ObjectId prop, F&& each) {
    if (Inventory* inv = w.get<Inventory>(unit)) {
        for (ItemStack& s : inv->slots) {
            if (s.item > 0 && s.count > 0 && !keptOnHand(w, unit, s.item) && propTakesItem(w, prop, s.item)) each(s, unit);
        }
    }
    const ObjectId barrow = barrowOf(w, unit);
    Storage* bs = barrow != NO_OBJECT && barrow != prop ? w.get<Storage>(barrow) : nullptr;
    if (!bs) return;
    for (ItemStack& s : bs->slots) {
        if (s.item > 0 && s.count > 0 && propTakesItem(w, prop, s.item)) each(s, barrow);
    }
}
}

int depositableCount(World& w, ObjectId unit, ObjectId prop) {
    int n = 0;
    depositSources(w, unit, prop, [&](ItemStack& s, ObjectId) { n += s.count; });
    return n;
}

int depositAll(World& w, ObjectId unit, ObjectId prop) {
    Storage* st = w.get<Storage>(prop);
    if (!st || !w.has<Prop>(prop)) return 0;
    int moved = 0;
    ObjectId emptied = NO_OBJECT;   // the Wagon, when anything came out of it
    depositSources(w, unit, prop, [&](ItemStack& s, ObjectId from) {
        const int left = addToStore(*st, s.item, s.count);
        if (left >= s.count) return;
        queueItemMove(w, from, prop, s.item, s.count - left);
        moved += s.count - left;
        if (from != unit) emptied = from;
        s.count = left;
        if (left <= 0) s = ItemStack{};
    });
    if (emptied != NO_OBJECT) propStorageChanged(w, emptied);
    if (moved > 0) {
        propStorageChanged(w, prop);
        queueSoundFrom(w, Sfx::PutDown, prop);
    }
    if (w.has<Commandable>(unit)) {
        queueLog(w, moved > 0 ? langf("MISC_DEPOSITS", { nameOf(w, unit), std::to_string(moved), propDisplayName(w, prop) })
                              : langf("MISC_DEPOSIT_NO_ROOM", { nameOf(w, unit), propDisplayName(w, prop) }),
                 LogKind::Pickup, npcOnly(w, unit));
    }
    return moved;
}

WorkStart tryStartWork(World& w, ObjectId unit, ObjectId prop) {
    const Prop* p = w.get<Prop>(prop);
    if (!p || !(isWorkProp(propInfo(p->kind).use) || landWorkable(w, prop)) || !w.get<Transform>(unit)) return WorkStart::TooFar;
    if (w.has<Mob>(unit)) return WorkStart::TooFar;
    if (const Working* wk = w.get<Working>(unit); wk && wk->prop == prop) return WorkStart::Started;
    if (flatGap(w, unit, prop) > STORAGE_CLOSE_RANGE) return WorkStart::TooFar;
    if (const Needs* n = w.get<Needs>(unit); n && n->hp <= 0) return WorkStart::TooFar;
    if (lockShutFor(w, prop, unit)) return WorkStart::Locked;
    if (lockedIn(w, unit)) return WorkStart::Locked;
    if (workersAt(w, prop) >= propInfo(p->kind).workers) return WorkStart::Full;
    if (propInfo(p->kind).use == PropUse::Crafting) {
        const CraftState cs = craftStateOf(w, prop);
        if (cs == CraftState::NoInput) return WorkStart::NoInput;
    }
    // The spot it came to work from stays its own while it works
    const WorkPlace* wp = w.get<WorkPlace>(unit);
    const WorkPlace place = wp && wp->prop == prop ? *wp : WorkPlace{};
    clearOrders(w, unit);
    w.add(unit, Working{ prop });
    if (place.prop != NO_OBJECT) w.add(unit, place);
    return WorkStart::Started;
}

WorkStart tryStartUnlock(World& w, ObjectId unit, ObjectId prop) {
    const Lock* lock = w.get<Lock>(prop);
    if (!lock || !w.has<Prop>(prop) || !w.get<Transform>(unit)) return WorkStart::NotLocked;
    if (w.has<Mob>(unit)) return WorkStart::SkillTooLow;
    if (!lockShutFor(w, prop, unit)) return WorkStart::NotLocked;
    if (const Working* wk = w.get<Working>(unit); wk && wk->prop == prop && wk->unlocking) return WorkStart::Started;
    if (flatGap(w, unit, prop) > STORAGE_CLOSE_RANGE) return WorkStart::TooFar;
    if (const Needs* n = w.get<Needs>(unit); n && n->hp <= 0) return WorkStart::TooFar;
    if (lock->pickFailed) return WorkStart::PickFailed;   // one try a lock (anyone may make it, whatever their level)
    if (w.resource<NoLockpicking>().factions.count(factionOf(w, unit))) return WorkStart::SkillTooLow;   // Raid Mode: Bombs only
    if (workersAt(w, prop) >= 1) return WorkStart::Full;
    const bool inside = occupiedProp(w, unit) == prop;
    if (!inside && lockedIn(w, unit)) return WorkStart::Locked;
    leaveSquad(w, unit);
    w.remove<SoloMove>(unit);
    cancelPickup(w, unit);
    w.remove<AttackOrder>(unit);
    w.remove<TalkOrder>(unit);
    if (const Faction* f = w.get<Faction>(unit); (!f || f->id == FACTION_PLAYER) && lock->faction >= 0 &&
                                                 lock->faction != FACTION_PLAYER) {
        const int now = changePlayerReputation(w, lock->faction, -REP_LOCKPICK_PENALTY);
        queueLog(w, langf("MISC_REPUTATION_DROPS", { factionName(lock->faction), std::to_string(REP_LOCKPICK_PENALTY),
                                                  std::to_string(now) }), LogKind::Other);
    }
    const WorkPlace* wp = w.get<WorkPlace>(unit);
    const WorkPlace place = wp && wp->prop == prop ? *wp : WorkPlace{};
    if (inside) {
        w.remove<PropOrder>(unit);
        w.remove<Working>(unit);
        w.remove<FollowOrder>(unit);
        w.remove<DefendOrder>(unit);
    } else {
        endPropTasks(w, unit);
    }
    w.add(unit, Working{ prop, true });
    if (place.prop != NO_OBJECT && !inside) w.add(unit, place);
    return WorkStart::Started;
}

void propStorageChanged(World& w, ObjectId prop) {
    const Prop* p = w.get<Prop>(prop);
    if (!p || propInfo(p->kind).use != PropUse::Crafting) return;
    if (craftStateOf(w, prop) != CraftState::Ready) stopWorkersAt(w, prop);
}

bool inputMatches(const PropInfo& info, int item) {
    if (item <= 0) return false;
    return info.input == INPUT_BONES ? isBones(item) : item == info.input;
}

bool propAcceptsItem(PropKind kind, int item) {
    const PropInfo& info = propInfo(kind);
    if (item <= 0) return false;
    if (info.claimsLand && isBones(item)) return true;   // kept for the Ghosts
    if (info.advanced) return stationTakesItem(kind, item);   // the ingredients of the recipes made at it
    if (info.use == PropUse::PassiveCrafting && info.item == 0 && info.input != INPUT_SMELTABLE) return inputMatches(info, item);
    if (info.use == PropUse::Crafting || info.use == PropUse::PassiveCrafting) return recipeOutput(kind, item) > 0;
    const ItemDef* def = findItem(item);
    switch (info.accepts) {
    case ItemFilter::Any: return true;
    case ItemFilter::RawFood: return def && hasTag(*def, "raw_food") && def->typeId != "consumable";
    case ItemFilter::Food: return def && def->typeId == "consumable";
    case ItemFilter::Weapon: return def && def->typeId == "weapon";
    case ItemFilter::Armor: return def && def->typeId == "armor";
    case ItemFilter::Water: return def && hasTag(*def, "water");
    case ItemFilter::Wood: return def && hasTag(*def, ITEM_TAG_WOOD_LOG);
    case ItemFilter::Stone: return def && hasTag(*def, ITEM_TAG_STONE);
    case ItemFilter::Gizmo: return def && hasTag(*def, "gizmo");
    case ItemFilter::Iron: return def && hasTag(*def, ITEM_TAG_IRON_INGOT);
    case ItemFilter::Ore: return def && hasTag(*def, "ore");
    case ItemFilter::Sulfur: return def && (hasTag(*def, "sulfur") || hasTag(*def, "sulfur_ore"));
    case ItemFilter::Bomb: return isBombItem(item);
    }
    return false;
}

StoreCategory storeCategoryOf(int item) {
    if (isBones(item)) return StoreCategory::Bones;
    const ItemDef* d = findItem(item);
    if (!d) return StoreCategory::Materials;
    if (hasTag(*d, ITEM_TAG_WOOD_LOG)) return StoreCategory::Wood;
    if (hasTag(*d, ITEM_TAG_STONE)) return StoreCategory::Stone;
    if (d->typeId == "consumable") return StoreCategory::Food;
    if (hasTag(*d, "raw_food")) return StoreCategory::RawFood;
    if (hasTag(*d, "water")) return StoreCategory::Water;
    if (d->typeId == "weapon") return StoreCategory::Weapons;
    if (d->typeId == "armor" || d->typeId == "accessory") return StoreCategory::Armor;
    if (hasTag(*d, "arrow") || hasTag(*d, "bolt")) return StoreCategory::Ammo;
    if (hasTag(*d, "ore") || hasTag(*d, ITEM_TAG_IRON_ORE) || hasTag(*d, ITEM_TAG_IRON_INGOT) || hasTag(*d, ITEM_TAG_GOLD_COIN) ||
        hasTag(*d, ITEM_TAG_DRAGON_CRYSTAL)) {
        return StoreCategory::Metal;
    }
    return StoreCategory::Materials;
}

bool hasStoreFilter(PropKind kind) {
    const PropInfo& info = propInfo(kind);
    return info.use == PropUse::Storage && info.accepts == ItemFilter::Any && !info.claimsLand && !info.stall;
}

std::uint32_t storeFilterOf(World& w, ObjectId prop) {
    const StoreFilter* f = w.get<StoreFilter>(prop);
    return f ? f->allowed : STORE_DEFAULT;
}

bool propTakesItem(World& w, ObjectId prop, int item) {
    const Prop* p = w.get<Prop>(prop);
    if (!p || !propAcceptsItem(p->kind, item)) return false;
    if (hasCargo(w, prop)) return false;   // a vehicle loaded with a Boulder or the like (land_work.h) takes no items
    if (!hasStoreFilter(p->kind)) return true;
    return (storeFilterOf(w, prop) & storeBit(storeCategoryOf(item))) != 0;
}

int recipeOutput(PropKind kind, int input) {
    const PropInfo& info = propInfo(kind);
    if (input <= 0 || (info.use != PropUse::Crafting && info.use != PropUse::PassiveCrafting)) return 0;
    if (inputByItem(info.input)) {
        const ItemDef* def = findItem(input);
        const int into = !def ? 0 : info.input == INPUT_COOKABLE ? def->cooksInto : def->smeltsInto;
        return into > 0 && findItem(into) ? into : 0;
    }
    return input == info.input ? info.item : 0;
}

void occupyBanSystem(World& w, float dt) {
    for (ObjectId u : w.view<OccupyBan>()) {
        OccupyBan* ban = w.get<OccupyBan>(u);
        ban->secondsLeft -= dt;
        if (ban->secondsLeft <= 0.0f) w.remove<OccupyBan>(u);
    }
}

ObjectId occupiedProp(World& w, ObjectId u) {
    const Occupying* oc = w.get<Occupying>(u);
    return oc ? oc->prop : NO_OBJECT;
}

bool lockedIn(World& w, ObjectId u) {
    const Occupying* oc = w.get<Occupying>(u);
    if (!oc) return false;
    if (lockShutFor(w, oc->prop, u)) return true;
    const Lock* lk = w.get<Lock>(oc->prop);
    return lk && lk->locked && w.has<Mob>(u);
}

static int nextPassiveInput(const Storage* st, PropKind kind) {
    if (!st) return 0;
    const PropInfo& info = propInfo(kind);
    for (const ItemStack& s : st->slots) {
        if (s.count <= 0 || s.item <= 0) continue;
        if (inputByItem(info.input) ? recipeOutput(kind, s.item) > 0 : inputMatches(info, s.item)) return s.item;
    }
    return 0;
}

static int nextPassiveOutput(const Storage* st, const Fuel& fuel, PropKind kind) {
    const PropInfo& info = propInfo(kind);
    if (!inputByItem(info.input)) return info.item;
    if (fuel.item > 0) {
        if (const int made = recipeOutput(kind, fuel.item); made > 0) return made;
    }
    const int next = nextPassiveInput(st, kind);
    return next > 0 ? recipeOutput(kind, next) : 0;
}

PassiveState passiveStateOf(World& w, ObjectId prop) {
    const Prop* p = w.get<Prop>(prop);
    const Output* out = w.get<Output>(prop);
    const Fuel* fuel = w.get<Fuel>(prop);
    if (!p || !out || !fuel) return PassiveState::NoFuel;
    const Storage* st = w.get<Storage>(prop);
    const int made = nextPassiveOutput(st, *fuel, p->kind);
    if (made > 0 && !slotsCanTake(out->slots.data(), STORAGE_SLOTS, made, 1)) return PassiveState::OutputFull;
    if (fuel->hours > 1e-9) return PassiveState::Burning;
    if (nextPassiveInput(st, p->kind) > 0) return PassiveState::Burning;
    return PassiveState::NoFuel;
}

void passiveCraftSystem(World& w, double gameSeconds) {
    for (ObjectId e : w.view<Prop, Output, Fuel>()) {
        const PropKind kind = w.get<Prop>(e)->kind;
        const PropInfo& info = propInfo(kind);
        if (info.use != PropUse::PassiveCrafting) continue;
        const bool cooks = inputByItem(info.input);   // each input makes its own item (cooked or smelted)
        Output& out = *w.get<Output>(e);
        Fuel& fuel = *w.get<Fuel>(e);
        Storage* st = w.get<Storage>(e);
        PropWork& pw = w.has<PropWork>(e) ? *w.get<PropWork>(e) : w.add(e, PropWork{});
        const double craftHours = PASSIVE_CRAFT_HOURS > 0.0 ? PASSIVE_CRAFT_HOURS : 1.0;
        const double perInput = info.fuelHours > 0.0 ? info.fuelHours : 1.0;
        double hours = std::max(0.0, gameSeconds / 3600.0);
        bool burning = false;
        for (int guard = 0; guard < 100000; ++guard) {
            if (pw.progress >= 1.0 - 1e-9) {
                const int made = cooks ? (fuel.item > 0 ? recipeOutput(kind, fuel.item) : 0) : info.item;
                if (made > 0) {
                    if (!slotsCanTake(out.slots.data(), STORAGE_SLOTS, made, 1)) break;
                    addToSlots(out.slots.data(), STORAGE_SLOTS, made, 1);
                    queueItemMove(w, NO_OBJECT, e, made, 1);
                    ++pw.made;
                    queueSoundFrom(w, info.input == INPUT_COOKABLE ? Sfx::DoneCooking : Sfx::DoneForge, e);
                }
                pw.progress = 0.0;
                if (cooks && fuel.hours <= 1e-9) fuel.item = 0;
            }
            const int next = nextPassiveOutput(st, fuel, kind);
            if (next > 0 && !slotsCanTake(out.slots.data(), STORAGE_SLOTS, next, 1)) break;
            if (hours <= 1e-12) {
                burning = fuel.hours > 1e-9 || nextPassiveInput(st, kind) > 0;
                break;
            }
            if (fuel.hours <= 1e-9) {
                fuel.hours = 0.0;
                const int in = nextPassiveInput(st, kind);
                if (in <= 0 || !takeOne(st->slots.data(), (int)st->slots.size(), in)) break;
                queueItemMove(w, e, NO_OBJECT, in, 1);
                fuel.hours = perInput;
                fuel.item = in;
            }
            const double step = std::min({ hours, fuel.hours, (1.0 - pw.progress) * craftHours });
            if (step <= 0.0) break;
            burning = true;
            hours -= step;
            fuel.hours -= step;
            pw.progress = std::min(1.0, pw.progress + step / craftHours);
        }
        pw.workers = burning ? 1 : 0;
    }
}
