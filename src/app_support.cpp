#include "app_support.h"
#include <chrono>
#include <cmath>
#include "audio.h"
#include "fonts.h"
#include "renderer.h"
#include <cstdlib>
#include <ctime>
#include <exception>
#include <filesystem>
#include <GL/glew.h>
#include <SDL3/SDL_opengl.h>
#include <SDL3_image/SDL_image.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <vector>
#include "user_files.h"

std::string screenshotsDir() {
    const char* base = SDL_GetBasePath();
    return std::string(base ? base : "") + "screenshots";
}

std::string saveScreenshot(SDL_Window* window, const std::string& as) {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    if (w <= 0 || h <= 0) return "";

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    std::vector<unsigned char> pixels((size_t)w * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());

    const size_t rowBytes = (size_t)w * 4;
    std::vector<unsigned char> flipped(pixels.size());
    for (int y = 0; y < h; ++y) {
        std::copy_n(pixels.data() + (size_t)(h - 1 - y) * rowBytes, rowBytes, flipped.data() + (size_t)y * rowBytes);
    }
    for (size_t i = 3; i < flipped.size(); i += 4) flipped[i] = 255;

    std::error_code ec;
    const std::filesystem::path dir = std::filesystem::u8path(screenshotsDir());
    std::filesystem::create_directories(dir, ec);
    if (ec) return "";

    const std::time_t now = std::time(nullptr);
    const std::tm* tm = std::localtime(&now);
    char stamp[32] = "screenshot";
    if (tm) std::strftime(stamp, sizeof(stamp), "screenshot_%Y%m%d_%H%M%S", tm);
    std::string name = std::string(stamp) + ".png";
    if (!as.empty()) name = as + ".png";
    for (int n = 2; as.empty() && std::filesystem::exists(dir / name, ec); ++n) {
        name = std::string(stamp) + "_" + std::to_string(n) + ".png";
    }

    SDL_Surface* surface = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_ABGR8888, flipped.data(), (int)rowBytes);
    if (!surface) return "";
    const bool ok = IMG_SavePNG(surface, (dir / name).u8string().c_str());
    SDL_DestroySurface(surface);
    return ok ? name : "";
}

int fatalError(SDL_Window* window, const std::string& message) {
    SDL_Log("FATAL: %s", message.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Kobold Survival", message.c_str(), window);
    return 1;
}

void onTerminate() {
    std::string what = "an unknown error";
    if (std::exception_ptr ex = std::current_exception()) {
        try { std::rethrow_exception(ex); }
        catch (const std::exception& e) { what = e.what(); }
        catch (...) {}
    }
    fatalError(nullptr, "The game stopped on an error: " + what);
    std::abort();
}

void loadingFrame(SDL_Window* window, Renderer& renderer, float progress, const std::string& label,
                  const std::string& category, bool backdrop, float black) {
    SDL_PumpEvents();
    int winW, winH;
    SDL_GetWindowSizeInPixels(window, &winW, &winH);
    renderer.drawLoadingScreen(progress, winW, winH, label, category, backdrop);
    renderer.drawBlackOver(black, winW, winH);
    SDL_GL_SwapWindow(window);
}

void LoadingScreen::fade(float progress, bool toBlack) {
    // A first frame wholly black (or wholly clear), then the fade timed from when it showed: the first frame of a
    // screen is a slow one, and would otherwise use the fade up
    loadingFrame(window_, renderer_, progress, std::string(), what_, false, toBlack ? 0.0f : 1.0f);
    const Uint64 from = SDL_GetTicksNS();
    for (float t = 0.0f; t < 1.0f;) {
        t = std::min(1.0f, (float)(SDL_GetTicksNS() - from) / (float)FADE_NS);
        loadingFrame(window_, renderer_, progress, std::string(), what_, false, toBlack ? t : 1.0f - t);
    }
}

void LoadingScreen::show(float progress, const std::string& what) {
    what_ = what;
    if (!shown_) {
        shown_ = true;
        fade(progress, false);
        return;
    }
    loadingFrame(window_, renderer_, progress, std::string(), what_);
}

void LoadingScreen::fadeOut() {
    if (shown_) fade(1.0f, true);
}

SlowJob::SlowJob(SDL_Window* window, Renderer& renderer, std::string what)
    : window_(window), renderer_(renderer), screen_(window, renderer), what_(std::move(what)), startNs_(SDL_GetTicksNS()) {}

SlowJob::~SlowJob() {
    if (shown_) screen_.fadeOut();
}

void SlowJob::step(float progress) {
    constexpr Uint64 AFTER_NS = 1'000'000'000, EVERY_NS = 33'000'000;
    const Uint64 now = SDL_GetTicksNS();
    if (now - startNs_ < AFTER_NS || (shown_ && now - drawnNs_ < EVERY_NS)) return;
    if (!shown_) renderer_.pickLoadingArt();
    shown_ = true;
    screen_.show(std::clamp(progress, 0.0f, 1.0f), what_);
    drawnNs_ = SDL_GetTicksNS();
}

long long nowMs() {
    return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

constexpr Uint64 SFX_REPEAT_GAP_MS = 50;
static bool sfxMuted = false;
void setSfxMuted(bool muted) { sfxMuted = muted; }

void playSfx(Sfx s, float volume, float pan) {
    static Uint64 lastStart[(int)Sfx::Count] = {};
    static bool started[(int)Sfx::Count] = {};
    if (volume <= 0.0f || sfxMuted) return;
    const int i = (int)s;
    if (i >= 0 && i < (int)Sfx::Count) {
        const Uint64 now = SDL_GetTicks();
        if (started[i] && now - lastStart[i] < SFX_REPEAT_GAP_MS) return;
        started[i] = true;
        lastStart[i] = now;
    }
    const SfxInfo& info = sfxInfo(s);
    audio::playEffect(info.file, info.ui ? audio::Bus::Interface : audio::Bus::Effects, volume, pan);
}

constexpr float MENU_FONT_SCALE = 1.5f;
int menuFontPercent(int uiScale, int windowH) {
    const float grow = std::clamp(windowH / 720.0f, 1.0f, MENU_FONT_SCALE);
    return (int)std::lround(uiScale * grow);
}

UiFonts openUiFonts(int pct, const std::string& fontPath, const std::string& languageId) {
    const float size = 20.0f * pct / 100.0f;
    UiFonts f;
    f.hud = openFontChain(size, true, fontPath, languageId, f.owned);
    f.ui = openFontChain(size, true, fontPath, languageId, f.owned);
    f.list = openFontChain(size, true, fontPath, languageId, f.owned);
    return f;
}

void closeUiFonts(UiFonts& f) {
    closeFonts(f.owned);
    f.hud = f.ui = f.list = nullptr;
}
