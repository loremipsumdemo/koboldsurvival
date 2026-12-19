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
#include "equip.h"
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
#include <map>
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
std::string consoleHelp(const std::string& topic);   // app_console_cmds.cpp
bool isWorldVerb(const std::string& verb);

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
        // put <what> <key> <x> <z> [count] [owner] [name=value ...]: the words in order, then options in any order
        std::string what, a;
        words >> what >> a;
        std::vector<std::string> plain;
        std::map<std::string, std::string> opt;
        bool god = false;
        for (std::string w; words >> w;) {
            const size_t eq = w.find('=');
            if (eq != std::string::npos) opt[w.substr(0, eq)] = w.substr(eq + 1);
            else if (w == "god") god = true;
            else plain.push_back(w);
        }
        auto num = [&](size_t i, float d) { return i < plain.size() ? (float)std::atof(plain[i].c_str()) : d; };
        auto optInt = [&](const char* k, int d) { return opt.count(k) ? std::atoi(opt[k].c_str()) : d; };
        const float x = num(0, PLAY_X), z = num(1, PLAY_Z);
        // id:n,id:n -> stacks; id,id -> one each
        auto stacks = [&](const char* k) {
            std::vector<std::pair<int, int>> out;
            if (!opt.count(k)) return out;
            std::istringstream in(opt[k]);
            for (std::string piece; std::getline(in, piece, ',');) {
                const size_t c = piece.find(':');
                const int item = itemWord(piece.substr(0, c));
                if (item > 0) out.push_back({ item, c == std::string::npos ? 1 : std::max(1, std::atoi(piece.c_str() + c + 1)) });
            }
            return out;
        };
        // Health as a share (hp=50%) or a number; whom to go for (attack=#id, a name, mine, npc ...: the nearest of them)
        auto finishBody = [&](ObjectId e) {
            if (opt.count("hp")) {
                if (Needs* n = world.get<Needs>(e)) {
                    const std::string& v = opt["hp"];
                    const int most = n->maxHp;
                    n->hp = std::clamp(!v.empty() && v.back() == '%' ? (int)std::lround(most * std::atof(v.c_str()) / 100.0) : std::atoi(v.c_str()), 1, most);
                    n->changed |= NEEDS_HP_CHANGED;
                }
            }
            if (god) world.add(e, Unhurt{});
            if (opt.count("attack")) {
                const Transform* et = world.get<Transform>(e);
                ObjectId best = NO_OBJECT;
                float bestD = 1e9f;
                for (ObjectId t : objectsNamed(opt["attack"])) {
                    const Transform* tt = world.get<Transform>(t);
                    if (t == e || !tt || outCold(world, t)) continue;
                    const float d = std::hypot(tt->x - et->x, tt->z - et->z);
                    if (d < bestD) {
                        bestD = d;
                        best = t;
                    }
                }
                if (best != NO_OBJECT) world.add(e, AttackOrder{ best });
            }
        };
        if (what == "unit") {
            int faction = FACTION_PLAYER;
            if (!factionWord(a, faction)) return "use: " + consoleHelp("put unit");
            const int n = std::clamp((int)num(2, 1.0f), 1, 200);
            std::string ids;
            for (int i = 0; i < n; ++i) {
                const ObjectId u = spawnUnit(world, terrain, rng, faction, x + 1.5f * (float)(i % 8), z + 1.5f * (float)(i / 8));
                if (u == NO_OBJECT) continue;
                if (opt.count("name")) {
                    if (Name* nm = world.get<Name>(u)) nm->text = n > 1 ? opt["name"] + std::to_string(i + 1) : opt["name"];
                }
                if (Inventory* inv = world.get<Inventory>(u)) {
                    for (const auto& [item, count] : stacks("item")) addToInventory(*inv, item, count);
                }
                if (Equipment* q = world.get<Equipment>(u)) {
                    for (const auto& [item, count] : stacks("gear")) {
                        std::string why;
                        const int slot = gearSlotFor(*q, item);
                        if (slot >= 0 && canEquip(*q, item, slot, why)) q->items[slot] = item;
                    }
                }
                finishBody(u);
                if (ids.size() < 1500) ids += " #" + std::to_string((unsigned)u) + " " + nameOf(world, u);
            }
            return ids.empty() ? "no unit could stand there" : keep("units:" + ids);
        }
        if (what == "prop") {
            PropKind kind;
            if (!propWord(a, kind)) return "no prop called '" + a + "' (its key in data/props.txt: Bed, Wheelbarrow, Boulder ...)";
            const std::string owner = plain.size() > 2 ? plain[2] : "mine";
            int faction = FACTION_PLAYER;
            if (owner != "none" && !factionWord(owner, faction)) return "use: " + consoleHelp("put prop");
            const int n = std::clamp(optInt("count", 1), 1, 200);
            const float spacing = opt.count("spacing") ? (float)std::atof(opt["spacing"].c_str()) : 3.0f;
            const float yaw = (float)optInt("rot", 0) * 3.14159265f / 180.0f;
            const int across = std::max(1, (int)std::ceil(std::sqrt((float)n)));
            std::string ids;
            for (int i = 0; i < n; ++i) {
                const float px = x + spacing * (float)(i % across), pz = z + spacing * (float)(i / across);
                const ObjectId p = owner == "none" ? makeProp(world, kind, Transform{ px, terrain.standHeight(px, pz), pz }, yaw)
                                                   : placeBuiltProp(world, terrain, kind, px, pz, yaw, faction);
                if (p == NO_OBJECT) continue;
                if (Storage* st = world.get<Storage>(p)) {
                    for (const auto& [item, count] : stacks("item")) addToStore(*st, item, count);
                }
                if (ids.size() < 1500) ids += " #" + std::to_string((unsigned)p);
            }
            return ids.empty() ? "it could not be put there" : keep("prop" + ids);
        }
        if (what == "mob") {
            MobKind kind;
            if (!mobWord(a, kind)) return "no beast called '" + a + "' (its key in data/mobs.txt)";
            const int n = std::clamp((int)num(2, 1.0f), 1, 200);
            std::string ids;
            for (int i = 0; i < n; ++i) {
                const ObjectId m = spawnMob(world, terrain, rng, kind, mobFaction(kind), x + 1.5f * (float)(i % 8), z + 1.5f * (float)(i / 8));
                if (m == NO_OBJECT) continue;
                finishBody(m);
                if (ids.size() < 1500) ids += " #" + std::to_string((unsigned)m);
            }
            return ids.empty() ? "it could not stand there" : keep("beast" + ids);
        }
        if (what == "item") {
            // put item <id> <count> <x> <z> [piles=n]
            const int item = itemWord(a);
            if (item <= 0) return "no item '" + a + "' (its number in itemdb.txt or its tag)";
            const int count = std::max(1, (int)num(0, 1.0f));
            const float ix = num(1, PLAY_X), iz = num(2, PLAY_Z);
            const int piles = std::clamp(optInt("piles", 1), 1, 100);
            int left = count;
            for (int i = 0; i < piles && left > 0; ++i) {
                const int here = i == piles - 1 ? left : count / piles;
                if (here <= 0) continue;
                const float px = ix + (float)(i % 5), pz = iz + (float)(i / 5);
                spawnGroundItem(world, Transform{ px, terrain.standHeight(px, pz), pz }, item, here);
                left -= here;
            }
            return keep(std::to_string(count) + " " + itemNameOf(item) + " put down in " + std::to_string(piles) + (piles == 1 ? " pile" : " piles"));
        }
        if (what == "plan") {
            BuildPlan plan;
            const std::string name = a;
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
        return "use: put unit|mob|prop|item|plan ... (help put)";
    }    if (verb == "say") {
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
    if (isWorldVerb(verb)) {
        bool changed = false;
        const std::string answer = worldCommand(line, changed);
        return changed ? keep(answer) : answer;
    }
    return "not a Custom command";
}
