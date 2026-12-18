#include "story.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <sstream>
#include "behavior.h"
#include "behavior_groups.h"
#include "schedule.h"
#include "building.h"
#include "build.h"
#include "camp_kit.h"
#include "claims.h"
#include "components.h"
#include "diplomats.h"
#include "equip.h"
#include "factions.h"
#include "game_tables.h"
#include "inventory.h"
#include "items.h"
#include "npc_roles.h"
#include "pak.h"
#include "recipes.h"
#include "squads.h"
#include "systems.h"
#include "systems_internal.h"
#include "terrain.h"

using namespace systems_detail;

namespace {
std::vector<StoryMission> g_missions;

std::string lowered(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// An item by the slug of its name ("wood_log" for Wood Log, "short_bow" for Short Bow), or by its tag
int storyItemNamed(const std::string& key) {
    for (const ItemDef& d : itemDatabase()) {
        if (fileSlug(d.name) == key || fileSlug(d.baseName) == key) return d.id;
    }
    return itemTagged(key.c_str());
}

// key=value words after the fixed ones
std::string option(const std::vector<std::string>& words, const std::string& name, const std::string& fallback = std::string()) {
    for (const std::string& w : words) {
        if (w.size() > name.size() && w.compare(0, name.size() + 1, name + "=") == 0) return w.substr(name.size() + 1);
    }
    return fallback;
}

bool parseMission(const std::string& text, StoryMission& m, std::string& err) {
    std::istringstream in(text);
    std::string raw;
    int lineNo = 0;
    std::string playWord;
    std::vector<std::vector<std::string>> deferred;   // lines that name factions: read once the faction you play is known
    std::vector<int> deferredLine;
    while (std::getline(in, raw)) {
        ++lineNo;
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        const size_t hash = raw.find('#');
        if (hash != std::string::npos) raw.erase(hash);
        std::istringstream ls(raw);
        std::vector<std::string> words;
        for (std::string w; ls >> w;) words.push_back(w);
        if (words.empty()) continue;
        if (words[0] == "play" && words.size() >= 2) playWord = words[1];
        deferred.push_back(words);
        deferredLine.push_back(lineNo);
    }
    if (playWord.empty() || !storyFactionNamed(playWord, 0, m.play) || m.play == 0) {
        err = "no 'play <faction>' line naming a colored faction";
        return false;
    }
    auto factionOf = [&](const std::string& w, int& out) { return storyFactionNamed(w, m.play, out); };
    for (size_t i = 0; i < deferred.size(); ++i) {
        const std::vector<std::string>& w = deferred[i];
        const std::string at = "line " + std::to_string(deferredLine[i]) + ": ";
        auto need = [&](size_t n) {
            if (w.size() >= n) return true;
            err = at + "'" + w[0] + "' needs " + std::to_string(n - 1) + " words after it";
            return false;
        };
        auto num = [&](size_t k) { return k < w.size() ? (float)std::atof(w[k].c_str()) : 0.0f; };
        const std::string& v = w[0];
        if (v == "play") continue;
        if (v == "title") { if (!need(2)) return false; m.titleKey = w[1]; }
        else if (v == "brief") { if (!need(2)) return false; m.briefKey = w[1]; }
        else if (v == "map") { if (!need(2)) return false; m.map = w[1]; }
        else if (v == "hour") { if (!need(2)) return false; m.hour = num(1); }
        else if (v == "par") { if (!need(2)) return false; m.parSeconds = num(1); }
        else if (v == "day") { if (!need(2)) return false; m.day = std::clamp(std::atoi(w[1].c_str()), 0, 364); }
        else if (v == "schedule") {
            Schedule check;
            if (!need(2) || !scheduleFromText(w[1], check)) { err = at + "a schedule is 24 digits, 0 to 2"; return false; }
            m.schedule = w[1];
        }
        else if (v == "onmap" || v == "voice") {
            for (size_t k = 1; k < w.size(); ++k) {
                int f = 0;
                if (!factionOf(w[k], f)) { err = at + "no faction '" + w[k] + "'"; return false; }
                (v == "onmap" ? m.onMap : m.voices).push_back(f);
            }
        } else if (v == "stand") {
            if (!need(4)) return false;
            int a = 0, b = 0;
            if (!factionOf(w[1], a) || !factionOf(w[2], b)) { err = at + "no such faction"; return false; }
            m.standings[{ std::min(a, b), std::max(a, b) }] = std::atoi(w[3].c_str());
        } else if (v == "altar" || v == "prop" || v == "unit" || v == "mob" || v == "item") {
            StoryPlace p;
            size_t k = 1;
            if (v == "altar") {
                if (!need(4)) return false;
                p.kind = StoryPlace::Kind::Altar;
                if (!factionOf(w[1], p.faction)) { err = at + "no faction '" + w[1] + "'"; return false; }
                k = 2;
            } else if (v == "prop") {
                if (!need(5)) return false;
                p.kind = StoryPlace::Kind::Prop;
                p.key = w[1];
                PropKind pk;
                if (!propKindNamed(p.key, pk)) { err = at + "no prop '" + p.key + "'"; return false; }
                if (!factionOf(w[2], p.faction)) { err = at + "no faction '" + w[2] + "'"; return false; }
                k = 3;
            } else if (v == "unit") {
                if (!need(4)) return false;
                p.kind = StoryPlace::Kind::Unit;
                if (!factionOf(w[1], p.faction)) { err = at + "no faction '" + w[1] + "'"; return false; }
                k = 2;
            } else if (v == "mob") {
                if (!need(4)) return false;
                p.kind = StoryPlace::Kind::Mob;
                p.key = w[1];
                MobKind mk;
                if (!mobKindNamed(p.key, mk)) { err = at + "no mob '" + p.key + "'"; return false; }
                p.faction = -1;
                k = 2;
            } else {
                if (!need(5)) return false;
                p.kind = StoryPlace::Kind::Item;
                p.key = w[1];
                if (storyItemNamed(p.key) == 0) { err = at + "no item '" + p.key + "'"; return false; }
                p.count = std::max(1, std::atoi(w[2].c_str()));
                k = 3;
            }
            p.x = num(k);
            p.z = num(k + 1);
            p.yaw = (float)std::atof(option(w, "yaw", "0").c_str()) * 0.0174533f;
            p.tag = option(w, "tag");
            const std::string count = option(w, "count");
            if (!count.empty() && p.kind != StoryPlace::Kind::Item) p.count = std::max(1, std::atoi(count.c_str()));
            const std::string atText = option(w, "at");
            if (!atText.empty()) {
                if (p.kind != StoryPlace::Kind::Unit && p.kind != StoryPlace::Kind::Mob) { err = at + "only units and beasts arrive later"; return false; }
                p.at = std::atof(atText.c_str());
            }
            const std::string go = option(w, "go");
            if (!go.empty()) {
                const size_t comma = go.find(',');
                if (comma == std::string::npos) { err = at + "go=<x>,<z>"; return false; }
                p.goX = (float)std::atof(go.c_str());
                p.goZ = (float)std::atof(go.c_str() + comma + 1);
            }
            p.gear = option(w, "gear");
            for (size_t from = 0; !p.gear.empty() && from <= p.gear.size();) {
                size_t plus = p.gear.find('+', from);
                if (plus == std::string::npos) plus = p.gear.size();
                std::string one = p.gear.substr(from, plus - from);
                one = one.substr(0, one.find(':'));
                if (storyItemNamed(one) == 0) { err = at + "no item '" + one + "'"; return false; }
                from = plus + 1;
            }
            m.places.push_back(p);
        } else if (v == "fill" || v == "gear" || v == "down" || v == "keep" || v == "role" || v == "cage") {
            StoryPlace p;
            p.tag = need(2) ? w[1] : std::string();
            if (p.tag.empty()) return false;
            if (v == "fill") {
                if (!need(4)) return false;
                p.kind = StoryPlace::Kind::Fill;
                p.key = w[2];
                if (storyItemNamed(p.key) == 0) { err = at + "no item '" + p.key + "'"; return false; }
                p.count = std::max(1, std::atoi(w[3].c_str()));
            } else if (v == "gear") {
                if (!need(3)) return false;
                p.kind = StoryPlace::Kind::Gear;
                p.key = w[2];
                if (storyItemNamed(p.key) == 0) { err = at + "no item '" + p.key + "'"; return false; }
                p.count = w.size() >= 4 ? std::max(1, std::atoi(w[3].c_str())) : 1;
            } else if (v == "down") {
                p.kind = StoryPlace::Kind::Down;
            } else if (v == "keep") {
                p.kind = StoryPlace::Kind::Keep;
            } else if (v == "cage") {
                if (!need(3)) return false;
                p.kind = StoryPlace::Kind::Cage;
                p.key = w[2];   // the cage's tag
            } else {
                if (!need(3)) return false;
                p.kind = StoryPlace::Kind::Role;
                p.key = w[2];
            }
            m.places.push_back(p);
        } else if (v == "goal" || v == "bonus") {
            if (!need(3)) return false;
            StoryGoal g;
            g.bonus = v == "bonus";
            const std::string& kind = w[1];
            size_t keyAt = 0;
            if (kind == "stock") { g.kind = StoryGoalKind::Stock; if (!need(5)) return false; g.what = w[2]; g.count = std::atoi(w[3].c_str()); keyAt = 4; }
            else if (kind == "bought") { g.kind = StoryGoalKind::Bought; if (!need(5)) return false; g.what = w[2]; g.count = std::atoi(w[3].c_str()); keyAt = 4; }
            else if (kind == "built") { g.kind = StoryGoalKind::Built; if (!need(5)) return false; g.what = w[2]; g.count = std::atoi(w[3].c_str()); keyAt = 4; }
            else if (kind == "inprop") {
                g.kind = StoryGoalKind::InProp;
                if (!need(5)) return false;
                g.what = w[2] + " " + w[3];
                keyAt = 4;
                g.count = 1;
                if (w.size() >= 6 && std::isdigit((unsigned char)w[4][0])) { g.count = std::atoi(w[4].c_str()); keyAt = 5; }
            }
            else if (kind == "awake") { g.kind = StoryGoalKind::Awake; if (!need(4)) return false; g.what = w[2]; keyAt = 3; }
            else if (kind == "slain") { g.kind = StoryGoalKind::Slain; if (!need(5)) return false; g.what = w[2]; g.count = std::atoi(w[3].c_str()); keyAt = 4; }
            else if (kind == "gone") { g.kind = StoryGoalKind::Gone; if (!need(4)) return false; g.what = w[2]; keyAt = 3; }
            else if (kind == "talked") { g.kind = StoryGoalKind::Talked; if (!need(4)) return false; g.what = w[2]; keyAt = 3; }
            else if (kind == "down" || kind == "caged") {
                g.kind = kind == "down" ? StoryGoalKind::Down : StoryGoalKind::Caged;
                if (!need(5)) return false;
                int f = 0;
                if (!factionOf(w[2], f)) { err = at + "no faction '" + w[2] + "'"; return false; }
                g.what = std::to_string(f);
                g.count = std::atoi(w[3].c_str());
                keyAt = 4;
            } else if (kind == "reach") {
                g.kind = StoryGoalKind::Reach;
                if (!need(7)) return false;
                g.x = num(2); g.z = num(3); g.r = num(4); g.count = std::atoi(w[5].c_str());
                keyAt = 6;
            } else if (kind == "carried") {
                g.kind = StoryGoalKind::Carried;
                if (!need(7)) return false;
                g.what = w[2]; g.x = num(3); g.z = num(4); g.r = num(5);
                keyAt = 6;
            } else if (kind == "survive") {
                g.kind = StoryGoalKind::Survive;
                if (!need(4)) return false;
                g.x = num(2);
                keyAt = 3;
            } else {
                err = at + "no goal kind '" + kind + "'";
                return false;
            }
            if (g.kind == StoryGoalKind::Stock || g.kind == StoryGoalKind::Bought) {
                if (storyItemNamed(g.what) == 0) { err = at + "no item '" + g.what + "'"; return false; }
            }
            if (g.kind == StoryGoalKind::Built) {
                PropKind pk;
                if (!propKindNamed(g.what, pk)) { err = at + "no prop '" + g.what + "'"; return false; }
            }
            g.textKey = w[keyAt];
            m.goals.push_back(g);
            m.demo.emplace_back();
        } else if (v == "demo") {
            if (m.demo.empty()) { err = at + "a demo step before any goal"; return false; }
            StoryDemoStep s;
            s.words.assign(w.begin() + 1, w.end());
            if (s.words.empty()) { err = at + "an empty demo step"; return false; }
            m.demo.back().push_back(s);
        } else if (v == "fail") {
            if (!need(3)) return false;
            StoryFail f;
            if (w[1] == "hour") { f.kind = StoryFailKind::Hour; if (!need(4)) return false; f.value = num(2); f.textKey = w[3]; }
            else if (w[1] == "lost") { f.kind = StoryFailKind::Lost; if (!need(4)) return false; f.value = num(2); f.textKey = w[3]; }
            else if (w[1] == "dead") { f.kind = StoryFailKind::Dead; if (!need(4)) return false; f.what = w[2]; f.textKey = w[3]; }
            else if (w[1] == "gone") { f.kind = StoryFailKind::Gone; if (!need(4)) return false; f.what = w[2]; f.textKey = w[3]; }
            else { err = at + "no fail kind '" + w[1] + "'"; return false; }
            m.fails.push_back(f);
        } else if (v == "line") {
            // line <cue> [n] <caller> <responder> <callKey> <responseKey>
            if (!need(6)) return false;
            StoryLine l;
            size_t k = 1;
            l.cue = w[k++];
            if (l.cue == "goal" || l.cue == "hour") l.cue += " " + w[k++];
            if (w.size() < k + 4) { err = at + "a line needs its cue, two factions and two keys"; return false; }
            if (!factionOf(w[k], l.caller) || !factionOf(w[k + 1], l.responder)) { err = at + "no such faction"; return false; }
            l.callKey = w[k + 2];
            l.responseKey = w[k + 3];
            m.lines.push_back(l);
        } else {
            err = at + "unknown word '" + v + "'";
            return false;
        }
    }
    if (m.goals.empty()) { err = "no goals"; return false; }
    if (m.goals.size() > 32) { err = "more than 32 goals"; return false; }
    if (m.map.empty()) { err = "no 'map' line"; return false; }
    return true;
}

bool isYours(World& w, ObjectId u) {
    const Faction* f = w.get<Faction>(u);
    return f && f->id == FACTION_PLAYER && w.has<Entity>(u) && !w.has<Mob>(u);
}

bool standing(World& w, ObjectId u) {
    return w.has<Entity>(u) && !outCold(w, u) && !lockedIn(w, u);
}

std::string arriveCue(size_t place) { return "arrive " + std::to_string(place); }

// Units of a faction set out by the mission so far (those yet to arrive are not counted)
int placedUnits(const StoryMission& m, const StoryState& s, int faction) {
    int n = 0;
    for (size_t i = 0; i < m.places.size(); ++i) {
        const StoryPlace& p = m.places[i];
        if (p.kind != StoryPlace::Kind::Unit || p.faction != faction) continue;
        if (p.at >= 0.0 && std::find(s.said.begin(), s.said.end(), arriveCue(i)) == s.said.end()) continue;
        n += p.count;
    }
    return n;
}

int standingOf(World& w, int faction) {
    int n = 0;
    for (ObjectId u : w.view<Entity, Faction>()) {
        if (w.get<Faction>(u)->id == faction && !w.has<Mob>(u) && standing(w, u)) ++n;
    }
    return n;
}

int stockOf(World& w, int item) { return factionStock(w, FACTION_PLAYER, item); }

int carriedByYours(World& w, int item) {
    int n = 0;
    for (ObjectId u : w.view<Entity, Inventory>()) {
        if (!isYours(w, u)) continue;
        for (const ItemStack& s : w.get<Inventory>(u)->slots) {
            if (baseItemId(s.item) == item) n += s.count;
        }
    }
    return n;
}

int builtOf(World& w, PropKind kind) {
    int n = 0;
    for (ObjectId p : w.view<Prop, Owner>()) {
        if (w.get<Prop>(p)->kind == kind && w.get<Owner>(p)->faction == FACTION_PLAYER && !w.has<Blueprint>(p)) ++n;
    }
    return n;
}

bool goalMet(World& w, const StoryMission& m, const StoryState& s, const StoryGoal& g, double hours) {
    switch (g.kind) {
    case StoryGoalKind::Stock: return stockOf(w, storyItemNamed(g.what)) >= g.count;
    case StoryGoalKind::Bought: return carriedByYours(w, storyItemNamed(g.what)) + stockOf(w, storyItemNamed(g.what)) >= g.count;
    case StoryGoalKind::Built: {
        PropKind k;
        return propKindNamed(g.what, k) && builtOf(w, k) >= g.count;
    }
    case StoryGoalKind::InProp: {
        const size_t sp = g.what.find(' ');
        PropKind k;
        if (!propKindNamed(g.what.substr(sp + 1), k)) return false;
        // The unit tagged, or that many of a group tagged
        int in = 0;
        for (ObjectId u : storyGroup(w, g.what.substr(0, sp))) {
            const ObjectId p = occupiedProp(w, u);
            if (p != NO_OBJECT && w.has<Prop>(p) && w.get<Prop>(p)->kind == k) ++in;
        }
        return in >= std::max(1, g.count);
    }
    case StoryGoalKind::Slain: {
        // Those placed with the tag (and arrived), less those still alive
        int placed = 0;
        for (size_t i = 0; i < m.places.size(); ++i) {
            const StoryPlace& p = m.places[i];
            if ((p.kind != StoryPlace::Kind::Unit && p.kind != StoryPlace::Kind::Mob) || p.tag != g.what) continue;
            if (p.at >= 0.0 && std::find(s.said.begin(), s.said.end(), arriveCue(i)) == s.said.end()) continue;
            placed += p.count;
        }
        int alive = 0;
        for (ObjectId e : storyGroup(w, g.what)) {
            if (w.has<Entity>(e) && !w.has<Corpse>(e) && !outCold(w, e)) ++alive;
        }
        return placed > 0 && placed - alive >= g.count;
    }    case StoryGoalKind::Awake: {
        const ObjectId u = storyTagged(w, g.what);
        return u != NO_OBJECT && w.has<Entity>(u) && !outCold(w, u);
    }
    case StoryGoalKind::Down: {
        const int f = std::atoi(g.what.c_str());
        return placedUnits(m, s, f) - standingOf(w, f) >= g.count;
    }
    case StoryGoalKind::Caged: {
        const int f = std::atoi(g.what.c_str());
        int n = 0;
        for (ObjectId u : w.view<Entity, Faction>()) {
            if (w.get<Faction>(u)->id != f) continue;
            const ObjectId p = occupiedProp(w, u);
            if (p != NO_OBJECT && w.has<Prop>(p) && propInfo(w.get<Prop>(p)->kind).cage) ++n;
        }
        return n >= g.count;
    }
    case StoryGoalKind::Reach: {
        int n = 0;
        for (ObjectId u : w.view<Entity, Transform>()) {
            if (!isYours(w, u) || !standing(w, u)) continue;
            const Transform* t = w.get<Transform>(u);
            if (std::hypot(t->x - g.x, t->z - g.z) <= g.r) ++n;
        }
        return n >= g.count;
    }
    case StoryGoalKind::Survive: return hours >= g.x;
    case StoryGoalKind::Carried: {
        const ObjectId u = storyTagged(w, g.what);
        const Transform* t = u != NO_OBJECT ? w.get<Transform>(u) : nullptr;
        return t && std::hypot(t->x - g.x, t->z - g.z) <= g.r;
    }
    case StoryGoalKind::Gone: return storyTagged(w, g.what) == NO_OBJECT;
    case StoryGoalKind::Talked: return s.talked && s.talkedTo == g.what;
    }
    return false;
}

void say(World& w, StoryState& s, const StoryMission& m, const std::string& cue) {
    if (std::find(s.said.begin(), s.said.end(), cue) != s.said.end()) return;
    s.said.push_back(cue);
    for (const StoryLine& l : m.lines) {
        if (l.cue != cue) continue;
        StorySay out;
        out.caller = l.caller;
        out.responder = l.responder;
        out.call = l.callKey;
        out.response = l.responseKey;
        s.out.push_back(out);
    }
    (void)w;
}

// ---- the DEMO-NPC: only what a player can do

// Yours, standing, with no order of the player's under way: no order, no prop order given by hand, not carrying anyone, not
// building, not walking to a place. A task of its own (Auto-Harvest and the like) does not count: an order puts it aside, as a click does.
bool idle(World& w, ObjectId u) {
    if (!isYours(w, u) || !standing(w, u) || cannotTakeOrder(w, u)) return false;
    const PropOrder* po = w.get<PropOrder>(u);
    if (hasPlayerOrder(w, u) || (po && !po->automatic) || w.has<CarryOrder>(u) || w.has<Carrying>(u) || w.has<BuildJob>(u) ||
        w.has<ConstructOrder>(u) || w.has<Occupying>(u))
        return false;
    if (const ActiveSquadMember* sm = w.get<ActiveSquadMember>(u)) {
        if (const ActiveSquad* sq = w.get<ActiveSquad>(sm->squad); sq && !sq->arrived) return false;
    }
    return true;
}

std::vector<ObjectId> yourUnits(World& w) {
    std::vector<ObjectId> out;
    for (ObjectId u : w.view<Entity, Faction>()) {
        if (isYours(w, u) && standing(w, u)) out.push_back(u);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<ObjectId> idleUnits(World& w) {
    std::vector<ObjectId> out;
    for (ObjectId u : yourUnits(w)) {
        if (idle(w, u)) out.push_back(u);
    }
    return out;
}

bool hasHarvest(World& w, ObjectId u, int propKind) {
    const Behaviors* b = w.get<Behaviors>(u);
    if (!b) return false;
    for (const BehaviorRule& r : b->rules) {
        if (r.kind == BehaviorKind::AutoHarvest && r.propKind == propKind && r.on) return true;
    }
    return false;
}

ObjectId nearestTo(World& w, float x, float z, const std::function<bool(ObjectId)>& ok) {
    ObjectId best = NO_OBJECT;
    float bestD = 1e9f;
    for (ObjectId e : w.view<Transform>()) {
        if (!ok(e)) continue;
        const Transform* t = w.get<Transform>(e);
        const float d = std::hypot(t->x - x, t->z - z);
        if (d < bestD) { bestD = d; best = e; }
    }
    return best;
}

Vec2 posOf(World& w, ObjectId e) {
    const Transform* t = w.get<Transform>(e);
    return t ? Vec2{ t->x, t->z } : Vec2{ 0.0f, 0.0f };
}

void demoStep(World& w, Terrain& t, const StoryMission& m, const StoryDemoStep& step) {
    const std::vector<std::string>& a = step.words;
    const std::string& verb = a[0];
    auto num = [&](size_t k, float fallback = 0.0f) { return k < a.size() ? (float)std::atof(a[k].c_str()) : fallback; };
    if (verb == "harvest") {
        // Auto-Harvest of a prop kind for n of your units (the Behaviors panel's Add), with Auto-Haul to the store it goes to
        PropKind k;
        if (a.size() < 2 || !propKindNamed(a[1], k)) return;
        const int want = (int)num(2, 99.0f);
        int have = 0;
        std::vector<ObjectId> units = yourUnits(w);
        for (ObjectId u : units) have += hasHarvest(w, u, idx(k)) ? 1 : 0;
        for (ObjectId u : units) {
            if (have >= want) break;
            if (hasHarvest(w, u, idx(k)) || !idle(w, u)) continue;
            Behaviors* b = w.get<Behaviors>(u);
            if (!b) continue;
            BehaviorRule r;
            r.kind = BehaviorKind::AutoHarvest;
            r.propKind = idx(k);
            if (!addBehavior(b->rules, r)) continue;
            addHaulForHarvest(w, u, r.propKind);
            b->pending = true;
            b->wait = 0.0f;
            ++have;
        }
    } else if (verb == "unharvest") {
        // Every Auto-Harvest task switched off again
        for (ObjectId u : yourUnits(w)) {
            Behaviors* b = w.get<Behaviors>(u);
            if (!b) continue;
            for (BehaviorRule& r : b->rules) {
                if (r.kind == BehaviorKind::AutoHarvest) r.on = false;
            }
            b->pending = true;
        }
    } else if (verb == "build") {
        // build <prop> <x> <z> [workers]: the Build tab's placing, then Construct with idle units
        PropKind k;
        if (a.size() < 4 || !propKindNamed(a[1], k)) return;
        const float x = num(2), z = num(3);
        const ObjectId there = nearestTo(w, x, z, [&](ObjectId e) {
            const Prop* p = w.get<Prop>(e);
            const Owner* o = w.get<Owner>(e);
            if (!p || p->kind != k || !o || o->faction != FACTION_PLAYER) return false;
            const Vec2 at = posOf(w, e);
            return std::hypot(at.x - x, at.z - z) < 2.0f;
        });
        ObjectId bp = there;
        if (bp == NO_OBJECT) bp = placeCostedProp(w, t, k, x, z, 0.0f, FACTION_PLAYER);
        if (bp == NO_OBJECT || !w.has<Blueprint>(bp)) return;
        const int workers = (int)num(4, 2.0f);
        int on = 0;
        for (ObjectId u : yourUnits(w)) {
            const ConstructOrder* c = w.get<ConstructOrder>(u);
            if ((c && c->blueprint == bp) || (w.get<BuildJob>(u) && w.get<BuildJob>(u)->target == bp)) ++on;
        }
        std::vector<ObjectId> free;
        for (ObjectId u : idleUnits(w)) {
            if (on + (int)free.size() >= workers) break;
            free.push_back(u);
        }
        if (!free.empty()) issueConstructOrder(w, t, free, bp);
    } else if (verb == "carry") {
        // carry <tag> <prop kind>: Carry the unit tagged, then Place it in the nearest free prop of the kind (a Bed, a cage)
        PropKind k;
        if (a.size() < 3 || !propKindNamed(a[2], k)) return;
        // The unit tagged, or each of a group tagged (hurt: hurt1, hurt2...), one carrier each
        for (ObjectId who : storyGroup(w, a[1])) [&]() {
        if (occupiedProp(w, who) != NO_OBJECT) return;   // already in one
        ObjectId carrier = NO_OBJECT;
        for (ObjectId u : yourUnits(w)) {
            const Carrying* c = w.get<Carrying>(u);
            if (c && c->unit == who) carrier = u;
        }
        if (carrier == NO_OBJECT) {
            bool going = false;
            for (ObjectId u : yourUnits(w)) {
                const CarryOrder* c = w.get<CarryOrder>(u);
                if (c && c->target == who) going = true;
            }
            if (going) return;
            const Vec2 at = posOf(w, who);
            // Idle units first; in a fight, the nearest one not carrying and not down is pulled off it
            std::vector<ObjectId> free = idleUnits(w);
            if (free.empty()) {
                for (ObjectId u : yourUnits(w)) {
                    if (!w.has<Carrying>(u) && !w.has<CarryOrder>(u) && !outCold(w, u)) free.push_back(u);
                }
            }
            ObjectId best = NO_OBJECT;
            float bestD = 1e9f;
            for (ObjectId u : free) {
                const Vec2 p = posOf(w, u);
                const float d = std::hypot(p.x - at.x, p.z - at.z);
                if (d < bestD) { bestD = d; best = u; }
            }
            if (best != NO_OBJECT) issueCarryOrder(w, t, { best }, who);
            return;
        }
        if (w.has<PropOrder>(carrier)) return;
        const Vec2 at = posOf(w, carrier);
        const ObjectId dest = nearestTo(w, at.x, at.z, [&](ObjectId e) {
            const Prop* p = w.get<Prop>(e);
            return p && p->kind == k && !w.has<Blueprint>(e) && propOccupant(w, e) == NO_OBJECT;
        });
        if (dest != NO_OBJECT) issuePropOrder(w, t, { carrier }, dest, PropAction::Place);
        }();
    } else if (verb == "attack") {
        // attack <faction>: each idle unit of yours at the nearest of the faction still standing
        int f = 0;
        if (a.size() < 2 || !storyFactionNamed(a[1], m.play, f)) return;
        for (ObjectId u : idleUnits(w)) {
            const Vec2 at = posOf(w, u);
            const ObjectId foe = nearestTo(w, at.x, at.z, [&](ObjectId e) {
                const Faction* ef = w.get<Faction>(e);
                return ef && ef->id == f && w.has<Entity>(e) && standing(w, e);
            });
            if (foe != NO_OBJECT) issueAttackOrder(w, { u }, foe);
        }
    } else if (verb == "hunt") {
        // hunt <mob>: each idle unit at the nearest beast of the kind still standing
        MobKind mk;
        if (a.size() < 2 || !mobKindNamed(a[1], mk)) return;
        for (ObjectId u : idleUnits(w)) {
            const Vec2 at = posOf(w, u);
            const ObjectId foe = nearestTo(w, at.x, at.z, [&](ObjectId e) {
                const Mob* mob = w.get<Mob>(e);
                return mob && mob->kind == mk && standing(w, e);
            });
            if (foe != NO_OBJECT) issueAttackOrder(w, { u }, foe);
        }
    } else if (verb == "cage") {
        // cage <faction>: carry each of the faction knocked out into a free Prisoner Cage of yours
        int f = 0;
        if (a.size() < 2 || !storyFactionNamed(a[1], m.play, f)) return;
        for (ObjectId u : yourUnits(w)) {
            const Carrying* c = w.get<Carrying>(u);
            if (!c || w.has<PropOrder>(u)) continue;
            const Vec2 at = posOf(w, u);
            const ObjectId cage = nearestTo(w, at.x, at.z, [&](ObjectId e) {
                const Prop* p = w.get<Prop>(e);
                return p && propInfo(p->kind).cage && !w.has<Blueprint>(e) && propOccupant(w, e) == NO_OBJECT;
            });
            if (cage != NO_OBJECT) issuePropOrder(w, t, { u }, cage, PropAction::Place);
        }
        std::vector<ObjectId> free = idleUnits(w);
        for (ObjectId e : w.view<Entity, Faction>()) {
            if (free.empty()) break;
            if (w.get<Faction>(e)->id != f || !w.has<Unconscious>(e) || w.has<Carried>(e) || occupiedProp(w, e) != NO_OBJECT) continue;
            bool going = false;
            for (ObjectId u : yourUnits(w)) {
                const CarryOrder* c = w.get<CarryOrder>(u);
                if (c && c->target == e) going = true;
            }
            if (going) continue;
            issueCarryOrder(w, t, { free.back() }, e);
            free.pop_back();
        }
    } else if (verb == "move") {
        // move <x> <z>: every unit of yours not near there yet, a move order
        const Vec2 to{ num(1), num(2) };
        std::vector<ObjectId> go;
        for (ObjectId u : yourUnits(w)) {
            if (w.has<Carrying>(u)) continue;
            const Vec2 p = posOf(w, u);
            if (std::hypot(p.x - to.x, p.z - to.z) > 4.0f && idle(w, u)) go.push_back(u);
        }
        if (!go.empty()) issueMoveOrder(w, t, go, to);
    } else if (verb == "use") {
        // use <tag>: idle units Use the prop tagged
        const ObjectId p = storyTagged(w, a.size() > 1 ? a[1] : std::string());
        if (p == NO_OBJECT) return;
        const std::vector<ObjectId> free = idleUnits(w);
        if (!free.empty()) issuePropOrder(w, t, { free.front() }, p, PropAction::Use);
    } else if (verb == "talk") {
        // talk <tag>: the nearest idle unit talks with the unit tagged
        const ObjectId who = storyTagged(w, a.size() > 1 ? a[1] : std::string());
        if (who == NO_OBJECT) return;
        for (ObjectId u : yourUnits(w)) {
            const TalkOrder* o = w.get<TalkOrder>(u);
            if (o && o->npc == who) return;
        }
        const std::vector<ObjectId> free = idleUnits(w);
        if (!free.empty()) issueTalkOrder(w, { free.front() }, who);
    } else if (verb == "loot") {
        // loot <tag>: an idle unit takes what the prop tagged holds
        const ObjectId p = storyTagged(w, a.size() > 1 ? a[1] : std::string());
        if (p == NO_OBJECT) return;
        for (ObjectId u : yourUnits(w)) {
            const LootOrder* o = w.get<LootOrder>(u);
            if (o && o->target == p) return;
        }
        const std::vector<ObjectId> free = idleUnits(w);
        if (!free.empty()) issueLootOrder(w, t, { free.front() }, p);
    } else if (verb == "lootall") {
        // lootall <faction>: each idle unit loots the nearest of the faction knocked out (or dead) that still carries something
        int f = 0;
        if (a.size() < 2 || !storyFactionNamed(a[1], m.play, f)) return;
        std::vector<ObjectId> taken;
        for (ObjectId u : yourUnits(w)) {
            if (const LootOrder* o = w.get<LootOrder>(u)) taken.push_back(o->target);
        }
        auto carries = [&](ObjectId e) {
            if (const Inventory* inv = w.get<Inventory>(e)) {
                for (const ItemStack& s : inv->slots) {
                    if (s.count > 0) return true;
                }
            }
            if (const Equipment* q = w.get<Equipment>(e)) {
                for (int item : q->items) {
                    if (item != 0) return true;
                }
            }
            return false;
        };
        auto lootable = [&](ObjectId e) {
            const Faction* ef = w.get<Faction>(e);
            return ef && ef->id == f && outCold(w, e) && !w.has<Carried>(e) && carries(e);
        };
        // At a body: the loot window's Take All
        for (ObjectId u : yourUnits(w)) {
            if (w.has<LootOrder>(u)) continue;
            const Vec2 at = posOf(w, u);
            const ObjectId body = nearestTo(w, at.x, at.z, lootable);
            if (body != NO_OBJECT && flatGap(w, u, body) <= CARRY_REACH + 0.3f) lootAll(w, u, body);
        }
        for (ObjectId u : idleUnits(w)) {
            const Vec2 at = posOf(w, u);
            const ObjectId body = nearestTo(w, at.x, at.z, [&](ObjectId e) {
                return lootable(e) && std::find(taken.begin(), taken.end(), e) == taken.end();
            });
            if (body == NO_OBJECT) break;
            if (issueLootOrder(w, t, { u }, body)) taken.push_back(body);
        }
    } else if (verb == "haul") {
        // haul <store tag> [n]: an Auto-Haul task to the store tagged (the Behaviors panel's Add), for n units, those on
        // Auto-Craft first, so what a bench makes is carried out and the bench can make the next batch
        const ObjectId store = storyTagged(w, a.size() > 1 ? a[1] : std::string());
        if (store == NO_OBJECT || !w.has<Prop>(store)) return;
        const int want = (int)num(2, 1.0f);
        auto hauls = [&](ObjectId u) {
            const Behaviors* b = w.get<Behaviors>(u);
            if (!b) return false;
            for (const BehaviorRule& r : b->rules) {
                if (r.kind == BehaviorKind::AutoHaul && r.prop == store && r.on) return true;
            }
            return false;
        };
        auto crafts = [&](ObjectId u) {
            const Behaviors* b = w.get<Behaviors>(u);
            if (!b) return false;
            for (const BehaviorRule& r : b->rules) {
                if (r.kind == BehaviorKind::AutoCraft && r.on) return true;
            }
            return false;
        };
        std::vector<ObjectId> units = yourUnits(w);
        std::stable_partition(units.begin(), units.end(), crafts);
        int have = 0;
        for (ObjectId u : units) have += hauls(u) ? 1 : 0;
        for (ObjectId u : units) {
            if (have >= want) break;
            Behaviors* b = w.get<Behaviors>(u);
            if (!b || hauls(u)) continue;
            BehaviorRule r;
            r.kind = BehaviorKind::AutoHaul;
            r.prop = store;
            r.propKind = idx(w.get<Prop>(store)->kind);
            if (!addBehavior(b->rules, r)) continue;
            // Auto-Haul Ground Items too: it is what carries a bench's output (and dropped things) to the store
            BehaviorRule ground;
            ground.kind = BehaviorKind::AutoHaulGround;
            addBehavior(b->rules, ground);
            b->pending = true;
            b->wait = 0.0f;
            ++have;
        }
    } else if (verb == "craft") {
        // craft <tag> <recipe> <keep>: the craft order on a crafting prop (its window's recipe and stock to keep)
        ObjectId p = storyTagged(w, a.size() > 1 ? a[1] : std::string());
        PropKind k;
        if (p == NO_OBJECT && a.size() > 1 && propKindNamed(a[1], k)) {
            // Or the first finished prop of yours of that kind (one built in the mission has no tag)
            for (ObjectId e : w.view<Prop, Owner>()) {
                if (w.get<Prop>(e)->kind == k && w.get<Owner>(e)->faction == FACTION_PLAYER && !w.has<Blueprint>(e)) {
                    p = e;
                    break;
                }
            }
        }
        const int recipe = a.size() > 2 ? recipeNamed(a[2]) : -1;
        if (p == NO_OBJECT || recipe < 0) return;
        const CraftOrder* o = w.get<CraftOrder>(p);
        if (!o || o->recipe != recipe) setCraftOrder(w, p, recipe, (int)num(3, 1.0f));
        // And Auto-Craft for a unit (the Behaviors panel's Add), where none has it yet
        bool someone = false;
        for (ObjectId u : yourUnits(w)) {
            if (const Behaviors* b = w.get<Behaviors>(u)) {
                for (const BehaviorRule& r : b->rules) someone |= r.kind == BehaviorKind::AutoCraft && r.on;
            }
        }
        if (someone) return;
        for (ObjectId u : idleUnits(w)) {
            Behaviors* b = w.get<Behaviors>(u);
            if (!b) continue;
            BehaviorRule r;
            r.kind = BehaviorKind::AutoCraft;
            if (!addBehavior(b->rules, r)) continue;
            b->pending = true;
            b->wait = 0.0f;
            break;
        }
    }
}
}

bool storyFactionNamed(const std::string& word, int play, int& out) {
    const std::string w = lowered(word);
    if (w == "you") { out = FACTION_PLAYER; return true; }
    if (!w.empty() && std::isdigit((unsigned char)w[0])) {
        out = std::atoi(w.c_str());
        return true;
    }
    // The colored factions by their color, whichever is yours now; the one the mission has you play is "you" in the game
    for (int slot = 0; slot < PALETTE_COUNT; ++slot) {
        const FactionDef* f = paletteFaction(slot);
        if (f && lowered(f->nameKey) == "faction_" + w) {
            const int id = paletteFactionId(slot);
            out = play != 0 && id == play ? FACTION_PLAYER : id;
            return true;
        }
    }
    // Any other (the Factionless)
    for (const FactionDef& f : factions()) {
        if (!f.nameKey.empty() && (lowered(f.nameKey) == "faction_" + w || lowered(f.nameKey) == w) && f.id != FACTION_PLAYER) {
            out = f.id;
            return true;
        }
    }
    return false;
}

bool loadStoryMissions(std::string& err) {
    std::vector<StoryMission> out;
    for (int n = 1; n <= 99; ++n) {
        const std::string file = "data/story/mission_" + std::to_string(n) + ".txt";
        const unsigned char* bytes = nullptr;
        size_t size = 0;
        if (!pakFind(file, bytes, size)) break;
        StoryMission m;
        m.number = n;
        std::string why;
        if (!parseMission(std::string((const char*)bytes, size), m, why)) {
            err = file + ": " + why;
            return false;
        }
        out.push_back(std::move(m));
    }
    g_missions = std::move(out);
    return true;
}

const std::vector<StoryMission>& storyMissions() { return g_missions; }

const StoryMission* storyMission(int number) {
    for (const StoryMission& m : g_missions) {
        if (m.number == number) return &m;
    }
    return nullptr;
}

ObjectId storyTagged(World& w, const std::string& tag) {
    if (tag.empty()) return NO_OBJECT;
    for (ObjectId e : w.view<StoryTag>()) {
        if (w.get<StoryTag>(e)->tag == tag) return e;
    }
    return NO_OBJECT;
}

std::vector<ObjectId> storyGroup(World& w, const std::string& tag) {
    std::vector<ObjectId> out;
    if (tag.empty()) return out;
    for (ObjectId e : w.view<StoryTag>()) {
        const std::string& tg = w.get<StoryTag>(e)->tag;
        if (tg == tag) {
            out.push_back(e);
            continue;
        }
        // tag followed by a number only: guard1, guard12
        if (tg.size() > tag.size() && tg.compare(0, tag.size(), tag) == 0 &&
            std::all_of(tg.begin() + (long)tag.size(), tg.end(), [](char c) { return std::isdigit((unsigned char)c) != 0; }))
            out.push_back(e);
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool storyHasFaction(World& w, int faction) {
    const StoryState& s = w.resource<StoryState>();
    if (s.mission == 0) return true;
    const StoryMission* m = storyMission(s.mission);
    if (!m) return true;
    if (faction == FACTION_PLAYER) return true;
    return std::find(m->onMap.begin(), m->onMap.end(), faction) != m->onMap.end() ||
           std::find(m->voices.begin(), m->voices.end(), faction) != m->voices.end();
}

bool storyGoalDone(const StoryState& s, int goal) { return goal >= 0 && goal < 32 && (s.done & (1u << goal)) != 0; }

// mission goal done result seconds demo talked failKey talkedTo said (words with no spaces; - for none; said joined by commas, with
// the spaces in its cues as underscores)
std::string storyStateText(const StoryState& s) {
    std::string said;
    for (const std::string& c : s.said) {
        std::string k = c;
        std::replace(k.begin(), k.end(), ' ', '_');
        said += (said.empty() ? "" : ",") + k;
    }
    std::ostringstream out;
    out << s.mission << ' ' << s.goal << ' ' << s.done << ' ' << (int)s.result << ' ' << s.seconds << ' ' << (s.demo ? 1 : 0) << ' '
        << (s.talked ? 1 : 0) << ' ' << (s.failKey.empty() ? "-" : s.failKey) << ' ' << (s.talkedTo.empty() ? "-" : s.talkedTo) << ' '
        << (said.empty() ? "-" : said);
    return out.str();
}

bool readStoryState(const std::string& text, StoryState& s) {
    std::istringstream in(text);
    int result = 0, demo = 0, talked = 0;
    std::string fail, to, said;
    if (!(in >> s.mission >> s.goal >> s.done >> result >> s.seconds >> demo >> talked >> fail >> to >> said)) return false;
    s.result = (StoryResult)std::clamp(result, 0, 2);
    s.demo = demo != 0;
    s.talked = talked != 0;
    s.failKey = fail == "-" ? std::string() : fail;
    s.talkedTo = to == "-" ? std::string() : to;
    s.said.clear();
    if (said != "-") {
        std::istringstream parts(said);
        for (std::string c; std::getline(parts, c, ',');) {
            std::replace(c.begin(), c.end(), '_', ' ');
            s.said.push_back(c);
        }
    }
    return true;
}

namespace {
// An item put on a unit: worn in a free slot it fits, else in any slot it fits, else carried; count above one carried
void wearOrCarry(World& w, ObjectId u, int item, int count) {
    Equipment* q = w.get<Equipment>(u);
    bool worn = false;
    if (q) {
        for (int slot = 0; slot < GEAR_SLOTS && !worn; ++slot) {
            std::string why;
            if (q->items[slot] == 0 && canEquip(*q, item, slot, why)) {
                q->items[slot] = item;
                worn = true;
            }
        }
        for (int slot = 0; slot < GEAR_SLOTS && !worn; ++slot) {
            std::string why;
            if (canEquip(*q, item, slot, why)) {
                q->items[slot] = item;
                worn = true;
            }
        }
    }
    if (!worn || count > 1) {
        if (Inventory* inv = w.get<Inventory>(u)) addToInventory(*inv, item, worn ? count - 1 : count);
    }
}

// One line of the mission's placements, put out on the world
void putPlace(World& w, Terrain& t, Rng& rng, const StoryPlace& p) {
    auto tag = [&](ObjectId e, const std::string& name) {
        if (e != NO_OBJECT && !name.empty()) w.add(e, StoryTag{ name });
    };
    std::vector<ObjectId> arrived;   // the units or beasts it made
    {
        switch (p.kind) {
        case StoryPlace::Kind::Altar: {
            const CampKit kit = placeCampKit(w, t, p.faction, p.x, p.z, p.yaw, true, 0);
            tag(kit.altar, p.tag);
            break;
        }
        case StoryPlace::Kind::Prop: {
            PropKind k;
            if (!propKindNamed(p.key, k)) break;
            const PropInfo& info = propInfo(k);
            ObjectId e = NO_OBJECT;
            if (info.built) {
                e = placeBuiltProp(w, t, k, p.x, p.z, p.yaw, p.faction);
            } else {
                e = makeProp(w, k, Transform{ p.x, t.heightAt(p.x, p.z), p.z }, p.yaw);
                // A factionless one (a wreck, a cache) is no one's and stands open
                const bool someones = p.faction >= 0 && p.faction != FACTION_FACTIONLESS;
                if (info.use != PropUse::Resource && someones) w.add(e, Owner{ p.faction });
                if (info.use == PropUse::Storage && someones && !w.has<Lock>(e)) w.add(e, Lock{ true, BUILT_LOCK_LEVEL, p.faction });
                // A lock it comes with (a Prisoner Cage's) is its owner's, and open, as one built is
                if (Lock* lk = w.get<Lock>(e); lk && someones && info.use != PropUse::Storage) {
                    lk->faction = p.faction;
                    lk->locked = false;
                }
                claimOwnership(w, e);
            }
            if (e != NO_OBJECT && info.use == PropUse::Storage && !w.has<Storage>(e)) w.add(e, Storage{});
            tag(e, p.tag);
            break;
        }
        case StoryPlace::Kind::Unit: {
            for (int i = 0; i < p.count; ++i) {
                const float a = (float)i * 2.3999632f, r = i == 0 ? 0.0f : 1.1f * std::sqrt((float)i);
                const ObjectId u = spawnUnit(w, t, rng, p.faction, p.x + r * std::cos(a), p.z + r * std::sin(a));
                arrived.push_back(u);
                if (p.count == 1) tag(u, p.tag);
                else if (!p.tag.empty()) tag(u, p.tag + std::to_string(i + 1));
            }
            break;
        }
        case StoryPlace::Kind::Mob: {
            MobKind k;
            if (!mobKindNamed(p.key, k)) break;
            for (int i = 0; i < p.count; ++i) {
                const float a = (float)i * 2.3999632f, r = i == 0 ? 0.0f : 1.3f * std::sqrt((float)i);
                const ObjectId e = spawnMob(w, t, rng, k, mobFaction(k), p.x + r * std::cos(a), p.z + r * std::sin(a));
                arrived.push_back(e);
                if (p.count == 1) tag(e, p.tag);
                else if (!p.tag.empty()) tag(e, p.tag + std::to_string(i + 1));
            }
            break;
        }
        case StoryPlace::Kind::Item:
            spawnGroundItem(w, Transform{ p.x, t.heightAt(p.x, p.z), p.z }, storyItemNamed(p.key), p.count);
            break;
        case StoryPlace::Kind::Fill: {
            const ObjectId e = storyTagged(w, p.tag);
            Storage* s = e != NO_OBJECT ? w.get<Storage>(e) : nullptr;
            if (!s) break;
            const int item = storyItemNamed(p.key);
            const ItemDef* d = findItem(item);
            int left = p.count;
            const int most = d ? std::max(1, d->maxStackSize) : 1;
            for (ItemStack& slot : s->slots) {
                if (left <= 0) break;
                if (slot.item != 0 && slot.item != item) continue;
                const int put = std::min(left, most - (slot.item == item ? slot.count : 0));
                if (put <= 0) continue;
                slot.item = item;
                slot.count += put;
                left -= put;
            }
            propStorageChanged(w, e);
            break;
        }
        case StoryPlace::Kind::Gear:
            // The unit tagged, or each of a group tagged (guard: guard1, guard2...)
            for (ObjectId u : storyGroup(w, p.tag)) wearOrCarry(w, u, storyItemNamed(p.key), p.count);
            break;
        case StoryPlace::Kind::Down:
            for (ObjectId u : storyGroup(w, p.tag)) knockOut(w, u);
            break;
        case StoryPlace::Kind::Role: {
            // Every unit whose tag starts with this one (a group tagged guard is guard1, guard2...)
            for (ObjectId u : w.view<StoryTag, Entity>()) {
                const std::string& tg = w.get<StoryTag>(u)->tag;
                if (tg.compare(0, p.tag.size(), p.tag) != 0) continue;
                const Faction* f = w.get<Faction>(u);
                const Transform* at = w.get<Transform>(u);
                if (!f || !at) continue;
                if (f->id == FACTION_PLAYER) {
                    if (p.key == "citizen") makeCitizen(w, u);
                    continue;
                }
                const Vec2 home{ at->x, at->z };
                if (p.key == "citizen") makeNpcCitizen(w, u, home);
                else if (p.key == "guard") makeNpcFortified(w, u, home);
                else makeNpcMilitary(w, u);
            }
            break;
        }
        case StoryPlace::Kind::Cage:
        case StoryPlace::Kind::Keep:
            break;
        }
    }
    // What those who arrive wear and carry, and where they head
    for (ObjectId u : arrived) {
        for (size_t from = 0; !p.gear.empty() && from <= p.gear.size();) {
            size_t plus = p.gear.find('+', from);
            if (plus == std::string::npos) plus = p.gear.size();
            const std::string one = p.gear.substr(from, plus - from);
            const size_t colon = one.find(':');
            const int n = colon == std::string::npos ? 1 : std::max(1, std::atoi(one.c_str() + colon + 1));
            wearOrCarry(w, u, storyItemNamed(one.substr(0, colon)), n);
            from = plus + 1;
        }
        if (p.goX >= 0.0f) walkSolo(w, t, u, Vec2{ p.goX, p.goZ });
    }
}
}

void setUpStoryMission(World& w, Terrain& t, Rng& rng, const StoryMission& m) {
    // The nature the map lays: trees, boulders, ore, mushrooms
    for (const StoryMapProp& np : storyMapProps(m.map)) {
        PropKind k;
        if (!propKindNamed(np.key, k)) continue;
        makeProp(w, k, Transform{ np.x, t.heightAt(np.x, np.z), np.z }, rng.unit() * 6.2831853f);
    }
    // All but those who arrive later
    for (const StoryPlace& p : m.places) {
        if (p.at < 0.0) putPlace(w, t, rng, p);
    }
    settleClaimOwnership(w);
    // Your schedule, where the mission sets one
    if (!m.schedule.empty()) {
        BehaviorGroups& g = behaviorGroups(w);
        scheduleFromText(m.schedule, g.schedule);
        ++g.version;
    }
    // How you stand with the factions in it, where the story says otherwise than the loop
    std::map<int, int> rep = playerReputation(w);
    for (const auto& [pair, value] : m.standings) {
        if (pair.first == FACTION_PLAYER) rep[pair.second] = value;
        else if (pair.second == FACTION_PLAYER) rep[pair.first] = value;
    }
    setPlayerReputation(w, rep);
    // Diplomats for the factions in it only
    newDiplomats(w);
    std::map<int, int>& by = w.resource<Diplomats>().byFaction;
    for (auto it = by.begin(); it != by.end();) {
        const int f = it->first;
        const bool in = f == FACTION_PLAYER || std::find(m.onMap.begin(), m.onMap.end(), f) != m.onMap.end() ||
                        std::find(m.voices.begin(), m.voices.end(), f) != m.voices.end();
        it = in ? std::next(it) : by.erase(it);
    }
    StoryState& s = w.resource<StoryState>();
    s = StoryState{};
    s.mission = m.number;
}

void storySystem(World& w, Terrain& t, double clock, double realDt) {
    StoryState& s = w.resource<StoryState>();
    if (s.mission == 0 || s.result != StoryResult::Playing) return;
    const StoryMission* m = storyMission(s.mission);
    if (!m) return;
    s.seconds += realDt;
    // A unit the mission set down holds on, neither waking nor dying, while the mission lasts (in a bed or not: a goal may
    // need several of them in beds at once)
    for (const StoryPlace& p : m->places) {
        if (p.kind != StoryPlace::Kind::Down && p.kind != StoryPlace::Kind::Keep) continue;
        for (ObjectId u : storyGroup(w, p.tag)) {
            Unconscious* un = w.get<Unconscious>(u);
            if (!un) continue;
            un->dying = 0.0f;
            un->conscious = std::min(un->conscious, 0.0f);
        }
    }
    if (clock < s.nextLook) return;
    s.nextLook = clock + 30.0;   // a quarter of a real second
    const double hours = (clock - m->day * 86400.0) / 3600.0;   // the hour of the mission's day (past 24 on the next)
    say(w, s, *m, "start");
    // Hours spoken of
    for (const StoryLine& l : m->lines) {
        if (l.cue.rfind("hour ", 0) == 0 && hours >= std::atof(l.cue.c_str() + 5)) say(w, s, *m, l.cue);
    }
    // A talk: one of your units with a Talk order beside the unit it is to talk with (tagged)
    for (ObjectId u : w.view<TalkOrder, Transform>()) {
        if (!isYours(w, u)) continue;
        const ObjectId npc = w.get<TalkOrder>(u)->npc;
        const StoryTag* tg = npc != NO_OBJECT ? w.get<StoryTag>(npc) : nullptr;
        const Transform* a = w.get<Transform>(u);
        const Transform* b = npc != NO_OBJECT ? w.get<Transform>(npc) : nullptr;
        if (tg && b && std::hypot(a->x - b->x, a->z - b->z) < 2.5f) {
            s.talked = true;
            s.talkedTo = tg->tag;
        }
    }
    // Those who arrive later: at their hour, once (the cue is kept in said, so a loaded game does not bring them twice)
    for (size_t i = 0; i < m->places.size(); ++i) {
        const StoryPlace& p = m->places[i];
        if (p.at < 0.0 || hours < p.at) continue;
        const std::string cue = arriveCue(i);
        if (std::find(s.said.begin(), s.said.end(), cue) != s.said.end()) continue;
        s.said.push_back(cue);
        Rng rng;
        rng.gen.seed((unsigned)(s.mission * 1000 + i));
        putPlace(w, t, rng, p);
    }
    const int yoursPlaced = placedUnits(*m, s, FACTION_PLAYER), yoursStanding = standingOf(w, FACTION_PLAYER);
    if (yoursStanding < yoursPlaced) say(w, s, *m, "down");
    // The goals: the next in order, and any bonus
    for (size_t i = 0; i < m->goals.size(); ++i) {
        const StoryGoal& g = m->goals[i];
        if (storyGoalDone(s, (int)i)) continue;
        if (!g.bonus && (int)i != s.goal) continue;
        if (!goalMet(w, *m, s, g, hours)) continue;
        s.done |= 1u << i;
        say(w, s, *m, g.bonus ? "bonus" : "goal " + std::to_string(i + 1));
        if (!g.bonus) {
            // On to the next one that is not a bonus
            int next = (int)i + 1;
            while (next < (int)m->goals.size() && m->goals[(size_t)next].bonus) ++next;
            s.goal = next;
        }
    }
    bool all = true;
    for (size_t i = 0; i < m->goals.size(); ++i) {
        if (!m->goals[i].bonus && !storyGoalDone(s, (int)i)) all = false;
    }
    if (all) {
        s.result = StoryResult::Won;
        say(w, s, *m, "win");
        return;
    }
    for (const StoryFail& f : m->fails) {
        bool failed = false;
        switch (f.kind) {
        case StoryFailKind::Hour: failed = hours >= f.value; break;
        case StoryFailKind::Lost: failed = yoursPlaced - yoursStanding >= (int)f.value; break;
        case StoryFailKind::Dead: {
            // The unit tagged, or any of a group tagged, is dead (or gone)
            const std::vector<ObjectId> group = storyGroup(w, f.what);
            failed = group.empty();
            for (ObjectId u : group) failed = failed || w.has<Corpse>(u);
            break;
        }
        case StoryFailKind::Gone: failed = storyTagged(w, f.what) == NO_OBJECT; break;
        }
        if (failed) {
            s.result = StoryResult::Failed;
            s.failKey = f.textKey;
            say(w, s, *m, "fail");
            return;
        }
    }
    // The DEMO-NPC: the steps of the goal being worked on, and of any bonus not done
    if (s.demo && s.goal < (int)m->demo.size()) {
        for (const StoryDemoStep& step : m->demo[(size_t)s.goal]) demoStep(w, t, *m, step);
    }
}

int storyItemId(const std::string& key) { return storyItemNamed(key); }
