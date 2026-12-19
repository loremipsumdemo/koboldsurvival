#include "app.h"
#include <fstream>
#include <sstream>
#include "behavior.h"
#include "level.h"
#include "story.h"
#include "user_files.h"
#include "building.h"
#include "systems.h"
#include "trade.h"
#include "storage.h"

using namespace play;

// Story Mode: four (then ten) missions, each on a map made for it, each played as one faction with only the factions of its story in it.
// The list is opened from the title screen; a mission starts like a new game, on its baked map (MAP_SOURCE_STORY, so a save of it
// loads it again); its goals stand at the top left; when it is won or lost a window says so, with the time, and offers the next one.

namespace {
std::string storyFilePath() { return userFilesDir() + "/story.txt"; }

// The best times, by mission: "best <n> <seconds>" lines
std::map<int, int> readStoryBests() {
    std::map<int, int> out;
    std::ifstream in(std::filesystem::u8path(storyFilePath()));
    std::string word;
    int n = 0, secs = 0;
    while (in >> word >> n >> secs) {
        if (word == "best" && secs > 0) out[n] = secs;
    }
    return out;
}

void writeStoryBest(int number, int seconds) {
    std::map<int, int> bests = readStoryBests();
    const auto it = bests.find(number);
    if (it != bests.end() && it->second <= seconds) return;
    bests[number] = seconds;
    std::ofstream out(std::filesystem::u8path(storyFilePath()), std::ios::trunc);
    for (const auto& [n, s] : bests) out << "best " << n << ' ' << s << '\n';
}

std::string clockText(double seconds) {
    const int s = std::max(0, (int)seconds);
    char buf[16];
    std::snprintf(buf, sizeof buf, "%d:%02d", s / 60, s % 60);
    return buf;
}

struct StoryListLayout {
    Rect box, heading, list, brief, back, play, demo;
    std::vector<Rect> rows;
    int first = 0, visible = 0;
};

StoryListLayout layoutStoryList(int W, int H, int count, int scroll) {
    StoryListLayout L;
    const float s = uiScaleFor((float)H);
    const float bw = std::min((float)W - 40.0f * s, 860.0f * s), bh = std::min((float)H - 40.0f * s, 560.0f * s);
    L.box = Rect{ ((float)W - bw) * 0.5f, ((float)H - bh) * 0.5f, bw, bh };
    const float pad = 18.0f * s, rowH = 36.0f * s, gap = 6.0f * s, btnH = 40.0f * s;
    L.heading = Rect{ L.box.x + pad, L.box.y + pad, bw - 2.0f * pad, 28.0f * s };
    const float top = L.heading.y + L.heading.h + 10.0f * s, bottom = L.box.y + bh - pad - btnH - 12.0f * s;
    const float listW = bw * 0.42f;
    L.list = Rect{ L.box.x + pad, top, listW, bottom - top };
    L.brief = Rect{ L.list.x + listW + pad, top, bw - listW - 3.0f * pad, bottom - top };
    L.visible = std::max(1, (int)((L.list.h + gap) / (rowH + gap)));
    L.first = std::clamp(scroll, 0, std::max(0, count - L.visible));
    for (int i = 0; i < L.visible && L.first + i < count; ++i) L.rows.push_back(Rect{ L.list.x, L.list.y + (float)i * (rowH + gap), listW, rowH });
    const float bwid = 170.0f * s, by = L.box.y + bh - pad - btnH;
    L.back = Rect{ L.box.x + pad, by, bwid, btnH };
    L.play = Rect{ L.box.x + bw - pad - bwid, by, bwid, btnH };
    L.demo = Rect{ L.play.x - gap * 2.0f - bwid, by, bwid, btnH };
    return L;
}

struct StoryHudLayout {
    Rect goals;
    Rect end, endNext, endRetry, endTitle;
};

StoryHudLayout layoutStoryHud(int W, int H, int goalRows) {
    StoryHudLayout L;
    const float s = uiScaleFor((float)H);
    const float w = 330.0f * s, rowH = 22.0f * s;
    L.goals = Rect{ 10.0f * s, 70.0f * s, w, 38.0f * s + (float)goalRows * rowH };
    const float ew = 460.0f * s, eh = 230.0f * s;
    L.end = Rect{ ((float)W - ew) * 0.5f, ((float)H - eh) * 0.4f, ew, eh };
    const float bw = 136.0f * s, bh = 38.0f * s, gap = 10.0f * s, by = L.end.y + eh - 18.0f * s - bh;
    const float x0 = L.end.x + (ew - 3.0f * bw - 2.0f * gap) * 0.5f;
    L.endRetry = Rect{ x0, by, bw, bh };
    L.endTitle = Rect{ x0 + bw + gap, by, bw, bh };
    L.endNext = Rect{ x0 + 2.0f * (bw + gap), by, bw, bh };
    return L;
}
}

std::string App::storyReport() {
    const StoryState& st = world.resource<StoryState>();
    if (st.mission == 0) return "no story mission";
    std::ostringstream out;
    const char* result = st.result == StoryResult::Won ? "WON" : st.result == StoryResult::Failed ? "FAILED" : "playing";
    char head[160];
    std::snprintf(head, sizeof head, "mission %d %s goal %d done %u time %.1fs hour %.2f%s%s", st.mission, result, st.goal + 1, st.done, st.seconds,
                  std::fmod(gs.clockSeconds, SECONDS_PER_DAY) / SECONDS_PER_HOUR, st.failKey.empty() ? "" : " fail ", st.failKey.c_str());
    out << head;
    // Your units: where, and doing what
    for (ObjectId u : world.view<Entity, Faction, Transform>()) {
        if (world.get<Faction>(u)->id != FACTION_PLAYER || world.has<Mob>(u)) continue;
        const Transform* t = world.get<Transform>(u);
        std::string doing;
        if (world.has<Unconscious>(u)) doing += " down";
        if (world.has<PropOrder>(u)) doing += " proporder";
        if (world.has<CarryOrder>(u)) doing += " carryorder";
        if (world.has<Carrying>(u)) doing += " carrying";
        if (world.has<ConstructOrder>(u)) doing += " construct";
        if (world.has<BuildJob>(u)) doing += " building";
        if (world.has<Working>(u)) doing += " working";
        if (world.has<SoloMove>(u) || world.has<ActiveSquadMember>(u)) doing += " moving";
        if (world.has<AttackOrder>(u)) doing += " attacking";
        if (const Behaviors* b = world.get<Behaviors>(u)) {
            if (b->busy) doing += " task:" + std::string(behaviorKey(b->step.kind));
            for (const BehaviorRule& r : b->rules) {
                if (r.kind == BehaviorKind::AutoHarvest || r.kind == BehaviorKind::AutoCraft || r.kind == BehaviorKind::AutoHaul) {
                    doing += " " + std::string(behaviorKey(r.kind)) + "(" + std::to_string(r.on) + ",why " + std::to_string((int)r.why) + ")";
                }
            }
        }
        if (const Inventory* inv = world.get<Inventory>(u)) {
            for (const ItemStack& s : inv->slots) {
                if (s.count > 0) doing += " has " + std::to_string(s.count) + "x" + std::to_string(s.item);
            }
        }
        char line[96];
        std::snprintf(line, sizeof line, "\n  unit %u at %.0f,%.0f", (unsigned)u, t->x, t->z);
        out << line << (doing.empty() ? " idle" : doing);
    }
    for (ObjectId e : world.view<StoryTag, Transform>()) {
        const Transform* t = world.get<Transform>(e);
        char line[128];
        std::snprintf(line, sizeof line, "\n  tag %s at %.0f,%.0f%s%s", world.get<StoryTag>(e)->tag.c_str(), t->x, t->z,
                      world.has<Unconscious>(e) ? " down" : "", world.has<Corpse>(e) ? " dead" : "");
        out << line;
        if (const Storage* s = world.get<Storage>(e)) {
            for (const ItemStack& st : s->slots) {
                if (st.count > 0) out << " holds " << st.count << "x" << st.item;
            }
        }
        // Another faction's unit: what it carries (a trader's goods)
        const Faction* f = world.get<Faction>(e);
        if (const Inventory* inv = world.get<Inventory>(e); inv && f && f->id != FACTION_PLAYER) {
            for (const ItemStack& st : inv->slots) {
                if (st.count > 0) out << " has " << st.count << "x" << st.item;
            }
        }
    }
    // The trade the demo would make: what checkTrade says of it
    if (!lastDemoTrade.empty()) out << "\n  trade: " << lastDemoTrade;
    return out.str();
}

int App::storyBest(int number) const {
    const std::map<int, int> bests = readStoryBests();
    const auto it = bests.find(number);
    return it == bests.end() ? 0 : it->second;
}

int App::storyUnlocked() const {
    // The first, and each after one that has been won
    const std::map<int, int> bests = readStoryBests();
    int n = 1;
    while (bests.count(n)) ++n;
    return n;
}

void App::openStoryMenu() {
    storyPick = std::clamp(storyUnlocked(), 1, std::max(1, (int)storyMissions().size()));
    storyScroll = 0;
    screen = Screen::StorySelect;
}

bool App::startStoryMission(int number, bool demo) {
    const StoryMission* m = storyMission(number);
    if (!m) return false;
    std::string err;
    const std::shared_ptr<const ChunkSource> source = storyMapSource(m->map, err);
    if (!source) {
        refuse(langf("MISC_LOAD_FAILED", { lang(m->titleKey), err }));
        return false;
    }
    renderer.pickLoadingArt();
    LoadingScreen loading(window, renderer);
    loading.show(0.2f, lang("LOADING_MAP"));
    audio::stopTracks();
    resetPlayState();
    world = World{};
    terrain.open(source);
    renderer.uploadTerrain(terrain);
    // You are the mission's faction; the others in its story are who they always are
    setPlayerSlot(factionSlot(m->play));
    setPlayerFactionName(std::string());
    rng.gen.seed(0x5701u + (unsigned)number);
    loading.show(0.6f, lang("LOADING_WORLD"));
    setUpStoryMission(world, terrain, rng, *m);
    world.resource<StoryState>().demo = demo;
    terrain.prepareNav();
    refreshBuildingTiles(world, terrain);
    rebuildBlocking(world, terrain);
    currentMap = MapChoice{ MAP_SOURCE_STORY, m->map, lang(m->titleKey), m->map };
    gs = GameState{};
    gs.clockSeconds = m->day * SECONDS_PER_DAY + m->hour * SECONDS_PER_HOUR;
    enterLevel();
    storyEndShown = false;
    diplomatChat = DiplomatChat{};
    diplomatMemory.clear();
    clearSelection(world);
    // The first unit of the party selected and the camera on it, following it as a new Freeplay game's does (the DEMO-NPC's
    // party walks off, and the camera goes with it)
    const ObjectId first = firstSquadUnit(world);
    if (first != NO_OBJECT) {
        world.add(first, Selected{});
        focusCameraOnUnit(world, cam, first);
    }
    followUnit = first;
    primeStreaming(world, terrain, cam);
    screen = Screen::Playing;
    loading.fadeOut();
    return true;
}

void App::drawStoryScreen() {
    const std::vector<StoryMission>& list = storyMissions();
    const StoryListLayout L = layoutStoryList(winW, winH, (int)list.size(), storyScroll);
    storyScroll = L.first;
    const float s = uiScaleFor((float)winH);
    const RGBA white{ 1.0f, 1.0f, 1.0f, 1.0f }, gray{ 0.80f, 0.72f, 0.64f, 1.0f }, accent{ 1.0f, 0.78f, 0.30f, 1.0f };
    const int unlocked = storyUnlocked();
    renderer.beginUi(winW, winH);
    drawMenuBackdrop();
    renderer.drawThemedPanel(L.box);
    renderer.drawListText(lang("UILABEL_STORY_MODE"), L.heading.x, L.heading.y, accent);
    for (size_t i = 0; i < L.rows.size(); ++i) {
        const StoryMission& m = list[(size_t)L.first + i];
        const Rect& r = L.rows[i];
        const bool open = m.number <= unlocked;
        const std::string label = langf("UILABEL_STORY_MISSION_ROW", { std::to_string(m.number), lang(m.titleKey) });
        renderer.drawButton(r, renderer.fitListText(label, r.w - 20.0f * s), open, open && r.contains(mouseX, mouseY));
        if (m.number == storyPick) {
            renderer.drawRect(Rect{ r.x, r.y, 5.0f * s, r.h }, accent);
            renderer.drawRect(Rect{ r.x, r.y, r.w, 2.0f * s }, accent);
            renderer.drawRect(Rect{ r.x, r.y + r.h - 2.0f * s, r.w, 2.0f * s }, accent);
            renderer.drawRect(Rect{ r.x + r.w - 2.0f * s, r.y, 2.0f * s, r.h }, accent);
        }
    }
    if (const StoryMission* m = storyMission(storyPick)) {
        float ty = L.brief.y;
        const float lh = renderer.listTextHeight("Ag");
        renderer.drawListText(lang(m->titleKey), L.brief.x, ty, accent);
        ty += lh * 1.4f;
        const int best = storyBest(m->number);
        renderer.drawListText(best > 0 ? langf("UILABEL_STORY_BEST", { clockText(best) }) : lang("UILABEL_STORY_NOT_WON"), L.brief.x, ty, gray);
        ty += lh * 1.4f;
        for (const std::string& ln : renderer.wrapListText(lang(m->briefKey), L.brief.w)) {
            if (ty + lh > L.brief.y + L.brief.h) {
                renderer.auditDropped(lang(m->briefKey), L.brief);
                break;
            }
            renderer.drawListText(ln, L.brief.x, ty, white);
            ty += lh;
        }
    }
    const bool open = storyPick <= unlocked;
    renderer.drawButton(L.back, lang("UILABEL_BACK"), true, L.back.contains(mouseX, mouseY));
    renderer.drawButton(L.demo, lang("UILABEL_STORY_WATCH_DEMO"), true, L.demo.contains(mouseX, mouseY));
    renderer.drawButton(L.play, lang("UILABEL_STORY_PLAY"), open, open && L.play.contains(mouseX, mouseY));
    renderer.endUi();
}

bool App::wheelOnStoryList(float x, float y, float wheel) {
    if (screen != Screen::StorySelect) return false;
    const StoryListLayout L = layoutStoryList(winW, winH, (int)storyMissions().size(), storyScroll);
    if (!L.list.contains(x, y)) return false;
    storyScroll = std::max(0, storyScroll + (wheel > 0.0f ? -1 : 1));
    return true;
}

void App::storyScreenClick(float x, float y) {
    const std::vector<StoryMission>& list = storyMissions();
    const StoryListLayout L = layoutStoryList(winW, winH, (int)list.size(), storyScroll);
    for (size_t i = 0; i < L.rows.size(); ++i) {
        if (L.rows[i].contains(x, y)) {
            storyPick = list[(size_t)L.first + i].number;
            playSfx(Sfx::UiClick);
            return;
        }
    }
    if (L.back.contains(x, y)) {
        playSfx(Sfx::UiBack);
        screen = Screen::Title;
    } else if (L.play.contains(x, y) && storyPick <= storyUnlocked()) {
        playSfx(Sfx::UiClick);
        const int n = storyPick;
        fadeOutThen([this, n] { startStoryMission(n, false); });
    } else if (L.demo.contains(x, y)) {
        playSfx(Sfx::UiClick);
        const int n = storyPick;
        fadeOutThen([this, n] { startStoryMission(n, true); });
    }
}

// The DEMO-NPC's trade steps (trade <trader tag> <item> <n> <pay item>): the trade window lives in the app, so the app
// plays them as a player does: a unit of yours walks up and talks, the goods wanted go on the trader's side, and coins
// go on yours one at a time until the trader would take the offer, then the Trade button.
void App::storyDemoTrade() {
    StoryState& st = world.resource<StoryState>();
    if (!st.demo || st.mission == 0 || st.result != StoryResult::Playing) return;
    const StoryMission* m = storyMission(st.mission);
    if (!m || st.goal < 0 || st.goal >= (int)m->demo.size()) return;
    for (const StoryDemoStep& step : m->demo[(size_t)st.goal]) {
        const std::vector<std::string>& a = step.words;
        if (a.size() >= 3 && a[0] == "take") {
            // take <store tag> <item>: a unit of yours opens the store (Inventory) and takes every stack of the item
            const ObjectId store = storyTagged(world, a[1]);
            const int item = storyItemId(a[2]);
            const Transform* stt = store != NO_OBJECT ? world.get<Transform>(store) : nullptr;
            if (!stt || item == 0) continue;
            if (session.storageProp == store && session.storageUnit != NO_OBJECT) {
                std::string why;
                for (int cell = 0; cell < storageShown(world); ++cell) {
                    const ItemStack* s = storageSlot(world, cell);
                    if (s && s->item == item && s->count > 0) takeFromStorage(world, cell, why);
                }
                closeStorage();
                continue;
            }
            bool going = false;
            ObjectId nearest = NO_OBJECT;
            float best = 0.0f;
            for (ObjectId e : world.view<Entity, Faction, Inventory, Transform>()) {
                if (world.get<Faction>(e)->id != FACTION_PLAYER || world.has<Mob>(e) || outCold(world, e)) continue;
                const PropOrder* po = world.get<PropOrder>(e);
                if (po && po->prop == store) going = true;
                const Transform* et = world.get<Transform>(e);
                const float d = std::hypot(et->x - stt->x, et->z - stt->z);
                if (nearest == NO_OBJECT || d < best) {
                    nearest = e;
                    best = d;
                }
            }
            const Storage* held = world.get<Storage>(store);
            bool any = false;
            for (const ItemStack& s : held ? held->slots : std::vector<ItemStack>{}) any |= s.item == item && s.count > 0;
            if (!any || nearest == NO_OBJECT) continue;
            if (flatGap(world, nearest, store) <= STORAGE_CLOSE_RANGE * 0.5f) {
                // There: the store's window, Take on each stack of the item, closed again
                closeStorage();
                session.storageProp = store;
                session.storageUnit = nearest;
                std::string why;
                for (int cell = 0; cell < storageShown(world); ++cell) {
                    const ItemStack* s = storageSlot(world, cell);
                    if (s && s->item == item && s->count > 0) takeFromStorage(world, cell, why);
                }
                closeStorage();
                world.remove<PropOrder>(nearest);
            } else if (!going) {
                issuePropOrder(world, terrain, { nearest }, store, PropAction::Inventory);
            }
            continue;
        }
        if (a.size() < 5 || a[0] != "trade") continue;
        const ObjectId npc = storyTagged(world, a[1]);
        const int want = storyItemId(a[2]), wantN = std::max(1, std::atoi(a[3].c_str())), pay = storyItemId(a[4]);
        Inventory* ni = npc != NO_OBJECT ? world.get<Inventory>(npc) : nullptr;
        const Transform* nt = npc != NO_OBJECT ? world.get<Transform>(npc) : nullptr;
        if (!ni || !nt || want == 0 || pay == 0) continue;
        // Bought already (the goal is looked at a moment later)
        int carried = 0;
        for (ObjectId e : world.view<Entity, Faction, Inventory>()) {
            if (world.get<Faction>(e)->id == FACTION_PLAYER) carried += carriedCount(*world.get<Inventory>(e), want);
        }
        if (carried >= wantN) continue;
        // The unit of yours that carries the coin, nearest the trader
        ObjectId u = NO_OBJECT;
        float best = 0.0f;
        for (ObjectId e : world.view<Entity, Faction, Inventory, Transform>()) {
            if (world.get<Faction>(e)->id != FACTION_PLAYER || world.has<Mob>(e) || outCold(world, e)) continue;
            if (carriedCount(*world.get<Inventory>(e), pay) <= 0) continue;
            const Transform* et = world.get<Transform>(e);
            const float d = std::hypot(et->x - nt->x, et->z - nt->z);
            if (u == NO_OBJECT || d < best) {
                u = e;
                best = d;
            }
        }
        if (u == NO_OBJECT) continue;
        if (best > 2.5f) {
            const TalkOrder* o = world.get<TalkOrder>(u);
            if (!o || o->npc != npc) issueTalkOrder(world, { u }, npc);
            continue;
        }
        Inventory* pi = world.get<Inventory>(u);
        session.freeTrade = false;
        session.tradeNpc.clear();
        session.tradePlayer.clear();
        int left = wantN;
        for (int slot = 0; slot < INVENTORY_SLOTS && left > 0; ++slot) {
            const ItemStack& s = ni->slots[(size_t)slot];
            if (s.item != want || s.count <= 0) continue;
            const int n = std::min(left, s.count);
            session.tradeNpc.push_back(TradeGhost{ slot, ItemStack{ want, n } });
            left -= n;
        }
        if (session.tradeNpc.empty()) continue;
        bool done = false;
        lastDemoTrade = "no " + a[4] + " to pay with";
        for (int slot = 0; slot < INVENTORY_SLOTS && !done; ++slot) {
            const ItemStack& s = pi->slots[(size_t)slot];
            if (s.item != pay || s.count <= 0) continue;
            session.tradePlayer.push_back(TradeGhost{ slot, ItemStack{ pay, 0 } });
            for (int n = 1; n <= s.count && !done; ++n) {
                session.tradePlayer.back().stack.count = n;
                const TradeStatus ts = checkTrade(world, npc, u);
                lastDemoTrade = std::to_string(n) + " " + a[4] + ": " + ts.text;
                if (ts.ok) {
                    completeTrade(world, npc, u);
                    done = true;
                }
            }
        }
        session.tradeNpc.clear();
        session.tradePlayer.clear();
        if (done) {
            world.remove<TalkOrder>(u);
            if (session.dialogueUnit == npc) endTalk();
        }
    }
}

void App::updateStoryLines() {
    StoryState& st = world.resource<StoryState>();
    if (st.mission == 0) return;
    const StoryMission* m = storyMission(st.mission);
    const std::vector<DiplomatInfo>& list = diplomats();
    auto nameOf = [&](int diplomat) { return (size_t)diplomat < list.size() ? lang(list[(size_t)diplomat].nameKey) : std::string(); };
    for (const StorySay& say : st.out) {
        const int a = diplomatOf(world, say.caller), b = diplomatOf(world, say.responder);
        if (a < 0 || b < 0) continue;
        DiplomatMemory dm;
        dm.event = DiplomatEvent::Idle;
        dm.caller = say.caller;
        dm.responder = say.responder;
        dm.callerDiplomat = a;
        dm.responderDiplomat = b;
        dm.call = diplomatLine(say.call, factionName(say.responder));
        dm.response = diplomatLine(say.response, factionName(say.caller));
        diplomatMemory.push_back(dm);
        const int index = (int)diplomatMemory.size() - 1;
        auto addLine = [&](const std::string& text, Tint tint) {
            LogLine ln;
            ln.text = text;
            ln.tint = tint;
            ln.replay = index;
            gameLog.diplomats.push_back(ln);
        };
        addLine(langf("UILABEL_STORY_LINE", { m ? lang(m->titleKey) : std::string() }), Tint::Green);
        addLine(nameOf(a) + ": " + diplomatPlain(dm.call), Tint::Gray);
        addLine(nameOf(b) + ": " + diplomatPlain(dm.response), Tint::Gray);
        // A story line is always shown, whatever the setting for the diplomats' other talk
        const bool callerRight = dm.caller == FACTION_PLAYER;
        diplomatChat.queue.push_back({ dm.callerDiplomat, dm.caller, callerRight, dm.call, false });
        diplomatChat.queue.push_back({ dm.responderDiplomat, dm.responder, !callerRight, dm.response, false });
    }
    st.out.clear();
    storyDemoTrade();
    // Won or lost: the window comes up once, the game stops under it, and a won time is kept (not the demo's)
    if (st.result != StoryResult::Playing && !storyEndShown) {
        storyEndShown = true;
        session.paused = true;
        if (st.result == StoryResult::Won && !st.demo) writeStoryBest(st.mission, std::max(1, (int)st.seconds));
        playSfx(st.result == StoryResult::Won ? Sfx::UiLoaded : Sfx::UiBack);
    }
}

void App::drawStoryHud() {
    const StoryState& st = world.resource<StoryState>();
    if (st.mission == 0 || screen != Screen::Playing) return;
    const StoryMission* m = storyMission(st.mission);
    if (!m) return;
    const float s = uiScaleFor((float)winH);
    const RGBA white{ 1.0f, 1.0f, 1.0f, 1.0f }, gray{ 0.70f, 0.66f, 0.62f, 1.0f }, done{ 0.45f, 0.95f, 0.45f, 1.0f },
        accent{ 1.0f, 0.78f, 0.30f, 1.0f };
    // The goals shown: those done, the one being worked on, and the bonus ones; those still to come are hidden
    std::vector<std::pair<std::string, RGBA>> rows;
    for (size_t i = 0; i < m->goals.size(); ++i) {
        const StoryGoal& g = m->goals[i];
        const bool isDone = storyGoalDone(st, (int)i);
        if (!g.bonus && (int)i > st.goal) continue;
        std::string text = (isDone ? "[x] " : "[ ] ") + lang(g.textKey);
        if (g.bonus) text = langf("UILABEL_STORY_BONUS", { text });
        rows.push_back({ text, isDone ? done : (int)i == st.goal ? white : gray });
    }
    // A long goal wraps onto more rows rather than being cut short
    const float pad = 8.0f * s, rowH = 22.0f * s;
    const float wrapW = layoutStoryHud(winW, winH, 1).goals.w - 2.0f * pad;
    std::vector<std::pair<std::string, RGBA>> lines;
    for (const auto& [text, tint] : rows) {
        bool first = true;
        for (const std::string& ln : renderer.wrapListText(text, wrapW)) {
            lines.push_back({ first ? ln : "    " + ln, tint });
            first = false;
        }
    }
    rows = std::move(lines);
    // Drawn inside the play screen's own UI pass (drawPlayingScreen): no beginUi/endUi of its own, or the windows drawn after it are lost
    const StoryHudLayout L = layoutStoryHud(winW, winH, (int)rows.size());
    renderer.drawRect(L.goals, RGBA{ 0.05f, 0.04f, 0.06f, 0.78f });
    renderer.drawListText(renderer.fitListText(lang(m->titleKey), L.goals.w - 80.0f * s), L.goals.x + pad, L.goals.y + pad, accent);
    const std::string clock = clockText(st.seconds) + (st.demo ? " " + lang("UILABEL_STORY_DEMO_TAG") : std::string());
    renderer.drawListText(clock, L.goals.x + L.goals.w - pad - renderer.listTextWidth(clock), L.goals.y + pad, white);
    float y = L.goals.y + 30.0f * s;
    for (const auto& [text, tint] : rows) {
        renderer.drawListText(renderer.fitListText(text, L.goals.w - 2.0f * pad), L.goals.x + pad, y, tint);
        y += rowH;
    }
    if (st.result != StoryResult::Playing) {
        renderer.drawThemedPanel(L.end);
        const bool won = st.result == StoryResult::Won;
        renderer.drawUiTextCentered(lang(won ? "UILABEL_STORY_WON" : "UILABEL_STORY_FAILED"), L.end.x + L.end.w * 0.5f, L.end.y + 24.0f * s,
                                    won ? done : RGBA{ 1.0f, 0.45f, 0.40f, 1.0f });
        const std::string line = won ? langf("UILABEL_STORY_TIME", { clockText(st.seconds), clockText(m->parSeconds) })
                                     : lang(st.failKey.empty() ? "UILABEL_STORY_FAILED" : st.failKey);
        float ty = L.end.y + 80.0f * s;
        for (const std::string& ln : renderer.wrapListText(line, L.end.w - 40.0f * s)) {
            renderer.drawUiTextCentered(ln, L.end.x + L.end.w * 0.5f, ty, white);
            ty += renderer.listTextHeight("Ag");
        }
        const bool hasNext = won && storyMission(m->number + 1) != nullptr;
        renderer.drawButton(L.endRetry, lang("UILABEL_STORY_RETRY"), true, L.endRetry.contains(mouseX, mouseY));
        renderer.drawButton(L.endTitle, lang("UILABEL_STORY_MISSIONS"), true, L.endTitle.contains(mouseX, mouseY));
        renderer.drawButton(L.endNext, lang("UILABEL_STORY_NEXT"), hasNext, hasNext && L.endNext.contains(mouseX, mouseY));
    }
}

bool App::pressOnStoryHud(float x, float y) {
    StoryState& st = world.resource<StoryState>();
    if (st.mission == 0 || st.result == StoryResult::Playing || screen != Screen::Playing) return false;
    const StoryMission* m = storyMission(st.mission);
    if (!m) return false;
    const StoryHudLayout L = layoutStoryHud(winW, winH, 0);
    const int n = m->number;
    if (L.endRetry.contains(x, y)) {
        playSfx(Sfx::UiClick);
        const bool demo = st.demo;
        fadeOutThen([this, n, demo] { startStoryMission(n, demo); });
    } else if (L.endTitle.contains(x, y)) {
        playSfx(Sfx::UiBack);
        fadeOutThen([this] {
            audio::stopTracks();
            openStoryMenu();
        });
    } else if (L.endNext.contains(x, y) && st.result == StoryResult::Won && storyMission(n + 1)) {
        playSfx(Sfx::UiClick);
        const bool demo = st.demo;
        fadeOutThen([this, n, demo] { startStoryMission(n + 1, demo); });
    }
    return L.end.contains(x, y);   // the window takes every click on it
}
