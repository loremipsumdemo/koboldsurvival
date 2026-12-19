// The Debug View menu (F4, docs/debug-room.md): switches for what the game keeps behind the scenes, drawn over the world: the tile grid,
// chunk borders, the navigation regions, claim borders, #ids, walking paths, fight lines, what each unit is doing, health, what is under
// the cursor and the frame rate. A scrolled list of switches at the right. Everything goes off again on leaving the game (enterLevel,
// openDebugRoom, any screen but Playing, Pause and Settings), so a player never keeps it by chance.
#include "app.h"
#include "claims.h"
#include "combat.h"
#include "geometry.h"
#include "language.h"
#include "systems.h"
#include <algorithm>
#include <cmath>

namespace {
const char* const FLAG_KEYS[DEBUG_VIEW_FLAGS] = {
    "UILABEL_DEBUGVIEW_GRID",     "UILABEL_DEBUGVIEW_CHUNKS", "UILABEL_DEBUGVIEW_NAVMESH",   "UILABEL_DEBUGVIEW_CLAIMS", "UILABEL_DEBUGVIEW_IDS_UNITS",
    "UILABEL_DEBUGVIEW_IDS_PROPS", "UILABEL_DEBUGVIEW_IDS_ITEMS", "UILABEL_DEBUGVIEW_PATHS", "UILABEL_DEBUGVIEW_FIGHTS",  "UILABEL_DEBUGVIEW_TASKS",
    "UILABEL_DEBUGVIEW_HEALTH",   "UILABEL_DEBUGVIEW_CURSOR", "UILABEL_DEBUGVIEW_FPS",
};

struct DebugViewLayout {
    Rect box, title, list, hint;
    std::vector<Rect> rows;   // DEBUG_VIEW_FLAGS switches, then All off; only those that fit, from the scroll on
    int first = 0;            // the row shown at the top
    int fit = 0;
};

DebugViewLayout layoutDebugView(int W, int H, int scroll) {
    DebugViewLayout L;
    const float s = uiScaleFor((float)H), pad = 8.0f * s, rowH = 30.0f * s, gap = 4.0f * s;
    const float w = std::min(340.0f * s, (float)W - 20.0f * s);
    const float top = 56.0f * s, most = (float)H - top - 70.0f * s;
    const int rows = DEBUG_VIEW_FLAGS + 1;
    const float listH = std::max(rowH, std::min((float)rows * (rowH + gap), most - 2.0f * rowH - 3.0f * pad));
    L.box = Rect{ (float)W - w - 10.0f * s, top, w, listH + 2.0f * rowH + 3.0f * pad };
    L.title = Rect{ L.box.x + pad, L.box.y + pad, w - 2.0f * pad, rowH };
    L.list = Rect{ L.box.x + pad, L.title.y + rowH, w - 2.0f * pad - 6.0f * s, listH };
    L.hint = Rect{ L.box.x + pad, L.list.y + listH + pad, w - 2.0f * pad, rowH };
    L.fit = std::max(1, (int)std::floor((listH + gap) / (rowH + gap)));
    L.first = std::clamp(scroll, 0, std::max(0, rows - L.fit));
    for (int i = L.first; i < rows && i < L.first + L.fit; ++i)
        L.rows.push_back(Rect{ L.list.x, L.list.y + (float)(i - L.first) * (rowH + gap), L.list.w, rowH });
    return L;
}
}

void App::resetDebugView() { debugView = DebugView{}; }

bool App::debugFlag(DebugViewFlag f) const { return debugView.on[(int)f]; }

void App::drawDebugView() {
    renderer.textAudit.world = true;   // ids and tags over the world: not menu text
    drawDebugOverlays();
    renderer.textAudit.world = false;
    if (!debugView.open || screen != Screen::Playing) return;
    const DebugViewLayout L = layoutDebugView(winW, winH, debugView.scroll);
    debugView.scroll = L.first;
    renderer.auditCover(L.box);   // drawn over the game's panels: what it covers is behind it
    renderer.drawBorderedBox(L.box, RGBA{ 0.55f, 0.35f, 0.70f, 1.0f }, RGBA{ 0.04f, 0.02f, 0.08f, 0.92f });
    renderer.drawUiTextInBox(lang("UILABEL_DEBUGVIEW_TITLE"), L.title, RGBA{ 1.0f, 0.78f, 0.30f, 1.0f });
    for (size_t r = 0; r < L.rows.size(); ++r) {
        const int i = L.first + (int)r;
        if (i < DEBUG_VIEW_FLAGS) renderer.drawToggleButton(L.rows[r], lang(FLAG_KEYS[i]), debugView.on[i]);
        else renderer.drawToggleButton(L.rows[r], lang("UILABEL_DEBUGVIEW_ALL_OFF"), false);
    }
    const int rows = DEBUG_VIEW_FLAGS + 1;
    if (rows > L.fit) {   // the scroll bar
        const float s = uiScaleFor((float)winH);
        const Rect bar{ L.list.x + L.list.w + 2.0f * s, L.list.y, 4.0f * s, L.list.h };
        renderer.drawRect(bar, RGBA{ 1.0f, 1.0f, 1.0f, 0.12f });
        const float h = bar.h * (float)L.fit / (float)rows, y = bar.y + (bar.h - h) * (float)L.first / (float)std::max(1, rows - L.fit);
        renderer.drawRect(Rect{ bar.x, y, bar.w, h }, RGBA{ 1.0f, 1.0f, 1.0f, 0.55f });
    }
    renderer.drawUiTextInBox(lang("UILABEL_DEBUGVIEW_HINT"), L.hint, RGBA{ 0.75f, 0.75f, 0.8f, 1.0f });
}

bool App::pressOnDebugView() {
    if (!debugView.open || screen != Screen::Playing || e.button.button != SDL_BUTTON_LEFT) return false;
    const DebugViewLayout L = layoutDebugView(winW, winH, debugView.scroll);
    const float x = e.button.x, y = e.button.y;
    if (!L.box.contains(x, y)) return false;
    for (size_t r = 0; r < L.rows.size(); ++r) {
        if (!L.rows[r].contains(x, y)) continue;
        const int i = L.first + (int)r;
        if (i < DEBUG_VIEW_FLAGS) debugView.on[i] = !debugView.on[i];
        else debugView.on = {};
    }
    return true;   // a click on the box goes no further
}

bool App::wheelOnDebugView(float x, float y, float dy) {
    if (!debugView.open || screen != Screen::Playing) return false;
    const DebugViewLayout L = layoutDebugView(winW, winH, debugView.scroll);
    if (!L.box.contains(x, y)) return false;
    debugView.scroll = std::max(0, debugView.scroll + (dy > 0.0f ? -1 : 1));
    return true;
}

bool App::debugViewKey() {
    const SDL_Keycode key = e.key.key;
    if (screen != Screen::Playing || e.key.repeat) return false;
    if (key == SDLK_F4) {
        debugView.open = !debugView.open;
        return true;
    }
    if (key == SDLK_ESCAPE && debugView.open) {
        debugView.open = false;
        return true;
    }
    return false;
}

// What the switches draw over the world, in screen space: lines between points on the ground, and words at units' feet
void App::drawDebugOverlays() {
    if (screen != Screen::Playing) return;
    bool any = false;
    for (bool b : debugView.on) any = any || b;
    if (!any) return;
    const int W = std::max(1, winW), H = std::max(1, winH);
    const Mat4 vp = cam.viewProj((float)W / (float)H);
    const float s = uiScaleFor((float)H), th = renderer.listTextHeight("Ag");
    auto onScreen = [&](float x, float y, float z, float& sx, float& sy) {
        return worldToScreen(vp, x, y, z, W, H, sx, sy) && sx > -200.0f && sy > -200.0f && sx < (float)W + 200.0f && sy < (float)H + 200.0f;
    };
    auto groundLine = [&](float x0, float z0, float x1, float z1, float thick, RGBA c, float lift = 0.05f) {
        float ax = 0.0f, ay = 0.0f, bx = 0.0f, by = 0.0f;
        if (onScreen(x0, terrain.standHeight(x0, z0) + lift, z0, ax, ay) && onScreen(x1, terrain.standHeight(x1, z1) + lift, z1, bx, by))
            renderer.drawLine2D(ax, ay, bx, by, thick, c);
    };
    const float fx = std::floor(cam.focusX), fz = std::floor(cam.focusZ);
    // The tile grid round the camera, and the 64-tile chunk borders further out
    if (debugFlag(DebugViewFlag::Grid)) {
        const int R = (int)std::clamp(cam.distance * 0.9f, 10.0f, 24.0f);
        const RGBA c{ 1.0f, 1.0f, 1.0f, 0.28f };
        for (int i = -R; i <= R; ++i) {
            for (int j = -R; j < R; j += 2) {
                groundLine(fx + (float)i, fz + (float)j, fx + (float)i, fz + (float)j + 2.0f, 1.0f, c);
                groundLine(fx + (float)j, fz + (float)i, fx + (float)j + 2.0f, fz + (float)i, 1.0f, c);
            }
        }
    }
    if (debugFlag(DebugViewFlag::Chunks)) {
        const float R = 160.0f, step = 4.0f;
        const RGBA c{ 1.0f, 0.85f, 0.2f, 0.75f };
        const float cx0 = std::floor((fx - R) / 64.0f) * 64.0f, cz0 = std::floor((fz - R) / 64.0f) * 64.0f;
        for (float line = cx0; line <= fx + R; line += 64.0f) {
            for (float t = fz - R; t < fz + R; t += step) groundLine(line, t, line, t + step, 2.0f * s, c);
        }
        for (float line = cz0; line <= fz + R; line += 64.0f) {
            for (float t = fx - R; t < fx + R; t += step) groundLine(t, line, t + step, line, 2.0f * s, c);
        }
    }
    // Claim borders, each in its faction's color
    if (debugFlag(DebugViewFlag::Claims)) {
        for (const Claim& c : cachedClaims(world)) {
            const FactionColor fc = factionColor(c.owner);
            const RGBA col{ fc.r, fc.g, fc.b, 0.85f };
            constexpr int SEG = 64;
            for (int k = 0; k < SEG; ++k) {
                const float a0 = 6.2831853f * (float)k / SEG, a1 = 6.2831853f * (float)(k + 1) / SEG;
                groundLine(c.x + std::cos(a0) * c.radius, c.z + std::sin(a0) * c.radius, c.x + std::cos(a1) * c.radius, c.z + std::sin(a1) * c.radius,
                           (c.camp ? 1.5f : 2.5f) * s, col, 0.15f);
            }
        }
    }
    const float reach = std::max(30.0f, cam.distance * 1.6f);
    auto near = [&](const Transform* t) { return std::hypot(t->x - cam.focusX, t->z - cam.focusZ) <= reach; };
    // Walking paths: from the unit through the waypoints it has left
    if (debugFlag(DebugViewFlag::Paths)) {
        for (ObjectId u : world.view<SoloMove, Transform>()) {
            const Transform* t = world.get<Transform>(u);
            const SoloMove* m = world.get<SoloMove>(u);
            if (!near(t)) continue;
            float px = t->x, pz = t->z;
            for (size_t k = m->next; k < m->waypoints.size(); ++k) {
                groundLine(px, pz, m->waypoints[k].x, m->waypoints[k].z, 2.0f * s, RGBA{ 0.3f, 0.9f, 1.0f, 0.85f }, 0.2f);
                px = m->waypoints[k].x;
                pz = m->waypoints[k].z;
            }
        }
    }
    // A squad on the move (your group walks): from its middle through its waypoints left, in green
    if (debugFlag(DebugViewFlag::Paths)) {
        for (ObjectId q : world.view<ActiveSquad>()) {
            const ActiveSquad* sq = world.get<ActiveSquad>(q);
            if (sq->arrived || std::hypot(sq->cx - cam.focusX, sq->cz - cam.focusZ) > reach) continue;
            float px = sq->cx, pz = sq->cz;
            for (size_t k = sq->next; k < sq->waypoints.size(); ++k) {
                groundLine(px, pz, sq->waypoints[k].x, sq->waypoints[k].z, 3.0f * s, RGBA{ 0.5f, 1.0f, 0.3f, 0.9f }, 0.2f);
                px = sq->waypoints[k].x;
                pz = sq->waypoints[k].z;
            }
        }
    }
    // Fight lines: red to whom it is fighting, orange to whom it was sent at
    if (debugFlag(DebugViewFlag::Fights)) {
        for (ObjectId u : world.view<Entity, Transform>()) {
            const Transform* t = world.get<Transform>(u);
            if (!near(t) || outCold(world, u)) continue;
            auto lineTo = [&](ObjectId foe, RGBA c) {
                const Transform* ft = world.get<Transform>(foe);
                float ax = 0.0f, ay = 0.0f, bx = 0.0f, by = 0.0f;
                if (ft && onScreen(t->x, t->y + 1.0f, t->z, ax, ay) && onScreen(ft->x, ft->y + 1.0f, ft->z, bx, by)) renderer.drawLine2D(ax, ay, bx, by, 2.0f * s, c);
            };
            if (const Combat* c = world.get<Combat>(u); c && c->target != NO_OBJECT) lineTo(c->target, RGBA{ 1.0f, 0.2f, 0.2f, 0.9f });
            else if (const AttackOrder* a = world.get<AttackOrder>(u)) lineTo(a->target, RGBA{ 1.0f, 0.6f, 0.1f, 0.9f });
        }
    }
    // #ids, health and tasks: a stack of short lines at each thing's feet, nearest the camera first
    const bool idsUnits = debugFlag(DebugViewFlag::IdsUnits), idsProps = debugFlag(DebugViewFlag::IdsProps), idsItems = debugFlag(DebugViewFlag::IdsItems);
    const bool tasks = debugFlag(DebugViewFlag::Tasks), health = debugFlag(DebugViewFlag::Health);
    if (idsUnits || idsProps || idsItems || tasks || health) {
        std::vector<std::pair<float, ObjectId>> list;
        for (ObjectId o : world.view<Transform>()) {
            const bool ent = world.has<Entity>(o), prop = world.has<Prop>(o), item = world.has<GroundItem>(o);
            if (!((ent && (idsUnits || tasks || health)) || (prop && idsProps) || (item && idsItems))) continue;
            const Transform* t = world.get<Transform>(o);
            if (near(t)) list.push_back({ std::hypot(t->x - cam.focusX, t->z - cam.focusZ), o });
        }
        std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        if (list.size() > 250) list.resize(250);
        for (const auto& [d, o] : list) {
            const Transform* t = world.get<Transform>(o);
            const bool ent = world.has<Entity>(o);
            std::vector<std::pair<std::string, RGBA>> lines;
            if ((ent && idsUnits) || (!ent && (idsProps || idsItems))) {
                const RGBA tint = ent ? RGBA{ 0.6f, 0.85f, 1.0f, 1.0f } : world.has<Prop>(o) ? RGBA{ 1.0f, 0.8f, 0.45f, 1.0f } : RGBA{ 0.6f, 1.0f, 0.6f, 1.0f };
                lines.push_back({ "#" + std::to_string((unsigned)o), tint });
            }
            if (ent && health) {
                if (const Needs* n = world.get<Needs>(o)) {
                    const float f = n->maxHp > 0 ? (float)n->hp / (float)n->maxHp : 0.0f;
                    lines.push_back({ std::to_string(n->hp) + "/" + std::to_string(n->maxHp), RGBA{ 1.0f - 0.6f * f, 0.4f + 0.6f * f, 0.35f, 1.0f } });
                }
            }
            if (ent && tasks && !outCold(world, o)) {
                const std::string task = taskNameOf(world, o);
                if (!task.empty()) lines.push_back({ task, RGBA{ 0.9f, 0.9f, 0.9f, 1.0f } });
            }
            if (lines.empty()) continue;
            float sx = 0.0f, sy = 0.0f;
            const float lift = ent ? 0.0f : world.has<Prop>(o) ? 0.6f : 0.2f;
            if (!onScreen(t->x, t->y + lift, t->z, sx, sy) || sx < 0.0f || sy < 0.0f || sx > (float)W || sy > (float)H) continue;
            float w = 0.0f;
            for (const auto& l : lines) w = std::max(w, renderer.listTextWidth(l.first));
            const float pad = 3.0f * s, y0 = sy + 4.0f * s;
            renderer.drawRect(Rect{ sx - w * 0.5f - pad, y0, w + 2.0f * pad, th * (float)lines.size() + pad }, RGBA{ 0.0f, 0.0f, 0.0f, 0.65f });
            for (size_t k = 0; k < lines.size(); ++k) {
                const float lw = renderer.listTextWidth(lines[k].first);
                renderer.drawListText(lines[k].first, sx - lw * 0.5f, y0 + pad * 0.5f + th * (float)k, lines[k].second);
            }
        }
    }
    // What is under the cursor, at the top left
    if (debugFlag(DebugViewFlag::Cursor)) {
        const std::vector<ObjectId> under = thingsUnderPointer();
        std::vector<std::string> lines;
        for (ObjectId o : under) {
            const std::string full = describeThing(o, true);
            size_t at = 0;
            while (at <= full.size() && lines.size() < 14) {
                const size_t nl = full.find('\n', at);
                lines.push_back(full.substr(at, nl == std::string::npos ? std::string::npos : nl - at));
                if (nl == std::string::npos) break;
                at = nl + 1;
            }
        }
        if (lines.empty()) lines.push_back(lang("UILABEL_DEBUGVIEW_CURSOR_NONE"));
        const float boxW = std::min((float)W * 0.5f, 760.0f * s), pad = 6.0f * s, x = 10.0f * s, y = 60.0f * s;
        renderer.drawRect(Rect{ x, y, boxW, th * (float)lines.size() + 2.0f * pad }, RGBA{ 0.0f, 0.0f, 0.0f, 0.75f });
        for (size_t k = 0; k < lines.size(); ++k)
            renderer.drawListText(renderer.fitListText(lines[k], boxW - 2.0f * pad), x + pad, y + pad + th * (float)k, RGBA{ 0.95f, 0.95f, 0.95f, 1.0f });
    }
}

// The control channel's and console's debugview [open|close|off|<switch> [on|off]]: the menu's state, or a switch set by its short name
std::string App::debugViewCommand(const std::string& what, const std::string& value) {
    static const char* const NAMES[DEBUG_VIEW_FLAGS] = { "grid", "chunks", "navmesh", "claims", "idsunits", "idsprops", "idsitems",
                                                         "paths", "fights", "tasks", "health", "cursor", "fps" };
    if (what == "open" || what == "close") debugView.open = what == "open";
    else if (what == "off") debugView.on = {};
    else if (!what.empty()) {
        int i = 0;
        while (i < DEBUG_VIEW_FLAGS && what != NAMES[i]) ++i;
        if (i == DEBUG_VIEW_FLAGS) {
            std::string all;
            for (const char* n : NAMES) all += std::string(" ") + n;
            return "no switch '" + what + "'; they are:" + all;
        }
        debugView.on[i] = value == "on" ? true : value == "off" ? false : !debugView.on[i];
    }
    std::string out = std::string("debug view ") + (debugView.open ? "open" : "shut") + "; on:";
    bool any = false;
    for (int i = 0; i < DEBUG_VIEW_FLAGS; ++i) {
        if (!debugView.on[i]) continue;
        out += std::string(" ") + NAMES[i];
        any = true;
    }
    return any ? out : out + " nothing";
}