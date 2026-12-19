#include "app.h"
#include <ctime>
#include <fstream>
#include <set>
#include <sstream>
#include <tuple>
#include "bombs.h"
#include "raid.h"
#include "building.h"
#include "calendar.h"
#include "chunk_source.h"
#include "commerce.h"
#include "factions.h"
#include "items.h"
#include "level.h"
#include "raid_mode.h"
#include "selection.h"
#include "systems.h"
#include "user_files.h"
#include "wheelbarrow.h"

using namespace play;

// Raid Mode (its rules are in raid_mode.h; docs/npc-bases-raid-mode-plan.md, part 4). The title screen's Raid Mode opens its screen:
// the defenders, the time (or a number of days), Titan Invasion, and the high scores for those, any town: each raid's town is a random
// one, unless the Custom tab's Manual seed is on (then the town's number is typed). Start lays the town on ground
// of its own and sets the raid out at dusk. While it runs a bar at the top shows the time left and the score; it is never saved, and
// leaving asks whether to give it up. At its end the world stops, the score goes in the high score file (raid_scores.txt in the user
// files, a line a raid) and a window shows it, with Again, New town and Title.

namespace {
std::string raidScoresPath() { return userFilesDir() + "/raid_scores.txt"; }

struct RaidScore {
    long long score = 0;
    unsigned seed = 0;
    int defenders = 0, hours = 0, demo = 0;
    std::string date, name;
};

// The file's lines: "raid <score> <town> <defenders> <hours> <mode> <date> <faction name>", mode 1 a Titan Invasion raid (its own
// tables) and 0 any other (DEMO raids are never written); any other line is skipped
std::vector<RaidScore> readRaidScores() {
    std::vector<RaidScore> out;
    std::ifstream in(std::filesystem::u8path(raidScoresPath()));
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream words(line);
        std::string word;
        RaidScore r;
        if (!(words >> word >> r.score >> r.seed >> r.defenders >> r.hours >> r.demo >> r.date) || word != "raid") continue;
        std::getline(words, r.name);
        const size_t start = r.name.find_first_not_of(' ');
        r.name = start == std::string::npos ? std::string() : r.name.substr(start);
        out.push_back(r);
    }
    return out;
}

// The table for some settings, any town (each raid's town is a random one), best first (of two equal scores, the one made first).
// Read again only when asked for other settings or after a score is written.
std::vector<RaidScore> cachedTable;
std::string cachedKey;
const std::vector<RaidScore>& raidTable(int defenders, int hours, int demo) {
    const std::string key = std::to_string(defenders) + " " + std::to_string(hours) + " " + std::to_string(demo);
    if (key == cachedKey) return cachedTable;
    cachedKey = key;
    cachedTable.clear();
    for (const RaidScore& r : readRaidScores()) {
        if (r.defenders == defenders && r.hours == hours && r.demo == demo) cachedTable.push_back(r);
    }
    std::stable_sort(cachedTable.begin(), cachedTable.end(), [](const RaidScore& a, const RaidScore& b) { return a.score > b.score; });
    return cachedTable;
}

// The missions' table: "mission <n> <seconds> <score> <date> <faction name>", seconds being how long it took at x1 (the game clock's
// time, so pausing or speeding up changes nothing); quickest first
struct MissionTime {
    int seconds = 0;
    long long score = 0;
    std::string date, name;
};
std::vector<MissionTime> missionTable(int mission) {
    std::vector<MissionTime> out;
    std::ifstream in(std::filesystem::u8path(raidScoresPath()));
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream words(line);
        std::string word;
        int n = 0;
        MissionTime m;
        if (!(words >> word >> n >> m.seconds >> m.score >> m.date) || word != "mission" || n != mission + 1) continue;
        std::getline(words, m.name);
        const size_t start = m.name.find_first_not_of(' ');
        m.name = start == std::string::npos ? std::string() : m.name.substr(start);
        out.push_back(m);
    }
    std::stable_sort(out.begin(), out.end(), [](const MissionTime& a, const MissionTime& b) { return a.seconds < b.seconds; });
    return out;
}

// Game seconds as the real seconds they take at x1
int realSecondsAtX1(double gameSeconds) { return (int)std::lround(gameSeconds / SECONDS_PER_HOUR * DAY_REAL_SECONDS / 24.0); }
std::string minutesText(int seconds) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "%d:%02d", seconds / 60, seconds % 60);
    return buf;
}

std::string todayText() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &now);
    char buf[16];
    std::strftime(buf, sizeof buf, "%Y-%m-%d", &tm);
    return buf;
}

// 12345 as 12,345
std::string groupedNumber(long long n) {
    const std::string digits = std::to_string(n < 0 ? -n : n);
    std::string out = n < 0 ? "-" : "";
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return out;
}

const char* const DEFENDER_KEYS[3] = { "UILABEL_RAID_DEFENDERS_EMPTY", "UILABEL_RAID_DEFENDERS_WATCH", "UILABEL_RAID_DEFENDERS_AWAKE" };
const char* const DEFENDER_TIP_KEYS[3] = { "UILABEL_RAID_EMPTY_TIP", "UILABEL_RAID_WATCH_TIP", "UILABEL_RAID_AWAKE_TIP" };
const char* const TIME_KEYS[3] = { "UILABEL_RAID_TIME_HALF_DAY", "UILABEL_RAID_TIME_DAY", "UILABEL_RAID_TIME_TWO_DAYS" };

// The Custom tab's numbers: bombers, haulers, each bomber's Bombs, its Mega and Omega Bombs, and the hours
constexpr int CUSTOM_ROWS = 5;
const char* const CUSTOM_KEYS[CUSTOM_ROWS] = { "UILABEL_RAID_CUSTOM_BOMBERS", "UILABEL_RAID_CUSTOM_HAULERS", "UILABEL_RAID_CUSTOM_BOMBS",
                                               "UILABEL_RAID_CUSTOM_BIG_BOMBS", "UILABEL_RAID_CUSTOM_HOURS" };
const char* const KIND_KEYS[RAID_KINDS] = { "UILABEL_RAID_KIND_TIMED", "UILABEL_RAID_KIND_ENDLESS", "UILABEL_RAID_KIND_CUSTOM", "UILABEL_RAID_KIND_MISSIONS" };

struct RaidScreenLayout {
    Rect box, heading;
    Rect kind[RAID_KINDS];   // the tabs: Timed, Endless, Custom, Missions
    Rect manualSeed, seedField;          // Custom only: Manual seed on or off, and the town's number (typed) when on
    Rect defLabel, def[3];
    Rect timeLabel, time[3];             // Timed only
    Rect daysLess, days, daysMore;       // Timed only: the fourth time choice, a number of days
    Rect titans;                         // Titan Invasion: on or off (not for Missions)
    Rect mission[RAID_MISSION_COUNT];    // Missions only, in place of the town, defenders and time
    Rect customLabel[CUSTOM_ROWS], customLess[CUSTOM_ROWS], customValue[CUSTOM_ROWS], customMore[CUSTOM_ROWS];   // Custom, on the right
    Rect scoresHeading, scores;
    Rect info;               // how long the raid lasts, who is home, what you have and the rules: under the choices, across the box, scrolled
    Rect back, start, demo;   // demo: the game's raider AI plays it (DEMO play), for watching
};

RaidScreenLayout layoutRaidScreen(int W, int H, int kind) {
    RaidScreenLayout L;
    const float s = uiScaleFor((float)H);
    const float bw = std::min((float)W - 40.0f * s, 940.0f * s), bh = std::min((float)H - 40.0f * s, 690.0f * s);
    L.box = Rect{ ((float)W - bw) * 0.5f, ((float)H - bh) * 0.5f, bw, bh };
    const float pad = 18.0f * s, rowH = 36.0f * s, labelH = 26.0f * s, gap = 8.0f * s, btnH = 40.0f * s, skip = 12.0f * s;
    L.heading = Rect{ L.box.x + pad, L.box.y + pad, bw - 2.0f * pad, 28.0f * s };
    const float x = L.box.x + pad;
    const float tabW = (bw - 2.0f * pad - (float)(RAID_KINDS - 1) * gap) / (float)RAID_KINDS;
    const float tabY = L.heading.y + L.heading.h + 8.0f * s;
    for (int i = 0; i < RAID_KINDS; ++i) L.kind[i] = Rect{ x + (float)i * (tabW + gap), tabY, tabW, rowH };
    const float leftW = (bw - 3.0f * pad) * 0.56f;
    const float top = tabY + rowH + 14.0f * s, bottom = L.box.y + bh - pad - btnH - 12.0f * s;
    const float rightX = x + leftW + pad, rightW = bw - 3.0f * pad - leftW;
    float y = top;
    if (kind == (int)RaidKind::Mission) {
        for (int i = 0; i < RAID_MISSION_COUNT; ++i) {
            L.mission[i] = Rect{ x, y, leftW, rowH };
            y += rowH + gap;
        }
        y += skip - gap;
    } else {
        if (kind == (int)RaidKind::Custom) {
            const float half = (leftW - gap) * 0.5f;
            L.manualSeed = Rect{ x, y, half, rowH };
            L.seedField = Rect{ x + half + gap, y, half, rowH };
            y += rowH + skip;
        }
        const float third = (leftW - 2.0f * gap) / 3.0f;
        L.defLabel = Rect{ x, y, leftW, labelH };
        y += labelH;
        for (int i = 0; i < 3; ++i) L.def[i] = Rect{ x + (float)i * (third + gap), y, third, rowH };
        y += rowH + skip;
        if (kind == (int)RaidKind::Timed) {
            // Half a day, a day, two days; under them a number of days of your own: less, the days, more
            L.timeLabel = Rect{ x, y, leftW, labelH };
            y += labelH;
            for (int i = 0; i < 3; ++i) L.time[i] = Rect{ x + (float)i * (third + gap), y, third, rowH };
            y += rowH + gap;
            L.daysLess = Rect{ x, y, rowH, rowH };
            L.days = Rect{ x + rowH + gap, y, third, rowH };
            L.daysMore = Rect{ L.days.x + third + gap, y, rowH, rowH };
            y += rowH + skip;
        }
        L.titans = Rect{ x, y, leftW, rowH };
        y += rowH + skip;
    }
    L.scoresHeading = Rect{ rightX, top, rightW, labelH };
    const float scoresY = top + labelH + 4.0f * s;
    // Custom: a row for each number, its name, then less, the number and more
    const float btn = rowH, valW = 56.0f * s;
    for (int i = 0; i < CUSTOM_ROWS; ++i) {
        const float ry = scoresY + (float)i * (rowH + gap);
        const float rx = rightX + rightW - btn - valW - btn - 2.0f * gap;
        L.customLabel[i] = Rect{ rightX, ry, std::max(0.0f, rx - rightX - gap), rowH };
        L.customLess[i] = Rect{ rx, ry, btn, rowH };
        L.customValue[i] = Rect{ rx + btn + gap, ry, valW, rowH };
        L.customMore[i] = Rect{ rx + btn + gap + valW + gap, ry, btn, rowH };
    }
    if (kind == (int)RaidKind::Custom) y = std::max(y, scoresY + (float)CUSTOM_ROWS * (rowH + gap) + skip - gap);
    L.scores = Rect{ rightX, scoresY, rightW, std::max(0.0f, y - skip - scoresY) };
    L.info = Rect{ x, y, bw - 2.0f * pad - 12.0f * s, std::max(0.0f, bottom - y) };
    const float bwid = 170.0f * s, by = L.box.y + bh - pad - btnH;
    L.back = Rect{ L.box.x + pad, by, bwid, btnH };
    L.start = Rect{ L.box.x + bw - pad - bwid, by, bwid, btnH };
    L.demo = Rect{ L.start.x - 12.0f * s - bwid, by, bwid, btnH };
    return L;
}
struct RaidHudLayout {
    Rect box;      // the raid's box: the town, the time left, the score and the Bombs left
    Rect endRaid;  // Endless: End Raid, under the box
    Rect end, list, again, newTown, title;
    int listRows = 0;
};

// The box goes where Story Mode's goals go (top left, clear of the notices at the top middle), below the pause bar while paused
RaidHudLayout layoutRaidHud(int W, int H, float pauseBar) {
    RaidHudLayout L;
    const float s = uiScaleFor((float)H);
    L.box = Rect{ 10.0f * s, std::max(70.0f * s, pauseBar > 0.0f ? pauseBar + 8.0f * s : 0.0f), 330.0f * s, 60.0f * s };
    L.endRaid = Rect{ L.box.x, L.box.y + L.box.h + 6.0f * s, 140.0f * s, 32.0f * s };
    const float ew = std::min((float)W - 40.0f * s, 540.0f * s), eh = std::min((float)H - 60.0f * s, 540.0f * s);
    L.end = Rect{ ((float)W - ew) * 0.5f, ((float)H - eh) * 0.5f, ew, eh };
    const float pad = 20.0f * s, bh = 38.0f * s, gap = 10.0f * s, rowH = 22.0f * s;
    const float bw = (ew - 2.0f * pad - 2.0f * gap) / 3.0f, by = L.end.y + eh - pad - bh;
    L.again = Rect{ L.end.x + pad, by, bw, bh };
    L.newTown = Rect{ L.again.x + bw + gap, by, bw, bh };
    L.title = Rect{ L.newTown.x + bw + gap, by, bw, bh };
    const float listTop = L.end.y + 250.0f * s, listBottom = by - 12.0f * s;
    L.list = Rect{ L.end.x + pad, listTop, ew - 2.0f * pad - 10.0f * s, std::max(0.0f, listBottom - listTop) };
    L.listRows = std::max(0, (int)(L.list.h / rowH));
    return L;
}

// A thin frame round a picked choice
void framePicked(Renderer& r, const Rect& b, float s, RGBA c) {
    r.drawRect(Rect{ b.x, b.y, b.w, 2.0f * s }, c);
    r.drawRect(Rect{ b.x, b.y + b.h - 2.0f * s, b.w, 2.0f * s }, c);
    r.drawRect(Rect{ b.x, b.y, 2.0f * s, b.h }, c);
    r.drawRect(Rect{ b.x + b.w - 2.0f * s, b.y, 2.0f * s, b.h }, c);
}

unsigned newTownNumber() { return 1u + (unsigned)((SDL_GetTicksNS() / 1000u) % 99999u); }
}

void App::openRaidMenu() {
    stopSeedEdit();
    raidUi.seed = newTownNumber();   // a new town each time: nothing to type, New town picks another
    cachedKey.clear();   // the file may have changed
    raidUi.aboutScroll = 0;
    screen = Screen::RaidSelect;
}

bool App::wheelOnRaidScreen(float wheel) {
    if (screen != Screen::RaidSelect) return false;
    raidUi.aboutScroll = std::max(0, raidUi.aboutScroll + (wheel > 0.0f ? -1 : 1));   // clamped where it is drawn
    return true;
}

bool App::raidRunning() {
    const RaidModeState& rm = world.resource<RaidModeState>();
    return gameActive && rm.on && !rm.over;
}

void App::stopSeedEdit() {
    if (!raidUi.editingSeed) return;
    raidUi.editingSeed = false;
    SDL_StopTextInput(window);
    // The number typed is the town; nothing typed (or 0) keeps the one there was
    unsigned long long v = 0;
    for (char c : raidUi.seedText) v = v * 10 + (unsigned long long)(c - '0');
    if (v > 0) raidUi.seed = (unsigned)v;
    raidUi.seedText.clear();
}

void App::raidScreenText(const char* text) {
    if (!raidUi.editingSeed) return;
    for (const char* c = text; *c; ++c) {
        if (*c >= '0' && *c <= '9' && raidUi.seedText.size() < 9) raidUi.seedText += *c;
    }
}

bool App::raidScreenKey(SDL_Keycode k) {
    if (!raidUi.editingSeed) return false;
    if (k == SDLK_BACKSPACE) {
        if (!raidUi.seedText.empty()) raidUi.seedText.pop_back();
    } else if (k == SDLK_RETURN || k == SDLK_KP_ENTER) {
        stopSeedEdit();
    } else if (k == SDLK_ESCAPE) {
        raidUi.seedText.clear();   // given up: the town stays as it was
        stopSeedEdit();
    }
    return true;
}

void App::drawRaidScreen() {
    const float s = uiScaleFor((float)winH);
    const RGBA white{ 1.0f, 1.0f, 1.0f, 1.0f }, gray{ 0.80f, 0.72f, 0.64f, 1.0f }, accent{ 1.0f, 0.78f, 0.30f, 1.0f };
    const float lh = renderer.listTextHeight("Ag");
    // How long it lasts and who is home go under the choices, given every row they wrap to; what you have and the rules go across
    // the box below them, and scroll (the wheel) when they need more rows than are left
    const RaidSetup setup = raidSetupPicked();
    const int kind = (int)setup.kind;
    const int hours = setup.hours;
    std::vector<std::string> notes;
    if (setup.kind == RaidKind::Mission) {
        const RaidMission& m = RAID_MISSIONS[setup.mission];
        notes.push_back(lang(m.briefKey));
        notes.push_back(langf("UILABEL_RAID_MISSION_GOAL", { groupedNumber(m.target), minutesText(realSecondsAtX1(RAID_MISSION_PAR_HOURS * SECONDS_PER_HOUR)),
                                                             minutesText(realSecondsAtX1(RAID_MISSION_LIMIT_HOURS * SECONDS_PER_HOUR)) }));
    } else if (setup.kind == RaidKind::Endless) {
        notes.push_back(lang("UILABEL_RAID_ENDLESS_NOTE"));
    } else {
        notes.push_back(langf("UILABEL_RAID_LASTS", { std::to_string(hours), std::to_string((int)std::lround(hours * DAY_REAL_SECONDS / 24.0 / 60.0)) }));
        if (setup.kind == RaidKind::Custom) notes.push_back(lang("UILABEL_RAID_CUSTOM_NOTE"));
    }
    notes.push_back(lang(DEFENDER_TIP_KEYS[std::clamp((int)setup.defenders, 0, 2)]));
    if (setup.titans) notes.push_back(langf("UILABEL_RAID_TITANS_TIP", { std::to_string(TITAN_MOST) }));
    const RaidScreenLayout L = layoutRaidScreen(winW, winH, kind);
    renderer.beginUi(winW, winH);
    drawMenuBackdrop();
    renderer.drawThemedPanel(L.box);
    renderer.drawListText(lang("UILABEL_RAID_MODE"), L.heading.x, L.heading.y, accent);
    auto label = [&](const std::string& text, const Rect& r, RGBA c) {
        renderer.drawListText(renderer.fitListText(text, r.w), r.x, r.y + (r.h - lh) * 0.5f, c);
    };
    auto button = [&](const Rect& r, const std::string& text, bool picked) {
        renderer.drawButton(r, renderer.fitListText(text, r.w - 16.0f * s), true, r.contains(mouseX, mouseY));
        if (picked) framePicked(renderer, r, s, accent);
    };
    for (int i = 0; i < RAID_KINDS; ++i) button(L.kind[i], lang(KIND_KEYS[i]), kind == i);
    if (setup.kind == RaidKind::Mission) {
        for (int i = 0; i < RAID_MISSION_COUNT; ++i) {
            const std::vector<MissionTime> best = missionTable(i);
            const std::string text = std::to_string(i + 1) + ". " + lang(RAID_MISSIONS[i].nameKey) +
                                     (best.empty() ? std::string() : "  (" + minutesText(best.front().seconds) + ")");
            button(L.mission[i], text, raidUi.mission == i);
        }
    } else {
        if (setup.kind == RaidKind::Custom) {
            button(L.manualSeed, langf("UILABEL_RAID_MANUAL_SEED", { lang(raidUi.manualSeed ? "UILABEL_ON" : "UILABEL_OFF") }), raidUi.manualSeed);
            if (raidUi.manualSeed) button(L.seedField, raidUi.editingSeed ? raidUi.seedText + "_" : std::to_string(raidUi.seed), raidUi.editingSeed);
        }
        label(lang("UILABEL_RAID_DEFENDERS"), L.defLabel, gray);
        for (int i = 0; i < 3; ++i) button(L.def[i], lang(DEFENDER_KEYS[i]), raidUi.defenders == i);
        if (setup.kind == RaidKind::Timed) {
            label(lang("UILABEL_RAID_TIME"), L.timeLabel, gray);
            for (int i = 0; i < 3; ++i) button(L.time[i], lang(TIME_KEYS[i]), raidUi.hours == i);
            button(L.daysLess, "-", false);
            button(L.days, langf("UILABEL_RAID_TIME_DAYS", { std::to_string(raidUi.days) }), raidUi.hours == 3);
            button(L.daysMore, "+", false);
        }
        button(L.titans, langf("UILABEL_RAID_TITANS", { lang(raidUi.titans ? "UILABEL_ON" : "UILABEL_OFF") }), raidUi.titans);
    }
    // Under the choices, across the box: how long it lasts and who is home (gold), then what you have and the rules (white), all
    // given the rows they wrap to and scrolled by the wheel when they need more than there are
    const bool usual = setup.kind == RaidKind::Timed || setup.kind == RaidKind::Endless;
    std::vector<std::pair<std::string, bool>> info;   // a row, and whether it is a note (gold)
    for (const std::string& p : notes) {
        for (const std::string& ln : renderer.wrapListText(p, L.info.w)) info.push_back({ ln, true });
    }
    info.push_back({ std::string(), false });
    for (const std::string& ln : renderer.wrapListText(
             langf("UILABEL_RAID_ABOUT", { std::to_string(setup.bombers), std::to_string(setup.bombs), std::to_string(setup.haulers),
                                           std::to_string(usual ? RAID_MODE_SPARE_BOMBS : setup.bombs * setup.bombers), std::to_string(setup.bigBombs),
                                           std::to_string(usual ? RAID_MODE_SPARE_BIG_BOMBS : setup.bigBombs * setup.bombers) }),
             L.info.w)) {
        info.push_back({ ln, false });
    }
    const int infoRows = std::max(0, (int)(L.info.h / lh));
    raidUi.aboutScroll = std::clamp(raidUi.aboutScroll, 0, std::max(0, (int)info.size() - infoRows));
    for (int i = 0; i < infoRows && raidUi.aboutScroll + i < (int)info.size(); ++i) {
        const auto& [text, note] = info[(size_t)(raidUi.aboutScroll + i)];
        renderer.drawListText(text, L.info.x, L.info.y + (float)i * lh, note ? accent : white);
    }
    if ((int)info.size() > infoRows && infoRows > 0) {
        // A thin bar: where the rows shown are in the whole text
        const float share = (float)infoRows / (float)info.size(), along = (float)raidUi.aboutScroll / (float)info.size();
        const float barH = (float)infoRows * lh;
        renderer.drawRect(Rect{ L.info.x + L.info.w + 6.0f * s, L.info.y + barH * along, 3.0f * s, barH * share }, gray);
    }    const float rowH = lh * 1.35f;
    if (setup.kind == RaidKind::Custom) {
        // Your own numbers, with less and more
        label(lang("UILABEL_RAID_CUSTOM_HEADING"), L.scoresHeading, accent);
        const int values[CUSTOM_ROWS] = { raidUi.bombers, raidUi.haulers, raidUi.bombs, raidUi.bigBombs, raidUi.customHours };
        for (int i = 0; i < CUSTOM_ROWS; ++i) {
            label(lang(CUSTOM_KEYS[i]), L.customLabel[i], white);
            button(L.customLess[i], "-", false);
            const std::string v = std::to_string(values[i]);
            renderer.drawListText(v, L.customValue[i].x + (L.customValue[i].w - renderer.listTextWidth(v)) * 0.5f,
                                  L.customValue[i].y + (L.customValue[i].h - lh) * 0.5f, accent);
            button(L.customMore[i], "+", false);
        }
        renderer.drawButton(L.back, lang("UILABEL_BACK"), true, L.back.contains(mouseX, mouseY));
        renderer.drawButton(L.start, lang("UILABEL_RAID_START"), true, L.start.contains(mouseX, mouseY));
        renderer.drawButton(L.demo, lang("UILABEL_RAID_WATCH_DEMO"), true, L.demo.contains(mouseX, mouseY));
        renderer.endUi();
        return;
    }
    if (setup.kind == RaidKind::Mission) {
        // The quickest times for this mission
        label(langf("UILABEL_RAID_MISSION_TIMES", { lang(RAID_MISSIONS[setup.mission].nameKey) }), L.scoresHeading, accent);
        const std::vector<MissionTime> times = missionTable(setup.mission);
        if (times.empty()) {
            float y = L.scores.y;
            for (const std::string& ln : renderer.wrapListText(lang("UILABEL_RAID_NO_TIMES"), L.scores.w)) {
                renderer.drawListText(ln, L.scores.x, y, gray);
                y += lh;
            }
        }
        const int rows = std::min<int>({ 10, (int)times.size(), std::max(0, (int)(L.scores.h / rowH)) });
        for (int i = 0; i < rows; ++i) {
            const MissionTime& r = times[(size_t)i];
            const float y = L.scores.y + (float)i * rowH;
            const float dateW = renderer.listTextWidth(r.date);
            renderer.drawListText(std::to_string(i + 1) + ".  " + minutesText(r.seconds), L.scores.x, y, i == 0 ? accent : white);
            const float nameX = L.scores.x + L.scores.w * 0.36f;
            renderer.drawListText(renderer.fitListText(r.name, std::max(0.0f, L.scores.x + L.scores.w - dateW - 12.0f * s - nameX)), nameX, y, gray);
            renderer.drawListText(r.date, L.scores.x + L.scores.w - dateW, y, gray);
        }
        renderer.drawButton(L.back, lang("UILABEL_BACK"), true, L.back.contains(mouseX, mouseY));
        renderer.drawButton(L.start, lang("UILABEL_RAID_START"), true, L.start.contains(mouseX, mouseY));
        renderer.drawButton(L.demo, lang("UILABEL_RAID_WATCH_DEMO"), true, L.demo.contains(mouseX, mouseY));
        renderer.endUi();
        return;
    }
    // The high scores for these settings, any town (Endless: their own table, hours 0)
    label(lang(setup.kind == RaidKind::Endless ? "UILABEL_RAID_SCORES_ENDLESS_ALL" : "UILABEL_RAID_SCORES_ALL"), L.scoresHeading, accent);
    const std::vector<RaidScore>& table = raidTable(raidUi.defenders, hours, raidUi.titans ? 1 : 0);
    const int rows = std::min<int>({ 10, (int)table.size(), std::max(0, (int)(L.scores.h / rowH)) });
    if (table.empty()) {
        float y = L.scores.y;
        for (const std::string& ln : renderer.wrapListText(lang("UILABEL_RAID_NO_SCORES_ALL"), L.scores.w)) {
            renderer.drawListText(ln, L.scores.x, y, gray);
            y += lh;
        }
    }
    for (int i = 0; i < rows; ++i) {
        const RaidScore& r = table[(size_t)i];
        const float y = L.scores.y + (float)i * rowH;
        const std::string left = std::to_string(i + 1) + ".  " + groupedNumber(r.score);
        const float dateW = renderer.listTextWidth(r.date);
        renderer.drawListText(left, L.scores.x, y, i == 0 ? accent : white);
        const float nameX = L.scores.x + L.scores.w * 0.36f;
        renderer.drawListText(renderer.fitListText(r.name, std::max(0.0f, L.scores.x + L.scores.w - dateW - 12.0f * s - nameX)), nameX, y, gray);
        renderer.drawListText(r.date, L.scores.x + L.scores.w - dateW, y, gray);
    }
    renderer.drawButton(L.back, lang("UILABEL_BACK"), true, L.back.contains(mouseX, mouseY));
    renderer.drawButton(L.start, lang("UILABEL_RAID_START"), true, L.start.contains(mouseX, mouseY));
    renderer.drawButton(L.demo, lang("UILABEL_RAID_WATCH_DEMO"), true, L.demo.contains(mouseX, mouseY));
    renderer.endUi();
}

RaidSetup App::raidSetupPicked() {
    if (raidUi.kind == (int)RaidKind::Mission) return missionSetup(raidUi.mission);
    RaidSetup s;
    s.kind = (RaidKind)std::clamp(raidUi.kind, 0, RAID_KINDS - 1);
    s.seed = raidUi.seed;
    s.defenders = (RaidDefenders)std::clamp(raidUi.defenders, 0, 2);
    s.hours = s.kind == RaidKind::Endless ? 0 : s.kind == RaidKind::Custom ? raidUi.customHours
              : raidUi.hours == 3 ? 24 * std::clamp(raidUi.days, 1, RAID_MOST_DAYS) : RAID_MODE_HOURS[std::clamp(raidUi.hours, 0, 2)];
    s.titans = raidUi.titans;
    if (s.kind == RaidKind::Custom) s.bombers = raidUi.bombers, s.haulers = raidUi.haulers, s.bombs = raidUi.bombs, s.bigBombs = raidUi.bigBombs;
    else s.bombers = RAID_MODE_BOMBERS, s.haulers = RAID_MODE_HAULERS, s.bombs = RAID_MODE_BOMBS, s.bigBombs = RAID_MODE_BIG_BOMBS;
    return s;
}

void App::raidScreenClick(float x, float y) {
    const RaidScreenLayout L = layoutRaidScreen(winW, winH, raidUi.kind);
    for (int i = 0; i < RAID_KINDS; ++i) {
        if (L.kind[i].contains(x, y)) {
            stopSeedEdit();
            raidUi.kind = i;
            raidUi.aboutScroll = 0;
            playSfx(Sfx::UiClick);
            return;
        }
    }
    if (raidUi.kind == (int)RaidKind::Mission) {
        for (int i = 0; i < RAID_MISSION_COUNT; ++i) {
            if (L.mission[i].contains(x, y)) {
                raidUi.mission = i;
                playSfx(Sfx::UiClick);
                return;
            }
        }
    }
    if (raidUi.kind == (int)RaidKind::Custom) {
        int* values[CUSTOM_ROWS] = { &raidUi.bombers, &raidUi.haulers, &raidUi.bombs, &raidUi.bigBombs, &raidUi.customHours };
        const int least[CUSTOM_ROWS] = { 0, 0, 0, 0, 1 };
        const int most[CUSTOM_ROWS] = { RAID_CUSTOM_MOST_RAIDERS, RAID_CUSTOM_MOST_RAIDERS, RAID_CUSTOM_MOST_BOMBS, RAID_CUSTOM_MOST_BOMBS, RAID_CUSTOM_MOST_HOURS };
        for (int i = 0; i < CUSTOM_ROWS; ++i) {
            const int step = i == 4 && *values[i] >= 12 ? 6 : 1;   // hours go by 6 past half a day
            if (L.customLess[i].contains(x, y)) {
                *values[i] = std::clamp(*values[i] - step, least[i], most[i]);
                playSfx(Sfx::UiClick);
                return;
            }
            if (L.customMore[i].contains(x, y)) {
                *values[i] = std::clamp(*values[i] + step, least[i], most[i]);
                playSfx(Sfx::UiClick);
                return;
            }
        }
    }
    if (raidUi.kind == (int)RaidKind::Custom && raidUi.manualSeed && L.seedField.contains(x, y)) {
        if (!raidUi.editingSeed) {
            raidUi.editingSeed = true;
            raidUi.seedText.clear();
            SDL_StartTextInput(window);
        }
        playSfx(Sfx::UiClick);
        return;
    }
    stopSeedEdit();   // a click anywhere else ends the typing, keeping the number typed
    const bool mission = raidUi.kind == (int)RaidKind::Mission;
    if (raidUi.kind == (int)RaidKind::Custom && L.manualSeed.contains(x, y)) {
        raidUi.manualSeed = !raidUi.manualSeed;
        playSfx(Sfx::UiClick);
        return;
    }
    if (raidUi.kind == (int)RaidKind::Timed) {
        const bool less = L.daysLess.contains(x, y), more = L.daysMore.contains(x, y);
        if (less || more || L.days.contains(x, y)) {
            raidUi.days = std::clamp(raidUi.days + (more ? 1 : less ? -1 : 0), 1, RAID_MOST_DAYS);
            raidUi.hours = 3;
            playSfx(Sfx::UiClick);
            return;
        }
    }
    if (!mission && L.titans.contains(x, y)) {
        raidUi.titans = !raidUi.titans;
        playSfx(Sfx::UiClick);
        return;
    }
    for (int i = 0; i < 3 && !mission; ++i) {
        if (L.def[i].contains(x, y)) {
            raidUi.defenders = i;
            playSfx(Sfx::UiClick);
            return;
        }
        if (raidUi.kind == (int)RaidKind::Timed && L.time[i].contains(x, y)) {
            raidUi.hours = i;
            playSfx(Sfx::UiClick);
            return;
        }
    }
    if (L.back.contains(x, y)) {
        playSfx(Sfx::UiBack);
        screen = Screen::Title;
    } else if (L.start.contains(x, y)) {
        playSfx(Sfx::UiClick);
        if (!(raidUi.kind == (int)RaidKind::Custom && raidUi.manualSeed)) raidUi.seed = newTownNumber();   // a town of its own each raid
        const RaidSetup setup = raidSetupPicked();
        fadeOutThen([this, setup] { startRaidMode(setup); });
    } else if (L.demo.contains(x, y)) {
        playSfx(Sfx::UiClick);
        if (!(raidUi.kind == (int)RaidKind::Custom && raidUi.manualSeed)) raidUi.seed = newTownNumber();
        RaidSetup setup = raidSetupPicked();
        setup.demo = true;
        fadeOutThen([this, setup] { startRaidMode(setup); });
    }
}

bool App::startRaidMode(const RaidSetup& setup) {
    const unsigned seed = setup.seed;
    renderer.pickLoadingArt();
    LoadingScreen loading(window, renderer);
    loading.show(0.2f, lang("LOADING_MAP"));
    audio::stopTracks();
    resetPlayState();
    world = World{};
    const RaidTownLayout town = raidTownLayout(seed);
    terrain.open(zonedFlatSource(RAID_TOWN_WORLD, town.ground));
    renderer.uploadTerrain(terrain);
    rng.gen.seed(0x4A1Du + seed);
    loading.show(0.6f, lang("LOADING_WORLD"));
    // The town is the colour next round the loop from yours
    const int townFaction = paletteFactionId((playerSlot() + 1) % PALETTE_COUNT);
    placeRaidTown(world, terrain, town, townFaction);
    gs = GameState{};
    gs.clockSeconds = RAID_START_HOUR * SECONDS_PER_HOUR;
    startRaid(world, terrain, rng, town, townFaction, setup, gs.clockSeconds);
    terrain.prepareNav();
    refreshBuildingTiles(world, terrain);
    rebuildBlocking(world, terrain);
    currentMap = MapChoice{ "raid", std::to_string(seed), langf("UILABEL_RAID_TOWN_NAME", { std::to_string(seed) }), std::string() };
    enterLevel();
    raidUi.endShown = false;
    raidUi.endScroll = 0;
    raidUi.demoCamera = setup.demo;
    raidUi.demoFollowed = NO_OBJECT;
    raidUi.demoNextPick = 0;
    storyEndShown = false;
    diplomatChat = DiplomatChat{};
    diplomatMemory.clear();
    clearSelection(world);
    // Your raiders all picked, and the camera on them
    ObjectId first = NO_OBJECT;
    for (ObjectId u : world.view<Entity, Faction, Commandable>()) {
        if (world.get<Faction>(u)->id != FACTION_PLAYER) continue;
        world.add(u, Selected{});
        if (first == NO_OBJECT) first = u;
    }
    if (first != NO_OBJECT) focusCameraOnUnit(world, cam, first);
    primeStreaming(world, terrain, cam);
    screen = Screen::Playing;
    loading.fadeOut();
    return true;
}

void App::updateRaidMode() {
    const RaidModeState& rm = world.resource<RaidModeState>();
    // DEMO play: the camera follows the raider doing the most (planting, then carrying or pulling a Wagon, then on its way), another
    // every RAID_DEMO_CAMERA_MS, until you move the camera yourself (which lets go of the unit followed)
    if (gameActive && rm.on && rm.setup.demo && !rm.over && raidUi.demoCamera) {
        constexpr Uint64 RAID_DEMO_CAMERA_MS = 8000;
        if (raidUi.demoFollowed != NO_OBJECT && followUnit == NO_OBJECT) {
            raidUi.demoCamera = false;   // you took the camera
        } else if (SDL_GetTicks() >= raidUi.demoNextPick || followUnit == NO_OBJECT || outCold(world, followUnit)) {
            // The busiest kind of raider there is now; of those, the next after the one followed, so the camera goes round them
            std::vector<ObjectId> busiest;
            int bestRank = -1;
            for (ObjectId u : world.view<RaidUnit, Transform>()) {
                if (outCold(world, u) || factionOf(world, u) != FACTION_PLAYER) continue;
                const int rank = world.has<PlantBomb>(u) ? 4 : world.has<BombDodge>(u) ? 3 : world.has<RaidCarry>(u) || world.has<RaidWagonHome>(u) ? 2
                                 : world.has<RaidSteal>(u) ? 1 : 0;
                if (rank > bestRank) busiest.clear(), bestRank = rank;
                if (rank == bestRank) busiest.push_back(u);
            }
            ObjectId best = busiest.empty() ? NO_OBJECT : busiest.front();
            for (ObjectId u : busiest) {
                if (u > raidUi.demoFollowed) {
                    best = u;
                    break;
                }
            }
            if (best != NO_OBJECT) {
                followUnit = best;
                raidUi.demoFollowed = best;
            }
            raidUi.demoNextPick = SDL_GetTicks() + RAID_DEMO_CAMERA_MS;
        }
    }
    if (!gameActive || !rm.on || !rm.over || raidUi.endShown) return;
    raidUi.endShown = true;
    raidUi.endScroll = 0;
    raidUi.place = raidUi.of = 0;
    playSfx(Sfx::UiLoaded);
    if (rm.setup.kind == RaidKind::Custom || rm.setup.demo) return;   // practice, or the game playing itself: never on a table
    if (rm.setup.kind == RaidKind::Mission) {
        if (rm.wonClock <= 0.0) return;   // time ran out: no time to list
        const int seconds = realSecondsAtX1(rm.wonClock - rm.startClock);
        {
            std::ofstream out(std::filesystem::u8path(raidScoresPath()), std::ios::app);
            out << "mission " << rm.setup.mission + 1 << ' ' << seconds << ' ' << rm.score << ' ' << todayText() << ' ' << factionName(FACTION_PLAYER) << '\n';
        }
        const std::vector<MissionTime> times = missionTable(rm.setup.mission);
        raidUi.of = (int)times.size();
        raidUi.place = 1;
        for (const MissionTime& t : times) raidUi.place += t.seconds < seconds ? 1 : 0;
        return;
    }
    if (rm.score <= 0) return;   // nothing scored: nothing goes on the table
    // Into the file, then its place in the table of this town and these settings
    {
        std::ofstream out(std::filesystem::u8path(raidScoresPath()), std::ios::app);
        out << "raid " << rm.score << ' ' << rm.seed << ' ' << (int)rm.defenders << ' ' << rm.hours << ' ' << (rm.setup.titans ? 1 : 0) << ' ' << todayText() << ' '
            << factionName(FACTION_PLAYER) << '\n';
    }
    cachedKey.clear();
    const std::vector<RaidScore>& table = raidTable((int)rm.defenders, rm.hours, rm.setup.titans ? 1 : 0);
    raidUi.of = (int)table.size();
    raidUi.place = 1;
    for (const RaidScore& r : table) raidUi.place += r.score > rm.score ? 1 : 0;
}

void App::drawRaidHud() {
    const RaidModeState& rm = world.resource<RaidModeState>();
    if (!rm.on || screen != Screen::Playing) return;
    const RaidHudLayout L = layoutRaidHud(winW, winH, session.paused ? renderer.pauseBarHeight(true) : 0.0f);
    const float s = uiScaleFor((float)winH);
    const RGBA white{ 1.0f, 1.0f, 1.0f, 1.0f }, gray{ 0.80f, 0.72f, 0.64f, 1.0f }, accent{ 1.0f, 0.78f, 0.30f, 1.0f };
    // The box: the town and the time left (game hours and minutes), the score and the Bombs left. Drawn inside the play screen's
    // own UI pass (drawPlayingScreen): no beginUi/endUi of its own, or the windows drawn after it are lost
    const double left = std::max(0.0, rm.endClock - gs.clockSeconds);
    const int minutes = (int)std::ceil(left / 60.0);
    const int bombsLeft = raidBombsLeft(world);
    renderer.drawRect(L.box, RGBA{ 0.05f, 0.04f, 0.06f, 0.78f });
    const float pad = 8.0f * s;
    // Endless counts up (the time it has gone on); the others count down
    const int upMinutes = (int)std::floor(std::max(0.0, gs.clockSeconds - rm.startClock) / 60.0);
    const std::string timeText = rm.hours == 0 ? langf("UILABEL_RAID_TIME_GONE", { std::to_string(upMinutes / 60), std::to_string(upMinutes % 60) })
                                               : langf("UILABEL_RAID_TIME_LEFT", { std::to_string(minutes / 60), std::to_string(minutes % 60) });
    const std::string bombsText = langf("UILABEL_RAID_BOMBS_LEFT", { std::to_string(bombsLeft) });
    const float timeW = renderer.listTextWidth(timeText), bombsW = renderer.listTextWidth(bombsText);
    const std::string townText = langf("UILABEL_RAID_TOWN_NAME", { std::to_string(rm.seed) }) + (rm.setup.demo ? "  " + lang("UILABEL_RAID_DEMO") : std::string());
    renderer.drawListText(renderer.fitListText(townText, L.box.w - timeW - 3.0f * pad),
                          L.box.x + pad, L.box.y + pad, accent);
    renderer.drawListText(timeText, L.box.x + L.box.w - pad - timeW, L.box.y + pad,
                          rm.hours > 0 && left < SECONDS_PER_HOUR ? RGBA{ 1.0f, 0.45f, 0.40f, 1.0f } : white);
    const std::string scoreText = rm.setup.kind == RaidKind::Mission
                                      ? langf("UILABEL_RAID_SCORE_OF", { groupedNumber(rm.score), groupedNumber(rm.setup.target) })
                                      : langf("UILABEL_RAID_SCORE", { groupedNumber(rm.score) });
    renderer.drawListText(renderer.fitListText(scoreText, L.box.w - bombsW - 3.0f * pad), L.box.x + pad, L.box.y + 30.0f * s, white);
    renderer.drawListText(bombsText, L.box.x + L.box.w - pad - bombsW, L.box.y + 30.0f * s, bombsLeft > 0 ? gray : RGBA{ 1.0f, 0.45f, 0.40f, 1.0f });
    if (rm.hours == 0 && !rm.over) {
        renderer.drawButton(L.endRaid, lang("UILABEL_RAID_END"), true, L.endRaid.contains(mouseX, mouseY));
        return;
    }
    if (!rm.over) return;
    // The end
    renderer.drawThemedPanel(L.end);
    const float cx = L.end.x + L.end.w * 0.5f, lineW = L.end.w - 40.0f * s;
    float y = L.end.y + 22.0f * s;
    const bool mission = rm.setup.kind == RaidKind::Mission, won = rm.wonClock > 0.0;
    renderer.drawUiTextCentered(lang(mission ? (won ? "UILABEL_RAID_MISSION_DONE" : "UILABEL_RAID_MISSION_FAILED") : "UILABEL_RAID_OVER"), cx, y,
                                mission && !won ? RGBA{ 1.0f, 0.45f, 0.40f, 1.0f } : accent);
    y += 46.0f * s;
    const std::string headline = mission && won ? langf("UILABEL_RAID_MISSION_TIME", { minutesText(realSecondsAtX1(rm.wonClock - rm.startClock)),
                                                                                       minutesText(realSecondsAtX1(RAID_MISSION_PAR_HOURS * SECONDS_PER_HOUR)) })
                                                : langf("UILABEL_RAID_FINAL_SCORE", { groupedNumber(rm.score) });
    renderer.drawUiTextCentered(renderer.fitListText(headline, lineW), cx, y, white);
    y += 34.0f * s;
    const std::string place = rm.setup.demo ? lang("UILABEL_RAID_DEMO_NO_TABLE")
                              : rm.setup.kind == RaidKind::Custom ? lang("UILABEL_RAID_CUSTOM_NO_TABLE")
                              : raidUi.place == 0 ? lang("UILABEL_RAID_NO_PLACE")
                              : raidUi.place == 1 ? lang(mission ? "UILABEL_RAID_FASTEST" : "UILABEL_RAID_BEST")
                                                  : langf("UILABEL_RAID_PLACE", { std::to_string(raidUi.place), std::to_string(raidUi.of) });
    renderer.drawUiTextCentered(renderer.fitListText(place, lineW), cx, y, raidUi.place == 1 ? accent : gray);
    y += 34.0f * s;
    // One count a line, so none is cut short
    std::vector<std::string> counts = {
        langf("UILABEL_RAID_BOMBS_USED", { std::to_string(std::max(0, rm.bombsStart - bombsLeft)), std::to_string(rm.bombsStart) }),
        langf("UILABEL_RAID_RAIDERS_DOWNED", { std::to_string(rm.raidersDowned.size()) }),
    };
    if (rm.defenders != RaidDefenders::Empty) counts.push_back(langf("UILABEL_RAID_DEFENDERS_DOWNED", { std::to_string(rm.defendersDowned.size()) }));
    for (const std::string& c : counts) {
        renderer.drawUiTextCentered(renderer.fitListText(c, lineW), cx, y, gray);
        y += 26.0f * s;
    }
    renderer.drawListText(lang("UILABEL_RAID_TAKEN"), L.list.x, L.list.y - 28.0f * s, accent);
    // What was brought home, by kind, most valuable first: a list that scrolls
    std::vector<std::pair<int, int>> taken(rm.taken.begin(), rm.taken.end());
    std::stable_sort(taken.begin(), taken.end(), [](const auto& a, const auto& b) { return (long long)valueOf(a.first) * a.second > (long long)valueOf(b.first) * b.second; });
    const float rowH = 22.0f * s;
    if (taken.empty()) {
        renderer.drawUiTextCentered(lang("UILABEL_RAID_NOTHING_TAKEN"), cx, L.list.y, gray);
    } else {
        raidUi.endScroll = std::clamp(raidUi.endScroll, 0, std::max(0, (int)taken.size() - L.listRows));
        for (int i = 0; i < L.listRows && raidUi.endScroll + i < (int)taken.size(); ++i) {
            const auto& [item, n] = taken[(size_t)(raidUi.endScroll + i)];
            const float ry = L.list.y + (float)i * rowH;
            const std::string worth = groupedNumber((long long)valueOf(item) * n);
            renderer.drawListText(renderer.fitListText(langf("UILABEL_RAID_TAKEN_ROW", { itemNameOf(item), std::to_string(n) }), L.list.w * 0.75f), L.list.x, ry, white);
            renderer.drawListText(worth, L.list.x + L.list.w - renderer.listTextWidth(worth), ry, accent);
        }
        if ((int)taken.size() > L.listRows && L.listRows > 0) {
            // A thin bar: where the rows shown are in the whole list
            const float share = (float)L.listRows / (float)taken.size(), along = (float)raidUi.endScroll / (float)taken.size();
            renderer.drawRect(Rect{ L.list.x + L.list.w + 6.0f * s, L.list.y + L.list.h * along, 3.0f * s, L.list.h * share }, gray);
        }
    }
    renderer.drawButton(L.again, lang("UILABEL_RAID_AGAIN"), true, L.again.contains(mouseX, mouseY));
    renderer.drawButton(L.newTown, lang(mission ? "UILABEL_RAID_NEXT_MISSION" : "UILABEL_RAID_NEW_TOWN"), true, L.newTown.contains(mouseX, mouseY));
    renderer.drawButton(L.title, lang("UILABEL_RAID_MENU"), true, L.title.contains(mouseX, mouseY));
}

bool App::pressOnRaidHud(float x, float y) {
    RaidModeState& rm = world.resource<RaidModeState>();
    if (!rm.on || screen != Screen::Playing) return false;
    if (!rm.over) {
        // Endless: End Raid makes the score final
        if (rm.hours != 0) return false;
        const RaidHudLayout L = layoutRaidHud(winW, winH, session.paused ? renderer.pauseBarHeight(true) : 0.0f);
        if (!L.endRaid.contains(x, y)) return false;
        playSfx(Sfx::UiClick);
        rm.ended = true;
        rm.over = true;
        return true;
    }
    const RaidHudLayout L = layoutRaidHud(winW, winH, 0.0f);
    const RaidSetup again = rm.setup;
    if (L.again.contains(x, y)) {
        playSfx(Sfx::UiClick);
        fadeOutThen([this, again] { startRaidMode(again); });
    } else if (L.newTown.contains(x, y)) {
        playSfx(Sfx::UiClick);
        RaidSetup next = again;
        if (again.kind == RaidKind::Mission) {
            raidUi.mission = (again.mission + 1) % RAID_MISSION_COUNT;
            next = missionSetup(raidUi.mission);
        } else {
            raidUi.seed = newTownNumber();
            next.seed = raidUi.seed;
        }
        fadeOutThen([this, next] { startRaidMode(next); });
    } else if (L.title.contains(x, y)) {
        playSfx(Sfx::UiBack);
        fadeOutThen([this] {
            audio::stopTracks();
            leave(LeaveTo::Title);
            openRaidMenu();
        });
    }
    return L.end.contains(x, y);   // the window takes every click on it
}

bool App::wheelOnRaidEnd(float x, float y, float wheel) {
    const RaidModeState& rm = world.resource<RaidModeState>();
    if (!rm.on || !rm.over || screen != Screen::Playing) return false;
    const RaidHudLayout L = layoutRaidHud(winW, winH, 0.0f);
    if (!L.end.contains(x, y)) return false;
    raidUi.endScroll = std::max(0, raidUi.endScroll + (wheel > 0.0f ? -1 : 1));   // clamped where it is drawn
    return true;
}

void App::drawRaidGiveUp() {
    const float s = uiScaleFor((float)winH);
    const RGBA white{ 1.0f, 1.0f, 1.0f, 1.0f }, gray{ 0.80f, 0.72f, 0.64f, 1.0f };
    renderer.setMenuText(false);
    renderer.drawFrame(world, terrain, cam, sel, {}, winW, winH);
    renderer.beginUi(winW, winH);
    dimScreen(0.55f);
    renderer.setMenuText(true);
    const DialogGeometry d = questionGeometry(winW, winH);
    renderer.drawThemedPanel(d.box);
    // Both lines above the buttons (which start 106 down the box)
    renderer.drawUiTextCentered(lang("MISC_RAID_GIVE_UP_Q"), d.box.x + d.box.w * 0.5f, d.box.y + 22.0f * s, white);
    renderer.drawUiTextCentered(lang("UILABEL_RAID_GIVE_UP_HINT"), d.box.x + d.box.w * 0.5f, d.box.y + 58.0f * s, gray);
    drawScreenButtons(layoutButtons(Screen::RaidGiveUp, winW, winH, saves));
    renderer.endUi();
}

std::string App::raidReport() {
    const RaidModeState& rm = world.resource<RaidModeState>();
    if (!rm.on) return "no raid";
    char head[320];
    static const char* const KIND_NAMES[RAID_KINDS] = { "timed", "endless", "custom", "mission" };
    std::snprintf(head, sizeof head, "raid %s town %u defenders %d hours %d %s; %.2f game hours %s; score %lld; bombs left %d of %d; raiders down %d, defenders down %d",
                  KIND_NAMES[(int)rm.setup.kind], rm.seed, (int)rm.defenders, rm.hours, rm.over ? "OVER" : "running",
                  rm.hours == 0 ? (gs.clockSeconds - rm.startClock) / SECONDS_PER_HOUR : std::max(0.0, rm.endClock - gs.clockSeconds) / SECONDS_PER_HOUR,
                  rm.hours == 0 ? "gone" : "left", rm.score, raidBombsLeft(world), rm.bombsStart, (int)rm.raidersDowned.size(), (int)rm.defendersDowned.size());
    std::string out = head;
    if (rm.setup.demo) out += " DEMO";
    if (rm.setup.titans) {
        // Titan Invasion: sent, up, fighting, what each is going for, and the town's stores and walls left
        int up = 0, fighting = 0, stores = 0, walls = 0;
        std::string goingFor;
        for (ObjectId e : world.view<Titan, Transform>()) {
            const Needs* n = world.get<Needs>(e);
            if (!n || n->hp <= 0 || outCold(world, e)) continue;
            ++up;
            const Combat* c = world.get<Combat>(e);
            fighting += c && c->target != NO_OBJECT ? 1 : 0;
            const ObjectId tg = world.get<Titan>(e)->target;
            const Transform* at = world.get<Transform>(e);
            float nearest = 1e9f;
            for (ObjectId o : world.view<Entity, Transform>()) {
                if (o == e || world.has<Mob>(o) || outCold(world, o)) continue;
                const Transform* ot = world.get<Transform>(o);
                nearest = std::min(nearest, std::hypot(ot->x - at->x, ot->z - at->z));
            }
            goingFor += " (nearest unit " + std::to_string((int)nearest) + ")";
            if (c && c->target != NO_OBJECT) {
                const ObjectId f = c->target;
                goingFor += " [fights #" + std::to_string((unsigned)f) + " " + nameOf(world, f) + (world.has<Entity>(f) ? " entity" : "") +
                            (world.has<Prop>(f) ? " prop" : "") + (outCold(world, f) ? " outcold" : "") + (world.has<Corpse>(f) ? " corpse" : "") + "]";
            }
            goingFor += " " + nameOf(world, e) + "@" + std::to_string((int)at->x) + "," + std::to_string((int)at->z) + "->" +
                        (world.has<Prop>(tg) ? propInfo(world.get<Prop>(tg)->kind).key : std::string(c && c->target != NO_OBJECT ? "fight" : "none"));
        }
        for (ObjectId p : world.view<Prop, Owner>()) {
            if (world.get<Owner>(p)->faction != rm.town || world.has<Blueprint>(p)) continue;
            const PropInfo& info = propInfo(world.get<Prop>(p)->kind);
            stores += world.has<Storage>(p) && info.use == PropUse::Storage ? 1 : 0;
            walls += info.wallRule || info.door ? 1 : 0;
        }
        out += "\n  TITANS sent " + std::to_string(rm.titansSent) + " up " + std::to_string(up) + " fighting " + std::to_string(fighting) +
               "; town stores " + std::to_string(stores) + " walls+doors " + std::to_string(walls) + ";" + goingFor;
    }
    if (rm.setup.kind == RaidKind::Mission) {
        out += "\n  mission " + std::to_string(rm.setup.mission + 1) + ": target " + std::to_string(rm.setup.target) +
               (rm.wonClock > 0.0 ? ", WON in " + minutesText(realSecondsAtX1(rm.wonClock - rm.startClock)) + " at x1" : std::string());
    }
    int pulling = 0, raiders = 0;
    for (ObjectId u : world.view<Entity, Faction>()) {
        if (world.get<Faction>(u)->id != FACTION_PLAYER) continue;
        ++raiders;
        pulling += barrowOf(world, u) != NO_OBJECT ? 1 : 0;
    }
    const Storage* barrel = world.get<Storage>(rm.barrel);
    out += "\n  raiders " + std::to_string(raiders) + ", pulling Wagons " + std::to_string(pulling) + "; Raider Barrel store " +
           (barrel ? std::to_string(barrel->slots.size()) + " slots" : std::string("MISSING"));
    // For tests that aim the camera: home, and the town's door and barrel nearest it; its locked doors by material, the nearest of each
    if (const Transform* home = world.get<Transform>(rm.barrel)) {
        constexpr int MADE = (int)BuildMaterial::Count;
        static const char* const MADE_NAMES[MADE] = { "wood", "iron", "crystal", "stone" };   // BuildMaterial's order
        ObjectId door = NO_OBJECT, store = NO_OBJECT, madeDoor[MADE];
        float doorD = 1e9f, storeD = 1e9f, madeD[MADE];
        int doors[MADE] = {}, ingots = 0;
        for (int m = 0; m < MADE; ++m) madeDoor[m] = NO_OBJECT, madeD[m] = 1e9f;
        for (ObjectId e : world.view<Prop, Owner, Transform>()) {
            if (world.get<Owner>(e)->faction != rm.town) continue;
            const Transform* t = world.get<Transform>(e);
            const float d = std::hypot(t->x - home->x, t->z - home->z);
            const PropKind k = world.get<Prop>(e)->kind;
            if (world.has<Lock>(e) && d < doorD) door = e, doorD = d;
            if (world.has<Lock>(e) && propInfo(k).door) {
                const int m = std::clamp((int)materialOf(world, e), 0, MADE - 1);
                ++doors[m];
                if (d < madeD[m]) madeDoor[m] = e, madeD[m] = d;
            }
            if (k == PropKind::Barrel && d < storeD) store = e, storeD = d;
            if (const Storage* st = k == PropKind::Barrel ? world.get<Storage>(e) : nullptr) ingots += storedCount(*st);
        }
        auto where = [&](ObjectId e) {
            const Transform* t = world.get<Transform>(e);
            char buf[64];
            std::snprintf(buf, sizeof buf, "%.1f %.1f", t ? t->x : 0.0f, t ? t->z : 0.0f);
            return std::string(buf);
        };
        out += "\n  home " + where(rm.barrel) + "; nearest locked door " + (door != NO_OBJECT ? where(door) : "none") + "; nearest barrel " +
               (store != NO_OBJECT ? where(store) : "none");
        out += "\n  locked doors by material:";
        for (int m : { 0, 3, 1, 2 }) {   // wood, stone, iron, crystal
            out += std::string(" ") + MADE_NAMES[m] + " " + std::to_string(doors[m]) + (madeDoor[m] != NO_OBJECT ? " (nearest " + where(madeDoor[m]) + ")" : "") + ";";
        }
        out += " items in the town's barrels " + std::to_string(ingots);
    }
    for (const auto& [item, n] : rm.taken) out += "\n  taken " + std::to_string(n) + "x " + itemNameOf(item) + " (" + std::to_string(valueOf(item)) + " each)";
    if (raidUi.endShown) out += "\n  end window up: place " + std::to_string(raidUi.place) + " of " + std::to_string(raidUi.of);
    // The bombs down (lit or laid) and the spots units are sent to plant at, and on how many tiles: one bomb to a tile, so as many
    // tiles as bombs
    std::set<std::tuple<int, int, int>> downTiles, spotTiles;
    int down = 0, spots = 0;
    std::vector<ObjectId> bombs = world.view<Fuse>();
    for (ObjectId e : world.view<BombLaid>()) bombs.push_back(e);
    for (ObjectId e : bombs) {
        const Transform* t = world.get<Transform>(e);
        if (!t || !world.has<Prop>(e)) continue;
        ++down;
        downTiles.insert({ tileOf(t->x), tileOf(t->z), storeyOf(world, e) });
    }
    for (ObjectId u : world.view<PlantBomb>()) {
        for (const BombSpot& s : world.get<PlantBomb>(u)->spots) {
            ++spots;
            spotTiles.insert({ tileOf(s.x), tileOf(s.z), s.storey });
        }
    }
    out += "\n  bombs down " + std::to_string(down) + " on " + std::to_string(downTiles.size()) + " tiles; spots to plant " + std::to_string(spots) +
           " on " + std::to_string(spotTiles.size()) + " tiles";
    // Each raider of yours: what it is doing, and the nearest lit bomb (how far, and how far that bomb reaches)
    for (ObjectId u : world.view<Entity, Faction, Transform>()) {
        if (world.get<Faction>(u)->id != FACTION_PLAYER) continue;
        const Transform* ut = world.get<Transform>(u);
        float nearD = 1e9f, nearReach = 0.0f;
        for (ObjectId b : world.view<Fuse, Transform>()) {
            const Transform* bt = world.get<Transform>(b);
            const float d = std::hypot(bt->x - ut->x, bt->z - ut->z);
            if (d < nearD) nearD = d, nearReach = world.has<Prop>(b) ? propInfo(world.get<Prop>(b)->kind).bombReach : 0.0f;
        }
        char line[320];
        std::snprintf(line, sizeof line, "\n  %s at %.1f %.1f:%s%s%s%s%s%s%s; lit bomb %s", nameOf(world, u).c_str(), ut->x, ut->z, outCold(world, u) ? " OUT COLD" : world.has<AttackOrder>(u) ? " FIGHTING" : world.has<RaidAfraid>(u) ? " AFRAID" : "",
                      world.has<PlantBomb>(u) ? " planting" : "", world.has<BombDodge>(u) ? " dodging" : "", world.has<RaidSteal>(u) ? " to a store" : "",
                      world.has<RaidCarry>(u) ? " carrying" : "", world.has<SoloMove>(u) ? (" walking " + std::to_string(world.get<SoloMove>(u)->waypoints.size() - world.get<SoloMove>(u)->next) + " left" + (world.get<SoloMove>(u)->held ? " HELD" : "") + (world.get<SoloMove>(u)->waypoints.empty() ? std::string() : " next " + std::to_string(world.get<SoloMove>(u)->waypoints[std::min(world.get<SoloMove>(u)->next, world.get<SoloMove>(u)->waypoints.size() - 1)].x).substr(0, 5) + "," + std::to_string(world.get<SoloMove>(u)->waypoints[std::min(world.get<SoloMove>(u)->next, world.get<SoloMove>(u)->waypoints.size() - 1)].z).substr(0, 5) + " to " + std::to_string((int)world.get<SoloMove>(u)->waypoints.back().x) + "," + std::to_string((int)world.get<SoloMove>(u)->waypoints.back().z) + (terrain.isFree(ut->x, ut->z) ? "" : " ON BLOCKED") + (world.has<ActiveSquadMember>(u) ? " squad" : "") + (world.has<Occupying>(u) ? " occupying" : ""))).c_str() : "", barrowOf(world, u) != NO_OBJECT ? " pulling" : "",
                      nearD < 1e8f ? (std::to_string(nearD).substr(0, 4) + " off, reach " + std::to_string(nearReach).substr(0, 3)).c_str() : "none");
        out += line;
    }
    if (const std::string& npc = world.resource<RaidState>().last; !npc.empty()) out += "\n  bands: " + npc.substr(0, 900);
    return out;
}

std::string App::raidLayoutReport() {
    const RaidScreenLayout L = layoutRaidScreen(winW, winH, raidUi.kind);
    std::string out = "tab " + std::to_string(raidUi.kind) + " manualSeed " + (raidUi.manualSeed ? "on" : "off") + " seed " +
                      std::to_string(raidUi.seed) + (raidUi.editingSeed ? " (typing " + raidUi.seedText + ")" : "");
    const auto at = [&](const char* name, const Rect& r) {
        out += std::string("\n") + name + " " + std::to_string((int)(r.x + r.w * 0.5f)) + " " + std::to_string((int)(r.y + r.h * 0.5f)) +
               (r.w > 0.0f ? "" : " (none)");
    };
    at("manualSeed", L.manualSeed);
    at("seedField", L.seedField);
    at("start", L.start);
    at("back", L.back);
    return out;
}