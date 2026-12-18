#pragma once
#include <map>
#include <string>
#include <vector>

class World;

constexpr int FACTION_PLAYER = 0;
// Units of no faction: disbanded units, the Wandering Trader, a unit spawned with none, and the wild animals (each kind
// kept in its own mob faction, shown as Factionless). They may not hold an Altar. Factionless Kobolds are not one
// another's allies, only neutral: whether one helps another is its Aid rule. Wild animals of one kind, or of kinds that
// go together (mobKindsFriendly), are allies and come to one another's aid.
constexpr int FACTION_FACTIONLESS = 6;

// The 16 colored factions (data/factions.txt, ids PALETTE_FIRST_ID and up, one per slot) sit on a loop in the order they are listed: their
// reputation with one another is set by how far apart they are round it (neighbors are the closest allies, the far side the bitterest
// enemies). You are one of them, the slot you pick in character creation: your faction (id 0) takes that slot's name, color and place on
// the loop, and the other 15 run themselves. No two factions have the same color.
constexpr int PALETTE_COUNT = 16;
constexpr int PALETTE_FIRST_ID = 100;
constexpr int PALETTE_DEFAULT_SLOT = 12;   // the slot of a save from before the colors, and of a level built with none picked
inline int paletteFactionId(int slot) { return PALETTE_FIRST_ID + slot; }

constexpr int REP_MIN = -100;
constexpr int REP_MAX = 100;
constexpr int REP_HOSTILE = -25;
constexpr int REP_ALLIED = 50;
constexpr int REP_KO_PENALTY = 5;
constexpr int REP_DEATH_PENALTY = 5;
constexpr int TRADE_MARKUP_MAX = 200;

struct FactionColor {
    float r = 1.0f, g = 1.0f, b = 1.0f;
};

// ---- A faction's rules for those outside it (data/factions.txt; yours can be changed in play, in Faction Rules) ----
// How it takes to the Factionless: as friends (allies), as anyone else (neutral), or as enemies
enum class StanceRule : int { Friendly = 0, Neutral, Hostile, Count };
// An outsider (neither ally nor enemy) standing in its claim: let be, warned and attacked if it stays, or attacked
enum class TrespassRule : int { Ignore = 0, Warn, Attack, Count };
// A hostile unit it has knocked out: left lying, locked in a Prisoner Cage of its own, carried out of its claim, or killed
enum class DownedBodyRule : int { Leave = 0, Cage, CarryOut, FinishOff, Count };
// What it takes from that unit first, each taking what the one before it does: nothing, its food, its weapons too (main
// hand and off hand), or its whole pack too. What the taker can't hold is dropped beside it.
enum class DownedTakeRule : int { Nothing = 0, Food, Weapons, Everything, All, Count };   // All: Loot All, their worn armor too
// Whom it trades with: no one, its allies, anyone not hostile but the Factionless, or anyone not hostile
enum class TradeRule : int { Nobody = 0, Allies, NotFactionless, Anyone, Count };
// Whom it takes in: no one, an outsider it rescued that wakes in its bed, a Factionless unit that lingers in its claim, or both
enum class RecruitRule : int { Never = 0, Rescued, Factionless, Both, Count };
// Whom its units rescue and share food with: their own faction only, its allies too, or anyone not hostile
enum class AidRule : int { Own = 0, Allies, Anyone, Count };

// How an NPC faction orders its building: finishing the Perimeter before any other building, the nearest first, or the base before
// the Perimeter
enum class BuildOrder : int { PerimeterFirst = 0, Balanced, BaseFirst, Count };
// When its Perimeter's gates are kept shut: in its units' sleeping hours, always (opened only for those who ask), or never
enum class GateRule : int { Sleep = 0, AlwaysShut, AlwaysOpen, Count };

struct FactionRules {
    StanceRule factionless = StanceRule::Neutral;
    TrespassRule trespass = TrespassRule::Ignore;
    DownedBodyRule downedBody = DownedBodyRule::Leave;
    DownedTakeRule downedTake = DownedTakeRule::Nothing;
    TradeRule trade = TradeRule::Anyone;
    int markup = 0;   // percent added to what it asks in trade
    RecruitRule recruit = RecruitRule::Never;
    AidRule aid = AidRule::Allies;
    // How an NPC faction runs itself (yours are set by you): the share of its units that are Fortified (guard the Perimeter) and the
    // share that are military (roam); the rest are citizens. By default 23 and 10 percent, which for the 30 units a faction starts with is 7
    // Fortified, 3 military and 20 citizens. Looked at once an hour. And its building order and gate hours.
    int fortified = 23;
    int military = 10;
    BuildOrder buildOrder = BuildOrder::PerimeterFirst;
    GateRule gates = GateRule::Sleep;
    // DEMO play (yours only; an NPC faction always runs itself): 0 off, 1 non-military (your citizens and Fortified run as an NPC
    // faction's: building by need, the Perimeter, the Fortified share, gate hours; your squads stay yours), 2 the whole faction (your
    // military too). Your own orders still come first. Raid Mode: 1 your haulers haul by themselves, 2 the whole raid. runsByItself
    int demo = 0;
    bool operator==(const FactionRules& o) const {
        return factionless == o.factionless && trespass == o.trespass && downedBody == o.downedBody && downedTake == o.downedTake &&
               trade == o.trade && markup == o.markup && recruit == o.recruit && aid == o.aid && fortified == o.fortified &&
               military == o.military && buildOrder == o.buildOrder && gates == o.gates && demo == o.demo;
    }
    bool operator!=(const FactionRules& o) const { return !(*this == o); }
};

// The rules as key=value words (factionless=hostile trespass=attack ...), as factions.txt and saves write them
std::string factionRulesText(const FactionRules& r);
// Reads such words into r, leaving the rules not named as they are. False on a word it does not know.
bool parseFactionRules(const std::string& text, FactionRules& r, std::string& err);

// What the Faction tab's menu offers for a row: each value with its label (a number row: the usual percents), whether the row is a
// number a Custom entry can set exactly (and its largest), and a row's value read and set by number
struct RuleChoice {
    std::string label;
    int value = 0;
};
// The rows of the Faction Rules window, and the language keys of each one's values
enum class RuleRow : int { Factionless = 0, Trespass, DownedBody, DownedTake, Trade, Markup, Recruit, Aid, Demo, Fortified, Military, Build, Gates, Count };
// The rows of the Faction Rules window (yours): those for outsiders, and DEMO play. The rest are for the factions that run themselves
// (data/factions.txt), which have no DEMO play row.
inline constexpr int PLAYER_RULE_ROWS = (int)RuleRow::Fortified;
std::vector<RuleChoice> ruleChoices(RuleRow row);
bool ruleIsNumber(RuleRow row);
int ruleNumberMax(RuleRow row);
int ruleCurrent(const FactionRules& r, RuleRow row);
void setRule(FactionRules& r, RuleRow row, int value);
const char* ruleRowKey(RuleRow row);
const char* ruleRowTipKey(RuleRow row);
// The word a row has in factions.txt, in saves and in scenario files ("trade", "build")
const char* ruleRowWord(RuleRow row);
// The value of one row of r as text for the window
std::string ruleValueText(const FactionRules& r, RuleRow row);
// Steps one row's value up or down (the markup by 5 percent), wrapping round
void stepRule(FactionRules& r, RuleRow row, int delta);

struct FactionDef {
    int id = 0;
    std::string nameKey;
    int number = 0;   // a test faction's number, put into its name ("Test Faction {0}")
    FactionColor color;
    int units = 0;
    bool playerControlled = false;   // "control=player": its units are yours to order. The rest run themselves.
    // The diplomat that speaks for it ("diplomat=<id>", an id in data/diplomats.txt): one to a faction, never chosen apart from it. Yours is the one
    // of the color you are. 0: none named, so it is given one of those left (diplomats.h).
    int diplomat = 0;
    FactionRules rules;
};

bool loadFactions(const std::string& text, std::string& err);

// Test factions, for the Debug Room's raid tournament (docs/raid-tournament.md), which needs more factions than the 15 colored NPC ones:
// `count` of them (TEST_FACTION_MOST at most), ids TEST_FACTION_FIRST_ID and up, each "Test Faction N" in a color of its own, running
// themselves with the default rules. They are in factions() while set; 0 takes them away (a test sets them for its run, and any game
// starting clears them). Not saved.
inline constexpr int TEST_FACTION_FIRST_ID = 300;
inline constexpr int TEST_FACTION_MOST = 64;
void setTestFactions(int count);
int testFactionCount();

// Which slot of the loop (0 to PALETTE_COUNT - 1) is yours. Setting it to one the table does not have is refused (false) and leaves it as
// it was. Yours is the slot out of the 16 that the other 15 do not hold, so two factions never share a color.
int playerSlot();
bool setPlayerSlot(int slot);
// The slot a faction holds on the loop: its own for a colored faction, yours for the Player Faction, -1 for any other
int factionSlot(int faction);
// A level (level.h) does not say which colored faction is which: the 15 that run themselves are NPC Faction 1 to 15, counted round the loop from
// the color you are (1 is the next one after yours), and a level file keeps them as LEVEL_NPC_CODE + their number. What they are is worked out
// when a game starts, from the color picked then.
inline constexpr int LEVEL_NPC_FACTIONS = PALETTE_COUNT - 1;
inline constexpr int LEVEL_NPC_CODE = 200;
// The faction a level's code stands for with the color that is yours now (any other number is itself)
int resolveLevelFaction(int code);
// The code a colored faction has in a level, with the color that is yours now (the level editor's world has slot 0 as yours)
int levelFactionCode(int faction);
// 1 to LEVEL_NPC_FACTIONS for an NPC code, else 0
int levelNpcNumber(int code);
// The colored faction the table lists for a slot, yours included (its name key and color are what you take), or null
const FactionDef* paletteFaction(int slot);
// How two slots stand on the loop, -100 to 100: +100 for neighbors down to -100 on the far side
int loopReputation(int slotA, int slotB);

// The factions in play: yours (id 0, as the slot you picked), the other colored ones, the Factionless and the mobs
const std::vector<FactionDef>& factions();
const FactionDef* findFaction(int id);
// A faction's name; yours is the one you typed in character creation, else its color's ("Ember Faction")
std::string factionName(int id);
// The name you gave your faction, sanitized like a unit's name (party.h cleanName); empty is the color's name
const std::string& playerFactionName();
void setPlayerFactionName(const std::string& name);
FactionColor factionColor(int id);
bool factionPlayerControlled(int id);

// A faction's rules in this world: the table's, or what was set for it in play
const FactionRules& factionRules(World& w, int faction);
// Whether the simulation runs this faction's part by itself, as an NPC Avatar would: an NPC faction's always (factionRunsItself), yours
// where your DEMO play covers it (FactionRules::demo: its citizens and Fortified from Non-military, its military from Whole faction).
// The NPC systems ask this rather than 'not yours', so no NPC system is copied for DEMO play
bool runsByItself(World& w, int faction, bool military = false);
void setFactionRules(World& w, int faction, const FactionRules& r);
// The factions whose rules were changed in play, for the save
std::map<int, FactionRules> changedFactionRules(World& w);
void setChangedFactionRules(World& w, const std::map<int, FactionRules>& changed);

int defaultReputation(int a, int b);
// A world resource: with on set, every two different factions (yours and the NPC factions alike; not the Factionless or
// the wild animals, which keep their own rules) are at war, whatever the loop says. The Debug Room's Combat scene sets it,
// so every side fights every other. Not saved.
// Every faction at peace with every other (the Debug Room's Siege, where factions build side by side): mobs keep their own rules
struct EveryoneAtPeace {
    bool on = false;
};
struct EveryoneAtWar {
    bool on = false;
};
int reputation(World& w, int a, int b);
bool factionsHostile(World& w, int a, int b);
// Two factions are allies, or one and the same (but two Factionless units are not)
bool factionsAllied(World& w, int a, int b);
// Whether a unit of helper's faction rescues and shares food with one of helped's, by helper's Aid rule
bool factionAids(World& w, int helper, int helped);
// Whether these two factions trade, both ways, by each one's Trade rule
bool factionsTrade(World& w, int a, int b);
int tradeMarkup(World& w, int faction);
// Whether a faction may hold an Altar and the claim around it: all but the Factionless and the mobs (boss and wild alike)
bool factionCanClaim(int faction);
// Whether a faction's units are run by an NPC Avatar: it holds an Altar's claim and is not yours. An NPC faction is a faction like yours,
// with the same lists, schedules and rules (behavior_groups.h), and the Avatar makes the decisions a player would (npc_roles.h).
bool factionRunsItself(int faction);

std::map<int, int> playerReputation(World& w);
const std::vector<FactionDef>& reputationFactions();
int reputationFactionCount();
void setPlayerReputation(World& w, const std::map<int, int>& standings);
int changePlayerReputation(World& w, int faction, int delta);
