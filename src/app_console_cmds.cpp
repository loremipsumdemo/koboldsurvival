// The console's (~) and the control channel's world commands (docs/debug-room.md): anything in the world named by its #id, moved,
// downed, healed, removed, selected, filled or emptied, dressed or undressed; factions set at war or peace; needs and the hour set; and
// the help that lists every command with its syntax. The Debug Room's Custom scene keeps what changes the scene, so Reset sets it out again.
#include "app.h"
#include "building.h"
#include "combat.h"
#include "equip.h"
#include "factions.h"
#include "game_tables.h"
#include "geometry.h"
#include "mobs.h"
#include "inventory.h"
#include "items.h"
#include "selection.h"
#include "storage.h"
#include "stuck.h"
#include "systems.h"
#include "wheelbarrow.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace {
struct ConsoleCmd {
    const char* group;
    const char* name;
    const char* syntax;
    const char* what;
};

// Every command the console runs, by group, with its syntax. Who: this (the thing under the cursor), these (everything under it), #id
// (anything: unit, beast, prop, item on the ground; "ids" lists them), a unit's name, sel (the selected units), mine (all of yours),
// npc (the neighbour's), all (every living thing).
// "here" anywhere is the ground under the pointer.
const ConsoleCmd COMMANDS[] = {
    { "spawn", "put unit", "put unit <mine|npc|faction id> <x z|here> [count] [hp=N%] [name=X] [item=id:n,id:n] [gear=id,id] [attack=who] [god]",
      "units of a faction, in rows; options: health, a name, things in the pack, gear worn, someone to attack, unhurtable" },
    { "spawn", "put mob", "put mob <key> <x z|here> [count] [hp=N%] [attack=who] [god]", "beasts by their key in data/mobs.txt (Wolf, Boar, Bear ...)" },
    { "spawn", "put prop", "put prop <key> <x z|here> [mine|npc|none|faction id] [count=n] [rot=degrees] [spacing=tiles] [item=id:n,id:n]",
      "built props by their key in data/props.txt (Bed, Wagon, Boulder ...); item= fills a store" },
    { "spawn", "put item", "put item <number|tag> <count> <x z|here> [piles=n]", "items lying on the ground, in one pile or several" },
    { "spawn", "put plan", "put plan <name> <x z|here>", "a whole building, built: a catalog building or a plan in MAP/BLUEPRINT (_ for spaces)" },
    { "objects", "what", "what", "everything under the cursor in full: what it is, its #id, state, task, health, what it holds and wears" },
    { "objects", "ids", "ids [all|units|mine|npc|mobs|dead|down|props|stores|unbuilt|items|<prop or beast key>|item=<number|tag>|faction=N] [x z|here] [r]",
      "a list with details: of one kind, within r tiles (8 if not given) of a spot, else nearest the camera first; ids this / ids these: under the cursor" },
    { "objects", "debugview", "debugview [open|close|off|<switch> [on|off]]",
      "the F4 Debug View menu: grid, chunks, navmesh, claims, idsunits, idsprops, idsitems, paths, fights, tasks, health, cursor, fps" },
    { "objects", "showids", "showids [on|off|units|props|items|all]", "#id tags over things on screen (on: units and beasts; all: props and items too)" },
    { "objects", "inv", "inv <who>", "what it holds: a unit's pack and gear, a store's or crafting prop's slots, a pile's count" },
    { "objects", "give", "give <who> <item number|tag> [count] [output]", "into a unit's pack or a prop's store (output: a crafting prop's output)" },
    { "objects", "take", "take <who> <item number|tag|all> [count] [output]", "out of a pack, a store, an output or a pile on the ground" },
    { "objects", "equip", "equip <who> <item number|tag> [head|torso|main|off|legs|feet|acc1|acc2]", "worn or held; what it pushes off goes to the pack" },
    { "objects", "unequip", "unequip <who> <slot|all> [delete]", "gear back to the pack, or deleted" },
    { "objects", "tp", "tp <who> <x z|here>", "moved there at once (units, beasts, props and piles alike)" },
    { "objects", "pick", "pick <who> <lock>", "they try to pick that lock: one try a lock; a failed one is shut to picking until a key opens it or it is broken" },
    { "objects", "kill", "kill <who>", "downed and dead, leaving a corpse, as a fight does" },
    { "objects", "down", "down <who>", "knocked out" },
    { "objects", "heal", "heal <who>", "full health, fed and rested; the knocked out get up" },
    { "objects", "remove", "remove <who>", "gone from the world (a unit, a beast, a prop, a pile)" },
    { "objects", "select", "select <who>", "selected, as clicking them would (then walkto <x> <z>)" },
    { "objects", "needs", "needs <who> <hp|hunger|rested|comfort> <value|N%>", "one need set" },
    { "objects", "god", "god <who> [off]", "can't be hurt: health is kept full and it never stays down" },
    { "objects", "label", "label <who> [red] <text>", "a floating label over it" },
    { "world", "finish", "finish [x z|here] [r]", "every unfinished building done at once (or those within r of a spot)" },
    { "world", "war", "war <faction id|npc|all|off>", "you and that faction at war; all: every faction at war with every other; off: back to normal" },
    { "world", "peace", "peace <faction id|npc|all|off>", "you and that faction at peace; all: every faction at peace" },
    { "world", "ally", "ally <faction id|npc>", "you and that faction allies" },
    { "world", "rep", "rep <faction id|npc> [-100 to 100]", "your standing with a faction, read or set (at -25 or under you are enemies, 50 and up allies)" },
    { "world", "time", "time <hour> [day n]", "the hour of the day, in any game" },
    { "world", "gamespeed", "gamespeed <1|2|4>", "the game's speed" },
    { "world", "say", "say <raid|hostile|allied|trade|rescue|attack|kill|trespass|damage|caged> [caller] [responder]", "a diplomat line through the banner" },
    { "room", "room", "room <objects|light|characters|buildings|combat|siege|tests|dialogue|custom> [set-up]", "a Debug Room scene (custom: playground or blank)" },
    { "room", "custom", "custom lines|clear|save <name>|load <name>", "the Custom scene's kept commands: list, clear, save or load by name" },
    { "room", "reset", "reset   start   speed <1-16>   hour <h>", "the room's own controls" },
    { "look", "units", "units", "every unit and beast: #id, side, state, health, place" },
    { "look", "look", "look <#id|name>   lookat <x z|here> [distance]", "the camera on it" },
    { "look", "near", "near <x z|here> [r]", "a map of the ground round a spot" },
    { "look", "report", "report   scores [n]   idle [n]   history [s]", "the scene's report and the fight's numbers" },
    { "console", "help", "help [command|group]", "this list, or one command's syntax (groups: spawn, objects, world, room, look)" },
    { "console", "clear", "clear", "empties the console" },
};

const ConsoleCmd* commandNamed(const std::string& name) {
    for (const ConsoleCmd& c : COMMANDS) {
        if (name == c.name) return &c;
    }
    for (const ConsoleCmd& c : COMMANDS) {   // "put" alone, or a word of a combined line (reset, start ...)
        const std::string n = c.name;
        if (n.rfind(name + " ", 0) == 0) return &c;
    }
    return nullptr;
}

std::string syntaxOf(const char* name) {
    const ConsoleCmd* c = commandNamed(name);
    return c ? std::string(c->syntax) : std::string(name);
}

int itemFromWord(const std::string& word) {
    if (!word.empty() && std::isdigit((unsigned char)word[0])) {
        const int id = std::atoi(word.c_str());
        return findItem(id) ? id : 0;
    }
    return itemTagged(word.c_str());
}

int gearSlotWord(const std::string& w) {
    static const char* const NAMES[] = { "head", "torso", "main", "off", "legs", "feet", "acc1", "acc2" };
    for (int i = 0; i < GEAR_SLOTS && i < 8; ++i) {
        if (w == NAMES[i]) return i;
    }
    if (!w.empty() && std::isdigit((unsigned char)w[0])) return std::clamp(std::atoi(w.c_str()), 0, GEAR_SLOTS - 1);
    return -1;
}

const char* gearSlotShort(int slot) {
    static const char* const NAMES[] = { "head", "torso", "main", "off", "legs", "feet", "acc1", "acc2" };
    return slot >= 0 && slot < 8 ? NAMES[slot] : "?";
}

std::string stacksText(const ItemStack* slots, int count) {
    std::string out;
    for (int i = 0; i < count; ++i) {
        if (slots[i].count <= 0 || slots[i].item <= 0) continue;
        out += (out.empty() ? "" : ", ") + itemNameOf(slots[i].item) + " x" + std::to_string(slots[i].count) + " (" + std::to_string(slots[i].item) + ")";
    }
    return out.empty() ? "nothing" : out;
}

// Whose a prop is (-1: no one's)
int propOwner(World& w, ObjectId prop) {
    const Owner* o = w.get<Owner>(prop);
    return o ? o->faction : -1;
}

// A value: a number, or N% of the most
int valueOf(const std::string& word, int most) {
    if (!word.empty() && word.back() == '%') return (int)std::lround((double)most * std::atof(word.c_str()) / 100.0);
    return std::atoi(word.c_str());
}
}

std::string consoleHelp(const std::string& topic) {
    if (topic.empty()) {
        std::string out = "Who: this (under the cursor), these (all under it), #id (ids and showids give them), a unit's name, sel, mine, npc or all.\n"
                          "here: the ground under the cursor.   help <command> or help <group> for the syntax";
        const char* group = "";
        std::string row;
        for (const ConsoleCmd& c : COMMANDS) {
            if (std::string(group) != c.group) {
                if (!row.empty()) out += "\n" + row;
                group = c.group;
                row = std::string(group) + ":";
            }
            row += std::string(" ") + c.name + ",";
        }
        if (!row.empty()) out += "\n" + row;
        return out + "\nNot in the console (the control channel only): run, test, shot, quit, replay";
    }
    std::string out;
    for (const ConsoleCmd& c : COMMANDS) {
        if (topic == c.group) out += std::string(out.empty() ? "" : "\n") + c.syntax + "\n     " + c.what;
    }
    if (!out.empty()) return out;
    if (const ConsoleCmd* c = commandNamed(topic)) {
        for (const ConsoleCmd& d : COMMANDS) {   // put: all its forms
            const std::string n = d.name;
            if (n == topic || n.rfind(topic + " ", 0) == 0) out += std::string(out.empty() ? "" : "\n") + d.syntax + "\n     " + d.what;
        }
        return out.empty() ? std::string(c->syntax) + "\n     " + c->what : out;
    }
    return "no command '" + topic + "' (help lists them)";
}

bool isWorldVerb(const std::string& v) {
    static const char* const VERBS[] = { "ids", "what", "showids", "inv", "give", "take", "equip", "unequip", "tp", "pick", "kill", "down", "heal", "remove", "select",
                                         "needs", "god", "finish", "war", "peace", "ally", "rep", "time" };
    for (const char* x : VERBS) {
        if (v == x) return true;
    }
    return false;
}

// What is under the cursor: units and beasts, then piles on the ground, then props, nearest first in each (as the game's own hover finds them)
std::vector<ObjectId> App::thingsUnderPointer() {
    std::vector<ObjectId> out;
    if (screen != Screen::Playing || mouseX < 0.0f || mouseY < 0.0f || mouseX >= (float)winW || mouseY >= (float)winH) return out;
    auto add = [&](const std::vector<ObjectId>& list) {
        for (ObjectId e : list) {
            if (world.has<Transform>(e) && std::find(out.begin(), out.end(), e) == out.end()) out.push_back(e);
        }
    };
    add(renderer.entitiesAtPixel(world, cam, mouseX, mouseY, winW, winH));
    add(renderer.groundItemsAtPixel(world, terrain, cam, mouseX, mouseY, winW, winH));
    add(renderer.propsAtPixel(world, cam, mouseX, mouseY, winW, winH));
    return out;
}

// One line on anything (#id, what, whose, state, where, what it is doing), and with full, what it holds, wears and needs
std::string App::describeThing(ObjectId e, bool full) {
    const Transform* t = world.get<Transform>(e);
    char buf[96];
    std::snprintf(buf, sizeof buf, " at %.1f %.1f", t ? t->x : 0.0f, t ? t->z : 0.0f);
    const std::string at = buf;
    std::string out = "#" + std::to_string((unsigned)e) + " ";
    if (world.has<Entity>(e)) {
        const bool dead = world.has<Corpse>(e), down = world.has<Unconscious>(e);
        out += nameOf(world, e) + " [" + factionName(factionOf(world, e)) + "]" + (world.has<Mob>(e) ? " beast" : "") + (dead ? " dead" : down ? " down" : "");
        if (const Needs* n = world.get<Needs>(e); n && !dead) out += " hp " + std::to_string(n->hp) + "/" + std::to_string(n->maxHp);
        out += at;
        if (!dead && !down) {
            const std::string task = taskNameOf(world, e);
            if (!task.empty()) out += "; " + task;
        }
        if (const Combat* c = world.get<Combat>(e); c && c->target != NO_OBJECT && world.has<Transform>(c->target))
            out += "; fighting " + nameOf(world, c->target) + " #" + std::to_string((unsigned)c->target);
        else if (const AttackOrder* a = world.get<AttackOrder>(e); a && world.has<Transform>(a->target))
            out += "; sent at " + nameOf(world, a->target) + " #" + std::to_string((unsigned)a->target);
        if (const ObjectId b = barrowOf(world, e); b != NO_OBJECT) out += "; pushing " + propNameOf(world, b) + " #" + std::to_string((unsigned)b);
        if (const Carrying* c = world.get<Carrying>(e); c && world.has<Transform>(c->unit)) out += "; carrying " + nameOf(world, c->unit) + " #" + std::to_string((unsigned)c->unit);
        if (const Carried* c = world.get<Carried>(e); c && world.has<Transform>(c->by)) out += "; carried by " + nameOf(world, c->by);
        if (const Occupying* o = world.get<Occupying>(e); o && world.has<Prop>(o->prop)) out += "; in " + propNameOf(world, o->prop) + " #" + std::to_string((unsigned)o->prop);
        if (const SoloMove* m = world.get<SoloMove>(e); m && m->next < m->waypoints.size()) {
            const Vec2 end = m->waypoints.back();
            std::snprintf(buf, sizeof buf, "; walking to %.1f %.1f (%d waypoints left)", end.x, end.z, (int)(m->waypoints.size() - m->next));
            out += buf;
        } else if (const ActiveSquadMember* sm = world.get<ActiveSquadMember>(e); sm && world.has<ActiveSquad>(sm->squad) && !world.get<ActiveSquad>(sm->squad)->arrived) {
            const ActiveSquad* sq = world.get<ActiveSquad>(sm->squad);
            std::snprintf(buf, sizeof buf, "; walking with its squad #%u to %.1f %.1f", (unsigned)sm->squad, sq->end.x, sq->end.z);
            out += buf;
        } else if (const PathGoal* g = world.get<PathGoal>(e); g && !dead && !down) {
            std::snprintf(buf, sizeof buf, "; last set out for %.1f %.1f", g->goal.x, g->goal.z);
            out += buf;
        }
        if (world.has<Selected>(e)) out += "; selected";
        if (world.has<Unhurt>(e)) out += "; god";
    } else if (const Prop* p = world.get<Prop>(e)) {
        (void)p;
        const int owner = propOwner(world, e);
        out += propNameOf(world, e) + " [" + (owner >= 0 ? factionName(owner) : std::string("no one's")) + "]" + at;
        if (const Blueprint* bp = world.get<Blueprint>(e)) out += "; unbuilt (supplied " + std::to_string(bp->supplied) + ")";
        if (const Storage* st = world.get<Storage>(e)) {
            int used = 0;
            for (const ItemStack& sl : st->slots) used += sl.count > 0;
            out += "; store " + std::to_string(storedCount(*st)) + " items in " + std::to_string(used) + "/" + std::to_string(st->slots.size()) + " slots";
        }
        if (const Lock* lk = world.get<Lock>(e)) out += lk->locked ? (lk->pickFailed ? "; locked, lockpick failed" : "; locked") : "; unlocked";
        if (const Output* o = world.get<Output>(e)) {
            int n = 0;
            for (const ItemStack& sl : o->slots) n += std::max(0, sl.count);
            if (n > 0) out += "; output " + std::to_string(n) + " items";
        }
        if (const ObjectId by = pusherOf(world, e); by != NO_OBJECT) out += "; pushed by " + nameOf(world, by) + " #" + std::to_string((unsigned)by);
    } else if (const GroundItem* g = world.get<GroundItem>(e)) {
        out += itemNameOf(g->item) + " x" + std::to_string(g->count) + " (item " + std::to_string(g->item) + ", on the ground)" + at;
    } else {
        out += "something" + at;
    }
    if (!full) return out;
    if (const Inventory* inv = world.get<Inventory>(e)) out += "\n   pack: " + stacksText(inv->slots.data(), INVENTORY_SLOTS);
    if (const Equipment* q = world.get<Equipment>(e)) {
        std::string gear;
        for (int sl = 0; sl < GEAR_SLOTS; ++sl) {
            if (q->items[sl] > 0) gear += (gear.empty() ? "" : ", ") + std::string(gearSlotShort(sl)) + " " + itemNameOf(q->items[sl]) + " (" + std::to_string(q->items[sl]) + ")";
        }
        out += "\n   gear: " + (gear.empty() ? std::string("nothing") : gear);
    }
    if (const Storage* st = world.get<Storage>(e)) out += "\n   store: " + stacksText(st->slots.data(), (int)st->slots.size());
    if (const Output* o = world.get<Output>(e)) out += "\n   output: " + stacksText(o->slots.data(), STORAGE_SLOTS);
    if (const Needs* n = world.get<Needs>(e); n && !world.has<Corpse>(e)) {
        out += "\n   hp " + std::to_string(n->hp) + "/" + std::to_string(n->maxHp) + ", hunger " + std::to_string(n->hunger) + "/" + std::to_string(n->maxHunger) +
               ", rested " + std::to_string(n->rested) + "/" + std::to_string(n->maxRested) + ", comfort " + std::to_string(n->comfort) + "/" + std::to_string(n->maxComfort);
    }
    return out;
}

// Who a word names: #id (anything in the world), sel, mine, npc, all, or a unit's or beast's name
std::vector<ObjectId> App::objectsNamed(const std::string& who) {
    std::vector<ObjectId> out;
    if (who.empty()) return out;
    if (who == "this" || who == "cursor" || who == "these") {
        out = thingsUnderPointer();
        if (who != "these" && out.size() > 1) out.resize(1);
        return out;
    }
    if (who[0] == '#') {
        const unsigned long id = std::strtoul(who.c_str() + 1, nullptr, 10);
        const ObjectId e = (ObjectId)id;
        if (id > 0 && world.has<Transform>(e)) out.push_back(e);
        return out;
    }
    const int npc = paletteFactionId(playerSlot() == 2 ? 3 : 2);
    for (ObjectId e : world.view<Entity, Transform>()) {
        if (world.has<Corpse>(e) && who != "all") continue;
        const bool take = who == "all" || (who == "sel" && world.has<Selected>(e)) || (who == "mine" && factionOf(world, e) == FACTION_PLAYER) ||
                          (who == "npc" && factionOf(world, e) == npc) || nameOf(world, e) == who;
        if (take) out.push_back(e);
    }
    return out;
}

std::string App::worldCommand(const std::string& line, bool& changed) {
    changed = false;
    std::istringstream words(line);
    std::string verb, who;
    words >> verb;
    std::vector<std::string> rest;
    for (std::string w; words >> w;) rest.push_back(w);
    auto arg = [&](size_t i) { return i < rest.size() ? rest[i] : std::string(); };
    auto use = [&](const char* name) { return "use: " + syntaxOf(name); };
    auto factionArg = [&](const std::string& w, int& f) {
        if (w == "npc") f = paletteFactionId(playerSlot() == 2 ? 3 : 2);
        else if (!w.empty() && (std::isdigit((unsigned char)w[0]) || w[0] == '-')) f = std::atoi(w.c_str());
        else return false;
        return findFaction(f) != nullptr && f != FACTION_PLAYER;
    };

    if (verb == "what") {
        const std::vector<ObjectId> under = thingsUnderPointer();
        if (under.empty()) return "nothing under the cursor (point at a unit, a beast, a prop or a pile)";
        std::string out;
        for (ObjectId e : under) out += (out.empty() ? "" : "\n") + describeThing(e, true);
        return out;
    }
    if (verb == "showids") {
        const std::string w = arg(0);
        // The Debug View menu's three id switches (F4)
        bool& u = debugView.on[(int)DebugViewFlag::IdsUnits];
        bool& p = debugView.on[(int)DebugViewFlag::IdsProps];
        bool& i = debugView.on[(int)DebugViewFlag::IdsItems];
        if (w == "off") u = p = i = false;
        else if (w == "all") u = p = i = true;
        else if (w == "props") p = true;
        else if (w == "items") i = true;
        else u = true;
        return !(u || p || i) ? "id tags off" : std::string("id tags over") + (u ? " units" : "") + (p ? " props" : "") + (i ? " items" : "");
    }
    if (verb == "ids") {
        // ids [kind] [x z] [r]: the kind first if it is not a number
        auto isNumber = [](const std::string& w) { return !w.empty() && (std::isdigit((unsigned char)w[0]) || w[0] == '-' || w[0] == '.'); };
        std::string kind = "all";
        size_t i = 0;
        if (!rest.empty() && !isNumber(rest[0])) kind = rest[i++];
        if (kind == "this" || kind == "these" || kind == "cursor") {
            std::vector<ObjectId> under = objectsNamed(kind);
            if (under.empty()) return "nothing under the cursor (point at a unit, a beast, a prop or a pile)";
            std::string out;
            for (ObjectId e : under) out += (out.empty() ? "" : "\n") + describeThing(e, false);
            return out;
        }
        const bool spot = rest.size() >= i + 2 && isNumber(rest[i]) && isNumber(rest[i + 1]);
        const float x = spot ? (float)std::atof(rest[i].c_str()) : cam.focusX, z = spot ? (float)std::atof(rest[i + 1].c_str()) : cam.focusZ;
        const float r = spot && rest.size() >= i + 3 ? (float)std::atof(rest[i + 2].c_str()) : 8.0f;
        const int npc = paletteFactionId(playerSlot() == 2 ? 3 : 2);
        PropKind propKind = PropKind::Wagon;
        MobKind mobKind = MobKind::Bear;
        std::string cap = kind;
        if (!cap.empty()) cap[0] = (char)std::toupper((unsigned char)cap[0]);
        const bool isProp = propKindNamed(kind, propKind) || propKindNamed(cap, propKind);
        const bool isMob = !isProp && (mobKindNamed(kind, mobKind) || mobKindNamed(cap, mobKind));
        const int itemKind = kind.rfind("item=", 0) == 0 ? itemFromWord(kind.substr(5)) : isProp || isMob ? 0 : itemFromWord(kind);
        const int factionKind = kind.rfind("faction=", 0) == 0 ? std::atoi(kind.c_str() + 8) : -999;
        static const char* const KINDS[] = { "all", "units", "mine", "npc", "mobs", "beasts", "dead", "down", "props", "stores", "unbuilt", "blueprints", "items" };
        const bool named = std::find_if(std::begin(KINDS), std::end(KINDS), [&](const char* k) { return kind == k; }) != std::end(KINDS);
        if (!named && !isProp && !isMob && itemKind <= 0 && factionKind == -999) return "no kind '" + kind + "'\nuse: " + syntaxOf("ids");
        std::vector<std::pair<float, ObjectId>> found;
        int nUnits = 0, nBeasts = 0, nProps = 0, nItems = 0;
        for (ObjectId e : world.view<Transform>()) {
            const bool ent = world.has<Entity>(e), mob = ent && world.has<Mob>(e), prop = world.has<Prop>(e);
            const GroundItem* g = world.get<GroundItem>(e);
            if (!ent && !prop && !g) continue;
            bool take = false;
            if (kind == "all") take = true;
            else if (kind == "units") take = ent && !mob;
            else if (kind == "mine") take = ent && factionOf(world, e) == FACTION_PLAYER;
            else if (kind == "npc") take = ent && factionOf(world, e) == npc;
            else if (kind == "mobs" || kind == "beasts") take = mob;
            else if (kind == "dead") take = ent && world.has<Corpse>(e);
            else if (kind == "down") take = ent && world.has<Unconscious>(e);
            else if (kind == "props") take = prop;
            else if (kind == "stores") take = prop && world.has<Storage>(e);
            else if (kind == "unbuilt" || kind == "blueprints") take = prop && world.has<Blueprint>(e);
            else if (kind == "items") take = g != nullptr;
            else if (isProp) take = prop && world.get<Prop>(e)->kind == propKind;
            else if (isMob) take = mob && world.get<Mob>(e)->kind == mobKind;
            else if (itemKind > 0) take = g && g->item == itemKind;
            else take = (ent && factionOf(world, e) == factionKind) || (prop && propOwner(world, e) == factionKind);
            if (!take) continue;
            const Transform* t = world.get<Transform>(e);
            const float d = std::hypot(t->x - x, t->z - z);
            if (spot && d > r) continue;
            found.push_back({ d, e });
            nUnits += ent && !mob;
            nBeasts += mob;
            nProps += prop;
            nItems += g != nullptr;
        }
        std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        constexpr size_t MOST = 60;
        std::string out = std::to_string(found.size()) + " " + kind + (spot ? " within " + std::to_string((int)r) + " tiles" : ", nearest the camera first") +
                          " (units " + std::to_string(nUnits) + ", beasts " + std::to_string(nBeasts) + ", props " + std::to_string(nProps) + ", piles " +
                          std::to_string(nItems) + ")" + (found.size() > MOST ? "; the nearest " + std::to_string(MOST) + " shown" : "");
        for (size_t k = 0; k < found.size() && k < MOST; ++k) out += "\n  " + describeThing(found[k].second, false);
        return out;
    }

    // Everything below names who first
    if (verb == "finish" || verb == "war" || verb == "peace" || verb == "ally" || verb == "rep" || verb == "time") {
        // World commands, below
    } else {
        who = arg(0);
        const std::vector<ObjectId> them = objectsNamed(who);
        if (who.empty()) return use(verb.c_str());
        if (them.empty()) {
            if (who == "this" || who == "these" || who == "cursor") return "nothing under the cursor (point at a unit, a beast, a prop or a pile)";
            return "no one and nothing is '" + who + "' (ids lists what is where; #id for anything)";
        }
        std::string out;
        int done = 0;
        auto note = [&](ObjectId e, const std::string& text) {
            if (out.size() < 4000) out += (out.empty() ? "" : "\n") + ("#" + std::to_string((unsigned)e) + " " + text);
        };
        if (verb == "inv") {
            for (ObjectId e : them) out += (out.empty() ? "" : "\n") + describeThing(e, true);
            return out;
        }
        if (verb == "give" || verb == "take") {
            const bool all = verb == "take" && arg(1) == "all";
            const int item = all ? 0 : itemFromWord(arg(1));
            if (!all && item <= 0) return "no item '" + arg(1) + "' (its number in itemdb.txt or its tag)\n" + use(verb.c_str());
            const bool output = std::find(rest.begin(), rest.end(), "output") != rest.end();
            const int n = std::max(1, rest.size() >= 3 && arg(2) != "output" ? std::atoi(arg(2).c_str()) : (verb == "take" ? 1000000 : 1));
            for (ObjectId e : them) {
                ItemStack* slots = nullptr;
                int count = 0;
                Storage* st = output ? nullptr : world.get<Storage>(e);
                if (Inventory* inv = world.get<Inventory>(e); inv && !output) {
                    slots = inv->slots.data();
                    count = INVENTORY_SLOTS;
                } else if (Output* o = world.get<Output>(e); o && (output || !st)) {
                    slots = o->slots.data();
                    count = STORAGE_SLOTS;
                } else if (st) {
                    slots = st->slots.data();
                    count = (int)st->slots.size();
                }
                if (GroundItem* g = world.get<GroundItem>(e); g && verb == "take") {
                    const int took = all || g->item == item ? std::min(n, g->count) : 0;
                    g->count -= took;
                    if (g->count <= 0) world.destroy(e);
                    note(e, "took " + std::to_string(took));
                    done += took > 0;
                    continue;
                }
                if (!slots) {
                    note(e, "holds nothing (no pack, store or output)");
                    continue;
                }
                if (verb == "give") {
                    const int left = st && !world.has<Inventory>(e) ? addToStore(*st, item, n) : addToSlots(slots, count, item, n);
                    note(e, "given " + std::to_string(n - left) + " " + itemNameOf(item) + (left > 0 ? " (" + std::to_string(left) + " did not fit)" : ""));
                    done += n - left > 0;
                } else {
                    int took = 0;
                    if (all) {
                        for (int i = 0; i < count; ++i) {
                            took += std::max(0, slots[i].count);
                            slots[i] = ItemStack{};
                        }
                    } else {
                        took = takeFromSlots(slots, count, item, n);
                    }
                    note(e, "took " + std::to_string(took));
                    done += took > 0;
                }
            }
            changed = done > 0;
            return out;
        }
        if (verb == "equip") {
            const int item = itemFromWord(arg(1));
            if (item <= 0) return "no item '" + arg(1) + "'\n" + use("equip");
            for (ObjectId e : them) {
                Equipment* q = world.get<Equipment>(e);
                if (!q) {
                    note(e, "wears nothing (not a unit)");
                    continue;
                }
                const int slot = rest.size() >= 3 ? gearSlotWord(arg(2)) : gearSlotFor(*q, item);
                std::string why;
                if (slot < 0 || !canEquip(*q, item, slot, why)) {
                    note(e, why.empty() ? "no such slot" : why);
                    continue;
                }
                for (int s : displacedSlots(*q, item)) {
                    if (s == slot || q->items[s] <= 0) continue;
                    giveOrDrop(world, e, q->items[s], 1);
                    q->items[s] = 0;
                }
                if (q->items[slot] > 0) giveOrDrop(world, e, q->items[slot], 1);
                q->items[slot] = item;
                note(e, std::string("wears ") + itemNameOf(item) + " (" + gearSlotShort(slot) + ")");
                ++done;
            }
            changed = done > 0;
            return out;
        }
        if (verb == "unequip") {
            const bool all = arg(1) == "all", del = arg(2) == "delete";
            const int slot = all ? -1 : gearSlotWord(arg(1));
            if (!all && slot < 0) return use("unequip");
            for (ObjectId e : them) {
                Equipment* q = world.get<Equipment>(e);
                if (!q) continue;
                int n = 0;
                for (int s = 0; s < GEAR_SLOTS; ++s) {
                    if ((!all && s != slot) || q->items[s] <= 0) continue;
                    std::string why;
                    if (del) q->items[s] = 0;
                    else if (!unequipToInventory(world, e, s, why)) {
                        giveOrDrop(world, e, q->items[s], 1);
                        q->items[s] = 0;
                    }
                    ++n;
                }
                note(e, std::to_string(n) + (del ? " deleted" : " taken off"));
                done += n;
            }
            changed = done > 0;
            return out;
        }
        if (verb == "tp") {
            if (rest.size() < 3) return use("tp");
            const float x = (float)std::atof(arg(1).c_str()), z = (float)std::atof(arg(2).c_str());
            int i = 0;
            for (ObjectId e : them) {
                Transform* t = world.get<Transform>(e);
                const float px = x + 1.5f * (float)(i % 4), pz = z + 1.5f * (float)(i / 4);
                ++i;
                if (world.has<Carried>(e) || world.has<Pushing>(e)) {
                    if (const Carried* c = world.get<Carried>(e)) world.remove<Carrying>(c->by);
                    world.remove<Carried>(e);
                    stopPushing(world, e);
                }
                t->x = px;
                t->z = pz;
                t->y = terrain.standHeight(px, pz);
                world.remove<Storey>(e);
                world.remove<SoloMove>(e);
                world.remove<Route>(e);
                world.remove<Climbing>(e);
                world.remove<PathGoal>(e);
                if (const Prop* p = world.get<Prop>(e)) {   // taken out and put back, so the prop index and maps see it moved
                    const Prop keepProp = *p;
                    world.remove<Prop>(e);
                    world.add(e, keepProp);
                }
                note(e, "moved");
                ++done;
            }
            changed = done > 0;
            return out;
        }
        if (verb == "pick") {
            // pick <who> <lock>: they go and try to pick that lock (one try a lock), as the right-click's Pick Lock
            if (rest.size() < 2) return use("pick");
            const std::vector<ObjectId> locks = objectsNamed(arg(1));
            if (locks.empty() || !world.has<Lock>(locks.front())) return "no lock: " + arg(1);
            std::vector<ObjectId> units;
            for (ObjectId e : them) {
                if (world.has<Entity>(e)) units.push_back(e);
            }
            if (units.empty()) return "no unit: " + who;
            const Lock* l = world.get<Lock>(locks.front());
            if (l->pickFailed) return "lockpick failed already: open it with a key or break it";
            issuePropOrder(world, terrain, units, locks.front(), PropAction::Unlock);
            changed = true;
            return "sent to pick it";
        }
        if (verb == "kill" || verb == "down") {
            for (ObjectId e : them) {
                if (!world.has<Entity>(e) || world.has<Corpse>(e)) continue;
                world.remove<Unhurt>(e);
                if (verb == "kill") killEntity(e);
                else knockOut(world, e);
                note(e, verb == "kill" ? "killed" : "knocked out");
                ++done;
            }
            changed = done > 0;
            return out.empty() ? "nothing living there" : out;
        }
        if (verb == "heal") {
            for (ObjectId e : them) {
                Needs* n = world.get<Needs>(e);
                if (!n || world.has<Corpse>(e)) continue;
                n->hp = n->maxHp;
                n->hunger = n->maxHunger;
                n->rested = n->maxRested;
                n->changed |= NEEDS_HP_CHANGED | NEEDS_HUNGER_CHANGED;
                world.remove<Unconscious>(e);
                note(e, "healed");
                ++done;
            }
            changed = done > 0;
            return out.empty() ? "nothing to heal (the dead stay dead)" : out;
        }
        if (verb == "remove") {
            for (ObjectId e : them) {
                if (world.has<Prop>(e)) {
                    if (!destroyProp(e)) {
                        note(e, "could not be removed");
                        continue;
                    }
                } else {
                    if (const Carried* c = world.get<Carried>(e)) world.remove<Carrying>(c->by);
                    if (const Carrying* c = world.get<Carrying>(e)) world.remove<Carried>(c->unit);
                    stopPushing(world, e);
                    world.destroy(e);
                }
                note(e, "removed");
                ++done;
            }
            changed = done > 0;
            return out;
        }
        if (verb == "select") {
            clearSelection(world);
            for (ObjectId e : them) {
                if (!world.has<Entity>(e) || factionOf(world, e) != FACTION_PLAYER) continue;
                world.add(e, Selected{});
                ++done;
            }
            return std::to_string(done) + " selected" + (done < (int)them.size() ? " (only your living units can be)" : "");
        }
        if (verb == "needs") {
            const std::string need = arg(1), value = arg(2);
            if (value.empty()) return use("needs");
            for (ObjectId e : them) {
                Needs* n = world.get<Needs>(e);
                if (!n) continue;
                int* v = need == "hp" ? &n->hp : need == "hunger" ? &n->hunger : need == "rested" ? &n->rested : need == "comfort" ? &n->comfort : nullptr;
                const int most = need == "hp" ? n->maxHp : need == "hunger" ? n->maxHunger : need == "rested" ? n->maxRested : n->maxComfort;
                if (!v) return use("needs");
                *v = std::clamp(valueOf(value, most), 0, most);
                n->changed |= NEEDS_HP_CHANGED | NEEDS_HUNGER_CHANGED;
                note(e, need + " " + std::to_string(*v) + "/" + std::to_string(most));
                ++done;
            }
            changed = done > 0;
            return out.empty() ? "no needs there" : out;
        }
        if (verb == "god") {
            const bool off = arg(1) == "off";
            for (ObjectId e : them) {
                if (!world.has<Entity>(e)) continue;
                if (off) world.remove<Unhurt>(e);
                else world.add(e, Unhurt{});
                ++done;
            }
            changed = done > 0;
            return std::to_string(done) + (off ? " can be hurt again" : " can't be hurt");
        }
        if (verb == "label") return "label: see help label";
        return use(verb.c_str());
    }

    if (verb == "finish") {
        const bool spot = rest.size() >= 2;
        const float x = (float)std::atof(arg(0).c_str()), z = (float)std::atof(arg(1).c_str());
        const float r = rest.size() >= 3 ? (float)std::atof(arg(2).c_str()) : 12.0f;
        int n = 0;
        for (ObjectId p : world.view<Blueprint, Transform>()) {
            const Transform* t = world.get<Transform>(p);
            if (spot && std::hypot(t->x - x, t->z - z) > r) continue;
            n += finishBlueprint(world, terrain, p) ? 1 : 0;
        }
        changed = n > 0;
        return std::to_string(n) + " finished";
    }
    if (verb == "war" || verb == "peace" || verb == "ally" || verb == "rep") {
        const std::string w = arg(0);
        if (verb != "ally" && verb != "rep" && (w == "all" || w == "off")) {
            world.resource<EveryoneAtWar>().on = verb == "war" && w == "all";
            world.resource<EveryoneAtPeace>().on = verb == "peace" && w == "all";
            changed = true;
            return w == "off" ? "every faction back to its own standing" : verb == "war" ? "every faction at war with every other" : "every faction at peace";
        }
        int f = 0;
        if (!factionArg(w, f)) return "no faction '" + w + "' (its id, as units shows, or npc)\n" + use(verb.c_str());
        const int now = reputation(world, FACTION_PLAYER, f);
        if (verb == "rep" && rest.size() < 2) return factionName(f) + ": " + std::to_string(now);
        const int want = verb == "war" ? REP_MIN : verb == "peace" ? 0 : verb == "ally" ? REP_MAX : std::clamp(std::atoi(arg(1).c_str()), REP_MIN, REP_MAX);
        const int set = changePlayerReputation(world, f, want - now);
        changed = true;
        return factionName(f) + ": " + std::to_string(set) + (factionsHostile(world, FACTION_PLAYER, f) ? " (enemies)" : factionsAllied(world, FACTION_PLAYER, f) ? " (allies)" : " (neutral)");
    }
    if (verb == "time") {
        if (rest.empty()) return use("time");
        const double h = std::atof(arg(0).c_str());
        double day = std::floor(gs.clockSeconds / SECONDS_PER_DAY);
        if (arg(1) == "day" && rest.size() >= 3) day = std::max(0.0, std::atof(arg(2).c_str()) - 1.0);
        gs.clockSeconds = day * SECONDS_PER_DAY + std::fmod(std::fmod(h, 24.0) + 24.0, 24.0) * SECONDS_PER_HOUR;
        return "day " + std::to_string((int)day + 1) + ", hour " + arg(0);
    }
    return use(verb.c_str());
}
