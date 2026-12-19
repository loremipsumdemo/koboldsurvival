#pragma once
#include <map>
#include <string>
#include <vector>
#include "ecs.h"
#include "rng.h"

// Diplomats: not units on the field but the voice between factions (called patrons before; old saves' "patron" lines, the
// old "patron=" faction word and the old patronDialogue setting are still read). A figure for each faction that claims land, no two the same, and never chosen apart from the faction: each faction's row in
// data/factions.txt names its own (diplomat=<id>), and you have the diplomat of the color you are. They are not units in the world: they speak for
// their faction in a line of dialogue (the Diplomat Dialogue banner at the top of the screen) whenever something happens between two factions, a
// call from the faction that did it and a response from the other. Their portraits are drawn tinted by their faction's color. data/diplomats.txt
// lists them; their names and descriptions are DIPLOMAT_nn_NAME and DIPLOMAT_nn_DESC in the language files, and their pictures are
// data/profile/diplomat/<picture>.

struct DiplomatInfo {
    int id = 0;
    std::string picture, mbti, nameKey, descKey;
};
bool loadDiplomats(const std::string& text, std::string& err);
const std::vector<DiplomatInfo>& diplomats();

// Which diplomat (an index into diplomats()) each faction has. Saved.
struct Diplomats {
    std::map<int, int> byFaction;
};
// The faction's diplomat, or -1 (a faction that claims no land, or none given yet)
int diplomatOf(World& w, int faction);
// Which faction has this diplomat, or -1
int diplomatHolder(World& w, int diplomat);
// A new game: every faction that claims land is given its own diplomat, the one its row of data/factions.txt names (yours is the one of the color
// you are). A faction whose row names none, or one already taken, is given one of those left, in the order they are listed.
void newDiplomats(World& w);
// A loaded game is brought into line the same way: a save from before diplomats were bound to their factions has its diplomats put right
void ensureDiplomats(World& w);

// What happened between two factions, for their diplomats to speak of: the call is the diplomat of the one that did it (the caller), the response
// is the diplomat of the other (the responder).
enum class DiplomatEvent { Raid = 0, Hostile, Allied, Trade, Rescue, Attack, Kill, Trespass, Damage, Caged, Idle, Count };
// Said by the sim; the banner (app_diplomat.cpp) takes these, if both factions have a diplomat
struct DiplomatCue {
    DiplomatEvent event = DiplomatEvent::Raid;
    int caller = 0, responder = 0;
};
struct DiplomatTalk {
    std::vector<DiplomatCue> out;
};
void diplomatEvent(World& w, DiplomatEvent event, int caller, int responder);
// The language keys of an event's two lines (DIPLOMAT_<EVENT>_CALL, _RESPONSE)
const char* diplomatEventKey(DiplomatEvent event);

// A diplomat's line with its names marked: CHAT_MARK_ON starts a name (a person, place, faction or item), CHAT_MARK_OFF ends it, so the
// banner shows them in a color of their own. Made from a language key whose {0} is the faction spoken to (name). Marked are {0}, whatever
// the text marks with <h>...</h> (places, items), and every faction's name, its short name (COLORNAME_<color>) and every diplomat's name,
// in whatever language. diplomatPlain is the line with the marks taken out, for the Diplomats tab's log.
inline constexpr char CHAT_MARK_ON = '\x01', CHAT_MARK_OFF = '\x02';
std::string diplomatLine(const std::string& key, const std::string& name);
std::string diplomatPlain(const std::string& text);
