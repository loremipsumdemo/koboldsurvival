#include "language.h"
#include "alarm.h"
#include "felling.h"
#include "renderer_internal.h"
#include "prop_info.h"
#include "airship.h"
#include "building.h"
#include "prop_index.h"

using namespace render_detail;

namespace {
const RGBA LABEL_FILL{ 0.36f, 0.12f, 0.08f, 0.5f };

const RGBA LABEL_EDGE{ 0.62f, 0.30f, 0.20f, 0.5f };

const RGBA LABEL_TEXT{ 1.0f, 0.93f, 0.86f, 1.0f };

const RGBA LABEL_HOT_FILL{ 0.12f, 0.04f, 0.02f, 0.85f };

const RGBA LABEL_HOT_TEXT{ 1.0f, 0.80f, 0.25f, 1.0f };

// Names and status emotes of units that are not yours are drawn only this far (tiles on the ground) from where the camera looks.
// Farther off they are small crowded clutter, and each one costs a text lookup and two draws.
constexpr float LABEL_RANGE = 70.0f;

bool labelled(const Camera& cam, World& w, ObjectId u, const Transform* tr) {
    if (w.has<Commandable>(u)) return true;
    const float dx = tr->x - cam.focusX, dz = tr->z - cam.focusZ;
    return dx * dx + dz * dz <= LABEL_RANGE * LABEL_RANGE;
}
}

void Renderer::drawPropProgress(World& w, const Camera& cam, int winW, int winH) {
    const float s = uiScale();
    const Mat4 vp = cam.viewProj((float)winW / (float)winH);
    const float outer = 11.0f * s, inner = 4.3f * s;
    const RGBA back{ 0.31f, 0.24f, 0.17f, 1.0f };
    constexpr float HOP_SECONDS = 0.22f, HOP_HEIGHT = 9.0f;
    const float now = (float)SDL_GetTicks() / 1000.0f;

    std::map<ObjectId, PropHop> seen;
    for (ObjectId e : w.view<PropWork, Prop, Transform>()) {
        const PropWork* pw = w.get<PropWork>(e);
        PropHop hop;
        if (auto it = propHops_.find(e); it != propHops_.end() && it->second.made <= pw->made) hop = it->second;
        else hop.made = pw->made;
        if (pw->made != hop.made) {
            hop.made = pw->made;
            hop.start = now;
        }
        seen[e] = hop;
        const float t = hop.start >= 0.0f ? (now - hop.start) / HOP_SECONDS : 1.0f;
        const bool hopping = t >= 0.0f && t < 1.0f;
        if (pw->workers <= 0 && !hopping) continue;

        const Transform* tr = w.get<Transform>(e);
        if (!withinOverlay(cam, tr->x, tr->y, tr->z)) continue;
        const PropKind kind = w.get<Prop>(e)->kind;
        const float top = propTop(kind);
        float sx = 0.0f, sy = 0.0f;
        if (!worldToScreen(vp, tr->x, propBaseY(w, e) + top + 0.25f, tr->z, winW, winH, sx, sy)) continue;
        const float cy = sy - outer - (hopping ? std::sin(t * PI) * HOP_HEIGHT * s : 0.0f);
        const float frac = hopping ? 1.0f : (float)std::clamp(pw->progress, 0.0, 1.0);
        drawRing(sx, cy, outer, inner, 0.0f, 1.0f, back);
        drawRing(sx, cy, outer, inner, 0.0f, frac, theme::AMBER);
    }
    propHops_.swap(seen);

    for (ObjectId e : w.view<Blueprint, Prop, Transform>()) {
        if (cutAway(w, e)) continue;
        const Blueprint* bp = w.get<Blueprint>(e);
        const int need = materialsNeeded(w, e);
        if (bp->supplied <= 0 && bp->progress <= 0.0) continue;
        const Transform* tr = w.get<Transform>(e);
        if (!withinOverlay(cam, tr->x, tr->y, tr->z)) continue;
        float sx = 0.0f, sy = 0.0f;
        const float top = propInfo(w.get<Prop>(e)->kind).foundation ? 0.6f : FLOOR_HEIGHT + 0.4f;
        if (!worldToScreen(vp, tr->x, tr->y + top, tr->z, winW, winH, sx, sy)) continue;
        const bool supplied = need <= 0 || bp->supplied >= need;
        const float frac = supplied ? (float)std::clamp(bp->progress, 0.0, 1.0) : (float)bp->supplied / (float)std::max(1, need);
        drawRing(sx, sy - outer, outer, inner, 0.0f, 1.0f, back);
        drawRing(sx, sy - outer, outer, inner, 0.0f, frac, supplied ? RGBA{ 0.35f, 0.9f, 0.45f, 1.0f } : theme::AMBER);
    }

    // Units climbing a ladder, up or down: how far along they are (stairs are just walked)
    for (ObjectId u : w.view<Climbing, Transform>()) {
        const Climbing* c = w.get<Climbing>(u);
        const Transform* tr = w.get<Transform>(u);
        if (c->drop) continue;   // a fall is over in a moment
        if (const Prop* lp = w.get<Prop>(c->ladder); lp && propInfo(lp->kind).stairs) continue;
        if (!withinOverlay(cam, tr->x, tr->y, tr->z) || cutAway(w, u) || c->whole <= 0.0f) continue;
        float sx = 0.0f, sy = 0.0f;
        if (!worldToScreen(vp, tr->x, tr->y + unitTop(w, u) + 0.3f, tr->z, winW, winH, sx, sy)) continue;
        const float frac = std::clamp(1.0f - c->left / c->whole, 0.0f, 1.0f);
        drawRing(sx, sy - outer, outer, inner, 0.0f, 1.0f, back);
        drawRing(sx, sy - outer, outer, inner, 0.0f, frac, theme::AMBER);
    }

    // Units getting on or off an Airship: how far along they are
    for (ObjectId u : w.view<Boarding, Transform>()) {
        const Boarding* b = w.get<Boarding>(u);
        const Transform* tr = w.get<Transform>(u);
        if (!withinOverlay(cam, tr->x, tr->y, tr->z)) continue;
        float sx = 0.0f, sy = 0.0f;
        if (!worldToScreen(vp, tr->x, tr->y + unitTop(w, u) + 0.3f, tr->z, winW, winH, sx, sy)) continue;
        const float whole = b->leaving ? AIRSHIP_LEAVE_SECONDS : AIRSHIP_BOARD_SECONDS;
        const float frac = std::clamp(1.0f - b->left / whole, 0.0f, 1.0f);
        drawRing(sx, sy - outer, outer, inner, 0.0f, 1.0f, back);
        drawRing(sx, sy - outer, outer, inner, 0.0f, frac, theme::AMBER);
    }
}

void Renderer::drawGroundItemName(World& w, const Camera& cam, int winW, int winH, ObjectId item) {
    const GroundItem* gi = w.get<GroundItem>(item);
    const Transform* tr = w.get<Transform>(item);
    if (!gi || !tr) return;
    const float s = uiScaleFor(winH);
    const Mat4 vp = cam.viewProj((float)winW / (float)winH);
    ItemOnScreen os;
    if (!itemOnScreen(vp, winW, winH, *tr, 1.0f, os)) return;
    const std::string name = gi->count > 1 ? std::to_string(gi->count) + "x " + itemNameOf(gi->item) : itemNameOf(gi->item);
    const float padX = 7.0f * s, padY = 3.0f * s, lineH = listTextHeight("Ag");
    const float boxW = listTextWidth(name) + 2.0f * padX, boxH = lineH + 2.0f * padY;
    const Rect box{ std::floor(os.cx - boxW * 0.5f), std::floor(os.top - 4.0f * s - boxH), boxW, boxH };
    drawRect(Rect{ box.x - 1.0f, box.y - 1.0f, box.w + 2.0f, box.h + 2.0f }, LABEL_EDGE);
    drawRect(box, LABEL_HOT_FILL);
    drawListText(name, box.x + padX, box.y + padY, LABEL_HOT_TEXT);
}

void Renderer::drawEmotes(World& w, const Camera& cam, int winW, int winH, bool playerNames, bool otherNames) {
    const float s = uiScaleFor(winH);
    const Mat4 vp = cam.viewProj((float)winW / (float)winH);
    const float size = 28.0f * s;
    const unsigned long long ticks = (unsigned long long)SDL_GetTicks();
    const unsigned long long turn = ticks / EMOTE_CYCLE_MS;
    const unsigned long long sinceHop = ticks % EMOTE_HOP_EVERY_MS;
    const float hop = sinceHop < EMOTE_HOP_MS
        ? std::sin(PI * (float)sinceHop / (float)EMOTE_HOP_MS) * EMOTE_HOP_HEIGHT * s : 0.0f;
    const float nameRow = listTextHeight("Ag") + 2.0f * s;
    for (ObjectId u : w.view<Entity, Transform>()) {
        const Transform* tr = w.get<Transform>(u);
        if (!labelled(cam, w, u, tr) || !withinOverlay(cam, tr->x, tr->y, tr->z) || cutAway(w, u)) continue;
        float sx = 0.0f, sy = 0.0f;
        if (!worldToScreen(vp, tr->x, tr->y + unitTop(w, u) + 0.1f, tr->z, winW, winH, sx, sy)) continue;
        float bottom = sy - 2.0f * s;
        const bool named = w.has<Name>(u) && (w.has<Commandable>(u) ? playerNames : otherNames);
        if (named) bottom -= nameRow;
        if (sx < -size || sx > winW + size || bottom < 0.0f || bottom - size > winH) continue;
        const std::vector<EmoteId> emotes = emotesOf(w, u);
        if (emotes.empty()) continue;
        const TextTex* pic = emoteTexture(emotes[(size_t)(turn % emotes.size())]);
        if (!pic) continue;
        drawEmote(*pic, Rect{ sx - size * 0.5f, bottom - size - hop, size, size });
    }
}

void Renderer::drawPropEmotes(World& w, const Camera& cam, int winW, int winH) {
    const float s = uiScaleFor(winH);
    const Mat4 vp = cam.viewProj((float)winW / (float)winH);
    const float size = 28.0f * s;
    const unsigned long long sinceHop = (unsigned long long)SDL_GetTicks() % EMOTE_HOP_EVERY_MS;
    const float hop = sinceHop < EMOTE_HOP_MS
        ? std::sin(PI * (float)sinceHop / (float)EMOTE_HOP_MS) * EMOTE_HOP_HEIGHT * s : 0.0f;
    // An X over each tree or stump a faction marked to clear away (felling.h)
    if (const TextTex* x = emoteTexture(EmoteId::Fell)) {
        for (ObjectId e : w.view<FellMark, Transform>()) {
            const Prop* p = w.get<Prop>(e);
            const Transform* tr = w.get<Transform>(e);
            if (!p || !withinOverlay(cam, tr->x, tr->y, tr->z)) continue;
            float sx = 0.0f, sy = 0.0f;
            if (!worldToScreen(vp, tr->x, propBaseY(w, e) + propTop(p->kind) + 0.1f, tr->z, winW, winH, sx, sy)) continue;
            if (sx < -size || sx > winW + size || sy < 0.0f || sy - size > winH) continue;
            drawEmote(*x, Rect{ sx - size * 0.5f, sy - 2.0f * s - size, size, size });
        }
    }
    std::vector<ObjectId> claimers = propsWhere(w, [](PropKind k) { return propInfo(k).claimsLand; });
    for (ObjectId e : claimers) {
        const PropKind kind = w.get<Prop>(e)->kind;
        const Transform* tr = w.get<Transform>(e);
        if (!withinOverlay(cam, tr->x, tr->y, tr->z)) continue;
        EmoteId emote = EmoteId::None;
        if (!altarHasUpkeep(w, e)) emote = EmoteId::NoUpkeep;
        if (propDecaying(w, e)) emote = EmoteId::Decaying;
        // Its village on alarm (alarm.h): a big bell, over anything else
        const Owner* owner = w.get<Owner>(e);
        const bool alarm = owner && villageAlarm(w, owner->faction);
        if (alarm) emote = EmoteId::Alarm;
        if (emote == EmoteId::None) continue;
        const float shown = alarm ? size * ALARM_EMOTE_SCALE : size;
        float sx = 0.0f, sy = 0.0f;
        if (!worldToScreen(vp, tr->x, propBaseY(w, e) + propTop(kind) + 0.1f, tr->z, winW, winH, sx, sy)) continue;
        const float bottom = sy - 2.0f * s;
        if (sx < -shown || sx > winW + shown || bottom < 0.0f || bottom - shown > winH) continue;
        if (const TextTex* pic = emoteTexture(emote)) {
            drawEmote(*pic, Rect{ sx - shown * 0.5f, bottom - shown - hop * (alarm ? ALARM_EMOTE_SCALE : 1.0f), shown, shown });
        }
    }
}

void Renderer::drawHoverCue(World& w, const Camera& cam, int winW, int winH, ObjectId u, EmoteId emote, bool namesShown) {
    const Transform* tr = w.get<Transform>(u);
    if (!tr || !withinOverlay(cam, tr->x, tr->y, tr->z)) return;
    const float s = uiScaleFor(winH);
    const float size = 28.0f * s;
    const Mat4 vp = cam.viewProj((float)winW / (float)winH);
    float sx = 0.0f, sy = 0.0f;
    if (!worldToScreen(vp, tr->x, tr->y + unitTop(w, u) + 0.1f, tr->z, winW, winH, sx, sy)) return;
    float bottom = sy - 2.0f * s;
    if (namesShown && w.has<Name>(u)) bottom -= listTextHeight("Ag") + 2.0f * s;
    if (!emotesOf(w, u).empty()) bottom -= size + 4.0f * s;
    const TextTex* pic = emoteTexture(emote);
    if (pic) drawEmote(*pic, Rect{ sx - size * 0.5f, bottom - size, size, size });
}

void Renderer::drawGroundLabels(World& w, const Terrain& t, const Camera& cam, int winW, int winH, float mx, float my) {
    const float s = uiScaleFor(winH);
    const std::vector<GroundStack> stacks = groundStacks(w, t, cam, winW, winH);
    size_t hotStack = 0, hotRow = 0;
    const bool hasHot = topLabelRow(stacks, mx, my, hotStack, hotRow);
    for (size_t k = 0; k < stacks.size(); ++k) {
        const GroundStack& st = stacks[k];
        drawRect(Rect{ st.box.x - 1.0f, st.box.y - 1.0f, st.box.w + 2.0f, st.box.h + 2.0f }, LABEL_EDGE);
        drawRect(st.box, LABEL_FILL);
        for (size_t i = 0; i < st.names.size(); ++i) {
            const bool hot = hasHot && k == hotStack && i == hotRow;
            if (hot) drawRect(st.rows[i], LABEL_HOT_FILL);
            drawListText(st.names[i], st.box.x + 7.0f * s, st.rows[i].y, hot ? LABEL_HOT_TEXT : LABEL_TEXT);
        }
    }
}

void Renderer::drawUnitNames(World& w, const Camera& cam, int winW, int winH, bool players, bool others) {
    const float s = uiScaleFor(winH);
    const Mat4 vp = cam.viewProj((float)winW / (float)winH);
    const RGBA hostile{ 1.0f, 0.55f, 0.50f, 1.0f };
    const RGBA neutral{ 0.6f, 0.6f, 0.6f, 1.0f };
    const RGBA shadow{ 0.0f, 0.0f, 0.0f, 0.85f };
    for (ObjectId u : w.view<Entity, Transform, Name>()) {
        const Transform* tr = w.get<Transform>(u);
        const Name* nm = w.get<Name>(u);
        if (!(w.has<Commandable>(u) ? players : others)) continue;
        if (!labelled(cam, w, u, tr) || !withinOverlay(cam, tr->x, tr->y, tr->z)) continue;
        float sx = 0.0f, sy = 0.0f;
        if (!worldToScreen(vp, tr->x, tr->y + unitTop(w, u) + 0.1f, tr->z, winW, winH, sx, sy)) continue;

        // The line looked up once, and drawn twice
        const TextLine& line = listLine("[" + nm->text + "]");
        if (!line.tex.tex) continue;
        const float tw = line.w, th = line.h;
        if (sx < -tw || sx > winW + tw || sy < -th || sy > winH + th) continue;
        const float x = sx - tw * 0.5f, y = sy - th;
        drawTexture(line.tex.tex, x + 1.5f * s, y + 1.5f * s, tw, th, shadow);
        drawTexture(line.tex.tex, x, y, tw, th, w.has<Hostile>(u) ? hostile : w.has<Neutral>(u) ? neutral : WHITE);
    }
}

void Renderer::drawFloatingNumbers(const std::vector<FloatingNumber>& floats, const Camera& cam, int winW, int winH) {
    const float s = uiScaleFor(winH);
    const Mat4 vp = cam.viewProj((float)winW / (float)winH);
    for (const FloatingNumber& f : floats) {
        if (!withinOverlay(cam, f.x, f.y, f.z)) continue;
        float sx = 0.0f, sy = 0.0f;
        if (!worldToScreen(vp, f.x, f.y + GLYPH_H, f.z, winW, winH, sx, sy)) continue;

        const float t = std::clamp(f.age / FLOAT_LIFE, 0.0f, 1.0f);
        const float rise = (200.0f * t - 260.0f * t * t) * s;
        const float drift = 40.0f * t * s;
        const float alpha = t < 0.6f ? 1.0f : (1.0f - t) / 0.4f;

        const std::string text = "-" + std::to_string(f.amount);
        const float x = sx + drift - uiTextWidth(text) * 0.5f;
        const float y = sy - 4.0f * s - uiTextHeight(text) - rise;
        RGBA c = logTint(f.tint);
        c.a *= alpha;
        drawUiText(text, x + 1.5f * s, y + 1.5f * s, RGBA{ 0.0f, 0.0f, 0.0f, 0.85f * alpha });
        drawUiText(text, x, y, c);
    }
}

// A puff of smoke: grey clouds swelling out from the spot and fading
void Renderer::drawPuffs(const std::vector<Puff>& puffs, const Camera& cam, int winW, int winH) {
    const float s = uiScaleFor(winH);
    const Mat4 vp = cam.viewProj((float)winW / (float)winH);
    for (const Puff& p : puffs) {
        if (!withinOverlay(cam, p.x, p.y, p.z)) continue;
        const float big = std::max(0.25f, p.scale);   // a Mega or Omega Bomb's blast and smoke are bigger
        const float life = puffLife(p);
        if (p.kind == PuffKind::Hit) {
            // A little dark smoke rising off what was struck
            const float t = std::clamp(p.age / life, 0.0f, 1.0f);
            const float alpha = (t < 0.15f ? t / 0.15f : (1.0f - t) / 0.85f) * 0.75f;
            for (int k = 0; k < 4; ++k) {
                const float a = (float)k * 1.5707963f + 0.6f;
                float sx = 0.0f, sy = 0.0f;
                if (!worldToScreen(vp, p.x + std::cos(a) * 0.35f * t * big, p.y + 1.0f + 1.1f * t * big + 0.15f * (float)k, p.z + std::sin(a) * 0.35f * t * big, winW, winH, sx, sy)) continue;
                const float r = (8.0f + 12.0f * t + 2.0f * (float)k) * s * big;
                const float g = 0.22f + 0.05f * (float)k;
                drawRoundedRect(Rect{ sx - r, sy - r, 2.0f * r, 2.0f * r }, r, RGBA{ g, g, g, alpha });
            }
            continue;
        }
        if (p.kind == PuffKind::Blast) {
            // A Bomb going off: a flash of fire swelling out, sparks thrown up and falling, then dark smoke rising. A bigger one's fire
            // burns a little longer and every part reaches further, with more clouds, flames and sparks.
            const float fireTime = 0.45f * std::sqrt(big);
            const float fire = std::clamp(1.0f - p.age / fireTime, 0.0f, 1.0f);
            const float smokeT = std::clamp((p.age - 0.15f) / (life - 0.15f), 0.0f, 1.0f);
            const int clouds = (int)std::lround(14.0f * big), flames = (int)std::lround(10.0f * big), sparks = (int)std::lround(16.0f * big);
            for (int k = 0; k < clouds; ++k) {
                const float a = (float)k * 6.2831853f / (float)clouds;
                const float spread = (0.4f + 1.6f * std::sqrt(smokeT) + 0.3f * (float)(k % 3)) * big;
                float sx = 0.0f, sy = 0.0f;
                if (!worldToScreen(vp, p.x + std::cos(a) * spread, p.y + 0.6f + (2.6f * smokeT + 0.3f * (float)(k % 4)) * big, p.z + std::sin(a) * spread, winW, winH, sx, sy)) continue;
                const float r = (16.0f + 34.0f * smokeT + 5.0f * (float)(k % 3)) * s * big;
                const float g = 0.16f + 0.05f * (float)(k % 3);
                const float alpha = (smokeT < 0.1f ? smokeT / 0.1f : (1.0f - smokeT) / 0.9f) * 0.85f;
                drawRoundedRect(Rect{ sx - r, sy - r, 2.0f * r, 2.0f * r }, r, RGBA{ g, g, g, alpha });
            }
            if (fire > 0.0f) {
                for (int k = 0; k < flames; ++k) {
                    const float a = (float)k * 6.2831853f / (float)flames + 0.3f;
                    const float out = (0.2f + 1.3f * (1.0f - fire)) * big;
                    float sx = 0.0f, sy = 0.0f;
                    if (!worldToScreen(vp, p.x + std::cos(a) * out, p.y + 0.5f + (0.9f * (1.0f - fire) + 0.25f * (float)(k % 3)) * big, p.z + std::sin(a) * out, winW, winH, sx, sy)) continue;
                    const float r = (20.0f + 30.0f * (1.0f - fire)) * s * big * (k % 2 ? 0.8f : 1.0f);
                    drawRoundedRect(Rect{ sx - r, sy - r, 2.0f * r, 2.0f * r }, r, k % 3 == 0 ? RGBA{ 1.0f, 0.92f, 0.55f, fire } : RGBA{ 1.0f, 0.5f, 0.12f, fire * 0.9f });
                }
            }
            for (int k = 0; k < sparks; ++k) {
                // Sparks: out and up, then down under their weight
                const float a = (float)k * 6.2831853f / (float)sparks + 0.2f;
                const float st = std::min(p.age, 1.2f);
                const float v = (3.0f + 1.5f * (float)(k % 4)) * big;
                const float up = (4.0f + 2.0f * (float)(k % 3)) * std::sqrt(big);
                float sx = 0.0f, sy = 0.0f;
                const float y = p.y + 0.5f + up * st - 6.0f * st * st;
                if (y < p.y - 0.2f || p.age > 1.2f) continue;
                if (!worldToScreen(vp, p.x + std::cos(a) * v * st, y, p.z + std::sin(a) * v * st, winW, winH, sx, sy)) continue;
                const float r = 3.0f * s * std::sqrt(big);
                drawRoundedRect(Rect{ sx - r, sy - r, 2.0f * r, 2.0f * r }, r, RGBA{ 1.0f, 0.8f, 0.3f, 1.0f - st / 1.2f });
            }
            continue;
        }
        const float t = std::clamp(p.age / PUFF_LIFE, 0.0f, 1.0f);
        const float alpha = (t < 0.25f ? t / 0.25f : (1.0f - t) / 0.75f) * 0.8f;
        for (int k = 0; k < 9; ++k) {
            const float a = (float)k * 0.6981317f + t * 0.8f;
            const float spread = (k == 0 ? 0.0f : 0.45f + 0.9f * t);
            float sx = 0.0f, sy = 0.0f;
            if (!worldToScreen(vp, p.x + std::cos(a) * spread, p.y + 0.8f + 1.2f * t + (k % 3) * 0.25f, p.z + std::sin(a) * spread, winW, winH, sx, sy)) continue;
            const float r = (18.0f + 26.0f * t + (k % 3) * 6.0f) * s;
            const float g = 0.78f + 0.06f * (float)(k % 3);
            drawRoundedRect(Rect{ sx - r, sy - r, 2.0f * r, 2.0f * r }, r, RGBA{ g, g, g, alpha });
        }
    }
}

void Renderer::drawTradeLabels(const std::vector<TradeLabel>& labels, World& w, const Camera& cam, int winW, int winH) {
    const float s = uiScaleFor(winH);
    const Mat4 vp = cam.viewProj((float)winW / (float)winH);
    std::map<ObjectId, int> stacked;
    for (auto it = labels.rbegin(); it != labels.rend(); ++it) {   // the newest first: it sits lowest, the older rise over it
        const TradeLabel& l = *it;
        const Transform* tr = w.get<Transform>(l.unit);
        if (!tr || !withinOverlay(cam, tr->x, tr->y, tr->z)) continue;
        float sx = 0.0f, sy = 0.0f;
        // Over a prop (a store, a blueprint), above its model rather than at a unit's head height
        float lift = GLYPH_H * 2.2f;
        if (const Prop* p = w.get<Prop>(l.unit)) lift = std::max(lift, propInfo(p->kind).size * 1.1f);
        if (!worldToScreen(vp, tr->x, tr->y + lift, tr->z, winW, winH, sx, sy)) continue;
        // At most TRADE_LABEL_ROWS on one unit or prop (the oldest give way), and kept inside the window
        const int row = stacked[l.unit]++;
        if (row >= TRADE_LABEL_ROWS) continue;
        const float t = std::clamp(l.age / TRADE_LABEL_LIFE, 0.0f, 1.0f);
        const float alpha = t < 0.7f ? 1.0f : (1.0f - t) / 0.3f;
        const float lineH = uiTextHeight("Ag") + 2.0f * s;
        const std::string text = l.repeat > 1 ? langf("MISC_LABEL_REPEAT", { l.text, std::to_string(l.repeat) }) : l.text;
        const float tw = uiTextWidth(text), edge = 4.0f * s;
        const float x = std::clamp(sx - tw * 0.5f, edge, std::max(edge, (float)winW - tw - edge));
        const float y = sy - uiTextHeight(text) - row * lineH;
        drawUiText(text, x + 1.5f * s, y + 1.5f * s, RGBA{ 0.0f, 0.0f, 0.0f, 0.85f * alpha });
        drawUiText(text, x, y, l.red ? RGBA{ 1.0f, 0.35f, 0.32f, alpha } : RGBA{ 1.0f, 0.90f, 0.45f, alpha });
    }
}
