#include "app.h"
#include "language.h"
#include "party_ui.h"
#include "scenario_ui.h"
#include "settings_menu.h"
#include "claims.h"
#include "props.h"
#include "selection.h"
#include "systems.h"
#include "ui_layout_panels.h"
#include "play_state.h"

#include <algorithm>
#include <cstdio>
#include <set>

// ---- The text-overflow check (`overflow` on the control channel): every start-menu screen, each drawn once with the renderer
// noting every text and every panel, box and button plate. What it finds, on each screen:
//   - text partly over a panel, box or button drawn before it: it runs out of that box (or onto a button it is not on)
//   - a button drawn after a text, over part of it
//   - text cut off sideways by its list's clip
//   - text over other text
//   - text past the window's edge
// Text wholly inside its box, and text a scrim was drawn over (a question over a menu), is fine. The screens are set up as the
// title screen's buttons set them up, in the language and window size the game has: the control script changes those between runs.

using namespace play;

namespace {

// The part of a line of text the letters fill: the line's box less most of the space above capitals and below descenders
Rect inkOf(const Rect& r) {
    return Rect{ r.x + 1.0f, r.y + r.h * 0.22f, std::max(0.0f, r.w - 2.0f), r.h * 0.56f };
}

Rect overlap(const Rect& a, const Rect& b) {
    const float x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
    const float x1 = std::min(a.x + a.w, b.x + b.w), y1 = std::min(a.y + a.h, b.y + b.h);
    return Rect{ x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0) };
}

bool inside(const Rect& in, const Rect& box, float slack) {
    return in.x >= box.x - slack && in.y >= box.y - slack && in.x + in.w <= box.x + box.w + slack && in.y + in.h <= box.y + box.h + slack;
}

std::string shortText(const std::string& s) {
    if (s.size() <= 48) return s;
    size_t cut = 45;
    while (cut > 0 && ((unsigned char)s[cut] & 0xC0) == 0x80) --cut;   // not inside a character
    return s.substr(0, cut) + "...";
}

std::string rectText(const Rect& r) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%d,%d %dx%d", (int)r.x, (int)r.y, (int)r.w, (int)r.h);
    return buf;
}

}

// In a game: every window and panel the game has, one at a time, over the game as it is (start a game first, with props to open:
// an Advanced Crafting prop, a Research Table, a store and a Stall of yours). A window whose prop is missing is listed as skipped.
void App::textCheckGameSteps() {
    auto closeAll = [this] {
        if (panelOpen) closePanel();
        closeDropdown();
        altar = AltarUi{};
        ghostsUi = GhostsUi{};
        squadsUi = SquadsUi{};
        groupsUi = BehaviorGroupsUi{};
        storeFilterUi = StoreFilterUi{};
        stallUi = StallUi{};
        craftUi = CraftUi{};
        factionInfoOpen = false;
        diplomatOpen = false;
        selectMenuOpen = false;
        logFilterOpen = false;
        session.contextMenu.open = false;
        itemMenu.open = false;
        if (planPopup.open) closePlanPopup();
        noticeSec = 0.0f;   // a notice from the last window's opening is not this one's
        closeDeveloper();
        closePerimeter();
        openConsole(false);
        debugView.open = false;
        screen = Screen::Playing;
    };
    auto add = [&](const std::string& name, std::function<void()> setUp) {
        textCheck.steps.push_back({ name, [closeAll, setUp] { closeAll(); setUp(); } });
    };
    // A prop of yours that passes `want`, or none
    auto mine = [this](std::function<bool(ObjectId, const Prop&)> want) {
        for (ObjectId e : world.view<Prop>()) {
            const Prop* p = world.get<Prop>(e);
            const Owner* own = world.get<Owner>(e);
            if (world.has<Blueprint>(e) || (own && own->faction != FACTION_PLAYER)) continue;
            if (want(e, *p)) return e;
        }
        return NO_OBJECT;
    };
    auto altarOf = [this](bool yours) {
        for (const Claim& c : claimsOf(world)) {
            if (!c.camp && (c.owner == FACTION_PLAYER) == yours && c.owner >= 0 && !isMobFaction(c.owner)) return std::make_pair(c.altar, c.owner);
        }
        return std::make_pair(NO_OBJECT, -1);
    };
    auto missing = [this](const std::string& what) { textCheck.findings.push_back("skipped: " + what); };
    auto unitShown = [this] {
        clearSelection(world);
        if (const ObjectId u = firstSquadUnit(world); u != NO_OBJECT) world.add(u, Selected{});
        unitOpen = true;
    };

    add("game", [] {});
    add("game pause", [this] { screen = Screen::Pause; });
    const char* const settingsTabs[] = { "graphics", "interface", "language", "controls", "audio" };
    for (int t = 0; t < 5; ++t) {
        add(std::string("game settings ") + settingsTabs[t], [this, t] {
            backScreen = Screen::Pause;
            screen = Screen::Settings;
            settingsUi.tab = (SettingsTab)t;
            settingsUi.openRow = -1;
            settingsUi.dragRow = -1;
        });
    }
    add("game save", [this] { openPanel(true); });
    add("game load", [this] { openPanel(false); });
    const char* const unitTabs[] = { "inventory", "profile", "stats", "behavior", "build" };
    for (int t = 0; t < (int)UnitTab::Count; ++t) {
        add(std::string("game unit ") + unitTabs[t], [this, t, unitShown] { unitShown(); unitTab = (UnitTab)t; });
    }
    const char* const factionSubs[] = { "squads", "reputation", "settings" };
    add("game squad tab", [this] { squadCollapsed = false; factionTab = FACTION_TAB_SQUAD; });
    for (int t = 0; t < 3; ++t) {
        add(std::string("game faction ") + factionSubs[t], [this, t] { squadCollapsed = false; factionTab = FACTION_TAB_FACTION; factionSub = t; });
    }
    for (int t = 0; t <= 4; ++t) {
        add("game information " + std::to_string(t), [this, t] { combatCollapsed = false; infoTab = t; });
    }
    add("game log filter", [this] { combatCollapsed = false; logFilterOpen = true; });
    add("game altar", [this] { openAltar(); });
    add("game manage squads", [this] { openManageSquads(); });
    add("game plans", [this] { togglePlanPopup(); });
    add("game developer", [this] { openDeveloper(); });
    add("game console", [this] { openConsole(true); });
    add("game debug view", [this] { debugView.open = true; });
    add("game behavior groups", [this, altarOf, missing] {
        const auto a = altarOf(true);
        if (a.first == NO_OBJECT) return missing("behavior groups (no Altar of yours)");
        openBehaviorGroups(a.first);
    });
    add("game schedule", [this, altarOf] { if (const auto a = altarOf(true); a.first != NO_OBJECT) openSchedule(a.first); });
    add("game perimeter", [this, altarOf] { if (const auto a = altarOf(true); a.first != NO_OBJECT) openPerimeter(a.first); });
    add("game ghosts", [this, altarOf] { if (const auto a = altarOf(true); a.first != NO_OBJECT) openGhosts(a.first); });
    add("game other faction", [this, altarOf, missing] {
        const auto a = altarOf(false);
        if (a.first == NO_OBJECT) return missing("another faction's windows (no other faction's Altar)");
        openFactionInfo(a.second);
    });
    add("game diplomats", [this, altarOf] { if (const auto a = altarOf(false); a.first != NO_OBJECT) openDiplomats(a.second); });
    add("game other altar", [this, altarOf] { if (const auto a = altarOf(false); a.first != NO_OBJECT) openAltar(a.second); });
    add("game other behavior groups", [this, altarOf] { if (const auto a = altarOf(false); a.first != NO_OBJECT) openBehaviorGroups(a.first, a.second); });
    add("game craft", [this, mine, missing] {
        const ObjectId p = mine([](ObjectId, const Prop& q) { return propInfo(q.kind).advanced; });
        if (p == NO_OBJECT) return missing("craft (no Advanced Crafting prop of yours)");
        openCraftWindow(p, false);
    });
    add("game research", [this, mine, missing] {
        const ObjectId p = mine([](ObjectId, const Prop& q) { return q.kind == PropKind::ResearchTable; });
        if (p == NO_OBJECT) return missing("research (no Research Table of yours)");
        openCraftWindow(p, true);
    });
    add("game store filter", [this, mine, missing] {
        const ObjectId p = mine([](ObjectId, const Prop& q) { return hasStoreFilter(q.kind); });
        if (p == NO_OBJECT) return missing("store filter (no store of yours)");
        openStoreFilter(p);
    });
    add("game stall", [this, mine, missing] {
        const ObjectId p = mine([this](ObjectId e, const Prop&) { return world.has<StallStock>(e); });
        if (p == NO_OBJECT) return missing("stall (no built Stall of yours)");
        openStall(p);
    });
}

void App::textCheckStart(const std::string& only) {
    textCheck = TextCheck{};
    textCheck.running = true;
    textCheck.only = only;
    textCheck.inGame = screen == Screen::Playing || screen == Screen::Pause;
    if (textCheck.inGame) {
        textCheckGameSteps();
        if (!only.empty()) {
            auto& st = textCheck.steps;
            st.erase(std::remove_if(st.begin(), st.end(), [&](const auto& x) { return x.first.find(only) == std::string::npos; }), st.end());
        }
        if (textCheck.steps.empty()) textCheck.running = false;
        return;
    }
    auto title = [this] {
        if (panelOpen) closePanel();
        closeDropdown();
        screen = Screen::Title;
        backScreen = Screen::Title;
    };
    auto add = [&](const std::string& name, std::function<void()> setUp) {
        textCheck.steps.push_back({ name, [title, setUp] { title(); setUp(); } });
    };
    add("title", [] {});
    add("load", [this] { openPanel(false); });
    const char* const settingsTabs[] = { "graphics", "interface", "language", "controls", "audio" };
    for (int t = 0; t < 5; ++t) {
        add(std::string("settings ") + settingsTabs[t], [this, t] {
            backScreen = Screen::Title;
            screen = Screen::Settings;
            settingsUi.tab = (SettingsTab)t;
            settingsUi.openRow = -1;
            settingsUi.dragRow = -1;
        });
    }
    add("no world yet", [this] { screen = Screen::DefaultWorldAsk; });
    add("freeplay maps", [this] { openMapPick(); });
    add("scenarios", [this] {
        openMapPick();
        if (!mapPick.maps.empty()) openParty(mapPick.maps[(size_t)std::max(0, mapPick.map)]);
    });
    const char* const partyTabs[] = { "identity", "stats", "gear", "items" };
    for (int t = 0; t < 4; ++t) {
        add(std::string("party ") + partyTabs[t], [this, t] {
            openMapPick();
            if (mapPick.maps.empty()) return;
            openParty(mapPick.maps[(size_t)std::max(0, mapPick.map)]);
            openPartyMenu();
            partyUi.tab = (PartyTab)t;
        });
    }
    add("story", [this] { openStoryMenu(); });
    add("raid", [this] { openRaidMenu(); });
    // Its tabs are kept between visits, so each is set
    for (int t = 0; t < 3; ++t) {
        add(t == 0 ? "world generation" : t == 1 ? "world generation paint" : "world generation theme", [this, t] {
            toolsFromFreeplay = false;
            openWorldGen();
            worldGenUi.paintTab = t == 1;
            worldGenUi.themeTab = t == 2;
        });
    }
    const char* const scenarioTabs[] = { "units", "mobs", "props", "rules" };
    for (int t = 0; t < 4; ++t) {
        add(std::string("custom scenario ") + scenarioTabs[t], [this, t] {
            openScenarioEditor();
            scenarioEdit.tab = (ScenarioTab)t;
        });
    }
    // overflow <words>: only the screens whose name holds them, and the last one is left up (to be looked at)
    if (!only.empty()) {
        auto& st = textCheck.steps;
        st.erase(std::remove_if(st.begin(), st.end(), [&](const auto& x) { return x.first.find(only) == std::string::npos; }), st.end());
        if (textCheck.steps.empty()) textCheck.running = false;
    }
}

// Called every frame before drawing. A step is set up, given two frames to settle (layouts, scroll clamps), drawn once with the
// renderer noting, and read on the frame after.
void App::textCheckFrame() {
    if (!textCheck.running) return;
    if (renderer.textAudit.on) {
        renderer.textAudit.on = false;
        textCheckRead(textCheck.steps[textCheck.step].first);
        ++textCheck.step;
        textCheck.frames = 0;
    }
    if (textCheck.step >= textCheck.steps.size()) {
        textCheck.running = false;
        if (textCheck.only.empty()) {
            if (panelOpen) closePanel();
            screen = textCheck.inGame ? Screen::Playing : Screen::Title;
        }
        return;
    }
    if (textCheck.frames == 0) textCheck.steps[textCheck.step].second();
    if (++textCheck.frames >= 3 && !afterFadeOut) {
        renderer.textAudit = Renderer::TextAudit{};
        renderer.textAudit.on = true;
    }
}

void App::textCheckRead(const std::string& stepName) {
    const Renderer::TextAudit& a = renderer.textAudit;
    const Rect window{ 0.0f, 0.0f, (float)winW, (float)winH };
    std::set<std::string> said;   // one line per text and problem on a screen
    auto note = [&](const std::string& text, const std::string& what) {
        const std::string line = stepName + ": \"" + shortText(text) + "\" " + what;
        if (said.insert(line).second) textCheck.findings.push_back(line);
    };
    for (const auto& d : a.dropped) note(d.first, "does not fit its box " + rectText(d.second) + ": its last lines are left out");
    textCheck.texts += (int)a.texts.size();
    ++textCheck.screens;
    for (size_t i = 0; i < a.texts.size(); ++i) {
        const Renderer::TextAuditText& t = a.texts[i];
        Rect ink = inkOf(t.r);
        if (t.clipped) {
            const Rect seen = overlap(ink, t.clip);
            if (seen.w <= 0.0f || seen.h <= 0.0f) continue;   // scrolled out of its list
            // Cut at the side (cut at the top or bottom is a list scrolled part way)
            if (ink.x < t.clip.x - 1.0f || ink.x + ink.w > t.clip.x + t.clip.w + 1.0f) note(t.text, "is cut off at the side of its list " + rectText(t.clip));
            ink = seen;
        }
        // Cut so short it cannot be read: two characters or fewer before the dots
        if (!t.full.empty() && t.text.size() > 3 && t.text.compare(t.text.size() - 3, 3, "...") == 0) {
            int chars = 0;
            for (size_t c = 0; c + 3 < t.text.size(); ++c) chars += ((unsigned char)t.text[c] & 0xC0) != 0x80;
            if (chars <= 2) note(t.full, "is cut to \"" + t.text + "\": too short to read");
        }
        const Rect onScreen = overlap(ink, window);
        if (onScreen.w <= 0.0f || onScreen.h <= 0.0f) continue;   // wholly off the window: never seen
        if (!inside(ink, window, 1.0f)) note(t.text, "runs off the window at " + rectText(t.r));
        for (const Renderer::TextAuditBox& b : a.boxes) {
            const Rect o = overlap(ink, b.r);
            if (o.w < 2.0f || o.h < 2.0f || inside(ink, b.r, 1.5f) || t.order > b.coveredAt) continue;
            if (b.order < t.order) note(t.text, std::string("runs out of the ") + (b.button ? "button " : "box ") + rectText(b.r));
            else if (b.button) note(t.text, "is under the button " + rectText(b.r));
        }
        for (size_t k = i + 1; k < a.texts.size(); ++k) {
            const Renderer::TextAuditText& u = a.texts[k];
            if (u.text == t.text && std::abs(u.r.x - t.r.x) < 4.0f && std::abs(u.r.y - t.r.y) < 4.0f) continue;   // a shadow under it
            Rect other = inkOf(u.r);
            if (u.clipped) other = overlap(other, u.clip);
            const Rect o = overlap(ink, other);
            const float smaller = std::min(ink.w * ink.h, other.w * other.h);
            if (o.w < 2.0f || o.h < 2.0f || smaller <= 0.0f || o.w * o.h < 0.10f * smaller) continue;
            note(t.text, "overlaps \"" + shortText(u.text) + "\"");
        }
    }
}

std::string App::textCheckReport() const {
    char head[160];
    std::snprintf(head, sizeof head, "overflow %dx%d %s: %d screens, %d texts, %d problems", winW, winH, settings.language.c_str(),
                  textCheck.screens, textCheck.texts, (int)textCheck.findings.size());
    std::string out = head;
    for (const std::string& f : textCheck.findings) out += "\n  " + f;
    return out;
}
