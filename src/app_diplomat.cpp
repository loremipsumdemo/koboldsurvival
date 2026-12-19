#include "app.h"
#include "diplomats.h"
#include "story.h"

using namespace play;

// Diplomats (diplomats.h): the Diplomat Dialogue banner at the top middle of the screen, and the window of all of them (See Diplomat on an Altar's
// menu). A diplomat comes with its faction and is not picked: its portrait is tinted by the faction's color.

RGBA diplomatTintOf(const FactionColor& c, float k, float a) {
    const auto toward = [&](float v) { return k * (1.0f - 0.7f * (1.0f - v)); };   // 0.7: not all the way, so a dark color keeps the face plain
    return RGBA{ toward(c.r), toward(c.g), toward(c.b), a };
}

namespace {
constexpr Uint64 CHAT_TYPE_MS = 1500;     // a line types out, first letter to last, over this long however long it is and in any language
constexpr Uint64 CHAT_STEP_MS = 4000;     // a line has been up this long before the next comes, and the banner fades this long after the last
constexpr double CHAT_SAME_SECONDS = 3600.0;   // game time: the same event between the same two factions (either way round) is spoken of once an hour
constexpr size_t CHAT_KEEP = 10;          // the lines waiting to be shown (more than that and the oldest are let go)
constexpr size_t DIPLOMAT_KEEP_MESSAGES = 500;   // the messages remembered, for the Diplomats tab
constexpr int CHAT_SHOWN = 2;             // and shown at a time
// How far a portrait is tinted toward its faction's color (1: the color itself, 0: none): not all the way, so a dark color keeps the face plain
constexpr float DIPLOMAT_TINT = 0.7f;

// The tint of a diplomat's portrait: its faction's color pulled toward white by what DIPLOMAT_TINT leaves, darkened by k (an older line on the
// banner) and as see-through as a (a line fading in or out)
RGBA diplomatTint(int faction, float k = 1.0f, float a = 1.0f) {
    if (faction < 0 || !findFaction(faction)) return RGBA{ k, k, k, a };
    return diplomatTintOf(factionColor(faction), k, a);
}

struct DiplomatLayout {
    Rect box, title, close;
    std::vector<Rect> cells;
};

DiplomatLayout layoutDiplomat(int W, int H, int count) {
    const float s = uiScaleFor((float)H);
    const int cols = 4, rows = std::max(1, (count + cols - 1) / cols);
    const float pad = 14.0f * s, gap = 8.0f * s, line = 30.0f * s;
    const float fixedH = pad + line + gap + pad;
    const float cell = std::min(96.0f * s, std::max(32.0f * s, ((float)H - 20.0f * s - fixedH - (rows - 1) * gap) / rows));
    DiplomatLayout L;
    const float w = cols * cell + (cols - 1) * gap + 2.0f * pad;
    const float h = fixedH + rows * cell + (rows - 1) * gap;
    L.box = Rect{ std::floor((W - w) * 0.5f), std::floor((H - h) * 0.5f), w, h };
    layoutTitleClose(L.box, pad, line, L.title, L.close);
    const float top = L.title.y + line + gap;
    for (int i = 0; i < count; ++i) {
        L.cells.push_back(Rect{ L.box.x + pad + (float)(i % cols) * (cell + gap), top + (float)(i / cols) * (cell + gap), cell, cell });
    }
    return L;
}
}

void App::openDiplomats(int faction) {
    diplomatOpen = true;
    diplomatFaction = faction;
    session.contextMenu.open = false;
    itemMenu.open = false;
    playSfx(Sfx::UiMenuOpen);
}

bool App::pressOnDiplomats() {
    if (!diplomatOpen || screen != Screen::Playing) return false;
    if (e.button.button != SDL_BUTTON_LEFT) return true;
    const float x = e.button.x, y = e.button.y;
    const DiplomatLayout L = layoutDiplomat(winW, winH, (int)diplomats().size());
    if (dismissAt(L.box, L.close, x, y)) {
        diplomatOpen = false;
        playSfx(Sfx::UiBack);
    }
    return true;
}

void App::drawDiplomats() {
    if (!diplomatOpen || screen != Screen::Playing) return;
    const std::vector<DiplomatInfo>& list = diplomats();
    const DiplomatLayout L = layoutDiplomat(winW, winH, (int)list.size());
    const float s = uiScaleFor((float)winH), textH = renderer.listTextHeight("Ag");
    const RGBA white = theme::TEXT, gold = theme::GOLD, dim = theme::TEXT_DIM;
    renderer.drawWindowFrame(L.box, L.title, L.close, lang("UILABEL_DIPLOMATS_TITLE"));
    // The one lit: the Altar's faction's diplomat. Each is tinted by the color of the faction it speaks for.
    const int lit = diplomatOf(world, diplomatFaction);
    const float mx = (float)mouseX, my = (float)mouseY;
    int hover = -1;
    for (size_t i = 0; i < L.cells.size() && i < list.size(); ++i) {
        const Rect& c = L.cells[i];
        const bool on = (int)i == lit;
        if (c.contains(mx, my)) hover = (int)i;
        renderer.drawRect(Rect{ c.x - 3.0f * s, c.y - 3.0f * s, c.w + 6.0f * s, c.h + 6.0f * s }, on ? gold : RGBA{ 0.30f, 0.20f, 0.35f, 1.0f });
        renderer.drawDiplomatPicture((int)i, c, diplomatTint(diplomatHolder(world, (int)i)));
        if (hover == (int)i && !on) renderer.drawRect(c, RGBA{ 1.0f, 1.0f, 1.0f, 0.12f });
    }
    if (hover < 0) return;
    // The details of the one under the pointer
    const DiplomatInfo& p = list[(size_t)hover];
    std::vector<std::pair<std::string, RGBA>> lines;
    lines.push_back({ lang(p.nameKey), gold });
    lines.push_back({ p.mbti, dim });
    const float textW = 260.0f * s;
    for (const std::string& ln : renderer.wrapListText(lang(p.descKey), textW)) lines.push_back({ ln, white });
    if (const int holder = diplomatHolder(world, hover); holder >= 0) lines.push_back({ langf("UILABEL_DIPLOMAT_OF", { factionName(holder) }), dim });
    const float pad = 8.0f * s;
    const float bw = textW + 2.0f * pad, bh = (float)lines.size() * textH + 2.0f * pad;
    const float bx = std::clamp(mx + 18.0f * s, 4.0f, std::max(4.0f, (float)winW - bw - 4.0f));
    const float by = std::clamp(my + 18.0f * s, 4.0f, std::max(4.0f, (float)winH - bh - 4.0f));
    renderer.drawRect(Rect{ bx - 1.5f * s, by - 1.5f * s, bw + 3.0f * s, bh + 3.0f * s }, RGBA{ 0.55f, 0.35f, 0.70f, 1.0f });
    renderer.drawRect(Rect{ bx, by, bw, bh }, RGBA{ 0.07f, 0.04f, 0.11f, 0.97f });
    float ty = by + pad;
    for (const auto& [text, tint] : lines) {
        renderer.drawListText(text, bx + pad, ty, tint);
        ty += textH;
    }
}

// ---- the banner

// The call, then the response. Yours is always on the right; of two others, the one answering is
void App::queueDiplomatChat(const DiplomatMemory& m, bool replay) {
    const bool callerRight = m.caller == FACTION_PLAYER;
    diplomatChat.queue.push_back({ m.callerDiplomat, m.caller, callerRight, m.call, replay });
    diplomatChat.queue.push_back({ m.responderDiplomat, m.responder, !callerRight, m.response, replay });
}

void App::replayDiplomatEvent(int index) {
    if (index < 0 || (size_t)index >= diplomatMemory.size() || !settings.diplomatDialogue) return;
    queueDiplomatChat(diplomatMemory[(size_t)index], true);
}

void App::diplomatSpeak(DiplomatEvent event, int caller, int responder, const std::string& base) {
    const int a = diplomatOf(world, caller), b = diplomatOf(world, responder);
    if (a < 0 || b < 0) return;
    DiplomatMemory m;
    m.event = event;
    m.caller = caller;
    m.responder = responder;
    m.callerDiplomat = a;
    m.responderDiplomat = b;
    // One of two versions of the pair (_CALL and _RESPONSE, or _CALL_2 and _RESPONSE_2), kept as said so that a replay says the same
    static Rng pick{ std::mt19937(0x7a7c0de5u) };
    const std::string v = pick.range(0, 1) == 0 ? "" : "_2";
    m.call = diplomatLine(base + "_CALL" + v, factionName(responder));
    m.response = diplomatLine(base + "_RESPONSE" + v, factionName(caller));
    diplomatMemory.push_back(m);
    const int index = (int)diplomatMemory.size() - 1;
    // The Diplomats tab: what happened, then what each said
    const std::vector<DiplomatInfo>& list = diplomats();
    auto nameOf = [&](int diplomat) { return (size_t)diplomat < list.size() ? lang(list[(size_t)diplomat].nameKey) : std::string(); };
    auto addLine = [&](const std::string& text, Tint tint) {
        LogLine ln;
        ln.text = text;
        ln.tint = tint;
        ln.replay = index;
        gameLog.diplomats.push_back(ln);
    };
    const bool good = event == DiplomatEvent::Allied || event == DiplomatEvent::Trade || event == DiplomatEvent::Rescue;
    addLine(langf(base + "_TRIGGER", { factionName(caller), factionName(responder) }), event == DiplomatEvent::Idle ? Tint::Gray : good ? Tint::Green : Tint::Red);
    addLine(nameOf(a) + ": " + diplomatPlain(m.call), Tint::Gray);
    addLine(nameOf(b) + ": " + diplomatPlain(m.response), Tint::Gray);
    // The last 500 messages are kept (each event is its trigger and two messages: three lines)
    while (gameLog.diplomats.size() > DIPLOMAT_KEEP_MESSAGES / 2 * 3) gameLog.diplomats.erase(gameLog.diplomats.begin(), gameLog.diplomats.begin() + 3);
    if (settings.diplomatDialogue) queueDiplomatChat(m, false);
}

void App::updateDiplomatChat() {
    std::vector<DiplomatCue>& cues = world.resource<DiplomatTalk>().out;
    const Uint64 now = SDL_GetTicks();
    if (screen != Screen::Playing) {
        cues.clear();
        diplomatChat.lastTick = 0;
        return;
    }
    for (const DiplomatCue& c : cues) {
        const int a = diplomatOf(world, c.caller), b = diplomatOf(world, c.responder);
        if (a < 0 || b < 0) continue;
        if (!storyHasFaction(world, c.caller) || !storyHasFaction(world, c.responder)) continue;   // a Story Mode mission: its factions only
        const long long key = ((long long)c.event * 100 + std::min(c.caller, c.responder)) * 100 + std::max(c.caller, c.responder);
        const auto seen = diplomatChat.last.find(key);
        if (seen != diplomatChat.last.end() && gs.clockSeconds >= seen->second && gs.clockSeconds - seen->second < CHAT_SAME_SECONDS) continue;
        diplomatChat.last[key] = gs.clockSeconds;
        diplomatSpeak(c.event, c.caller, c.responder, diplomatEventKey(c.event));
    }
    // A Story Mode mission's own lines, as the mission says them
    updateStoryLines();
    // No chatter when nothing happens between factions (the owner took out the "It's quiet" lines): diplomats speak only of events
    cues.clear();
    while (diplomatChat.queue.size() > CHAT_KEEP && chatRoomSpeed() < 0) diplomatChat.queue.pop_front();   // the Dialogue scene keeps all
    if (!settings.diplomatDialogue) {
        diplomatChat.queue.clear();
        diplomatChat.shown.clear();
        return;
    }
    // The banner: two lines at a time. A new line comes up from below and the older one moves up and is darkened; the one before that leaves.
    // The next line comes only when the newest has been up for 4 seconds, and the banner fades out 4 seconds after the last one.
    // The banner keeps its own clock, which stops while the game is paused (so a line stays up as long, and the fade waits)
    // In the Debug Room's Dialogue scene it stands still until Start, and runs at the scene's speed
    const int roomSpeed = chatRoomSpeed();
    if (dialogueNoticeDue && roomSpeed >= 0) {
        dialogueNoticeDue = false;
        int lines = 0, cut = 0, missing = 0;
        dialogueCheck(lines, cut, missing);
        notice = langf("UILABEL_DEBUG_DIALOGUE_CHECK", { std::to_string(lines), std::to_string(cut), std::to_string(missing) });
        noticeSec = 8.0f;
        noticeIsShot = false;
    }
    const bool frozen = session.paused || session.autoPaused || roomSpeed == 0;
    const Uint64 pace = roomSpeed > 1 ? (Uint64)roomSpeed : 1;
    if (diplomatChat.lastTick && !frozen) diplomatChat.clock += std::min<Uint64>(now - diplomatChat.lastTick, 100) * pace;
    const float dt = diplomatChat.lastTick && !frozen ? std::min(0.1f, (float)(now - diplomatChat.lastTick) / 1000.0f) * (float)pace : 0.0f;
    diplomatChat.lastTick = now;
    const Uint64 chatNow = diplomatChat.clock;
    std::vector<ChatLine>& shown = diplomatChat.shown;
    ChatLine* newest = nullptr;
    for (ChatLine& ln : shown) {
        if (!ln.exiting) newest = &ln;
    }
    const bool waited = !newest || chatNow - newest->shownAt >= CHAT_STEP_MS;
    if (!diplomatChat.queue.empty() && waited) {
        ChatLine ln = diplomatChat.queue.front();
        diplomatChat.queue.pop_front();
        diplomatChat.history.push_back(ln);
        while (diplomatChat.history.size() > DIPLOMAT_KEEP_MESSAGES) diplomatChat.history.pop_front();
        // Only two stay: the oldest of them leaves upward
        int active = 0;
        for (const ChatLine& o : shown) active += o.exiting ? 0 : 1;
        for (ChatLine& o : shown) {
            if (active < CHAT_SHOWN) break;
            if (!o.exiting) {
                o.exiting = true;
                --active;
            }
        }
        ln.shownAt = chatNow;
        ln.alpha = 0.0f;
        ln.dim = 0.0f;
        shown.push_back(ln);
        diplomatChat.fadeOut = false;
        int k = 0;
        for (const ChatLine& o : shown) k += o.exiting ? 0 : 1;
        int i = 0;
        for (ChatLine& o : shown) {
            if (o.exiting) {
                o.slotTarget = -1.0f;
                continue;
            }
            o.slotTarget = (float)i++;
            if (&o == &shown.back()) o.slot = o.slotTarget + 0.8f;   // it comes up from below
        }
    } else if (diplomatChat.queue.empty() && newest && chatNow - newest->shownAt >= CHAT_STEP_MS) {
        diplomatChat.fadeOut = true;
    }
    newest = nullptr;   // (the vector may have grown)
    for (ChatLine& ln : shown) {
        if (!ln.exiting) newest = &ln;
    }
    for (size_t i = 0; i < shown.size(); ++i) {
        ChatLine& ln = shown[i];
        const bool latest = !ln.exiting && &ln == newest;
        const float ease = std::min(1.0f, dt * 10.0f);
        ln.slot += (ln.slotTarget - ln.slot) * ease;
        ln.alpha = std::clamp(ln.alpha + (ln.exiting ? -1.0f : 1.0f) * dt * 4.0f, 0.0f, 1.0f);
        ln.dim += ((latest ? 0.0f : 1.0f) - ln.dim) * std::min(1.0f, dt * 8.0f);
    }
    shown.erase(std::remove_if(shown.begin(), shown.end(), [](const ChatLine& ln) { return ln.exiting && ln.alpha <= 0.01f; }), shown.end());
    if (diplomatChat.fadeOut) {
        diplomatChat.fade = std::max(0.0f, diplomatChat.fade - dt / 0.7f);
        if (diplomatChat.fade <= 0.0f) {
            shown.clear();
            diplomatChat.fadeOut = false;
            diplomatChat.fade = 1.0f;
        }
    } else {
        diplomatChat.fade = std::min(1.0f, diplomatChat.fade + dt * 4.0f);
    }
}

// A chatter card's width and height. The font keeps its pixel size at every window size while the rest scales, so the card is sized
// from the text: at least 840 px wide (as the window allows) and tall enough for the name and two rows, the lines' longest
// (the Debug Room's Dialogue check counts any that would be cut off).
static void chatCardSize(int winW, float s, float textH, float& w, float& rowH) {
    w = std::min((float)winW - 20.0f * s, std::max(560.0f * s, 840.0f));
    rowH = std::max(64.0f * s + 10.0f * s, 7.0f * s + 3.0f * textH + 6.0f * s);
}

void App::drawDiplomatChat() {
    chatBottom = 0.0f;
    if (screen != Screen::Playing || !settings.diplomatDialogue || diplomatChat.shown.empty()) return;
    const float s = uiScaleFor((float)winH), textH = renderer.listTextHeight("Ag");
    const float pic = 64.0f * s, gap = 6.0f * s;
    float w = 0.0f, rowH = 0.0f;
    chatCardSize(winW, s, textH, w, rowH);
    const float x0 = std::floor(((float)winW - w) * 0.5f);
    // Under PAUSED and the DEMO play tag, never over them
    float top = session.paused ? renderer.pauseBarHeight(true) + 8.0f * s : 10.0f * s;
    if (demoTagBottom > 0.0f) top = std::max(top, demoTagBottom + 6.0f * s);
    const std::vector<DiplomatInfo>& list = diplomats();
    for (const ChatLine& ln : diplomatChat.shown) {
        const float a = ln.alpha * diplomatChat.fade;
        if (a < 0.01f) continue;
        const float k = 1.0f - 0.6f * ln.dim;   // the older line is darkened
        const float y = top + ln.slot * (rowH + gap);
        chatBottom = std::max(chatBottom, y + rowH);
        const RGBA gold{ 1.0f * k, 0.78f * k, 0.30f * k, a }, white{ k, k, k, a }, shade{ 0.0f, 0.0f, 0.0f, 0.85f * a };
        auto say = [&](const std::string& t, float x, float ty, RGBA tint) {
            renderer.drawListText(t, x + 1.0f, ty + 1.0f, shade);
            renderer.drawListText(t, x, ty, tint);
        };
        renderer.drawRect(Rect{ x0, y, w, rowH }, RGBA{ 0.04f, 0.02f, 0.08f, 0.90f * a });   // 90% opaque: labels in the world behind it hardly show through
        const float inset = 5.0f * s;
        const Rect picRect = ln.right ? Rect{ x0 + w - pic - inset, y + inset, pic, pic } : Rect{ x0 + inset, y + inset, pic, pic };
        renderer.drawRect(Rect{ picRect.x - 2.0f * s, picRect.y - 2.0f * s, picRect.w + 4.0f * s, picRect.h + 4.0f * s },
                          RGBA{ 0.55f * k, 0.35f * k, 0.70f * k, 0.9f * a });
        renderer.drawDiplomatPicture(ln.diplomat, picRect, diplomatTint(ln.faction, k, a));
        const float textW = w - pic - 3.0f * inset - 8.0f * s;
        const float tx = ln.right ? x0 + inset + 4.0f * s : picRect.x + pic + inset + 4.0f * s;
        const std::string name = ln.diplomat >= 0 && (size_t)ln.diplomat < list.size() ? lang(list[(size_t)ln.diplomat].nameKey) : std::string();
        float ty = y + 7.0f * s;
        say(renderer.fitListText(ln.replay ? name + " " + lang("UILABEL_DIPLOMAT_REPLAY") : name, textW), tx, ty, gold);
        ty += textH;
        // The marks taken out (diplomats.h): which bytes are a name, shown in a color of their own
        std::string plain;
        std::vector<char> named;
        {
            bool on = false;
            for (char c : ln.text) {
                if (c == CHAT_MARK_ON || c == CHAT_MARK_OFF) {
                    on = c == CHAT_MARK_ON;
                    continue;
                }
                plain += c;
                named.push_back(on ? 1 : 0);
            }
        }
        // Typed out: the share of the letters (not bytes, so Chinese types at the pace of English) the time since it came up allows
        size_t letters = 0;
        for (char c : plain) letters += ((unsigned char)c & 0xC0) != 0x80 ? 1 : 0;
        const Uint64 since = diplomatChat.clock >= ln.shownAt ? diplomatChat.clock - ln.shownAt : 0;
        const size_t typedLetters = ln.exiting || since >= CHAT_TYPE_MS ? letters : (size_t)((double)letters * (double)since / (double)CHAT_TYPE_MS);
        size_t typedBytes = plain.size();
        for (size_t i = 0, n = 0; i < plain.size(); ++i) {
            if (((unsigned char)plain[i] & 0xC0) == 0x80) continue;
            if (n++ == typedLetters) {
                typedBytes = i;
                break;
            }
        }
        const RGBA nameTint{ 0.55f * k, 0.9f * k, 1.0f * k, a };
        size_t cursor = 0;   // where in plain the next wrapped row starts (rows are pieces of it in order; the spaces between are dropped)
        for (const std::string& t : renderer.wrapListText(plain, textW)) {
            if (ty + textH > y + rowH) break;
            size_t at = plain.find(t, cursor);
            if (at == std::string::npos) at = cursor;
            cursor = at + t.size();
            if (at >= typedBytes) break;
            const size_t shownEnd = std::min(at + t.size(), typedBytes);
            // In runs of plain words and names
            float x = tx;
            for (size_t i = at; i < shownEnd;) {
                const char kind = i < named.size() ? named[i] : 0;
                size_t j = i;
                while (j < shownEnd && (j < named.size() ? named[j] : 0) == kind) ++j;
                const std::string run = plain.substr(i, j - i);
                say(run, x, ty, kind ? nameTint : white);
                x += renderer.listTextWidth(run);
                i = j;
            }
            ty += textH;
        }
    }
}

// ---- The Debug Room's Dialogue scene ----
namespace {
struct DialogueLine {
    App::DiplomatMemory m;
    std::string callKey, responseKey;
};
// Every line of a set-up (0 events between NPC factions, 1 with you, 2 Story Mode, 3 the events as replays), both versions of each event
std::vector<DialogueLine> dialogueLines(World& world, int variant) {
    std::vector<DialogueLine> out;
    std::vector<int> npcs;
    for (const auto& [faction, diplomat] : world.resource<Diplomats>().byFaction) {
        if (faction != FACTION_PLAYER) npcs.push_back(faction);
    }
    if (npcs.empty()) return out;
    auto add = [&](DiplomatEvent event, int caller, int responder, const std::string& callKey, const std::string& responseKey) {
        DialogueLine d;
        d.m.event = event;
        d.m.caller = caller;
        d.m.responder = responder;
        d.m.callerDiplomat = diplomatOf(world, caller);
        d.m.responderDiplomat = diplomatOf(world, responder);
        if (d.m.callerDiplomat < 0 || d.m.responderDiplomat < 0) return;
        d.m.call = diplomatLine(callKey, factionName(responder));
        d.m.response = diplomatLine(responseKey, factionName(caller));
        d.callKey = callKey;
        d.responseKey = responseKey;
        out.push_back(std::move(d));
    };
    if (variant == 2) {
        for (const StoryMission& mission : storyMissions()) {
            for (const StoryLine& l : mission.lines) add(DiplomatEvent::Idle, l.caller, l.responder, l.callKey, l.responseKey);
        }
        return out;
    }
    static const DiplomatEvent EVENTS[] = { DiplomatEvent::Raid, DiplomatEvent::Hostile, DiplomatEvent::Allied, DiplomatEvent::Trade,
                                            DiplomatEvent::Rescue, DiplomatEvent::Attack, DiplomatEvent::Kill, DiplomatEvent::Trespass,
                                            DiplomatEvent::Damage, DiplomatEvent::Caged };
    int i = 0;
    for (const DiplomatEvent event : EVENTS) {
        const std::string base = diplomatEventKey(event);
        for (const char* v : { "", "_2" }) {
            int caller = npcs[(size_t)i % npcs.size()], responder = npcs[(size_t)(i + 1) % npcs.size()];
            if (variant == 1) {
                // You call in the first version and are answered; in the second an NPC faction calls you
                caller = *v ? npcs[(size_t)i % npcs.size()] : FACTION_PLAYER;
                responder = *v ? FACTION_PLAYER : npcs[(size_t)i % npcs.size()];
            }
            add(event, caller, responder, base + "_CALL" + v, base + "_RESPONSE" + v);
            ++i;
        }
    }
    return out;
}
}

void App::chatCard(float& textW, int& rows) {
    const float s = uiScaleFor((float)winH), textH = renderer.listTextHeight("Ag");
    const float pic = 64.0f * s, inset = 5.0f * s;
    float w = 0.0f, rowH = 0.0f;
    chatCardSize(winW, s, textH, w, rowH);
    textW = w - pic - 3.0f * inset - 8.0f * s;
    // The name, then as many rows as fit under it (drawDiplomatChat stops at the card's foot)
    rows = textH > 0.0f ? std::max(0, (int)std::floor((rowH - 7.0f * s - textH) / textH + 0.001f)) : 0;
}

void App::playDialogueSetUp() {
    diplomatChat = DiplomatChat{};
    for (const DialogueLine& d : dialogueLines(world, debugRoom.variant)) queueDiplomatChat(d.m, debugRoom.variant == 3);
}

std::string App::dialogueCheck(int& lines, int& cut, int& missing) {
    float textW = 0.0f;
    int rows = 0;
    chatCard(textW, rows);
    lines = cut = missing = 0;
    std::string problems;
    for (const DialogueLine& d : dialogueLines(world, debugRoom.variant)) {
        for (int k = 0; k < 2; ++k) {
            const std::string& key = k == 0 ? d.callKey : d.responseKey;
            const std::string plain = diplomatPlain(k == 0 ? d.m.call : d.m.response);
            ++lines;
            // A key with no text shows its own name (language.h)
            if (plain.find(key) != std::string::npos) {
                ++missing;
                problems += "\n  missing " + key;
                continue;
            }
            const int need = (int)renderer.wrapListText(plain, textW).size();
            if (need > rows) {
                ++cut;
                problems += "\n  cut off " + key + " (" + std::to_string(need) + " rows, " + std::to_string(rows) + " shown): " + plain;
            }
        }
    }
    char head[200];
    std::snprintf(head, sizeof head, "dialogue %d: %d lines, %d cut off, %d missing; card %.0f px wide, %d rows; banner %d queued, %d shown",
                  debugRoom.variant, lines, cut, missing, textW, rows, (int)diplomatChat.queue.size(), (int)diplomatChat.shown.size());
    return head + problems;
}