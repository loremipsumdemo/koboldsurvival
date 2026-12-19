// The Debug Room's Custom scene (docs/debug-room.md): a ready playground for one-off tests, and control-channel commands that put
// anything more on it. What is added is remembered, so Reset sets the same scene out again, and a set-up can be saved by name
// (control/custom/<name>.txt) and loaded in a later run.
#include "app.h"
#include "build.h"
#include "build_plan.h"
#include "building_designs.h"
#include "camp_kit.h"
#include "claims.h"
#include "combat.h"
#include "diplomats.h"
#include "factions.h"
#include "felling.h"
#include "game_tables.h"
#include "inventory.h"
#include "items.h"
#include "mobs.h"
#include "spatial.h"
#include "systems.h"
#include "world_labels.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace {
constexpr float PLAY_X = 96.0f, PLAY_Z = 96.0f;   // the middle of the scene
constexpr int CUSTOM_STOCK = 3000;                // what each camp's stores start with
constexpr int CUSTOM_UNITS = 4;                   // units in each camp

// The NPC faction next door: the first colored faction that is not yours
int neighbourFaction() {
    int slot = 2;
    if (slot == playerSlot()) ++slot;
    return paletteFactionId(slot);
}

// A faction by word: mine (yours), npc (the neighbour) or its number
bool factionWord(const std::string& word, int& out) {
    if (word == "mine" || word == "you") out = FACTION_PLAYER;
    else if (word == "npc") out = neighbourFaction();
    else if (!word.empty() && std::isdigit((unsigned char)word[0])) out = std::atoi(word.c_str());
    else return false;
    return true;
}

bool propWord(const std::string& word, PropKind& out) {
    if (propKindNamed(word, out)) return true;
    std::string cap = word;
    if (!cap.empty()) cap[0] = (char)std::toupper((unsigned char)cap[0]);
    return propKindNamed(cap, out);
}

bool mobWord(const std::string& word, MobKind& out) {
    if (mobKindNamed(word, out)) return true;
    std::string cap = word;
    if (!cap.empty()) cap[0] = (char)std::toupper((unsigned char)cap[0]);
    return mobKindNamed(cap, out);
}

// An item by its number in itemdb.txt or by its tag (items.h)
int itemWord(const std::string& word) {
    if (!word.empty() && std::isdigit((unsigned char)word[0])) {
        const int id = std::atoi(word.c_str());
        return findItem(id) ? id : 0;
    }
    return itemTagged(word.c_str());
}

bool eventWord(const std::string& word, DiplomatEvent& out) {
    for (int e = 0; e < (int)DiplomatEvent::Idle; ++e) {
        std::string key = diplomatEventKey((DiplomatEvent)e);   // DIPLOMAT_RAID
        key = key.substr(9);
        std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        if (key == word) {
            out = (DiplomatEvent)e;
            return true;
        }
    }
    return false;
}

std::string customFolder(const std::string& controlDir) { return controlDir + "/custom"; }
}

int debugCustomScene();   // app_debug_room.cpp

void App::buildCustomScene(int variant) {
    ensureDiplomats(world);
    debugRoom.spots.push_back(DebugRoom::Spot{ "playground", PLAY_X, PLAY_Z, 34.0f });
    if (variant == 1) return;   // blank: flat ground, nothing on it
    // Your camp to the west, the neighbour's to the east: an Altar, stores with plenty in them, beds, a few units each; your first unit with
    // a Wheelbarrow beside it; trees and boulders between
    const int npc = neighbourFaction();
    placeCampKit(world, terrain, FACTION_PLAYER, PLAY_X - 18.0f, PLAY_Z, 0.0f, false, CUSTOM_STOCK);
    placeCampKit(world, terrain, npc, PLAY_X + 18.0f, PLAY_Z, 0.0f, false, CUSTOM_STOCK);
    for (int i = 0; i < CUSTOM_UNITS; ++i) {
        spawnUnit(world, terrain, rng, FACTION_PLAYER, PLAY_X - 12.0f, PLAY_Z - 3.0f + 2.0f * (float)i);
        spawnUnit(world, terrain, rng, npc, PLAY_X + 12.0f, PLAY_Z - 3.0f + 2.0f * (float)i);
    }
    PropKind barrow;
    if (propWord("Wheelbarrow", barrow)) placeBuiltProp(world, terrain, barrow, PLAY_X - 10.0f, PLAY_Z - 6.0f, 0.0f, FACTION_PLAYER);
    PropKind boulder;
    const bool haveBoulder = propWord("Boulder", boulder);
    for (int i = 0; i < 6; ++i) {
        const float z = PLAY_Z - 10.0f + 4.0f * (float)i;
        makeProp(world, treeKind(), Transform{ PLAY_X - 2.0f, terrain.standHeight(PLAY_X - 2.0f, z), z });
        if (haveBoulder) makeProp(world, boulder, Transform{ PLAY_X + 2.0f, terrain.standHeight(PLAY_X + 2.0f, z), z });
    }
    settleFactionHomes(world, terrain);
    settleClaimOwnership(world);
    debugRoom.sides.push_back({ FACTION_PLAYER, factionName(FACTION_PLAYER), CUSTOM_UNITS });
    debugRoom.sides.push_back({ npc, factionName(npc), CUSTOM_UNITS });
    debugRoom.spots.push_back(DebugRoom::Spot{ "your camp", PLAY_X - 18.0f, PLAY_Z, 20.0f });
    debugRoom.spots.push_back(DebugRoom::Spot{ "their camp", PLAY_X + 18.0f, PLAY_Z, 20.0f });
}

// The commands that set things out (put, give, say, label), done again on Reset in the order given
void App::replayCustomLines() {
    const std::vector<std::string> lines = customLines;
    for (const std::string& l : lines) customCommand(l, false);
}

std::string App::customCommand(const std::string& line, bool remember) {
    std::istringstream words(line);
    std::string verb;
    words >> verb;
    auto unitWord = [&](const std::string& who) {
        for (ObjectId e : world.view<Entity, Transform>()) {
            if ((!who.empty() && who[0] == '#' && std::to_string((unsigned)e) == who.substr(1)) || nameOf(world, e) == who) return e;
        }
        return NO_OBJECT;
    };
    auto keep = [&](const std::string& answer) {
        if (remember) customLines.push_back(line);
        return answer;
    };
    if (verb == "custom") {
        std::string what, name;
        words >> what >> name;
        const std::string folder = customFolder(control.dir);
        if (what == "lines") {
            std::string out = std::to_string(customLines.size()) + " lines";
            for (const std::string& l : customLines) out += "\n  " + l;
            return out;
        }
        if (what == "clear") {
            customLines.clear();
            buildDebugScene(debugRoom.scene, debugRoom.variant);
            return "cleared";
        }
        if (name.empty() || name.find_first_of("/\\.:") != std::string::npos) return "custom save|load <name> (letters, digits, - and _)";
        const std::string path = folder + "/" + name + ".txt";
        if (what == "save") {
            std::error_code ec;
            std::filesystem::create_directories(folder, ec);
            std::ofstream out(path, std::ios::binary);
            if (!out) return "could not write " + path;
            out << "# variant " << debugRoom.variant << "\n";
            for (const std::string& l : customLines) out << l << "\n";
            return "saved " + std::to_string(customLines.size()) + " lines to " + path;
        }
        if (what == "load") {
            std::ifstream in(path, std::ios::binary);
            if (!in) return "no set-up " + path;
            std::vector<std::string> lines;
            int variant = 0;
            std::string l;
            while (std::getline(in, l)) {
                if (!l.empty() && l.back() == '\r') l.pop_back();
                if (l.rfind("# variant ", 0) == 0) variant = std::atoi(l.c_str() + 10);
                else if (!l.empty() && l[0] != '#') lines.push_back(l);
            }
            customLines = lines;
            if (debugRoom.active) buildDebugScene(debugCustomScene(), variant);
            else openDebugRoom(debugCustomScene(), variant);
            return "loaded " + std::to_string(lines.size()) + " lines\n" + debugRoomReport();
        }
        return "custom save|load <name>, custom lines, custom clear";
    }
    if (verb == "put") {
        std::string what, a;
        words >> what >> a;
        float x = PLAY_X, z = PLAY_Z;
        if (what == "unit") {
            int faction = FACTION_PLAYER, n = 1;
            if (!factionWord(a, faction)) return "put unit <mine|npc|faction id> <x> <z> [count]";
            words >> x >> z >> n;
            std::string ids;
            for (int i = 0; i < std::max(1, n); ++i) {
                const ObjectId u = spawnUnit(world, terrain, rng, faction, x + 1.5f * (float)(i % 4), z + 1.5f * (float)(i / 4));
                if (u != NO_OBJECT) ids += " #" + std::to_string((unsigned)u) + " " + nameOf(world, u);
            }
            return ids.empty() ? "no unit could stand there" : keep("units:" + ids);
        }
        if (what == "prop") {
            PropKind kind;
            if (!propWord(a, kind)) return "no prop called '" + a + "' (its key in data/props.txt: Bed, Wheelbarrow, Boulder ...)";
            std::string owner = "mine";
            words >> x >> z >> owner;
            int faction = FACTION_PLAYER;
            if (owner != "none" && !factionWord(owner, faction)) return "put prop <key> <x> <z> [mine|npc|none|faction id]";
            const ObjectId p = owner == "none" ? makeProp(world, kind, Transform{ x, terrain.standHeight(x, z), z })
                                               : placeBuiltProp(world, terrain, kind, x, z, 0.0f, faction);
            return p == NO_OBJECT ? "it could not be put there" : keep("prop #" + std::to_string((unsigned)p));
        }
        if (what == "mob") {
            MobKind kind;
            if (!mobWord(a, kind)) return "no beast called '" + a + "' (its key in data/mobs.txt)";
            words >> x >> z;
            const ObjectId m = spawnMob(world, terrain, rng, kind, mobFaction(kind), x, z);
            return m == NO_OBJECT ? "it could not stand there" : keep("beast #" + std::to_string((unsigned)m));
        }
        if (what == "item") {
            const int item = itemWord(a);
            int n = 1;
            if (item <= 0) return "no item '" + a + "' (its number in itemdb.txt or its tag)";
            words >> n >> x >> z;
            spawnGroundItem(world, Transform{ x, terrain.standHeight(x, z), z }, item, std::max(1, n));
            return keep("item put down");
        }
        if (what == "plan") {
            BuildPlan plan;
            std::string name = a, rest;
            std::getline(words, rest);
            std::istringstream r(rest);
            r >> x >> z;
            if (!catalogPlanNamed(name, plan)) {
                bool found = false;
                for (const BuildPlan& p : planLibrary()) {
                    if (p.name == name) {
                        plan = p;
                        found = true;
                    }
                }
                if (!found) return "no plan '" + name + "' (a catalog building, or a plan in MAP/BLUEPRINT by name; use _ for spaces)";
            }
            placePlanInstant(world, terrain, plan, (int)std::floor(x) - plan.w / 2, (int)std::floor(z) - plan.d / 2, FACTION_PLAYER);
            return keep("plan " + name + " built");
        }
        return "put unit|prop|mob|item|plan ...";
    }
    if (verb == "give") {
        std::string who, itemName;
        int n = 1;
        words >> who >> itemName >> n;
        const ObjectId u = unitWord(who);
        const int item = itemWord(itemName);
        Inventory* inv = u == NO_OBJECT ? nullptr : world.get<Inventory>(u);
        if (!inv || item <= 0) return "give <#id|name> <item number|tag> [count]";
        const int left = addToInventory(*inv, item, std::max(1, n));
        return keep("given " + std::to_string(std::max(1, n) - left) + (left > 0 ? " (" + std::to_string(left) + " did not fit)" : ""));
    }
    if (verb == "say") {
        // A diplomat event between two factions, through the real banner (diplomat lines are not kept for Reset: say it again)
        std::string ev, a, b;
        words >> ev >> a >> b;
        DiplomatEvent event;
        int caller = FACTION_PLAYER, responder = neighbourFaction();
        if (!eventWord(ev, event)) return "say <raid|hostile|allied|trade|rescue|attack|kill|trespass|damage|caged> [caller] [responder]";
        if (!a.empty() && !factionWord(a, caller)) return "say <event> [mine|npc|faction id] [mine|npc|faction id]";
        if (!b.empty() && !factionWord(b, responder)) return "say <event> [mine|npc|faction id] [mine|npc|faction id]";
        ensureDiplomats(world);
        diplomatSpeak(event, caller, responder, diplomatEventKey(event));
        return "said";
    }
    if (verb == "label") {
        // A floating label over a unit, as the game shows for what it gathers (red: a loss)
        std::string who, text;
        words >> who;
        std::getline(words, text);
        const bool isRed = text.rfind(" red ", 0) == 0;
        if (isRed) text = text.substr(4);
        while (!text.empty() && text[0] == ' ') text.erase(0, 1);
        const ObjectId u = unitWord(who);
        if (u == NO_OBJECT || text.empty()) return "label <#id|name> [red] <text>";
        queueUnitLabel(world, u, text, isRed);
        return "label shown";
    }
    return "not a Custom command";
}
