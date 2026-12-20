#include "diplomats.h"
#include "ghosts.h"
#include "airship.h"
#include "wheelbarrow.h"
#include "combat.h"
#include "language.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <unordered_map>
#include "equip.h"
#include "inventory.h"
#include "light.h"
#include "items.h"
#include "mobs.h"
#include "systems.h"
#include "terrain.h"
#include "useitem.h"
#include "profile.h"
#include "siege.h"
#include "squads.h"

namespace {
const char* const ELIXIR = "Elixir of Might";

constexpr float DEXTERITY_SWING_PER_LEVEL = 0.02f;
constexpr float BLOCK_CHANCE_BASE = 0.05f;
constexpr float BLOCK_CHANCE_PER_LEVEL = 0.005f;
constexpr float BLOCK_CHANCE_CAP = 0.5f;
constexpr float ACCURACY_BASE = 0.60f;
constexpr float ACCURACY_PER_LEVEL = 0.01f;
constexpr float ACCURACY_CAP = 0.95f;
constexpr float DODGE_PER_LEVEL = 0.01f;
constexpr float DODGE_CAP = 0.40f;
constexpr float DEXTERITY_XP_PER_SWING = 1.0f;
constexpr float MELEE_XP_PER_DAMAGE = 1.0f;
constexpr float STRENGTH_XP_PER_DAMAGE = 0.5f;
constexpr float VITALITY_XP_PER_HP_LOST = 1.0f;
constexpr float BLOCK_XP_PER_BLOCK = 2.0f;
constexpr float AGILITY_XP_PER_DODGE = 2.0f;

Equipment wornOf(World& w, ObjectId e) {
    const Equipment* q = w.get<Equipment>(e);
    return q ? *q : Equipment{};
}

int hpOf(World& w, ObjectId e) {
    const Needs* n = w.get<Needs>(e);
    return n ? n->hp : 1;
}

float buffOf(World& w, ObjectId e) {
    const Combat* c = w.get<Combat>(e);
    return c ? c->buffAttack : 0.0f;
}

const Behaviors* behaviorsOf(World& w, ObjectId e) { return w.get<Behaviors>(e); }

} // namespace

CombatNumbers numbersOf(World& w, ObjectId e) {
    CombatNumbers n = deriveCombat(statsOf(w, e), wornOf(w, e), buffOf(w, e));
    if (const Mob* m = w.get<Mob>(e); m && mobInfo(m->kind).hp > 0) n.maxHp = mobInfo(m->kind).hp;
    if (const Mob* m = w.get<Mob>(e); m && mobInfo(m->kind).category == MobCategory::Boss) n.attack *= BOSS_DAMAGE_FACTOR * bossDamage(w);
    if (hauntedUnit(w, e)) n.attack *= HAUNTED_ATTACK;
    if (const Behaviors* b = behaviorsOf(w, e); b && b->block) {
        n.blockChance = std::min(BLOCK_MODE_CAP, std::max(n.blockChance, BLOCK_CHANCE_BASE) * BLOCK_MODE_FACTOR);
    }
    return n;
}

namespace {

int ammoSlotFor(World& w, ObjectId e, const RangedProfile& rp) {
    const Inventory* inv = w.get<Inventory>(e);
    if (!inv) return -1;
    for (int i = 0; i < INVENTORY_SLOTS; ++i) {
        const ItemDef* d = findItem(inv->slots[i].item);
        if (d && inv->slots[i].count > 0 && hasTag(*d, rp.ammoTag)) return i;
    }
    return -1;
}

const RangedProfile* rangedOf(World& w, ObjectId e) {
    const Equipment* q = w.get<Equipment>(e);
    return q ? rangedProfileOf(q->items[GearSlot::MainHand]) : nullptr;
}

bool targetable(World& w, ObjectId e) {
    return w.has<Entity>(e) && w.has<Transform>(e) && !outCold(w, e) && !w.has<PlayingDead>(e) && !inPrisonerCage(w, e);
}

float noticeFailChance(World& w, ObjectId p) { return isSneaking(w, p) ? SNEAK_NOTICE_FAIL : 0.0f; }
// A fighter whose target is out of reach turns to a foe at least this much nearer (tiles); one in reach plus this is kept
constexpr float SWITCH_TARGET_MARGIN = 0.5f;
// A foe this far past its reach, or nearer, is one small step off: a fighter whose target is further turns to it at once
constexpr float NEARLY_IN_REACH = 0.6f;

// How far a foe is for fighting: an archer shoots between floors (from a Perimeter's walkway down to the ground), where for a
// blow in hand nothing on another floor is in reach (flatGap)
float combatGap(World& w, ObjectId a, ObjectId b, bool aRanged) {
    // To the edge of a big beast's body, not its middle
    const float body = bodyRadius(w, b) - BODY_RADIUS;
    if (!aRanged) return std::max(0.0f, flatGap(w, a, b) - body);
    const Transform* ta = w.get<Transform>(a);
    const Transform* tb = w.get<Transform>(b);
    if (!ta || !tb) return 1e9f;
    return std::max(0.0f, std::hypot(ta->x - tb->x, ta->z - tb->z) - body);
}
float noticeRangeOf(World& w, ObjectId p) { return AGGRO_RANGE * (isSneaking(w, p) ? SNEAK_NOTICE_RANGE : 1.0f); }
constexpr float MAX_NOTICE_RANGE = AGGRO_RANGE * (SNEAK_NOTICE_RANGE > 1.0f ? SNEAK_NOTICE_RANGE : 1.0f) + 0.01f;
// The cells units are sorted into to find who is near: no smaller than the furthest a unit notices, so the cells round
// one hold everyone in its range
constexpr float NOTICE_CELL = MAX_NOTICE_RANGE;
std::int64_t noticeCell(int cx, int cz) { return (std::int64_t)(((std::uint64_t)(std::uint32_t)cx << 32) | (std::uint32_t)cz); }

int slotNamed(World& w, ObjectId e, const char* name) {
    const Inventory* inv = w.get<Inventory>(e);
    if (!inv) return -1;
    for (int i = 0; i < INVENTORY_SLOTS; ++i) {
        const ItemDef* d = findItem(inv->slots[i].item);
        if (d && inv->slots[i].count > 0 && d->name == name) return i;
    }
    return -1;
}

ObjectId pickInReach(World& w, const Terrain& t, ObjectId p, const std::vector<ObjectId>& hostiles) {
    ObjectId best = NO_OBJECT;
    int bestHp = 0;
    const float reach = reachOf(w, p);
    const Transform* from = w.get<Transform>(p);
    // Clearly out of reach across the ground: not looked at further (flatGap says the same of it, after more lookups)
    const float far2 = (reach + 0.05f) * (reach + 0.05f);
    for (ObjectId h : hostiles) {
        if (from) {
            if (const Transform* at = w.get<Transform>(h); at && distSq(*from, *at) > far2) continue;
        }
        if (!targetable(w, h) || flatGap(w, p, h) > reach || !canStrike(w, p, h)) continue;
        const int hp = hpOf(w, h);
        if ((best == NO_OBJECT || hp < bestHp) && canSee(w, t, p, h)) {
            best = h;
            bestHp = hp;
        }
    }
    return best;
}

// In a Sleeping or Resting prop (a bed, a bedroll, a chair, a bench, a stool). An Airship or other vehicle is not one: a unit
// aboard is not got out of it for a blow, and a cage is not got out of.
static bool onRestingProp(World& w, ObjectId u) {
    const Occupying* in = w.get<Occupying>(u);
    const Prop* held = in ? w.get<Prop>(in->prop) : nullptr;
    return held && (isBed(held->kind) || isSeat(held->kind));
}

void onAttacked(World& w, ObjectId a, ObjectId d) {
    const int fa = factionOf(w, a), fd = factionOf(w, d);
    pushingAttacked(w, a, d);
    // Attacked in a bed or on a seat, by anyone, hit or missed: it will not sleep through it
    if (onRestingProp(w, d)) w.add(d, RousedByAttack{});
    if (fa == fd) return;
    diplomatEvent(w, DiplomatEvent::Attack, fa, fd);
    fleeFromAirship(w, a, d);
    const bool atWar = factionsHostile(w, fa, fd) || unitsHostile(w, a, d);
    const Transform* td = w.get<Transform>(d);
    if (!td) return;
    if (w.has<PickupChain>(d)) {
        w.remove<PickupChain>(d);
        w.remove<PickupOrder>(d);
        w.remove<SoloMove>(d);
    }
    const std::vector<ObjectId> near = w.view<Entity, Transform, Faction>();
    auto sees = [&](ObjectId u) {
        const Transform* tu = w.get<Transform>(u);
        return distSq(*tu, *td) <= WITNESS_RANGE * WITNESS_RANGE;
    };
    if (!atWar && fd != FACTION_PLAYER) {
        for (ObjectId u : near) {
            if (factionOf(w, u) == fd && (u == d || sees(u)) && !outCold(w, u) && !inPrisonerCage(w, u)) provoke(w, u, fa);
        }
    }
    for (ObjectId u : near) {
        if (u == a || outCold(w, u) || w.has<Carried>(u) || w.has<PlayingDead>(u) || inPrisonerCage(w, u) || !w.has<Combat>(u)) continue;
        const int fu = factionOf(w, u);
        if (!factionsAllied(w, fu, fd) || factionsAllied(w, fu, fa) || !sees(u)) continue;
        if (isPassive(w, u) || isBlocking(w, u)) continue;
        Combat& c = *w.get<Combat>(u);
        // One asleep or sitting about in sight of the fight joins it like any other: it gets up (see RousedByAttack)
        const bool resting = onRestingProp(w, u);
        if (w.has<Commandable>(u)) {
            const bool busy = w.has<AttackOrder>(u) || w.has<SoloMove>(u) || w.has<PickupOrder>(u) || w.has<PickupChain>(u) ||
                              w.has<TalkOrder>(u) || w.has<CarryOrder>(u) || w.has<LootOrder>(u) ||
                              w.has<PropOrder>(u) || w.has<Working>(u) ||
                              (w.has<Occupying>(u) && !resting) || w.has<Carrying>(u) || w.has<DefendOrder>(u);
            const ActiveSquad* sq = w.has<ActiveSquadMember>(u) ? w.get<ActiveSquad>(w.get<ActiveSquadMember>(u)->squad) : nullptr;
            if (busy || (sq && !sq->arrived) || c.target != NO_OBJECT || !canStrike(w, u, a)) continue;
            leaveSquad(w, u);
            w.add(u, AttackOrder{ a });
            c.target = a;
            if (resting) w.add(u, RousedByAttack{});
        } else {
            // Its friends who see it stay angry at the attacker's faction until none of them are left in sight
            if (!factionsHostile(w, fu, fa)) provoke(w, u, fa);
            // A citizen does not run to a fight it only saw: it is the guards' (it hides while its village is on alarm, alarm.h)
            const bool citizen = w.has<Citizen>(u) && !w.has<Fortified>(u) && u != d;
            if (c.target == NO_OBJECT && !citizen && canStrike(w, u, a) && !w.has<Fleeing>(u)) {
                c.target = a;
                if (resting) w.add(u, RousedByAttack{});
            }
        }
    }
}

void strike(World& w, Rng& rng, ObjectId a, ObjectId d) {
    CombatNumbers an = numbersOf(w, a);
    const CombatNumbers dn = numbersOf(w, d);
    const bool downed = hpOf(w, d) <= 0;
    bool shot = false;
    if (const RangedProfile* rp = an.ranged ? rangedOf(w, a) : nullptr) {
        const int slot = ammoSlotFor(w, a, *rp);
        if (slot >= 0) {
            Inventory* inv = w.get<Inventory>(a);
            const ItemDef* ammo = findItem(inv->slots[slot].item);
            an.attack += ammo ? (float)ammo->attackValue * rp->damageMul : 0.0f;
            if (--inv->slots[slot].count <= 0) inv->slots[slot] = ItemStack{};
            shot = true;
        } else {
            const Stats st = statsOf(w, a);
            an.attack = UNARMED_ATTACK + STRENGTH_ATTACK * (float)levelOf(st, StatId::Strength) + buffOf(w, a);
            an.accuracy = std::min(ACCURACY_CAP, ACCURACY_BASE + ACCURACY_PER_LEVEL * levelOf(st, StatId::Melee));
        }
    }
    // In the dark, a swing is harder to land unless there is a light at either end of it
    an.accuracy *= 1.0f - darkAccuracyPenalty(w, a, d);
    const SwingResult r = resolveSwing(an, dn, downed, rng.unit(), rng.unit(), rng.unit());
    onAttacked(w, a, d);

    if (Combat* ca = w.get<Combat>(a)) ca->swingLeft = an.swingTime;
    grantXp(w, a, StatId::Dexterity, DEXTERITY_XP_PER_SWING, "MISC_REASON_SWINGING");

    const std::string attacker = nameOf(w, a);
    const std::string defender = nameOf(w, d);
    const Tint tint = tintFor(w, a, d);

    if (r.outcome == Outcome::Miss) {
        queueSoundFrom(w, Sfx::Miss, d);
        queueLog(w, langf(shot ? "MISC_LOG_SHOOTS_MISS" : "MISC_LOG_MISSES", { attacker, defender }), LogKind::Miss, npcOnly(w, a, d), tint);
        return;
    }
    if (r.outcome == Outcome::Dodge) {
        queueSoundFrom(w, Sfx::Miss, d);
        queueLog(w, langf("MISC_LOG_DODGES", { defender, attacker }), LogKind::Miss, npcOnly(w, a, d), tint);
        grantXp(w, d, StatId::Agility, AGILITY_XP_PER_DODGE, "MISC_REASON_DODGING");
        return;
    }
    queueSoundFrom(w, Sfx::Hit, d);
    if (downed) return;

    if (const SpawnHome* home = w.get<SpawnHome>(d); home && home->returning) {
        queueLog(w, langf("MISC_LOG_SHRUGS", { defender, attacker }), LogKind::Hit, npcOnly(w, a, d), tint);
        return;
    }
    Needs* nd = w.has<Unhurt>(d) ? nullptr : w.get<Needs>(d);   // the console's god takes no harm
    const int before = nd ? nd->hp : 0;
    if (nd) {
        nd->hp = std::max(0, before - r.damage);
        if (nd->hp != before) {
            nd->changed |= NEEDS_HP_CHANGED;
            if (Combat* cd = w.get<Combat>(d)) cd->slowedLeft = DAMAGE_SLOW_SECONDS;
        }
    }
    const int lost = nd ? before - nd->hp : r.damage;

    const char* const hitKey = shot ? (r.blocked ? "MISC_LOG_SHOOTS_BLOCKED" : "MISC_LOG_SHOOTS")
                                    : (r.blocked ? "MISC_LOG_HITS_BLOCKED" : "MISC_LOG_HITS");
    queueLog(w, langf(hitKey, { attacker, defender }), LogKind::Hit, npcOnly(w, a, d), tint);
    if (r.damage > 0) queueLog(w, langf("MISC_LOG_DAMAGE", { defender, std::to_string(r.damage) }), LogKind::Damage, npcOnly(w, a, d), tint);
    if (const Transform* td = w.get<Transform>(d)) {
        queueFloatingNumber(w, FloatingNumber{ td->x, td->y, td->z, r.damage, tint, 0.0f });
    }

    if (Combat* ca = w.get<Combat>(a)) ca->dealt += lost;
    grantXp(w, a, shot ? StatId::Projectiles : StatId::Melee, MELEE_XP_PER_DAMAGE * lost, "MISC_REASON_DEALING");
    grantXp(w, a, StatId::Strength, STRENGTH_XP_PER_DAMAGE * lost, "MISC_REASON_DEALING");
    grantXp(w, d, StatId::Vitality, VITALITY_XP_PER_HP_LOST * lost, "MISC_REASON_TAKING");
    if (r.blocked) grantXp(w, d, StatId::Block, BLOCK_XP_PER_BLOCK, "MISC_REASON_BLOCKING");

    if (nd && nd->hp == 0) {
        queueLog(w, langf("MISC_IS_DOWN", { defender }), LogKind::Damage, npcOnly(w, a, d), tint);
        if (Combat* cd = w.get<Combat>(d)) {
            cd->downedByFaction = factionOf(w, a);
            cd->downedBy = a;
        }
        if (w.has<Mob>(a) && w.has<Mob>(d)) {
            knockOut(w, d);
            if (Inventory* inv = w.get<Inventory>(d)) {
                const int meat = mobInfo(w.get<Mob>(d)->kind).meat;
                for (ItemStack& st : inv->slots) {
                    if (st.item == meat) st = ItemStack{};
                }
            }
            finishDying(w, d);
            queueSoundFrom(w, Sfx::Dies, d);
        }
    }
}



// Gives melee fighters their places around their targets. Whoever has a place keeps it; the nearest get the free ones.
void assignAttackSlots(World& w, const Terrain& t, const std::vector<ObjectId>& everyone, const std::function<bool(ObjectId)>& standing, float dt) {
    struct Claim { ObjectId foe; float d2; ObjectId e; };
    std::vector<Claim> claims;
    for (ObjectId e : everyone) {
        const Combat* c = w.get<Combat>(e);
        if (c && c->target != NO_OBJECT && standing(e) && targetable(w, c->target) && usesAttackSlot(w, e)) {
            const float gap = flatGap(w, e, c->target);
            if (gap <= ATTACK_SLOT_CLAIM_RANGE) {
                claims.push_back(Claim{ c->target, gap * gap, e });
                continue;
            }
        }
        w.remove<AttackSlot>(e);
    }
    std::sort(claims.begin(), claims.end(), [](const Claim& a, const Claim& b) {
        return a.foe != b.foe ? a.foe < b.foe : a.d2 != b.d2 ? a.d2 < b.d2 : a.e < b.e;
    });
    std::vector<std::pair<ObjectId, int>> slotsTaken;   // by foe, in order
    std::vector<ObjectId> waiting;
    for (size_t from = 0; from < claims.size();) {
        const ObjectId foe = claims[from].foe;
        size_t to = from;
        while (to < claims.size() && claims[to].foe == foe) ++to;
        bool taken[ATTACK_SLOTS] = {};
        int count = 0;
        for (size_t i = from; i < to; ++i) {
            AttackSlot* held = w.get<AttackSlot>(claims[i].e);
            if (held && held->target == foe && held->slot >= 0) {
                taken[held->slot] = true;
                ++count;
            }
        }
        const Transform* ft = w.get<Transform>(foe);
        for (size_t i = from; i < to; ++i) {
            const ObjectId e = claims[i].e;
            AttackSlot* held = w.get<AttackSlot>(e);
            if (!held) held = &w.add(e, AttackSlot{ foe });
            if (held->target != foe) *held = AttackSlot{ foe };
            if (held->blockedFor > 0.0f && (held->blockedFor -= dt) <= 0.0f) held->blocked = 0;
            const Transform* tr = w.get<Transform>(e);
            if (held->slot >= 0) {
                // Still closing on its slot: is it getting there?
                const Vec2 at = attackSlotSpot(*ft, held->slot);
                const float toSpot = std::hypot(at.x - tr->x, at.z - tr->z);
                // Measured over windows of SLOT_STALL_SECONDS from where it was at each window's start (bestGap), so
                // being jostled to and fro in a crowd does not count as getting there
                if (!held->closing || std::sqrt(claims[i].d2) <= reachOf(w, e) || held->bestGap > 1e8f) {
                    held->bestGap = toSpot;
                    held->stalled = 0.0f;
                    continue;
                }
                if ((held->stalled += dt) < SLOT_STALL_SECONDS) continue;
                if (held->bestGap - toSpot >= SLOT_PROGRESS) {
                    held->bestGap = toSpot;
                    held->stalled = 0.0f;
                    continue;
                }
                // Blocked: others stand between it and its target, so every place round that target is left alone a
                // while. It waits its turn, and so turns to a foe with room (below), rather than trying each place in turn.
                held->blocked = (1u << ATTACK_SLOTS) - 1u;
                held->blockedFor = SLOT_BLOCKED_SECONDS;
                taken[held->slot] = false;
                --count;
                held->slot = -1;
                held->stalled = 0.0f;
                held->bestGap = 1e9f;
            }
            int best = -1;
            float bestD2 = 0.0f;
            for (int s = 0; s < ATTACK_SLOTS; ++s) {
                if (taken[s] || (held->blocked >> s & 1u)) continue;
                const Vec2 at = attackSlotSpot(*ft, s);
                if (!t.isFree(at.x, at.z)) continue;
                const float d2 = (at.x - tr->x) * (at.x - tr->x) + (at.z - tr->z) * (at.z - tr->z);
                if (best < 0 || d2 < bestD2) {
                    best = s;
                    bestD2 = d2;
                }
            }
            if (best >= 0) {
                taken[best] = true;
                ++count;
                held->slot = best;
                held->closing = true;
                held->bestGap = 1e9f;
                held->stalled = 0.0f;
            } else {
                waiting.push_back(e);
            }
        }
        slotsTaken.push_back({ foe, count });
        from = to;
    }

    // Someone waiting turns to a foe that has room, unless it was told who to attack. Only those in the grid cells round it are
    // looked at (a cell is the widest range plus room for a big beast's body, measured edge to edge), in everyone's order, so the
    // foe picked is the one a look over everyone picks: in a 1,024-fighter battle, hundreds waiting each looked over everyone.
    constexpr float LOOK_CELL = std::max(ATTACK_REACH, AGGRO_RANGE) + 4.0f;
    auto cellKey = [](int x, int z) { return ((long long)x << 32) ^ (long long)(std::uint32_t)z; };
    std::unordered_map<long long, std::vector<std::uint32_t>> lookGrid;
    bool lookGridBuilt = false;
    std::vector<std::uint32_t> near;
    for (ObjectId e : waiting) {
        if (w.has<AttackOrder>(e)) continue;
        AttackSlot* held = w.get<AttackSlot>(e);
        held->lookIn -= dt;
        if (held->lookIn > 0.0f) continue;
        held->lookIn = ATTACK_WAIT_LOOK_SECONDS;
        const float range = w.has<Commandable>(e) ? ATTACK_REACH : AGGRO_RANGE;
        ObjectId best = NO_OBJECT;
        float bestGap = 0.0f;
        if (!lookGridBuilt) {
            lookGridBuilt = true;
            for (std::uint32_t i = 0; i < (std::uint32_t)everyone.size(); ++i) {
                if (const Transform* ot = w.get<Transform>(everyone[i])) {
                    lookGrid[cellKey((int)std::floor(ot->x / LOOK_CELL), (int)std::floor(ot->z / LOOK_CELL))].push_back(i);
                }
            }
        }
        near.clear();
        if (const Transform* et = w.get<Transform>(e)) {
            const int cx = (int)std::floor(et->x / LOOK_CELL), cz = (int)std::floor(et->z / LOOK_CELL);
            for (int dz = -1; dz <= 1; ++dz) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const auto it = lookGrid.find(cellKey(cx + dx, cz + dz));
                    if (it != lookGrid.end()) near.insert(near.end(), it->second.begin(), it->second.end());
                }
            }
        }
        std::sort(near.begin(), near.end());
        for (const std::uint32_t ni : near) {
            const ObjectId o = everyone[ni];
            if (o == e || o == held->target || !standing(o) || !targetable(w, o)) continue;
            const float gap = flatGap(w, e, o);
            if (gap > range || !unitsHostile(w, e, o) || !canStrike(w, e, o) || (best != NO_OBJECT && gap >= bestGap)) continue;
            const auto it = std::lower_bound(slotsTaken.begin(), slotsTaken.end(), std::make_pair(o, 0));
            if (it != slotsTaken.end() && it->first == o && it->second >= ATTACK_SLOTS) continue;
            if (!canSee(w, t, e, o)) continue;
            best = o;
            bestGap = gap;
        }
        if (best != NO_OBJECT) w.get<Combat>(e)->target = best;
    }
}

void drinkForFight(World& w, ObjectId p, Combat& pc) {
    if (pc.buffLeft > 0.0f) return;
    const int slot = slotNamed(w, p, ELIXIR);
    const ItemDef* elixir = slot >= 0 ? findItem(w.get<Inventory>(p)->slots[slot].item) : nullptr;
    if (elixir && useStackInSlot(w, p, slot) == UseResult::Used) {
        queueLog(w, langf("MISC_DRINKS", { nameOf(w, p), itemDisplayName(*elixir) }), LogKind::Other, npcOnly(w, p), Tint::Gray);
    }
}
}

int maxHealthFor(const Stats& s) {
    return BASE_HP + HP_PER_VITALITY * levelOf(s, StatId::Vitality);
}

CombatNumbers deriveCombat(const Stats& s, const Equipment& worn, float buffAttack) {
    CombatNumbers n;
    n.maxHp = maxHealthFor(s);

    const ItemDef* weapon = findItem(worn.items[GearSlot::MainHand]);
    const float base = weapon ? (float)weapon->attackValue : UNARMED_ATTACK;
    const float weight = weapon ? weapon->weight : UNARMED_WEIGHT;
    n.attack = base + STRENGTH_ATTACK * (float)levelOf(s, StatId::Strength) + buffAttack;

    int attack = 0, defense = 0;
    gearTotals(worn, attack, defense);
    n.defense = (float)defense;
    n.mitigation = MITIGATION_K / (MITIGATION_K + n.defense);

    n.accuracy = std::min(ACCURACY_CAP, ACCURACY_BASE + ACCURACY_PER_LEVEL * levelOf(s, StatId::Melee));
    n.reach = ATTACK_REACH;
    if (const RangedProfile* rp = rangedProfileOf(worn.items[GearSlot::MainHand])) {
        n.ranged = true;
        n.reach = rp->range;
        n.accuracy = std::clamp(ACCURACY_BASE + ACCURACY_PER_LEVEL * levelOf(s, StatId::Projectiles) + rp->accuracyAdd,
                                0.05f, ACCURACY_CAP);
        n.attack = base * rp->damageMul + STRENGTH_ATTACK * (float)levelOf(s, StatId::Strength) + buffAttack;
    }
    n.dodge = std::min(DODGE_CAP, DODGE_PER_LEVEL * levelOf(s, StatId::Agility));

    const bool canBlock = worn.items[GearSlot::MainHand] != 0 || worn.items[GearSlot::OffHand] != 0;
    n.blockChance = canBlock
        ? std::min(BLOCK_CHANCE_CAP, BLOCK_CHANCE_BASE + BLOCK_CHANCE_PER_LEVEL * levelOf(s, StatId::Block))
        : 0.0f;

    const float dexFactor = 1.0f + DEXTERITY_SWING_PER_LEVEL * (levelOf(s, StatId::Dexterity) - 1);
    n.swingTime = (1.0f + weight / 5.0f) / dexFactor;
    if (const RangedProfile* rp = rangedProfileOf(worn.items[GearSlot::MainHand])) n.swingTime *= rp->shotTimeMul;

    return n;
}

SwingResult resolveSwing(const CombatNumbers& a, const CombatNumbers& d, bool defenderDown,
                         float landRoll, float blockRoll, float spreadRoll) {
    SwingResult r;
    const float hitChance = defenderDown ? a.accuracy : a.accuracy * (1.0f - d.dodge);
    if (landRoll < hitChance) r.outcome = Outcome::Hit;
    else if (!defenderDown && landRoll < a.accuracy) r.outcome = Outcome::Dodge;
    else r.outcome = Outcome::Miss;
    if (r.outcome != Outcome::Hit) return r;

    r.blocked = !defenderDown && blockRoll < d.blockChance;
    const float raw = a.attack * d.mitigation * (0.9f + 0.2f * spreadRoll) * (r.blocked ? BLOCK_DAMAGE : 1.0f);
    r.damage = std::max(1, (int)std::lround(raw));
    return r;
}

std::string nameOf(World& w, ObjectId e) {
    const Name* n = w.get<Name>(e);
    return (n && !n->text.empty()) ? n->text : std::string(lang("MISC_UNIT"));
}

bool isDowned(World& w, ObjectId e) {
    const Needs* n = w.get<Needs>(e);
    return n && n->hp <= 0;
}

bool inPrisonerCage(World& w, ObjectId e) {
    const Occupying* oc = w.get<Occupying>(e);
    const Prop* p = oc ? w.get<Prop>(oc->prop) : nullptr;
    return p && propInfo(p->kind).cage;
}

void ensureCombat(World& w, ObjectId e) {
    if (!w.has<Combat>(e)) w.add(e, Combat{});
}

const RangedProfile* rangedProfileOf(int item) {
    static const RangedProfile shortBow{ 8.0f, 0.10f, 1.0f, 1.0f, "arrow" };
    static const RangedProfile longBow{ 14.0f, -0.10f, 1.0f, 1.0f, "arrow" };
    static const RangedProfile crossbow{ 8.0f, 0.10f, 0.5f, 0.5f, "bolt" };
    const ItemDef* d = findItem(item);
    if (!d || d->typeId != "weapon") return nullptr;
    if (hasTag(*d, "bow_short")) return &shortBow;
    if (hasTag(*d, "bow_long")) return &longBow;
    if (hasTag(*d, "crossbow")) return &crossbow;
    return nullptr;
}

bool isPassive(World& w, ObjectId e) {
    const Behaviors* b = w.get<Behaviors>(e);
    return b && b->passive;
}
bool isBlocking(World& w, ObjectId e) {
    const Behaviors* b = w.get<Behaviors>(e);
    return b && b->block;
}
bool isSneaking(World& w, ObjectId e) {
    const Behaviors* b = w.get<Behaviors>(e);
    return b && b->sneak;
}

float bodyRadius(World& w, ObjectId e) {
    const Mob* m = w.get<Mob>(e);
    if (!m) return BODY_RADIUS;
    const MobInfo& info = mobInfo(m->kind);
    if (info.model.empty() || info.model == "none") return BODY_RADIUS;
    return std::max(BODY_RADIUS, info.modelHeight * BODY_RADIUS_PER_HEIGHT);
}

// A big beast strikes from where it stands, at the edge of its reach; only those of a unit's size take a place round their foe
bool usesAttackSlot(World& w, ObjectId e) { return !rangedNow(w, e) && bodyRadius(w, e) <= BODY_RADIUS && !(w.has<Mob>(e) && isBossMob(w.get<Mob>(e)->kind)); }

bool rangedNow(World& w, ObjectId e) {
    const RangedProfile* rp = rangedOf(w, e);
    return rp && ammoSlotFor(w, e, *rp) >= 0;
}

float reachOf(World& w, ObjectId e) {
    if (const RangedProfile* rp = rangedOf(w, e); rp && ammoSlotFor(w, e, *rp) >= 0) return rp->range;
    // From the edge of its body: a big beast strikes what is in front of it, not what is under its middle
    float reach = ATTACK_REACH + (bodyRadius(w, e) - BODY_RADIUS);
    if (const Mob* m = w.get<Mob>(e); m && isBossMob(m->kind)) reach += BOSS_EXTRA_REACH;
    return reach;
}

Equipment randomHostileGear(Rng& rng) {
    Equipment worn;
    for (int slot = 0; slot < GEAR_SLOTS; ++slot) {
        if (rng.range(0, 1) == 0) continue;
        std::vector<int> choices;
        std::string why;
        for (const ItemDef& d : itemDatabase()) {
            if (canEquip(worn, d.id, slot, why)) choices.push_back(d.id);
        }
        if (!choices.empty()) worn.items[slot] = choices[rng.range(0, (int)choices.size() - 1)];
    }
    return worn;
}

Vec2 attackSlotSpot(const Transform& target, int slot) {
    constexpr float TURN = 6.2831853f / (float)ATTACK_SLOTS;
    return Vec2{ target.x + std::cos(TURN * (float)slot) * ATTACK_SLOT_RADIUS, target.z + std::sin(TURN * (float)slot) * ATTACK_SLOT_RADIUS };
}

bool canSee(World& w, const Terrain& t, ObjectId a, ObjectId b) {
    const Transform* ta = w.get<Transform>(a);
    const Transform* tb = w.get<Transform>(b);
    return ta && tb && t.sightClear(ta->x, ta->y, ta->z, tb->x, tb->y, tb->z);
}

static std::string elixirName() {
    for (const ItemDef& d : itemDatabase()) {
        if (d.name == ELIXIR) return itemDisplayName(d);
    }
    return ELIXIR;
}

// What numbersOf says for maxHp, without working out the rest (every unit asks it every step)
static int maxHpOf(World& w, ObjectId e) {
    const Mob* m = w.get<Mob>(e);
    double hp = 0.0;
    if (m && mobInfo(m->kind).hp > 0) hp = (double)mobInfo(m->kind).hp;
    else if (const Stats* s = w.get<Stats>(e)) hp = (double)maxHealthFor(*s);
    else hp = (double)maxHealthFor(statsOf(w, e));
    // A boss has BossTuning's health on top of its own (kept every step, not only when it is spawned), and a HealthScale its own
    if (m && isBossMob(m->kind)) hp *= (double)bossHealth(w);
    if (const HealthScale* s = w.get<HealthScale>(e)) hp *= (double)s->times;
    return std::max(1, (int)std::lround(hp));
}

void combatSystem(World& w, const Terrain& t, Rng& rng, float dt) {
    PROFILE_LAPS(lap);
    PROFILE_LAP(lap, "combat: upkeep");
    const std::vector<ObjectId> everyone = w.view<Entity, Transform>();
    for (ObjectId e : everyone) ensureCombat(w, e);
    for (ObjectId e : everyone) {
        if (w.has<Corpse>(e)) continue;
        Combat& c = *w.get<Combat>(e);
        const int maxHp = maxHpOf(w, e);

        if (Needs* nd = w.get<Needs>(e)) {
            const int hpBefore = nd->hp, maxBefore = nd->maxHp;
            nd->maxHp = maxHp;
            nd->hp = std::min(nd->hp, maxHp);
            if (nd->hp != hpBefore || nd->maxHp != maxBefore) nd->changed |= NEEDS_HP_CHANGED;
        }

        if (c.buffLeft > 0.0f) {
            c.buffLeft -= dt;
            if (c.buffLeft <= 0.0f) {
                c.buffLeft = 0.0f;
                c.buffAttack = 0.0f;
                queueLog(w, langf("MISC_LOG_ELIXIR_ENDS", { nameOf(w, e), elixirName() }), LogKind::Other, npcOnly(w, e), Tint::Gray);
            }
        }
        c.swingLeft = std::max(0.0f, c.swingLeft - dt);
        c.slowedLeft = std::max(0.0f, c.slowedLeft - dt);
    }

    const std::vector<ObjectId> players = w.view<Entity, Transform, Commandable>();
    const std::vector<ObjectId> hostiles = w.view<Entity, Transform, Hostile>();
    auto standing = [&](ObjectId e) {
        return hpOf(w, e) > 0 && !outCold(w, e) && !w.has<Carried>(e) && !w.has<PlayingDead>(e) && !inPrisonerCage(w, e);
    };
    for (ObjectId e : everyone) {
        if (!inPrisonerCage(w, e)) continue;
        if (Combat* c = w.get<Combat>(e)) c->target = NO_OBJECT;
        w.remove<AttackOrder>(e);
    }

    PROFILE_LAP(lap, "combat: notice");
    // Everyone by the cell they stand in, sorted, with what the pairs below ask of each read once: where it is, its faction, and
    // (when first asked) whether it is on its feet. None of that changes while the noticing is worked out.
    std::vector<std::pair<std::int64_t, std::uint32_t>> grid;
    std::vector<float> atX, atZ;
    std::vector<int> factionAt;
    std::vector<signed char> standingAt;   // -1 not asked yet, else 0 or 1
    std::vector<std::uint32_t> nearby;
    bool gridBuilt = false;
    // Scans over everyone, for each fighter, run on timers that all start when a battle does: each fighter's is lengthened by its
    // own share of up to half the period, so a few fighters scan in each step instead of hundreds in one (the War test's dip)
    auto staggerOf = [](ObjectId h, float period) { return period * 0.5f * (float)((unsigned)h % 32u) / 32.0f; };
    // How many stand on each tile, made the first time a pinned fighter looks for a foe with room this step
    auto crowdCell = [](int x, int z) { return ((long long)x << 32) ^ (long long)(std::uint32_t)z; };
    std::unordered_map<long long, int> crowdAt;
    bool crowdBuilt = false;
    for (ObjectId h : everyone) {
        if (w.has<Commandable>(h) || !standing(h) || !w.has<Combat>(h)) continue;
        Combat& hc = *w.get<Combat>(h);
        if (hc.target != NO_OBJECT || hc.slowedLeft > 0.0f) hc.battleLeft = BATTLE_MEMORY_SECONDS;
        else hc.battleLeft = std::max(0.0f, hc.battleLeft - dt);
        const float leash = hc.battleLeft > 0.0f ? BATTLE_SIGHT_RANGE : LEASH_RANGE;
        if (hc.shunLeft > 0.0f) hc.shunLeft -= dt;
        if (w.has<Fleeing>(h)) {
            hc.target = NO_OBJECT;
            continue;
        }
        // A target in reach is kept. One out of reach is kept too, unless a foe nearer than it is noticed below: a foe
        // within reach is taken at once, so a fighter never stands chasing someone across the crowd while it is struck.
        ObjectId kept = NO_OBJECT;
        float keptGap = 0.0f;
        const bool hRanged = rangedNow(w, h);
        // A boss besieging an Altar fights only those in its way: right beside it
        const bool besieger = w.has<Besieging>(h);
        const float besiegeReach = reachOf(w, h) + SIEGE_FIGHT_REACH;
        if (hc.target != NO_OBJECT) {
            const float gap = combatGap(w, h, hc.target, hRanged);
            if (besieger && gap > besiegeReach) hc.target = NO_OBJECT;
        }
        if (hc.target != NO_OBJECT) {
            const float gap = combatGap(w, h, hc.target, hRanged);
            if (targetable(w, hc.target) && gap <= leash && unitsHostile(w, h, hc.target) && canStrike(w, h, hc.target)) {
                // Pinned out of reach (in a crowd, others between): after a while, the nearest other foe it can see instead
                const Transform* th0 = w.get<Transform>(h);
                if (gap > reachOf(w, h) && !besieger && th0) {
                    // Counted whatever its target: in a crowd it swaps between foes it cannot reach, and a count kept per target
                    // never got there. Not while it walks round to a foe with room (shunLeft).
                    if (hc.shunLeft > 0.0f) {
                        hc.closeStuck = 0.0f;
                    } else if ((hc.closeStuck += dt) >= CLOSE_STALL_SECONDS + staggerOf(h, CLOSE_STALL_SECONDS)) {
                        hc.closeStuck = 0.0f;
                        hc.closeBest = 1e9f;
                        // In a crowd's back row every foe near it is surrounded too, so the nearest is no better: it turns to the
                        // foe with the most open ground round it, weighed against how far off it is, and walks round to it
                        if (!crowdBuilt) {
                            crowdBuilt = true;
                            for (ObjectId o : everyone) {
                                if (!standing(o)) continue;
                                if (const Transform* to = w.get<Transform>(o)) ++crowdAt[crowdCell((int)std::floor(to->x), (int)std::floor(to->z))];
                            }
                        }
                        const int hf = factionOf(w, h);
                        // The best CLOSE_FOES_TRIED so far, best first: a foe further off than the worst of them can't beat it
                        // (its crowd only adds), so most are passed over on distance alone
                        std::vector<std::pair<float, ObjectId>> foes;
                        for (ObjectId p : everyone) {
                            if (p == h || p == hc.target || factionOf(w, p) == hf) continue;
                            const Transform* tq = w.get<Transform>(p);
                            if (!tq) continue;
                            const float roughGap = std::hypot(tq->x - th0->x, tq->z - th0->z) - CLOSE_BODY_SLACK;
                            if (roughGap > leash || (foes.size() >= CLOSE_FOES_TRIED && roughGap >= foes.back().first)) continue;
                            if (!standing(p)) continue;
                            const float pg = combatGap(w, h, p, hRanged);
                            if (pg > leash) continue;
                            if (!targetable(w, p) || !unitsHostile(w, h, p) || !canStrike(w, h, p)) continue;
                            const Transform* tp = w.get<Transform>(p);
                            const int cx = (int)std::floor(tp->x), cz = (int)std::floor(tp->z);
                            int crowd = -1;   // not counting the foe itself
                            for (int dz = -1; dz <= 1; ++dz) {
                                for (int dx = -1; dx <= 1; ++dx) {
                                    const auto it = crowdAt.find(crowdCell(cx + dx, cz + dz));
                                    if (it != crowdAt.end()) crowd += it->second;
                                }
                            }
                            const std::pair<float, ObjectId> scored{ pg + CLOSE_CROWD_WEIGHT * (float)crowd, p };
                            foes.insert(std::upper_bound(foes.begin(), foes.end(), scored), scored);
                            if (foes.size() > CLOSE_FOES_TRIED) foes.pop_back();
                        }
                        ObjectId best = NO_OBJECT;
                        for (size_t k = 0; k < foes.size() && k < CLOSE_FOES_TRIED && best == NO_OBJECT; ++k) {
                            if (canSee(w, t, h, foes[k].second)) best = foes[k].second;
                        }
                        if (best != NO_OBJECT) {
                            hc.shunned = hc.target;
                            hc.shunLeft = CLOSE_SHUN_SECONDS;
                            hc.target = best;
                            continue;
                        }
                    }
                } else {
                    hc.closeStuck = 0.0f;
                }
                if (gap <= reachOf(w, h) + SWITCH_TARGET_MARGIN) continue;
                kept = hc.target;
                keptGap = gap;
            } else {
                hc.target = NO_OBJECT;
            }
        }
        if (isPassive(w, h)) continue;
        const Transform* th = w.get<Transform>(h);
        if (!th) continue;
        // Only those in the cells round it can be in range. Taken in the order of everyone, so the dice fall as they always did.
        if (!gridBuilt) {
            gridBuilt = true;
            const size_t count = everyone.size();
            grid.resize(count);
            atX.resize(count);
            atZ.resize(count);
            factionAt.resize(count);
            standingAt.assign(count, (signed char)-1);
            for (size_t i = 0; i < count; ++i) {
                const Transform* ti = w.get<Transform>(everyone[i]);
                atX[i] = ti->x;
                atZ[i] = ti->z;
                factionAt[i] = factionOf(w, everyone[i]);
                grid[i] = { noticeCell((int)std::floor(ti->x / NOTICE_CELL), (int)std::floor(ti->z / NOTICE_CELL)), (std::uint32_t)i };
            }
            std::sort(grid.begin(), grid.end());
        }
        nearby.clear();
        const int hx = (int)std::floor(th->x / NOTICE_CELL), hz = (int)std::floor(th->z / NOTICE_CELL);
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                const std::int64_t key = noticeCell(hx + dx, hz + dz);
                auto it = std::lower_bound(grid.begin(), grid.end(), std::make_pair(key, (std::uint32_t)0));
                for (; it != grid.end() && it->first == key; ++it) nearby.push_back(it->second);
            }
        }
        std::sort(nearby.begin(), nearby.end());
        const int hFaction = factionOf(w, h);
        for (const std::uint32_t pi : nearby) {
            const float gx = atX[pi] - th->x, gz = atZ[pi] - th->z;
            if (gx * gx + gz * gz > MAX_NOTICE_RANGE * MAX_NOTICE_RANGE) continue;
            // Its own faction is never hostile to it (unitsHostile says so first thing): most of those near a unit are its own.
            // A battle spreads through them: one beside a comrade in a battle is in it too, and so looks further for a foe.
            if (factionAt[pi] == hFaction) {
                if (hc.battleLeft <= 0.0f) {
                    const Combat* mate = w.get<Combat>(everyone[pi]);
                    if (mate && mate->battleLeft > BATTLE_MEMORY_SECONDS * 0.5f) hc.battleLeft = BATTLE_MEMORY_SECONDS * 0.5f;
                }
                continue;
            }
            const ObjectId p = everyone[pi];
            if (standingAt[pi] < 0) standingAt[pi] = standing(p) ? 1 : 0;
            if (p == h || !standingAt[pi] || (p == hc.shunned && hc.shunLeft > 0.0f) || !unitsHostile(w, h, p) || !canStrike(w, h, p)) continue;
            const float gap = combatGap(w, h, p, hRanged);
            if (gap > noticeRangeOf(w, p) || (besieger && gap > besiegeReach)) continue;
            // Walking round the crowd to a foe with room (shunLeft), only one it can strike now turns it back
            if (kept != NO_OBJECT && (p == kept || gap >= keptGap - SWITCH_TARGET_MARGIN || (hc.shunLeft > 0.0f && gap > reachOf(w, h)))) continue;
            const bool inReach = kept != NO_OBJECT && gap <= reachOf(w, h) + NEARLY_IN_REACH;
            if ((inReach || rng.unit() < dt * (1.0f - noticeFailChance(w, p))) && canSee(w, t, h, p)) {
                hc.target = p;
                if (kept == NO_OBJECT && w.has<Commandable>(p)) queueLog(w, langf("MISC_LOG_NOTICES", { nameOf(w, h), nameOf(w, p) }), LogKind::Seen, LogWho(false, h), Tint::Gray);
                drinkForFight(w, h, hc);
                break;
            }
        }
        // In a battle with nobody near enough to notice: the nearest foe it can see further off, once a second
        if (hc.target == NO_OBJECT && !besieger && hc.battleLeft > 0.0f && (hc.battleLookIn -= dt) <= 0.0f) {
            hc.battleLookIn = BATTLE_LOOK_SECONDS + staggerOf(h, BATTLE_LOOK_SECONDS);
            ObjectId best = NO_OBJECT;
            float bestGap = 0.0f;
            for (ObjectId p : everyone) {
                if (p == h || factionOf(w, p) == hFaction || !standing(p)) continue;
                const float gap = combatGap(w, h, p, hRanged);
                if (gap > BATTLE_SIGHT_RANGE || (best != NO_OBJECT && gap >= bestGap)) continue;
                if (!unitsHostile(w, h, p) || !canStrike(w, h, p) || !canSee(w, t, h, p)) continue;
                best = p;
                bestGap = gap;
            }
            if (best != NO_OBJECT) hc.target = best;
        }
    }

    PROFILE_LAP(lap, "combat: players");
    for (ObjectId p : players) {
        if (!standing(p)) continue;
        Combat& pc = *w.get<Combat>(p);
        if (const AttackOrder* ao = w.get<AttackOrder>(p)) {
            if (targetable(w, ao->target) && canStrike(w, p, ao->target)) {
                if (pc.target != ao->target) {
                    pc.target = ao->target;
                    drinkForFight(w, p, pc);
                }
                continue;
            }
            w.remove<AttackOrder>(p);
            pc.target = NO_OBJECT;
        }
        if (pc.target != NO_OBJECT && targetable(w, pc.target) && combatGap(w, p, pc.target, rangedNow(w, p)) <= reachOf(w, p) &&
            canSee(w, t, p, pc.target) && canStrike(w, p, pc.target)) {
            continue;
        }
        if (isPassive(w, p) || isBlocking(w, p)) {
            pc.target = NO_OBJECT;
            continue;
        }
        pc.target = pickInReach(w, t, p, hostiles);
        if (pc.target != NO_OBJECT) drinkForFight(w, p, pc);
    }

    PROFILE_LAP(lap, "combat: slots");
    assignAttackSlots(w, t, everyone, standing, dt);

    PROFILE_LAP(lap, "combat: strikes");
    for (ObjectId e : everyone) {
        if (!w.has<Combat>(e) || !w.has<Transform>(e) || !standing(e)) continue;
        Combat& c = *w.get<Combat>(e);
        if (c.target == NO_OBJECT || c.swingLeft > 0.0f) continue;
        if (isBlocking(w, e)) continue;
        const ObjectId foe = c.target;
        const float reach = reachOf(w, e);
        if (!targetable(w, foe) || combatGap(w, e, foe, rangedNow(w, e)) > reach || !canSee(w, t, e, foe) || !canStrike(w, e, foe)) continue;
        if (usesAttackSlot(w, e)) {
            const AttackSlot* held = w.get<AttackSlot>(e);
            if (!held || held->target != foe || held->slot < 0) continue;
        }
        strike(w, rng, e, foe);
    }
}
