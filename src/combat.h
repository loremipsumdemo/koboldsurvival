#pragma once
#include <string>
#include <vector>
#include "components.h"
#include "ecs.h"
#include "stats.h"
#include "rng.h"
#include "sounds.h"
#include "game_log.h"
#include "world_labels.h"
#include "encumbrance.h"
#include "experience.h"

class Terrain;
#include "hostility.h"
#include "spatial.h"

inline void leaveSquad(World& w, ObjectId u) {
    if (const ActiveSquadMember* sm = w.get<ActiveSquadMember>(u)) {
        if (ActiveSquad* sq = w.get<ActiveSquad>(sm->squad); sq && sq->size > 0) --sq->size;
        w.remove<ActiveSquadMember>(u);
    }
}

constexpr int BASE_HP = 50;
constexpr int HP_PER_VITALITY = 5;
constexpr float UNARMED_ATTACK = 3.0f;
constexpr float UNARMED_WEIGHT = 0.5f;
constexpr float STRENGTH_ATTACK = 0.2f;
constexpr float MITIGATION_K = 50.0f;
constexpr float BLOCK_DAMAGE = 0.25f;
constexpr float ATTACK_REACH = 1.6f;
constexpr float TALK_RANGE = 1.3f;   // a little more than two units touching
constexpr float AGGRO_RANGE = 6.0f;
constexpr float LEASH_RANGE = 12.0f;
// In a battle (an NPC unit or beast that fought or was hit in the last BATTLE_MEMORY_SECONDS), a unit with nobody to fight
// looks for the next foe it can see within BATTLE_SIGHT_RANGE, not only AGGRO_RANGE, and chases one that far, so a fight
// goes on to its end instead of the last of each side standing a few tiles out of each other's notice
constexpr float BATTLE_MEMORY_SECONDS = 60.0f;
constexpr float BATTLE_SIGHT_RANGE = 64.0f;
constexpr float BATTLE_LOOK_SECONDS = 1.0f;
constexpr float WITNESS_RANGE = 9.0f;
constexpr float SNEAK_NOTICE_RANGE = 0.6f;
constexpr float SNEAK_NOTICE_FAIL = 0.20f;
constexpr float BLOCK_MODE_FACTOR = 2.0f;
constexpr float BLOCK_MODE_CAP = 0.75f;
constexpr float HOSTILE_WALK_SPEED = 2.2f;  // tiles per second
constexpr float CHASE_STOP_SHARE = 0.8f;
constexpr float CHASE_RESUME_SHARE = 0.95f;   // melee: stops at the share above, and only sets off again past this one

// At most this many melee fighters can attack one target. The rest wait in a loose ring outside, and look for another foe.
constexpr int ATTACK_SLOTS = 5;
constexpr float ATTACK_SLOT_RADIUS = 1.2f;
// A fighter that cannot strike its target and comes no nearer to it (by CLOSE_PROGRESS) in CLOSE_STALL_SECONDS is pinned: it
// turns to the nearest other foe it can see and leaves the old one alone for CLOSE_SHUN_SECONDS
constexpr float STRIKING_SLACK = 0.1f;         // this past its reach still counts as striking: it holds its ground (steering.cpp)
constexpr float CLOSE_PROGRESS = 0.25f;
constexpr float CLOSE_STALL_SECONDS = 3.0f;
constexpr float CLOSE_SHUN_SECONDS = 8.0f;
constexpr size_t CLOSE_FOES_TRIED = 8;         // the best foes asked whether it can see them
constexpr float CLOSE_BODY_SLACK = 3.0f;       // centre distance less this is never more than the gap to a foe, the biggest beast too
constexpr float CLOSE_CROWD_WEIGHT = 1.5f;     // tiles further it will go for a foe with one fewer standing round it
// A melee fighter that comes no nearer to its slot's spot (by SLOT_PROGRESS) in SLOT_STALL_SECONDS finds its target blocked
// (others stand between): it leaves every slot round that target for SLOT_BLOCKED_SECONDS, waits its turn, and so turns to a
// foe with room
constexpr float SLOT_PROGRESS = 0.3f;   // tiles nearer its slot's spot over each SLOT_STALL_SECONDS
constexpr float SLOT_STALL_SECONDS = 1.0f;
constexpr float SLOT_BLOCKED_SECONDS = 15.0f;   // longer than trying every slot takes, so a jammed fighter runs out and turns elsewhere
constexpr float ATTACK_SLOT_CLAIM_RANGE = 6.0f;   // from further off, a fighter just heads for the target
constexpr float ATTACK_WAIT_RADIUS = 2.6f;
constexpr float ATTACK_WAIT_NEAR = 1.9f;
constexpr float ATTACK_WAIT_FAR = 3.2f;
constexpr float ATTACK_WAIT_LOOK_SECONDS = 0.5f;

// Taking damage slows movement for a moment. More hits restart the moment, but don't slow it further.
constexpr float DAMAGE_SLOW_SECONDS = 0.6f;
constexpr float DAMAGE_SLOW_FACTOR = 0.5f;

struct CombatNumbers {
    int maxHp = 0;
    float attack = 0.0f;
    float defense = 0.0f;
    float mitigation = 1.0f;
    float accuracy = 0.0f;
    float dodge = 0.0f;
    float blockChance = 0.0f;
    float swingTime = 1.0f;
    bool ranged = false;
    float reach = ATTACK_REACH;
};

struct RangedProfile {
    float range = 0.0f;
    float accuracyAdd = 0.0f;
    float damageMul = 1.0f;
    float shotTimeMul = 1.0f;
    const char* ammoTag = "";
};
const RangedProfile* rangedProfileOf(int item);
inline bool isRangedWeapon(int item) { return rangedProfileOf(item) != nullptr; }

CombatNumbers deriveCombat(const Stats& s, const Equipment& worn, float buffAttack);
CombatNumbers numbersOf(World& w, ObjectId e);

// How strong bosses are: their health and their damage are multiplied by these. Set by balancing sieges in the Debug Room (a
// boss that usually takes the Altar is made weaker, one that usually falls is made stronger: by its health first)
// 0.4: eight factions of 64 archers fell on average in wave 2.75 and 2.50 (target 3); at 0.6 in 1.75 to 2.50, at 1.0 in 1.6 to 1.9
constexpr float BOSS_HEALTH = 0.4f;
constexpr float BOSS_DAMAGE = 1.0f;
struct BossTuning {
    float health = BOSS_HEALTH;
    float damage = BOSS_DAMAGE;
};
inline float bossHealth(World& w) { return w.resource<BossTuning>().health; }
// A creature with this many times its usual health (the Debug Room's tests: a foe that lasts). Not saved.
struct HealthScale {
    float times = 1.0f;
};
inline float bossDamage(World& w) { return w.resource<BossTuning>().damage; }

int maxHealthFor(const Stats& s);

enum class Outcome { Miss, Dodge, Hit };

struct SwingResult {
    Outcome outcome = Outcome::Miss;
    bool blocked = false;
    int damage = 0;
};

SwingResult resolveSwing(const CombatNumbers& attacker, const CombatNumbers& defender, bool defenderDown,
                         float landRoll, float blockRoll, float spreadRoll);

std::string nameOf(World& w, ObjectId e);

bool isDowned(World& w, ObjectId e);

bool inPrisonerCage(World& w, ObjectId e);

void ensureCombat(World& w, ObjectId e);

bool isPassive(World& w, ObjectId e);
bool isBlocking(World& w, ObjectId e);
bool isSneaking(World& w, ObjectId e);
float reachOf(World& w, ObjectId e);
// How far a creature's body reaches out from its middle, in tiles: 0.5 for a unit or a beast drawn by a picture; a beast drawn by a
// model (the bosses: 9.6 high, about 5 tiles across) BODY_RADIUS_PER_HEIGHT of its model's height. A melee reach is counted from the
// edge of the striker's body, plus BOSS_EXTRA_REACH for a boss, and to the edge of the one struck (combatGap).
inline constexpr float BODY_RADIUS = 0.5f;
inline constexpr float BODY_RADIUS_PER_HEIGHT = 0.25f;
inline constexpr float BOSS_EXTRA_REACH = 1.0f;
float bodyRadius(World& w, ObjectId e);
// Whether it fights at range now (a ranged weapon with ammunition)
bool rangedNow(World& w, ObjectId e);
// Whether it takes one of the places round its foe to strike from (a melee fighter of a unit's size)
bool usesAttackSlot(World& w, ObjectId e);

Equipment randomHostileGear(Rng& rng);

void combatSystem(World& w, const Terrain& t, Rng& rng, float dt);
bool canSee(World& w, const Terrain& t, ObjectId a, ObjectId b);
Vec2 attackSlotSpot(const Transform& target, int slot);
