#include "app.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include "build.h"
#include "build_plan.h"
#include "building.h"
#include "calendar.h"
#include "chunk_source.h"
#include "game_tables.h"
#include "geometry.h"
#include "items.h"
#include "light.h"
#include "mobs.h"
#include "spatial.h"
#include "selection.h"
#include "systems.h"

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

enum class DebugScene { Objects, Light, Characters, Buildings, Count };
constexpr int DEBUG_SCENE_COUNT = (int)DebugScene::Count;
constexpr const char* DEBUG_SCENE_KEYS[DEBUG_SCENE_COUNT] = { "objects", "light", "characters", "buildings" };
constexpr const char* DEBUG_SCENE_LABELS[DEBUG_SCENE_COUNT] = { "UILABEL_DEBUG_SCENE_OBJECTS", "UILABEL_DEBUG_SCENE_LIGHT",
                                                                "UILABEL_DEBUG_SCENE_CHARACTERS", "UILABEL_DEBUG_SCENE_BUILDINGS" };
constexpr int DEBUG_ROOM_AREA = 256;               // tiles each way
constexpr float DEBUG_VIEW_PITCH = 0.75f;   // the spots are seen from this far above level (radians)
constexpr double DEBUG_ROOM_HOUR_SECONDS = 4.0;    // real seconds a game hour takes while the clock runs

struct HourPreset {
    const char* key;
    float hour;
};
constexpr HourPreset HOUR_PRESETS[4] = { { "UILABEL_DEBUG_DAWN", 6.2f }, { "UILABEL_DEBUG_NOON", 12.0f },
                                         { "UILABEL_DEBUG_DUSK", 18.6f }, { "UILABEL_DEBUG_NIGHT", 23.0f } };

struct DebugRoomLayout {
    Rect panel, title, fold;
    Rect scenes[DEBUG_SCENE_COUNT];
    Rect hourDown, hourBox, hourUp;
    Rect presets[4];
    Rect runClock, nextView, hideMenus, exit, help;
};

DebugRoomLayout layoutDebugRoom(int W, int H, bool folded) {
    (void)W;
    const float s = uiScaleFor((float)H);
    const float pad = 8.0f * s, row = 26.0f * s, gap = 4.0f * s, w = 250.0f * s;
    DebugRoomLayout L;
    float y = 10.0f * s + pad;
    const float x = 10.0f * s + pad, inner = w - 2.0f * pad;
    layoutTitleClose(Rect{ 10.0f * s, 10.0f * s, w, 0.0f }, pad, row, L.title, L.fold);
    y += row + gap;
    if (!folded) {
        for (int i = 0; i < DEBUG_SCENE_COUNT; ++i) {
            L.scenes[i] = Rect{ x, y, inner, row };
            y += row + gap;
        }
        y += gap;
        L.hourDown = Rect{ x, y, row, row };
        L.hourBox = Rect{ x + row + gap, y, inner - 2.0f * (row + gap), row };
        L.hourUp = Rect{ x + inner - row, y, row, row };
        y += row + gap;
        const float pw = (inner - 3.0f * gap) / 4.0f;
        for (int i = 0; i < 4; ++i) L.presets[i] = Rect{ x + (float)i * (pw + gap), y, pw, row };
        y += row + gap;
        L.runClock = Rect{ x, y, inner, row };
        y += row + gap;
        L.nextView = Rect{ x, y, inner, row };
        y += row + gap;
        L.hideMenus = Rect{ x, y, inner, row };
        y += row + gap;
        L.exit = Rect{ x, y, inner, row };
        y += row + gap;
        L.help = Rect{ x, y, inner, row * 2.6f };
        y += L.help.h;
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

void App::openDebugRoom(int scene) {
    audio::stopTracks();
    resetPlayState();
    rng.gen.seed(12345u);   // the same scene every time
    world = World{};
    terrain.open(flatChunkSource(DEBUG_ROOM_AREA));
    renderer.uploadTerrain(terrain);
    currentMap = MapChoice{};
    gs = GameState{};
    enterLevel();
    debugRoom = DebugRoom{};
    debugRoom.active = true;
    buildDebugScene(scene);
}

void App::buildDebugScene(int scene) {
    scene = std::clamp(scene, 0, DEBUG_SCENE_COUNT - 1);
    // Everything there goes; the room is set out again from nothing
    world = World{};
    enterLevel();
    debugRoom.active = true;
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
        // Every saved Building Blueprint, as far apart as the widest, biggest in the middle
        int widest = 4;
        std::vector<Thing> buildings;
        for (size_t i = 0; i < plans().size(); ++i) {
            widest = std::max({ widest, plans()[i].w, plans()[i].d });
            buildings.push_back({ Put::Plan, (int)i });
        }
        setOut("all", buildings, (float)widest + 3.0f, 90.0f, 4.0f, 0);
        break;
    }
    case DebugScene::Count:
        break;
    }
    // Walls, floors and what blocks walking, worked out from what was put down (the game is not run to do it)
    if (world.count<Blueprint>() > 0) finishAllBlueprints(world, terrain);
    refreshBuildingTiles(world, terrain);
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

void App::updateDebugRoom() {
    if (debugRoom.clockRuns) gs.clockSeconds += (double)dt * SECONDS_PER_HOUR / DEBUG_ROOM_HOUR_SECONDS;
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
    if (k == SDLK_PAGEUP || k == SDLK_PAGEDOWN) {
        setHour(gs, std::floor(hourOf(gs) + 0.5) + (k == SDLK_PAGEUP ? 1.0 : -1.0));
        return true;
    }
    return false;
}

bool App::pressOnDebugRoom() {
    if (screen != Screen::Playing || !debugRoom.active || capture.on) return false;
    const float x = e.button.x, y = e.button.y;
    const DebugRoomLayout L = layoutDebugRoom(winW, winH, debugRoom.folded);
    if (!L.panel.contains(x, y)) return false;
    if (e.button.button != SDL_BUTTON_LEFT) return true;
    if (L.fold.contains(x, y)) {
        debugRoom.folded = !debugRoom.folded;
        playSfx(Sfx::UiClick);
        return true;
    }
    if (debugRoom.folded) return true;
    for (int i = 0; i < DEBUG_SCENE_COUNT; ++i) {
        if (L.scenes[i].contains(x, y)) {
            const bool runs = debugRoom.clockRuns;
            buildDebugScene(i);
            debugRoom.clockRuns = runs;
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
    } else if (L.exit.contains(x, y)) {
        debugRoomExit();
    }
    return true;
}

void App::drawDebugRoomPanel() {
    if (screen != Screen::Playing || !debugRoom.active || capture.on) return;
    const DebugRoomLayout L = layoutDebugRoom(winW, winH, debugRoom.folded);
    const float s = uiScaleFor((float)winH);
    const RGBA gray{ 0.80f, 0.72f, 0.64f, 1.0f }, gold{ 1.0f, 0.78f, 0.30f, 1.0f };
    const float textH = renderer.listTextHeight("Ag");
    renderer.drawThemedPanel(L.panel);
    renderer.drawListText(renderer.fitListText(lang("UILABEL_DEBUG_ROOM"), L.title.w), L.title.x, L.title.y + (L.title.h - textH) * 0.5f, gold);
    renderer.drawButton(L.fold, debugRoom.folded ? "+" : "-", true);
    if (debugRoom.folded) return;
    for (int i = 0; i < DEBUG_SCENE_COUNT; ++i) renderer.drawToggleButton(L.scenes[i], lang(DEBUG_SCENE_LABELS[i]), debugRoom.scene == i);
    renderer.drawButton(L.hourDown, "-", true);
    renderer.drawButton(L.hourBox, langf("UILABEL_DEBUG_HOUR", { formatTime(gs.clockSeconds) }), true, false);
    renderer.drawButton(L.hourUp, "+", true);
    for (int i = 0; i < 4; ++i) renderer.drawButton(L.presets[i], renderer.fitListText(lang(HOUR_PRESETS[i].key), L.presets[i].w - 4.0f * s), true);
    renderer.drawToggleButton(L.runClock, lang("UILABEL_DEBUG_RUN_CLOCK"), debugRoom.clockRuns);
    renderer.drawButton(L.nextView, langf("UILABEL_DEBUG_NEXT_VIEW", { std::to_string(debugRoom.spot + 1), std::to_string(debugRoom.spots.size()) }), true);
    renderer.drawButton(L.hideMenus, lang("UILABEL_DEBUG_HIDE_MENUS"), true);
    renderer.drawButton(L.exit, lang("UILABEL_BLUEPRINT_EXIT"), true);
    float y = L.help.y;
    for (const std::string& text : renderer.wrapListText(lang("UILABEL_DEBUG_ROOM_HELP"), L.help.w)) {
        renderer.drawListText(text, L.help.x, y, gray);
        y += textH + 2.0f * s;
    }
}

// The scene a KOBOLD_CAPTURE value names (app_capture.cpp), or -1
int debugSceneNamed(const char* name) {
    if (!name) return -1;
    for (int i = 0; i < DEBUG_SCENE_COUNT; ++i) {
        if (std::string(name) == DEBUG_SCENE_KEYS[i]) return i;
    }
    return -1;
}
