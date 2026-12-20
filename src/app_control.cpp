#include "alarm.h"
#include "base_design.h"
#include "building_designs.h"
#include "calendar.h"
#include "claims.h"
#include "felling.h"
#include "gates.h"
#include "recipes.h"
#include "items.h"
#include "npc_builders.h"
#include "play_state.h"
#include "raid_mode.h"
#include "squads.h"
#include "app.h"
#include "debug_log.h"
#include "dungeon.h"
#include "airship.h"
#include "combat.h"
#include "factions.h"
#include "hostility.h"
#include "story.h"
#include "systems_internal.h"
#include "build.h"
#include "building.h"
#include "encumbrance.h"
#include "equip.h"
#include "game_tables.h"
#include "prop_index.h"
#include "wheelbarrow.h"
#include "research.h"
#include "land_work.h"
#include "npc_steward.h"
#include "world_gen.h"
#include <SDL3_image/SDL_image.h>
#include <iomanip>
#include <algorithm>
#include <map>
#include <set>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

// The control channel: a way for a script (or Claude) to drive the running game without clicking or reading pictures.
// Started by setting KOBOLD_CONTROL before launching: "1" uses the folder control/ beside the game, anything else is
// taken as the folder. The game empties control/out.txt and writes "ready" there. After that, every line appended to
// control/in.txt is one command; the game runs it and appends to out.txt a line "> <command>", the answer, and a line
// with a single "." when the answer is complete. Commands sent while one is still waiting (run, shot) wait their turn.
//
//   room <scene> [set-up]   open a Debug Room scene (objects, light, characters, buildings, combat, siege, tests, dialogue, custom) and set-up
//   test [list | <name> | <area> | all]   run Tests-scene cases (app_debug_tests.cpp), answered when they have run
//   sanity                  NPC units that went on with something else under threat, in the live scene
//   siege [health x|damage x|boss k|round n]  the Siege's table, or its boss power, boss kind, or round (Reset rebuilds)
//   events [n]              the Siege's last n events
//   speed auto              the Siege's own speed (fast at night or while most are asleep or still); speed <n> sets it by hand
//   tour altars|units|both  the Siege camera's tour (60 s each); moving the camera by hand stops it
//                           (combat: squads, beasts, three, bows, war)
//   start | pause | reset   a live scene's Start, Pause and Reset
//   speed <n>               run a live scene n times faster than real time (1 to 16)
//   run <seconds>           start a live scene and answer, with the report, once it has run that many game seconds
//                           more or the fight is decided, whichever comes first (it is paused then)
//   report                  the live scene's report (each side standing, downed, dead, idle near a foe)
//   scores [n]              each faction's KOs, losses, damage and idle time, worst first, then the n worst units
//   replay <seconds>        the same fight again from the start (exactly: the same seed and steps), paused there
//   look <#id|name>         the camera on that unit
//   history [s]             each side's standing/active units every s game seconds (the panel's charts)
//   idle [n]                the idle recorder: why fighters stood over a second; n longest cases; all in idle.txt
//   assist on | off         off leaves the NPC factions to the game's own AI (no sending idle ones at a foe)
//   units                   every unit and beast: side, health, place, whom it fights and how far, its orders
//   hour <h>                the hour of the day, 0 to 24
//   view <n>                the camera on the scene's view n (1 is the first)
//   menus on | off          show or hide the menus, panels and names
//   shot <name>             save a screenshot as screenshots/<name>.png and answer with where it went
//   key <name>              press and let go a key in the game window, by its SDL name (M opens the world map)
//   quit                    close the game
// Documented in docs/debug-room.md.

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>

std::string consoleHelp(const std::string& topic);   // app_console_cmds.cpp
bool isWorldVerb(const std::string& verb);
#pragma comment(lib, "dbghelp.lib")
namespace {
// Under the control channel, a crash leaves control/crash.dmp (a minidump for the debugger) and a "crashed" line in
// out.txt, so an unattended run can tell a crash from a close
std::string crashDir;
LONG WINAPI controlCrashed(EXCEPTION_POINTERS* info) {
    const std::string dump = crashDir + "/crash.dmp";
    HANDLE file = CreateFileA(dump.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mi{ GetCurrentThreadId(), info, FALSE };
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, MiniDumpWithIndirectlyReferencedMemory, &mi, nullptr, nullptr);
        CloseHandle(file);
    }
    char line[160];
    std::snprintf(line, sizeof line, "crashed: exception 0x%08lX at %p (control/crash.dmp)\n", info->ExceptionRecord->ExceptionCode,
                  info->ExceptionRecord->ExceptionAddress);
    std::ofstream(crashDir + "/out.txt", std::ios::app) << line;
    return EXCEPTION_CONTINUE_SEARCH;
}
}
#endif

int debugSceneNamed(const char* name);                           // app_debug_room.cpp
int debugSetUpNamed(int scene, const std::string& name);         // app_debug_room.cpp

void App::controlStart() {
    const char* asked = std::getenv("KOBOLD_CONTROL");
    if (!asked || !*asked) return;
    control.on = true;
    control.dir = std::string(asked) == "1" ? std::string("control") : std::string(asked);
    std::error_code ec;
    std::filesystem::create_directories(control.dir, ec);
    // Commands already in in.txt are from before: only what is appended from now on is run
    control.readTo = std::filesystem::exists(control.dir + "/in.txt", ec) ? (unsigned long long)std::filesystem::file_size(control.dir + "/in.txt", ec) : 0;
    std::ofstream(control.dir + "/out.txt", std::ios::trunc) << "ready\n.\n";
#ifdef _WIN32
    crashDir = control.dir;
    SetUnhandledExceptionFilter(controlCrashed);
#endif
}

void App::controlReply(const std::string& command, const std::string& answer) {
    std::ofstream out(control.dir + "/out.txt", std::ios::app);
    out << "> " << command << "\n" << answer << "\n.\n";
}

void App::controlFrame() {
    if (!control.on) return;
    // What was added to in.txt since the last look
    std::error_code ec;
    const std::string inPath = control.dir + "/in.txt";
    const auto size = std::filesystem::exists(inPath, ec) ? (unsigned long long)std::filesystem::file_size(inPath, ec) : 0ull;
    if (size < control.readTo) control.readTo = 0;   // the file was emptied: read it from the top
    if (size > control.readTo) {
        std::ifstream in(inPath, std::ios::binary);
        in.seekg((std::streamoff)control.readTo);
        std::string fresh((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        control.readTo += fresh.size();
        control.partial += fresh;
    }
    // A picture taken while a test runs: answered once it is written
    if (!control.shotWaiting.empty() && !screenshotPending && ++control.shotFrames >= 2) {
        controlReply(control.shotWaiting, "screenshots/" + capture.name + ".png");
        capture.name.clear();   // F12 names its own again
        control.shotWaiting.clear();
    }
    // While a test runs, `progress` (how far it is, how long it has to go) and `shot` (a picture of the screen as it is) are answered out
    // of turn; every other command waits for the test's answer
    if (tests.running && control.waiting.rfind("test", 0) == 0) {
        size_t from = 0;
        for (size_t end = control.partial.find('\n'); end != std::string::npos; end = control.partial.find('\n', from)) {
            std::string line = control.partial.substr(from, end - from);
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            const bool shot = (line == "shot" || line.rfind("shot ", 0) == 0) && control.shotWaiting.empty() && !screenshotPending;
            if (line != "progress" && !shot) {
                from = end + 1;
                continue;
            }
            control.partial.erase(from, end + 1 - from);
            if (!shot) {
                controlReply(line, testProgress());
                continue;
            }
            capture.name = line.size() > 5 ? line.substr(5) : std::string("control");
            screenshotPending = true;
            control.shotWaiting = line;
            control.shotFrames = 0;
        }
    }
    // A command that answers later: a run until it pauses, a screenshot once it is written
    if (!control.waiting.empty()) {
        if (control.waiting.rfind("run", 0) == 0 || control.waiting.rfind("replay", 0) == 0) {
            if (debugRoom.active && debugRoom.running) return;
            debugRoom.runUntil = -1.0;
            controlReply(control.waiting, debugRoomReport());
        } else if (control.waiting.rfind("test", 0) == 0) {
            if (tests.running) return;
            controlReply(control.waiting, testSummary());
        } else if (control.waiting.rfind("overflow", 0) == 0) {
            if (textCheck.running) return;
            controlReply(control.waiting, textCheckReport());
        } else if (control.waiting.rfind("shot", 0) == 0) {
            if (screenshotPending || ++control.waitFrames < 2) return;
            controlReply(control.waiting, "screenshots/" + capture.name + ".png");
            capture.name.clear();   // F12 names its own again
        }
        control.waiting.clear();
    }
    // One whole line at a time; a command that waits holds the rest back until it has answered
    while (control.waiting.empty()) {
        const size_t end = control.partial.find('\n');
        if (end == std::string::npos) break;
        std::string line = control.partial.substr(0, end);
        control.partial.erase(0, end + 1);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty()) continue;
        const std::string answer = controlCommand(line);
        if (control.waiting.empty()) controlReply(line, answer);
    }
}

std::string App::controlCommand(const std::string& line) {
    std::istringstream words(line);
    std::string verb;
    words >> verb;
    auto needRoom = [&]() { return debugRoom.active && screen == Screen::Playing; };
    if (verb == "gensheet") {
        // gensheet <name> [seed] [size]: the previews of the styles made by math (Dungeon Cavern on), 4 to a row at 256 pixels each, as
        // screenshots/<name>.png, to look at all of them at once
        std::string name = "gensheet";
        uint32_t seed = 7;
        int size = 1024;
        words >> name >> seed >> size;
        const int first = (int)MapStyle::DungeonCavern, count = (int)MapStyle::Count - first, px = 256, cols = 4, rows = (count + cols - 1) / cols;
        std::vector<uint8_t> rgb((size_t)cols * px * rows * px * 3, 0);
        for (int k = 0; k < count; ++k) {
            WorldGenSettings s;
            s.seed = seed;
            s.size = size;
            s.style = first + k;
            s.themePreset = mapStyleInfo(s.style).themePreset;
            s.theme = themePresets()[s.themePreset].theme;
            const std::vector<uint8_t> pic = WorldGenerator(s).preview(px);
            const int ox = (k % cols) * px, oy = (k / cols) * px;
            for (int j = 0; j < px; ++j) {
                for (int i = 0; i < px; ++i) {
                    const size_t from = ((size_t)j * px + i) * 4, to = (((size_t)(oy + j) * cols * px) + ox + i) * 3;
                    rgb[to] = pic[from];
                    rgb[to + 1] = pic[from + 1];
                    rgb[to + 2] = pic[from + 2];
                }
            }
        }
        std::filesystem::create_directories("screenshots");
        const std::string path = "screenshots/" + name + ".png";
        SDL_Surface* sheet = SDL_CreateSurfaceFrom(cols * px, rows * px, SDL_PIXELFORMAT_RGB24, rgb.data(), cols * px * 3);
        const bool ok = sheet && IMG_SavePNG(sheet, path.c_str());
        if (sheet) SDL_DestroySurface(sheet);
        return ok ? path : "the sheet could not be saved";
    }
    if (verb == "worldgen") {
        // worldgen [style] [paint]: World Generation opened on that style (its file name: dungeon, delta, ...), on the Paint tab if
        // asked; says where the preview and the brushes are, to click them
        std::string styleName, tab;
        words >> styleName >> tab;
        openWorldGen();
        for (int st = 0; st < (int)MapStyle::Count; ++st) {
            if (styleName != mapStyleInfo(st).fileName) continue;
            worldGenUi.settings.style = st;
            worldGenUi.settings.themePreset = mapStyleInfo(st).themePreset;
            worldGenUi.settings.theme = themePresets()[worldGenUi.settings.themePreset].theme;
        }
        worldGenUi.paintTab = tab == "paint";
        worldGenUi.themeTab = false;
        worldGenChanged();
        const WorldGenLayout L = layoutWorldGen(winW, winH, (int)worldGenUi.maps.size(), worldGenUi.mapScroll);
        std::ostringstream out;
        out << "worldgen " << mapStyleInfo(worldGenUi.settings.style).fileName << " preview " << (int)L.preview.x << " " << (int)L.preview.y << " "
            << (int)L.preview.w << " brushes";
        for (const Rect& r : L.brushes) out << " " << (int)(r.x + r.w / 2) << "," << (int)(r.y + r.h / 2);
        out << " generate " << (int)(L.generate.x + L.generate.w / 2) << "," << (int)(L.generate.y + L.generate.h / 2);
        return out.str();
    }
    if (verb == "genmake") {
        // genmake <name>: World Generation's map as it stands (open it with worldgen first) written as MAP/<name>.map
        std::string name;
        words >> name;
        if (safeFileName(name).empty()) return "genmake needs a name";
        worldGenUi.name = safeFileName(name);
        worldGenUi.nameEdited = true;
        return generateWorld(true) ? "made " + mapFilePath(worldGenUi.name) : "genmake failed";
    }
    if (verb == "walkto") {
        // walkto <x> <z>: every selected unit (or your first unit) sent to walk there, as a right-click on the ground would
        float x = 0.0f, z = 0.0f;
        words >> x >> z;
        std::vector<ObjectId> who;
        for (ObjectId e : world.view<Selected, Entity>()) who.push_back(e);
        if (who.empty()) {
            for (ObjectId e : world.view<Commandable, Entity>()) {
                if (factionOf(world, e) == FACTION_PLAYER) {
                    who.push_back(e);
                    break;
                }
            }
        }
        if (who.empty()) return "no unit to send";
        issueMoveOrder(world, terrain, who, Vec2{ x, z });
        const Transform* at = world.get<Transform>(who[0]);
        return "walkto: unit " + std::to_string((unsigned)who[0]) + " at " + std::to_string((int)at->x) + "," + std::to_string((int)at->z);
    }
    if (verb == "where") {
        // where: your first unit's tile, and what the ground is there
        for (ObjectId e : world.view<Commandable, Entity, Transform>()) {
            if (factionOf(world, e) != FACTION_PLAYER) continue;
            const Transform* at = world.get<Transform>(e);
            return "where: unit " + std::to_string((unsigned)e) + " at " + std::to_string((int)at->x) + "," + std::to_string((int)at->z) +
                   " storey " + std::to_string(storeyOf(world, e)) + (world.has<Climbing>(e) ? " climbing" : "") + " walkable " + (terrain.walkable((int)at->x, (int)at->z) ? "yes" : "no");
        }
        return "no unit";
    }
    if (verb == "genpaint") {
        // genpaint: what is painted on World Generation's map, as the map file would say it
        return worldGenUi.settings.paint.empty() ? std::string("no paint") : "paint " + paintText(worldGenUi.settings.paint).substr(0, 300);
    }    if (verb == "genhash") {
        // genhash [style|all] [seed] [size]: a hash of the generator's heights over a 256 x 256 grid (and a few thousand single
        // tiles) for each style asked, so a change to the generator can be checked to leave old recipes' ground the same
        std::string which = "all";
        uint32_t seed = 0;
        int size = 1024;
        words >> which >> seed >> size;
        std::ostringstream out;
        for (int st = 0; st < (int)MapStyle::Count; ++st) {
            if (which != "all" && which != mapStyleInfo(st).fileName) continue;
            for (uint32_t sd : seed ? std::vector<uint32_t>{ seed } : std::vector<uint32_t>{ 1, 7, 12345 }) {
                WorldGenSettings s;
                s.seed = sd;
                s.size = size;
                s.style = st;
                const WorldGenerator g(s);
                uint64_t h = 1469598103934665603ull;
                for (int j = 0; j < 256; ++j) {
                    for (int i = 0; i < 256; ++i) {
                        h = (h ^ (uint64_t)(uint32_t)g.heightAt(i * size / 256, j * size / 256)) * 1099511628211ull;
                    }
                }
                for (int k = 0; k < 4096; ++k) h = (h ^ (uint64_t)(uint32_t)g.heightAt(300 + k % 64, 500 + k / 64)) * 1099511628211ull;
                out << mapStyleInfo(st).fileName << " " << sd << " " << std::hex << h << std::dec << "\n";
            }
        }
        return out.str();
    }    if (verb == "room") {
        std::string sceneKey, setUpKey;
        words >> sceneKey >> setUpKey;
        const int scene = debugSceneNamed(sceneKey.c_str());
        if (scene < 0) return "no scene called '" + sceneKey + "' (objects, light, characters, buildings, combat, siege, tests, dialogue, custom)";
        const int setUp = setUpKey.empty() ? 0 : debugSetUpNamed(scene, setUpKey);
        if (setUp < 0) return "no set-up called '" + setUpKey + "' (combat: squads, beasts, three, bows, war; siege: mixed, walls, balanced, base; dialogue: events, you, story, replay; custom: playground, blank)";
        const bool keepMenus = debugRoom.hideMenus;
        if (needRoom()) buildDebugScene(scene, setUp);
        else openDebugRoom(scene, setUp);
        debugRoom.hideMenus = keepMenus;
        return debugRoomReport();
    }
    // Stats only for the raid tests (no world drawn): set before or during a test, in any scene
    if (verb == "stats") {
        std::string word;
        words >> word;
        tests.statsOnly = word != "off";
        return std::string("stats only ") + (tests.statsOnly ? "on" : "off");
    }
    if (verb == "test") {
        // test list; test <name>, test <area> (felling, perimeter, roles, alarm, sanity) or test all: answered once they have run.
        // test <name> <seconds>: each case stops (failed) once it has run that many real seconds
        std::string which;
        int seconds = 0;
        words >> which >> seconds;
        const std::string answer = testCommand(which, std::max(0, seconds));
        if (answer.empty()) control.waiting = line;
        return answer;
    }
    if (verb == "quit") {
        running = false;
        return "closing";
    }
    if (verb == "story") {
        // story <n> [demo|play] [speed]: starts Story Mode mission n (the DEMO-NPC plays it with "demo"), at speed times real time
        int n = 0, speed = 1;
        std::string how;
        words >> n >> how >> speed;
        if (!storyMission(n)) return "no story mission " + std::to_string(n);
        storySpeed = std::clamp(speed, 1, 16);
        debugRoom = DebugRoom{};
        if (!startStoryMission(n, how == "demo")) return "mission " + std::to_string(n) + " did not start";
        return storyReport();
    }
    if (verb == "storyreport") return storyReport();
    if (verb == "stuck") {
        // stuck: each time the dungeon demo was stuck, jittering or going back and forth this run (also [dungeon] lines in the log)
        if (dungeonUi.stuckCases.empty()) return "no stuck spells this run";
        std::string s = std::to_string(dungeonUi.stuckCases.size()) + " stuck spells:";
        for (const std::string& c : dungeonUi.stuckCases) s += "\n  " + c;
        return s;
    }
    if (verb == "walks") {
        // walks [all]: the Debug Room Dungeon scene's walks: how many got there, and each that failed or goes in circles (all: every one)
        std::string a;
        words >> a;
        return dungeonWalksReport(a == "all");
    }
    if (verb == "dungeoncheck") {
        // dungeoncheck [seeds] [mission]: makes every kind of dungeon from this many seeds and checks each can be won and every room
        // reached (dungeonProblems), at every size; says how many failed, the first few, and the slowest make
        int seeds = 50, mission = 1;
        std::string say;   // "say": each dungeon written to the log before it is made (a crash's last line names it)
        words >> seeds >> mission >> say;
        seeds = std::clamp(seeds, 1, 2000);
        int bad = 0, made = 0;
        double slowest = 0.0, total = 0.0;
        std::string first;
        std::string kinds;
        for (int kind = 0; kind < DUNGEON_KINDS; ++kind) {
            long long rooms = 0, doors = 0;
            for (int s = 1; s <= seeds; ++s) {
              for (int scale = 0; scale < DUNGEON_SCALES; ++scale) {
                const uint32_t seed = (uint32_t)s * 2654435761u + 17u;
                const Uint64 t0 = SDL_GetPerformanceCounter();
                if (say == "say") debuglog::line("dungeon", "check: kind %d scale %d seed %u", kind, scale, seed);
                const DungeonPlan p = makeDungeon(mission, seed, kind, scale);
                const double ms = (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency();
                slowest = std::max(slowest, ms);
                total += ms;
                ++made;
                rooms += (long long)p.rooms.size();
                doors += (long long)p.doors.size();
                const std::vector<std::string> problems = dungeonProblems(p);
                if (problems.empty()) continue;
                ++bad;
                if (first.size() < 600) first += "\n  kind " + std::to_string(kind) + " scale " + std::to_string(scale) + " seed " + std::to_string(seed) + ": " + problems[0];
              }
            }
            kinds += "\n  " + lang(dungeonKindNameKey(kind)) + ": rooms " + std::to_string(rooms / (seeds * DUNGEON_SCALES)) + ", doors " + std::to_string(doors / (seeds * DUNGEON_SCALES));
        }
        return std::to_string(made) + " dungeons, " + std::to_string(bad) + " with problems; make " + std::to_string((int)(total / made)) +
               " ms each, slowest " + std::to_string((int)slowest) + " ms" + kinds + first;
    }
    if (verb == "dungeon") {
        // dungeon: Dungeon Mode from the title (its saved Lobby, or a new one). dungeon new: a new Lobby. dungeon portal: through the
        // Portal at once. dungeon near <what>: your character put beside the treasure, a door or a key (to test them). dungeon back: the
        // end window's Back button. dungeon report: where things stand
        std::string what, arg;
        words >> what >> arg;
        if (what.empty()) {
            startDungeonMode();
            return dungeonReport();
        }
        if (what == "new") {
            makeDungeonLobby();
            return dungeonReport();
        }
        if (what == "report") return dungeonReport();
        if (what == "demo") {
            // dungeon demo [on|off]: DEMO play, as the bar's Demo button
            dungeonUi.demo = arg.empty() ? !dungeonUi.demo : arg == "on";
            dungeonUi.demoGoal = Vec2{ -1.0f, -1.0f };
            followUnit = dungeonUi.demo ? dungeonHero() : NO_OBJECT;
            return std::string("demo ") + (dungeonUi.demo ? "on" : "off") + " | " + dungeonReport();
        }
        if (what == "portal") {
            startDungeonRun();
            return dungeonReport();
        }
        if (what == "set") {
            // dungeon set <kind> [seed] [scale]: the Portal leads to this kind of dungeon from this seed, at this size (0 small, 1
            // middling, 2 large: the default) (for tests; no five-minute wait)
            DungeonState& d = world.resource<DungeonState>();
            if (!d.on || d.inRun) return "only in the Lobby";
            uint32_t seed = 0;
            int scale = 2;
            words >> seed >> scale;
            d.scale = std::clamp(scale, 0, DUNGEON_SCALES - 1);
            d.kind = std::clamp(std::atoi(arg.c_str()), 0, DUNGEON_KINDS - 1);
            d.seed = seed == 0 ? 1u + (uint32_t)d.kind * 7919u : seed;
            return "portal: kind " + std::to_string(d.kind) + " (" + lang(dungeonKindNameKey(d.kind)) + ") seed " + std::to_string(d.seed) + " scale " + std::to_string(d.scale);
        }
        if (what == "regen") {
            // dungeon regen: the Portal window's New Dungeon button
            const bool ok = regenerateDungeon();
            const DungeonState& d = world.resource<DungeonState>();
            return std::string(ok ? "made" : "too soon") + ": kind " + std::to_string(d.kind) + " seed " + std::to_string(d.seed);
        }
        if (what == "back") {
            returnToDungeonLobby();
            return dungeonReport();
        }
        if (what == "near") {
            const ObjectId hero = dungeonHero();
            Transform* ht = hero != NO_OBJECT ? world.get<Transform>(hero) : nullptr;
            if (!ht || !dungeonUi.plan) return "not in a dungeon";
            const DungeonPlan& p = *dungeonUi.plan;
            float x = ht->x, z = ht->z;
            if (arg == "treasure") {
                x = p.treasureX + 6.0f;
                z = p.treasureZ;
            } else if (arg == "door" && !p.doors.empty()) {
                const DungeonDoor& d = p.doors.front();
                x = d.x + 0.5f + (d.alongX ? -3.0f : 0.0f);
                z = d.z + 0.5f + (d.alongX ? 0.0f : -3.0f);
            } else if (arg == "portal") {
                return "the Portal is in the Lobby";
            } else {
                return "near treasure|door";
            }
            ht->x = x;
            ht->z = z;
            ht->y = terrain.heightAt(x, z);
            for (auto& [u, place] : simTrue) if (u == hero) place = *ht;   // or the end of the frame puts it back where it was
            systems_detail::clearOrders(world, hero);
            focusCameraOnUnit(world, cam, hero);
            return "put at " + std::to_string((int)x) + " " + std::to_string((int)z) + " | " + dungeonReport();
        }
        return "dungeon [new|portal|near treasure|near door|back|report]";
    }
    if (verb == "raid") {
        // raid [town] [empty|watch|awake] [hours]: starts Raid Mode on that town (the raid test's town, watched, half a day by default);
        // hours 0 is Endless. raid mission <1-5> [demo]: that mission (demo: the game plays it). raid end: ends a raid (as its End Raid button)
        std::string townWord, who, hoursWord;
        words >> townWord >> who >> hoursWord;
        if (townWord == "end") {
            RaidModeState& rm = world.resource<RaidModeState>();
            if (!rm.on) return "no raid";
            rm.ended = true;
            return "ending the raid";
        }
        debugRoom = DebugRoom{};
        if (townWord == "mission") {
            const int n = std::atoi(who.c_str());
            if (n < 1 || n > RAID_MISSION_COUNT) return "raid mission needs 1 to " + std::to_string(RAID_MISSION_COUNT);
            RaidSetup setup = missionSetup(n - 1);
            setup.demo = hoursWord == "demo";   // raid mission <n> demo: the game plays it
            if (!startRaidMode(setup)) return "the raid did not start";
            return raidReport();
        }
        const unsigned town = townWord.empty() ? RAID_TOWN_TEST_SEED : (unsigned)std::strtoul(townWord.c_str(), nullptr, 10);
        if (town == 0) return "raid needs a town number above 0";
        RaidSetup setup;
        setup.seed = town;
        setup.defenders = who == "empty" ? RaidDefenders::Empty : who == "awake" ? RaidDefenders::Awake : RaidDefenders::Watch;
        setup.hours = hoursWord.empty() ? 12 : std::atoi(hoursWord.c_str());
        if (setup.hours <= 0) setup.kind = RaidKind::Endless, setup.hours = 0;
        std::string extra;
        while (words >> extra) setup.titans = setup.titans || extra == "titans";   // raid <town> <who> <hours> titans: Titan Invasion
        if (!startRaidMode(setup)) return "the raid did not start";
        return raidReport();
    }
    if (verb == "raidreport") return raidReport();
    // raidground [w h]: the raid town's ground round its way in, as text (. grass, # road, o rock, W the way in, H the raiders' home)
    if (verb == "raidground") {
        const RaidModeState& rm = world.resource<RaidModeState>();
        const RaidTownLayout L = raidTownLayout(rm.seed);
        int gw = 40, gh = 30;
        words >> gw >> gh;
        const int ix = (int)L.inX, iz = (int)L.inZ;
        std::string out = "way in " + std::to_string(ix) + "," + std::to_string(iz) + "; town corner " + std::to_string(L.x) + "," + std::to_string(L.z) + "\n";
        for (int z = iz - gh / 2; z < iz + gh / 2; ++z) {
            for (int x = ix - gw / 2; x < ix + gw / 2; ++x) {
                char c = ' ';
                if (x >= 0 && z >= 0 && x < RAID_TOWN_WORLD && z < RAID_TOWN_WORLD) {
                    const uint8_t g = L.ground[(size_t)z * RAID_TOWN_WORLD + x];
                    c = g == 2 ? '#' : g == 3 ? 'o' : '.';
                }
                if (x == ix && z == iz) c = 'W';
                if (x == (int)L.homeX && z == (int)L.homeZ) c = 'H';
                out += c;
            }
            out += "\n";
        }
        return out;
    }
    // raidmenu [timed|endless|custom|missions]: the Raid screen, on that tab (for pictures of it)
    if (verb == "raidmenu") {
        std::string tab;
        words >> tab;
        if (gameActive) return "leave the game first";
        openRaidMenu();
        raidUi.kind = tab == "endless" ? 1 : tab == "custom" ? 2 : tab == "missions" ? 3 : 0;
        return "raid menu, tab " + std::to_string(raidUi.kind);
    }
    // raidlayout: the Raid menu's controls' centres (window pixels), to click them with "click"; and its seed state
    if (verb == "raidlayout") {
        if (screen != Screen::RaidSelect) return "open the raid menu first (raidmenu)";
        return raidLayoutReport();
    }
    // window <w> <h>: the window made that size (out of fullscreen first), to check layouts at other sizes; the settings file is not written
    if (verb == "window") {
        int ww = 0, wh = 0;
        words >> ww >> wh;
        if (ww < 640 || wh < 360) return "window <width> <height> (at least 640 360)";
        SDL_SetWindowFullscreen(window, false);
        SDL_SetWindowSize(window, ww, wh);
        SDL_SyncWindow(window);
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(window, &pw, &ph);
        return "window " + std::to_string(pw) + "x" + std::to_string(ph);
    }
    // save <name> / load <name>: the game saved to, or loaded from, saves/<name>.sav, as the Save and Load windows do
    if (verb == "save" || verb == "load") {
        std::string name;
        words >> name;
        if (name.empty()) return verb + " needs a name";
        const std::string path = saveDir() + "/" + name + ".sav";
        if (verb == "save") return writeSave(path, name, false) ? "saved " + path : "the save failed";
        loadSave(path);
        return "loaded " + path + "\n" + storyReport();
    }
    // infopanel: where the Information Panel's tabs and buttons are (window pixels, centers), its tab, and whether the
    // Diplomats window is open, to click them with "click"
    if (verb == "infopanel") {
        const GameLogLayout L = gameLogPanel(winW, winH);
        std::string out = "tab " + std::to_string(infoTab) + (L.collapsed ? " collapsed" : "") + " diplomatsWindow " + (diplomatOpen ? "open" : "shut");
        const auto at = [&](const char* name, const Rect& r) {
            out += std::string("\n") + name + " " + std::to_string((int)(r.x + r.w * 0.5f)) + " " + std::to_string((int)(r.y + r.h * 0.5f)) +
                   (r.w > 0.0f ? "" : " (none)");
        };
        at("message", L.tabMessage);
        at("game", L.tabGame);
        at("time", L.tabTime);
        at("diplomats", L.tabDiplomats);
        at("allDiplomats", L.diplomatsBtn);
        at("speed", L.tabSpeed);
        for (int i = 0; i < GameLogLayout::SPEED_CHOICES; ++i) at(i == 0 ? "speedPause" : ("speedX" + std::to_string(GameLogLayout::SPEEDS[i])).c_str(), L.speedBtns[i]);
        at("toggle", L.toggle);
        out += "\ngame speed x" + std::to_string(play::session.speed) + (play::session.paused ? " paused" : "") + ", " + fpsText;
        out += "\ncamera " + std::to_string((int)cam.focusX) + "," + std::to_string((int)cam.focusZ) + " following " +
               (followUnit != NO_OBJECT ? std::to_string(followUnit) : std::string("none"));
        return out;
    }
    // freeplay [n]: a Freeplay game on the n-th map of the list (0 first), with a random set-up, the Outpost and its party, as the
    // menus would start it with nothing changed
    if (verb == "groundview") {
        // groundview <map file name>: that map's ground alone, as an empty level (no units, buildings or trees) at noon with the
        // menus hidden, to look at how the ground is drawn with lookat, hour and shot. Any other game or room ends it.
        std::string name;
        words >> name;
        WorldGenSettings settings;
        std::string err;
        if (!readMapFile(mapFilePath(name), settings, err)) return "groundview: " + err;
        openEmptyGround(generatedChunkSource(settings), MapChoice{ MAP_SOURCE_FILE, name, name, mapFilePath(name) });
        return "groundview on " + name + ", " + std::to_string(settings.size) + " tiles a side";
    }
    if (verb == "groundtest") {
        // groundtest: the ground test map (app_bench.cpp), empty, at noon, with the menus hidden: every pair of ground types side by
        // side in 24-tile squares from (16, 16) (row's type left, column's right: grass, forest, sand, desert, beach, snow, rock,
        // gravel, clay, arid soil), strips at x 280 to 500 where grass, sand and snow run through their kinds in order (z 16, 83,
        // 150), and grass, then beach going down into the sea, from z 250
        openGroundTest();
        return "groundtest: pairs at x,z 16..256 (24-tile squares), kind strips x 280..500 z 16..216, shore x 280..500 from z 250";
    }
    if (verb == "hour") {
        // hour <h>: the time of day, in a game or a Debug Room scene
        double h = 12.0;
        words >> h;
        const double day = std::floor(gs.clockSeconds / SECONDS_PER_DAY);
        gs.clockSeconds = day * SECONDS_PER_DAY + std::fmod(std::fmod(h, 24.0) + 24.0, 24.0) * SECONDS_PER_HOUR;
        return "hour " + std::to_string(h);
    }
    if (verb == "freeplay") {
        // freeplay <n> or freeplay <map file name>: by its place in the list or by its file name (genmake's maps)
        std::string which;
        words >> which;
        int n = std::atoi(which.c_str());
        openMapPick();
        if (mapPick.maps.empty()) return "no maps";
        for (size_t i = 0; i < mapPick.maps.size(); ++i) {
            if (!which.empty() && mapPick.maps[i].stem == which) n = (int)i;
        }
        pickMap(std::clamp(n, 0, (int)mapPick.maps.size() - 1));
        pickLevel(0);
        if (mapPreview) mapPreview->stop();
        if (layoutPlanner) layoutPlanner->stop();
        openParty(pendingMap);
        openPartyMenu();
        std::string then;
        if (words >> then && then == "party") return "party screen: DEMO play " + std::to_string(partyUi.demo);   // freeplay <map> party: stop there, for a picture
        startMapLevel(pendingMap);
        return screen == Screen::Playing ? "freeplay on " + pendingMap.name : "freeplay did not start";
    }
    // gamespeed <n>: the Information panel's Speed (1, 2 or 4)
    if (verb == "gamespeed") {
        int n = 1;
        words >> n;
        play::session.speed = std::clamp(n, 1, GameLogLayout::SPEED_MOST);
        play::session.paused = false;
        return "game speed x" + std::to_string(play::session.speed);
    }
    // land ...: the land work (land_work.h) tried through the same menu code a right-click uses, on your first unit:
    //   land setup              that unit alone selected, given a Shovel, Pickaxe, Hatchet and 10 Stone, with a Wheelbarrow, a Boulder,
    //                           an Ore, a Tree and a Spent Dragon Crystal put down round it; their ids are said
    //   land menu <id> <action> the action picked off <id>'s right-click menu (fell, digup, load, feed, unload, digroad), if offered
    //   land push <id>          the unit takes hold of the vehicle <id>
    //   land give <item> <n>    n of the item put in the unit's pack
    //   land plant <x> <z>      the unit sent to plant a Sapling there
    //   land road <x0> <z0> <x1> <z1>  Road Marks laid on those tiles, as the Build tab's drag does
    //   land skip <hours>       the game clock moved on
    //   land info [r]           the unit, and every prop within r tiles (8) with what its hover says
    if (verb == "land") {
        std::string sub;
        words >> sub;
        ObjectId u = NO_OBJECT;
        for (ObjectId e : world.view<Commandable, Transform>()) {
            if (!world.has<Mob>(e) && (u == NO_OBJECT || e < u)) u = e;
        }
        if (u == NO_OBJECT) return "land: no unit of yours";
        const Transform ut = *world.get<Transform>(u);
        auto propName = [&](ObjectId p) { return propInfo(world.get<Prop>(p)->kind).key; };
        if (sub == "setup") {
            std::string bare;
            words >> bare;   // land setup bare: no tools given (and any carried are taken), to try the work by hand
            for (ObjectId e : world.view<Selected>()) world.remove<Selected>(e);
            world.add(u, Selected{});
            if (bare == "bare") {
                if (Inventory* inv = world.get<Inventory>(u)) {
                    for (ItemStack& s : inv->slots) {
                        const ItemDef* d = s.count > 0 ? findItem(s.item) : nullptr;
                        if (d && (hasTag(*d, "shovel") || hasTag(*d, "pickaxe") || hasTag(*d, "hatchet"))) s = ItemStack{};
                    }
                }
                if (Equipment* eq = world.get<Equipment>(u)) eq->items[GearSlot::MainHand] = 0;
            }
            for (const char* name : { "Shovel", "Pickaxe", "Hatchet", "Stone" }) {
                if (bare == "bare" && std::string(name) != "Stone") continue;
                for (int id = 1; id < 400; ++id) {
                    const ItemDef* d = findItem(id);
                    if (d && d->name == name) giveOrDrop(world, u, id, std::string(name) == "Stone" ? 10 : 1);
                }
            }
            std::string out = "land setup: unit " + std::to_string(u) + " at " + std::to_string((int)ut.x) + "," + std::to_string((int)ut.z);
            const std::pair<const char*, Vec2> put[] = { { "Wheelbarrow", { 1.5f, 0.0f } }, { "Boulder", { 4.0f, 0.0f } }, { "Ore", { -4.0f, 0.0f } },
                                                         { "Tree", { 0.0f, 5.0f } }, { "SpentCrystal", { 0.0f, -5.0f } },
                                                         { "SulfurDeposit", { -4.0f, -4.0f } } };
            for (const auto& [key, off] : put) {
                PropKind k{};
                if (!propKindNamed(key, k)) continue;
                const float x = ut.x + off.x, z = ut.z + off.z;
                const ObjectId p = makeProp(world, k, Transform{ x, terrain.heightAt(x, z), z });
                out += "  " + std::string(key) + "=" + std::to_string(p);
            }
            return out;
        }
        if (sub == "menu") {
            long long id = 0;
            std::string act;
            words >> id >> act;
            const ObjectId p = (ObjectId)id;
            if (!world.has<Prop>(p)) return "land menu: no prop " + std::to_string(id);
            for (ObjectId e : world.view<Selected>()) world.remove<Selected>(e);
            world.add(u, Selected{});
            const std::map<std::string, play::MenuAction> acts = { { "fell", play::MenuAction::Fell }, { "digup", play::MenuAction::DigUp }, { "load", play::MenuAction::LoadCargo },
                                                              { "feed", play::MenuAction::FeedStone }, { "unload", play::MenuAction::Unload }, { "digroad", play::MenuAction::DigRoad }, { "use", play::MenuAction::Use } };
            const auto it = acts.find(act);
            if (it == acts.end()) return "land menu: no action " + act;
            const std::vector<play::MenuAction> offered = menuActionsFor(p);
            if (std::find(offered.begin(), offered.end(), it->second) == offered.end()) return "land menu: " + act + " is not on " + propName(p) + "'s menu";
            notice.clear();
            play::session.contextMenu = play::ContextMenu{ true, 0.0f, 0.0f, p, offered };
            pickMenuAction(it->second);
            return "land menu: " + act + " picked on " + propName(p) + (notice.empty() ? "" : " (" + notice + ")");
        }
        if (sub == "ladder") {
            // A finished 5x5 house of yours beside the unit, walls and a whole roof (an upper floor over every tile); then a Ladder
            // placed inside, as the Build tab places one, which should open the roof tile over it; then a floor laid on the next storey
            // beside the hole, and the unit sent up the ladder
            const int hx = (int)ut.x + 4, hz = (int)ut.z - 2, last = 4;
            auto ring = [&](int x, int z) { return x == hx || x == hx + last || z == hz || z == hz + last; };
            placeFoundation(world, terrain, hx, hz, hx + last, hz + last, FACTION_PLAYER);
            finishAllBlueprints(world, terrain);
            for (int z = hz; z <= hz + last; ++z) {
                for (int x = hx; x <= hx + last; ++x) {
                    if (!ring(x, z)) continue;
                    const bool door = z == hz && (x == hx + 1 || x == hx + 2 || x == hx + 3);   // three doors facing the unit: wood, stone, iron
                    const BuildMaterial mat = x == hx + 2 ? BuildMaterial::Stone : (x == hx + 3 ? BuildMaterial::Iron : BuildMaterial::Wood);
                    placePiece(world, terrain, door ? PropKind::WoodDoor : PropKind::WoodWall, x, z, FACTION_PLAYER, door ? mat : BuildMaterial::Wood, 0, 0);
                }
            }
            finishAllBlueprints(world, terrain);
            for (int z = hz; z <= hz + last; ++z) {
                for (int x = hx; x <= hx + last; ++x) placePiece(world, terrain, PropKind::UpperFloor, x, z, FACTION_PLAYER, BuildMaterial::Wood, 0);
            }
            finishAllBlueprints(world, terrain);
            const int lx = hx + 2, lz = hz + 2;
            auto floorAt = [&](int level) { return cachedBuildingMap(world).floor.count(levelKey(lx, lz, level)) > 0; };
            std::ostringstream out;
            out << "land ladder: roof over the spot " << (floorAt(1) ? "yes" : "no");
            const PieceCheck why = checkPiece(world, PropKind::Ladder, lx, lz, FACTION_PLAYER, 0);
            out << ", ladder check " << (why == PieceCheck::Ok ? "ok" : "refused " + std::to_string((int)why));
            const size_t propsBefore = world.view<Prop>().size();
            if (why == PieceCheck::Ok) placePiece(world, terrain, PropKind::Ladder, lx, lz, FACTION_PLAYER, BuildMaterial::Wood, 0, 0);
            finishAllBlueprints(world, terrain);
            out << ", roof over it now " << (floorAt(1) ? "yes" : "no") << ", props " << propsBefore << " -> " << world.view<Prop>().size();
            int ladders = 0;
            for (ObjectId p : world.view<Prop>()) ladders += propInfo(world.get<Prop>(p)->kind).ladder && !world.has<Blueprint>(p) ? 1 : 0;
            out << ", ladders " << ladders;
            // Building on up: walls on the roof's edge, a floor on top of them beside the hole
            const PieceCheck up = checkPiece(world, PropKind::WoodWall, hx, hz, FACTION_PLAYER, 1);
            const PieceCheck floor2 = checkPiece(world, PropKind::UpperFloor, lx + 1, lz, FACTION_PLAYER, 1);
            out << ", wall on the roof " << (up == PieceCheck::Ok ? "ok" : std::to_string((int)up)) << ", next floor up " << (floor2 == PieceCheck::Ok ? "ok" : std::to_string((int)floor2));
            // A second ladder on the roof, under nothing, and one with a wall over it refused
            for (ObjectId e : world.view<Selected>()) world.remove<Selected>(e);
            world.add(u, Selected{});
            // climb: the unit sent onto the roof beside the hole, the way a unit is sent to an upper floor (up the ladder)
            std::string climb;
            if (words >> climb && climb == "climb") {
                walkSoloTo(world, terrain, u, Vec2{ lx + 1.5f, lz + 0.5f }, 1);
                out << ", sent up to " << lx + 1 << "," << lz << " storey 1";
            }
            return out.str() + " | house at " + std::to_string(hx) + "," + std::to_string(hz) + " ladder at " + std::to_string(lx) + "," + std::to_string(lz);
        }
        if (sub == "unaltar" || sub == "altar") {
            // unaltar: your faction loses its Altar (as a nomadic start has none); altar: where your Altar is, if any, and how far
            // from the middle of your units
            if (sub == "unaltar") {
                int gone = 0;
                for (ObjectId p : world.view<Prop, Owner>()) {
                    if (world.get<Owner>(p)->faction == FACTION_PLAYER && world.get<Prop>(p)->kind == PropKind::Altar) {
                        world.destroy(p);
                        ++gone;
                    }
                }
                return "land unaltar: " + std::to_string(gone) + " removed";
            }
            float mx = 0.0f, mz = 0.0f;
            int n = 0;
            for (ObjectId e : world.view<Commandable, Entity, Transform>()) {
                if (factionOf(world, e) != FACTION_PLAYER) continue;
                mx += world.get<Transform>(e)->x;
                mz += world.get<Transform>(e)->z;
                ++n;
            }
            if (n > 0) {
                mx /= (float)n;
                mz /= (float)n;
            }
            std::ostringstream out;
            out << "land altar: units " << n << " round " << (int)mx << "," << (int)mz << ";";
            for (ObjectId p : world.view<Prop, Owner, Transform>()) {
                if (world.get<Owner>(p)->faction != FACTION_PLAYER || world.get<Prop>(p)->kind != PropKind::Altar) continue;
                const Transform* at = world.get<Transform>(p);
                out << " Altar at " << (int)at->x << "," << (int)at->z << (world.has<Blueprint>(p) ? " (blueprint)" : " (built)") << " "
                    << (int)std::hypot(at->x - mx, at->z - mz) << " tiles off";
            }
            int claimsOfYours = 0;
            for (const Claim& c : cachedClaims(world)) claimsOfYours += c.owner == FACTION_PLAYER && !c.camp ? 1 : 0;
            out << ", claims " << claimsOfYours;
            return out.str();
        }
        if (sub == "steward") {
            // land steward [run] [widgets N]: the hourly steward runs now (run), each NPC faction given N Widgets in a store first
            // (widgets N); then each faction's benches, orders, research, tool carriers and errands, and what the steward did
            std::string opt;
            // spend: every Ore and Sulfur deposit in each such claim is spent (to be fed); barrow: each gets a Wheelbarrow by its
            // Altar and loses the Ore and Sulfur in its claim, so it fetches one from outside
            int give = 0, giveBombs = 0, giveItem = 0, giveCount = 0;
            bool runNow = false, spend = false, barrow = false;
            while (words >> opt) {
                if (opt == "run") runNow = true;
                if (opt == "widgets") words >> give;
                if (opt == "bombs") words >> giveBombs;
                if (opt == "item") words >> giveItem >> giveCount;
                if (opt == "spend") spend = true;
                if (opt == "barrow") barrow = true;
                if (opt == "show") {
                    // Both new stockpiles, built, beside your first unit, and a unit of yours given Sulfur and Bombs to put away
                    std::string where;
                    float dx = 2.5f;
                    for (const char* key : { "SulfurStockpile", "BombStockpile" }) {
                        PropKind k{};
                        if (!propKindNamed(key, k)) continue;
                        Transform at;
                        at.x = std::floor(ut.x + dx) + 0.5f;
                        at.z = std::floor(ut.z + 2.0f) + 0.5f;
                        at.y = terrain.heightAt(at.x, at.z);
                        const ObjectId e = makeProp(world, k, at);
                        world.add(e, Owner{ FACTION_PLAYER });
                        where += std::string(" ") + key + "@" + std::to_string((int)at.x) + "," + std::to_string((int)at.z) + "#" + std::to_string(e);
                        dx += 2.5f;
                    }
                    giveOrDrop(world, u, 165, 6);
                    giveOrDrop(world, u, 166, 4);
                    return "land steward show:" + where + " unit " + std::to_string(u) + " at " + std::to_string((int)ut.x) + "," + std::to_string((int)ut.z);
                }
            }
            const std::vector<Claim>& claims = cachedClaims(world);
            PropKind barrowKind{}, oreKind{}, sulfurKind{};
            propKindNamed("Wheelbarrow", barrowKind);
            propKindNamed("Ore", oreKind);
            const bool sulfur = propKindNamed("SulfurDeposit", sulfurKind);
            for (const Claim& c : claims) {
                if ((!spend && !barrow) || c.camp || isMobFaction(c.owner) || !runsByItself(world, c.owner)) continue;
                std::vector<ObjectId> inClaim;
                propsNear(world, c.x, c.z, c.radius, inClaim);
                for (ObjectId p : inClaim) {
                    const Prop* pp = world.get<Prop>(p);
                    if (!pp || (pp->kind != oreKind && !(sulfur && pp->kind == sulfurKind))) continue;
                    if (spend) runOutNode(world, p);
                    else removeProp(world, p);
                }
                if (barrow) {
                    Transform at;
                    at.x = c.x + 3.5f;
                    at.z = c.z + 3.5f;
                    at.y = terrain.heightAt(at.x, at.z);
                    const ObjectId b = makeProp(world, barrowKind, at);
                    world.add(b, Owner{ c.owner });
                }
            }
            if (spend || barrow) cachedClaims(world);
            if (give > 0 || giveBombs > 0 || giveCount > 0) {
                for (const Claim& c : claims) {
                    if (c.camp || isMobFaction(c.owner) || !runsByItself(world, c.owner)) continue;
                    for (ObjectId s : world.view<Storage, Prop, Owner>()) {
                        const PropInfo& info = propInfo(world.get<Prop>(s)->kind);
                        if (world.get<Owner>(s)->faction != c.owner || info.advanced || info.claimsLand || world.has<Blueprint>(s)) continue;
                        addToStore(*world.get<Storage>(s), widgetItem(), give);
                        if (giveBombs > 0) addToStore(*world.get<Storage>(s), 166, giveBombs);
                        if (giveCount > 0 && giveItem > 0) addToStore(*world.get<Storage>(s), giveItem, giveCount);
                        break;
                    }
                }
            }
            if (runNow) stewardHour(world, terrain);
            std::ostringstream out;
            out << "land steward:";
            const char* benchKeys[] = { "ToolBench", "Forge", "AmmoBench", "WeaponBench", "ArmorBench", "BombMachine" };
            for (const Claim& c : claims) {
                if (c.camp || isMobFaction(c.owner) || !runsByItself(world, c.owner)) continue;
                bool war = false;
                int carrying = 0;
                for (const Claim& o : claims) war = war || (!o.camp && o.owner != c.owner && factionsHostile(world, c.owner, o.owner));
                for (ObjectId v : world.view<Entity, Inventory>()) {
                    if (!world.has<Mob>(v) && factionOf(world, v) == c.owner && countInSlots(world.get<Inventory>(v)->slots.data(), INVENTORY_SLOTS, 166) > 0) ++carrying;
                }
                out << " | f" << c.owner << (war ? "(war, " + std::to_string(carrying) + " bombers)" : std::string()) << ":";
                for (const char* key : benchKeys) {
                    PropKind k{};
                    if (!propKindNamed(key, k)) continue;
                    int done = 0, wait = 0;
                    std::string order;
                    for (ObjectId p : world.view<Prop, Transform>()) {
                        if (world.get<Prop>(p)->kind != k || !systems_detail::propOfFaction(world, claims, p, c.owner)) continue;
                        if (world.has<Blueprint>(p)) { ++wait; continue; }
                        ++done;
                        if (const CraftOrder* o = world.get<CraftOrder>(p); o && o->recipe >= 0) order = recipes()[(size_t)o->recipe].key + "/" + std::to_string(o->keep);
                    }
                    if (done || wait) out << " " << key << "=" << done << (wait ? "+" + std::to_string(wait) : std::string()) << (order.empty() ? "" : "(" + order + ")");
                }
                int nodes = 0;
                for (int i = 0; i < (int)researchNodes().size(); ++i) nodes += nodeDone(world, c.owner, i) ? 1 : 0;
                // What the new stockpiles and the Forges hold
                std::map<std::string, int> held;
                for (ObjectId p : world.view<Prop, Storage, Transform>()) {
                    const std::string& key = propInfo(world.get<Prop>(p)->kind).key;
                    if (key != "OreStockpile" && key != "IronStockpile" && key != "SulfurStockpile" && key != "BombStockpile" && key != "Forge") continue;
                    if (!systems_detail::propOfFaction(world, claims, p, c.owner) || world.has<Blueprint>(p)) continue;
                    for (const ItemStack& s : world.get<Storage>(p)->slots) held[key] += s.count > 0 ? s.count : 0;
                    if (const Output* o = world.get<Output>(p)) {
                        for (const ItemStack& s : o->slots) held[key + "Out"] += s.count > 0 ? s.count : 0;
                    }
                }
                int regrowing = 0;
                for (ObjectId p : world.view<Regrow, Transform, Prop>()) {
                    const Transform* pt = world.get<Transform>(p);
                    if (std::hypot(pt->x - c.x, pt->z - c.z) <= c.radius + 20.0f && !propInfo(world.get<Prop>(p)->kind).sapling) ++regrowing;
                }
                std::string phases;
                for (ObjectId v : world.view<StewardTrip>()) {
                    const StewardTrip* tr = world.get<StewardTrip>(v);
                    if (factionOf(world, v) == c.owner) phases += std::to_string((int)tr->kind) + ":" + std::to_string((int)tr->phase) + "@" + std::to_string((int)tr->age) + " ";
                }
                int tools = 0, units = 0, trips = 0;
                for (ObjectId v : world.view<Entity, Citizen>()) {
                    if (factionOf(world, v) != c.owner) continue;
                    ++units;
                    tools += (hasTool(world, v, ToolKind::Hatchet) || hasTool(world, v, ToolKind::Pickaxe) || hasTool(world, v, ToolKind::Shovel)) ? 1 : 0;
                    trips += world.has<StewardTrip>(v) ? 1 : 0;
                }
                const StewardCounts& k = world.resource<StewardLog>().by[c.owner];
                for (const auto& [key, n] : held) out << " " << key << "#" << n;
                out << " sulfur=" << factionStock(world, c.owner, 165) << " sulfurOre=" << factionStock(world, c.owner, 167) << " ingots=" << factionStock(world, c.owner, 92) << " arrows=" << factionStock(world, c.owner, 130) << " bombs=" << factionStock(world, c.owner, 166)
                    << " madeTools=" << factionStock(world, c.owner, 170) + factionStock(world, c.owner, 171) + factionStock(world, c.owner, 172) + factionStock(world, c.owner, 173) + factionStock(world, c.owner, 174) + factionStock(world, c.owner, 175);
                out << " research=" << nodes << " widgets=" << widgetsHeld(world, c.owner) << " tools=" << tools << "/" << units << " trips=" << trips
                    << " did[st" << k.stations << " ord" << k.orders << " res" << k.researched << " pro" << k.prospects << " gear" << k.gear
                    << " feed" << k.feeds << " down" << k.setDowns << " haul" << k.hauls << " unl" << k.unloads << " supply" << k.supplies << " bomb" << k.bombers << " gaveup" << k.givenUp;
                for (const auto& [why, count] : k.ends) out << " " << why << "=" << count;
                out << "] regrowing=" << regrowing << (phases.empty() ? std::string() : " trips[" + phases + "]");
            }
            return out.str();
        }
        if (sub == "npc") {
            // The once-a-day roads and the hourly replanting run now. land npc unplant: first every tree is made no one's, so each
            // faction has none planted and replants
            std::string opt;
            words >> opt;
            if (opt == "unplant") {
                for (ObjectId p : world.view<Prop, Owner>()) {
                    if (propInfo(world.get<Prop>(p)->kind).fellable) world.remove<Owner>(p);
                }
            }
            layNpcRoads(world, terrain);
            replantClaims(world, terrain);
            int marks = 0;
            std::map<int, int> byFaction;
            for (ObjectId p : world.view<Prop, Owner>()) {
                if (propInfo(world.get<Prop>(p)->kind).roadMark) {
                    ++marks;
                    ++byFaction[world.get<Owner>(p)->faction];
                }
            }
            std::string out = "land npc: road marks " + std::to_string(marks) + ", replanting " + std::to_string(world.view<ReplantAt>().size());
            for (const auto& [f, n] : byFaction) out += " f" + std::to_string(f) + "=" + std::to_string(n);
            return out;
        }
        if (sub == "push") {
            long long id = 0;
            words >> id;
            return startPushing(world, u, (ObjectId)id) ? "land push: holding " + std::to_string(id) : "land push: could not";
        }
        if (sub == "give") {
            std::string name;
            int n = 1;
            words >> name >> n;
            std::replace(name.begin(), name.end(), '_', ' ');
            for (int id = 1; id < 400; ++id) {
                const ItemDef* d = findItem(id);
                if (d && d->name == name) {
                    giveOrDrop(world, u, id, n);
                    return "land give: " + std::to_string(n) + " " + name;
                }
            }
            return "land give: no item " + name;
        }
        if (sub == "plant") {
            float x = 0.0f, z = 0.0f;
            words >> x >> z;
            return orderPlant(world, terrain, u, x, z) ? "land plant: sent" : "land plant: refused";
        }
        if (sub == "road") {
            int x0 = 0, z0 = 0, x1 = 0, z1 = 0;
            words >> x0 >> z0 >> x1 >> z1;
            return "land road: " + std::to_string(placeRoadMarks(world, terrain, x0, z0, x1, z1, FACTION_PLAYER)) + " marks";
        }
        if (sub == "skip") {
            double hours = 0.0;
            words >> hours;
            gs.clockSeconds += hours * SECONDS_PER_HOUR;
            return "land skip: " + std::to_string((int)hours) + " h";
        }
        if (sub == "info") {
            float r = 8.0f;
            words >> r;
            std::ostringstream out;
            const Inventory* inv = world.get<Inventory>(u);
            out << "unit " << u << " at " << (int)ut.x << "," << (int)ut.z << " holds " << barrowOf(world, u) << " speed " << walkSpeedOf(world, u);
            if (inv) {
                for (const ItemStack& s : inv->slots) {
                    if (s.count > 0) out << " [" << itemNameOf(s.item) << " x" << s.count << "]";
                }
            }
            if (world.has<PlantOrder>(u)) out << " PLANTING";
            if (const PropOrder* po = world.get<PropOrder>(u)) out << " ORDER on " << po->prop;
            if (const Working* wk = world.get<Working>(u)) out << " WORKING " << wk->prop;
            out << " | roads dug " << world.resource<DugRoads>().tiles.size();
            {
                // Planted wood by faction: trees and Saplings with an owner (land_work.h's replanting)
                std::map<int, int> planted;
                int mounds = 0, sulfurNodes = 0, oreNodes = 0, marks = 0, replanting = (int)world.view<ReplantAt>().size();
                for (ObjectId p : world.view<Prop>()) {
                    const PropInfo& pi = propInfo(world.get<Prop>(p)->kind);
                    if (pi.mound) ++mounds;
                    if (pi.roadMark) ++marks;
                    if (pi.key == "SulfurDeposit") ++sulfurNodes;
                    if (pi.key == "Ore") ++oreNodes;
                    if ((pi.fellable || pi.sapling) && world.has<Owner>(p)) ++planted[world.get<Owner>(p)->faction];
                }
                out << " | road marks " << marks << " replanting " << replanting << " | mounds " << mounds << " | ore " << oreNodes << " sulfur " << sulfurNodes << " | planted";
                for (const auto& [f, n] : planted) out << " f" << f << "=" << n;
            }
            out << "\n";
            std::vector<ObjectId> around;
            propsNear(world, ut.x, ut.z, r, around);
            std::sort(around.begin(), around.end());
            for (ObjectId p : around) {
                const Transform* pt = world.get<Transform>(p);
                if (!pt || !world.has<Prop>(p)) continue;
                const std::string key = propName(p);
                const std::string line = landInfoLine(world, p);
                if (line.empty() && key != "Stump" && key != "Tree" && key != "RoadMark" && key != "Wheelbarrow") continue;
                out << "  " << p << " " << key << " at " << std::fixed << std::setprecision(1) << pt->x << "," << pt->z;
                if (!line.empty()) out << " : " << line;
                if (world.has<LandJobMark>(p)) out << " (job meant)";
                if (world.has<FellMark>(p)) out << " (fell mark)";
                out << "\n";
            }
            return out.str();
        }
        if (sub == "prospect") {
            // The unit takes a Shovel in hand (one is given if it has none) and prospects, as its menu's Prospect does
            Equipment& eq = world.has<Equipment>(u) ? *world.get<Equipment>(u) : world.add(u, Equipment{});
            if (!shovelInHand(world, u)) {
                for (int id = 1; id < 400; ++id) {
                    const ItemDef* d = findItem(id);
                    if (d && d->name == "Shovel") eq.items[GearSlot::MainHand] = id;
                }
            }
            int minutes = 0;
            if (const char* why = prospectBlock(world, u, &minutes)) return "land prospect: " + langf(why, { std::to_string(minutes) });
            const ObjectId m = prospect(world, terrain, u);
            if (m == NO_OBJECT) return "land prospect: nothing found";
            const Transform* mt = world.get<Transform>(m);
            return "land prospect: Mound " + std::to_string(m) + " at " + std::to_string((int)mt->x) + "," + std::to_string((int)mt->z) + ", " +
                   std::to_string((int)std::sqrt((mt->x - ut.x) * (mt->x - ut.x) + (mt->z - ut.z) * (mt->z - ut.z))) + " tiles";
        }
        if (sub == "research") {
            // research               the tree window opened on your Altar (or nothing), and the Widgets held
            // research <key>         that node researched, as a click on it does
            std::string key;
            words >> key;
            if (key.empty()) {
                ObjectId altar = NO_OBJECT;
                for (const Claim& c : claimsOf(world)) {
                    if (c.owner == FACTION_PLAYER && world.has<Prop>(c.altar)) altar = c.altar;
                }
                if (altar != NO_OBJECT) openCraftWindow(altar, true);
                int done = 0;
                for (int i = 0; i < (int)researchNodes().size(); ++i) done += nodeDone(world, FACTION_PLAYER, i) ? 1 : 0;
                return "land research: widgets " + std::to_string(widgetsHeld(world, FACTION_PLAYER)) + ", done " + std::to_string(done) + "/" +
                       std::to_string(researchNodes().size()) + (altar != NO_OBJECT ? ", tree open" : ", no Altar");
            }
            for (int i = 0; i < (int)researchNodes().size(); ++i) {
                if (researchNodes()[(size_t)i].key != key) continue;
                const bool ok = researchNode(world, FACTION_PLAYER, i);
                return std::string("land research: ") + key + (ok ? " done" : " refused") + ", widgets " + std::to_string(widgetsHeld(world, FACTION_PLAYER));
            }
            return "land research: no node " + key;
        }
        if (sub == "setdown") {
            // setdown <item name> <x> <z>: the unit sent to set that item down there (a Packed Wheelbarrow)
            std::string name;
            float x = 0.0f, z = 0.0f;
            words >> name >> x >> z;
            std::replace(name.begin(), name.end(), '_', ' ');
            for (int id = 1; id < 400; ++id) {
                const ItemDef* d = findItem(id);
                if (d && d->name == name) return orderPlant(world, terrain, u, x, z, id) ? "land setdown: sent" : "land setdown: refused";
            }
            return "land setdown: no item " + name;
        }
        return "land: setup, menu, push, give, plant, setdown, road, prospect, research, skip or info";
    }    // rule <word>=<value> ...: your faction's rules, as factionrules words (rule demo=citizens), as the Faction tab's Settings would
    if (verb == "rule") {
        std::string rest, err;
        std::getline(words, rest);
        FactionRules r = factionRules(world, FACTION_PLAYER);
        if (!parseFactionRules(rest, r, err)) return "rule: " + err;
        setFactionRules(world, FACTION_PLAYER, r);
        return "your rules: " + factionRulesText(r);
    }
    // builds: each faction with an Altar: its claim, whether its Perimeter is whole (1) or open (2), and how many of each prop it owns
    // (walls, gates, building pieces, the rest), to see how NPC factions build in a real game
    if (verb == "builds") {
        std::map<int, std::map<std::string, int>> owned;
        for (ObjectId p : world.view<Prop, Owner>()) {
            const int f = world.get<Owner>(p)->faction;
            owned[f][propInfo(world.get<Prop>(p)->kind).key] += 1;
        }
        const double hours = gs.clockSeconds / SECONDS_PER_HOUR;
        std::string out = "hour " + std::to_string((int)hours);
        {
            // The resource nodes on the whole map, by kind
            std::map<std::string, int> nodes;
            for (ObjectId p : world.view<Prop>()) {
                const PropInfo& info = propInfo(world.get<Prop>(p)->kind);
                if (info.use == PropUse::Resource && !world.has<Owner>(p)) nodes[info.key] += 1;
            }
            out += " | nodes:";
            for (const auto& [k, n] : nodes) out += " " + k + "=" + std::to_string(n);
        }
        for (const Claim& c : cachedClaims(world)) {
            if (c.camp) continue;
            out += "\nfaction " + std::to_string(c.owner) + " radius " + std::to_string((int)c.radius) + " perimeter " +
                   std::to_string(perimeterState(world, c.owner)) + ":";
            std::vector<std::pair<int, std::string>> rows;
            for (const auto& [key, n] : owned[c.owner]) rows.push_back({ n, key });
            std::sort(rows.rbegin(), rows.rend());
            for (size_t i = 0; i < rows.size() && i < 14; ++i) out += " " + rows[i].second + "=" + std::to_string(rows[i].first);
            out += "\n   " + npcBuildingNeeds(world, c.owner);
            // Why it might not be building: blueprints waiting (the Perimeter's among them), trees marked to fell, its stock, and
            // what its units are doing (citizens by the task they are at; the Auto-Construct task's reason to wait)
            int bp = 0, bpPerimeter = 0, fell = 0, wood = 0, stone = 0;
            const int woodItem = itemTagged(ITEM_TAG_WOOD_LOG), stoneItem = itemTagged(ITEM_TAG_STONE);
            for (ObjectId p : world.view<Prop, Owner>()) {
                if (world.get<Owner>(p)->faction != c.owner) continue;
                if (world.has<Blueprint>(p)) {
                    ++bp;
                    if (propInfo(world.get<Prop>(p)->kind).perimeter) ++bpPerimeter;
                }
                if (const Storage* st = world.get<Storage>(p)) {
                    for (const ItemStack& s : st->slots) {
                        if (s.item == woodItem) wood += s.count;
                        if (s.item == stoneItem) stone += s.count;
                    }
                }
            }
            for (ObjectId p : world.view<FellMark>()) fell += world.get<FellMark>(p)->faction == c.owner ? 1 : 0;
            int citizens = 0, fortified = 0, military = 0, idle = 0, groundSleep = 0, bedSleep = 0;
            std::map<std::string, int> doing, constructWhy;
            for (ObjectId u : world.view<Entity, Faction, Behaviors>()) {
                if (world.get<Faction>(u)->id != c.owner || world.has<Mob>(u) || world.has<Corpse>(u)) continue;
                const Behaviors* b = world.get<Behaviors>(u);
                if (world.has<GroundSleep>(u)) ++groundSleep;
                else if (const Occupying* oc = world.get<Occupying>(u); oc && world.has<Prop>(oc->prop) && isBed(world.get<Prop>(oc->prop)->kind)) ++bedSleep;
                if (world.has<Fortified>(u)) ++fortified;
                else if (world.has<Citizen>(u)) ++citizens;
                else ++military;
                if (!world.has<Citizen>(u) || world.has<Fortified>(u)) continue;
                if (b->busy) doing[behaviorKey(b->step.kind)] += 1;
                else ++idle;
                for (const BehaviorRule& r : b->rules) {
                    if (isBuildTask(r.kind)) constructWhy[std::to_string((int)r.why)] += 1;
                }
            }
            out += "\n   bp " + std::to_string(bp) + " (perimeter " + std::to_string(bpPerimeter) + ") fell " + std::to_string(fell) + " wood " +
                   std::to_string(wood) + " stone " + std::to_string(stone) + " | citizens " + std::to_string(citizens) + " fortified " +
                   std::to_string(fortified) + " military " + std::to_string(military) + " | asleep ground " + std::to_string(groundSleep) + " bed " +
                   std::to_string(bedSleep) + " | idle " + std::to_string(idle) + ":";
            for (const auto& [k, n] : doing) out += " " + k + "=" + std::to_string(n);
            out += " | construct wait:";
            for (const auto& [k, n] : constructWhy) out += " " + k + "=" + std::to_string(n);
            // The blueprints that are not ghosts (a few): kind, material supplied of what it needs, retrying, its stage; and how many
            // ghosts wait for a stage
            int ghosts = 0, listed = 0, ghostsListed = 0;
            std::string bps, ghostList;
            for (ObjectId p : world.view<Blueprint, Prop, Owner>()) {
                if (world.get<Owner>(p)->faction != c.owner) continue;
                const Blueprint* b = world.get<Blueprint>(p);
                const Transform* tr = world.get<Transform>(p);
                const std::string where = " f" + std::to_string(storeyOf(world, p)) + " at " + std::to_string((int)tr->x) + "," + std::to_string((int)tr->z);
                if (b->ghost) {
                    if (ghostsListed++ < 3) ghostList += " " + propInfo(world.get<Prop>(p)->kind).key + "(s" + std::to_string(b->stage) + where + ")";
                    ++ghosts;
                    continue;
                }
                if (listed++ >= 5) continue;
                bps += " " + propInfo(world.get<Prop>(p)->kind).key + "(" + std::to_string(b->supplied) + "/" + std::to_string(materialsNeeded(world, p)) +
                       (b->retryIn > 0.0f ? " retry" : "") + (world.has<Condemned>(p) ? " condemned" : "") + (world.has<FreeBuild>(p) ? " free" : "") +
                       " s" + std::to_string(b->stage) + (b->autoPlaced ? " auto" : "") + where + ")";
            }
            out += "\n   ghosts " + std::to_string(ghosts) + ghostList + " | blueprints:" + bps;
            // Its defences: Watchtowers (built, and with someone up them) and Guard Posts, and its Fortified's duties
            {
                int towers = 0, towersBuilt = 0, manned = 0, posts = 0, postsBuilt = 0, gateDuty = 0, postDuty = 0, towerDuty = 0, archers = 0;
                for (ObjectId p : world.view<Prop, Owner>()) {
                    if (world.get<Owner>(p)->faction != c.owner) continue;
                    const PropInfo& info = propInfo(world.get<Prop>(p)->kind);
                    const bool built = !world.has<Blueprint>(p);
                    if (info.tower) {
                        ++towers;
                        towersBuilt += built ? 1 : 0;
                        for (ObjectId u : world.view<Occupying>()) manned += world.get<Occupying>(u)->prop == p ? 1 : 0;
                    } else if (info.key == "GuardPost") {
                        ++posts;
                        postsBuilt += built ? 1 : 0;
                    }
                }
                for (ObjectId u : world.view<Fortified, Faction>()) {
                    if (world.get<Faction>(u)->id != c.owner) continue;
                    gateDuty += world.has<GateKeeper>(u) ? 1 : 0;
                    postDuty += world.has<GuardPostDuty>(u) ? 1 : 0;
                    towerDuty += world.has<TowerDuty>(u) ? 1 : 0;
                    archers += rangedNow(world, u) ? 1 : 0;
                }
                TowerArming& arming = world.resource<TowerArming>();
                const int woodLog = recipeNamed("WoodArrows") >= 0 && !recipes()[(size_t)recipeNamed("WoodArrows")].inputs.empty()
                                        ? recipes()[(size_t)recipeNamed("WoodArrows")].inputs[0].item : 0;
                out += "\n   defences: towers " + std::to_string(towersBuilt) + "/" + std::to_string(towers) + " manned " + std::to_string(manned) +
                       " | posts " + std::to_string(postsBuilt) + "/" + std::to_string(posts) + " | duties gate " + std::to_string(gateDuty) +
                       " post " + std::to_string(postDuty) + " tower " + std::to_string(towerDuty) + " | Fortified who shoot " + std::to_string(archers) +
                       " | arming tried " + std::to_string(arming.tries[c.owner]) + " armed " + std::to_string(arming.armed[c.owner]) +
                       " | Wood Logs in store " + std::to_string(woodLog ? factionStock(world, c.owner, woodLog) : 0);
            }
            // The village alarm: the foes that keep it on (a few), each with its faction, what it is doing and how far it stands past
            // the claim's edge (negative: inside)
            const VillageAlarm& alarm = world.resource<VillageAlarm>();
            if (const auto ai = alarm.byFaction.find(c.owner); ai != alarm.byFaction.end() && ai->second.on) {
                out += "\n   alarm: " + std::to_string(ai->second.threats.size()) + " foes:";
                int shown = 0;
                for (ObjectId f : ai->second.threats) {
                    if (shown++ >= 4) break;
                    const Transform* tf = world.get<Transform>(f);
                    if (!tf) continue;
                    const Behaviors* fb = world.get<Behaviors>(f);
                    const std::string role = world.has<Mob>(f) ? "mob" : world.has<Fortified>(f) ? "fortified" : world.has<Citizen>(f) ? "citizen" : "soldier";
                    out += " " + role + "(faction " + std::to_string(factionOf(world, f)) + (fb && fb->busy ? std::string(" ") + behaviorKey(fb->step.kind) : std::string()) +
                           " edge " + std::to_string((int)std::lround(std::hypot(tf->x - c.x, tf->z - c.z) - c.radius)) + " at " +
                           std::to_string((int)tf->x) + "," + std::to_string((int)tf->z) + ")";
                }
            }
        }
        // Work spots (systems_internal.h): every unit working a prop (not picking a lock), how many stand in it, how many are on the spot
        // beside it they hold or off it, how many found none free, and the nearest and furthest any stands from its prop's middle; and
        // how many walk to a spot
        {
            int working = 0, inProp = 0, inPropSpot = 0, onSpot = 0, offSpot = 0, none = 0, noPlace = 0, walking = 0;
            float nearest = 1e9f, furthest = 0.0f;
            std::string inWhat;
            ObjectId example = NO_OBJECT;
            int exampleRank = -1;
            for (ObjectId u : world.view<Working, Transform>()) {
                const Working* wk = world.get<Working>(u);
                if (wk->unlocking || world.has<Occupying>(u)) continue;
                ++working;
                if (systems_detail::standsOnProp(world, u, wk->prop)) {
                    ++inProp;
                    const WorkPlace* wp = world.get<WorkPlace>(u);
                    inPropSpot += wp && wp->prop == wk->prop && !wp->none ? 1 : 0;
                    const Transform* ut = world.get<Transform>(u);
                    if (inProp <= 3) {
                        inWhat += " " + propInfo(world.get<Prop>(wk->prop)->kind).key + "(" + (!wp || wp->prop != wk->prop ? "no spot" : wp->none ? "none free" : "spot") +
                                  " at " + std::to_string((int)ut->x) + "," + std::to_string((int)ut->z) + ")";
                    }
                }
                if (const float gap = flatGap(world, u, wk->prop); gap < 1e8f) {
                    nearest = std::min(nearest, gap);
                    furthest = std::max(furthest, gap);
                }
                const WorkPlace* wp = world.get<WorkPlace>(u);
                if (!wp || wp->prop != wk->prop) {
                    ++noPlace;
                } else if (wp->none) {
                    ++none;
                } else {
                    const Transform* ut = world.get<Transform>(u);
                    const bool on = std::hypot(ut->x - wp->spot.x, ut->z - wp->spot.z) <= systems_detail::WORK_SPOT_SLACK;
                    (on ? onSpot : offSpot) += 1;
                    // One to look at (control look #id): the player's own first, since the camera is held near them (camera_limit.cpp),
                    // and a tree's worker before others
                    const int rank = (factionOf(world, u) == FACTION_PLAYER ? 2 : 0) + (propInfo(world.get<Prop>(wk->prop)->kind).key == "Tree" ? 1 : 0);
                    if (on && rank > exampleRank) {
                        example = u;
                        exampleRank = rank;
                    }
                }
            }
            for (ObjectId u : world.view<WorkPlace>()) walking += world.has<Working>(u) ? 0 : 1;
            char gaps[64];
            std::snprintf(gaps, sizeof gaps, "%.2f to %.2f", working > 0 ? nearest : 0.0f, furthest);
            out += "\nwork spots: working " + std::to_string(working) + " | in their prop " + std::to_string(inProp) + " (holding a spot " +
                   std::to_string(inPropSpot) + ")" + inWhat + " | on their spot " +
                   std::to_string(onSpot) + " off it " + std::to_string(offSpot) + " | none free " + std::to_string(none) + " | no spot " +
                   std::to_string(noPlace) + " | from the prop's middle " + gaps + " | walking to one " + std::to_string(walking);
            if (example != NO_OBJECT) {
                const ObjectId prop = world.get<Working>(example)->prop;
                const Transform* et = world.get<Transform>(example);
                const Transform* pt = world.get<Transform>(prop);
                char where[96];
                std::snprintf(where, sizeof where, " (it %.1f,%.1f, the prop %.1f,%.1f)", et->x, et->z, pt->x, pt->z);
                out += " | e.g. #" + std::to_string(example) + " " + nameOf(world, example) + " at a " +
                       propInfo(world.get<Prop>(prop)->kind).key + where;
            }
        }
        return out;
    }
    // cityhash [seed]: the raid town's plan for a seed (7 if not given) as a fingerprint: how many pieces, and a hash of every piece (kind,
    // tile, level, turn) and of its roads, boulders and trees, to check that moving its code changed nothing
    if (verb == "cityhash") {
        unsigned seed = 7;
        words >> seed;
        std::vector<std::pair<int, int>> roads, boulders, trees;
        const BaseDesign d = designCityBase(seed, roads, boulders, trees);
        uint64_t h = 1469598103934665603ull;
        auto mix = [&](long long v) {
            h ^= (uint64_t)v;
            h *= 1099511628211ull;
        };
        for (const PlanPiece& p : d.plan.pieces) {
            for (const char c : propInfo(p.kind).key) mix(c);   // by key: a row added to props.txt renumbers the kinds after it
            mix(std::lround(p.x * 100.0f));
            mix(std::lround(p.z * 100.0f));
            mix(p.level);
            mix(std::lround(p.yaw * 1000.0f));
        }
        for (const auto* list : { &roads, &boulders, &trees }) {
            mix((long long)list->size());
            for (const auto& [x, z] : *list) {
                mix(x);
                mix(z);
            }
        }
        mix(d.doors);
        mix(d.storeSpots);
        mix(d.floors);
        char hex[32];
        std::snprintf(hex, sizeof(hex), "%016llx", (unsigned long long)h);
        // (The buildings' materials are not in the hash: they have rolls of their own, and the layout is what it checks)
        return "seed " + std::to_string(seed) + ": " + d.plan.name + ", " + std::to_string(d.plan.pieces.size()) + " pieces, " + std::to_string(d.doors) + " doors, " +
               std::to_string(d.floors) + " floors, " + std::to_string(d.storeSpots) + " barrels, " + std::to_string(planUnheldFloors(d.plan)) +
               " floor tiles unheld, hash " + hex + "; buildings wood " + std::to_string(d.built[(int)BuildMaterial::Wood]) + ", stone " +
               std::to_string(d.built[(int)BuildMaterial::Stone]) + ", iron " + std::to_string(d.built[(int)BuildMaterial::Iron]) + ", crystal " +
               std::to_string(d.built[(int)BuildMaterial::Crystal]);
    }
    // catalog: the 64 catalog buildings (building_designs.h), one line each: its size, storeys, pieces, doors (and any connectRooms had
    // to add), pillars, floor tiles left unheld, and its furniture; catalog write: each written as a plan file in MAP/BLUEPRINT
    if (verb == "catalog") {
        std::string what;
        words >> what;
        std::string out;
        // catalog show <n|name>: one catalog building's plan, storey by storey, a character a tile ('#' wall, 'D' door, 'H' ladder,
        // '^' the opening a ladder comes up through, '*' a floor tile a Wall Torch lights, a letter a thing standing there)
        if (what == "show") {
            std::string which;
            std::getline(words, which);
            which.erase(0, which.find_first_not_of(' '));
            const std::vector<CatalogBuilding>& all = buildingCatalog();
            const CatalogBuilding* b = nullptr;
            for (size_t k = 0; k < all.size() && !b; ++k) {
                if (which == std::to_string(k) || (!which.empty() && all[k].name.find(which) != std::string::npos)) b = &all[k];
            }
            if (!b) return "usage: catalog show <0-63 | part of a name>";
            const BuildPlan plan = catalogPlan(*b);
            static const std::map<std::string, char> LETTER = {
                { "Barrel", 'o' }, { "Bed", 'b' }, { "EndTable", 'e' }, { "Table", 't' }, { "Chair", 'c' }, { "Bench", '=' }, { "LockedChest", '$' },
                { "StandingTorch", 'i' }, { "Trap", 'x' }, { "WoodStockpile", 'W' }, { "StoneStockpile", 'S' }, { "WeaponRack", 'w' },
                { "ArmorStand", 'a' }, { "Forge", 'F' }, { "Stove", 'K' }, { "FoodStorage", 'f' }, { "RawFoodStorage", 'r' }, { "WaterTank", 'T' },
                { "ResearchTable", 'R' }, { "WeaponBench", '1' }, { "ArmorBench", '2' }, { "AmmoBench", '3' }, { "BombMachine", 'B' } };
            out = b->name + ", " + std::to_string(plan.w) + "x" + std::to_string(plan.d) + ", " + std::to_string(plan.floors) + " storeys";
            std::map<char, std::string> used;   // the furniture letters drawn, for the key under the maps
            for (int s = 0; s < plan.floors; ++s) {
                std::vector<std::string> rows((size_t)plan.d, std::string((size_t)plan.w, ' '));
                auto at = [&](float x, float z) -> char* {
                    const int i = (int)std::floor(x), j = (int)std::floor(z);
                    return i >= 0 && j >= 0 && i < plan.w && j < plan.d ? &rows[(size_t)j][(size_t)i] : nullptr;
                };
                for (const PlanPiece& p : plan.pieces) {   // the floor: the foundation, or the floor laid over the storey below
                    const PropInfo& info = propInfo(p.kind);
                    if ((s == 0 && info.foundation) || (s > 0 && info.upperFloor && p.level == s - 1))
                        if (char* ch = at(p.x, p.z)) *ch = '.';
                }
                for (const PlanPiece& p : plan.pieces) {
                    const PropInfo& info = propInfo(p.kind);
                    char* ch = at(p.x, p.z);
                    if (!ch) continue;
                    if (s > 0 && info.ladder && p.level == s - 1) *ch = '^';
                    if (p.level != s || info.foundation || info.upperFloor) continue;
                    if (info.door) *ch = 'D';
                    else if (info.wallRule) *ch = '#';
                    else if (info.ladder) *ch = 'H';
                    else if (info.wallDecor) {
                        const int side = ((int)std::lround(p.yaw / 1.5707963f) % 4 + 4) % 4;
                        if (char* lit = at(p.x + (float)SIDE_DX[side], p.z + (float)SIDE_DZ[side]); lit && *lit == '.') *lit = '*';
                    } else {
                        const auto it = LETTER.find(info.key);
                        *ch = it != LETTER.end() ? it->second : '?';
                        used[*ch] = it != LETTER.end() ? info.key : "other (" + info.key + ")";
                    }
                }
                out += "\nstorey " + std::to_string(s) + ":";
                for (const std::string& r : rows) out += "\n  " + r;
            }
            out += "\nkey: # wall, D door, H ladder, ^ a ladder's opening, * floor lit by a Wall Torch";
            for (const auto& [letter, key] : used) out += std::string(", ") + letter + " " + key;
            return out;
        }
        int unheldAll = 0, addedAll = 0, written = 0, lowStoreys = 0;
        for (const CatalogBuilding& b : buildingCatalog()) {
            int added = 0;
            BuildingOut made;
            const BuildPlan plan = catalogPlan(b, &added, &made);
            const int unheld = planUnheldFloors(plan);
            unheldAll += unheld;
            addedAll += added;
            lowStoreys += made.storeys < b.storeys ? 1 : 0;
            std::map<std::string, int> things;
            for (const PlanPiece& p : plan.pieces) {
                const PropInfo& info = propInfo(p.kind);
                if (!info.foundation && !info.wallRule && !info.door && !info.upperFloor && !info.ladder && !info.wallDecor) ++things[info.key];
            }
            char row[160];
            std::snprintf(row, sizeof row, "\n%-28s %2dx%-2d %d/%d storeys, %4zu pieces, %2d doors (+%d), %d pillars, %d unheld |", b.name.c_str(), b.w,
                          b.d, made.storeys, b.storeys, plan.pieces.size(), made.doors + added, added, made.pillars, unheld);
            out += row;
            for (const auto& [key, n] : things) out += " " + key + (n > 1 ? "x" + std::to_string(n) : "");
            if (what == "write") {
                std::string err;
                written += writePlanFile(planFilePath(plan.name), plan, err) ? 1 : 0;
            }
        }
        if (what == "write") reloadPlanLibrary();
        return std::to_string(buildingCatalog().size()) + " buildings, " + std::to_string(lowStoreys) + " short of their storeys, " + std::to_string(unheldAll) +
               " floor tiles unheld, " + std::to_string(addedAll) + " doors connectRooms added" +
               (what == "write" ? ", " + std::to_string(written) + " written" : "") + out;
    }
    // near <x> <z> [r]: the ground round a tile, r tiles each way (3 if not given): a map of it ('#' a tile no one can stand on, '.' open,
    // 'U' a unit on an open tile, '!' a unit on a closed one), then every prop there (its key, owner, tile, whether it is a blueprint)
    if (verb == "near") {
        int x = 0, z = 0, r = 3;
        if (!(words >> x >> z)) return "usage: near <x> <z> [r]";
        words >> r;
        r = std::clamp(r, 1, 12);
        std::set<long long> unitAt;
        for (ObjectId u : world.view<Entity, Transform>()) {
            const Transform* ut = world.get<Transform>(u);
            unitAt.insert(((long long)(int)std::floor(ut->x) << 32) ^ (unsigned)(int)std::floor(ut->z));
        }
        std::string out = "around " + std::to_string(x) + "," + std::to_string(z) + " (a row a z, rising down; x rising right):";
        for (int tz = z - r; tz <= z + r; ++tz) {
            out += "\n  ";
            for (int tx = x - r; tx <= x + r; ++tx) {
                const bool open = terrain.walkable(tx, tz);
                const bool unit = unitAt.count(((long long)tx << 32) ^ (unsigned)tz) > 0;
                out += unit ? (open ? 'U' : '!') : (open ? '.' : '#');
            }
        }
        for (ObjectId p : world.view<Prop, Transform>()) {
            const Transform* pt = world.get<Transform>(p);
            if (std::abs(pt->x - (float)x - 0.5f) > (float)r + 0.5f || std::abs(pt->z - (float)z - 0.5f) > (float)r + 0.5f) continue;
            const Owner* own = world.get<Owner>(p);
            out += "\n  " + propInfo(world.get<Prop>(p)->kind).key + " at " + std::to_string((int)std::floor(pt->x)) + "," + std::to_string((int)std::floor(pt->z)) +
                   (own ? " of " + std::to_string(own->faction) : std::string()) + (world.has<Blueprint>(p) ? " (blueprint)" : "");
        }
        return out;
    }
    if (verb == "logcount") {
        // How many of the game log's messages (the information feed, every kind) hold the text, of how many in all; with no text,
        // the five messages said most often. A line that stands for a message said several times over (GameLog::add) counts each
        // time; the lines are how many show.
        std::string text;
        std::getline(words, text);
        text.erase(0, text.find_first_not_of(' '));
        int all = 0;
        for (const LogLine& l : gameLog.lines) all += l.repeats;
        const std::string shown = std::to_string(all) + " messages on " + std::to_string(gameLog.lines.size()) + " lines";
        if (!text.empty()) {
            int n = 0;
            std::vector<const LogLine*> hits;
            for (const LogLine& l : gameLog.lines) {
                if (l.text.find(text) == std::string::npos) continue;
                n += l.repeats;
                hits.push_back(&l);
            }
            std::string out = std::to_string(n) + " of " + shown + " hold \"" + text + "\"";
            // The last few in full, with where each happened
            for (size_t i = hits.size() > 4 ? hits.size() - 4 : 0; i < hits.size(); ++i) {
                const LogLine& l = *hits[i];
                out += "\n  " + l.text + (l.npc ? " [npc" : " [yours") +
                       (l.located ? " at " + std::to_string((int)l.x) + "," + std::to_string((int)l.z) + " storey " + std::to_string(l.storey) : std::string()) + "]";
            }
            return out;
        }
        std::map<std::string, int> said;
        std::map<std::string, const LogLine*> last;
        for (const LogLine& l : gameLog.lines) {
            said[l.text] += l.repeats;
            last[l.text] = &l;
        }
        std::vector<std::pair<int, std::string>> most;
        for (const auto& [t, n] : said) most.push_back({ -n, t });
        std::sort(most.begin(), most.end());
        std::string out = shown + "; said most (the last one: whose, and where):";
        for (size_t i = 0; i < most.size() && i < 5; ++i) {
            const LogLine* l = last[most[i].second];
            out += "\n  " + std::to_string(-most[i].first) + "x " + most[i].second + (l->npc ? " [npc" : " [yours");
            if (l->located) {
                const Claim* in = nullptr;
                for (const Claim& c : cachedClaims(world)) {
                    if (std::hypot(c.x - l->x, c.z - l->z) <= c.radius) in = &c;
                }
                out += " at " + std::to_string((int)l->x) + "," + std::to_string((int)l->z) + (in ? " in faction " + std::to_string(in->owner) + "'s claim" : "");
            }
            out += "]";
        }
        return out;
    }
    // language <id>: the game's language, as the Settings menu sets it, by file id (language_en, language_zh-CN), for this run only: the settings file is
    // not written
    if (verb == "overflow") {
        // overflow: every start-menu screen drawn once, in this language and window size, and each text that runs out of its box,
        // under a button, over other text or off the window listed (app_text_check.cpp). Answered once all are drawn.
        std::string only;
        std::getline(words, only);
        while (!only.empty() && only.front() == ' ') only.erase(0, 1);
        textCheckStart(only);
        control.waiting = line;
        return std::string();
    }
    if (verb == "language") {
        std::string id;
        words >> id;
        if (id.empty()) return "language needs an id (language_en, language_zh-CN)";
        settings.language = id;
        SettingsChange change;
        change.any = change.language = true;
        settingsCommit(change, false);
        return "language " + settings.language + ": " + lang("LANGUAGE_NAME");
    }
    // hover X Y: the game takes the pointer to be at that window pixel (the real one is not moved), to show the tooltip of
    // what is under it; "hover off" gives the real pointer back
    if (verb == "hover") {
        std::string first;
        words >> first;
        if (first == "off") {
            control.pointerX = control.pointerY = -1.0f;
            return "hover off";
        }
        float y = -1.0f;
        words >> y;
        const float x = first.empty() ? -1.0f : (float)std::atof(first.c_str());
        if (x < 0.0f || y < 0.0f) return "hover needs X Y in window pixels, or off";
        control.pointerX = x;
        control.pointerY = y;
        SDL_Event ev{};
        ev.motion.type = SDL_EVENT_MOUSE_MOTION;
        ev.motion.windowID = SDL_GetWindowID(window);
        ev.motion.x = x;
        ev.motion.y = y;
        SDL_PushEvent(&ev);
        return "hovering " + std::to_string((int)x) + " " + std::to_string((int)y);
    }
    // wheel X Y N: N turns of the mouse wheel at that window pixel (negative: down, toward the end of a list)
    if (verb == "wheel") {
        float x = -1.0f, y = -1.0f;
        int n = 0;
        words >> x >> y >> n;
        if (x < 0.0f || y < 0.0f || n == 0) return "wheel needs X Y and a number of turns (negative: down)";
        for (int i = 0; i < std::abs(n); ++i) {
            SDL_Event ev{};
            ev.wheel.type = SDL_EVENT_MOUSE_WHEEL;
            ev.wheel.windowID = SDL_GetWindowID(window);
            ev.wheel.y = n > 0 ? 1.0f : -1.0f;
            ev.wheel.integer_y = n > 0 ? 1 : -1;
            ev.wheel.mouse_x = x;
            ev.wheel.mouse_y = y;
            SDL_PushEvent(&ev);
        }
        return "wheel " + std::to_string(n) + " at " + std::to_string((int)x) + " " + std::to_string((int)y);
    }
    // click X Y: a left press and release at that window pixel, through SDL's event queue like a real mouse, to try buttons.
    // rclick X Y: the same with the right button (a thing's menu, an order to walk)
    if (verb == "click" || verb == "rclick") {
        float x = -1.0f, y = -1.0f;
        words >> x >> y;
        if (x < 0.0f || y < 0.0f) return verb + " needs X Y in window pixels";
        const SDL_WindowID id = SDL_GetWindowID(window);
        SDL_Event ev{};
        ev.motion.type = SDL_EVENT_MOUSE_MOTION;
        ev.motion.windowID = id;
        ev.motion.x = x;
        ev.motion.y = y;
        SDL_PushEvent(&ev);
        for (const bool down : { true, false }) {
            ev = SDL_Event{};
            ev.button.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            ev.button.windowID = id;
            ev.button.button = verb == "rclick" ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
            ev.button.down = down;
            ev.button.clicks = 1;
            ev.button.x = x;
            ev.button.y = y;
            SDL_PushEvent(&ev);
        }
        return (verb == "rclick" ? "right-clicked " : "clicked ") + std::to_string((int)x) + " " + std::to_string((int)y);
    }
    // key <name>: a key pressed and let go in the game window, by its SDL name (M, Escape, F1, Space)
    if (verb == "key") {
        std::string name;
        words >> name;
        const SDL_Scancode sc = SDL_GetScancodeFromName(name.c_str());
        if (sc == SDL_SCANCODE_UNKNOWN) return "key needs an SDL key name (M, Escape, F1, Space)";
        const SDL_WindowID id = SDL_GetWindowID(window);
        for (const bool down : { true, false }) {
            SDL_Event ev{};
            ev.key.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            ev.key.windowID = id;
            ev.key.scancode = sc;
            ev.key.key = SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false);
            ev.key.mod = SDL_KMOD_NONE;
            ev.key.down = down;
            SDL_PushEvent(&ev);
        }
        return "pressed " + name;
    }
    // type <text>: the text typed into the game window, as a keyboard's text input comes (a field being typed in takes it)
    if (verb == "type") {
        static std::string typed;   // the event points at it until the game takes it, a frame later
        std::getline(words, typed);
        const size_t start = typed.find_first_not_of(' ');
        typed = start == std::string::npos ? std::string() : typed.substr(start);
        if (typed.empty()) return "type needs some text";
        SDL_Event ev{};
        ev.text.type = SDL_EVENT_TEXT_INPUT;
        ev.text.windowID = SDL_GetWindowID(window);
        ev.text.text = typed.c_str();
        SDL_PushEvent(&ev);
        return "typed " + typed;
    }
    if (verb == "shot") {
        std::string name;
        words >> name;
        if (name.empty()) name = "control";
        capture.name = name;
        screenshotPending = true;
        control.waiting = line;
        control.waitFrames = 0;
        return std::string();
    }
    if (verb == "look") {
        // The camera on a unit: by #id, or by name (the first standing one of that name). In the Debug Room it becomes a spot V steps
        // round; in a game the camera just goes there, close up
        std::string who;
        words >> who;
        ObjectId found = NO_OBJECT;
        for (ObjectId e : world.view<Entity, Transform>()) {
            const bool byId = !who.empty() && who[0] == '#' && std::to_string((unsigned)e) == who.substr(1);
            if (byId || nameOf(world, e) == who) {
                found = e;
                if (byId || !outCold(world, e)) break;
            }
        }
        if (found == NO_OBJECT) return "nobody called '" + who + "'";
        const Transform* at = world.get<Transform>(found);
        if (needRoom()) {
            debugRoom.spots.push_back({ "unit", at->x, at->z, 10.0f });
            lookAtDebugSpot((int)debugRoom.spots.size() - 1);
        } else if (screen == Screen::Playing) {
            followUnit = NO_OBJECT;
            cam.focusX = at->x;
            cam.focusZ = at->z;
            cam.focusY = terrain.heightAt(at->x, at->z);
            cam.distance = 10.0f;
            cam.pitch = 0.75f;
            cam.yaw = 0.8f;
            cam.clampState();
            play::session.floorLevel = storeyOf(world, found);
            cameraLeash.lookHeld = true;   // or the leash would glide it back to the player's own (camera_limit.h)
            cameraLeash.lookX = cam.focusX;
            cameraLeash.lookZ = cam.focusZ;
        } else {
            return "no game open";
        }
        return "looking at " + nameOf(world, found) + " #" + std::to_string((unsigned)found);
    }
    if (verb == "lookat") {
        // lookat <x> <z> [distance] [pitch] [yaw]: the camera on a tile (in a game, pitch and yaw in radians tilt and turn it). In the Debug Room, as a spot V steps round (on a building, its floors over
        // the one looked at are cut away, as in a game); in a game the camera just goes there, as look's does
        float x = 0.0f, z = 0.0f, distance = 20.0f;
        if (!(words >> x >> z)) return "usage: lookat <x> <z> [distance]";
        float pitch = 0.75f, yaw = 0.8f;
        words >> distance >> pitch >> yaw;
        distance = std::clamp(distance, 4.0f, 200.0f);
        if (needRoom()) {
            debugRoom.spots.push_back({ "tile", x, z, distance });
            lookAtDebugSpot((int)debugRoom.spots.size() - 1);
        } else if (screen == Screen::Playing) {
            followUnit = NO_OBJECT;
            cam.focusX = x;
            cam.focusZ = z;
            cam.focusY = terrain.heightAt(x, z);
            cam.distance = distance;
            cam.pitch = pitch;
            cam.yaw = yaw;
            cam.clampState();
            cameraLeash.lookHeld = true;
            cameraLeash.lookX = cam.focusX;
            cameraLeash.lookZ = cam.focusZ;
        } else {
            return "no game open";
        }
        return "looking at " + std::to_string((int)std::floor(x)) + "," + std::to_string((int)std::floor(z));
    }
    // The Custom scene's commands (app_debug_custom.cpp): put, give, say and label work in a game too
    if (verb == "put" || verb == "say" || verb == "label" || verb == "custom" || isWorldVerb(verb)) return customCommand(line);
    if (verb == "debugview") {   // debugview [open|close|off|<switch> [on|off]]: the F4 menu (app_debug_view.cpp)
        std::string what, value;
        words >> what >> value;
        return debugViewCommand(what, value);
    }
    if (verb == "help") {   // help [command|group]: every command by group, or one's syntax (app_console_cmds.cpp)
        std::string topic;
        words >> topic;
        return consoleHelp(topic);
    }
    if (!needRoom()) return "open a Debug Room scene first (room <scene>)";
    if (verb == "siege") {
        std::string what, value;
        words >> what >> value;
        return siegeCommand(what, value);
    }
    if (verb == "sanity") return sanityReport();
    if (verb == "events") {
        int n = 30;
        words >> n;
        return siegeEvents(std::max(1, n));
    }
    if (verb == "start") {
        startDebugRun();
        return debugRoom.live ? "running" : "this scene does not run (only Combat does)";
    }
    if (verb == "pause") {
        debugRoom.running = false;
        return "paused";
    }
    if (verb == "reset") {
        buildDebugScene(debugRoom.scene, debugRoom.variant);
        return debugRoomReport();
    }
    if (verb == "speed") {
        std::string word;
        words >> word;
        if (word == "auto") {
            debugRoom.autoSpeed = true;
            return "speed auto (Siege: fast while quiet, x1 otherwise)";
        }
        debugRoom.autoSpeed = false;
        debugRoom.speed = std::clamp(std::atoi(word.c_str()), 1, 16);
        return "speed x" + std::to_string(debugRoom.speed);
    }
    if (verb == "tour") {
        std::string word;
        words >> word;
        const int mode = word == "units" ? 1 : word == "both" ? 2 : 0;
        siegeSetTour(mode);
        return "camera tour: " + std::string(mode == 0 ? "altars" : mode == 1 ? "units" : "both");
    }
    if (verb == "run") {
        double seconds = 30.0;
        words >> seconds;
        if (!debugRoom.live) return "this scene does not run (only Combat does)";
        debugRoom.runUntil = debugRoom.liveSeconds + std::max(0.1, seconds);
        startDebugRun();
        control.waiting = line;
        return std::string();
    }
    if (verb == "report") return debugRoomReport();
    if (verb == "scores") {
        int n = 10;
        words >> n;
        return debugScoresReport(std::max(0, n));
    }
    if (verb == "replay") {
        // The same fight again from the start, the same in every step (the same seed), run to that time and paused
        double seconds = 30.0;
        words >> seconds;
        if (!debugRoom.live) return "this scene does not run (only Combat does)";
        buildDebugScene(debugRoom.scene, debugRoom.variant);
        debugRoom.runUntil = std::max(0.1, seconds);
        startDebugRun();
        control.waiting = line;
        return std::string();
    }
    if (verb == "history") {
        double every = 30.0;
        words >> every;
        return debugHistoryReport(every);
    }
    if (verb == "idle") {
        int n = 8;
        words >> n;
        return debugIdleReport(std::max(0, n), control.dir + "/idle.txt");
    }
    if (verb == "assist") {
        std::string on;
        words >> on;
        debugRoom.assist = on != "off";
        return debugRoom.assist ? "assist on: idle fighters of every side are sent at the nearest foe"
                                : "assist off: the NPC factions are left to the game's own AI (yours are still sent on)";
    }
    if (verb == "units") {
        // Every unit and beast: its side, health, where it is, whom it is fighting and how far off, and its orders
        std::string out;
        char row[320];
        for (ObjectId e : world.view<Entity, Transform>()) {
            const Transform* at = world.get<Transform>(e);
            const Needs* n = world.get<Needs>(e);
            const Combat* c = world.get<Combat>(e);
            const ObjectId foe = c ? c->target : NO_OBJECT;
            const char* state = world.has<Corpse>(e) ? "dead" : world.has<Unconscious>(e) ? "downed" : "up";
            std::string foeText = "none";
            if (foe != NO_OBJECT && world.has<Entity>(foe)) {
                std::snprintf(row, sizeof row, "%s at %.1f%s", nameOf(world, foe).c_str(), flatGap(world, e, foe),
                              canStrike(world, e, foe) ? "" : " (can't strike)");
                foeText = row;
            }
            std::string orders;
            if (world.has<AttackOrder>(e)) orders += " attack-order";
            if (world.has<Commandable>(e)) orders += " yours";
            if (isPassive(world, e)) orders += " passive";
            if (world.has<Fortified>(e)) orders += " guard";
            else if (world.has<Citizen>(e)) orders += " citizen";
            if (world.has<Sheltering>(e)) orders += " hiding";
            if (world.has<GroundSleep>(e)) orders += " ground-sleep";
            if (const Occupying* oc = world.get<Occupying>(e); oc && world.has<Prop>(oc->prop) && isBed(world.get<Prop>(oc->prop)->kind)) orders += " in-bed";
            std::snprintf(row, sizeof row, "%s #%u [%s] %s hp %d/%d at (%.1f, %.1f), fighting %s%s\n", nameOf(world, e).c_str(), (unsigned)e,
                          factionName(factionOf(world, e)).c_str(), state, n ? n->hp : 0, n ? n->maxHp : 0, at->x, at->z,
                          foeText.c_str(), orders.c_str());
            out += row;
        }
        if (!out.empty()) out.pop_back();
        return out;
    }
    if (verb == "view") {
        int n = 1;
        words >> n;
        lookAtDebugSpot(n - 1);
        return "view " + std::to_string(debugRoom.spot + 1) + " of " + std::to_string(debugRoom.spots.size()) + ": " +
               (debugRoom.spots.empty() ? std::string() : debugRoom.spots[(size_t)debugRoom.spot].name);
    }
    if (verb == "menus") {
        std::string on;
        words >> on;
        debugRoom.hideMenus = on != "on";
        return debugRoom.hideMenus ? "menus hidden" : "menus shown";
    }
    return "unknown command '" + verb + "'";
}
