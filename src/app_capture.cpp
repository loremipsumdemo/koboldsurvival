#include "app.h"
#include "debug_log.h"

using namespace play;

// A picture run, for comparing how the game looks from one build to the next. Started by setting the environment
// variable KOBOLD_CAPTURE before launching: the game starts a new game on the first map with a random set-up, the
// Outpost and the party that scenario gives, lets it run for a few seconds, pauses it, and then saves one screenshot
// for each view below (the hour of the day, and where the camera is) to screenshots/capture_<name>.png beside the
// game, and quits. Nothing is saved. With no map made yet it makes the default one first.
namespace {
struct CaptureView {
    const char* name;
    float hour;       // of the day, 0 to 24
    float distance;   // the camera's, from the camp
    float pitch;
    float yaw;
    bool menus = false;   // the one view taken with the menus, panels and unit names on, to check them over the scene
};
constexpr CaptureView VIEWS[] = {
    { "day_close",    12.0f,  14.0f, 0.55f, 0.8f },
    { "day_camp",     12.0f,  38.0f, 0.60f, 0.8f },
    { "day_low",      12.0f,  26.0f, 0.18f, 2.4f },
    { "day_far",      12.0f, 140.0f, 0.30f, 0.8f },
    { "dusk_camp",    18.6f,  30.0f, 0.40f, 0.8f },
    { "night_close",  23.0f,  14.0f, 0.50f, 0.8f },
    { "night_camp",   23.0f,  38.0f, 0.55f, 0.8f },
    { "night_low",    23.0f,  26.0f, 0.18f, 2.4f },
    { "dawn_camp",     6.2f,  30.0f, 0.40f, 3.9f },
    { "menus",        23.0f,  38.0f, 0.55f, 0.8f, true },
};
constexpr int VIEW_COUNT = (int)(sizeof(VIEWS) / sizeof(VIEWS[0]));
// A Debug Room scene's pictures (KOBOLD_CAPTURE=light and so on) are worked out from its spots: see roomShots below.
constexpr Uint64 ROOM_SETTLE_MS = 1200;
constexpr Uint64 PLAY_MS = 6000, SETTLE_MS = 2500;
}

int debugSceneNamed(const char* name);   // app_debug_room.cpp

namespace {
// As few pictures as tell the most: each spot of the scene once, at the scene's own hour (each spot is a tight cluster
// that fills the view); the Light Test's first spot again at dusk and at noon, the Characters' at night for its torches;
// a low shot of the first spot across to the horizon; and one picture with the menus, panels and names on, to check them over the scene.
std::vector<App::Capture::Shot> roomShots(const std::string& room, float sceneHour, const std::vector<App::DebugRoom::Spot>& spots) {
    std::vector<App::Capture::Shot> out;
    auto add = [&](std::string name, float hour, const App::DebugRoom::Spot& s, bool menus, float pitch = 0.75f) {
        App::Capture::Shot shot;
        shot.name = std::move(name);
        shot.hour = hour;
        shot.x = s.x;
        shot.z = s.z;
        shot.distance = s.distance;
        shot.pitch = pitch;
        shot.menus = menus;
        out.push_back(shot);
    };
    if (spots.empty()) return out;
    for (const App::DebugRoom::Spot& s : spots) add(s.name, sceneHour, s, false);
    const App::DebugRoom::Spot& first = spots.front();
    if (room == "light") {
        add(first.name + "_dusk", 18.6f, first, false);
        add(first.name + "_noon", 12.0f, first, false);
    }
    if (room == "characters") add(first.name + "_night", 23.0f, first, false);
    // Low, nearly level, looking over the scene to the horizon: sky, fog and how far things show
    add(first.name + "_horizon", sceneHour, first, false, 0.12f);
    add("menus", sceneHour, first, true);
    return out;
}
}

void App::captureStart() {
    const char* asked = std::getenv("KOBOLD_CAPTURE");
    if (!asked) return;
    SDL_GetWindowSizeInPixels(window, &winW, &winH);
    // A Debug Room scene by its key: nothing to play first, the scene is as it was set out
    if (const int scene = debugSceneNamed(asked); scene >= 0) {
        openDebugRoom(scene);
        capture.on = true;
        capture.room = asked;
        capture.shots = roomShots(capture.room, (float)(gs.clockSeconds / SECONDS_PER_HOUR), debugRoom.spots);
        capture.step = 0;
        capture.since = SDL_GetTicks();
        capture.focusX = cam.focusX;
        capture.focusZ = cam.focusZ;
        return;
    }
    if (listMaps().empty()) makeDefaultWorld();
    else openMapPick();
    if (mapPreview) mapPreview->stop();
    if (layoutPlanner) layoutPlanner->stop();
    if (mapPick.maps.empty()) {
        debuglog::line("capture", "no map to start on, no pictures taken");
        capture.quit = true;
        return;
    }
    openParty(pendingMap);
    openPartyMenu();
    startMapLevel(pendingMap);
    if (screen != Screen::Playing) {
        debuglog::line("capture", "the new game did not start, no pictures taken");
        capture.quit = true;
        return;
    }
    capture.on = true;
    capture.step = -1;
    capture.since = SDL_GetTicks();
    capture.focusX = cam.focusX;
    capture.focusZ = cam.focusZ;
}

void App::captureFrame() {
    if (!capture.on) return;
    const Uint64 now = SDL_GetTicks();
    // First the game plays for a while, so the camp is at work when the pictures are taken
    if (capture.step < 0) {
        if (now - capture.since < PLAY_MS) return;
        session.paused = true;
        capture.step = 0;
        capture.since = now;
    }
    const bool room = !capture.room.empty();
    if (capture.step >= (room ? (int)capture.shots.size() : VIEW_COUNT)) {
        // The last picture is written by the frame that follows the one that asked for it
        if (!screenshotPending) {
            capture.on = false;
            capture.quit = true;
        }
        return;
    }
    followUnit = NO_OBJECT;
    std::string name;
    if (room) {
        const Capture::Shot& s = capture.shots[(size_t)capture.step];
        gs.clockSeconds = (double)s.hour * SECONDS_PER_HOUR;
        cam.focusX = s.x;
        cam.focusZ = s.z;
        cam.focusY = terrain.heightAt(s.x, s.z);
        cam.distance = s.distance;
        cam.pitch = s.pitch;
        cam.yaw = 0.8f;
        cam.clampState();
        capture.menus = s.menus;
        name = capture.room + "_" + s.name;
    } else {
        const CaptureView& v = VIEWS[capture.step];
        gs.clockSeconds = (double)v.hour * SECONDS_PER_HOUR;
        cam.focusX = capture.focusX;
        cam.focusZ = capture.focusZ;
        cam.distance = v.distance;
        cam.pitch = v.pitch;
        cam.yaw = v.yaw;
        capture.menus = v.menus;
        name = v.name;
    }
    if (screenshotPending || now - capture.since < (room ? ROOM_SETTLE_MS : SETTLE_MS)) return;
    capture.name = "capture_" + name;
    screenshotPending = true;
    ++capture.step;
    capture.since = now;
}
