// The console (~): a command line in the game for building test scenes on the fly (docs/debug-room.md). It runs the control channel's
// commands (app_control.cpp: room, put, give, say, label, custom, look, hour, units, report ...), with "here" standing for the ground under
// the pointer. Open in the Debug Room, and in a game only with Debug logging on (Settings > Graphics), so a player never opens it by chance.
#include "app.h"
#include "party.h"
#include "menus.h"
#include <algorithm>
#include <cstdio>
#include <sstream>

namespace {
constexpr size_t CONSOLE_KEEP = 200;      // lines of output kept
constexpr int CONSOLE_ROWS = 12;          // shown at a time
constexpr size_t CONSOLE_CHARS = 300;     // the most a command may be
constexpr size_t CONSOLE_HISTORY = 50;    // commands remembered for Up and Down

const char* const CONSOLE_HELP =
    "put unit <mine|npc|faction id> <x z|here> [count]\n"
    "put prop <key> <x z|here> [mine|npc|none]      (keys in data/props.txt: Bed, Wheelbarrow, Boulder ...)\n"
    "put mob <key> <x z|here>    put item <number|tag> <count> <x z|here>    put plan <name> <x z|here>\n"
    "give <#id|name> <item> [count]    label <#id|name> [red] <text>    say <event> [caller] [responder]\n"
    "room custom [playground|blank]   reset   start   pause   speed <n>   hour <h>   lookat <x z|here>   look <#id|name>\n"
    "units   report   near <x z|here> [r]   custom lines|clear|save <name>|load <name>\n"
    "Not here (use the control channel): run, test, shot, quit";
}

bool App::consoleAllowed() const { return screen == Screen::Playing && (debugRoom.active || settings.debugLogging); }

void App::openConsole(bool open) {
    if (console.open == open) return;
    console.open = open;
    console.historyAt = -1;
    if (open) SDL_StartTextInput(window);
    else SDL_StopTextInput(window);
    console.swallowText = open;   // the ~ that opened it also comes as typed text
}

bool App::consoleKey() {
    const SDL_Keycode key = e.key.key;
    if (!console.open) {
        if (key != SDLK_GRAVE || e.key.repeat || !consoleAllowed() || SDL_TextInputActive(window)) return false;
        openConsole(true);
        return true;
    }
    if (!consoleAllowed()) {
        openConsole(false);
        return false;
    }
    if (key == SDLK_GRAVE || key == SDLK_ESCAPE) {
        if (!e.key.repeat) openConsole(false);
    } else if (key == SDLK_BACKSPACE) {
        popUtf8Char(console.text);
    } else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
        const std::string line = console.text;
        console.text.clear();
        console.historyAt = -1;
        if (!line.empty()) runConsole(line);
    } else if (key == SDLK_UP || key == SDLK_DOWN) {
        if (!console.history.empty()) {
            if (key == SDLK_UP) console.historyAt = console.historyAt < 0 ? (int)console.history.size() - 1 : std::max(0, console.historyAt - 1);
            else console.historyAt = console.historyAt < 0 ? -1 : console.historyAt + 1;
            if (console.historyAt >= (int)console.history.size()) console.historyAt = -1;
            console.text = console.historyAt < 0 ? std::string() : console.history[(size_t)console.historyAt];
        }
    } else if (key == SDLK_PAGEUP || key == SDLK_PAGEDOWN) {
        console.scroll = std::max(0, console.scroll + (key == SDLK_PAGEUP ? CONSOLE_ROWS / 2 : -CONSOLE_ROWS / 2));
    }
    return true;   // every other key is the console's while it is open: nothing in the game is pressed
}

bool App::consoleText(const char* text) {
    if (!console.open) return false;
    for (const char* c = text; *c; ++c) {
        if (*c == '`' || *c == '~') {
            console.swallowText = false;
            continue;
        }
        if (console.text.size() < CONSOLE_CHARS) console.text += *c;
    }
    console.swallowText = false;
    return true;
}

void App::runConsole(std::string line) {
    console.history.push_back(line);
    while (console.history.size() > CONSOLE_HISTORY) console.history.erase(console.history.begin());
    auto say = [&](const std::string& text) {
        std::istringstream in(text);
        std::string l;
        while (std::getline(in, l)) console.lines.push_back(l);
        while (console.lines.size() > CONSOLE_KEEP) console.lines.pop_front();
        console.scroll = 0;
    };
    say("> " + line);
    // "here": the ground under the pointer, as two numbers
    for (size_t at = line.find("here"); at != std::string::npos; at = line.find("here", at + 1)) {
        const bool alone = (at == 0 || line[at - 1] == ' ') && (at + 4 == line.size() || line[at + 4] == ' ');
        if (!alone) continue;
        int storey = 0;
        const auto hit = pickFloor(mouseX, mouseY, storey);   // the pointer as the game takes it (the control channel's hover too)
        if (!hit) {
            say("the pointer is not over the ground");
            return;
        }
        char where[48];
        std::snprintf(where, sizeof where, "%.1f %.1f", hit->first, hit->second);
        line.replace(at, 4, where);
    }
    std::istringstream words(line);
    std::string verb;
    words >> verb;
    if (verb == "help" || verb == "?") {
        say(CONSOLE_HELP);
        return;
    }
    if (verb == "clear") {
        console.lines.clear();
        return;
    }
    // What waits for the game or ends it answers on the control channel only
    if (verb == "run" || verb == "test" || verb == "shot" || verb == "quit" || verb == "replay") {
        say("'" + verb + "' runs on the control channel only (help lists what runs here)");
        return;
    }
    say(controlCommand(line));
}

void App::drawConsole() {
    if (!console.open) return;
    if (!consoleAllowed()) {
        openConsole(false);
        return;
    }
    const float s = uiScaleFor((float)winH), th = renderer.listTextHeight("Ag"), pad = 8.0f * s;
    const float w = (float)winW - 2.0f * pad, h = th * (float)(CONSOLE_ROWS + 2) + 3.0f * pad;
    const Rect box{ pad, pad, w, h };
    renderer.drawRect(box, RGBA{ 0.02f, 0.02f, 0.04f, 0.88f });
    renderer.drawRect(Rect{ box.x, box.y + box.h - 2.0f * s, box.w, 2.0f * s }, RGBA{ 1.0f, 0.72f, 0.3f, 0.9f });
    float y = box.y + pad;
    renderer.drawListText(renderer.fitListText(lang("UILABEL_CONSOLE_HINT"), w - 2.0f * pad), box.x + pad, y, RGBA{ 1.0f, 0.78f, 0.3f, 1.0f });
    y += th + 0.5f * pad;
    // The newest lines at the foot (Page Up and Page Down look further back)
    const int total = (int)console.lines.size();
    console.scroll = std::clamp(console.scroll, 0, std::max(0, total - CONSOLE_ROWS));
    const int last = total - console.scroll, first = std::max(0, last - CONSOLE_ROWS);
    for (int i = first; i < last; ++i) {
        const std::string& l = console.lines[(size_t)i];
        const bool mine = l.rfind("> ", 0) == 0;
        renderer.drawListText(renderer.fitListText(l, w - 2.0f * pad), box.x + pad, y,
                              mine ? RGBA{ 0.55f, 0.9f, 1.0f, 1.0f } : RGBA{ 0.9f, 0.9f, 0.9f, 1.0f });
        y += th;
    }
    // The line being typed, with a blinking caret
    const float iy = box.y + box.h - th - pad;
    const bool caret = (SDL_GetTicks() / 500) % 2 == 0;
    renderer.drawListText(renderer.fitListText("] " + console.text + (caret ? "_" : " "), w - 2.0f * pad), box.x + pad, iy,
                          RGBA{ 1.0f, 1.0f, 1.0f, 1.0f });
}
