#include "app.h"
#include "build_test.h"
#include "debug_log.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include "biome.h"
#include "chunk_source.h"
#include "building.h"
#include "calendar.h"
#include "level.h"
#include "map_theme.h"
#include "play_state.h"
#include "systems.h"
#include "surface_tiles.h"

// A measuring run, for comparing what the graphics options cost. Started by setting the environment variable
// KOBOLD_BENCH before launching: the game switches Debug logging on, loads the newest save, shows it from each camera
// view with each of the build test's cases (app_build_test.cpp) for a few seconds, writes the times to the debug log
// under [bench], and quits. The game itself is not saved.
namespace {
constexpr int VIEW_COUNT = 2;
constexpr const char* VIEW_NAMES[VIEW_COUNT] = { "as saved", "pulled back, looking out to the horizon" };
constexpr Uint64 SETTLE_MS = 1000, MEASURE_MS = 3000;

// KOBOLD_BENCH=grass: for comparing ways of drawing the ground. An 8192-tile map of nothing but grass on gentle hills, at noon with
// no clouds (their shadows would move between pictures), seen from GRASS_VIEWS at its middle, each measured for longer than the save's
// views and saved as a picture, screenshots/<KOBOLD_BENCH_TAG or "grass">_<view>.png, menus hidden. Debug logging is put back after.
// It runs with vsync off but held to GRASS_BENCH_FPS (app.h): flat out, a fast card draws thousands of frames a second and some whine
// audibly. What is compared is the card's own time for each pass, which the cap doesn't change.
constexpr int GRASS_MAP = 8192;
constexpr Uint64 GRASS_SETTLE_MS = 2500, GRASS_MEASURE_MS = 4000;
struct GrassView { const char* key; const char* name; float distance, pitch; };
constexpr GrassView GRASS_VIEWS[] = {
    { "1close", "close", 6.0f, 0.75f },
    { "2near", "near", 18.0f, 0.70f },
    { "3mid", "middle", 45.0f, 0.60f },
    { "4far", "far", 110.0f, 0.45f },
    { "5horizon", "pulled back to the horizon", 150.0f, 0.30f },
    { "6low", "low, along the ground", 12.0f, 0.15f },
};
constexpr int GRASS_VIEW_COUNT = (int)(sizeof GRASS_VIEWS / sizeof GRASS_VIEWS[0]);

class GrassBenchSource : public ChunkSource {
public:
    GrassBenchSource() {
        surface_.ground = surfaceTilePixels(GROUND_TILE_SPEC);
        surface_.water = surfaceTilePixels(WATER_TILE_SPEC);
        theme_.cloudsShown = 0;
    }
    int size() const override { return GRASS_MAP; }
    float floorY() const override { return -2.0f; }
    const WorldSurface& surface() const override { return surface_; }
    bool streamed() const override { return true; }
    const MapTheme* theme() const override { return &theme_; }
    bool fill(int cx, int cz, ChunkData& out) const override {
        out = emptyChunk(cx, cz);
        for (int j = 0; j < CHUNK_TILES; ++j) {
            for (int i = 0; i < CHUNK_TILES; ++i) {
                const float x = (float)(cx * CHUNK_TILES + i), z = (float)(cz * CHUNK_TILES + j);
                const size_t o = (size_t)j * CHUNK_TILES + i;
                out.biome[o] = (uint8_t)Biome::Grass;
                // Broad patches of thicker and thinner growth, as a generated map's grass has
                const float patch = 0.5f + 0.5f * std::sin(x * 0.031f + 0.7f) * std::sin(z * 0.027f + 1.9f);
                out.veg[o] = (uint8_t)(200.0f + 55.0f * patch);
                out.walk[o] = 1;
            }
        }
        for (int j = 0; j < CHUNK_CORNERS; ++j) {
            for (int i = 0; i < CHUNK_CORNERS; ++i) {
                const float x = (float)(cx * CHUNK_TILES + i), z = (float)(cz * CHUNK_TILES + j);
                out.heights[(size_t)j * CHUNK_CORNERS + i] =
                    2.0f + 1.2f * std::sin(x * 0.021f + 1.3f) * std::sin(z * 0.017f) + 0.6f * std::sin((x + z) * 0.043f);
            }
        }
        return true;
    }

private:
    WorldSurface surface_;
    MapTheme theme_;
};
}

// The ground test map (the control command groundtest): every pair of ground types side by side, strips where each family's
// kinds run in order, and a beach going down into the sea, all flat or nearly, with nothing on it. See docs/debug-room.md.
constexpr int GROUND_TEST_MAP = 512;
constexpr int GROUND_TEST_CELL = 24;   // each pair's square, at (16 + column * CELL, 16 + row * CELL): its row's type on the left
const Biome GROUND_TEST_TYPES[] = { Biome::Grass, Biome::Forest, Biome::Sand, Biome::Desert, Biome::Beach,
                                    Biome::Snow,  Biome::Rock,   Biome::Gravel, Biome::Clay, Biome::AridSoil };
constexpr int GROUND_TEST_TYPE_COUNT = (int)(sizeof GROUND_TEST_TYPES / sizeof GROUND_TEST_TYPES[0]);
// The kind strips: grass, sand and snow, one above the other, the kinds running along x (Renderer::setKindRamp)
constexpr float GROUND_TEST_RAMP[4] = { 280.0f, 16.0f, 500.0f, 216.0f };
constexpr int GROUND_TEST_SHORE_Z = 250;   // grass down to here, then beach going into the sea
// Below the pairs (x 16 to 256 from z 270): a two-tile cliff at z 300 and a steep ten-tile slope at z 340, each 4 high, with grass
// (x 16 to 96), grass below and snow above (96 to 176) and sand (176 to 256), to see steep ground turn to rock
constexpr int GROUND_TEST_STEP_Z = 270;

class GroundTestSource : public ChunkSource {
public:
    GroundTestSource() {
        surface_.ground = surfaceTilePixels(GROUND_TILE_SPEC);
        surface_.water = surfaceTilePixels(WATER_TILE_SPEC);
        theme_.cloudsShown = 0;
    }
    int size() const override { return GROUND_TEST_MAP; }
    float floorY() const override { return -6.0f; }
    const WorldSurface& surface() const override { return surface_; }
    bool streamed() const override { return false; }
    const MapTheme* theme() const override { return &theme_; }
    static Biome typeAt(int x, int z) {
        const int span = GROUND_TEST_CELL * GROUND_TEST_TYPE_COUNT;
        if (x >= 16 && z >= 16 && x < 16 + span && z < 16 + span) {
            const int col = (x - 16) / GROUND_TEST_CELL, row = (z - 16) / GROUND_TEST_CELL;
            const int lx = (x - 16) % GROUND_TEST_CELL, lz = (z - 16) % GROUND_TEST_CELL;
            const float wave = 3.0f * std::sin((float)lz * 0.45f + (float)row);
            return (float)lx + wave < GROUND_TEST_CELL * 0.5f ? GROUND_TEST_TYPES[row] : GROUND_TEST_TYPES[col];
        }
        if (x >= (int)GROUND_TEST_RAMP[0] && x < (int)GROUND_TEST_RAMP[2] && z >= (int)GROUND_TEST_RAMP[1] && z < (int)GROUND_TEST_RAMP[3]) {
            const int strip = (z - (int)GROUND_TEST_RAMP[1]) * 3 / (int)(GROUND_TEST_RAMP[3] - GROUND_TEST_RAMP[1]);
            return strip == 0 ? Biome::Grass : strip == 1 ? Biome::Desert : Biome::Snow;
        }
        if (x >= 280 && x < 500 && z >= GROUND_TEST_SHORE_Z) return Biome::Beach;
        if (x >= 16 && x < 256 && z >= GROUND_TEST_STEP_Z) {
            if (x >= 176) return Biome::Sand;
            if (x >= 96 && z >= 301) return Biome::Snow;
        }
        return Biome::Grass;
    }
    static float heightAt(int x, int z) {
        float h = 1.2f + 0.15f * std::sin((float)x * 0.11f) * std::sin((float)z * 0.13f);
        if (x >= 276 && x < 504 && z >= GROUND_TEST_SHORE_Z) h = 1.2f - 4.5f * std::min(1.0f, (float)(z - GROUND_TEST_SHORE_Z) / 60.0f);
        if (x >= 12 && x < 260 && z >= GROUND_TEST_STEP_Z) {
            h = 1.2f + 4.0f * std::clamp((float)(z - 300) / 2.0f, 0.0f, 1.0f) + 4.0f * std::clamp((float)(z - 340) / 10.0f, 0.0f, 1.0f);
        }
        return h;
    }
    bool fill(int cx, int cz, ChunkData& out) const override {
        out = emptyChunk(cx, cz);
        for (int j = 0; j < CHUNK_TILES; ++j) {
            for (int i = 0; i < CHUNK_TILES; ++i) {
                const int x = cx * CHUNK_TILES + i, z = cz * CHUNK_TILES + j;
                const size_t o = (size_t)j * CHUNK_TILES + i;
                const Biome b = typeAt(x, z);
                out.biome[o] = (uint8_t)b;
                out.veg[o] = b == Biome::Grass ? 225 : b == Biome::Forest ? 250 : 0;
                out.walk[o] = 1;
            }
        }
        for (int j = 0; j < CHUNK_CORNERS; ++j) {
            for (int i = 0; i < CHUNK_CORNERS; ++i) {
                out.heights[(size_t)j * CHUNK_CORNERS + i] = heightAt(cx * CHUNK_TILES + i, cz * CHUNK_TILES + j);
            }
        }
        return true;
    }

private:
    WorldSurface surface_;
    MapTheme theme_;
};

void App::openEmptyGround(std::shared_ptr<const ChunkSource> source, const MapChoice& choice) {
    play::resetPlayState();
    world = World{};
    const float half = (float)source->size() * 0.5f + 0.5f;
    terrain.open(std::move(source));
    renderer.uploadTerrain(terrain);
    gs = GameState{};
    gs.clockSeconds = 12.0 * SECONDS_PER_HOUR;
    currentMap = choice;
    terrain.prepareNav();
    refreshBuildingTiles(world, terrain);
    rebuildBlocking(world, terrain);
    enterLevel();
    groundView = true;
    cam.focusX = cam.focusZ = half;
    cam.focusY = terrain.heightAt(cam.focusX, cam.focusZ);
    primeStreaming(world, terrain, cam);
    screen = Screen::Playing;
}

void App::openGroundTest() {
    openEmptyGround(std::make_shared<GroundTestSource>(), MapChoice{ MAP_SOURCE_DUNGEON, "groundtest", "ground test", "groundtest" });
    renderer.setKindRamp(GROUND_TEST_RAMP[0], GROUND_TEST_RAMP[1], GROUND_TEST_RAMP[2], GROUND_TEST_RAMP[3]);
}

void App::benchOpenGrass() {
    play::resetPlayState();
    world = World{};
    terrain.open(std::make_shared<GrassBenchSource>());
    renderer.uploadTerrain(terrain);
    gs = GameState{};
    gs.clockSeconds = 12.0 * SECONDS_PER_HOUR;
    currentMap = MapChoice{ MAP_SOURCE_DUNGEON, "grassbench", "grass bench", "grassbench" };
    terrain.prepareNav();
    refreshBuildingTiles(world, terrain);
    rebuildBlocking(world, terrain);
    enterLevel();
    cam.focusX = cam.focusZ = GRASS_MAP * 0.5f + 0.5f;
    cam.focusY = terrain.heightAt(cam.focusX, cam.focusZ);
    primeStreaming(world, terrain, cam);
    screen = Screen::Playing;
}

void App::benchStart() {
    const char* mode = std::getenv("KOBOLD_BENCH");
    if (!mode) return;
    bench.grass = std::string(mode) == "grass";
    bench.wasLogging = settings.debugLogging;
    if (!settings.debugLogging) {
        settings.debugLogging = true;
        saveSettingsFile();
    }
    SDL_GetWindowSizeInPixels(window, &winW, &winH);
    debugLogFrame();
    if (bench.grass) {
        benchOpenGrass();
        SDL_GL_SetSwapInterval(0);
        bench.on = true;
        bench.step = 0;
        bench.since = SDL_GetTicks();
        bench.saved = cam;
        debuglog::line("bench", "start: grass, %s. Empty %d-tile grass map, %d views, %.0f s each, vsync off, held to %d FPS. Times are milliseconds a frame: avg "
                       "and worst for the whole frame, ground for what the card spends on the ground, card for all its timed passes together.",
                       std::getenv("KOBOLD_BENCH_TAG") ? std::getenv("KOBOLD_BENCH_TAG") : "grass", GRASS_MAP, GRASS_VIEW_COUNT,
                       (double)GRASS_MEASURE_MS / 1000.0, GRASS_BENCH_FPS);
        return;
    }
    const std::vector<SaveSummary> found = listSaves();
    if (found.empty()) {
        debuglog::line("bench", "%s: no save to load, nothing measured", BUILD_TEST_NAME);
        return;
    }
    loadSave(found.front().path);
    if (screen != Screen::Playing) {
        debuglog::line("bench", "%s: the newest save (%s) did not load, nothing measured", BUILD_TEST_NAME, found.front().name.c_str());
        return;
    }
    SDL_GL_SetSwapInterval(0);
    bench.on = true;
    bench.step = 0;
    bench.since = SDL_GetTicks();
    bench.saved = cam;
    debuglog::line("bench", "start: %s. Save \"%s\". %d cases from %d views, %.0f s each, vsync and the FPS limit off. "
                   "Times are milliseconds a frame: frame is the whole frame, the rest what the card spends on that surface.",
                   BUILD_TEST_NAME, found.front().name.c_str(), BUILD_TEST_CASE_COUNT, VIEW_COUNT, (double)MEASURE_MS / 1000.0);
}

void App::benchFrame() {
    if (!bench.on) return;
    if (bench.grass) {
        benchGrassFrame();
        return;
    }
    const int view = bench.step / BUILD_TEST_CASE_COUNT;
    const BenchCase& c = BUILD_TEST_CASES[bench.step % BUILD_TEST_CASE_COUNT];
    cam = bench.saved;
    if (view == 1) {
        cam.distance = 150.0f;
        cam.pitch = 0.30f;
    }
    bench.clouds = c.clouds;
    bench.shadows = c.shadows;
    bench.varied = c.varied;
    bench.renderScale = c.renderScale;
    renderer.setSurfaceBands(c.bands);

    const Uint64 now = SDL_GetTicks();
    const Uint64 spent = now - bench.since;
    if (!bench.measuring && spent >= SETTLE_MS) {
        bench.measuring = true;
        bench.frames = 0;
        bench.ground = bench.water = bench.cloudMs = bench.models = bench.fires = bench.ui = 0.0;
        bench.measureSince = SDL_GetPerformanceCounter();
    }
    if (!bench.measuring) return;
    const Renderer::PassTimes times = renderer.passTimes();
    bench.ground += times.ground;
    bench.water += times.water;
    bench.cloudMs += times.clouds;
    bench.models += times.models;
    bench.fires += times.fires;
    bench.ui += times.ui;
    ++bench.frames;
    if (spent < SETTLE_MS + MEASURE_MS) return;

    const double seconds = (double)(SDL_GetPerformanceCounter() - bench.measureSince) / (double)SDL_GetPerformanceFrequency();
    const double frames = (double)bench.frames;
    float ex, ey, ez;
    cam.eye(ex, ey, ez);
    if (bench.step % BUILD_TEST_CASE_COUNT == 0) {
        debuglog::line("bench", "view %d, %s: camera at %.0f, %.0f, %.0f, %.0f from its focus, pitch %.2f", view + 1, VIEW_NAMES[view],
                       ex, ey, ez, cam.distance, cam.pitch);
    }
    debuglog::line("bench", "view %d | %-36s | frame %6.2f (%3.0f FPS) | ground %6.2f | water %5.2f | clouds %5.2f | models %5.2f | fires %5.2f | interface %5.2f",
                   view + 1, c.name, seconds * 1000.0 / frames, frames / seconds, bench.ground / frames, bench.water / frames,
                   c.clouds ? bench.cloudMs / frames : 0.0, bench.models / frames, bench.fires / frames, bench.ui / frames);
    debugLogBuildTest();

    bench.measuring = false;
    bench.since = now;
    if (++bench.step < BUILD_TEST_CASE_COUNT * VIEW_COUNT) return;
    debuglog::line("bench", "end: %s", BUILD_TEST_NAME);
    renderer.setSurfaceBands(true);
    bench.on = false;
    bench.quit = true;
}

// One frame of a grass run: the view's camera, then (settled) its frames timed, then its line and its picture
void App::benchGrassFrame() {
    const GrassView& v = GRASS_VIEWS[bench.step];
    cam = bench.saved;
    cam.focusX = cam.focusZ = GRASS_MAP * 0.5f + 0.5f;
    cam.focusY = terrain.heightAt(cam.focusX, cam.focusZ);
    cam.distance = v.distance;
    cam.pitch = v.pitch;
    cam.yaw = 0.8f;
    gs.clockSeconds = 12.0 * SECONDS_PER_HOUR;   // noon throughout, so every view and every run has the same light
    bench.clouds = false;
    bench.shadows = false;
    bench.varied = true;
    bench.renderScale = 100;
    renderer.setSurfaceBands(true);

    const Uint64 now = SDL_GetTicks();
    const Uint64 spent = now - bench.since;
    const Uint64 counter = SDL_GetPerformanceCounter();
    if (!bench.measuring && spent >= GRASS_SETTLE_MS) {
        bench.measuring = true;
        bench.frames = 0;
        bench.worst = 0.0;
        bench.ground = bench.water = bench.cloudMs = bench.models = bench.fires = bench.ui = 0.0;
        bench.measureSince = counter;
        bench.lastFrame = counter;
        return;
    }
    if (!bench.measuring) return;
    const double frameMs = (double)(counter - bench.lastFrame) * 1000.0 / (double)SDL_GetPerformanceFrequency();
    bench.lastFrame = counter;
    bench.worst = std::max(bench.worst, frameMs);
    const Renderer::PassTimes times = renderer.passTimes();
    bench.ground += times.ground;
    bench.water += times.water;
    bench.cloudMs += times.clouds;
    bench.models += times.models;
    bench.fires += times.fires;
    bench.ui += times.ui;
    ++bench.frames;
    if (spent < GRASS_SETTLE_MS + GRASS_MEASURE_MS) return;

    const double seconds = (double)(counter - bench.measureSince) / (double)SDL_GetPerformanceFrequency();
    const double frames = (double)bench.frames;
    const char* tag = std::getenv("KOBOLD_BENCH_TAG") ? std::getenv("KOBOLD_BENCH_TAG") : "grass";
    const double card = (bench.ground + bench.water + bench.cloudMs + bench.models + bench.fires + bench.ui) / frames;
    debuglog::line("bench", "grass %s | view %-8s %-28s | avg %6.3f (%5.0f FPS) | worst %6.2f | ground %6.3f | card %6.3f", tag, v.key,
                   v.name, seconds * 1000.0 / frames, frames / seconds, bench.worst, bench.ground / frames, card);
    // This frame is still drawn from this view: its picture
    capture.name = std::string(tag) + "_" + v.key;
    screenshotPending = true;

    bench.measuring = false;
    bench.since = now;
    if (++bench.step < GRASS_VIEW_COUNT) return;
    debuglog::line("bench", "end: grass %s", tag);
    if (!bench.wasLogging) {
        settings.debugLogging = false;
        saveSettingsFile();
    }
    bench.on = false;
    bench.quit = true;
}