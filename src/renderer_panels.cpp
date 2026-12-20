#include "motivation.h"
#include "renderer_internal.h"

using namespace render_detail;

namespace {
struct FilterEntry {
    const char* label;
    LogKind kind;
    bool heading;
};

const FilterEntry kFilterEntries[] = {
    { "UILABEL_NPC_MESSAGES", LogKind::Other, true },
    { "UILABEL_SHOW_NPC_INFO", LogKind::Npc, false },
    { "UILABEL_COMBAT_MESSAGES", LogKind::Other, true },
    { "UILABEL_SEEN", LogKind::Seen, false },
    { "UILABEL_HIT", LogKind::Hit, false },
    { "UILABEL_MISS", LogKind::Miss, false },
    { "UILABEL_DAMAGE", LogKind::Damage, false },
    { "UILABEL_EXPERIENCE_MESSAGES", LogKind::Other, true },
    { "UILABEL_EXPERIENCE", LogKind::Xp, false },
    { "UILABEL_ITEM_MESSAGES", LogKind::Other, true },
    { "UILABEL_PICKUP", LogKind::Pickup, false },
    { "UILABEL_DROP", LogKind::Drop, false },
    { "UILABEL_LOOT", LogKind::Loot, false },
    { "UILABEL_TASK_MESSAGES", LogKind::Other, true },
    { "UILABEL_FAILED_PATHFINDING", LogKind::PathFail, false },
    { "UILABEL_FAILED_TASK", LogKind::TaskFail, false },
    { "UILABEL_NEW_TASKS", LogKind::TaskNew, false },
    { "UILABEL_TASK_CANCELATIONS", LogKind::TaskCancel, false },
    { "UILABEL_STUCK", LogKind::Stuck, false },
    { "UILABEL_BLOCKED_ORDERS", LogKind::Blocked, false },
    { "UILABEL_CLAIM_MESSAGES", LogKind::Other, true },
    { "UILABEL_CLAIM_UPDATES", LogKind::Claim, false },
};

constexpr int kFilterRowCount = (int)(sizeof(kFilterEntries) / sizeof(kFilterEntries[0]));
}

float Renderer::profileCardHeight(int H) {
    const float s = uiScaleFor(H);
    const float line = listTextHeight("Ag");
    const float statRow = line + 3.0f * s + 8.0f * s + 9.0f * s;
    return 10.0f * s + uiTextHeight("Ag") + 6.0f * s + 3.0f * (line + 6.0f * s) + 7.0f * statRow + 4.0f * s;
}

void Renderer::drawWorldMap(const WorldMapLayout& L, const std::vector<MapDot>& dots, float cx, float cz, float span,
                            const WorldMapMarks& marks) {
    pollOverview();
    const float s = uiScale();
    const RGBA black{ 0.0f, 0.0f, 0.0f, 1.0f };
    const Rect& w = L.window;
    const Rect& r = L.map;

    drawRect(Rect{ w.x - 1.5f * s, w.y - 1.5f * s, w.w + 3.0f * s, w.h + 3.0f * s }, theme::alpha(theme::PINK, 0.95f));
    drawRect(w, theme::alpha(theme::MENU_FILL, 0.97f));
    drawTitleBar(L.bar, ICON_NONE, lang("UILABEL_WORLD_MAP"));
    drawCloseButton(L.close);

    drawRect(r, RGBA{ 0.10f, 0.20f, 0.30f, 1.0f });
    if (span <= 0.0f || r.w <= 0.0f || r.h <= 0.0f) return;

    const float across = mapSpanAcross(r, span);
    const float xHi = cx + across * 0.5f, xLo = cx - across * 0.5f;
    const float zHi = cz + span * 0.5f, zLo = cz - span * 0.5f;
    auto sx = [&](float x) { return r.x + (xHi - x) / across * r.w; };
    auto sy = [&](float z) { return r.y + (zHi - z) / span * r.h; };

    if (overviewTex_ && overviewSize_ > 0.0f) {
        const float size = overviewSize_, ext = overviewExtent_;
        auto u = [&](float x) { return (size - x) / ext; };
        auto v = [&](float z) { return (size - z) / ext; };
        const float ax = std::min(xHi, size), bx = std::max(xLo, 0.0f);
        const float az = std::min(zHi, size), bz = std::max(zLo, 0.0f);
        if (ax > bx && az > bz) drawUiQuad(overviewTex_, sx(ax), sy(az), sx(bx), sy(bz), u(ax), v(az), u(bx), v(bz), WHITE);
    }

    std::vector<UiVert> tris;
    auto line = [&](float x0, float y0, float x1, float y1, float width, RGBA c) {
        const float dx = x1 - x0, dy = y1 - y0, len = std::sqrt(dx * dx + dy * dy);
        if (len <= 0.0f) return;
        const float ux = dx / len, uy = dy / len, h = width * 0.5f;
        const float nx = -uy * h, ny = ux * h;
        x0 -= ux * h; y0 -= uy * h; x1 += ux * h; y1 += uy * h;
        tris.insert(tris.end(), { { x0 + nx, y0 + ny, c }, { x1 + nx, y1 + ny, c }, { x1 - nx, y1 - ny, c },
                                  { x0 + nx, y0 + ny, c }, { x1 - nx, y1 - ny, c }, { x0 - nx, y0 - ny, c } });
    };
    auto ring = [&](float x, float y, float radius, float width, RGBA c) {
        const int segs = std::clamp((int)(radius * 0.5f), 32, 128);
        const float rIn = radius - width * 0.5f, rOut = radius + width * 0.5f;
        for (int i = 0; i < segs; ++i) {
            const float a0 = TWO_PI * i / segs, a1 = TWO_PI * (i + 1) / segs;
            const float c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
            tris.insert(tris.end(), { { x + c0 * rIn, y + s0 * rIn, c }, { x + c0 * rOut, y + s0 * rOut, c },
                                      { x + c1 * rOut, y + s1 * rOut, c }, { x + c0 * rIn, y + s0 * rIn, c },
                                      { x + c1 * rOut, y + s1 * rOut, c }, { x + c1 * rIn, y + s1 * rIn, c } });
        }
    };
    auto square = [&](float x, float y, float side, RGBA c) {
        const float h = side * 0.5f;
        tris.insert(tris.end(), { { x - h, y - h, c }, { x + h, y - h, c }, { x + h, y + h, c },
                                  { x - h, y - h, c }, { x + h, y + h, c }, { x - h, y + h, c } });
    };
    auto rect = [&](float x, float y, float halfW, float halfH, RGBA c) {
        tris.insert(tris.end(), { { x - halfW, y - halfH, c }, { x + halfW, y - halfH, c }, { x + halfW, y + halfH, c },
                                  { x - halfW, y - halfH, c }, { x + halfW, y + halfH, c }, { x - halfW, y + halfH, c } });
    };
    auto diamond = [&](float x, float y, float half, RGBA c) {
        tris.insert(tris.end(), { { x, y - half, c }, { x + half, y, c }, { x, y + half, c },
                                  { x, y - half, c }, { x, y + half, c }, { x - half, y, c } });
    };
    auto disc = [&](float x, float y, float radius, RGBA c) {
        const int segs = std::clamp((int)(radius * 0.5f), 24, 128);
        for (int i = 0; i < segs; ++i) {
            const float a0 = TWO_PI * i / segs, a1 = TWO_PI * (i + 1) / segs;
            tris.insert(tris.end(), { { x, y, c }, { x + std::cos(a0) * radius, y + std::sin(a0) * radius, c },
                                      { x + std::cos(a1) * radius, y + std::sin(a1) * radius, c } });
        }
    };
    auto triangle = [&](float x, float y, float half, RGBA c) {
        tris.insert(tris.end(), { { x, y - half, c }, { x + half, y + half * 0.8f, c }, { x - half, y + half * 0.8f, c } });
    };
    // Fog of war: each row's unseen stretches, as black boxes cut to the map
    if (marks.fog && marks.fogSize > 0 && (int)marks.fog->size() >= marks.fogSize * marks.fogSize) {
        const RGBA dark{ 0.02f, 0.02f, 0.03f, 1.0f };
        const int n = marks.fogSize;
        const int z0 = std::max(0, (int)std::floor(zLo)), z1 = std::min(n - 1, (int)std::ceil(zHi));
        const int x0 = std::max(0, (int)std::floor(xLo)), x1 = std::min(n - 1, (int)std::ceil(xHi));
        for (int z = z0; z <= z1; ++z) {
            int x = x0;
            while (x <= x1) {
                if ((*marks.fog)[(size_t)z * n + x]) {
                    ++x;
                    continue;
                }
                int e = x;
                while (e + 1 <= x1 && !(*marks.fog)[(size_t)z * n + e + 1]) ++e;
                // Tiles x..e cover x to e+1; the map runs right to left in x and bottom to top in z
                float ax = sx((float)e + 1.0f), bx = sx((float)x), ay = sy((float)z + 1.0f), by = sy((float)z);
                ax = std::max(ax, r.x);
                bx = std::min(bx, r.x + r.w);
                ay = std::max(ay, r.y);
                by = std::min(by, r.y + r.h);
                if (bx > ax && by > ay) {
                    tris.insert(tris.end(), { { ax, ay, dark }, { bx, ay, dark }, { bx, by, dark }, { ax, ay, dark }, { bx, by, dark }, { ax, by, dark } });
                }
                x = e + 1;
            }
        }
    }
    auto inMap = [&](float px, float py) { return r.contains(px, py); };
    auto isMark = [](MapDotKind k) {
        return k == MapDotKind::Prop || k == MapDotKind::Altar || k == MapDotKind::Vehicle || k == MapDotKind::Storage ||
               k == MapDotKind::Item || k == MapDotKind::Resource;
    };

    const float rim = std::max(1.0f, s);

    // The claims, under every mark and clipped to the map: the campfires' first, faint, then the Altars' over them, each in its
    // owner's colour, filled lightly and ringed. Zoomed out, a claim is drawn no smaller than a ring round its Altar's mark (a dot
    // for a campfire's), so every one shows where it is.
    if (!marks.zones.empty()) {
        const float perTile = r.h / span;
        const float altarLeast = std::max(7.0f, 9.5f * s) + 1.6f * rim + 4.0f * s, campLeast = std::max(3.0f, 4.0f * s);
        beginClip(r);
        for (int pass = 0; pass < 2; ++pass) {
            for (const MapZone& zone : marks.zones) {
                if (zone.camp != (pass == 0)) continue;
                const float px = sx(zone.at.x), py = sy(zone.at.z);
                const float rad = std::max(zone.radius * perTile, zone.camp ? campLeast : altarLeast);
                if (rad <= 0.0f || px + rad < r.x || px - rad > r.x + r.w || py + rad < r.y || py - rad > r.y + r.h) continue;
                const RGBA c = zone.color;
                disc(px, py, rad, RGBA{ c.r, c.g, c.b, zone.camp ? 0.10f : 0.22f });
                const float lw = zone.camp ? std::max(1.0f, 1.2f * s) : std::max(2.0f, 2.2f * s);
                if (!zone.camp) ring(px, py, rad, lw + 2.0f * rim, RGBA{ 0.0f, 0.0f, 0.0f, 0.55f });
                ring(px, py, rad, lw, RGBA{ c.r, c.g, c.b, zone.camp ? 0.50f : 0.95f });
            }
        }
        drawUiTris(tris);
        tris.clear();
        endClip();
    }

    const RGBA purple{ 0.62f, 0.25f, 0.88f, 1.0f };
    const RGBA itemRed{ 0.95f, 0.18f, 0.16f, 1.0f };
    const RGBA crate{ 0.86f, 0.56f, 0.22f, 1.0f }, crateLid{ 0.52f, 0.30f, 0.10f, 1.0f };
    const RGBA cart{ 0.30f, 0.82f, 0.95f, 1.0f };
    const RGBA gold{ 1.0f, 0.80f, 0.20f, 1.0f }, altarHeart{ 0.75f, 0.10f, 0.12f, 1.0f };
    const float propSide = std::max(4.0f, 6.0f * s);
    const float itemSide = std::max(3.0f, 4.0f * s);
    const float nodeHalf = std::max(3.0f, 4.0f * s);
    // One mark, at (px, py); fade < 1 draws it see-through (a hidden layer's button)
    auto mark = [&](MapDotKind kind, float px, float py, RGBA tint, float fade) {
        auto f = [&](RGBA c) { return RGBA{ c.r, c.g, c.b, c.a * fade }; };
        const RGBA k = f(black);
        switch (kind) {
        case MapDotKind::Item:
            square(px, py, itemSide + 2.0f * rim, k);
            square(px, py, itemSide, f(itemRed));
            break;
        case MapDotKind::Resource:
            triangle(px, py, nodeHalf + 1.6f * rim, k);
            triangle(px, py, nodeHalf, f(tint));
            break;
        case MapDotKind::Prop:
            square(px, py, propSide + 2.0f * rim, k);
            square(px, py, propSide, f(purple));
            break;
        case MapDotKind::Storage: {
            // A crate: a box with its lid
            const float h = std::max(4.5f, 6.0f * s);
            rect(px, py, h + rim, h + rim, k);
            rect(px, py, h, h, f(crate));
            rect(px, py - h * 0.45f, h, h * 0.22f, f(crateLid));
            rect(px, py + h * 0.25f, h * 0.15f, h * 0.55f, f(crateLid));
            break;
        }
        case MapDotKind::Vehicle: {
            // A cart: a long body on two wheels
            const float bodyW = std::max(5.5f, 7.5f * s), h = std::max(3.0f, 4.0f * s), wheel = std::max(2.0f, 2.6f * s);
            const RGBA hub = f(RGBA{ 0.85f, 0.85f, 0.85f, 1.0f });
            rect(px, py - h * 0.3f, bodyW + rim, h + rim, k);
            rect(px, py - h * 0.3f, bodyW, h, f(cart));
            square(px - bodyW * 0.55f, py + h * 0.85f, 2.0f * wheel + 2.0f * rim, k);
            square(px + bodyW * 0.55f, py + h * 0.85f, 2.0f * wheel + 2.0f * rim, k);
            square(px - bodyW * 0.55f, py + h * 0.85f, 2.0f * wheel, hub);
            square(px + bodyW * 0.55f, py + h * 0.85f, 2.0f * wheel, hub);
            break;
        }
        case MapDotKind::Altar: {
            // A gold diamond with a red heart
            const float h = std::max(7.0f, 9.5f * s);
            diamond(px, py, h + 1.6f * rim, k);
            diamond(px, py, h, f(gold));
            diamond(px, py, h * 0.4f, f(altarHeart));
            break;
        }
        default:
            break;
        }
    };
    // Drawn in this order, so the rarer and more important marks sit on top: items, resource nodes, plain props, stores, vehicles,
    // altars
    const MapDotKind layers[] = { MapDotKind::Item, MapDotKind::Resource, MapDotKind::Prop, MapDotKind::Storage, MapDotKind::Vehicle,
                                  MapDotKind::Altar };
    for (MapDotKind layer : layers) {
        for (const MapDot& dot : dots) {
            if (dot.kind != layer) continue;
            const float px = sx(dot.at.x), py = sy(dot.at.z);
            if (inMap(px, py)) mark(layer, px, py, dot.tint, 1.0f);
        }
    }
    drawUiTris(tris);
    tris.clear();

    const float d = std::max(6.0f, 9.0f * s);
    // A unit's dot: yours the plain dot, foes red, the rest grey
    auto unitDot = [&](MapDotKind kind, float px, float py, float fade) {
        const float h = d * 0.5f;
        if (kind == MapDotKind::Player) {
            if (!dotTex_) dotTex_ = MakeDotTexture();
            drawUiQuad(dotTex_, px - h, py - h, px + h, py + h, 0.0f, 0.0f, 1.0f, 1.0f, RGBA{ 1.0f, 1.0f, 1.0f, fade });
            return;
        }
        if (!dotWhiteTex_) dotWhiteTex_ = MakeDotTexture(true);
        RGBA tint = kind == MapDotKind::Hostile ? RGBA{ 1.0f, 0.25f, 0.25f, 1.0f } : RGBA{ 0.6f, 0.6f, 0.6f, 1.0f };
        tint.a *= fade;
        drawUiQuad(dotWhiteTex_, px - h, py - h, px + h, py + h, 0.0f, 0.0f, 1.0f, 1.0f, tint);
    };
    for (const MapDot& dot : dots) {
        if (isMark(dot.kind)) continue;
        const float px = sx(dot.at.x), py = sy(dot.at.z);
        if (inMap(px, py)) unitDot(dot.kind, px, py, 1.0f);
    }

    const float edge = std::max(1.0f, 1.0f * s);
    if (marks.moveAlpha > 0.0f) {
        const float px = sx(marks.moveX), py = sy(marks.moveZ);
        if (inMap(px, py)) {
            const float h = 6.0f * s, lw = std::max(2.0f, 2.5f * s);
            const RGBA k{ 0.0f, 0.0f, 0.0f, marks.moveAlpha };
            const RGBA g{ 0.30f, 1.0f, 0.30f, marks.moveAlpha };
            line(px - h, py - h, px + h, py + h, lw + 2.0f * edge, k);
            line(px - h, py + h, px + h, py - h, lw + 2.0f * edge, k);
            line(px - h, py - h, px + h, py + h, lw, g);
            line(px - h, py + h, px + h, py - h, lw, g);
        }
    }

    {
        const float px = sx(marks.camX), py = sy(marks.camZ);
        if (inMap(px, py)) {
            const float rad = 7.0f * s, lw = std::max(1.5f, 1.5f * s);
            const float fx = std::sin(marks.camYaw), fy = std::cos(marks.camYaw);
            const float qx = -fy, qy = fx;
            auto at = [&](float ahead, float side, float& ox, float& oy) {
                ox = px + fx * ahead * rad + qx * side * rad;
                oy = py + fy * ahead * rad + qy * side * rad;
            };
            float ax, ay, bx, by, cx2, cy2;
            at(2.1f, 0.0f, ax, ay);
            at(-0.45f, 1.8f, bx, by);
            at(-0.45f, -1.8f, cx2, cy2);
            const RGBA yellow{ 1.0f, 0.86f, 0.18f, 1.0f };
            for (int pass = 0; pass < 2; ++pass) {
                const RGBA c = pass == 0 ? black : yellow;
                const float wdt = pass == 0 ? lw + 2.0f * edge : lw;
                line(ax, ay, bx, by, wdt, c);
                line(bx, by, cx2, cy2, wdt, c);
                line(cx2, cy2, ax, ay, wdt, c);
                ring(px, py, rad, wdt, c);
            }
        }
    }
    drawUiTris(tris);
    tris.clear();

    // The layer buttons: lit while their layer shows, each with its layer's mark (faded while hidden) and its name
    for (int i = 0; i < MAP_LAYER_COUNT; ++i) {
        const Rect& b = L.layers[i];
        if (b.w <= 0.0f) continue;
        const bool on = marks.layers.on[i];
        drawRow(b, mouseOver(b), on);
        const float textX = b.x + b.h, textW = std::max(0.0f, b.x + b.w - textX - 4.0f * s);
        drawTextIn(Rect{ textX, b.y, textW, b.h }, fitText(lang(MAP_LAYER_LABELS[i]), textW, false), on ? theme::TEXT : theme::TEXT_DIM);
    }
    const RGBA claimTint{ 1.0f, 0.86f, 0.45f, 1.0f };
    for (int i = 0; i < MAP_LAYER_COUNT; ++i) {
        const Rect& b = L.layers[i];
        if (b.w <= 0.0f) continue;
        const float fade = marks.layers.on[i] ? 1.0f : 0.35f;
        const float px = b.x + b.h * 0.5f, py = b.y + b.h * 0.5f;
        switch ((MapLayer)i) {
        case MapLayer::Altars: mark(MapDotKind::Altar, px, py, WHITE, fade); break;
        case MapLayer::AltarClaims:
        case MapLayer::CampClaims: {
            const bool camp = (MapLayer)i == MapLayer::CampClaims;
            const float zr = b.h * 0.32f;
            disc(px, py, zr, RGBA{ claimTint.r, claimTint.g, claimTint.b, (camp ? 0.18f : 0.40f) * fade });
            ring(px, py, zr, camp ? std::max(1.0f, 1.2f * s) : std::max(2.0f, 2.2f * s),
                 RGBA{ claimTint.r, claimTint.g, claimTint.b, (camp ? 0.55f : 1.0f) * fade });
            break;
        }
        case MapLayer::Stores: mark(MapDotKind::Storage, px, py, WHITE, fade); break;
        case MapLayer::Vehicles: mark(MapDotKind::Vehicle, px, py, WHITE, fade); break;
        case MapLayer::Props: mark(MapDotKind::Prop, px, py, WHITE, fade); break;
        case MapLayer::Resources: mark(MapDotKind::Resource, px, py, RGBA{ 0.30f, 0.78f, 0.30f, 1.0f }, fade); break;
        case MapLayer::Items: mark(MapDotKind::Item, px, py, WHITE, fade); break;
        default: break;
        }
    }
    drawUiTris(tris);
    for (int i = 0; i < MAP_LAYER_COUNT; ++i) {
        const MapLayer layer = (MapLayer)i;
        const Rect& b = L.layers[i];
        if (b.w <= 0.0f || (layer != MapLayer::Yours && layer != MapLayer::Others)) continue;
        unitDot(layer == MapLayer::Yours ? MapDotKind::Player : MapDotKind::Hostile, b.x + b.h * 0.5f, b.y + b.h * 0.5f,
                marks.layers.on[i] ? 1.0f : 0.35f);
    }
}

void Renderer::drawUnitPanel(World& w, const UnitPanelLayout& L, const std::vector<ObjectId>& units, bool running,
                             int repView, const std::string* renameText, int floorLevel, bool floorManual, bool formOpen,
                             const std::string* factionNameEdit) {
    const float s = uiScale();
    const float bgAlpha = 0.5f;
    drawRect(L.panel, RGBA{ 0.085f, 0.035f, 0.045f, bgAlpha });
    drawTitleBar(L.title, ICON_SQUAD_PANEL, lang("UILABEL_SQUAD_PANEL"));
    drawCollapseButton(L.toggle, L.collapsed);
    if (L.collapsed) return;

    {
        const float th = listTextHeight("Ag");
        auto tab = [&](const Rect& r, const std::string& label, bool on) {
            if (r.w <= 0.0f) return;
            const bool hot = !on && r.contains(mouseX_, mouseY_);
            if (hot) noteHover(r);
            drawRect(r, on ? theme::alpha(theme::GOLD_DEEP, 0.95f) : RGBA{ 0.16f, 0.07f, 0.085f, hot ? 1.0f : 0.9f });
            drawBevel(r);
            if (on) drawRect(Rect{ r.x, r.y + r.h - 2.0f, r.w, 2.0f }, theme::GOLD);
            const std::string t = fitText(label, r.w - 6.0f * s, false);
            drawListText(t, r.x + (r.w - listTextWidth(t)) * 0.5f, r.y + (r.h - th) * 0.5f,
                         on ? WHITE : theme::TEXT_DIM);
        };
        tab(L.tabSquad, lang("UILABEL_SQUAD_TAB"), L.tab == FACTION_TAB_SQUAD);
        tab(L.tabFaction, lang("UILABEL_FACTION_TAB"), L.tab == FACTION_TAB_FACTION);
    }
    if (L.tab == FACTION_TAB_FACTION) {
        {
            const float th = listTextHeight("Ag");
            static const char* const SUB_KEYS[3] = { "UILABEL_FACTION_SUB_SQUADS", "UILABEL_FACTION_SUB_REPUTATION", "UILABEL_FACTION_SUB_SETTINGS" };
            for (int i = 0; i < 3; ++i) {
                const Rect& r = L.subTabs[(size_t)i];
                if (r.w <= 0.0f) continue;
                const bool on = L.sub == i, hot = !on && r.contains(mouseX_, mouseY_);
                if (hot) noteHover(r);
                drawRect(r, on ? theme::alpha(theme::GOLD_DEEP, 0.95f) : RGBA{ 0.16f, 0.07f, 0.085f, hot ? 1.0f : 0.9f });
                drawBevel(r);   // as the tabs above it
                if (on) drawRect(Rect{ r.x, r.y + r.h - 2.0f, r.w, 2.0f }, theme::GOLD);
                const std::string t = fitText(lang(SUB_KEYS[i]), r.w - 6.0f * s, false);
                drawListText(t, r.x + (r.w - listTextWidth(t)) * 0.5f, r.y + (r.h - th) * 0.5f, on ? WHITE : theme::TEXT_DIM);
            }
        }
        if (L.sub == FACTION_SUB_REPUTATION) {
            drawReputationList(w, L, repView);
        } else if (L.view.w > 0.0f && L.view.h > 0.0f) {
            beginClip(L.view);
            if (L.sub == FACTION_SUB_SETTINGS) drawFactionSettings(w, L, factionNameEdit);
            else drawSquadGrid(w, L, renameText);
            endClip();
        }
        if (L.subScrollable()) {
            drawRect(L.subTrack, RGBA{ 0.24f, 0.10f, 0.12f, bgAlpha });
            drawRect(L.subThumb, L.subThumb.contains(mouseX_, mouseY_) ? RGBA{ 0.96f, 0.88f, 0.76f, 1.0f } : RGBA{ 0.80f, 0.70f, 0.60f, 1.0f });
        }
        return;
    }

    auto mode = [&](const Rect& r, const std::string& text, bool on) {
        const bool hot = r.contains(mouseX_, mouseY_);
        drawButtonPlate(r, true, on || hot, 3.0f * s, hot);
        drawListTextIn(Rect{ r.x + 2.0f * s, r.y, r.w - 4.0f * s, r.h }, text, buttonInk(true, on || hot, on), true, 0.5f);
    };
    {
        const int current = w.resource<SquadBook>().current;
        const std::string& custom = w.resource<SquadBook>().names[(size_t)current];
        std::string head = langf("UILABEL_SQUAD_HEADING", { std::to_string(current + 1) });
        if (!custom.empty()) head += "  " + custom;
        const Rect& h = L.squadHeading;
        const std::string shown = fitTextTip(head, h.w, h);
        drawListText(shown, h.x, h.y + (h.h - listTextHeight(shown)) * 0.5f, theme::GOLD);
    }
    mode(L.paceButton, running ? lang("UILABEL_PACE_RUN") : lang("UILABEL_PACE_WALK"), running);
    mode(L.formButton, lang("UILABEL_FORM_BUTTON"), formOpen);
    noteTip(lang("UILABEL_FORM_TIP"), L.formButton);
    mode(L.selectButton, lang("UILABEL_SELECT_MENU"), false);
    {
        mode(L.optimizeAllButton, lang("UILABEL_OPTIMIZE"), false);
        noteTip(lang("UILABEL_OPTIMIZE_ALL_TIP"), L.optimizeAllButton);
    }
    {
        mode(L.floorButton, lang("UILABEL_FLOOR_BUTTON"), floorManual);
        const std::string now = langf("MISC_FLOOR_NOW", { std::to_string(std::max(0, floorLevel) + 1) });
        noteTip(now + ". " + lang(floorManual ? "UILABEL_FLOOR_MANUAL_TIP" : "UILABEL_FLOOR_AUTO_TIP"), L.floorButton);
    }

    for (const UnitCell& c : L.cells) {
        const ObjectId e = units[c.index];
        const bool selected = w.has<Selected>(e);
        const Rect frame{ c.rect.x - 2.0f, c.rect.y - 2.0f, c.rect.w + 4.0f, c.rect.h + 4.0f };
        if (c.rect.contains(mouseX_, mouseY_)) noteHover(c.rect);
        drawRect(frame, selected ? RGBA{ 0.74f, 0.54f, 0.24f, 1.0f } : RGBA{ 0.42f, 0.20f, 0.24f, bgAlpha });
        drawRect(Rect{ c.rect.x, c.rect.y, c.rect.w, c.rect.w }, RGBA{ 0.16f, 0.07f, 0.085f, bgAlpha });

        const TextTex& g = unitPortrait(w, e);
        drawPortrait(g, Rect{ c.rect.x, c.rect.y, c.rect.w, c.rect.w }, unitSaturation(w, e));

        const Needs* nd = w.get<Needs>(e);
        if (nd && nd->maxHp > 0 && nd->hp < nd->maxHp) {
            const float lost = std::clamp(1.0f - (float)nd->hp / (float)nd->maxHp, 0.0f, 1.0f);
            const float gh = c.rect.w * lost;
            if (gh > 0.0f) {
                drawRectGradient(Rect{ c.rect.x, c.rect.y + c.rect.w - gh, c.rect.w, gh },
                                 theme::alpha(theme::HURT, 0.0f), theme::alpha(theme::HURT, 0.65f));
            }
        }

        const float frac = (nd && nd->maxHp > 0) ? std::clamp((float)nd->hp / (float)nd->maxHp, 0.0f, 1.0f) : 0.0f;
        const float barY = c.rect.y + c.rect.w + 3.0f * s, barH = 4.0f * s;
        drawRect(Rect{ c.rect.x, barY, c.rect.w, barH }, RGBA{ 0.24f, 0.11f, 0.13f, bgAlpha });
        drawRect(Rect{ c.rect.x, barY, c.rect.w * frac, barH }, theme::HEALTH_BAR);

        const Name* nm = w.get<Name>(e);
        const std::string full = nm ? nm->text : std::string(lang("UILABEL_UNNAMED_UNIT"));
        drawListTextIn(Rect{ c.rect.x, c.rect.y + c.rect.w + 8.0f * s, c.rect.w, listTextHeight("Ag") }, full, WHITE, false);
    }

    if (L.track.h > 0.0f || L.scrollUp.h > 0.0f) {
        drawRect(L.track, RGBA{ 0.24f, 0.10f, 0.12f, bgAlpha });
        if (L.scrollable()) drawRect(L.thumb, L.thumb.contains(mouseX_, mouseY_) ? RGBA{ 0.96f, 0.88f, 0.76f, 1.0f }
                                                                                : RGBA{ 0.80f, 0.70f, 0.60f, 1.0f });
        auto arrow = [&](const Rect& r, bool up, bool can) {
            if (r.h <= 0.0f) return;
            const bool hot = can && r.contains(mouseX_, mouseY_);
            drawButtonPlate(r, can, hot, 2.0f * s, hot);
            const RGBA c = can ? WHITE : RGBA{ 0.56f, 0.49f, 0.45f, 0.6f };
            const float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f, hw = r.w * 0.3f, hh = r.h * 0.22f;
            if (up) drawUiTris({ { cx, cy - hh, c }, { cx + hw, cy + hh, c }, { cx - hw, cy + hh, c } });
            else drawUiTris({ { cx - hw, cy - hh, c }, { cx + hw, cy - hh, c }, { cx, cy + hh, c } });
        };
        arrow(L.scrollUp, true, L.scrollRow > 0);
        arrow(L.scrollDown, false, L.scrollRow < L.maxScroll());
    }
}

void Renderer::drawSquadGrid(World& w, const UnitPanelLayout& L, const std::string* renameText) {
    const float s = uiScale();
    const float th = listTextHeight("Ag");
    const SquadBook& book = w.resource<SquadBook>();
    const std::array<int, SQUAD_COUNT> sizes = squadSizes(w);
    const bool inView = L.view.contains(mouseX_, mouseY_);
    // The part of a rectangle that shows in the view: where hovering it counts
    auto visibleRect = [&](const Rect& r) {
        const float x0 = std::max(r.x, L.view.x), y0 = std::max(r.y, L.view.y);
        const float x1 = std::min(r.x + r.w, L.view.x + L.view.w), y1 = std::min(r.y + r.h, L.view.y + L.view.h);
        return Rect{ x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0) };
    };
    for (int k = 0; k < SQUAD_COUNT; ++k) {
        const Rect& r = L.squadCells[(size_t)k];
        if (r.w <= 0.0f) continue;
        const bool current = k == book.current;
        const bool hot = inView && r.contains(mouseX_, mouseY_);
        if (hot) noteHover(r);
        drawRect(r, current ? theme::alpha(theme::GOLD_DEEP, 0.95f) : RGBA{ 0.16f, 0.07f, 0.085f, hot ? 1.0f : 0.75f });
        if (current) drawRect(Rect{ r.x, r.y + r.h - 2.0f, r.w, 2.0f }, theme::GOLD);
        const float inset = 4.0f * s;
        const std::string number = std::to_string(k + 1);
        drawListText(number, r.x + inset, r.y + 2.0f * s, theme::GOLD);
        const float nameX = r.x + inset + listTextWidth(number) + 4.0f * s;
        std::string name;
        if (current && renameText) name = *renameText + ((SDL_GetTicks() / 500) % 2 ? "|" : " ");
        else name = book.names[(size_t)k];
        if (!name.empty()) {
            const std::string fitted = fitText(name, r.x + r.w - inset - nameX, false);
            drawListText(fitted, nameX, r.y + 2.0f * s, WHITE);
            if (!renameText && fitted != name) noteTip(name, visibleRect(r));
        }
        const std::string count = std::to_string(sizes[(size_t)k]) + "/" + std::to_string(SQUAD_SIZE);
        const RGBA countTint = sizes[(size_t)k] >= SQUAD_SIZE ? RGBA{ 1.0f, 0.62f, 0.35f, 1.0f }
                             : sizes[(size_t)k] == 0 ? theme::TEXT_DIM : WHITE;
        drawListText(count, r.x + r.w - inset - listTextWidth(count), r.y + r.h - th - 3.0f * s, countTint);
    }
    if (L.manageSquadsButton.w > 0.0f) {
        const Rect& b = L.manageSquadsButton;
        const bool hot = inView && b.contains(mouseX_, mouseY_);
        drawButtonPlate(b, true, hot, 3.0f * s, hot);
        const std::string shown = fitText(lang("UILABEL_MANAGE_SQUADS"), b.w - 6.0f * s, false);
        drawListText(shown, b.x + (b.w - listTextWidth(shown)) * 0.5f, b.y + (b.h - th) * 0.5f, buttonInk(true, hot, false));
        noteTip(lang("UILABEL_MANAGE_SQUADS_TIP"), visibleRect(b));
    }
    if (L.renameButton.w > 0.0f) {
        const Rect& b = L.renameButton;
        const bool hot = inView && b.contains(mouseX_, mouseY_);
        drawButtonPlate(b, true, hot || renameText, 3.0f * s, hot);
        const std::string label = renameText ? lang("UILABEL_SQUAD_RENAME_DONE")
                                             : langf("UILABEL_SQUAD_RENAME", { std::to_string(book.current + 1) });
        const std::string shown = fitText(label, b.w - 6.0f * s, false);
        drawListText(shown, b.x + (b.w - listTextWidth(shown)) * 0.5f, b.y + (b.h - th) * 0.5f, WHITE);
    }
}

void Renderer::drawFactionSettings(World& w, const UnitPanelLayout& L, const std::string* factionNameEdit) {
    const float s = uiScale();
    const float th = listTextHeight("Ag");
    const bool inView = L.view.contains(mouseX_, mouseY_);
    const FactionRules& rules = factionRules(w, FACTION_PLAYER);
    for (size_t i = 0; i < L.settingRows.size(); ++i) {
        const Rect& r = L.settingRows[i].row;
        const Rect& eb = L.settingRows[i].edit;
        if (r.y + r.h < L.view.y || r.y > L.view.y + L.view.h) continue;
        const bool name = i == 0;
        const RuleRow row = (RuleRow)(i - 1);
        const bool hotRow = inView && r.contains(mouseX_, mouseY_);
        const bool hotEdit = inView && eb.contains(mouseX_, mouseY_);
        drawRect(r, RGBA{ 0.16f, 0.07f, 0.085f, hotRow ? 0.95f : 0.6f });
        const std::string label = name ? lang("UILABEL_FACTION_NAME") : lang(ruleRowKey(row));
        std::string value = name ? factionName(FACTION_PLAYER) : ruleValueText(rules, row);
        const bool typing = name && factionNameEdit;
        if (typing) value = *factionNameEdit + ((SDL_GetTicks() / 500) % 2 ? "|" : " ");
        // The detail's name in dim, its value in gold after it, both cut to the room left of the Edit button
        const float room = r.w - eb.w - 12.0f * s;
        const float labelW = std::min(listTextWidth(label) + 8.0f * s, room * 0.55f);
        const std::string shownLabel = fitText(label, labelW - 4.0f * s, false);
        drawListText(shownLabel, r.x + 6.0f * s, r.y + (r.h - th) * 0.5f, theme::TEXT_DIM);
        std::string shownValue = fitText(value, room - labelW, false);
        while (typing && utf8Length(shownValue) > 1 && listTextWidth(shownValue) > room - labelW) shownValue.erase(0, 1);
        drawListText(shownValue, r.x + 6.0f * s + labelW, r.y + (r.h - th) * 0.5f, theme::GOLD);
        drawRect(eb, typing ? RGBA{ 0.74f, 0.54f, 0.24f, 1.0f } : RGBA{ 0.30f, 0.14f, 0.12f, hotEdit ? 1.0f : 0.8f });
        const std::string eText = fitText(lang(typing ? "UILABEL_SQUAD_RENAME_DONE" : "UILABEL_EDIT"), eb.w - 6.0f * s, false);
        drawListText(eText, eb.x + (eb.w - listTextWidth(eText)) * 0.5f, eb.y + (eb.h - th) * 0.5f, WHITE);
        if (hotRow) {
            const Rect shown{ std::max(r.x, L.view.x), std::max(r.y, L.view.y), r.w, std::min(r.h, L.view.y + L.view.h - r.y) };
            noteTip(name ? lang("UILABEL_FACTION_NAME_TIP") : lang(ruleRowTipKey(row)), shown);
        }
    }
}

void Renderer::drawReputationList(World& w, const UnitPanelLayout& L, int repView) {
    const float s = uiScale();
    const float th = listTextHeight("Ag");
    auto swatch = [&](float x, float cy, float d, int faction) {
        const FactionColor c = factionColor(faction);
        drawRect(Rect{ x - 1.0f, cy - d * 0.5f - 1.0f, d + 2.0f, d + 2.0f }, RGBA{ 0.0f, 0.0f, 0.0f, 0.9f });
        drawRect(Rect{ x, cy - d * 0.5f, d, d }, RGBA{ c.r, c.g, c.b, 1.0f });
    };
    {
        const Rect& h = L.repHeading;
        drawRect(h, RGBA{ 0.0f, 0.0f, 0.0f, 0.25f });
        const float d = 12.0f * s;
        swatch(h.x + 6.0f * s, h.y + h.h * 0.5f, d, repView);
        const std::string name = fitText(factionName(repView), h.w - d - 16.0f * s, false);
        drawListText(name, h.x + d + 12.0f * s, h.y + (h.h - th) * 0.5f, theme::GOLD);
    }
    const std::vector<FactionDef>& list = reputationFactions();
    if (L.view.w <= 0.0f || L.view.h <= 0.0f) return;
    beginClip(L.view);
    const bool inView = L.view.contains(mouseX_, mouseY_);
    for (size_t i = 0; i < L.repRows.size(); ++i) {
        const size_t idx = (size_t)L.repFirst + i;
        if (idx >= list.size()) break;
        const Rect& r = L.repRows[i];
        const int other = list[idx].id;
        const bool self = other == repView;
        const bool hot = inView && r.contains(mouseX_, mouseY_);
        if (hot && !self) noteHover(r);
        drawRect(r, self ? theme::alpha(theme::GOLD_DEEP, 0.55f) : RGBA{ 0.16f, 0.07f, 0.085f, hot ? 0.95f : 0.6f });
        const float d = 10.0f * s;
        swatch(r.x + 6.0f * s, r.y + r.h * 0.5f, d, other);
        const int value = reputation(w, repView, other);
        const std::string valueText = self ? std::string("(...)") : std::to_string(value);
        const RGBA valueTint = self ? theme::TEXT_DIM
                             : value <= REP_HOSTILE ? RGBA{ 1.0f, 0.42f, 0.42f, 1.0f }
                             : value >= REP_ALLIED ? RGBA{ 0.5f, 0.95f, 0.5f, 1.0f } : theme::TEXT_DIM;
        const float vw = listTextWidth(valueText);
        const float nameX = r.x + d + 12.0f * s;
        const std::string name = fitText(factionName(other), r.x + r.w - 8.0f * s - vw - 8.0f * s - nameX, false);
        drawListText(name, nameX, r.y + (r.h - th) * 0.5f, WHITE);
        drawListText(valueText, r.x + r.w - 8.0f * s - vw, r.y + (r.h - th) * 0.5f, valueTint);
        if (!self) {
            if (inView) {
                noteTip(lang(value <= REP_HOSTILE ? "UILABEL_REP_HOSTILE" : value >= REP_ALLIED ? "UILABEL_REP_ALLIED" : "UILABEL_REP_NEUTRAL"),
                        Rect{ r.x + r.w - 8.0f * s - vw, r.y, vw + 8.0f * s, r.h });
            }
        }
    }
    endClip();
}

GameLogLayout Renderer::gameLogLayout(int winW, int winH, int tab, bool filterOpen, int offset, int lineCount,
                                          bool collapsed, const PanelPlace& place) {
    const float s = uiScaleFor(winH);
    const float pad = 8.0f * s, scrollW = 10.0f * s, gap = 4.0f * s;
    const float barH = PANEL_BAR_H * s, tabH = 20.0f * s;
    const float lineH = listTextHeight("Ag") + 2.0f * s;
    const Rect open = panelRect(PanelId::Info, place, winW, winH);
    const float bodyH = open.h;
    // The Game tab keeps a row at the bottom for its Filter button, the Diplomats tab for its All Diplomats button (the tab
    // row has no room for them)
    const float buttonRow = tab == 1 || tab == 3 ? tabH + 2.0f * gap : 0.0f;
    const int linesVisible = std::max(1, (int)std::floor((bodyH - barH - tabH - 2.0f * pad - buttonRow) / lineH));

    GameLogLayout L;
    L.linesVisible = linesVisible;
    L.lineCount = lineCount;
    L.lineH = lineH;
    L.offset = std::clamp(offset, 0, L.maxOffset());
    L.tab = std::clamp(tab, 0, 4);
    L.filterOpen = filterOpen && L.tab == 1 && !collapsed;

    const float w = open.w;
    L.panel = panelShownRect(open, collapsed, place.barBottom, barH);
    L.bar = panelBarRect(open, place.barBottom, barH);
    const Rect bodyR = panelBodyRect(open, place.barBottom, barH);
    L.bodyTop = bodyR.y;
    L.bodyBottom = bodyR.y + bodyR.h;
    const float x = open.x, y = bodyR.y - barH;
    const float h = bodyR.h + barH;
    L.toggle = BarToggle(L.bar, s);
    L.lock = BarLock(L.bar, s);
    L.collapsed = collapsed;
    L.textX = x + pad;
    L.textW = w - 2.0f * pad - scrollW - gap;
    // The lines are laid out from here, in the middle of what is left of the body; the Game tab's start with a * button
    const float rowsFrom = L.bodyTop + tabH;
    L.rowsTop = rowsFrom + (L.bodyBottom - buttonRow - rowsFrom - (float)linesVisible * lineH) * 0.5f;
    if (buttonRow > 0.0f) {
        const float bw = std::min(L.textW, listTextWidth(lang(tab == 1 ? "UILABEL_FILTER" : "UILABEL_ALL_DIPLOMATS")) + 24.0f * s);
        const Rect r{ std::floor(x + (w - bw) * 0.5f), L.bodyBottom - gap - tabH, bw, tabH };
        (tab == 1 ? L.filterBtn : L.diplomatsBtn) = r;
    }
    L.starW = listTextWidth("*") + 10.0f * s;

    const int end = lineCount - L.offset;
    L.shown = std::min(linesVisible, std::max(0, end));
    L.first = end - L.shown;

    const float trackX = x + w - pad * 0.5f - scrollW * 0.5f;
    const float trackY = y + barH + tabH + pad, trackH = h - barH - tabH - 2.0f * pad - buttonRow;
    L.track = Rect{ trackX, trackY, scrollW * 0.5f, trackH };
    if (L.scrollable()) {
        const float frac = L.maxOffset() > 0 ? (float)L.offset / (float)L.maxOffset() : 0.0f;
        L.thumb = scrollThumb(L.track, (float)linesVisible / (float)lineCount, 16.0f * s, 1.0f - frac);
    }

    const float tabY = y + barH;
    // The five tabs, each as wide as its label and a margin; when they do not all fit, the margins shrink first, then the
    // tabs share what room there is (the labels are cut to fit)
    const char* tabKeys[5] = { "UILABEL_MESSAGE", "UILABEL_GAME", "UILABEL_TIME", "UILABEL_DIPLOMATS_TITLE", "UILABEL_SPEED_TAB" };
    float tabWs[5], textsW = 0.0f;
    for (int i = 0; i < 5; ++i) {
        tabWs[i] = listTextWidth(lang(tabKeys[i]));
        textsW += tabWs[i];
    }
    {
        const float room = w - pad - 4.0f * 4.0f * s;
        const float margin = std::clamp((room - textsW) / 5.0f, 6.0f * s, 16.0f * s);
        float tabsW = 0.0f;
        for (float& tw : tabWs) {
            tw = std::max(32.0f * s, tw + margin);
            tabsW += tw;
        }
        if (tabsW > room && room > 0.0f) for (float& tw : tabWs) tw = std::floor(tw * room / tabsW);
    }
    Rect* tabRects[5] = { &L.tabMessage, &L.tabGame, &L.tabTime, &L.tabDiplomats, &L.tabSpeed };
    float tabX = x + pad * 0.5f;
    for (int i = 0; i < 5; ++i) {
        *tabRects[i] = Rect{ tabX, tabY + 2.0f * s, tabWs[i], tabH - 2.0f * s };
        tabX += tabWs[i] + 4.0f * s;
    }
    if (tab == 4) {
        // A row of buttons in the middle of the body, a line of text under it
        const float top = L.bodyTop + tabH, bottom = L.bodyBottom;
        const float btnH = 26.0f * s, bgap = 6.0f * s, textH = listTextHeight("Ag");
        const float blockH = btnH + bgap * 2.0f + textH;
        const float by = std::floor(top + std::max(0.0f, (bottom - top - blockH) * 0.5f));
        const float bw = std::floor((w - 2.0f * pad - (GameLogLayout::SPEED_CHOICES - 1) * bgap) / GameLogLayout::SPEED_CHOICES);
        const float rowW = GameLogLayout::SPEED_CHOICES * bw + (GameLogLayout::SPEED_CHOICES - 1) * bgap;
        const float bx = std::floor(x + (w - rowW) * 0.5f);
        for (int i = 0; i < GameLogLayout::SPEED_CHOICES; ++i) L.speedBtns[i] = Rect{ bx + i * (bw + bgap), by, bw, btnH };
        L.speedTextY = by + btnH + bgap * 2.0f;
    }

    if (L.filterOpen) {
        const float rowH = listTextHeight("Ag") + 6.0f * s;
        float longest = 0.0f;
        for (const FilterEntry& fe : kFilterEntries) {
            longest = std::max(longest, listTextWidth(lang(fe.label)) + (fe.heading ? 6.0f : 16.0f) * s);
        }
        const float stateW = std::max(listTextWidth(lang("UILABEL_ON")), listTextWidth(lang("UILABEL_OFF")));
        const float menuW = std::min((float)winW, std::max({ 160.0f * s, L.filterBtn.w, longest + 20.0f * s + stateW + 10.0f * s }));
        const float menuH = kFilterRowCount * rowH + 8.0f * s;
        // Beside the panel, from its tab row down (the menu is taller than the room under the Filter button at the panel's
        // foot, and must not cover the button): on the left, or on the right when the panel sits at the left edge
        const float menuY = std::clamp(tabY, 0.0f, std::max(0.0f, winH - menuH));
        const float menuX = x - menuW - 4.0f * s >= 0.0f ? x - menuW - 4.0f * s : std::min(x + w + 4.0f * s, std::max(0.0f, winW - menuW));
        L.filterMenu = Rect{ menuX, menuY, menuW, menuH };
        for (int i = 0; i < kFilterRowCount; ++i) {
            const Rect r{ L.filterMenu.x, L.filterMenu.y + 4.0f * s + i * rowH, menuW, rowH };
            L.filterRows.push_back(GameLogLayout::FilterRow{ r, kFilterEntries[i].kind, kFilterEntries[i].heading,
                                                               lang(kFilterEntries[i].label) });
        }
    }
    if (collapsed) {
        L.track = L.thumb = Rect{};
        L.tabMessage = L.tabGame = L.tabTime = L.tabDiplomats = L.tabSpeed = L.filterBtn = L.diplomatsBtn = Rect{};
        for (Rect& r : L.speedBtns) r = Rect{};
    }
    return L;
}

void Renderer::drawGameLog(const GameLogLayout& L, const std::vector<const LogLine*>& rows, const LogFilter& filter,
                             float mx, float my, const InfoTime& time) {
    const float s = uiScale();
    const RGBA gray = theme::TEXT_QUIET;
    const RGBA lit = theme::alpha(theme::SLOT_HOT, 0.95f);
    const RGBA dim = theme::alpha(theme::SLOT, 0.90f);

    drawRect(L.panel, theme::alpha(theme::PANEL_FILL, 0.86f));
    drawTitleBar(L.bar, ICON_GAME_LOG, lang("UILABEL_INFORMATION_PANEL"));
    drawCollapseButton(L.toggle, L.collapsed);
    if (L.collapsed) return;

    auto tab = [&](const Rect& r, const std::string& label, bool selected) {
        if (r.contains(mx, my)) noteHover(r);
        drawRect(r, selected ? lit : dim);
        drawListTextIn(Rect{ r.x + 3.0f * s, r.y, r.w - 6.0f * s, r.h }, label, selected ? WHITE : gray);
    };
    tab(L.tabMessage, lang("UILABEL_MESSAGE"), L.tab == 0);
    tab(L.tabGame, lang("UILABEL_GAME"), L.tab == 1);
    tab(L.tabTime, lang("UILABEL_TIME"), L.tab == 2);
    tab(L.tabDiplomats, lang("UILABEL_DIPLOMATS_TITLE"), L.tab == 3);
    tab(L.tabSpeed, lang("UILABEL_SPEED_TAB"), L.tab == 4);
    if (L.tab == 1) drawButton(L.filterBtn, lang("UILABEL_FILTER"), true, L.filterBtn.contains(mx, my) || L.filterOpen);
    if (L.tab == 3) drawButton(L.diplomatsBtn, lang("UILABEL_ALL_DIPLOMATS"), true, L.diplomatsBtn.contains(mx, my));

    const float tabH = 20.0f * s;
    const float bodyTop = L.bodyTop + tabH;

    if (L.tab == 4) {
        // Pause, x1, x2, x4, x8: the one the game runs at is lit
        for (int i = 0; i < GameLogLayout::SPEED_CHOICES; ++i) {
            const Rect& r = L.speedBtns[i];
            const int v = GameLogLayout::SPEEDS[i];
            const bool on = v == 0 ? time.paused : !time.paused && time.speed == v;
            const std::string label = v == 0 ? lang("UILABEL_SPEED_PAUSE") : langf("UILABEL_SPEED_TIMES", { std::to_string(v) });
            const bool hot = r.contains(mx, my);
            if (hot) {
                noteHover(r);
                noteTip(v == 0 ? lang("UILABEL_SPEED_PAUSE_TIP") : langf("UILABEL_SPEED_TIMES_TIP", { std::to_string(v) }), r);
            }
            drawRect(r, on ? lit : hot ? theme::alpha(theme::SLOT_HOT, 0.6f) : dim);
            const std::string t = fitText(label, r.w - 4.0f * s, false);
            drawListText(t, r.x + (r.w - listTextWidth(t)) * 0.5f, r.y + (r.h - listTextHeight("Ag")) * 0.5f, on ? WHITE : gray);
        }
        const std::string now = time.paused ? lang("UILABEL_SPEED_NOW_PAUSED") : langf("UILABEL_SPEED_NOW", { std::to_string(time.speed) });
        const std::string t = fitText(now, L.panel.w - 16.0f * s, false);
        drawListText(t, L.panel.x + (L.panel.w - listTextWidth(t)) * 0.5f, L.speedTextY, theme::LOG_TEXT);
        return;
    }
    if (L.tab == 2) {
        const RGBA logGray = theme::LOG_TEXT;
        const float bigH = uiTextHeight("Ag"), smallH = listTextHeight("Ag"), gap = 4.0f * s;
        const float blockH = bigH + 3.0f * (gap + smallH);
        const float bodyH = L.bodyBottom - bodyTop;
        float y = bodyTop + std::max(0.0f, (bodyH - blockH) * 0.5f);
        const float midX = L.panel.x + L.panel.w * 0.5f, maxW = L.panel.w - 16.0f * s;
        drawClockText(time.clock, midX - clockTextWidth(time.clock) * 0.5f, y, WHITE);
        y += bigH + gap;
        for (const std::string* line : { &time.date, &time.ymd, &time.days }) {
            const std::string t = fitText(*line, maxW, false);
            drawListText(t, midX - listTextWidth(t) * 0.5f, y, line == &time.date ? WHITE : logGray);
            y += smallH + gap;
        }
        return;
    }
    const float top = L.rowsTop;
    const int count = (int)rows.size();
    // The Game tab's lines each start with a * that goes to where the message happened: gold when it has a place
    const bool stars = L.tab == 1 || L.tab == 3;   // the Diplomats tab's go to play the dialogue again
    const float startX = L.textX + (stars ? L.starW : 0.0f), startW = L.textW - (stars ? L.starW : 0.0f);
    for (int k = 0; k < L.shown && L.first + k < count; ++k) {
        const LogLine& ln = *rows[(size_t)(L.first + k)];
        const int row = L.linesVisible - L.shown + k;
        const float y = top + row * L.lineH;
        if (stars) {
            const Rect star{ L.textX, y, L.starW, L.lineH };
            const bool live = L.tab == 3 ? ln.replay >= 0 : ln.located;
            if (live && star.contains(mx, my)) {
                noteHover(star);
                noteTip(lang(L.tab == 3 ? "UILABEL_DIPLOMAT_REPLAY_TIP" : "UILABEL_LOG_GO_TO"), star);
                drawRect(star, RGBA{ 1.0f, 1.0f, 1.0f, 0.12f });
            }
            drawListText("*", star.x + (star.w - listTextWidth("*")) * 0.5f, y, live ? theme::GOLD : theme::alpha(gray, 0.45f));
        }
        const std::string text = ln.repeats > 1 ? langf("UILABEL_LOG_REPEATS", { ln.text, std::to_string(ln.repeats) }) : ln.text;
        drawListText(fitText(text, startW, false), startX, y, logTint(ln.tint));
    }
    if (L.scrollable()) drawScrollBar(L.track, L.thumb);
}

void Renderer::drawGameLogFilter(const GameLogLayout& L, const LogFilter& filter, float mx, float my) {
    if (!L.filterOpen || L.collapsed) return;
    const float s = uiScale();
    drawRect(L.filterMenu, theme::alpha(theme::MENU_FILL, 0.99f));
    const float th = listTextHeight("Ag");
    for (const GameLogLayout::FilterRow& fr : L.filterRows) {
        if (fr.heading) {
            drawListText(fr.label, fr.r.x + 6.0f * s, fr.r.y + (fr.r.h - th) * 0.5f, theme::GOLD);
            continue;
        }
        if (fr.r.contains(mx, my)) {
            noteHover(fr.r);
            drawRect(fr.r, RGBA{ 1.0f, 1.0f, 1.0f, 0.10f });
        }
        const bool on = filter.on[(int)fr.kind];
        drawListText(fr.label, fr.r.x + 16.0f * s, fr.r.y + (fr.r.h - th) * 0.5f, WHITE);
        const std::string state = on ? lang("UILABEL_ON") : lang("UILABEL_OFF");
        drawListText(state, fr.r.x + fr.r.w - 10.0f * s - listTextWidth(state), fr.r.y + (fr.r.h - th) * 0.5f,
                     on ? theme::OK_TEXT : theme::TEXT_QUIET);
    }
}
