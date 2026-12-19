#include "factions.h"
#include "useitem.h"
#include "renderer_internal.h"

using namespace render_detail;

namespace {
RGBA tierTint(int tier) {
    if (tier <= 0) return WHITE;
    const float t = std::clamp((tier - 1) / 5.0f, 0.0f, 1.0f);
    const RGBA gray{ 0.70f, 0.62f, 0.56f, 1.0f }, gold{ 1.0f, 0.84f, 0.32f, 1.0f };
    return RGBA{ gray.r + (gold.r - gray.r) * t, gray.g + (gold.g - gray.g) * t,
                 gray.b + (gold.b - gray.b) * t, 1.0f };
}

const RGBA TIP_TEXT{ 0.87f, 0.80f, 0.72f, 1.0f };

const RGBA TIP_HEADING = theme::GOLD;

const RGBA TIP_WARNING{ 1.0f, 0.72f, 0.35f, 1.0f };

struct GearSum {
    int attack = 0, defense = 0;
    float weight = 0.0f;
};

GearSum sumGear(const std::vector<int>& items) {
    GearSum s;
    for (int id : items) {
        const ItemDef* d = findItem(id);
        if (!d) continue;
        s.attack += d->attackValue;
        s.defense += d->defenseValue;
        s.weight += d->weight;
    }
    return s;
}

using TipWrap = std::function<std::vector<std::string>(const std::string&)>;

std::string tipWords(std::string s) {
    for (char& c : s) if (c == '_') c = ' ';
    if (!s.empty()) s[0] = (char)std::toupper((unsigned char)s[0]);
    return s;
}

std::string itemWord(const std::string& prefix, const std::string& id, const std::string& fallback) {
    std::string key = prefix + id;
    for (char& c : key) c = (char)std::toupper((unsigned char)c);
    const std::string text = lang(key);
    return text == key ? fallback : text;
}

std::vector<TipRow> itemRows(const ItemDef& d, int count, const GearSum* base, const TipWrap& wrap) {
    std::vector<TipRow> rows;
    std::string title = itemDisplayName(d);
    if (count > 1) title += " x" + std::to_string(count);
    rows.push_back(TipRow{ title, tierTint(d.tier) });
    const std::string desc = itemDisplayDescription(d);
    if (!desc.empty()) {
        for (const std::string& line : wrap(desc)) rows.push_back(TipRow{ line, TIP_TEXT });
    }
    rows.push_back(TipRow{ langf("UILABEL_TIP_TYPE", { itemWord("UILABEL_TYPE_", d.typeId, tipWords(d.typeId)) }), TIP_TEXT });
    if (!d.material.empty()) rows.push_back(TipRow{ langf("UILABEL_TIP_MATERIAL", { itemWord("MISC_MATERIAL_", d.material, d.material) }), TIP_TEXT });
    if (!d.equipSlot.empty()) rows.push_back(TipRow{ langf("UILABEL_TIP_SLOT", { itemWord("UILABEL_SLOT_", d.equipSlot, tipWords(d.equipSlot)) }), TIP_TEXT });
    rows.push_back(TipRow{ langf("UILABEL_TIP_REQUIRED_LEVEL", { std::to_string(d.requiredLevel) }), TIP_TEXT });

    auto intChange = [&](TipRow& row, int now, int before, bool higherIsBetter) {
        if (!base || now == before) return;
        const int diff = now - before;
        row.change = "(" + std::string(diff > 0 ? "+" : "") + std::to_string(diff) + ")";
        row.changeTint = ((diff > 0) == higherIsBetter) ? theme::GOOD : theme::BAD;
    };

    if (d.attackValue > 0 || (base && base->attack > 0)) {
        TipRow row{ langf("UILABEL_TIP_ATTACK", { std::to_string(d.attackValue) }), TIP_TEXT };
        intChange(row, d.attackValue, base ? base->attack : 0, true);
        rows.push_back(row);
    }
    if (d.defenseValue > 0 || (base && base->defense > 0)) {
        TipRow row{ langf("UILABEL_TIP_DEFENSE", { std::to_string(d.defenseValue) }), TIP_TEXT };
        intChange(row, d.defenseValue, base ? base->defense : 0, true);
        rows.push_back(row);
    }

    char weight[32];
    std::snprintf(weight, sizeof(weight), "%.1f", d.weight);
    TipRow weightRow{ langf("UILABEL_TIP_WEIGHT", { weight }) + (count > 1 ? lang("UILABEL_TIP_EACH") : std::string()), TIP_TEXT };
    if (base && std::fabs(d.weight - base->weight) >= 0.05f) {
        std::snprintf(weight, sizeof(weight), "(%+.1f)", d.weight - base->weight);
        weightRow.change = weight;
        weightRow.changeTint = d.weight < base->weight ? theme::GOOD : theme::BAD;
    }
    rows.push_back(weightRow);

    if (d.maxStackSize > 1) rows.push_back(TipRow{ langf("UILABEL_TIP_STACKS", { std::to_string(d.maxStackSize) }), TIP_TEXT });
    if (d.buyValue > 0) rows.push_back(TipRow{ langf("UILABEL_TIP_BUY", { std::to_string(d.buyValue) }), TIP_TEXT });
    if (d.sellValue > 0) rows.push_back(TipRow{ langf("UILABEL_TIP_SELL", { std::to_string(d.sellValue) }), TIP_TEXT });
    if (!d.onUse.empty()) {
        // The use script read back as words of the player's language ("Hunger +30, Health +15"), not the script itself
        std::vector<UseEffect> effects;
        std::string err, said;
        if (parseUseScript(d.onUse, effects, err)) {
            for (const UseEffect& fx : effects) {
                const char* stat = fx.stat == UseEffect::Stat::Health ? "UILABEL_HEALTH" : fx.stat == UseEffect::Stat::Hunger ? "UILABEL_HUNGER" : "UILABEL_ATTACK";
                std::string one = langf("MISC_EFFECT_LABEL", { lang(stat), (fx.amount > 0 ? "+" : "") + std::to_string(fx.amount) });
                if (fx.seconds > 0.0f) one = langf("UILABEL_TIP_USE_FOR", { one, std::to_string((int)std::lround(fx.seconds)) });
                said += (said.empty() ? std::string() : lang("UILABEL_TIP_USE_JOIN")) + one;
            }
        }
        if (!said.empty()) rows.push_back(TipRow{ langf("UILABEL_TIP_USE", { said }), TIP_TEXT });
    }
    return rows;
}

std::vector<TipRow> gearCardRows(int slot, bool replaced, int held, const TipWrap& wrap) {
    std::vector<TipRow> rows;
    rows.push_back(TipRow{ gearSlotName(slot), TIP_HEADING });
    if (replaced) rows.push_back(TipRow{ lang("UILABEL_WILL_BE_REPLACED"), TIP_WARNING });
    const ItemDef* d = findItem(held);
    if (!d) {
        rows.push_back(TipRow{ lang("UILABEL_EMPTY"), TIP_TEXT });
        return rows;
    }
    for (const TipRow& row : itemRows(*d, 1, nullptr, wrap)) rows.push_back(row);
    return rows;
}
}

void Renderer::drawTip() {
    if (tip_.empty()) return;
    const float s = uiScale();
    const float pad = 6.0f * s;
    const float maxW = std::min(360.0f * s, uiW_ * 0.5f);
    const std::vector<std::string> lines = wrapListText(tip_, maxW - 2.0f * pad);
    float w = 0.0f;
    for (const std::string& ln : lines) w = std::max(w, listTextWidth(ln));
    w += 2.0f * pad;
    const float lh = listTextHeight("Ag");
    const float h = (float)lines.size() * lh + 2.0f * pad;
    float x = mouseX_ + 14.0f * s, y = mouseY_ + 18.0f * s;
    if (x + w > uiW_) x = std::max(0.0f, uiW_ - w);
    if (y + h > uiH_) y = std::max(0.0f, mouseY_ - h - 4.0f * s);
    auditCover(Rect{ x, y, w, h });   // the tip is drawn over everything: what it covers is behind it
    drawRect(Rect{ x, y, w, h }, theme::alpha(theme::PANEL_FILL, 0.96f));
    float ty = y + pad;
    for (const std::string& ln : lines) {
        drawListText(ln, x + pad, ty, WHITE);
        ty += lh;
    }
    tip_.clear();
}

void Renderer::drawHoldButton(const Rect& r, const std::string& label, float fill) {
    const float s = uiScale();
    auditBox(r, true);
    drawRectGradientH(r, theme::alpha(theme::PINK_INK, 0.85f), theme::alpha(theme::PINK_DARK, 0.95f));
    if (fill > 0.0f) drawRect(Rect{ r.x, r.y, r.w * fill, r.h }, theme::alpha(theme::PINK, 0.9f));
    drawRect(Rect{ r.x, r.y, 3.0f * s, r.h }, theme::PINK);
    drawBevel(r);
    drawUiTextInBox(label, r, theme::BONE);
}

void Renderer::drawListButton(const Rect& r, const std::string& label, bool hovered) {
    const float s = uiScale();
    auditBox(r, true);
    if (hovered) noteHover(r);
    drawRectGradientH(r, hovered ? theme::alpha(theme::PINK_DEEP, 0.95f) : theme::alpha(theme::PINK_INK, 0.9f),
                      hovered ? theme::alpha(theme::PINK, 0.95f) : theme::alpha(theme::PINK_DARK, 0.95f));
    drawRect(Rect{ r.x, r.y, 2.0f * s, r.h }, hovered ? theme::BONE : theme::PINK);
    drawBevel(r);
    const float tw = listLine(label).w;
    const float th = listTextHeight(label);
    drawListText(label, r.x + (r.w - tw) * 0.5f, r.y + (r.h - th) * 0.5f, theme::BONE);
}

void Renderer::drawButtonPlate(const Rect& r, bool enabled, bool lit, float stripeW, bool hot) {
    auditBox(r, true);
    if (hot) noteHover(r);
    if (!enabled) {
        drawRect(r, theme::alpha(theme::NIGHT, 0.6f));
    } else if (lit) {
        drawRectGradientH(r, rgb255(52, 30, 16, 0.85f), rgb255(96, 58, 30, 0.95f));
    } else {
        drawRectGradientH(r, rgb255(32, 14, 18, 0.85f), rgb255(22, 10, 12, 0.95f));
    }
    drawRect(Rect{ r.x, r.y, stripeW, r.h }, lit ? theme::GOLD : theme::alpha(theme::ASH, enabled ? 0.45f : 0.15f));
    drawBevel(r, enabled ? 1.0f : 0.4f);
}

RGBA Renderer::buttonInk(bool enabled, bool lit, bool on) {
    if (!enabled) return theme::alpha(theme::ASH, 0.5f);
    if (on) return theme::GOLD;
    return lit ? theme::BONE : rgb255(232, 214, 190, 1.0f);
}

void Renderer::drawButton(const Rect& r, const std::string& label, bool enabled, bool hovered) {
    const float s = uiScale();
    const bool lit = enabled && hovered;
    drawButtonPlate(r, enabled, lit, 3.0f * s, lit);
    drawUiTextInBox(label, Rect{ r.x + 6.0f * s, r.y + 2.0f * s, r.w - 10.0f * s, r.h - 4.0f * s }, buttonInk(enabled, lit, false));
}

void Renderer::drawButton(const Rect& r, const std::string& label, bool enabled) {
    drawButton(r, label, enabled, mouseOver(r));
}

void Renderer::drawToggleButton(const Rect& r, const std::string& label, bool on, bool enabled) {
    const float s = uiScale();
    const bool hot = enabled && mouseOver(r);
    const bool lit = enabled && (on || hot);
    drawButtonPlate(r, enabled, lit, 3.0f * s, hot);
    drawUiTextInBox(label, Rect{ r.x + 6.0f * s, r.y + 2.0f * s, r.w - 10.0f * s, r.h - 4.0f * s }, buttonInk(enabled, lit, on && enabled));
}

void Renderer::drawTextIn(const Rect& r, const std::string& text, RGBA tint, TextAlign align, float inset) {
    const std::string shown = fitTextTip(text, std::max(0.0f, r.w - 2.0f * inset), r);
    const float tw = listTextWidth(shown), th = listTextHeight("Ag");
    float x = r.x + inset;
    if (align == TextAlign::Center) x = r.x + (r.w - tw) * 0.5f;
    else if (align == TextAlign::Right) x = r.x + r.w - inset - tw;
    drawListText(shown, x, r.y + (r.h - th) * 0.5f, tint);
}

void Renderer::drawWindowFrame(const Rect& box, const Rect& title, const Rect& close, const std::string& text, bool scrim) {
    if (scrim) drawScrim();
    drawThemedPanel(box);
    drawTextIn(title, text, theme::GOLD);
    if (close.w > 0.0f) drawCloseButton(close);
}

void Renderer::drawRow(const Rect& r, bool hot, bool on) {
    if (hot) noteHover(r);
    drawRect(r, on ? theme::ROW_ON : hot ? theme::ROW_HOT : theme::ROW);
}

void Renderer::drawCheckRow(const Rect& r, const std::string& label, bool on) {
    const float s = uiScale();
    const bool hot = mouseOver(r);
    drawRow(r, hot);
    const float b = r.h - 6.0f * s;
    const Rect box{ r.x + 3.0f * s, r.y + 3.0f * s, b, b };
    drawBorderedBox(box, hot ? RGBA{ 0.42f, 0.28f, 0.13f, 1.0f } : RGBA{ 0.48f, 0.24f, 0.27f, 1.0f }, on ? theme::GOLD : theme::BOX_FILL);
    drawBevel(box, 0.8f);
    drawTextIn(Rect{ box.x + box.w + 8.0f * s, r.y, r.x + r.w - (box.x + box.w + 8.0f * s), r.h }, label, on ? theme::TEXT : theme::TEXT_DIM);
}

void Renderer::drawField(const Rect& r, bool active) {
    drawRect(r, active ? theme::FIELD_ON : theme::FIELD);
}

void Renderer::drawBevel(const Rect& r, float k) {
    const float px = std::max(1.0f, std::round(uiScale()));
    if (r.w < 4.0f * px || r.h < 4.0f * px || k <= 0.0f) return;
    drawRectGradient(Rect{ r.x, r.y, r.w, r.h * 0.5f }, RGBA{ 1.0f, 1.0f, 1.0f, 0.10f * k }, RGBA{ 1.0f, 1.0f, 1.0f, 0.0f });
    drawRectGradient(Rect{ r.x, r.y + r.h * 0.5f, r.w, r.h * 0.5f }, RGBA{ 0.0f, 0.0f, 0.0f, 0.0f }, RGBA{ 0.0f, 0.0f, 0.0f, 0.18f * k });
    drawRect(Rect{ r.x, r.y, r.w, px }, RGBA{ 1.0f, 1.0f, 1.0f, 0.20f * k });
    drawRect(Rect{ r.x, r.y + r.h - px, r.w, px }, RGBA{ 0.0f, 0.0f, 0.0f, 0.45f * k });
}

void Renderer::drawBorderedBox(const Rect& r, RGBA border, RGBA fill) {
    auditBox(r, false);
    drawRect(r, border);
    drawRect(Rect{ r.x + 1.0f, r.y + 1.0f, r.w - 2.0f, r.h - 2.0f }, fill);
}

float Renderer::tipWidth(const std::vector<TipRow>& rows) {
    const float s = uiScale(), gap = 6.0f * s, pad = 7.0f * s;
    float w = 0.0f;
    for (const TipRow& r : rows) {
        float rowW = listTextWidth(r.text);
        if (!r.change.empty()) rowW += gap + listTextWidth(r.change);
        if (r.bar >= 0.0f) rowW = std::max(rowW + 12.0f * s, 170.0f * s);   // a bar wants some length
        w = std::max(w, rowW);
    }
    return w + 2.0f * pad;
}

float Renderer::tipHeight(size_t rowCount) {
    if (rowCount == 0) return 0.0f;
    const float s = uiScale(), gap = 2.0f * s, pad = 7.0f * s;
    return rowCount * listTextHeight("Ag") + (rowCount - 1) * gap + 2.0f * pad;
}

void Renderer::drawTip(const std::vector<TipRow>& rows, float x, float y, float width) {
    const float s = uiScale(), gap = 2.0f * s, pad = 7.0f * s;
    const float lineH = listTextHeight("Ag");
    drawRect(Rect{ x, y, width, tipHeight(rows.size()) }, RGBA{ 0.0f, 0.0f, 0.0f, 0.5f });
    float ty = y + pad;
    for (const TipRow& r : rows) {
        if (r.bar >= 0.0f) {
            // The bar fills the row, the text over it; a mark where the threshold is
            const Rect b{ x + pad - 3.0f * s, ty - 1.0f * s, width - 2.0f * pad + 6.0f * s, lineH + 2.0f * s };
            drawRect(b, RGBA{ 0.12f, 0.05f, 0.07f, 0.9f });
            drawRect(Rect{ b.x, b.y, b.w * std::clamp(r.bar, 0.0f, 1.0f), b.h },
                     r.barLit ? RGBA{ 0.95f, 0.62f, 0.15f, 0.95f } : RGBA{ 0.55f, 0.36f, 0.20f, 0.9f });
            drawRect(Rect{ b.x + b.w * std::clamp(r.barMark, 0.0f, 1.0f) - s, b.y, 2.0f * s, b.h }, theme::GOLD);
        }
        drawListText(r.text, x + pad, ty, r.tint);
        if (!r.change.empty()) {
            drawListText(r.change, x + pad + listTextWidth(r.text) + 6.0f * s, ty, r.changeTint);
        }
        ty += lineH + gap;
    }
}

void Renderer::drawPropTooltip(const std::vector<std::string>& lines, float mx, float my, int barRow, float barFill, float barMark,
                               bool barLit) {
    if (lines.empty()) return;
    std::vector<TipRow> rows;
    for (size_t i = 0; i < lines.size(); ++i) rows.push_back(TipRow{ lines[i], i == 0 ? TIP_HEADING : TIP_TEXT });
    if (barRow >= 0 && (size_t)barRow < rows.size()) {
        rows[(size_t)barRow].bar = barFill;
        rows[(size_t)barRow].barMark = barMark;
        rows[(size_t)barRow].barLit = barLit;
    }
    const float s = uiScale();
    const float w = tipWidth(rows), h = tipHeight(rows.size());
    float x = mx + 14.0f * s, y = my + 18.0f * s;
    if (x + w > uiW_) x = std::max(0.0f, uiW_ - w);
    if (y + h > uiH_) y = std::max(0.0f, my - h - 4.0f * s);
    drawTip(rows, x, y, w);
}

void Renderer::drawItemTooltip(int item, int count, float mx, float my, const Equipment* compareTo) {
    const ItemDef* d = findItem(item);
    if (!d) return;
    const float s = uiScale();
    const float gap = 8.0f * s;

    const bool compare = compareTo && !d->equipSlot.empty();
    std::vector<int> displaced;
    std::vector<int> replacedItems;
    if (compare) {
        displaced = displacedSlots(*compareTo, item);
        for (int slot : displaced) replacedItems.push_back(compareTo->items[slot]);
    }
    const GearSum base = sumGear(replacedItems);
    const float tipTextW = 260.0f * s;
    const TipWrap wrapTip = [this, tipTextW](const std::string& t) { return wrapListText(t, tipTextW); };
    std::vector<TipRow> main = itemRows(*d, count, compare ? &base : nullptr, wrapTip);
    // A stolen item says whose it was
    if (isStolen(item) && !main.empty()) {
        main.insert(main.begin() + 1, TipRow{ langf("MISC_ITEM_STOLEN_FROM", { factionName(stolenFromOf(item)) }), RGBA{ 1.0f, 0.4f, 0.35f, 1.0f } });
    }

    std::vector<std::vector<TipRow>> cards;
    if (compare) {
        for (int slot : comparisonSlots(item)) {
            const int held = compareTo->items[slot];
            const bool replaced = held != 0 && std::find(displaced.begin(), displaced.end(), slot) != displaced.end();
            cards.push_back(gearCardRows(slot, replaced, held, wrapTip));
        }
    }

    const float mainW = tipWidth(main), mainH = tipHeight(main.size());
    float bx = mx + 14.0f * s;
    if (bx + mainW > uiW_) bx = mx - mainW - 14.0f * s;
    bx = std::max(0.0f, bx);

    std::vector<float> cardW;
    float cardsW = 0.0f, cardsH = 0.0f;
    for (const auto& c : cards) {
        cardW.push_back(tipWidth(c));
        cardsW += cardW.back() + (cardW.size() > 1 ? gap : 0.0f);
        cardsH = std::max(cardsH, tipHeight(c.size()));
    }

    float by = my + 12.0f * s;
    const float tallest = std::max(mainH, cardsH);
    if (by + tallest > uiH_) by = uiH_ - tallest;
    by = std::max(0.0f, by);

    const bool right = bx + mainW + gap + cardsW <= uiW_;
    float cx = std::max(0.0f, right ? bx + mainW + gap : bx - gap - cardsW);

    drawTip(main, bx, by, mainW);
    for (size_t i = 0; i < cards.size(); ++i) {
        drawTip(cards[i], cx, by, cardW[i]);
        cx += cardW[i] + gap;
    }
}

void Renderer::drawPortrait(const TextTex& g, const Rect& square, float saturation) {
    if (!g.tex) return;
    setSaturation(saturation);
    drawFitted(g, square, WHITE);
    setSaturation(1.0f);
}

void Renderer::drawCloseButton(const Rect& r) {
    const float s = uiScale();
    const bool hot = r.contains(mouseX_, mouseY_);
    if (hot) noteHover(r);
    drawBorderedBox(r, theme::alpha(theme::PINK, 0.9f), hot ? theme::alpha(theme::PINK_DEEP, 0.95f) : theme::alpha(theme::PINK_INK, 0.95f));
    drawBevel(r);
    const float m = r.w * 0.3f, lw = std::max(1.5f, 1.5f * s);
    const float x0 = r.x + m, y0 = r.y + m, x1 = r.x + r.w - m, y1 = r.y + r.h - m;
    auto line = [&](float ax, float ay, float bx, float by) {
        const float dx = bx - ax, dy = by - ay, len = std::sqrt(dx * dx + dy * dy);
        const float nx = -dy / len * lw * 0.5f, ny = dx / len * lw * 0.5f;
        drawUiTris({ { ax + nx, ay + ny, WHITE }, { bx + nx, by + ny, WHITE }, { bx - nx, by - ny, WHITE },
                     { ax + nx, ay + ny, WHITE }, { bx - nx, by - ny, WHITE }, { ax - nx, ay - ny, WHITE } });
    };
    line(x0, y0, x1, y1);
    line(x0, y1, x1, y0);
}

void Renderer::drawItemPictureAt(float cx, float cy, int item, float alpha) {
    const float x = std::floor(cx - ITEM_PICTURE_PX * 0.5f + 0.5f), y = std::floor(cy - ITEM_PICTURE_PX * 0.5f + 0.5f);
    const float w = ITEM_PICTURE_PX, h = ITEM_PICTURE_PX;
    drawTexture(itemTexture(item)->tex, x, y, w, h, RGBA{ 1.0f, 1.0f, 1.0f, alpha });
}

void Renderer::drawItemPicture(const Rect& cell, int item, float alpha) {
    drawItemPictureAt(cell.x + cell.w * 0.5f, cell.y + cell.h * 0.5f, item, alpha);
}

void Renderer::drawItemCell(const Rect& r, int item, int count, float alpha) {
    if (item == 0) return;
    const float s = uiScale();
    drawItemPicture(r, item, alpha);
    if (count > 1) {
        const std::string n = std::to_string(count);
        drawListText(n, r.x + r.w - listTextWidth(n) - 3.0f * s, r.y + r.h - listTextHeight("Ag") - 1.0f * s,
                     WHITE);
    }
}

float Renderer::pauseBarHeight(bool hint) {
    const float s = uiScale();
    const float pad = 10.0f * s;
    const float bigH = uiTextHeight(lang("UILABEL_PAUSED")) * 2.6f;
    const float tipH = hint ? uiTextHeight(lang("UILABEL_PAUSE_HINT")) : 0.0f;
    return pad + bigH + (hint ? pad + tipH : 0.0f) + pad;
}

void Renderer::drawPauseBar(bool hint) {
    const float s = uiScale();
    const float pad = 10.0f * s;
    const float bigH = uiTextHeight(lang("UILABEL_PAUSED")) * 2.6f;
    const std::string tip = lang("UILABEL_PAUSE_HINT");
    const float h = pauseBarHeight(hint);
    drawRect(Rect{ 0.0f, 0.0f, (float)uiW_, h }, theme::alpha(theme::NIGHT, 0.55f));
    drawRectGradientH(Rect{ 0.0f, h - 2.0f * s, uiW_ * 0.5f, 2.0f * s }, theme::alpha(theme::PINK, 0.0f), theme::PINK);
    drawRectGradientH(Rect{ uiW_ * 0.5f, h - 2.0f * s, uiW_ * 0.5f, 2.0f * s }, theme::PINK, theme::alpha(theme::PINK, 0.0f));
    drawBigText(uiUpper(lang("UILABEL_PAUSED")), uiW_ * 0.5f, pad + bigH * 0.5f, bigH, theme::BONE);
    if (hint) drawUiText(tip, uiW_ * 0.5f - uiTextWidth(tip) * 0.5f, pad + bigH + pad, theme::ASH);
}

namespace {
constexpr float FORM_PAD = 6.0f, FORM_ICON_W = 66.0f, FORM_ICON_H = 40.0f, FORM_ROW_GAP = 2.0f, FORM_WIDTH = 230.0f, FORM_SCROLL_W = 8.0f;
}

Renderer::FormationMenuLayout Renderer::formationMenuLayout(const Rect& button, int count, int scroll, int winH) {
    const float s = uiScale();
    const float pad = FORM_PAD * s, rowH = FORM_ICON_H * s + 2.0f * pad, rowGap = FORM_ROW_GAP * s;
    const float w = std::max(button.w, FORM_WIDTH * s);
    const float fullH = count * rowH + std::max(0, count - 1) * rowGap + 2.0f * pad;
    const float below = winH - (button.y + button.h) - 4.0f * s, above = button.y - 4.0f * s;
    // Below the button, or above it when the panel sits low; as many rows as the room holds
    const bool down = below >= fullH || below >= above;
    const float room = std::max(rowH + 2.0f * pad, down ? below : above);
    FormationMenuLayout L;
    L.count = count;
    const int visible = std::clamp((int)std::floor((room - 2.0f * pad + rowGap) / (rowH + rowGap) + 0.001f), 1, std::max(1, count));
    L.first = std::clamp(scroll, 0, std::max(0, count - visible));
    const float h = visible * rowH + (visible - 1) * rowGap + 2.0f * pad;
    const float x = std::clamp(button.x, 0.0f, std::max(0.0f, (float)uiW_ - w));
    L.box = Rect{ x, down ? button.y + button.h : button.y - h, w, h };
    const bool scrolls = visible < count;
    const float rowW = w - 2.0f * pad - (scrolls ? FORM_SCROLL_W * s + pad : 0.0f);
    for (int i = 0; i < visible && L.first + i < count; ++i) {
        L.rows.push_back(Rect{ x + pad, L.box.y + pad + i * (rowH + rowGap), rowW, rowH });
    }
    if (scrolls) {
        L.track = Rect{ x + w - pad - FORM_SCROLL_W * s, L.box.y + pad, FORM_SCROLL_W * s, h - 2.0f * pad };
        L.thumb = scrollThumb(L.track, (float)visible / (float)count, std::min(8.0f * s, L.track.h), (float)L.first / (float)(count - visible));
    }
    return L;
}

void Renderer::drawFormationMenu(const FormationMenuLayout& L, const std::vector<FormationHelpEntry>& entries, float mx, float my) {
    const float s = uiScale();
    const float pad = FORM_PAD * s, iconW = FORM_ICON_W * s, iconH = FORM_ICON_H * s, mostStep = 11.0f * s, dot = 5.0f * s;
    const RGBA gold{ 1.0f, 0.78f, 0.30f, 1.0f };
    const float lineH = uiTextHeight("Ag");
    drawThemedPanel(L.box);
    for (size_t r = 0; r < L.rows.size(); ++r) {
        const size_t i = (size_t)L.first + r;
        if (i >= entries.size()) break;
        const FormationHelpEntry& entry = entries[i];
        const Rect& row = L.rows[r];
        const bool hot = !entry.dots.empty() && row.contains(mx, my);
        if (hot) noteHover(row);
        drawRow(row, hot, entry.current);
        if (!entry.dots.empty()) {
            float lowX = entry.dots[0].x, highX = lowX, lowZ = entry.dots[0].z, highZ = lowZ;
            for (const Vec2& d : entry.dots) {
                lowX = std::min(lowX, d.x);
                highX = std::max(highX, d.x);
                lowZ = std::min(lowZ, d.z);
                highZ = std::max(highZ, d.z);
            }
            float step = mostStep;
            if (highX > lowX) step = std::min(step, (iconW - dot) / (highX - lowX));
            if (highZ > lowZ) step = std::min(step, (iconH - dot) / (highZ - lowZ));
            const float cx = row.x + pad + iconW * 0.5f, cy = row.y + row.h * 0.5f;
            for (const Vec2& d : entry.dots) {
                drawRect(Rect{ cx + (d.x - (lowX + highX) * 0.5f) * step - dot * 0.5f, cy + (d.z - (lowZ + highZ) * 0.5f) * step - dot * 0.5f, dot, dot },
                         entry.current ? gold : theme::BONE);
            }
        }
        const float tx = row.x + pad + iconW + pad, textW = row.x + row.w - pad - tx;
        const float ty = row.y + (row.h - lineH * 2.0f - 2.0f * s) * 0.5f;
        drawUiText(fitText(entry.key, textW, true), tx, ty, gold);
        drawUiText(fitText(entry.label, textW, true), tx, ty + lineH + 2.0f * s, entry.current ? gold : theme::BONE);
    }
    if (L.track.h > 0.0f) drawScrollBar(L.track, L.thumb, L.box.contains(mx, my));
}

void Renderer::auditCover(const Rect& r) {
    if (!textAudit.on) return;
    auto mostlyIn = [&](const Rect& a) {
        const float x0 = std::max(a.x, r.x), y0 = std::max(a.y, r.y), x1 = std::min(a.x + a.w, r.x + r.w), y1 = std::min(a.y + a.h, r.y + r.h);
        return x1 > x0 && y1 > y0 && (x1 - x0) * (y1 - y0) > 0.5f * a.w * a.h;
    };
    auto& t = textAudit.texts;
    // Text that this window covers even in part is hidden behind it (the window is drawn on top): no text of its own is wrong
    auto touches = [&](const Rect& a) {
        return std::min(a.x + a.w, r.x + r.w) > std::max(a.x, r.x) && std::min(a.y + a.h, r.y + r.h) > std::max(a.y, r.y);
    };
    t.erase(std::remove_if(t.begin(), t.end(), [&](const TextAuditText& x) { return touches(x.r); }), t.end());
    auto& b = textAudit.boxes;
    b.erase(std::remove_if(b.begin(), b.end(), [&](const TextAuditBox& x) { return mostlyIn(x.r); }), b.end());
    // A bigger box it only covers part of stays, but text drawn from now on belongs to the window on top, not to it
    const int now = ++textAudit.order;
    for (TextAuditBox& x : b) {
        if (touches(x.r)) x.coveredAt = std::min(x.coveredAt, now);
    }
}

void Renderer::drawThemedPanel(const Rect& r) {
    auditCover(r);
    auditBox(r, false);
    const float s = uiScale();
    const float frame = std::max(1.0f, 2.0f * s), cut = 18.0f * s;
    std::vector<UiVert> v;
    cutCornerShape(v, r, cut, theme::PINK, theme::PINK_DEEP);
    cutCornerShape(v, Rect{ r.x + frame, r.y + frame, r.w - 2.0f * frame, r.h - 2.0f * frame }, cut - frame * 0.6f,
                   theme::alpha(rgb255(34, 14, 18, 1.0f), 0.97f), theme::alpha(rgb255(12, 5, 6, 1.0f), 0.98f));
    drawUiTris(v);
}

void Renderer::drawScrollBar(const Rect& track, const Rect& thumb, bool hot) {
    drawRect(track, theme::SCROLL_TRACK);
    drawRect(thumb, hot ? RGBA{ 1.0f, 0.565f, 0.565f, 1.0f } : theme::alpha(theme::PINK, 0.9f));
}

void Renderer::drawScrim() {
    drawRect(Rect{ 0.0f, 0.0f, (float)uiW_, (float)uiH_ }, theme::SCRIM);
    if (textAudit.on) {
        textAudit.texts.clear();
        textAudit.boxes.clear();
    }
}

void Renderer::drawLockButton(const Rect& r, bool locked) {
    const float s = uiScale();
    if (r.contains(mouseX_, mouseY_)) noteHover(r);
    drawBorderedBox(r, locked ? theme::alpha(theme::PINK, 0.9f) : theme::GOLD,
                    locked ? theme::alpha(theme::PINK_INK, 0.95f) : theme::alpha(theme::SLOT_HOT, 0.95f));
    drawBevel(r);
    const float bw = r.w * 0.52f, bh = r.h * 0.34f;
    const float bx = r.x + (r.w - bw) * 0.5f, by = r.y + r.h * 0.50f;
    drawRect(Rect{ bx, by, bw, bh }, WHITE);
    const float lw = std::max(1.0f, 1.3f * s);
    const float sx0 = bx + bw * 0.18f, sx1 = bx + bw * 0.82f;
    const float top = r.y + r.h * 0.18f + (locked ? 0.0f : -r.h * 0.06f);
    const float legBottom = locked ? by : by - r.h * 0.12f;
    drawRect(Rect{ sx0, top, sx1 - sx0, lw }, WHITE);
    drawRect(Rect{ sx0, top, lw, by - top }, WHITE);
    drawRect(Rect{ sx1 - lw, top, lw, legBottom - top }, WHITE);
}

void Renderer::drawSmallButton(const Rect& r, const std::string& label, bool enabled, bool hovered) {
    const float s = uiScale();
    const bool lit = enabled && hovered;
    drawButtonPlate(r, enabled, lit, 2.0f * s, lit);
    const float tw = listTextWidth(label), th = listTextHeight(label);
    drawListText(label, r.x + (r.w - tw) * 0.5f, r.y + (r.h - th) * 0.5f, buttonInk(enabled, lit, false));
}

void Renderer::drawDraggedStack(float mx, float my, int item, int count) {
    const float s = uiScale();
    const float sz = ITEM_PICTURE_PX;
    const Rect r{ std::floor(mx - sz * 0.5f + 0.5f), std::floor(my - sz * 0.5f + 0.5f), sz, sz };
    drawItemCell(r, item, count, 0.85f);
    const std::string name = itemNameOf(item);
    drawListText(name, r.x + r.w + 6.0f * s, my - listTextHeight(name) * 0.5f, WHITE);
}

void Renderer::drawUiIcon(int icon, const Rect& r, RGBA tint) {
    const TextTex& t = uiIconTexture(icon);
    if (t.tex) {
        drawFitted(t, r, tint);
        return;
    }
    drawRect(r, theme::PINK);
    const std::string num = std::to_string(icon);
    const float tw = listTextWidth(num), th = listTextHeight("Ag");
    drawListText(num, r.x + (r.w - tw) * 0.5f, r.y + (r.h - th) * 0.5f, RGBA{ 0.16f, 0.04f, 0.05f, 1.0f });
}

void Renderer::drawIconText(float x, float y, float h, int icon, const std::string& text, RGBA tint) {
    const float s = uiScale();
    drawUiIcon(icon, Rect{ x, y, h, h });
    const float th = listTextHeight("Ag");
    drawListText(text, x + h + 4.0f * s, y + (h - th) * 0.5f, tint);
}

void Renderer::drawIconLabel(const Rect& r, int icon, const std::string& text, RGBA tint, bool uiFont) {
    const float s = uiScale();
    const float gap = 6.0f * s;
    const float sz = std::max(0.0f, r.h - 8.0f * s);
    if (uiFont) {
        const float avail = std::max(0.0f, r.w - sz - gap - 8.0f * s);
        const std::string shown = fitShrinkText(text, avail);
        if (shown != text) noteTip(text, r);
        const float k = fitShrinkScale(shown, avail, r.h);
        const float x0 = r.x + (r.w - (sz + gap + uiTextWidth(shown) * k)) * 0.5f;
        drawUiIcon(icon, Rect{ x0, r.y + (r.h - sz) * 0.5f, sz, sz });
        drawUiTextScaled(shown, x0 + sz + gap, r.y + (r.h - uiTextHeight("Ag") * k) * 0.5f, k, tint);
        return;
    }
    // Cut short to the button (its whole self shown when pointed at), so it never runs onto the next one
    const std::string shown = fitTextTip(text, std::max(0.0f, r.w - sz - gap - 8.0f * s), r);
    const float textW = listTextWidth(shown);
    const float textH = listTextHeight("Ag");
    const float x0 = r.x + (r.w - (sz + gap + textW)) * 0.5f;
    drawUiIcon(icon, Rect{ x0, r.y + (r.h - sz) * 0.5f, sz, sz });
    drawListText(shown, x0 + sz + gap, r.y + (r.h - textH) * 0.5f, tint);
}

void Renderer::drawTitleBar(const Rect& bar, int icon, const std::string& title) {
    const float s = uiScale();
    drawRectGradientH(bar, theme::alpha(theme::PINK_DEEP, 0.95f), theme::alpha(theme::PINK_INK, 0.92f));
    drawRect(Rect{ bar.x, bar.y + bar.h - std::max(1.0f, 1.0f * s), bar.w, std::max(1.0f, 1.0f * s) }, theme::alpha(theme::PINK, 0.85f));
    if (icon == ICON_NONE) {
        drawListText(title, bar.x + 6.0f * s, bar.y + (bar.h - listTextHeight("Ag")) * 0.5f, WHITE);
        return;
    }
    drawIconText(bar.x + 6.0f * s, bar.y + 3.0f * s, std::max(0.0f, bar.h - 6.0f * s), icon, title, WHITE);
}

void Renderer::drawCollapseButton(const Rect& r, bool collapsed) {
    if (r.contains(mouseX_, mouseY_)) noteHover(r);
    drawBorderedBox(r, theme::alpha(theme::PINK, 0.9f), theme::alpha(theme::PINK_INK, 0.95f));
    drawBevel(r);
    const char* sign = collapsed ? "+" : "-";
    const float tw = listTextWidth(sign), th = listTextHeight("Ag");
    drawListText(sign, r.x + (r.w - tw) * 0.5f, r.y + (r.h - th) * 0.5f, WHITE);
}

// The widest a notice line may be: most of the window, so a long notice wraps instead of running off its sides
static float noticeLineMost(int winW, float s) {
    return std::max(120.0f * s, std::min((float)winW - 60.0f * s, 980.0f * s));
}

float Renderer::noticeHeight(const std::string& text, int winW, int winH) {
    if (text.empty()) return 0.0f;
    const float s = uiScaleFor(winH);
    const size_t lines = std::max<size_t>(1, wrapUiText(text, noticeLineMost(winW, s)).size());
    return (float)lines * uiTextHeight("Ag") + 12.0f * s;
}

void Renderer::drawNotice(const std::string& text, int winW, int winH, float topAt) {
    if (text.empty()) return;
    const float s = uiScaleFor(winH);
    const float pad = 12.0f * s, top = topAt >= 0.0f ? topAt : 14.0f * s;
    const std::vector<std::string> lines = wrapUiText(text, noticeLineMost(winW, s));
    float widest = 0.0f;
    for (const std::string& ln : lines) widest = std::max(widest, uiTextWidth(ln));
    const float lineH = uiTextHeight("Ag");
    const float w = widest + 2.0f * pad;
    const float h = (float)lines.size() * lineH + pad;
    const Rect box{ (winW - w) * 0.5f, top, w, h };
    auditCover(box);   // the notice is drawn over everything under it
    auditBox(box, false);
    drawRectGradientH(box, rgb255(52, 30, 16, 0.85f), theme::alpha(theme::NIGHT, 0.85f));
    drawRect(Rect{ box.x, box.y, 3.0f * s, box.h }, theme::GOLD);
    float y = top + pad * 0.5f;
    for (const std::string& ln : lines) {
        drawUiText(ln, box.x + (box.w - uiTextWidth(ln)) * 0.5f, y, theme::BONE);
        y += lineH;
    }
}

void Renderer::drawUnitPicture(int sprite, const Rect& r) {
    drawFitted(unitPicture(sprite), r, WHITE);
}

void Renderer::drawDiplomatPicture(int diplomat, const Rect& r, RGBA tint) {
    if (diplomat < 0 || (size_t)diplomat >= diplomatPics_.size()) return;
    drawFitted(diplomatPics_[(size_t)diplomat], r, tint);
}
