#pragma once
#include <cstddef>
#include <string>
#include <vector>
#include "ecs.h"

constexpr size_t LOG_LIMIT = 500;

enum class LogKind { Other, Seen, Hit, Miss, Damage, Xp, Pickup, Drop, Loot, Npc, PathFail, TaskFail, Blocked, Claim, Stuck, TaskNew, TaskCancel };
constexpr int LOG_KIND_COUNT = 17;

enum class Tint { Gray, Green, Red };
Tint tintFor(World& w, ObjectId attacker, ObjectId target);

struct LogLine {
    std::string text;
    Tint tint = Tint::Gray;
    LogKind kind = LogKind::Other;
    bool npc = false;
    // Where it happened, for the * at the start of the line that takes the camera there. Not every message has a place.
    bool located = false;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    int storey = 0;   // the floor it happened on
    int replay = -1;  // a line of the Diplomats tab: which dialogue its * plays again (App::diplomatMemory), else -1
    int repeats = 1;  // how many times it was said, one soon after another (GameLog::add): shown as "(x26)" after it
};

// Who a message is about: whether it is only about other factions' business (shown only with the NPC messages), and whose place
// it happened at (a unit or a prop, read when the message is made). A plain bool says the first and leaves the place out.
struct LogWho {
    bool npc = false;
    ObjectId at = NO_OBJECT;
    LogWho(bool npcOnlyMessage = false, ObjectId place = NO_OBJECT) : npc(npcOnlyMessage), at(place) {}
};

// Not about the player's own units, so an NPC message; the place is the first of the two that is given
LogWho npcOnly(World& w, ObjectId a, ObjectId b = NO_OBJECT);
LogLine makeLogLine(World& w, const std::string& text, LogKind kind, LogWho who = {}, Tint tint = Tint::Gray);

struct LogFilter {
    bool on[LOG_KIND_COUNT];
    LogFilter() {
        for (bool& b : on) b = true;
        on[(int)LogKind::Npc] = false;
        on[(int)LogKind::PathFail] = false;
        on[(int)LogKind::TaskFail] = false;
        on[(int)LogKind::Blocked] = false;
        on[(int)LogKind::Stuck] = false;
        on[(int)LogKind::TaskNew] = false;
        on[(int)LogKind::TaskCancel] = false;
    }
};

// The filter as one character a message kind, 1 shown and 0 hidden, for the settings file. A text from before a kind was added leaves
// that kind at its default.
inline std::string logFilterText(const LogFilter& f) {
    std::string s;
    for (bool b : f.on) s += b ? '1' : '0';
    return s;
}
inline void logFilterFromText(LogFilter& f, const std::string& s) {
    for (size_t i = 0; i < s.size() && i < (size_t)LOG_KIND_COUNT; ++i) {
        if (s[i] == '1' || s[i] == '0') f.on[i] = s[i] == '1';
    }
}

struct GameLog {
    std::vector<LogLine> lines;
    std::vector<LogLine> spoken;
    std::vector<LogLine> diplomats;   // the Diplomats tab: what the diplomats said, and what made them say it
    size_t kindCount[LOG_KIND_COUNT] = {};
    void say(const std::string& text);
    void add(const std::string& text, Tint tint = Tint::Gray, LogKind kind = LogKind::Other, bool npc = false);
    // A message said again while it is still among the last LOG_MERGE_BACK lines of its kind (the same text, kind, colour and side)
    // is not added again: that line is counted up and moved to the end, with the place of the latest. Twenty-six Bedrolls finished
    // one after another are one line, "A Bedroll is finished (x26)".
    void add(const LogLine& line);
};
inline constexpr size_t LOG_MERGE_BACK = 6;

void queueLog(World& w, const std::string& text, LogKind kind, LogWho who = {}, Tint tint = Tint::Gray);

std::vector<const LogLine*> infoLines(const GameLog& log, int tab, const LogFilter& f);
size_t infoLineCount(const GameLog& log, int tab, const LogFilter& f);
