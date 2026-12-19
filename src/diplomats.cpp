#include "diplomats.h"
#include <algorithm>
#include <cstdio>
#include <sstream>
#include "factions.h"
#include "language.h"
#include "mobs.h"

namespace {
std::vector<DiplomatInfo>& table() {
    static std::vector<DiplomatInfo> t;
    return t;
}

bool holdsDiplomat(int faction) { return factionCanClaim(faction) && !isMobFaction(faction) && faction != FACTION_FACTIONLESS; }

// Gives each faction its own diplomat: the one its row names (yours has the one of its color), and to one that names none, or a taken one, the
// first of those left
void fill(World& w) {
    Diplomats& p = w.resource<Diplomats>();
    p.byFaction.clear();
    const int count = (int)table().size();
    if (count == 0) return;
    std::vector<bool> taken((size_t)count, false);
    std::vector<int> without;
    for (const FactionDef& f : factions()) {
        if (!holdsDiplomat(f.id)) continue;
        int index = -1;
        for (int i = 0; i < count && f.diplomat > 0; ++i) {
            if (table()[(size_t)i].id == f.diplomat) index = i;
        }
        if (index >= 0 && !taken[(size_t)index]) {
            p.byFaction[f.id] = index;
            taken[(size_t)index] = true;
        } else {
            without.push_back(f.id);
        }
    }
    for (const int faction : without) {
        for (int i = 0; i < count; ++i) {
            if (taken[(size_t)i]) continue;
            p.byFaction[faction] = i;
            taken[(size_t)i] = true;
            break;
        }
    }
}
}

bool loadDiplomats(const std::string& text, std::string& err) {
    std::vector<DiplomatInfo> list;
    std::istringstream in(text);
    std::string line;
    int n = 0;
    while (std::getline(in, line)) {
        ++n;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> cols;
        std::istringstream row(line);
        std::string col;
        while (std::getline(row, col, '\t')) cols.push_back(col);
        if (cols.size() < 3) {
            err = "line " + std::to_string(n) + ": a diplomat is id, picture, mbti";
            return false;
        }
        DiplomatInfo p;
        p.id = std::atoi(cols[0].c_str());
        p.picture = cols[1];
        p.mbti = cols[2];
        char buf[40];
        std::snprintf(buf, sizeof buf, "DIPLOMAT_%02d_NAME", p.id);
        p.nameKey = buf;
        std::snprintf(buf, sizeof buf, "DIPLOMAT_%02d_DESC", p.id);
        p.descKey = buf;
        list.push_back(std::move(p));
    }
    table() = std::move(list);
    return true;
}

const std::vector<DiplomatInfo>& diplomats() { return table(); }

int diplomatOf(World& w, int faction) {
    const auto& by = w.resource<Diplomats>().byFaction;
    const auto it = by.find(faction);
    return it == by.end() ? -1 : it->second;
}

int diplomatHolder(World& w, int diplomat) {
    for (const auto& [f, held] : w.resource<Diplomats>().byFaction) {
        if (held == diplomat) return f;
    }
    return -1;
}

void newDiplomats(World& w) {
    w.resource<DiplomatTalk>().out.clear();
    fill(w);
}

void ensureDiplomats(World& w) { fill(w); }

void diplomatEvent(World& w, DiplomatEvent event, int caller, int responder) {
    if (caller == responder || diplomatOf(w, caller) < 0 || diplomatOf(w, responder) < 0) return;
    std::vector<DiplomatCue>& out = w.resource<DiplomatTalk>().out;
    if (out.size() < 64) out.push_back(DiplomatCue{ event, caller, responder });
}

const char* diplomatEventKey(DiplomatEvent event) {
    switch (event) {
    case DiplomatEvent::Raid: return "DIPLOMAT_RAID";
    case DiplomatEvent::Hostile: return "DIPLOMAT_HOSTILE";
    case DiplomatEvent::Allied: return "DIPLOMAT_ALLIED";
    case DiplomatEvent::Trade: return "DIPLOMAT_TRADE";
    case DiplomatEvent::Rescue: return "DIPLOMAT_RESCUE";
    case DiplomatEvent::Attack: return "DIPLOMAT_ATTACK";
    case DiplomatEvent::Kill: return "DIPLOMAT_KILL";
    case DiplomatEvent::Trespass: return "DIPLOMAT_TRESPASS";
    case DiplomatEvent::Damage: return "DIPLOMAT_DAMAGE";
    case DiplomatEvent::Caged: return "DIPLOMAT_CAGED";
    default: return "DIPLOMAT_RAID";
    }
}

namespace {
void replaceAll(std::string& s, const std::string& from, const std::string& to) {
    for (size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size())) s.replace(at, from.size(), to);
}
bool asciiLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
}

std::string diplomatLine(const std::string& key, const std::string& name) {
    std::string t = langf(key, { std::string(1, CHAT_MARK_ON) + name + CHAT_MARK_OFF });
    replaceAll(t, "<h>", std::string(1, CHAT_MARK_ON));
    replaceAll(t, "</h>", std::string(1, CHAT_MARK_OFF));
    // The names the game knows, the longest first so "Jade Faction" is marked whole before "Jade"
    std::vector<std::string> names;
    for (const FactionDef& f : factions()) {
        if (f.nameKey.empty() || f.number > 0) continue;
        names.push_back(lang(f.nameKey));
        if (f.nameKey.rfind("FACTION_", 0) == 0) {
            const std::string shortKey = "COLORNAME_" + f.nameKey.substr(8);
            const std::string shortName = lang(shortKey);
            if (shortName != shortKey) names.push_back(shortName);
        }
    }
    for (const DiplomatInfo& d : diplomats()) names.push_back(lang(d.nameKey));
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
    for (const std::string& n : names) {
        if (n.size() < 2) continue;
        for (size_t at = t.find(n); at != std::string::npos; at = t.find(n, at + 1)) {
            // Not inside a name already marked, and in English not part of a longer word
            int depth = 0;
            for (size_t i = 0; i < at; ++i) depth += t[i] == CHAT_MARK_ON ? 1 : t[i] == CHAT_MARK_OFF ? -1 : 0;
            if (depth > 0) continue;
            const size_t end = at + n.size();
            if ((at > 0 && asciiLetter(t[at - 1]) && asciiLetter(n.front())) || (end < t.size() && asciiLetter(t[end]) && asciiLetter(n.back()))) continue;
            t.insert(end, 1, CHAT_MARK_OFF);
            t.insert(at, 1, CHAT_MARK_ON);
            at = end + 1;
        }
    }
    return t;
}

std::string diplomatPlain(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        if (c != CHAT_MARK_ON && c != CHAT_MARK_OFF) out += c;
    }
    return out;
}