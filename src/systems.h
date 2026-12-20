#pragma once
#include <atomic>
#include <vector>
#include "components.h"
#include "ecs.h"
#include "rng.h"
#include "terrain.h"

// A unit or a mob of this faction with the parts every entity has: yours, or hostile or neutral by its faction's reputation
ObjectId makeEntity(World& w, const Transform& at, int faction);
Dialogue defaultDialogue();
// A new random level: your faction and the others as the scenario (scenario.h) starts them
struct Scenario;
// withFactions false leaves out the camps and the people (yours and theirs): the resource nodes and the wild animals alone
void setupWorld(World& w, Terrain& t, Rng& rng, const Scenario& scenario, bool withFactions = true);
// The camps of the NPC factions a level (LevelInfo) gives a spawn to, as the scenario starts them, once a game on it begins
void placeLevelFactions(World& w, Terrain& t, Rng& rng, const Scenario& scenario);
// Where a random layout on this ground puts your start and each faction's camp, without building it. setupWorld puts
// them in the same places, so New Game can show them. cancel, when set, stops it early (an empty plan).
struct CampPlan {
    int faction = 0;
    float x = 0.0f, z = 0.0f;
    bool roomy = false;   // with open ground all round it, CAMP_ROOM tiles out
};
struct LayoutPlan {
    float spawnX = 0.0f, spawnZ = 0.0f;
    std::vector<CampPlan> camps;
};
constexpr float CAMP_ROOM = 10.0f;
// playerCamp is ignored for the picture: all 16 colored factions are shown, the same as in the game whichever one you are
LayoutPlan planRandomLayout(Terrain& t, bool playerCamp, const std::atomic<bool>* cancel = nullptr);

// Where each of the 16 colored factions (a slot of the loop, factions.h) goes on this ground. Spread: evenly over the biggest landmass,
// and what does not fit there over the next biggest. Scattered: at random, with at least half an Altar's claim of walkable ground. Nomadic:
// at random on walkable ground outside every claim, with no Altar. Eliminated: nowhere to be had.
enum class LandTier : int { Spread = 0, Scattered, Nomadic, Eliminated };
struct FactionLanding {
    LandTier tier = LandTier::Eliminated;
    float x = 0.0f, z = 0.0f;
};
struct FactionLandPlan {
    std::vector<FactionLanding> slots;   // by slot
    std::vector<Vec2> open;              // the middles of ground with open room all round it, over all the land looked at
};
FactionLandPlan planFactionLand(Terrain& t, const std::atomic<bool>* cancel = nullptr);
// What setupWorld found for the factions, for the messages: a faction in the first set found no land and is nomadic (it has units and no
// Altar), one in the second was eliminated (it has none). A World resource.
struct FactionLandNotes {
    std::vector<int> nomadic, eliminated;
    // Where setupWorld put the first of your units (just north of your camp, if you have one): the rest of your party is put there too
    bool startSet = false;
    Vec2 start;
};
// Puts these units on the nearest free tiles round the Altar of a faction, nearest first: tiles no prop stands on and no other unit has. A
// faction with no Altar leaves them where they are.
void placeUnitsRoundAltar(World& w, Terrain& t, int faction, const std::vector<ObjectId>& units);

void ensurePlayerUnits(World& w, Terrain& t, Rng& rng, int count);
void ensurePlayerMobs(World& w, Terrain& t, Rng& rng, const std::vector<MobKind>& kinds, int firstSlot);
ObjectId spawnMob(World& w, const Terrain& t, Rng& rng, MobKind kind, int faction, float x, float z);
// A whole unit of this faction, standing just here: a player unit, or an NPC with its gear and its faction's patrol
ObjectId spawnUnit(World& w, const Terrain& t, Rng& rng, int faction, float x, float z);
Stats mobStats(MobKind kind, Rng& rng);
void finishDying(World& w, ObjectId u);
bool canHoldItem(World& w, ObjectId unit, int item);
bool inventoryLocked(World& w, ObjectId unit);

Stats randomStartingStats(Rng& rng);

BodyType randomBodyType(Rng& rng);
std::string randomUnitName(Rng& rng, BodyType body, const std::vector<std::string>& taken);

void spawnGroundItems(World& w, Terrain& t, Rng& rng, int perItem);
// count items of random kinds on walkable ground within range tiles of where a random layout puts your start
void spawnStartItems(World& w, Terrain& t, Rng& rng, int count, float range);
// At the start of a game: every faction of people (not of mobs) with units gets an Altar if it has none and there is room,
// and its units become some citizens, who stay near the Altar, and some military, who patrol its claim
void settleFactionHomes(World& w, Terrain& t);

void issueMoveOrder(World& w, Terrain& t, const std::vector<ObjectId>& units, Vec2 clickPoint);
void issueFormationOrder(World& w, Terrain& t, const std::vector<ObjectId>& units, Vec2 point, const FormationSpec& spec);
// Units take up the shape where they are, or if they are on the way somewhere, on their way there
void reformUnits(World& w, Terrain& t, const std::vector<ObjectId>& units, const FormationChoice& choice);
// What dragging from a to b asks for: centred on a and reaching out to b, across the drag, looking away from where the units are now
FormationSpec formationFromDrag(World& w, const std::vector<ObjectId>& units, Vec2 a, Vec2 b, const FormationChoice& choice, Vec2& point);
// Where an order would put them, to show while dragging
std::vector<Vec2> previewFormation(World& w, const Terrain& t, const std::vector<ObjectId>& units, Vec2 point, const FormationSpec& spec);
void steerUnits(World& w, const std::vector<ObjectId>& units, Vec2 target);

void issuePickupOrder(World& w, Terrain& t, const std::vector<ObjectId>& units, ObjectId item);
void issuePickupChain(World& w, Terrain& t, const std::vector<ObjectId>& units, const std::vector<ObjectId>& items);
void pickupChainSystem(World& w, Terrain& t);

void issueAttackOrder(World& w, const std::vector<ObjectId>& units, ObjectId target);
void issueTalkOrder(World& w, const std::vector<ObjectId>& units, ObjectId npc, bool trade = false, bool shop = false);
void issueFollowOrder(World& w, const std::vector<ObjectId>& units, ObjectId target);
void issueDefendOrder(World& w, const std::vector<ObjectId>& units, ObjectId ward);
void defendSystem(World& w);
void makeHostile(World& w, ObjectId unit);
void clearTalkOrders(World& w);

void squadSystem(World& w, float dt, bool running = false);
void steeringSystem(World& w, Terrain& t, float dt, bool running = false);
int pickupSystem(World& w, Terrain& t);
void cleanupActiveSquads(World& w);
void needsSystem(World& w, int hours, double gameSeconds = 0.0);

void issuePropOrder(World& w, Terrain& t, const std::vector<ObjectId>& units, ObjectId prop, PropAction action);
enum class WorkStart { Started, TooFar, Full, NoInput, Locked, NotLocked, SkillTooLow, PickFailed };
WorkStart tryStartWork(World& w, ObjectId unit, ObjectId prop);
struct PropArrival {
    ObjectId unit = NO_OBJECT;
    ObjectId prop = NO_OBJECT;
    PropAction action = PropAction::Use;
    bool taken = false;
    bool started = false;
    bool unreachable = false;
    bool locked = false;
    bool placed = false;
    bool corpse = false;
    bool notAnimal = false;   // only an animal goes in a Taming Cage
    bool occupyBanned = false;
    WorkStart craft = WorkStart::Started;
    bool automatic = false;
};
std::vector<PropArrival> propOrderSystem(World& w, Terrain& t);
// What a unit keeps on it when it hauls by itself: its Bombs, and the ammunition of the ranged weapon in its hand. An
// NPC raider stays armed, and a citizen archer keeps its arrows. A store order you give stores those too.
bool keptOnHand(World& w, ObjectId unit, int item);
// Puts what the unit carries (that item only, if not 0) into the store; a haul task (automatic) leaves keptOnHand items
int storeCarried(World& w, ObjectId unit, ObjectId prop, int item, bool automatic = false);
// Deposit all (a store's menu): everything the unit carries but what it keeps on hand, and everything in the Wheelbarrow or Wagon
// it holds, that the store takes, as far as there is room. Logs it for a unit of yours. The number of items moved.
int depositAll(World& w, ObjectId unit, ObjectId prop);
// How many items Deposit all would offer the store, room or not: 0 when the unit has nothing it takes
int depositableCount(World& w, ObjectId unit, ObjectId prop);

constexpr int AUTO_LOAD = 10;
constexpr float AUTO_RESUME_SECONDS = 8.0f;
void automationSystem(World& w, Terrain& t, float dt, Rng& rng);
// With an Auto-Harvest task of this prop kind, the unit also gets Auto-Haul to the nearest store of its faction that takes
// what it yields: the Wood Stockpile for logs, the Stone Stockpile for stone, any storage otherwise. The store, or NO_OBJECT
ObjectId addHaulForHarvest(World& w, ObjectId u, int propKind);
void wildMobSystem(World& w, Terrain& t, Rng& rng, float dt);
struct WorkGain {
    enum class Kind { Item, Unlocked, LockpickFailed, Trained };
    ObjectId unit = NO_OBJECT;
    int item = 0;
    Kind kind = Kind::Item;
    float xp = 0.0f;
    int propKind = -1;
};
std::vector<WorkGain> workSystem(World& w, double gameSeconds, Rng& rng);
WorkStart tryStartUnlock(World& w, ObjectId unit, ObjectId prop);
enum class CraftState { Ready, NoInput };
CraftState craftStateOf(World& w, ObjectId prop);
void propStorageChanged(World& w, ObjectId prop);
bool propInTheWay(World& w, ObjectId unit, ObjectId prop);
ObjectId propOccupant(World& w, ObjectId prop);
bool propAcceptsItem(PropKind kind, int item);
// Store categories: what kind an item is, whether a prop kind is a general store with Allowed Items, what one allows,
// and whether this prop takes the item (its kind takes it and, for a general store, its kind is allowed)
StoreCategory storeCategoryOf(int item);
bool hasStoreFilter(PropKind kind);
std::uint32_t storeFilterOf(World& w, ObjectId prop);
bool propTakesItem(World& w, ObjectId prop, int item);
Storage startingStorage(PropKind kind, Rng& rng);
int recipeOutput(PropKind kind, int input);
bool lockedIn(World& w, ObjectId u);
ObjectId occupiedProp(World& w, ObjectId u);
bool cannotAct(World& w, ObjectId u);
bool cannotTakeOrder(World& w, ObjectId u);
void breakFree(World& w, ObjectId u);
bool canBeCarried(World& w, ObjectId target);

constexpr float CARRY_REACH = 1.2f;
constexpr int RECOVERY_HEALTH = 10;
void knockOut(World& w, ObjectId u);
void downedSystem(World& w);
constexpr double CORPSE_BONES_HOURS = 24.0;
void corpseDecaySystem(World& w, double gameSeconds);
constexpr double BONES_DECAY_HOURS = 24.0;
void bonesDecaySystem(World& w, double gameSeconds);
constexpr double GROUND_FOOD_HOURS = 24.0;
void groundFoodSystem(World& w, double gameSeconds);
struct WakeChanges {
    std::vector<ObjectId> woke, died;
};
WakeChanges unconsciousSystem(World& w, double gameSeconds);
inline bool canPlayDead(World& w, ObjectId u) { return w.has<Commandable>(u) && !w.has<Mob>(u); }
bool hostileNear(World& w, ObjectId u);
void playDeadSystem(World& w);
void leaveOpenLocksSystem(World& w, Terrain& t);
void occupyBanSystem(World& w, float dt);
void patrolSpawnSystem(World& w, Terrain& t, float dt);
bool issueCarryOrder(World& w, Terrain& t, const std::vector<ObjectId>& units, ObjectId target);
void putDown(World& w, ObjectId carrier);
bool issueLootOrder(World& w, Terrain& t, const std::vector<ObjectId>& units, ObjectId target);
constexpr float LOOT_RANGE = 2.0f;
bool lootTake(World& w, ObjectId looter, ObjectId target, bool gear, int slot, std::string& why);
int lootAll(World& w, ObjectId looter, ObjectId target);
struct CarryEvents {
    std::vector<ObjectId> picked;
    std::vector<std::pair<ObjectId, ObjectId>> loot;
};
CarryEvents carrySystem(World& w);

void passiveCraftSystem(World& w, double gameSeconds);
enum class PassiveState { Burning, NoFuel, OutputFull };
PassiveState passiveStateOf(World& w, ObjectId prop);

std::vector<EmoteId> emotesOf(World& w, ObjectId u);
std::string taskNameOf(World& w, ObjectId u);
bool unitIdle(World& w, ObjectId u);

bool disbandUnit(World& w, ObjectId u);
