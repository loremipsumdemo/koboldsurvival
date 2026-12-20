#include "app.h"
#include <algorithm>
#include <map>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include "airship.h"
#include "build.h"
#include "build_plan.h"
#include "building.h"
#include "building_designs.h"
#include "calendar.h"
#include "chunk_source.h"
#include "combat.h"
#include "equip.h"
#include "factions.h"
#include "hostility.h"
#include "inventory.h"
#include "game_tables.h"
#include "geometry.h"
#include "items.h"
#include "light.h"
#include "mobs.h"
#include "spatial.h"
#include "selection.h"
#include "stats.h"
#include "systems.h"
#include "systems_internal.h"

using namespace play;

// The Debug Room: test scenes for looking at the game's graphics quickly, opened from the title screen.
//
// Each scene is flat ground (no water, no hills). The game does not run there: nothing moves, works, fights, eats or
// grows, and no time passes unless the panel's Run Clock is on, so whatever is being looked at stays as it was put.
// Things are set out to fill one camera view each, edge to edge, all big enough to judge (viewRows, setOut), so a few
// pictures show everything. The panel (top left) switches to any other scene, sets the hour, runs the clock, hides the
// menus, and leaves. Esc leaves too, Page Up and Page Down move the hour by one, and F1 hides or shows the menus (a click
// shows them again). Next View (V, Shift+V back) moves the camera round the scene's views. The camera, selection and the
// HUD work as in a game.
//
// The scenes:
//  - Every Object: one of every prop (but the pieces of buildings, which are in Buildings); the units and every beast;
//    one of every item on the ground; a view each.
//  - Light Test: at night, everything that gives light at every distance from each other in one view: a Campfire with
//    units round it, every fire prop, Standing Torches, units with and without torches, and small props between them
//    (28 lights, just under MAX_POINT_LIGHTS); and a view of a building with Wall Torches and a unit lit by the moon alone.
//  - Characters: every beast and twelve units, half of them holding torches, at noon, to see models, skins and poses.
//  - Buildings: every saved Building Blueprint built finished, with Wall Torches on their outer walls.
//
// A new scene: add it to DebugScene and DEBUG_SCENE_KEYS, give it a language key, and set it out in buildDebugScene with setOut.
// KOBOLD_CAPTURE=<scene key> takes pictures of a scene (app_capture.cpp). Documented in docs/debug-room.md.

int siegeSetUpCount();   // app_debug_siege.cpp
int siegeTourMode();
const char* siegeSetUpKey(int i);
const char* siegeSetUpLabel(int i);

namespace {
// Rows across the picture, each a step further back on the ground than the last, with as many things in each as fit
// `step` apart along it from margin to margin. A level line across the picture is a straight line on flat ground, and
// rows further back cover more ground, so they hold more: the whole picture fills, edge to edge, at full density, with
// the same even margin on every side (and room at the top for things `tall` high). Returned as offsets from the
// focus, nearest the middle of the picture first.
std::vector<std::pair<float, float>> viewRows(const Camera& cam, const Terrain& terrain, int W, int H, float step, float tall) {
    const float margin = (float)H * 0.04f;
    const Mat4 vp = cam.viewProj((float)W / (float)std::max(1, H));
    auto groundAt = [&](float sx, float sy) { return pickGround(cam, terrain, sx, sy, W, H); };
    struct Place { float dx, dz, onScreen; };
    std::vector<Place> places;
    // The nearest row stands half a step in from the bottom margin
    float sy = (float)H - margin;
    auto base = groundAt((float)W * 0.5f, sy);
    if (!base) return {};
    auto backBy = [&](float fromY, const std::pair<float, float>& from, float dist) -> float {
        // The picture row whose middle is `dist` further back on the ground than `from` (or -1 past the horizon)
        float lo = 0.0f, hi = fromY;
        if (const auto far = groundAt((float)W * 0.5f, lo); far && std::hypot(far->first - from.first, far->second - from.second) < dist) return -1.0f;
        for (int i = 0; i < 24; ++i) {
            const float mid = (lo + hi) * 0.5f;
            const auto g = groundAt((float)W * 0.5f, mid);
            if (g && std::hypot(g->first - from.first, g->second - from.second) >= dist) lo = mid;
            else hi = mid;
        }
        return lo;
    };
    sy = backBy(sy, *base, step * 0.5f);
    for (int row = 0; row < 200 && sy > 0.0f; ++row) {
        const auto mid = groundAt((float)W * 0.5f, sy);
        const auto l = groundAt(margin, sy), r = groundAt((float)W - margin, sy);
        if (!mid || !l || !r) break;
        // Stop at the row whose things would reach above the top margin
        float hx = 0.0f, hy = 0.0f;
        if (!worldToScreen(vp, mid->first, cam.focusY + tall, mid->second, W, H, hx, hy) || hy < margin) break;
        const float len = std::hypot(r->first - l->first, r->second - l->second);
        const int n = std::max(1, (int)std::floor(len / step));   // n places, each in the middle of a step-wide share
        for (int k = 0; k < n; ++k) {
            const float u = ((float)k + 0.5f) / (float)n;
            const float x = l->first + (r->first - l->first) * u, z = l->second + (r->second - l->second) * u;
            float px = 0.0f, py = 0.0f;
            worldToScreen(vp, x, cam.focusY, z, W, H, px, py);
            const float ex = px / (float)W - 0.5f, ey = py / (float)H - 0.5f;
            places.push_back({ x - cam.focusX, z - cam.focusZ, ex * ex + ey * ey });
        }
        sy = backBy(sy, *mid, step);
    }
    std::stable_sort(places.begin(), places.end(), [](const Place& a, const Place& b) { return a.onScreen < b.onScreen; });
    std::vector<std::pair<float, float>> out;
    for (const Place& p : places) out.push_back({ p.dx, p.dz });
    return out;
}
// A name as it can stand in a file name: lower case, with anything but letters and digits made an underscore
std::string fileKey(const std::string& s) {
    std::string out;
    for (char c : s) out += std::isalnum((unsigned char)c) ? (char)std::tolower((unsigned char)c) : '_';
    return out;
}

enum class DebugScene { Objects, Light, Characters, Buildings, Combat, Siege, Tests, Dialogue, Custom, Dungeon, Count };
constexpr int DEBUG_SCENE_COUNT = (int)DebugScene::Count;
constexpr const char* DEBUG_SCENE_KEYS[DEBUG_SCENE_COUNT] = { "objects", "light", "characters", "buildings", "combat", "siege", "tests", "dialogue", "custom", "dungeon" };
constexpr const char* DEBUG_SCENE_LABELS[DEBUG_SCENE_COUNT] = { "UILABEL_DEBUG_SCENE_OBJECTS", "UILABEL_DEBUG_SCENE_LIGHT",
                                                                "UILABEL_DEBUG_SCENE_CHARACTERS", "UILABEL_DEBUG_SCENE_BUILDINGS",
                                                                "UILABEL_DEBUG_SCENE_COMBAT", "UILABEL_DEBUG_SCENE_SIEGE",
                                                                "UILABEL_DEBUG_SCENE_TESTS", "UILABEL_DEBUG_SCENE_DIALOGUE",
                                                                "UILABEL_DEBUG_SCENE_CUSTOM", "UILABEL_DEBUG_SCENE_DUNGEON" };
// The scenes that run the game (Start, Pause, Reset, Speed) rather than stand still
bool sceneIsLive(int scene) {
    return scene == (int)DebugScene::Combat || scene == (int)DebugScene::Siege || scene == (int)DebugScene::Tests || scene == (int)DebugScene::Dialogue ||
           scene == (int)DebugScene::Custom || scene == (int)DebugScene::Dungeon;
}
// The Custom scene's set-ups: the playground (two camps, units, a Wheelbarrow, trees and boulders), or flat ground with nothing on it
constexpr int CUSTOM_SETUPS = 2;
constexpr const char* CUSTOM_SETUP_KEYS[CUSTOM_SETUPS] = { "playground", "blank" };
constexpr const char* CUSTOM_SETUP_LABELS[CUSTOM_SETUPS] = { "UILABEL_DEBUG_CUSTOM_PLAYGROUND", "UILABEL_DEBUG_CUSTOM_BLANK" };
// The Dungeon scene's set-ups (dungeon.h DungeonPieceSet): pairs of rooms, three- and four-way meetings, the special rooms and parts
constexpr int DUNGEON_SETUPS = 3;
constexpr const char* DUNGEON_SETUP_KEYS[DUNGEON_SETUPS] = { "pairs", "crossings", "special" };
constexpr const char* DUNGEON_SETUP_LABELS[DUNGEON_SETUPS] = { "UILABEL_DEBUG_DUNGEON_PAIRS", "UILABEL_DEBUG_DUNGEON_CROSSINGS", "UILABEL_DEBUG_DUNGEON_SPECIAL" };
// The Dialogue scene's set-ups: every event's lines (both versions) between NPC factions, the same with you as one side, every Story Mode
// line, and the events again marked (Replay). Start plays them through the diplomat banner; Speed hurries it.
enum class DialogueSetUp { Events, You, Story, Replay, Count };
constexpr int DIALOGUE_SETUPS = (int)DialogueSetUp::Count;
constexpr const char* DIALOGUE_SETUP_KEYS[DIALOGUE_SETUPS] = { "events", "you", "story", "replay" };
constexpr const char* DIALOGUE_SETUP_LABELS[DIALOGUE_SETUPS] = { "UILABEL_DEBUG_DIALOGUE_EVENTS", "UILABEL_DEBUG_DIALOGUE_YOU",
                                                                 "UILABEL_DEBUG_DIALOGUE_STORY", "UILABEL_DEBUG_DIALOGUE_REPLAY" };
// The Combat scene's set-ups: your squad against an NPC faction's, against wild beasts, all three at once, and your
// squad with bows against an NPC faction's swords
enum class CombatSetUp { Squads, Beasts, ThreeSides, Bows, War, Count };
constexpr int COMBAT_SETUPS = (int)CombatSetUp::Count;
constexpr const char* COMBAT_SETUP_KEYS[COMBAT_SETUPS] = { "squads", "beasts", "three", "bows", "war" };
constexpr const char* COMBAT_SETUP_LABELS[COMBAT_SETUPS] = { "UILABEL_DEBUG_COMBAT_SQUADS", "UILABEL_DEBUG_COMBAT_BEASTS",
                                                             "UILABEL_DEBUG_COMBAT_THREE", "UILABEL_DEBUG_COMBAT_BOWS",
                                                             "UILABEL_DEBUG_COMBAT_WAR" };
// Each live scene's set-ups (Siege's are in app_debug_siege.cpp)
constexpr int MOST_SET_UPS = 6;
int setUpCount(int scene) {
    if (scene == (int)DebugScene::Combat) return COMBAT_SETUPS;
    if (scene == (int)DebugScene::Siege) return siegeSetUpCount();
    if (scene == (int)DebugScene::Dialogue) return DIALOGUE_SETUPS;
    if (scene == (int)DebugScene::Custom) return CUSTOM_SETUPS;
    if (scene == (int)DebugScene::Dungeon) return DUNGEON_SETUPS;
    return 0;
}
const char* setUpKey(int scene, int i) {
    if (scene == (int)DebugScene::Siege) return siegeSetUpKey(i);
    if (scene == (int)DebugScene::Dialogue) return DIALOGUE_SETUP_KEYS[std::clamp(i, 0, DIALOGUE_SETUPS - 1)];
    if (scene == (int)DebugScene::Custom) return CUSTOM_SETUP_KEYS[std::clamp(i, 0, CUSTOM_SETUPS - 1)];
    if (scene == (int)DebugScene::Dungeon) return DUNGEON_SETUP_KEYS[std::clamp(i, 0, DUNGEON_SETUPS - 1)];
    return scene == (int)DebugScene::Combat ? COMBAT_SETUP_KEYS[std::clamp(i, 0, COMBAT_SETUPS - 1)] : "";
}
const char* setUpLabel(int scene, int i) {
    if (scene == (int)DebugScene::Siege) return siegeSetUpLabel(i);
    if (scene == (int)DebugScene::Dialogue) return DIALOGUE_SETUP_LABELS[std::clamp(i, 0, DIALOGUE_SETUPS - 1)];
    if (scene == (int)DebugScene::Custom) return CUSTOM_SETUP_LABELS[std::clamp(i, 0, CUSTOM_SETUPS - 1)];
    if (scene == (int)DebugScene::Dungeon) return DUNGEON_SETUP_LABELS[std::clamp(i, 0, DUNGEON_SETUPS - 1)];
    return COMBAT_SETUP_LABELS[std::clamp(i, 0, COMBAT_SETUPS - 1)];
}
// War: this many units for every faction, yours and each NPC faction (a stress test; KOBOLD_WAR_UNITS sets another number)
constexpr int WAR_UNITS = 64;
constexpr int PALETTE_SLOTS = 16;   // the colored factions on the loop (factions.h)
constexpr int DEBUG_SPEEDS[4] = { 1, 2, 4, 8 };
constexpr float DEBUG_CAGE_RING = 16.0f;   // tiles from the arena's middle to its ring of cages
// The idle recorder: a fighter is idle while it neither moves (under IDLE_STILL_SPEED) nor strikes (a standing target
// within its reach); past IDLE_FLAG_SECONDS with a foe still standing, the case is recorded with why it seems to stand
struct IdleTrack {
    float x = 0.0f, z = 0.0f;
    double idle = 0.0;
    bool logged = false;
    size_t episode = 0;
};
struct IdleCase {
    std::string who, side, reason, detail;
    ObjectId id = NO_OBJECT;
    bool yours = false, beast = false;
    double at = 0.0, lasted = 0.0;
};
constexpr double IDLE_FLAG_SECONDS = 1.0;
constexpr float IDLE_STILL_SPEED = 0.2f;    // tiles a game second
constexpr size_t IDLE_MOST_CASES = 20000;
constexpr double IDLE_FAIL_SECONDS = 10.0;   // idle this long with a foe left: the AI test fails
std::map<ObjectId, IdleTrack> idleTracks;
std::vector<IdleCase> idleCases;
double idleSampled = 0.0;
constexpr double IDLE_SAMPLE_SECONDS = 0.25;   // the recorder looks this often (game time), the same at any speed
constexpr double END_QUIET_SECONDS = 10.0;
int activeSides = 99;
double fewActiveSince = -1.0;
std::string decidedHow;
// Each fighter's results, for the scores: knockouts it dealt, when it went down, and its idle game seconds
struct UnitScore {
    std::string name;
    int faction = -1;
    int kos = 0;
    double downAt = -1.0;
    double idleSeconds = 0.0;
};
std::map<ObjectId, UnitScore> unitScores;
// The fight's history for the charts: each side (in debugRoom.sides order) standing and active, a sample a game second
struct FightSample {
    float t = 0.0f;
    float fps = 0.0f;   // frames a real second since the sample before
    int allActive = 0, allIdle = 0, allTasked = 0;   // all sides: units active, idle (over a second), and active with a target or an order
    std::vector<int> standing, active;
};
std::vector<FightSample> fightHistory;
double nextHistoryAt = 0.0;
constexpr double HISTORY_EVERY_SECONDS = 1.0;
constexpr size_t CHART_MOST_POINTS = 60;   // each segment is a draw, so more points cost frames
// Frames drawn, counted for each sample's frame rate
long long framesSeen = 0, framesAtSample = 0;
Uint64 sampleTicks = 0;
constexpr float SMOOTH_FPS = 59.5f;   // at or over this, the game counts as running at 60 frames a second

// The first sample back at 60 frames a second after the frame rate first fell under it; -1 if it never fell, or never came back
int fpsBackAt() {
    bool fell = false;
    for (size_t n = 0; n < fightHistory.size(); ++n) {
        const float fps = fightHistory[n].fps;
        if (fps <= 0.0f) continue;   // no frame rate measured yet
        if (fps < SMOOTH_FPS) fell = true;
        else if (fell) return (int)n;
    }
    return -1;
}   // a line is drawn through at most this many samples

constexpr int DEBUG_ROOM_AREA = 512;               // tiles each way
constexpr int DEBUG_CATALOG_X = 24, DEBUG_CATALOG_Z = 200;   // the Buildings scene's building catalog: its corner, south of the saved plans
constexpr float DEBUG_BUILDINGS_REACH = DEBUG_ROOM_AREA * 1.25f;   // the Buildings scene's claim: the whole room, from its Altar on the west side
constexpr float DEBUG_VIEW_PITCH = 0.75f;   // the spots are seen from this far above level (radians)
constexpr double DEBUG_ROOM_HOUR_SECONDS = 4.0;    // real seconds a game hour takes while the clock runs

struct HourPreset {
    const char* key;
    float hour;
};
constexpr HourPreset HOUR_PRESETS[4] = { { "UILABEL_DEBUG_DAWN", 6.2f }, { "UILABEL_DEBUG_NOON", 12.0f },
                                         { "UILABEL_DEBUG_DUSK", 18.6f }, { "UILABEL_DEBUG_NIGHT", 23.0f } };

// The scene list shows this many rows and scrolls the rest, so more scenes never push the controls off the screen
constexpr int DEBUG_SCENE_ROWS = 4;
constexpr float DEBUG_HELP_ROWS = 6.0f;        // the help text's wrapped lines need this much
constexpr float DEBUG_LIVE_HELP_ROWS = 2.2f;   // a live scene's shorter help (its keys only), leaving room for the side lines

struct DebugRoomLayout {
    Rect panel, title, fold, helpButton;
    // Sections, each under a heading: the scenes; a live scene's fight; time and view (it folds); then Exit and the help
    Rect sceneHead, fightHead, timeHead;
    Rect scenes[DEBUG_SCENE_COUNT];   // empty for a scene scrolled out of the list
    Rect sceneList;                   // the list's box, for the wheel and its bar
    Rect hourDown, hourBox, hourUp;   // these, the presets, Run Clock, Next View and Hide Menus are empty while it is folded
    Rect presets[4];
    Rect runClock, nextView, hideMenus, follow, exit, help;   // follow: the camera to a random unit, another each press (U)
    // A live scene's: its set-ups, Start or Pause, Reset, Speed, and a line for each side and one for the time
    Rect setUps[MOST_SET_UPS];
    int setUpCount = 0;
    Rect startPause, reset, speed;
    Rect tour[3];   // the Siege's camera tour: Altars, units, both
    bool tourRow = false;
    Rect status;
    int statusShown = 0;   // side lines that fit (the time line is always shown under them)
    bool live = false;
};

DebugRoomLayout layoutDebugRoom(int W, int H, const App::DebugRoom& d) {
    (void)W;
    const float s = uiScaleFor((float)H);
    const float pad = 8.0f * s, row = 26.0f * s, gap = 4.0f * s, w = 250.0f * s, head = 20.0f * s, lineH = row * 0.8f;
    const int statusLines = d.live ? (int)d.sides.size() + 1 : 0;
    DebugRoomLayout L;
    float y = 10.0f * s + pad;
    const float x = 10.0f * s + pad, inner = w - 2.0f * pad;
    layoutTitleClose(Rect{ 10.0f * s, 10.0f * s, w, 0.0f }, pad, row, L.title, L.fold);
    L.helpButton = Rect{ L.fold.x - L.fold.w - gap, L.fold.y, L.fold.w, L.fold.h };
    L.title.w = std::max(0.0f, L.helpButton.x - gap - L.title.x);
    y += row + gap;
    if (!d.folded) {
        L.sceneHead = Rect{ x, y, inner, head };
        y += head;
        const int shown = std::min(DEBUG_SCENE_COUNT, DEBUG_SCENE_ROWS);
        const float listW = DEBUG_SCENE_COUNT > shown ? inner - 8.0f * s : inner;   // room for the bar
        L.sceneList = Rect{ x, y, inner, (float)shown * (row + gap) - gap };
        for (int i = 0; i < DEBUG_SCENE_COUNT; ++i) {
            const int at = i - d.sceneScroll;
            L.scenes[i] = at >= 0 && at < shown ? Rect{ x, y + (float)at * (row + gap), listW, row } : Rect{};
        }
        y += (float)shown * (row + gap) + gap;
        // What comes under the fight section, so the side lines take only the room left
        const float timeRows = d.timeOpen ? 4.0f : 0.0f;
        const float helpH = d.helpOpen ? row * (d.live ? DEBUG_LIVE_HELP_ROWS : DEBUG_HELP_ROWS) : 0.0f;
        const float below = head + timeRows * (row + gap) + (row + gap) + helpH + pad + 40.0f * s;   // and clear of the FPS line
        if (d.live) {
            L.live = true;
            L.fightHead = Rect{ x, y, inner, head };
            y += head;
            const float hw = (inner - gap) * 0.5f;
            L.setUpCount = std::min(MOST_SET_UPS, setUpCount(d.scene));
            for (int i = 0; i < L.setUpCount; ++i) L.setUps[i] = Rect{ x + (float)(i % 2) * (hw + gap), y + (float)(i / 2) * (row + gap), hw, row };
            y += (float)((L.setUpCount + 1) / 2) * (row + gap);
            const float tw = (inner - 2.0f * gap) / 3.0f;
            L.startPause = Rect{ x, y, tw, row };
            L.reset = Rect{ x + tw + gap, y, tw, row };
            L.speed = Rect{ x + 2.0f * (tw + gap), y, tw, row };
            y += row + gap;
            if (d.scene == (int)DebugScene::Siege) {
                L.tourRow = true;
                for (int i = 0; i < 3; ++i) L.tour[i] = Rect{ x + (float)i * (tw + gap), y, tw, row };
                y += row + gap;
            }
            // As many side lines as fit; the rest scroll
            const int fit = std::max(2, (int)(((float)H - below - y) / lineH));
            const int lines = std::min(statusLines, fit);
            L.statusShown = std::max(0, lines - 1);
            L.status = Rect{ x, y, inner, (float)lines * lineH };
            y += L.status.h + gap;
        }
        L.timeHead = Rect{ x, y, inner, head };
        y += head;
        if (d.timeOpen) {
            L.hourDown = Rect{ x, y, row, row };
            L.hourBox = Rect{ x + row + gap, y, inner - 2.0f * (row + gap), row };
            L.hourUp = Rect{ x + inner - row, y, row, row };
            y += row + gap;
            const float pw = (inner - 3.0f * gap) / 4.0f;
            for (int i = 0; i < 4; ++i) L.presets[i] = Rect{ x + (float)i * (pw + gap), y, pw, row };
            y += row + gap;
            const float hw = (inner - gap) * 0.5f;
            L.runClock = Rect{ x, y, hw, row };
            L.nextView = Rect{ x + hw + gap, y, hw, row };
            y += row + gap;
            L.hideMenus = Rect{ x, y, inner, row };
            y += row + gap;
        }
        y += gap;
        const float fw = (inner - gap) * 0.62f;
        L.follow = Rect{ x, y, fw, row };
        L.exit = Rect{ x + fw + gap, y, inner - fw - gap, row };
        y += row;
        if (d.helpOpen) {
            y += gap;
            L.help = Rect{ x, y, inner, helpH };
            y += L.help.h;
        }
    }
    L.panel = Rect{ 10.0f * s, 10.0f * s, w, y + pad - 10.0f * s };
    return L;
}
void setHour(GameState& gs, double hour) {
    const double day = std::floor(gs.clockSeconds / SECONDS_PER_DAY);
    hour = std::fmod(std::fmod(hour, 24.0) + 24.0, 24.0);
    gs.clockSeconds = day * SECONDS_PER_DAY + hour * SECONDS_PER_HOUR;
}

double hourOf(const GameState& gs) { return std::fmod(gs.clockSeconds, SECONDS_PER_DAY) / SECONDS_PER_HOUR; }

// Every saved Building Blueprint, or none if there are none
const std::vector<BuildPlan>& plans() { return planLibrary(); }

// A unit (not an animal, not out cold) other than `now`, picked at random, for the camera to follow; NO_OBJECT if there is none
ObjectId randomUnitToFollow(World& w, ObjectId now) {
    std::vector<ObjectId> all;
    for (ObjectId u : w.view<Entity, Transform>()) {
        if (u != now && !w.has<Mob>(u) && !w.has<GroundItem>(u) && !outCold(w, u)) all.push_back(u);
    }
    if (all.empty()) return NO_OBJECT;
    return all[(size_t)(SDL_GetTicksNS() / 1000) % all.size()];
}

// A Wall Torch on each outer side of the building in the box (corner x, z, w by d tiles) that has a bare wall there, every
// other tile, so the building is lit from outside
void hangWallTorches(World& w, const Terrain& t, int x, int z, int bw, int bd) {
    PropKind torch = PropKind::StandingTorch;
    if (!propKindNamed("WallTorch", torch)) return;
    const PropInfo& info = propInfo(torch);
    const float out = wallDecorOut(info);
    for (int tz = z; tz < z + bd; ++tz) {
        for (int tx = x; tx < x + bw; ++tx) {
            if (wallTileAt(w, tx, tz, 0) == NO_OBJECT) continue;
            for (int side = 0; side < 4; ++side) {
                const int fx = tx + SIDE_DX[side], fz = tz + SIDE_DZ[side];
                const bool outside = fx < x || fx >= x + bw || fz < z || fz >= z + bd;
                if (!outside || ((tx + tz) & 1) != 0 || !wallSideBare(w, tx, tz, 0, side)) continue;
                const float px = (float)tx + 0.5f + (float)SIDE_DX[side] * out, pz = (float)tz + 0.5f + (float)SIDE_DZ[side] * out;
                placeBuiltProp(w, t, torch, px, pz, (float)side * 1.5707963f);
            }
        }
    }
}

// The prop kinds a scene may put down by themselves: not the pieces of a building, which need a foundation or a wall
bool standsAlone(const PropInfo& i) {
    return !i.foundation && !i.onFoundation && !i.wallRule && !i.door && !i.ladder && !i.stairs && !i.upperFloor && !i.wallDecor;
}
}

void App::openDebugRoom(int scene, int variant) {
    resetDebugView();
    audio::stopTracks();
    resetPlayState();
    world = World{};
    terrain.open(flatChunkSource(DEBUG_ROOM_AREA));
    renderer.uploadTerrain(terrain);
    currentMap = MapChoice{};
    gs = GameState{};
    enterLevel();
    debugRoom = DebugRoom{};
    debugRoom.active = true;
    // The Information, Squad and Unit panels folded, out of the way of the scenes; as they were again when the room closes
    if (!foldsBeforeDebugRoom) foldsBeforeDebugRoom = std::array<bool, 3>{ combatCollapsed, squadCollapsed, !unitOpen };
    setFolded(PanelId::Info, true, winW, winH);
    setFolded(PanelId::Squad, true, winW, winH);
    setFolded(PanelId::Unit, true, winW, winH);
    buildDebugScene(scene, variant);
}

void App::buildDebugScene(int scene, int variant) {
    scene = std::clamp(scene, 0, DEBUG_SCENE_COUNT - 1);
    // A big scene (the Buildings scene's 64 catalog buildings) takes seconds to set out: past a second the loading bar shows
    SlowJob job(window, renderer, lang("LOADING_SCENE"));
    // Everything there goes; the room is set out again from nothing, from the same seed, so a live scene's run plays out
    // the same way each time
    rng.gen.seed(12345u + (unsigned)variant);
    world = World{};
    if (debugRoom.zoned) {   // a raid test's zones: the flat room again
        terrain.open(flatChunkSource(DEBUG_ROOM_AREA));
        renderer.uploadTerrain(terrain);
        debugRoom.zoned = false;
    }
    // The ground keeps what the last scene's buildings did to it (closed tiles, floor decks): opened again, so nothing of it stays
    for (int z = 0; z < DEBUG_ROOM_AREA; ++z) {
        for (int x = 0; x < DEBUG_ROOM_AREA; ++x) {
            terrain.setBlocked(x, z, false);
            terrain.setDeck(x, z, false);
            terrain.setSightBlock(x, z, 0.0f);
        }
    }
    enterLevel();
    gs = GameState{};
    simLeft = 0.0f;
    debugRoom.active = true;
    if (sceneIsLive(scene) != debugRoom.live || !debugRoom.active) debugRoom.timeOpen = !sceneIsLive(scene);   // a live scene starts with it folded
    debugRoom.live = sceneIsLive(scene);
    debugRoom.running = false;
    debugRoom.started = false;
    debugRoom.variant = std::clamp(variant, 0, std::max(0, setUpCount(scene) - 1));
    debugRoom.liveSeconds = 0.0;
    debugRoom.sides.clear();
    debugRoom.sideScroll = 0;
    debugRoom.decidedAt = -1.0;
    debugRoom.runUntil = -1.0;
    debugRoom.nextSeek = 0.0;
    idleTracks.clear();
    idleCases.clear();
    idleSampled = 0.0;
    fightHistory.clear();
    nextHistoryAt = 0.0;
    framesAtSample = framesSeen;
    sampleTicks = SDL_GetTicksNS();
    activeSides = 99;
    fewActiveSince = -1.0;
    decidedHow.clear();
    unitScores.clear();
    debugRoom.scene = scene;
    followUnit = NO_OBJECT;
    const float ox = 96.0f, oz = 96.0f;   // the middle of the scene, well in from the edge
    auto ground = [&](float x, float z) { return terrain.heightAt(x, z); };
    auto prop = [&](PropKind k, float x, float z, float yaw = 0.0f) { return placeBuiltProp(world, terrain, k, x, z, yaw); };
    auto unit = [&](float x, float z, bool torch) {
        const ObjectId u = spawnUnit(world, terrain, rng, FACTION_PLAYER, x, z);
        if (torch && u != NO_OBJECT) {
            if (Equipment* q = world.get<Equipment>(u)) q->items[GearSlot::MainHand] = itemTagged("torch");
        }
        return u;
    };
    debugRoom.spots.clear();
    debugRoom.spot = 0;
    auto spot = [&](const std::string& name, float x, float z, float distance) {
        debugRoom.spots.push_back(DebugRoom::Spot{ name, x, z, distance });
    };
    // What can be set out: a prop, a unit (with or without a torch), a beast, an item on the ground, or a saved Building
    // Blueprint (by its place in plans()), built finished with Wall Torches on its outer walls
    enum class Put { Prop, Unit, TorchUnit, Mob, Item, Plan };
    struct Thing { Put put; int id; };
    auto place = [&](const Thing& th, float x, float z) {
        switch (th.put) {
        case Put::Prop: prop((PropKind)th.id, x, z); break;
        case Put::Unit: unit(x, z, false); break;
        case Put::TorchUnit: unit(x, z, true); break;
        case Put::Mob: spawnMob(world, terrain, rng, (MobKind)th.id, mobFaction((MobKind)th.id), x, z); break;
        case Put::Item: spawnGroundItem(world, Transform{ x, ground(x, z), z }, th.id, 1); break;
        case Put::Plan: {
            const BuildPlan& p = plans()[(size_t)th.id];
            const int bx = (int)std::floor(x) - p.w / 2, bz = (int)std::floor(z) - p.d / 2;
            placePlanInstant(world, terrain, p, bx, bz, FACTION_PLAYER);
            hangWallTorches(world, terrain, bx, bz, p.w, p.d);
            break;
        }
        }
    };
    // Each view of a scene is a spot: the camera is put there first, the places it shows are worked out (viewRows), and
    // the things are set out in them from the middle of the picture out. What does not fit goes on to a new view
    // beside it, and so on. `tall` is how high the things are, so tall ones are kept clear of the top of the picture.
    float nextX = ox, nextZ = oz;
    // For checking the layout without pictures: during a picture run each view's numbers go to screenshots/layout_<scene>.txt: how many things, the empty margin
    // on each side of the picture, and how tall the smallest and largest thing stand on screen.
    const char* capturing = std::getenv("KOBOLD_CAPTURE");
    auto reportLayout = [&](const std::string& view, const std::vector<std::pair<float, float>>& slots, size_t used, float tall) {
        if (!capturing || used == 0) return;
        const int W = std::max(1, winW), H = std::max(1, winH);
        const Mat4 vp = cam.viewProj((float)W / (float)H);
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, hMin = 1e9f, hMax = 0.0f;
        for (size_t i = 0; i < used; ++i) {
            const float x = cam.focusX + slots[i].first, z = cam.focusZ + slots[i].second;
            float bx = 0.0f, by = 0.0f, tx = 0.0f, ty = 0.0f;
            if (!worldToScreen(vp, x, cam.focusY, z, W, H, bx, by) || !worldToScreen(vp, x, cam.focusY + tall, z, W, H, tx, ty)) continue;
            x0 = std::min(x0, bx);
            x1 = std::max(x1, bx);
            y0 = std::min(y0, ty);
            y1 = std::max(y1, by);
            hMin = std::min(hMin, by - ty);
            hMax = std::max(hMax, by - ty);
        }
        if (FILE* out = std::fopen((std::string("screenshots/layout_") + capturing + ".txt").c_str(), "a")) {
            std::fprintf(out, "%s: %d things, margin left %.0f right %.0f top %.0f bottom %.0f px, height on screen %.0f..%.0f px, camera %.1f\n",
                         view.c_str(), (int)used, x0, (float)W - x1, y0, (float)H - y1, hMin, hMax, cam.distance);
            std::fclose(out);
        }
    };
    // head things keep their places in the middle (a Light Test's centre); after them the biggest go first, so they
    // land near the middle of the picture, clear of its edges, and small things fill in round them.
    auto bigness = [](const Thing& th) {
        if (th.put == Put::Plan) return (float)(plans()[(size_t)th.id].w * plans()[(size_t)th.id].d);
        if (th.put != Put::Prop) return 0.0f;
        const PropInfo& info = propInfo((PropKind)th.id);
        return (float)std::max(info.tilesW, info.tilesD) + info.size + (info.tower ? 6.0f : 0.0f);
    };
    auto setOut = [&](const std::string& name, std::vector<Thing> things, float step, float distance, float tall, size_t head = 1) {   // distance: the farthest view
        head = std::min(head, things.size());
        std::stable_sort(things.begin() + (std::ptrdiff_t)head, things.end(), [&](const Thing& a, const Thing& b) { return bigness(a) > bigness(b); });
        size_t next = 0, placedFrom = 0;
        for (int part = 0; next < things.size(); ++part) {
            cam.focusX = nextX;
            cam.focusZ = nextZ;
            cam.focusY = ground(nextX, nextZ);
            cam.pitch = DEBUG_VIEW_PITCH;
            cam.yaw = 0.8f;
            // The nearest camera, up to `distance`, whose view has room for all that is left: the fewer things, the
            // closer the view and the more detail. With too many for one view, the farthest is used and the rest go on.
            std::vector<std::pair<float, float>> slots;
            float used = distance;
            for (float d = std::min(8.0f, distance); ; d = std::min(distance, d + 1.0f)) {
                cam.distance = d;
                slots = viewRows(cam, terrain, std::max(1, winW), std::max(1, winH), step, tall);
                used = d;
                if (slots.size() >= things.size() - next || d >= distance) break;
            }
            distance = std::max(distance, used);
            if (slots.empty()) break;
            for (const auto& [dx, dz] : slots) {
                if (next >= things.size()) break;
                place(things[next++], nextX + dx, nextZ + dz);
            }
            const size_t from = placedFrom;
            placedFrom = next;
            spot(part == 0 ? name : name + "_" + std::to_string(part + 1), nextX, nextZ, used);
            reportLayout(debugRoom.spots.back().name, slots, std::min(slots.size(), next - from), tall);
            // The next view well clear of this one, on a new row when the room runs out
            nextX += distance * 3.0f;
            if (nextX > (float)DEBUG_ROOM_AREA - distance * 1.5f) {
                nextX = ox;
                nextZ += distance * 3.0f;
            }
        }
    };
    double hour = 12.0;
    switch ((DebugScene)scene) {
    case DebugScene::Objects: {
        // Every prop (but building pieces and wall decorations), then the units and every beast, then every item
        std::vector<Thing> props;
        int widest = 1;
        for (int k = 0; k < propKindCount(); ++k) {
            const PropInfo& info = propInfo((PropKind)k);
            if (!standsAlone(info)) continue;
            props.push_back({ Put::Prop, k });
            widest = std::max({ widest, info.tilesW, info.tilesD });
        }
        setOut("props", props, std::min(6.0f, (float)widest + 1.0f), 26.0f, 3.0f);
        std::vector<Thing> beings;
        for (int i = 0; i < 5; ++i) beings.push_back({ i == 4 ? Put::TorchUnit : Put::Unit, 0 });
        for (int k = 1; k <= mobKindCount(); ++k) beings.push_back({ Put::Mob, k });
        setOut("characters", beings, 3.5f, 20.0f, 2.0f);
        std::vector<Thing> items;
        for (const ItemDef& d : itemDatabase()) items.push_back({ Put::Item, (int)d.id });
        setOut("items", items, 1.2f, 10.0f, 0.5f);
        break;
    }
    case DebugScene::Light: {
        hour = 23.0;
        // From the middle out: a Campfire, units round it with and without torches, every other prop with a fire, then
        // Standing Torches, units and Barrels, then every small prop with a light among them now and then, so lights and
        // lit things stand at every distance from each other. The lights are capped near the most the renderer lights at
        // once (MAX_POINT_LIGHTS): past that, only unlit things are set out.
        std::vector<Thing> things;
        things.push_back({ Put::Prop, (int)PropKind::Campfire });
        for (int i = 0; i < 4; ++i) things.push_back({ (i & 1) ? Put::Unit : Put::TorchUnit, 0 });
        size_t fireKinds = 0;
        for (int k = 0; k < propKindCount(); ++k) {
            const PropInfo& info = propInfo((PropKind)k);
            if (info.fire && standsAlone(info) && (PropKind)k != PropKind::Campfire) {
                things.push_back({ Put::Prop, k });
                ++fireKinds;
            }
        }
        for (int i = 0; i < 12; ++i) {
            const Thing pattern[4] = { { Put::Prop, (int)PropKind::StandingTorch }, { Put::TorchUnit, 0 }, { Put::Unit, 0 },
                                       { Put::Prop, (int)PropKind::Barrel } };
            things.push_back(pattern[i % 4]);
        }
        int n = 0;
        for (int k = 0; k < propKindCount(); ++k) {
            const PropInfo& info = propInfo((PropKind)k);
            // Only small props: big and tall ones (towers, the Airship) would stand in front of the lights. They are in Every Object.
            if (info.fire || !standsAlone(info) || bigness({ Put::Prop, k }) > 3.5f) continue;
            if (n % 7 == 3) things.push_back({ Put::Prop, (int)PropKind::StandingTorch });
            else if (n % 7 == 6) things.push_back({ Put::TorchUnit, 0 });
            else if (n % 3 == 1) things.push_back({ Put::Unit, 0 });
            things.push_back({ Put::Prop, k });
            ++n;
        }
        int lights = 0;
        std::vector<Thing> capped;
        for (const Thing& th : things) {
            const bool light = th.put == Put::TorchUnit || (th.put == Put::Prop && propInfo((PropKind)th.id).fire);
            if (light && lights >= 28) continue;
            lights += light ? 1 : 0;
            capped.push_back(th);
        }
        // The Campfire, the units round it and the other fires keep the middle
        setOut("rings", capped, 3.0f, 26.0f, 2.5f, 5 + fireKinds);
        // A view of its own: the smallest saved Building Blueprint with room for walls (3 by 3 or more), Wall Torches on
        // its outer walls, a unit with a torch by it, and well off from it a unit and a Boulder lit by the moon alone
        const BuildPlan* small = nullptr;
        for (const BuildPlan& p : plans()) {
            if (p.w >= 3 && p.d >= 3 && (!small || p.w * p.d < small->w * small->d)) small = &p;
        }
        if (small) {
            const int bx = (int)nextX - small->w / 2, bz = (int)nextZ - small->d / 2;
            placePlanInstant(world, terrain, *small, bx, bz, FACTION_PLAYER);
            hangWallTorches(world, terrain, bx, bz, small->w, small->d);
            unit((float)(bx + small->w + 2), nextZ, true);
            unit(nextX - (float)small->w - 8.0f, nextZ + 4.0f, false);
            prop(PropKind::Boulder, nextX - (float)small->w - 6.0f, nextZ + 5.0f);
            spot("walls", nextX, nextZ, 6.0f + (float)std::max(small->w, small->d) * 1.4f);
        }
        break;
    }
    case DebugScene::Characters: {
        // Twelve units, every other one with a torch, then every beast
        std::vector<Thing> beings;
        for (int i = 0; i < 12; ++i) beings.push_back({ (i & 1) ? Put::TorchUnit : Put::Unit, 0 });
        for (int k = 1; k <= mobKindCount(); ++k) beings.push_back({ Put::Mob, k });
        setOut("all", beings, 3.0f, 18.0f, 2.0f);
        break;
    }
    case DebugScene::Buildings: {
        // An Altar of yours west of everything, its claim grown over the whole scene, as in the Building Blueprints editor: foundations
        // go down only on your own claimed land
        const ObjectId altar = placeBuiltProp(world, terrain, PropKind::Altar, 12.5f, 150.5f, 0.0f, FACTION_PLAYER);
        if (altar != NO_OBJECT) world.add(altar, ClaimGrowth{ (int)((DEBUG_BUILDINGS_REACH - CLAIM_RADIUS) / CLAIM_GROWTH_STEP) + 1 });
        // Every saved Building Blueprint, as far apart as the widest, biggest in the middle; but the catalog's, which stand with the
        // rest of the catalog
        std::set<std::string> catalogNames;
        for (const CatalogBuilding& b : buildingCatalog()) catalogNames.insert(b.name);
        int widest = 4;
        std::vector<Thing> buildings;
        for (size_t i = 0; i < plans().size(); ++i) {
            if (catalogNames.count(plans()[i].name)) continue;
            widest = std::max({ widest, plans()[i].w, plans()[i].d });
            buildings.push_back({ Put::Plan, (int)i });
        }
        setOut("all", buildings, (float)widest + 3.0f, 90.0f, 4.0f, 0);
        // The building catalog (building_designs.h) south of them in rows, a purpose a row and a shape a column, each built finished (its
        // saved plan if there is one, else as the catalog makes it), and a view of each row
        const std::vector<CatalogBuilding>& catalog = buildingCatalog();
        const std::vector<std::pair<int, int>> corners = catalogLayout(DEBUG_CATALOG_X, DEBUG_CATALOG_Z);
        const size_t shapes = (size_t)BuildingShape::Count;
        for (size_t row = 0; row * shapes < catalog.size(); ++row) {
            int x0 = INT_MAX, x1 = INT_MIN, z0 = INT_MAX, z1 = INT_MIN;
            for (size_t k = row * shapes; k < std::min(catalog.size(), (row + 1) * shapes); ++k) {
                const BuildPlan* saved = nullptr;
                for (const BuildPlan& p : plans()) {
                    if (p.name == catalog[k].name) saved = &p;
                }
                job.step(0.1f + 0.8f * (float)k / (float)catalog.size());
                const BuildPlan plan = saved ? *saved : catalogPlan(catalog[k]);
                placePlanInstant(world, terrain, plan, corners[k].first, corners[k].second, FACTION_PLAYER);
                x0 = std::min(x0, corners[k].first), z0 = std::min(z0, corners[k].second);
                x1 = std::max(x1, corners[k].first + plan.w), z1 = std::max(z1, corners[k].second + plan.d);
            }
            spot("catalog_" + fileKey(catalog[row * shapes].purposeName), (float)(x0 + x1) * 0.5f, (float)(z0 + z1) * 0.5f,
                 std::max(30.0f, (float)(x1 - x0) * 0.6f));
        }
        break;
    }
    case DebugScene::Combat: {
        // Groups a few tiles apart on open ground. Yours are sent at the nearest foe when Start is first pressed (units
        // you command only strike what is next to them unless told to); an NPC faction's units and wild beasts pick their
        // own fights within AGGRO_RANGE.
        // The NPC faction most hostile to yours: the far side of the loop
        int npc = -1;
        for (const FactionDef& f : factions()) {
            if (f.id == FACTION_PLAYER || !factionCanClaim(f.id)) continue;
            if (npc < 0 || reputation(world, FACTION_PLAYER, f.id) < reputation(world, FACTION_PLAYER, npc)) npc = f.id;
        }
        // Every side fights every other, and every fighter starts the same: the strongest item each gear slot takes (by
        // attack plus defense), the starting stats, and full health. Only numbers and tactics then decide a fight.
        world.resource<EveryoneAtWar>().on = true;
        Equipment kit;
        for (int slot = 0; slot < GEAR_SLOTS; ++slot) {
            int best = 0, bestScore = -1;
            std::string why;
            for (const ItemDef& d : itemDatabase()) {
                const int score = d.attackValue + d.defenseValue;
                if (score > bestScore && canEquip(kit, d.id, slot, why)) {
                    best = d.id;
                    bestScore = score;
                }
            }
            kit.items[slot] = best;
        }
        auto arm = [&](ObjectId u, bool bow) {
            Equipment* q = world.get<Equipment>(u);
            if (!q) return;
            *q = kit;
            if (Stats* st = world.get<Stats>(u)) {
                *st = defaultStats();
                if (Needs* n = world.get<Needs>(u)) {
                    n->maxHp = maxHealthFor(*st);
                    n->hp = n->maxHp;
                    n->changed |= NEEDS_HP_CHANGED;
                }
            }
            if (bow) {
                q->items[GearSlot::MainHand] = itemTagged("bow_short");
                q->items[GearSlot::OffHand] = 0;
                if (Inventory* inv = world.get<Inventory>(u)) addToInventory(*inv, itemTagged("arrow"), 60);
            }
        };
        // A group of n round (cx, cz), 1.6 tiles apart, two rows deep
        auto group = [&](int n, float cx, float cz, auto&& make) {
            for (int i = 0; i < n; ++i) make(cx + ((float)(i / 2) - (float)(n / 2 - 1) * 0.5f) * 1.6f, cz + ((i & 1) ? 0.8f : -0.8f));
        };
        auto squad = [&](int faction, int n, float cx, float cz, bool bows) {
            group(n, cx, cz, [&](float x, float z) {
                const ObjectId u = spawnUnit(world, terrain, rng, faction, x, z);
                if (u != NO_OBJECT) arm(u, bows);
            });
            debugRoom.sides.push_back({ faction, factionName(faction), n });
        };
        auto beasts = [&](float cx, float cz) {
            group(5, cx, cz, [&](float x, float z) { spawnMob(world, terrain, rng, MobKind::Wolf, mobFaction(MobKind::Wolf), x, z); });
            spawnMob(world, terrain, rng, MobKind::Bear, mobFaction(MobKind::Bear), cx + 2.5f, cz);
            debugRoom.sides.push_back({ mobFaction(MobKind::Wolf), lang(mobInfo(MobKind::Wolf).nameKey), 5 });
            debugRoom.sides.push_back({ mobFaction(MobKind::Bear), lang(mobInfo(MobKind::Bear).nameKey), 1 });
        };
        switch ((CombatSetUp)debugRoom.variant) {
        case CombatSetUp::Squads:
            squad(FACTION_PLAYER, 6, ox - 6.0f, oz, false);
            if (npc >= 0) squad(npc, 6, ox + 6.0f, oz, false);
            break;
        case CombatSetUp::Beasts:
            squad(FACTION_PLAYER, 6, ox - 6.0f, oz, false);
            beasts(ox + 6.0f, oz);
            break;
        case CombatSetUp::ThreeSides:
            // A triangle 4.5 tiles from the middle: every group is in reach of the others
            squad(FACTION_PLAYER, 6, ox, oz + 4.5f, false);
            if (npc >= 0) squad(npc, 6, ox - 3.9f, oz - 2.25f, false);
            beasts(ox + 3.9f, oz - 2.25f);
            break;
        case CombatSetUp::Bows:
            squad(FACTION_PLAYER, 6, ox - 10.0f, oz, true);
            if (npc >= 0) squad(npc, 6, ox + 4.0f, oz, false);
            break;
        case CombatSetUp::War: {
            // Every faction in a ring, ordered so each stands beside factions hostile to it (the loop's far side: slot s
            // beside s + 8, then s + 1), so the ring falls to fighting all round at once
            int perSide = WAR_UNITS;
            if (const char* n = std::getenv("KOBOLD_WAR_UNITS")) perSide = std::clamp(std::atoi(n), 1, 256);
            std::vector<int> order;
            for (int i = 0; i < PALETTE_SLOTS / 2; ++i) {
                order.push_back(paletteFactionId(i));
                order.push_back(paletteFactionId(i + PALETTE_SLOTS / 2));
            }
            const int cols = std::max(1, (int)std::ceil(std::sqrt((float)perSide)));
            const float spacing = 1.4f;
            const float blockW = (float)cols * spacing;
            const float radius = std::max(12.0f, (float)order.size() * (blockW + 2.5f) / 6.2831853f);
            for (size_t f = 0; f < order.size(); ++f) {
                const int faction = order[f] == paletteFactionId(playerSlot()) ? FACTION_PLAYER : order[f];
                const float a = 6.2831853f * (float)f / (float)order.size();
                const float ca = std::cos(a), sa = std::sin(a);
                for (int i = 0; i < perSide; ++i) {
                    const float across = ((float)(i % cols) - (float)(cols - 1) * 0.5f) * spacing;   // along the ring
                    const float deep = (float)(i / cols) * spacing;                                    // outward
                    const float r = radius + deep;
                    const ObjectId u = spawnUnit(world, terrain, rng, faction, ox + ca * r - sa * across, oz + sa * r + ca * across);
                    if (u != NO_OBJECT) arm(u, false);
                }
                debugRoom.sides.push_back({ faction, factionName(faction), perSide });
            }
            break;
        }
        case CombatSetUp::Count:
            break;
        }
        // Rings of Prisoner Cages round the arena, out of everyone's reach, with room for every fighter: a unit or beast
        // knocked out is locked in one at once and is out of the fight (updateDebugRoom), so it cannot get up again
        // and nobody stands guarding or carrying it
        int fighters = 0;
        for (const DebugRoom::Side& s : debugRoom.sides) fighters += s.brought;
        // Rings of cages start past the farthest fighter, 3 tiles apart each way
        float farthest = 0.0f;
        for (ObjectId e : world.view<Entity, Transform>()) {
            const Transform* at = world.get<Transform>(e);
            farthest = std::max(farthest, std::hypot(at->x - ox, at->z - oz));
        }
        float ringR = std::max(DEBUG_CAGE_RING, farthest + 8.0f);
        int perCage = 1, placed = 0, wanted = fighters;
        while (placed < wanted && ringR < ox - 4.0f) {
            const int around = std::max(6, (int)(6.2831853f * ringR / 3.0f));
            for (int i = 0; i < around && placed < wanted; ++i) {
                const float a = 6.2831853f * (float)i / (float)around;
                const ObjectId c = prop(PropKind::PrisonerCage, ox + ringR * std::cos(a), oz + ringR * std::sin(a), -a);
                if (c == NO_OBJECT) continue;
                if (placed == 0) {
                    perCage = std::max(1, occupyCapacity(world, c));
                    wanted = (fighters + perCage - 1) / perCage;
                }
                ++placed;
            }
            ringR += 3.0f;
        }
        spot("fight", ox, oz, std::max(24.0f, farthest * 1.6f));
        break;
    }
    case DebugScene::Siege:
        buildSiegeScene((float)DEBUG_ROOM_AREA * 0.5f, (float)DEBUG_ROOM_AREA * 0.5f);
        break;
    case DebugScene::Tests:
        // The test case picked (app_debug_tests.cpp), set out exactly, at its own hour
        buildTestScene();
        hour = tests.hour;
        break;
    case DebugScene::Dialogue: {
        // Nothing on the ground: every faction is given its diplomat and the banner is emptied. Every line of the set-up is checked (is its
        // text there, does it fit the card) on the scene's first frame, when the fonts are at their playing size, and put up as a notice
        ensureDiplomats(world);
        diplomatChat = DiplomatChat{};
        dialogueNoticeDue = true;
        break;
    }
    case DebugScene::Custom:
        // The playground (app_debug_custom.cpp), then what was put on it before, again
        buildCustomScene(variant);
        replayCustomLines();
        break;
    case DebugScene::Dungeon:
        // The dungeon generator's pieces, a unit at the start of each walk through them (app_debug_dungeon.cpp)
        buildDungeonPiecesScene(variant);
        break;
    case DebugScene::Count:
        break;
    }
    // Walls, floors and what blocks walking, worked out from what was put down (the game is not run to do it)
    job.step(0.9f);
    if (world.count<Blueprint>() > 0) finishAllBlueprints(world, terrain);
    refreshBuildingTiles(world, terrain);
    job.step(1.0f);
    setHour(gs, hour);
    if (debugRoom.spots.empty()) spot("start", ox, oz, 20.0f);
    lookAtDebugSpot(0);
    clearSelection(world);
}

// The camera on one of the scene's spots, from a little above, as a player would look at it
void App::lookAtDebugSpot(int spot) {
    if (debugRoom.spots.empty()) return;
    const int n = (int)debugRoom.spots.size();
    debugRoom.spot = ((spot % n) + n) % n;
    const DebugRoom::Spot& s = debugRoom.spots[(size_t)debugRoom.spot];
    followUnit = NO_OBJECT;
    cam.focusX = s.x;
    cam.focusZ = s.z;
    cam.focusY = terrain.heightAt(s.x, s.z);
    cam.distance = s.distance;
    cam.pitch = DEBUG_VIEW_PITCH;
    cam.yaw = 0.8f;
}

void App::debugRoomExit() {
    debugRoom = DebugRoom{};
    world = World{};
    leave(LeaveTo::Title);
    playSfx(Sfx::UiBack);
}

namespace {
// Standing: there, awake and alive
bool standingUp(World& w, ObjectId e) {
    const Needs* n = w.get<Needs>(e);
    return w.has<Entity>(e) && !outCold(w, e) && !inPrisonerCage(w, e) && (!n || n->hp > 0);
}

// Whether any of a faction's units is standing
bool sideStanding(World& w, int faction) {
    for (ObjectId e : w.view<Entity>()) {
        if (factionOf(w, e) == faction && standingUp(w, e)) return true;
    }
    return false;
}
void sendAtNearestFoe(World& world, bool npcsToo);

IdleCase describeIdle(World& w, const Terrain& t, ObjectId e, const std::vector<ObjectId>& up) {
    IdleCase k;
    ObjectId foe = NO_OBJECT;
    float foeGap = 0.0f;
    for (ObjectId o : up) {
        if (o == e || !unitsHostile(w, e, o)) continue;
        const float gap = flatGap(w, e, o);
        if (foe == NO_OBJECT || gap < foeGap) {
            foe = o;
            foeGap = gap;
        }
    }
    if (foe == NO_OBJECT) return k;   // nobody left to fight: not idle
    k.who = nameOf(w, e) + " #" + std::to_string((unsigned)e);
    k.side = factionName(factionOf(w, e));
    k.yours = w.has<Commandable>(e);
    k.beast = w.has<Mob>(e);
    const Combat* c = w.get<Combat>(e);
    const ObjectId target = c ? c->target : NO_OBJECT;
    const AttackSlot* place = w.get<AttackSlot>(e);
    const SoloMove* walk = w.get<SoloMove>(e);
    const AttackOrder* order = w.get<AttackOrder>(e);
    const float reach = reachOf(w, e);
    const bool hasTarget = target != NO_OBJECT && w.has<Entity>(target);
    const float targetGap = hasTarget ? flatGap(w, e, target) : 0.0f;
    if (w.has<Working>(e) || w.has<TalkOrder>(e) || w.has<InConversation>(e) || w.has<Occupying>(e)) k.reason = "busy with something else (work, talk, a seat)";
    else if (walk && walk->held) k.reason = "waiting for its path to be planned";
    else if (walk && walk->next < walk->waypoints.size()) k.reason = "has a path but does not walk it";
    else if (hasTarget && !standingUp(w, target)) k.reason = "its target is down or caged";
    else if (hasTarget && place && place->target == target && place->slot < 0) k.reason = "waiting its turn: its target's attack slots are all taken";
    else if (hasTarget && place && place->target == target && !place->closing) k.reason = "in its attack slot but out of reach";
    else if (hasTarget) k.reason = "has a target out of reach and does not close in";
    else if (order) k.reason = "ordered to attack but has taken no target";
    else if (foeGap <= AGGRO_RANGE && !canSee(w, t, e, foe)) k.reason = "a foe in notice range but out of sight";
    else if (foeGap <= AGGRO_RANGE) k.reason = "a foe in notice range, not noticed yet";
    else k.reason = "no foe within notice range";
    const Transform* tr = w.get<Transform>(e);
    const Needs* n = w.get<Needs>(e);
    char d[600];
    std::snprintf(d, sizeof d, "hp %d/%d at (%.1f, %.1f), reach %.1f; nearest foe %s (%s) at %.1f, %s", n ? n->hp : 0, n ? n->maxHp : 0,
                  tr->x, tr->z, reach, nameOf(w, foe).c_str(), factionName(factionOf(w, foe)).c_str(), foeGap,
                  canSee(w, t, e, foe) ? "in sight" : "out of sight");
    k.detail = d;
    if (hasTarget) {
        std::snprintf(d, sizeof d, "; target %s at %.1f (%s, %s)", nameOf(w, target).c_str(), targetGap,
                      standingUp(w, target) ? "standing" : "down", canSee(w, t, e, target) ? "in sight" : "out of sight");
        k.detail += d;
    }
    if (place) {
        std::snprintf(d, sizeof d, "; attack slot %d on %s, %s", place->slot, place->target == target ? "its target" : "another",
                      place->closing ? "closing" : "holding");
        k.detail += d;
    }
    if (const Combat* cb = w.get<Combat>(e)) {
        std::snprintf(d, sizeof d, "; pinned %.1f s (best %.1f), shunning %s for %.1f s", cb->closeStuck,
                      cb->closeBest > 1e8f ? -1.0f : cb->closeBest, cb->shunned != NO_OBJECT ? nameOf(w, cb->shunned).c_str() : "nobody",
                      std::max(0.0f, cb->shunLeft));
        k.detail += d;
    }
    if (order) {
        std::snprintf(d, sizeof d, "; attack order at %s %.1f off", nameOf(w, order->target).c_str(), flatGap(w, e, order->target));
        k.detail += d;
    }
    if (walk) {
        std::snprintf(d, sizeof d, "; path %s, waypoint %zu of %zu", walk->held ? "held" : "planned", walk->next, walk->waypoints.size());
        k.detail += d;
    }
    if (k.yours) k.detail += "; yours";
    return k;
}
}

// Start (or go on after Pause). The first time, each of your units is sent at the nearest foe.
void App::startDebugRun() {
    if (!debugRoom.live) return;
    debugRoom.running = true;
    if (debugRoom.started) return;
    debugRoom.started = true;
    if (debugRoom.scene == (int)DebugScene::Dialogue) {
        playDialogueSetUp();
        return;
    }
    if (debugRoom.scene == (int)DebugScene::Custom) return;
    if (debugRoom.scene == (int)DebugScene::Dungeon) {
        startPieceWalks();
        return;
    }
    sendAtNearestFoe(world, debugRoom.assist);
}

namespace {
// Every fighter (yours and the NPC factions'; the beasts keep their own ways) with nobody to fight is sent at the nearest
// foe. Your units only pick a new foe next to them by themselves, as you would send them on by hand; an NPC faction's
// only notice foes within AGGRO_RANGE, so in a big fight the last of each side would stand far apart for ever. An
// order at someone already down or caged is dropped first.
void sendAtNearestFoe(World& world, bool npcsToo) {
    std::vector<ObjectId> up;
    for (ObjectId o : world.view<Entity, Transform>()) {
        if (standingUp(world, o)) up.push_back(o);
    }
    std::vector<ObjectId> mine;
    for (ObjectId u : up) {
        if (world.has<Mob>(u) || (!npcsToo && !world.has<Commandable>(u))) continue;
        // A unit of yours waiting its turn (every place round its target taken) is sent at another foe, as you would
        ObjectId skip = NO_OBJECT;
        if (const AttackOrder* ao = world.get<AttackOrder>(u)) {
            const AttackSlot* place = world.get<AttackSlot>(u);
            if (standingUp(world, ao->target) && !(place && place->target == ao->target && place->slot < 0)) continue;
            skip = ao->target;
            world.remove<AttackOrder>(u);
        }
        if (const Combat* c = world.get<Combat>(u); skip == NO_OBJECT && c && c->target != NO_OBJECT && standingUp(world, c->target)) continue;
        ObjectId best = NO_OBJECT;
        float bestGap = 0.0f;
        for (ObjectId o : up) {
            if (o == u || o == skip || !unitsHostile(world, u, o)) continue;
            const float gap = flatGap(world, u, o);
            if (best == NO_OBJECT || gap < bestGap) {
                best = o;
                bestGap = gap;
            }
        }
        if (best == NO_OBJECT) continue;
        mine.assign(1, u);
        issueAttackOrder(world, mine, best);
    }
}
}

void App::updateDebugRoom() {
    testFrame();   // the next test case, once one has stopped
    if (debugRoom.clockRuns) gs.clockSeconds += (double)dt * SECONDS_PER_HOUR / DEBUG_ROOM_HOUR_SECONDS;
    ++framesSeen;
}

void App::debugRoomStep() {
    if (debugRoom.scene == (int)DebugScene::Tests) {
        testStep();
        return;
    }
    if (debugRoom.scene == (int)DebugScene::Dungeon) {
        if (debugRoom.started) pieceWalksStep();
        return;
    }
    if (debugRoom.scene == (int)DebugScene::Custom) return;   // the game as it is: nobody is sent at anyone, nothing is decided
    if (!debugRoom.live || !debugRoom.started || debugRoom.sides.empty() || debugRoom.decidedAt >= 0.0) return;
    sanityTick();   // NPC units that go on with something else under threat (app_debug_tests.cpp)
    if (debugRoom.scene == (int)DebugScene::Siege) {
        siegeStep();
        return;
    }
    if (debugRoom.running && debugRoom.liveSeconds >= debugRoom.nextSeek) {
        sendAtNearestFoe(world, debugRoom.assist);
        debugRoom.nextSeek = debugRoom.liveSeconds + 1.0;
    }
    // Whoever is knocked out goes straight into a free cage of the ring, locked by the side that downed it
    for (ObjectId e : world.view<Entity, Unconscious>()) {
        if (world.has<Corpse>(e) || inPrisonerCage(world, e)) continue;
        for (ObjectId cage : world.view<Prop>()) {
            const Prop* p = world.get<Prop>(cage);
            if (!propInfo(p->kind).cage || occupantCount(world, cage) >= occupyCapacity(world, cage)) continue;
            if (Carried* cd = world.get<Carried>(e)) {
                world.remove<Carrying>(cd->by);
                world.remove<Carried>(e);
            }
            systems_detail::clearOrders(world, e);
            if (Combat* c = world.get<Combat>(e)) c->target = NO_OBJECT;
            world.remove<AttackSlot>(e);
            world.remove<IdleSpot>(e);
            *world.get<Transform>(e) = *world.get<Transform>(cage);
            world.add(e, Occupying{ cage });
            if (Lock* lk = world.get<Lock>(cage)) {
                lk->locked = true;
                lk->faction = world.get<Unconscious>(e)->koFaction;
            }
            const ObjectId by = world.get<Unconscious>(e)->koBy;
            if (by != NO_OBJECT) ++unitScores[by].kos;
            unitScores[e].downAt = debugRoom.liveSeconds;
            break;
        }
    }
    recordIdle();
    // Decided once no two sides still standing are hostile to each other: one side left, or only sides at peace (in a
    // War, factions near each other on the loop are friends, and would never fight on)
    std::vector<ObjectId> standingFor;
    for (const DebugRoom::Side& s : debugRoom.sides) {
        for (ObjectId e : world.view<Entity>()) {
            if (factionOf(world, e) == s.faction && standingUp(world, e)) {
                standingFor.push_back(e);
                break;
            }
        }
    }
    bool foesLeft = false;
    for (size_t a = 0; a < standingFor.size() && !foesLeft; ++a) {
        for (size_t b = a + 1; b < standingFor.size() && !foesLeft; ++b) foesLeft = unitsHostile(world, standingFor[a], standingFor[b]);
    }
    // Or decided once only one side (or none) has had units active (moving or striking) for END_QUIET_SECONDS: the rest
    // stand idle, so the fight is over in all but name
    if (activeSides <= 1) {
        if (fewActiveSince < 0.0) fewActiveSince = debugRoom.liveSeconds;
    } else {
        fewActiveSince = -1.0;
    }
    const bool quiet = fewActiveSince >= 0.0 && debugRoom.liveSeconds - fewActiveSince >= END_QUIET_SECONDS;
    if (!foesLeft || quiet) {
        debugRoom.decidedAt = debugRoom.liveSeconds;
        decidedHow = !foesLeft ? "no two sides left that are hostile" : "only one side still active for " + std::to_string((int)END_QUIET_SECONDS) + " s";
        if (debugRoom.runUntil >= 0.0) debugRoom.running = false;
    }
}

void App::recordIdle() {
    const double elapsed = debugRoom.liveSeconds - idleSampled;
    if (elapsed < IDLE_SAMPLE_SECONDS) return;
    idleSampled = debugRoom.liveSeconds;
    std::map<int, bool> sideActive;
    std::vector<ObjectId> up;
    for (ObjectId o : world.view<Entity, Transform>()) {
        if (standingUp(world, o)) up.push_back(o);
    }
    for (ObjectId e : up) {
        const Transform* tr = world.get<Transform>(e);
        auto [it, fresh] = idleTracks.try_emplace(e);
        IdleTrack& tk = it->second;
        const float moved = fresh ? 0.0f : std::hypot(tr->x - tk.x, tr->z - tk.z);
        tk.x = tr->x;
        tk.z = tr->z;
        const Combat* c = world.get<Combat>(e);
        const bool striking = c && c->target != NO_OBJECT && standingUp(world, c->target) &&
                              flatGap(world, e, c->target) <= reachOf(world, e) + 0.1f;
        const bool still = !fresh && moved < IDLE_STILL_SPEED * (float)elapsed;
        UnitScore& sc = unitScores[e];
        if (sc.name.empty()) {
            sc.name = nameOf(world, e);
            sc.faction = factionOf(world, e);
        }
        if (striking || !still) {
            tk.idle = 0.0;
            tk.logged = false;
            sideActive[factionOf(world, e)] = true;
            continue;
        }
        tk.idle += elapsed;
        sc.idleSeconds += elapsed;
        if (tk.idle < IDLE_FLAG_SECONDS) sideActive[factionOf(world, e)] = true;
        if (tk.logged) {
            if (tk.episode < idleCases.size()) {
                IdleCase& k = idleCases[tk.episode];
                // At the failing mark, the case is described again: what it was doing then, not only when it began
                if (k.lasted < IDLE_FAIL_SECONDS && tk.idle >= IDLE_FAIL_SECONDS) {
                    const IdleCase now = describeIdle(world, terrain, e, up);
                    k.reason = now.reason.empty() ? k.reason : now.reason;
                    k.detail = now.detail.empty() ? k.detail : now.detail + " (at " + std::to_string((int)debugRoom.liveSeconds) + " s)";
                }
                k.lasted = tk.idle;
            }
            continue;
        }
        if (tk.idle < IDLE_FLAG_SECONDS) continue;
        IdleCase k = describeIdle(world, terrain, e, up);
        if (k.reason.empty()) continue;
        k.at = debugRoom.liveSeconds;
        k.lasted = tk.idle;
        tk.logged = true;
        tk.episode = idleCases.size() < IDLE_MOST_CASES ? idleCases.size() : (size_t)-1;
        k.id = e;
        if (idleCases.size() < IDLE_MOST_CASES) idleCases.push_back(std::move(k));
    }
    // Beasts of one fight count as one side here, as they do for who is left
    activeSides = 0;
    bool beastsActive = false;
    for (const auto& [faction, on] : sideActive) {
        if (!on) continue;
        if (isMobFaction(faction)) beastsActive = true;
        else ++activeSides;
    }
    activeSides += beastsActive ? 1 : 0;
    if (debugRoom.liveSeconds >= nextHistoryAt) {
        nextHistoryAt = debugRoom.liveSeconds + HISTORY_EVERY_SECONDS;
        FightSample sample;
        sample.t = (float)debugRoom.liveSeconds;
        const Uint64 now = SDL_GetTicksNS();
        if (now > sampleTicks && sampleTicks > 0) sample.fps = (float)((double)(framesSeen - framesAtSample) * 1e9 / (double)(now - sampleTicks));
        framesAtSample = framesSeen;
        sampleTicks = now;
        sample.standing.assign(debugRoom.sides.size(), 0);
        sample.active.assign(debugRoom.sides.size(), 0);
        for (ObjectId e : up) {
            const int faction = factionOf(world, e);
            for (size_t i = 0; i < debugRoom.sides.size(); ++i) {
                if (debugRoom.sides[i].faction != faction) continue;
                ++sample.standing[i];
                const auto it = idleTracks.find(e);
                if (it == idleTracks.end() || it->second.idle < IDLE_FLAG_SECONDS) {
                    ++sample.active[i];
                    ++sample.allActive;
                    const Combat* c = world.get<Combat>(e);
                    if ((c && c->target != NO_OBJECT) || world.has<AttackOrder>(e)) ++sample.allTasked;
                } else {
                    ++sample.allIdle;
                }
                break;
            }
        }
        fightHistory.push_back(std::move(sample));
    }
}

// The results so far: each faction's knockouts dealt, losses, damage and idle time, worst first (fewest knockouts for
// each unit lost), then the worst units (least damage for the time they stood), each with why it stood idle most
std::string App::debugScoresReport(int worst) {
    if (unitScores.empty()) return "no results yet (run the fight first)";
    struct FactionScore {
        std::string name;
        int brought = 0, standing = 0, kos = 0, dealt = 0;
        double idle = 0.0;
    };
    std::vector<FactionScore> rows;
    for (const DebugRoom::Side& s : debugRoom.sides) {
        FactionScore fs;
        fs.name = s.name;
        fs.brought = s.brought;
        for (const auto& [e, sc] : unitScores) {
            if (sc.faction != s.faction) continue;
            fs.kos += sc.kos;
            fs.idle += sc.idleSeconds;
            if (const Combat* c = world.get<Combat>(e)) fs.dealt += c->dealt;
            if (standingUp(world, e)) ++fs.standing;
        }
        rows.push_back(fs);
    }
    auto ratio = [](const FactionScore& r) { return (double)r.kos / (double)std::max(1, r.brought - r.standing); };
    std::sort(rows.begin(), rows.end(), [&](const FactionScore& a, const FactionScore& b) { return ratio(a) < ratio(b); });
    char line[512];
    std::snprintf(line, sizeof line, "factions, worst first (knockouts dealt for each unit lost) at %.0f s:", debugRoom.liveSeconds);
    std::string out = line;
    for (const FactionScore& r : rows) {
        std::snprintf(line, sizeof line, "\n  %-16s KOs %3d, lost %3d of %3d, ratio %.2f, damage %6d, idle %5.1f s a unit", r.name.c_str(), r.kos,
                      r.brought - r.standing, r.brought, ratio(r), r.dealt, r.idle / (double)std::max(1, r.brought));
        out += line;
    }
    struct UnitRow {
        ObjectId id;
        const UnitScore* sc;
        int dealt;
        double life;
    };
    std::vector<UnitRow> units;
    for (const auto& [e, sc] : unitScores) {
        const Combat* c = world.get<Combat>(e);
        units.push_back({ e, &sc, c ? c->dealt : 0, sc.downAt >= 0.0 ? sc.downAt : debugRoom.liveSeconds });
    }
    std::sort(units.begin(), units.end(), [](const UnitRow& a, const UnitRow& b) {
        const double ra = (double)a.dealt / std::max(1.0, a.life), rb = (double)b.dealt / std::max(1.0, b.life);
        return ra != rb ? ra < rb : a.sc->idleSeconds > b.sc->idleSeconds;
    });
    out += "\nworst units (least damage a second while standing):";
    for (int i = 0; i < worst && i < (int)units.size(); ++i) {
        const UnitRow& u = units[(size_t)i];
        std::map<std::string, double> why;
        for (const IdleCase& k : idleCases) {
            if (k.id == u.id) why[k.reason] += k.lasted;
        }
        std::string most = "never idle over a second";
        double mostSeconds = 0.0;
        for (const auto& [reason, secs] : why) {
            if (secs > mostSeconds) {
                most = reason;
                mostSeconds = secs;
            }
        }
        std::snprintf(line, sizeof line, "\n  %s #%u [%s]: damage %d, KOs %d, stood %.0f s%s, idle %.0f s, mostly: %s", u.sc->name.c_str(),
                      (unsigned)u.id, factionName(u.sc->faction).c_str(), u.dealt, u.sc->kos, u.life, u.sc->downAt >= 0.0 ? " (then caged)" : "",
                      u.sc->idleSeconds, most.c_str());
        out += line;
    }
    return out;
}

std::string App::debugHistoryReport(double every) {
    if (fightHistory.empty()) return "no history yet (run the fight first)";
    every = std::max(1.0, every);
    std::string out = "each side: standing/active";
    char cell[96];
    double next = 0.0;
    for (size_t n = 0; n < fightHistory.size(); ++n) {
        const FightSample& sm = fightHistory[n];
        if (sm.t < next && n + 1 < fightHistory.size()) continue;
        next = sm.t + every;
        std::snprintf(cell, sizeof cell, "\n%5.0f s:", sm.t);
        out += cell;
        int up = 0, busy = 0;
        for (size_t i = 0; i < debugRoom.sides.size() && i < sm.standing.size(); ++i) {
            std::snprintf(cell, sizeof cell, " %s %d/%d,", debugRoom.sides[i].name.c_str(), sm.standing[i], sm.active[i]);
            out += cell;
            up += sm.standing[i];
            busy += sm.active[i];
        }
        std::snprintf(cell, sizeof cell, " all %d/%d, %.0f fps, idle %d, with a task %d", up, busy, sm.fps, sm.allIdle, sm.allTasked);
        out += cell;
    }
    // The lowest frame rate, and the first time it was back at 60 after falling under it, with the units then
    size_t lowest = 0;
    for (size_t n = 0; n < fightHistory.size(); ++n) {
        if (fightHistory[n].fps > 0.0f && (fightHistory[lowest].fps <= 0.0f || fightHistory[n].fps < fightHistory[lowest].fps)) lowest = n;
    }
    char line[256];
    if (fightHistory[lowest].fps > 0.0f) {
        std::snprintf(line, sizeof line, "\nlowest %.0f fps at %.0f s", fightHistory[lowest].fps, fightHistory[lowest].t);
        out += line;
    }
    const int back = fpsBackAt();
    if (back >= 0) {
        const FightSample& sm = fightHistory[(size_t)back];
        std::snprintf(line, sizeof line, "; first back at 60 fps after falling under it: %.0f s (%.0f fps), %d active, %d idle, %d with a task",
                      sm.t, sm.fps, sm.allActive, sm.allIdle, sm.allTasked);
        out += line;
    } else if (fightHistory[lowest].fps > 0.0f && fightHistory[lowest].fps < SMOOTH_FPS) {
        out += "; not back at 60 fps yet";
    } else {
        out += "; never under 60 fps";
    }
    return out;
}

namespace {
// A side's line colour: its faction's colour, or grey for wild beasts
RGBA sideColor(int faction) {
    if (isMobFaction(faction)) return RGBA{ 0.6f, 0.6f, 0.6f, 1.0f };
    const FactionColor c = factionColor(faction);
    return RGBA{ c.r, c.g, c.b, 1.0f };
}
}

// Two charts at the right of the screen while a live fight has history: each side's units standing (not down, caged or
// dead), and each side's units active (moving or striking, not idle over a second), against game time
void App::drawFightCharts() {
    if (!debugRoom.live || fightHistory.size() < 2 || debugRoom.folded) return;
    const float s = uiScaleFor((float)winH);
    // Beside the Debug Room panel, over the world, clear of the game's own panels on the right
    const DebugRoomLayout L = layoutDebugRoom(winW, winH, debugRoom);
    const float gap = 10.0f * s, pad = 8.0f * s;
    const float w = 340.0f * s, h = std::min(170.0f * s, ((float)winH - L.panel.y - 2.0f * gap) / 3.0f - gap);
    const float x = L.panel.x + L.panel.w + gap;
    const float top = L.panel.y;
    const float textH = renderer.listTextHeight("Ag");
    const RGBA gold{ 1.0f, 0.78f, 0.30f, 1.0f }, gray{ 0.80f, 0.72f, 0.64f, 1.0f }, grid{ 1.0f, 1.0f, 1.0f, 0.12f };
    const RGBA chartBack{ 0.08f, 0.04f, 0.04f, 0.30f };
    int most = 1;
    for (const DebugRoom::Side& side : debugRoom.sides) most = std::max(most, side.brought);
    const float lastT = std::max(1.0f, fightHistory.back().t);
    const size_t stride = std::max<size_t>(1, fightHistory.size() / CHART_MOST_POINTS);
    const char* titles[2] = { "UILABEL_DEBUG_CHART_STANDING", "UILABEL_DEBUG_CHART_ACTIVE" };
    for (int c = 0; c < 2; ++c) {
        const Rect box{ x, top + (float)c * (h + gap), w, h };
        renderer.drawRect(box, chartBack);   // see-through, so the fight shows under it
        renderer.drawListText(renderer.fitListText(lang(titles[c]), box.w - 2.0f * pad - 60.0f * s), box.x + pad, box.y + pad, gold);
        const std::string mostText = std::to_string(most);
        renderer.drawListText(mostText, box.x + box.w - pad - renderer.listTextWidth(mostText), box.y + pad, gray);
        const Rect plot{ box.x + pad, box.y + 2.0f * pad + textH, box.w - 2.0f * pad, box.h - 4.0f * pad - 2.0f * textH };
        for (int q = 0; q <= 4; ++q) {
            const float gy = plot.y + plot.h * (float)q / 4.0f;
            renderer.drawLine2D(plot.x, gy, plot.x + plot.w, gy, 1.0f, grid);
        }
        char secs[32];
        std::snprintf(secs, sizeof secs, "%.0f s", lastT);
        renderer.drawListText(secs, box.x + box.w - pad - renderer.listTextWidth(secs), plot.y + plot.h + pad * 0.5f, gray);
        renderer.drawListText("0", plot.x, plot.y + plot.h + pad * 0.5f, gray);
        for (size_t i = 0; i < debugRoom.sides.size(); ++i) {
            const RGBA col = sideColor(debugRoom.sides[i].faction);
            float px = 0.0f, py = 0.0f;
            bool first = true;
            for (size_t n = 0; n < fightHistory.size(); n += stride) {
                const size_t at = std::min(n, fightHistory.size() - 1);
                const FightSample& sm = fightHistory[at];
                if (i >= sm.standing.size()) continue;
                const int v = c == 0 ? sm.standing[i] : sm.active[i];
                const float nx = plot.x + plot.w * sm.t / lastT;
                const float ny = plot.y + plot.h * (1.0f - (float)v / (float)most);
                if (!first) renderer.drawLine2D(px, py, nx, ny, 2.0f * s, col);
                px = nx;
                py = ny;
                first = false;
            }
            // The newest sample always ends the line
            const FightSample& last = fightHistory.back();
            if (!first && i < last.standing.size()) {
                const int v = c == 0 ? last.standing[i] : last.active[i];
                renderer.drawLine2D(px, py, plot.x + plot.w, plot.y + plot.h * (1.0f - (float)v / (float)most), 2.0f * s, col);
            }
        }
    }

    // The third: frames a second over the same time, with a line at 60
    float topFps = 120.0f;
    for (const FightSample& sm : fightHistory) topFps = std::max(topFps, sm.fps);
    const Rect box{ x, top + 2.0f * (h + gap), w, h };
    renderer.drawRect(box, chartBack);   // see-through, so the fight shows under it
    renderer.drawListText(renderer.fitListText(lang("UILABEL_DEBUG_CHART_FPS"), box.w - 2.0f * pad - 60.0f * s), box.x + pad, box.y + pad, gold);
    const std::string topText = std::to_string((int)topFps);
    renderer.drawListText(topText, box.x + box.w - pad - renderer.listTextWidth(topText), box.y + pad, gray);
    const Rect plot{ box.x + pad, box.y + 2.0f * pad + textH, box.w - 2.0f * pad, box.h - 4.0f * pad - 2.0f * textH };
    for (int q = 0; q <= 4; ++q) {
        const float gy = plot.y + plot.h * (float)q / 4.0f;
        renderer.drawLine2D(plot.x, gy, plot.x + plot.w, gy, 1.0f, grid);
    }
    const RGBA red{ 0.9f, 0.3f, 0.3f, 0.9f };
    const float y60 = plot.y + plot.h * (1.0f - 60.0f / topFps);
    renderer.drawLine2D(plot.x, y60, plot.x + plot.w, y60, 1.0f * s, red);
    renderer.drawListText("60", plot.x, y60 - textH, red);
    char secs[32];
    std::snprintf(secs, sizeof secs, "%.0f s", lastT);
    renderer.drawListText(secs, box.x + box.w - pad - renderer.listTextWidth(secs), plot.y + plot.h + pad * 0.5f, gray);
    // Units on the same time line, against their own scale (top left): active, idle, and active with a task (a target or an order)
    int mostUnits = 1;
    for (const FightSample& sm : fightHistory) mostUnits = std::max(mostUnits, sm.allActive + sm.allIdle);
    const RGBA unitCol[3] = { RGBA{ 0.35f, 0.85f, 0.4f, 1.0f }, RGBA{ 0.6f, 0.6f, 0.65f, 1.0f }, RGBA{ 0.35f, 0.65f, 1.0f, 1.0f } };
    const char* unitKey[3] = { "UILABEL_DEBUG_CHART_ACTIVE_UNITS", "UILABEL_DEBUG_CHART_IDLE_UNITS", "UILABEL_DEBUG_CHART_TASKED_UNITS" };
    float keyX = box.x + pad;
    for (int k = 0; k < 3; ++k) {
        const std::string key = lang(unitKey[k]);
        renderer.drawListText(key, keyX, plot.y + plot.h + pad * 0.5f, unitCol[k]);
        keyX += renderer.listTextWidth(key) + pad;
    }
    const std::string unitsTop = std::to_string(mostUnits);
    renderer.drawListText(unitsTop, box.x + box.w - 2.0f * pad - renderer.listTextWidth(unitsTop) - renderer.listTextWidth(topText), box.y + pad, unitCol[0]);
    for (int k = 2; k >= 0; --k) {   // 'with a task' first, wide, so 'active' (nearly the same) shows on it
        float ux = 0.0f, uy = 0.0f;
        bool firstUnit = true;
        for (size_t n = 0; n < fightHistory.size(); n += stride) {
            const FightSample& sm = fightHistory[n];
            const int v = k == 0 ? sm.allActive : k == 1 ? sm.allIdle : sm.allTasked;
            const float nx = plot.x + plot.w * sm.t / lastT;
            const float ny = plot.y + plot.h * (1.0f - (float)v / (float)mostUnits);
            if (!firstUnit) renderer.drawLine2D(ux, uy, nx, ny, (k == 2 ? 4.0f : 1.5f) * s, unitCol[k]);
            ux = nx;
            uy = ny;
            firstUnit = false;
        }
    }
    float px = 0.0f, py = 0.0f;
    bool first = true;
    for (size_t n = 1; n < fightHistory.size(); n += stride) {   // the first sample has no frame rate yet
        const FightSample& sm = fightHistory[n];
        const float nx = plot.x + plot.w * sm.t / lastT;
        const float ny = plot.y + plot.h * (1.0f - std::min(sm.fps, topFps) / topFps);
        if (!first) renderer.drawLine2D(px, py, nx, ny, 2.0f * s, gold);
        px = nx;
        py = ny;
        first = false;
    }
    // The first time back at 60 after falling under it: a line, and the counts at that moment
    const int back = fpsBackAt();
    if (back >= 0) {
        const FightSample& sm = fightHistory[(size_t)back];
        const float mx = plot.x + plot.w * sm.t / lastT;
        const RGBA mark{ 1.0f, 1.0f, 1.0f, 0.85f };
        renderer.drawLine2D(mx, plot.y, mx, plot.y + plot.h, 1.5f * s, mark);
        const std::string note[2] = { langf("UILABEL_DEBUG_FPS_BACK", { std::to_string((int)std::lround(sm.t)) }),
                                      langf("UILABEL_DEBUG_FPS_BACK_UNITS", { std::to_string(sm.allActive), std::to_string(sm.allIdle),
                                                                              std::to_string(sm.allTasked) }) };
        for (int l = 0; l < 2; ++l) {
            const std::string fitted = renderer.fitListText(note[l], plot.w);
            const float nx = std::max(plot.x, std::min(mx + pad * 0.5f, plot.x + plot.w - renderer.listTextWidth(fitted)));
            renderer.drawListText(fitted, nx, plot.y + plot.h * 0.45f + (float)l * textH, mark);
        }
    }
}

// What the idle recorder found: each reason with how many cases, how many game seconds they stood in all and the longest,
// split into your units, the NPC factions' and the beasts'; then the longest cases in full
std::string App::debugIdleReport(int samples, const std::string& path) {
    struct Tally {
        int cases = 0, yours = 0, npcs = 0, beasts = 0;
        double seconds = 0.0, longest = 0.0;
    };
    std::map<std::string, Tally> byReason;
    double total = 0.0;
    for (const IdleCase& k : idleCases) {
        Tally& tl = byReason[k.reason];
        ++tl.cases;
        (k.yours ? tl.yours : k.beast ? tl.beasts : tl.npcs) += 1;
        tl.seconds += k.lasted;
        tl.longest = std::max(tl.longest, k.lasted);
        total += k.lasted;
    }
    std::vector<std::pair<std::string, Tally>> rows(byReason.begin(), byReason.end());
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second.seconds > b.second.seconds; });
    char line[512];
    std::snprintf(line, sizeof line, "idle over %.0f s: %zu cases, %.0f fighter-seconds, in %.0f game s", IDLE_FLAG_SECONDS, idleCases.size(),
                  total, debugRoom.liveSeconds);
    std::string out = line;
    int failed = 0;
    for (const IdleCase& k : idleCases) failed += k.lasted >= IDLE_FAIL_SECONDS ? 1 : 0;
    std::snprintf(line, sizeof line, "\n  %s: %d cases idle %.0f s or more with a foe left", failed ? "FAIL" : "PASS", failed, IDLE_FAIL_SECONDS);
    out += line;
    for (const auto& [reason, tl] : rows) {
        std::snprintf(line, sizeof line, "\n  %5.0f s  %4d cases (yours %d, NPC %d, beasts %d), longest %.0f s: %s", tl.seconds, tl.cases, tl.yours,
                      tl.npcs, tl.beasts, tl.longest, reason.c_str());
        out += line;
    }
    std::vector<const IdleCase*> longest;
    for (const IdleCase& k : idleCases) longest.push_back(&k);
    std::sort(longest.begin(), longest.end(), [](const IdleCase* a, const IdleCase* b) { return a->lasted > b->lasted; });
    for (int i = 0; i < samples && i < (int)longest.size(); ++i) {
        const IdleCase& k = *longest[(size_t)i];
        std::snprintf(line, sizeof line, "\n  #%d %s [%s] from %.0f s for %.1f s: %s\n     ", i + 1, k.who.c_str(), k.side.c_str(), k.at, k.lasted, k.reason.c_str());
        out += line + k.detail;
    }
    if (!path.empty()) {
        if (FILE* fp = std::fopen(path.c_str(), "wb")) {
            std::fprintf(fp, "at\tlasted\twho\tside\treason\tdetail\n");
            for (const IdleCase& k : idleCases) {
                std::fprintf(fp, "%.1f\t%.1f\t%s\t%s\t%s\t%s\n", k.at, k.lasted, k.who.c_str(), k.side.c_str(), k.reason.c_str(), k.detail.c_str());
            }
            std::fclose(fp);
            out += "\n  every case: " + path;
        }
    }
    return out;
}

// The fight so far, as text for the control channel: each side's standing, downed and dead, and how many of its
// standing units have a foe in reach but nobody to fight (a sign the fighting is not working)
std::string App::debugRoomReport() {
    if (debugRoom.active && debugRoom.scene == (int)DebugScene::Siege) return siegeReport();
    if (debugRoom.active && debugRoom.scene == (int)DebugScene::Dialogue) {
        int lines = 0, cut = 0, missing = 0;
        return dialogueCheck(lines, cut, missing);
    }
    if (!debugRoom.active) return "not in the Debug Room";
    char line[320];
    std::snprintf(line, sizeof line, "%s%s%s: %.1f s, %s", DEBUG_SCENE_KEYS[debugRoom.scene], debugRoom.live ? " " : "",
                  debugRoom.live ? setUpKey(debugRoom.scene, debugRoom.variant) : "", debugRoom.liveSeconds,
                  debugRoom.running ? "running" : "paused");
    std::string out = line;
    for (const DebugRoom::Side& s : debugRoom.sides) {
        int standing = 0, downed = 0, caged = 0, dead = 0, present = 0, idle = 0;
        for (ObjectId e : world.view<Entity>()) {
            if (factionOf(world, e) != s.faction) continue;
            ++present;
            if (world.has<Corpse>(e)) {
                ++dead;
            } else if (inPrisonerCage(world, e)) {
                ++caged;
            } else if (!standingUp(world, e)) {
                ++downed;
            } else {
                ++standing;
                const Combat* c = world.get<Combat>(e);
                if (c && c->target != NO_OBJECT) continue;
                for (ObjectId o : world.view<Entity>()) {
                    if (o != e && standingUp(world, o) && unitsHostile(world, e, o) && flatGap(world, e, o) <= AGGRO_RANGE) {
                        ++idle;
                        break;
                    }
                }
            }
        }
        dead += std::max(0, s.brought - present);   // a body taken away is gone from the world
        std::snprintf(line, sizeof line, "\n  %s: %d brought, %d standing, %d downed, %d caged, %d dead, %d idle with a foe in reach",
                      s.name.c_str(), s.brought, standing, downed, caged, dead, idle);
        out += line;
    }
    if (debugRoom.decidedAt >= 0.0) {
        std::string left;
        for (const DebugRoom::Side& s : debugRoom.sides) {
            if (sideStanding(world, s.faction)) left += (left.empty() ? "" : ", ") + s.name;
        }
        std::snprintf(line, sizeof line, "\n  decided at %.1f s (%s): %s left standing", debugRoom.decidedAt, decidedHow.c_str(), left.empty() ? "nobody" : left.c_str());
        out += line;
    } else if (debugRoom.live) {
        out += debugRoom.started ? "\n  not decided yet" : "\n  not started";
    }
    return out;
}

bool App::debugRoomKeyDown() {
    const SDL_Keycode k = e.key.key;
    if (k == SDLK_ESCAPE) {
        if (session.buildPick.any()) return false;
        debugRoomExit();
        return true;
    }
    if (k == SDLK_V) {
        lookAtDebugSpot(debugRoom.spot + ((e.key.mod & SDL_KMOD_SHIFT) ? -1 : 1));
        return true;
    }
    if (k == SDLK_F1) {
        debugRoom.hideMenus = !debugRoom.hideMenus;
        return true;
    }
    if (k == SDLK_U) {   // the camera to a random unit, another each press
        followUnit = randomUnitToFollow(world, followUnit);
        return true;
    }
    if (k == SDLK_F3) {
        tests.statsOnly = !tests.statsOnly;
        return true;
    }
    // A live scene: Space starts or pauses it, F5 sets it out again
    if (debugRoom.live && k == SDLK_SPACE) {
        if (debugRoom.running) debugRoom.running = false;
        else startDebugRun();
        return true;
    }
    if (debugRoom.live && k == SDLK_F5) {
        buildDebugScene(debugRoom.scene, debugRoom.variant);
        return true;
    }
    if (k == SDLK_PAGEUP || k == SDLK_PAGEDOWN) {
        setHour(gs, std::floor(hourOf(gs) + 0.5) + (k == SDLK_PAGEUP ? 1.0 : -1.0));
        return true;
    }
    return false;
}

bool App::wheelOnDebugRoom(float x, float y, float wheel) {
    if (screen != Screen::Playing || !debugRoom.active || debugRoom.hideMenus || debugRoom.folded || capture.on) return false;
    const DebugRoomLayout L = layoutDebugRoom(winW, winH, debugRoom);
    if (!L.panel.contains(x, y)) return false;
    if (L.sceneList.contains(x, y)) {
        const int step = wheel > 0.0f ? -1 : wheel < 0.0f ? 1 : 0;
        debugRoom.sceneScroll = std::clamp(debugRoom.sceneScroll + step, 0, std::max(0, DEBUG_SCENE_COUNT - DEBUG_SCENE_ROWS));
    } else if (L.live && L.status.contains(x, y)) {
        const int step = wheel > 0.0f ? -1 : wheel < 0.0f ? 1 : 0;
        debugRoom.sideScroll = std::clamp(debugRoom.sideScroll + step, 0, std::max(0, (int)debugRoom.sides.size() - L.statusShown));
    }
    return true;   // the wheel over the panel never zooms the camera
}

bool App::pressOnDebugRoom() {
    if (screen != Screen::Playing || !debugRoom.active || capture.on) return false;
    const float x = e.button.x, y = e.button.y;
    const DebugRoomLayout L = layoutDebugRoom(winW, winH, debugRoom);
    if (!L.panel.contains(x, y)) return false;
    if (e.button.button != SDL_BUTTON_LEFT) return true;
    if (L.fold.contains(x, y)) {
        debugRoom.folded = !debugRoom.folded;
        playSfx(Sfx::UiClick);
        return true;
    }
    if (L.helpButton.contains(x, y)) {
        debugRoom.helpOpen = !debugRoom.helpOpen;
        if (debugRoom.helpOpen) debugRoom.folded = false;
        playSfx(Sfx::UiClick);
        return true;
    }
    if (debugRoom.folded) return true;
    if (L.timeHead.contains(x, y)) {
        debugRoom.timeOpen = !debugRoom.timeOpen;
        playSfx(Sfx::UiClick);
        return true;
    }
    for (int i = 0; i < DEBUG_SCENE_COUNT; ++i) {
        if (L.scenes[i].contains(x, y)) {
            const bool runs = debugRoom.clockRuns;
            buildDebugScene(i);
            debugRoom.clockRuns = runs;
            playSfx(Sfx::UiClick);
            return true;
        }
    }
    if (L.live) {
        for (int i = 0; i < L.setUpCount; ++i) {
            if (L.setUps[i].contains(x, y)) {
                buildDebugScene(debugRoom.scene, i);
                playSfx(Sfx::UiClick);
                return true;
            }
        }
        if (L.startPause.contains(x, y)) {
            if (debugRoom.running) debugRoom.running = false;
            else startDebugRun();
            playSfx(Sfx::UiClick);
            return true;
        }
        if (L.reset.contains(x, y)) {
            buildDebugScene(debugRoom.scene, debugRoom.variant);
            playSfx(Sfx::UiClick);
            return true;
        }
        if (L.speed.contains(x, y)) {
            // The Siege goes Auto, x1, x2, x4, x8, then Auto again; other scenes x1 to x8
            const bool siegeScene = debugRoom.scene == (int)DebugScene::Siege;
            if (siegeScene && debugRoom.autoSpeed) {
                debugRoom.autoSpeed = false;
                debugRoom.speed = 1;
            } else {
                int at = 0;
                while (at < 3 && DEBUG_SPEEDS[at] != debugRoom.speed) ++at;
                if (siegeScene && at == 3) debugRoom.autoSpeed = true;
                else debugRoom.speed = DEBUG_SPEEDS[(at + 1) % 4];
            }
            playSfx(Sfx::UiClick);
            return true;
        }
        for (int i = 0; i < 3; ++i) {
            if (!L.tourRow || !L.tour[i].contains(x, y)) continue;
            siegeSetTour(i);
            playSfx(Sfx::UiClick);
            return true;
        }
    }
    if (L.hourDown.contains(x, y) || L.hourUp.contains(x, y)) {
        setHour(gs, std::floor(hourOf(gs) + 0.5) + (L.hourUp.contains(x, y) ? 1.0 : -1.0));
        playSfx(Sfx::UiClick);
        return true;
    }
    for (int i = 0; i < 4; ++i) {
        if (L.presets[i].contains(x, y)) {
            setHour(gs, HOUR_PRESETS[i].hour);
            playSfx(Sfx::UiClick);
            return true;
        }
    }
    if (L.runClock.contains(x, y)) {
        debugRoom.clockRuns = !debugRoom.clockRuns;
        playSfx(Sfx::UiClick);
    } else if (L.nextView.contains(x, y)) {
        lookAtDebugSpot(debugRoom.spot + 1);
        playSfx(Sfx::UiClick);
    } else if (L.hideMenus.contains(x, y)) {
        debugRoom.hideMenus = true;
        playSfx(Sfx::UiClick);
    } else if (L.follow.contains(x, y)) {
        followUnit = randomUnitToFollow(world, followUnit);
        playSfx(Sfx::UiClick);
    } else if (L.exit.contains(x, y)) {
        debugRoomExit();
    }
    return true;
}

void App::drawDebugRoomPanel() {
    if (screen != Screen::Playing || !debugRoom.active || capture.on) return;
    const DebugRoomLayout L = layoutDebugRoom(winW, winH, debugRoom);
    const float s = uiScaleFor((float)winH);
    const RGBA gray{ 0.80f, 0.72f, 0.64f, 1.0f }, gold{ 1.0f, 0.78f, 0.30f, 1.0f };
    const float textH = renderer.listTextHeight("Ag");
    renderer.drawThemedPanel(L.panel);
    renderer.drawListText(renderer.fitListText(lang("UILABEL_DEBUG_ROOM"), L.title.w), L.title.x, L.title.y + (L.title.h - textH) * 0.5f, gold);
    if (!debugRoom.folded) drawFightCharts();   // first, so the banner below is drawn over them
    // A stopped fight says so at the top of the screen, so it never looks frozen: over (and who is left), or paused
    if (debugRoom.live && debugRoom.started && !debugRoom.running) {
        std::string line, hint;
        if (debugRoom.decidedAt >= 0.0) {
            std::string left;
            for (const DebugRoom::Side& side : debugRoom.sides) {
                bool up = false;
                for (ObjectId e : world.view<Entity>()) {
                    if (factionOf(world, e) == side.faction && standingUp(world, e)) { up = true; break; }
                }
                if (up) left += (left.empty() ? "" : ", ") + side.name;
            }
            line = langf("UILABEL_DEBUG_FIGHT_OVER", { std::to_string((int)std::lround(debugRoom.decidedAt)), left.empty() ? lang("UILABEL_DEBUG_NOBODY") : left });
            hint = lang("UILABEL_DEBUG_FIGHT_OVER_HINT");
        } else {
            line = langf("UILABEL_DEBUG_PAUSED_AT", { std::to_string((int)std::lround(debugRoom.liveSeconds)) });
            hint = lang("UILABEL_DEBUG_PAUSED_HINT");
        }
        const float bw = std::min((float)winW * 0.5f, std::max(renderer.listTextWidth(line), renderer.listTextWidth(hint)) + 40.0f * s);
        const Rect banner{ ((float)winW - bw) * 0.5f, 12.0f * s, bw, 2.0f * textH + 28.0f * s };
        renderer.drawThemedPanel(banner);
        const std::string l1 = renderer.fitListText(line, bw - 24.0f * s), l2 = renderer.fitListText(hint, bw - 24.0f * s);
        renderer.drawListText(l1, banner.x + (bw - renderer.listTextWidth(l1)) * 0.5f, banner.y + 10.0f * s, gold);
        renderer.drawListText(l2, banner.x + (bw - renderer.listTextWidth(l2)) * 0.5f, banner.y + 14.0f * s + textH, gray);
    }
    renderer.drawToggleButton(L.helpButton, "?", debugRoom.helpOpen);
    renderer.drawButton(L.fold, debugRoom.folded ? "+" : "-", true);
    if (debugRoom.folded) return;
    // A section's heading: its name, and a faint line to the panel's edge; one that folds says + or - at its end
    auto heading = [&](const Rect& r, const char* key, int folds) {
        const std::string name = lang(key);
        const float ty = r.y + (r.h - textH) * 0.5f;
        renderer.drawListText(name, r.x, ty, gray);
        const float lx = r.x + renderer.listTextWidth(name) + 6.0f * s, rx = r.x + r.w - (folds ? 16.0f * s : 0.0f);
        if (rx > lx) renderer.drawLine2D(lx, r.y + r.h * 0.5f, rx, r.y + r.h * 0.5f, 1.0f, RGBA{ 1.0f, 1.0f, 1.0f, 0.15f });
        if (folds) renderer.drawListText(folds > 0 ? "-" : "+", r.x + r.w - 10.0f * s, ty, gold);
    };
    heading(L.sceneHead, "UILABEL_DEBUG_SECTION_SCENE", 0);
    if (L.live) heading(L.fightHead, "UILABEL_DEBUG_SECTION_FIGHT", 0);
    heading(L.timeHead, "UILABEL_DEBUG_SECTION_TIME", debugRoom.timeOpen ? 1 : -1);
    for (int i = 0; i < DEBUG_SCENE_COUNT; ++i) {
        if (L.scenes[i].w > 0.0f) renderer.drawToggleButton(L.scenes[i], renderer.fitListText(lang(DEBUG_SCENE_LABELS[i]), L.scenes[i].w - 4.0f * s), debugRoom.scene == i);
    }
    if (DEBUG_SCENE_COUNT > DEBUG_SCENE_ROWS) {
        // The list's bar: where the rows shown are among all the scenes (the wheel over the list scrolls it)
        const Rect bar{ L.sceneList.x + L.sceneList.w - 4.0f * s, L.sceneList.y, 4.0f * s, L.sceneList.h };
        const float knobH = bar.h * (float)DEBUG_SCENE_ROWS / (float)DEBUG_SCENE_COUNT;
        const float knobY = bar.y + (bar.h - knobH) * (float)debugRoom.sceneScroll / (float)(DEBUG_SCENE_COUNT - DEBUG_SCENE_ROWS);
        renderer.drawRect(bar, RGBA{ 1.0f, 1.0f, 1.0f, 0.10f });
        renderer.drawRect(Rect{ bar.x, knobY, bar.w, knobH }, gold);
    }
    if (L.live) {
        for (int i = 0; i < L.setUpCount; ++i) {
            renderer.drawToggleButton(L.setUps[i], renderer.fitListText(lang(setUpLabel(debugRoom.scene, i)), L.setUps[i].w - 4.0f * s), debugRoom.variant == i);
        }
        renderer.drawButton(L.startPause, renderer.fitListText(lang(debugRoom.running ? "UILABEL_DEBUG_PAUSE" : "UILABEL_DEBUG_START"), L.startPause.w - 4.0f * s), true);
        renderer.drawButton(L.reset, renderer.fitListText(lang("UILABEL_DEBUG_RESET"), L.reset.w - 4.0f * s), true);
        const bool autoShown = debugRoom.autoSpeed && debugRoom.scene == (int)DebugScene::Siege;
        renderer.drawButton(L.speed, renderer.fitListText(langf(autoShown ? "UILABEL_DEBUG_SPEED_AUTO" : "UILABEL_DEBUG_SPEED", { std::to_string(debugRoom.speed) }), L.speed.w - 4.0f * s), true);
        if (L.tourRow) {
            static const char* TOUR_LABELS[3] = { "UILABEL_DEBUG_TOUR_ALTARS", "UILABEL_DEBUG_TOUR_UNITS", "UILABEL_DEBUG_TOUR_BOTH" };
            for (int i = 0; i < 3; ++i) renderer.drawToggleButton(L.tour[i], renderer.fitListText(lang(TOUR_LABELS[i]), L.tour[i].w - 4.0f * s), siegeTourMode() == i);
        }
        // Each side's units standing, then the time run (and when the fight was decided)
        float sy = L.status.y;
        const float lineH = L.status.h / (float)std::max(1, L.statusShown + 1);
        const int sideCount = (int)debugRoom.sides.size();
        debugRoom.sideScroll = std::clamp(debugRoom.sideScroll, 0, std::max(0, sideCount - L.statusShown));
        if (sideCount > L.statusShown && L.statusShown > 0) {
            // A thin bar at the right: where the shown lines are among them all (the wheel over the list scrolls it)
            const float barH = (float)L.statusShown * lineH;
            const float knobH = barH * (float)L.statusShown / (float)sideCount;
            const float knobY = L.status.y + (barH - knobH) * (float)debugRoom.sideScroll / (float)(sideCount - L.statusShown);
            renderer.drawRect(Rect{ L.status.x + L.status.w - 4.0f * s, L.status.y, 4.0f * s, barH }, RGBA{ 1.0f, 1.0f, 1.0f, 0.10f });
            renderer.drawRect(Rect{ L.status.x + L.status.w - 4.0f * s, knobY, 4.0f * s, knobH }, RGBA{ 1.0f, 0.78f, 0.30f, 0.8f });
        }
        for (int n = debugRoom.sideScroll; n < std::min(sideCount, debugRoom.sideScroll + L.statusShown); ++n) {
            const DebugRoom::Side& side = debugRoom.sides[(size_t)n];
            int up = 0;
            for (ObjectId e : world.view<Entity>()) up += (factionOf(world, e) == side.faction && standingUp(world, e)) ? 1 : 0;
            const std::string text = langf("UILABEL_DEBUG_SIDE", { side.name, std::to_string(up), std::to_string(side.brought) });
            renderer.drawListText(renderer.fitListText(text, L.status.w - 8.0f * s), L.status.x, sy, sideColor(side.faction));
            sy += lineH;
        }
        char secs[32];
        std::snprintf(secs, sizeof secs, "%.0f", debugRoom.liveSeconds);
        std::string when = langf("UILABEL_DEBUG_RUN_TIME", { secs });
        if (debugRoom.decidedAt >= 0.0) {
            std::snprintf(secs, sizeof secs, "%.0f", debugRoom.decidedAt);
            when = langf("UILABEL_DEBUG_DECIDED", { secs });
        }
        renderer.drawListText(renderer.fitListText(when, L.status.w), L.status.x, sy, gold);
    }
    if (debugRoom.timeOpen) {
        renderer.drawButton(L.hourDown, "-", true);
        renderer.drawButton(L.hourBox, langf("UILABEL_DEBUG_HOUR", { formatTime(gs.clockSeconds) }), true, false);
        renderer.drawButton(L.hourUp, "+", true);
        for (int i = 0; i < 4; ++i) renderer.drawButton(L.presets[i], renderer.fitListText(lang(HOUR_PRESETS[i].key), L.presets[i].w - 4.0f * s), true);
        renderer.drawToggleButton(L.runClock, renderer.fitListText(lang("UILABEL_DEBUG_RUN_CLOCK"), L.runClock.w - 4.0f * s), debugRoom.clockRuns);
        renderer.drawButton(L.nextView, renderer.fitListText(langf("UILABEL_DEBUG_NEXT_VIEW", { std::to_string(debugRoom.spot + 1), std::to_string(debugRoom.spots.size()) }),
                                                             L.nextView.w - 4.0f * s), true);
        renderer.drawButton(L.hideMenus, lang("UILABEL_DEBUG_HIDE_MENUS"), true);
    }
    renderer.drawToggleButton(L.follow, renderer.fitListText(lang(followUnit != NO_OBJECT ? "UILABEL_DEBUG_FOLLOW_NEXT" : "UILABEL_DEBUG_FOLLOW_UNIT"), L.follow.w - 4.0f * s), followUnit != NO_OBJECT);
    renderer.drawButton(L.exit, lang("UILABEL_BLUEPRINT_EXIT"), true);
    if (!debugRoom.helpOpen) return;
    float y = L.help.y;
    for (const std::string& text : renderer.wrapListText(lang(debugRoom.live ? "UILABEL_DEBUG_LIVE_HELP" : "UILABEL_DEBUG_ROOM_HELP"), L.help.w)) {
        renderer.drawListText(text, L.help.x, y, gray);
        y += textH + 2.0f * s;
    }
}

// The scene a KOBOLD_CAPTURE value names (app_capture.cpp), or -1
long long debugFramesSeen() { return framesSeen; }

bool debugSceneIsSiege(int scene) { return scene == (int)DebugScene::Siege; }

int App::chatRoomSpeed() const {
    if (!debugRoom.active || debugRoom.scene != (int)DebugScene::Dialogue) return -1;
    return debugRoom.running ? std::max(1, debugRoom.speed) : 0;
}

int debugSetUpNamed(int scene, const std::string& name) {
    for (int i = 0; i < setUpCount(scene); ++i) {
        if (name == setUpKey(scene, i)) return i;
    }
    return -1;
}

int debugSceneNamed(const char* name) {
    if (!name) return -1;
    for (int i = 0; i < DEBUG_SCENE_COUNT; ++i) {
        if (std::string(name) == DEBUG_SCENE_KEYS[i]) return i;
    }
    return -1;
}

int debugTestsScene() { return (int)DebugScene::Tests; }
int debugCustomScene() { return (int)DebugScene::Custom; }
