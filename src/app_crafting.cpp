#include "app.h"
#include "recipes.h"
#include "research.h"

using namespace play;

// Two windows over one list of recipes:
//  - Research, from your Altar's (or a Research Table's) right-click menu: the Research tree (research.h), drawn as
//    branches of round icons joined by lines, each node unlocked for your whole faction with Widgets from your stores.
//  - Crafting Order, from an Advanced Crafting prop's: the recipes your faction knows that are made at it. One is
//    picked at a time, with the stock of what it makes to keep (0, Off: it is made only when a unit is told to Use it).

namespace {
struct CraftLayout {
    Rect box, title, close, header, list, help;
    Rect keepLabel, keepDown, keepBox, keepUp, stock;
    std::vector<Rect> rows, buttons;
    RowBar bar;
};

CraftLayout layoutCraft(int W, int H, bool research, int total, int scroll) {
    const float s = uiScaleFor((float)H);
    const float pad = 14.0f * s, gap = 6.0f * s, line = 30.0f * s, small = 30.0f * s;
    const float w = std::min((float)W - 20.0f * s, 680.0f * s);
    const float h = std::min((float)H - 60.0f * s, 600.0f * s);
    CraftLayout L;
    L.box = Rect{ std::floor((W - w) * 0.5f), std::floor((H - h) * 0.5f), w, h };
    const float x = L.box.x + pad, inner = w - 2.0f * pad;
    layoutTitleClose(L.box, pad, line, L.title, L.close);
    L.header = Rect{ x, L.title.y + line + gap, inner, line };
    const float helpH = 2.0f * 20.0f * s;
    L.help = Rect{ x, L.box.y + h - pad - helpH, inner, helpH };
    float bottom = L.help.y - gap;
    if (!research) {
        // Keep in stock: the label, then - N +, then what the stores hold now
        const float y = bottom - line;
        const float labelW = 150.0f * s, box = 60.0f * s;
        L.keepLabel = Rect{ x, y, labelW, line };
        L.keepDown = Rect{ x + labelW + gap, y, small, line };
        L.keepBox = Rect{ L.keepDown.x + small + gap, y, box, line };
        L.keepUp = Rect{ L.keepBox.x + box + gap, y, small, line };
        L.stock = Rect{ L.keepUp.x + small + 2.0f * gap, y, x + inner - (L.keepUp.x + small + 2.0f * gap), line };
        bottom = y - gap;
    }
    const float top = L.header.y + line + gap;
    L.list = Rect{ x, top, inner, std::max(0.0f, bottom - top) };
    const float rowH = 30.0f * s, rowGap = 2.0f * s, btnW = 92.0f * s;
    const int shown = std::max(1, (int)((L.list.h + rowGap) / (rowH + rowGap)));
    L.bar = layoutRowBar(x + inner - 8.0f * s, top, shown * (rowH + rowGap) - rowGap, s, total, shown, std::clamp(scroll, 0, std::max(0, total - shown)));
    const float rowW = inner - (L.bar.on() ? 12.0f * s : 0.0f);
    for (int i = 0; i < shown; ++i) {
        const Rect r{ x, top + i * (rowH + rowGap), rowW, rowH };
        L.rows.push_back(r);
        L.buttons.push_back(Rect{ r.x + r.w - btnW - 2.0f * s, r.y + 2.0f * s, btnW, r.h - 4.0f * s });
    }
    return L;
}

// The Research tree: one column per branch, each node a round icon in the row of its depth, with its name and cost
// under it, joined by lines to the nodes it needs. It scrolls up and down when the rows outgrow the window.
struct TreeLayout {
    Rect box, title, close, header, progress, area, help;
    float colW = 0.0f, rowH = 0.0f, radius = 0.0f;
    int rows = 1;
    RowBar bar;
};

TreeLayout layoutTree(int W, int H, int scroll) {
    const float s = uiScaleFor((float)H);
    const float pad = 14.0f * s, gap = 6.0f * s, line = 30.0f * s;
    const float w = std::min((float)W - 20.0f * s, 1040.0f * s);
    const float h = std::min((float)H - 40.0f * s, 700.0f * s);
    TreeLayout L;
    L.box = Rect{ std::floor((W - w) * 0.5f), std::floor((H - h) * 0.5f), w, h };
    const float x = L.box.x + pad, inner = w - 2.0f * pad;
    layoutTitleClose(L.box, pad, line, L.title, L.close);
    L.header = Rect{ x, L.title.y + line + gap, inner * 0.5f, line };
    L.progress = Rect{ x + inner * 0.5f + gap, L.header.y + 8.0f * s, inner * 0.5f - gap, line - 16.0f * s };
    const float helpH = 2.0f * 20.0f * s;
    L.help = Rect{ x, L.box.y + h - pad - helpH, inner, helpH };
    const float top = L.header.y + line + gap;
    L.area = Rect{ x, top, inner, std::max(0.0f, L.help.y - gap - top) };
    const int branches = std::max(1, (int)researchBranches().size());
    for (const ResearchNode& n : researchNodes()) L.rows = std::max(L.rows, n.depth + 1);
    L.colW = (inner - 12.0f * s) / (float)branches;
    L.radius = 25.0f * s;
    L.rowH = std::max(2.0f * L.radius + 58.0f * s, 112.0f * s);
    // Scrolled a row at a time once the rows (with the branch names over them) outgrow the area
    const int shown = std::max(1, (int)((L.area.h - line) / L.rowH));
    L.bar = layoutRowBar(x + inner - 8.0f * s, top, L.area.h, s, L.rows, shown, std::clamp(scroll, 0, std::max(0, L.rows - shown)));
    return L;
}

// Where a node's icon sits, or false if its row is scrolled out of the area
bool nodeSpot(const TreeLayout& L, int node, int scroll, float& cx, float& cy) {
    const ResearchNode& n = researchNodes()[(size_t)node];
    const auto& br = researchBranches();
    const int col = (int)(std::find(br.begin(), br.end(), n.branch) - br.begin());
    // Nodes of one branch and depth stand side by side within the column
    int order = 0, count = 0;
    for (int i = 0; i < (int)researchNodes().size(); ++i) {
        const ResearchNode& m = researchNodes()[(size_t)i];
        if (m.branch != n.branch || m.depth != n.depth) continue;
        if (i < node) ++order;
        ++count;
    }
    const float s = L.radius / 25.0f;
    cx = L.area.x + L.colW * ((float)col + ((float)order + 0.5f) / (float)count);
    cy = L.area.y + 30.0f * s + L.rowH * ((float)(n.depth - scroll) + 0.5f) - 14.0f * s;
    return n.depth >= scroll && cy + L.rowH * 0.5f <= L.area.y + L.area.h + 1.0f;
}
}

bool App::pressOnResearchTree() {
    const float x = e.button.x, y = e.button.y;
    const TreeLayout L = layoutTree(winW, winH, craftUi.scroll);
    if (dismissAt(L.box, L.close, x, y)) {
        craftUi = CraftUi{};
        playSfx(Sfx::UiBack);
        return true;
    }
    if (pressListBar(L.bar, x, y, [this](float top) {
            const TreeLayout M = layoutTree(winW, winH, craftUi.scroll);
            craftUi.scroll = rowBarFirst(M.bar, M.rows, std::max(1, (int)((M.area.h - 30.0f) / M.rowH)), top);
        })) return true;
    for (int i = 0; i < (int)researchNodes().size(); ++i) {
        float cx = 0.0f, cy = 0.0f;
        if (!nodeSpot(L, i, craftUi.scroll, cx, cy)) continue;
        if ((x - cx) * (x - cx) + (y - cy) * (y - cy) > L.radius * L.radius * 1.3f) continue;
        if (nodeDone(world, FACTION_PLAYER, i)) return true;
        if (!nodeOpen(world, FACTION_PLAYER, i)) refuse(lang("MISC_RESEARCH_NEEDS_FIRST"));
        else if (!researchNode(world, FACTION_PLAYER, i)) refuse(langf("MISC_RESEARCH_TOO_FEW", { std::to_string(researchNodes()[(size_t)i].widgets) }));
        return true;
    }
    return true;
}

void App::drawResearchTree() {
    const TreeLayout L = layoutTree(winW, winH, craftUi.scroll);
    const float s = uiScaleFor((float)winH);
    const float textH = renderer.listTextHeight("Ag");
    const RGBA white = theme::TEXT, gold = theme::GOLD, dim = theme::TEXT_DIM, green = theme::OK_TEXT;
    renderer.drawWindowFrame(L.box, L.title, L.close, lang("UILABEL_RESEARCH_TITLE"));
    const int held = widgetsHeld(world, FACTION_PLAYER);
    const int total = (int)researchNodes().size();
    int done = 0;
    for (int i = 0; i < total; ++i) done += nodeDone(world, FACTION_PLAYER, i) ? 1 : 0;
    renderer.drawTextIn(L.header, langf("UILABEL_RESEARCH_WIDGETS", { std::to_string(held) }), green);
    // How much of the tree is done
    renderer.drawRoundedRect(L.progress, L.progress.h * 0.5f, RGBA{ 0.0f, 0.0f, 0.0f, 0.45f });
    if (done > 0) {
        Rect fill = L.progress;
        fill.w *= (float)done / (float)std::max(1, total);
        renderer.drawRoundedRect(fill, fill.h * 0.5f, RGBA{ 0.86f, 0.68f, 0.25f, 0.95f });
    }
    renderer.drawTextIn(L.progress, langf("UILABEL_RESEARCH_PROGRESS", { std::to_string(done), std::to_string(total) }), white, Renderer::TextAlign::Center);
    drawListBar(L.bar);
    // The branch names over their columns, and faint lines between the columns
    const auto& br = researchBranches();
    for (size_t c = 0; c < br.size(); ++c) {
        const Rect head{ L.area.x + L.colW * (float)c, L.area.y, L.colW, 24.0f * s };
        std::string upper = br[c];
        for (char& ch : upper) ch = (char)std::toupper((unsigned char)ch);
        renderer.drawTextIn(head, lang("RESEARCH_BRANCH_" + upper), gold, Renderer::TextAlign::Center);
        if (c > 0) renderer.drawLine2D(head.x, L.area.y + 4.0f * s, head.x, L.area.y + L.area.h - 4.0f * s, 1.0f, RGBA{ 1.0f, 1.0f, 1.0f, 0.08f });
    }
    // The lines from each node to those it needs: gold once the one needed is done
    for (int i = 0; i < total; ++i) {
        float cx = 0.0f, cy = 0.0f;
        if (!nodeSpot(L, i, craftUi.scroll, cx, cy)) continue;
        for (int n : researchNodes()[(size_t)i].needs) {
            float nx = 0.0f, ny = 0.0f;
            if (!nodeSpot(L, n, craftUi.scroll, nx, ny)) ny = L.area.y + 24.0f * s;
            const bool lit = nodeDone(world, FACTION_PLAYER, n);
            const float drop = L.radius + 34.0f * s;   // below the needed node's name and cost
            renderer.drawLine2D(nx, std::min(ny + drop, cy - L.radius), nx, cy - L.radius - 8.0f * s, lit ? 3.0f : 2.0f,
                                lit ? RGBA{ 0.86f, 0.68f, 0.25f, 0.9f } : RGBA{ 0.6f, 0.6f, 0.6f, 0.45f });
            renderer.drawLine2D(nx, cy - L.radius - 8.0f * s, cx, cy - L.radius - 8.0f * s, lit ? 3.0f : 2.0f,
                                lit ? RGBA{ 0.86f, 0.68f, 0.25f, 0.9f } : RGBA{ 0.6f, 0.6f, 0.6f, 0.45f });
            renderer.drawLine2D(cx, cy - L.radius - 8.0f * s, cx, cy - L.radius, lit ? 3.0f : 2.0f,
                                lit ? RGBA{ 0.86f, 0.68f, 0.25f, 0.9f } : RGBA{ 0.6f, 0.6f, 0.6f, 0.45f });
        }
    }
    // The nodes: gold when done, glowing green when it can be bought now, plain when open but too dear, dim when locked
    for (int i = 0; i < total; ++i) {
        float cx = 0.0f, cy = 0.0f;
        if (!nodeSpot(L, i, craftUi.scroll, cx, cy)) continue;
        const ResearchNode& n = researchNodes()[(size_t)i];
        const bool isDone = nodeDone(world, FACTION_PLAYER, i), open = nodeOpen(world, FACTION_PLAYER, i);
        const bool afford = !isDone && open && held >= n.widgets;
        const bool hot = (mouseX - cx) * (mouseX - cx) + (mouseY - cy) * (mouseY - cy) <= L.radius * L.radius * 1.3f;
        const float r = L.radius;
        if (afford) renderer.uiRing(cx, cy, r + 7.0f * s, r + 2.0f * s, RGBA{ 0.45f, 0.95f, 0.45f, 0.35f + 0.25f * (float)std::sin(SDL_GetTicks() * 0.005) });
        renderer.uiRing(cx, cy, r, 0.0f, isDone ? RGBA{ 0.30f, 0.24f, 0.10f, 0.95f } : RGBA{ 0.08f, 0.08f, 0.10f, 0.92f });
        renderer.uiItemPicture(cx, cy, n.icon, isDone || open ? 1.0f : 0.35f);
        const RGBA rim = isDone ? RGBA{ 0.95f, 0.78f, 0.30f, 1.0f } : afford ? RGBA{ 0.45f, 0.95f, 0.45f, 1.0f } : open ? RGBA{ 0.85f, 0.85f, 0.85f, 0.9f }
                                                                                                                  : RGBA{ 0.45f, 0.45f, 0.45f, 0.8f };
        renderer.uiRing(cx, cy, r + (hot ? 2.5f : 1.5f) * s, r - 1.5f * s, rim);
        int side = 0;   // nodes sharing its row in its branch: each name gets its own share of the column
        for (const ResearchNode& m : researchNodes()) side += m.branch == n.branch && m.depth == n.depth ? 1 : 0;
        const float slot = L.colW / (float)std::max(1, side);
        const Rect nameR{ cx - slot * 0.5f + 3.0f * s, cy + r + 4.0f * s, slot - 6.0f * s, textH };
        const std::string name = researchNodeName(i);
        const std::string fitted = renderer.fitListText(name, nameR.w);
        renderer.drawListText(fitted, cx - renderer.listTextWidth(fitted) * 0.5f, nameR.y, isDone ? gold : open ? white : dim);
        const std::string cost = isDone ? lang("UILABEL_RESEARCH_KNOWN") : langf("UILABEL_RESEARCH_COST", { std::to_string(n.widgets) });
        renderer.drawListText(cost, cx - renderer.listTextWidth(cost) * 0.5f, nameR.y + textH + 2.0f * s, isDone ? green : afford ? green : open ? theme::BAD : dim);
        if (hot) {
            // Its description, what it unlocks and what it needs
            std::string tip = name + ": " + researchNodeDesc(i) + "  " + lang("UILABEL_RESEARCH_UNLOCKS") + " ";
            for (size_t k = 0; k < n.recipes.size(); ++k) tip += (k ? ", " : "") + recipeName(recipes()[(size_t)n.recipes[k]]);
            if (!n.needs.empty()) {
                tip += ".  " + lang("UILABEL_RESEARCH_NEEDS") + " ";
                for (size_t k = 0; k < n.needs.size(); ++k) tip += (k ? ", " : "") + researchNodeName(n.needs[k]);
            }
            renderer.noteTip(tip, Rect{ cx - r, cy - r, 2.0f * r, 2.0f * r });
        }
    }
    float y = L.help.y;
    for (const std::string& line : renderer.wrapListText(lang("UILABEL_RESEARCH_HELP"), L.help.w)) {
        if (y + textH > L.help.y + L.help.h + 2.0f) break;
        renderer.drawListText(line, L.help.x, y, dim);
        y += textH + 2.0f;
    }
}
// The recipes the window lists, as places in recipes(): for Research every recipe that costs Gizmos, grouped by the
// prop it is made at; for a Crafting Order those of its prop that your faction knows
std::vector<int> App::craftRows() {
    std::vector<int> out;
    const std::vector<Recipe>& all = recipes();
    const Prop* p = world.get<Prop>(craftUi.prop);
    if (!p) return out;
    for (int i = 0; i < (int)all.size(); ++i) {
        if (craftUi.research) {
            if (all[(size_t)i].gizmos > 0) out.push_back(i);
        } else if (all[(size_t)i].station == p->kind && recipeUnlocked(world, FACTION_PLAYER, i)) {
            out.push_back(i);
        }
    }
    if (craftUi.research) {
        std::stable_sort(out.begin(), out.end(), [&](int a, int b) { return idx(all[(size_t)a].station) < idx(all[(size_t)b].station); });
    }
    return out;
}

void App::openCraftWindow(ObjectId prop, bool research) {
    craftUi = CraftUi{};
    craftUi.open = true;
    craftUi.prop = prop;
    craftUi.research = research;
    session.contextMenu.open = false;
    itemMenu.open = false;
    playSfx(Sfx::UiMenuOpen);
}

bool App::pressOnCraftWindow() {
    if (screen != Screen::Playing || !craftUi.open) return false;
    if (!world.has<Prop>(craftUi.prop)) {
        craftUi = CraftUi{};
        return false;
    }
    if (e.button.button != SDL_BUTTON_LEFT) return true;
    if (craftUi.research) return pressOnResearchTree();
    const float x = e.button.x, y = e.button.y;
    const std::vector<int> rows = craftRows();
    const CraftLayout L = layoutCraft(winW, winH, craftUi.research, (int)rows.size(), craftUi.scroll);
    if (dismissAt(L.box, L.close, x, y)) {
        craftUi = CraftUi{};
        playSfx(Sfx::UiBack);
        return true;
    }
    craftUi.scroll = std::clamp(craftUi.scroll, 0, std::max(0, (int)rows.size() - (int)L.rows.size()));
    if (pressListBar(L.bar, x, y, [this](float top) {
            const int n = (int)craftRows().size();
            const CraftLayout M = layoutCraft(winW, winH, craftUi.research, n, craftUi.scroll);
            craftUi.scroll = rowBarFirst(M.bar, n, (int)M.rows.size(), top);
        })) return true;
    const CraftOrder order = world.has<CraftOrder>(craftUi.prop) ? *world.get<CraftOrder>(craftUi.prop) : CraftOrder{};
    if (!craftUi.research) {
        const int step = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0 ? 10 : 1;
        if (L.keepDown.contains(x, y) || L.keepUp.contains(x, y)) {
            const int keep = std::clamp(order.keep + (L.keepUp.contains(x, y) ? step : -step), 0, 999);
            world.add(craftUi.prop, CraftOrder{ order.recipe, keep });
            playSfx(keep != order.keep ? Sfx::UiClick : Sfx::UiError);
            return true;
        }
    }
    for (size_t i = 0; i < L.rows.size() && (size_t)craftUi.scroll + i < rows.size(); ++i) {
        if (!L.rows[i].contains(x, y)) continue;
        const int recipe = rows[(size_t)craftUi.scroll + i];
        if (craftUi.research) {
            if (!L.buttons[i].contains(x, y)) return true;
            if (researchRecipe(world, craftUi.prop, recipe, FACTION_PLAYER)) playSfx(Sfx::UiClick);
            else playSfx(Sfx::UiError);
        } else {
            // One at a time: picking the one picked already puts it down
            setCraftOrder(world, craftUi.prop, order.recipe == recipe ? -1 : recipe, order.keep);
            playSfx(Sfx::UiSelect);
        }
        return true;
    }
    return true;
}

void App::scrollCraftWindow(float notches) {
    if (craftUi.research) {
        const TreeLayout L = layoutTree(winW, winH, craftUi.scroll);
        craftUi.scroll = std::clamp(craftUi.scroll - (int)notches, 0, std::max(0, L.rows - 1));
        return;
    }
    const int count = (int)craftRows().size();
    const CraftLayout L = layoutCraft(winW, winH, craftUi.research, count, craftUi.scroll);
    const int most = std::max(0, count - (int)L.rows.size());
    craftUi.scroll = std::clamp(craftUi.scroll - (int)notches * 2, 0, most);
}

void App::drawCraftWindow() {
    if (screen != Screen::Playing || !craftUi.open) return;
    const Prop* p = world.get<Prop>(craftUi.prop);
    if (!p) {
        craftUi = CraftUi{};
        return;
    }
    if (craftUi.research) {
        drawResearchTree();
        return;
    }
    const std::vector<int> rows = craftRows();
    const CraftLayout L = layoutCraft(winW, winH, craftUi.research, (int)rows.size(), craftUi.scroll);
    const float s = uiScaleFor((float)winH);
    const float textH = renderer.listTextHeight("Ag");
    const RGBA white = theme::TEXT, gold = theme::GOLD, dim = theme::TEXT_DIM, green = theme::OK_TEXT;
    renderer.drawWindowFrame(L.box, L.title, L.close,
                             craftUi.research ? lang("UILABEL_RESEARCH_TITLE") : langf("UILABEL_CRAFT_ORDER_TITLE", { lang(propInfo(p->kind).nameKey) }));

    const std::vector<Recipe>& all = recipes();
    craftUi.scroll = std::clamp(craftUi.scroll, 0, std::max(0, (int)rows.size() - (int)L.rows.size()));
    drawListBar(L.bar);
    drawListBar(L.bar);
    const CraftOrder order = world.has<CraftOrder>(craftUi.prop) ? *world.get<CraftOrder>(craftUi.prop) : CraftOrder{};
    const int gizmos = craftUi.research ? gizmosIn(world, craftUi.prop) : 0;

    std::string header;
    if (craftUi.research) header = langf("UILABEL_RESEARCH_GIZMOS", { std::to_string(gizmos) });
    else if (rows.empty()) header = lang("UILABEL_CRAFT_NONE_KNOWN");
    else if (const char* why = craftBlock(world, craftUi.prop)) header = lang(why);
    renderer.drawTextIn(L.header, header, craftUi.research ? green : dim);

    for (size_t i = 0; i < L.rows.size() && (size_t)craftUi.scroll + i < rows.size(); ++i) {
        const int at = rows[(size_t)craftUi.scroll + i];
        const Recipe& r = all[(size_t)at];
        const Rect& row = L.rows[i];
        const Rect& btn = L.buttons[i];
        const bool hot = row.contains(mouseX, mouseY);
        const bool known = recipeUnlocked(world, FACTION_PLAYER, at);
        const bool picked = !craftUi.research && order.recipe == at;
        renderer.drawRow(row, hot, picked);
        std::string text = recipeName(r);
        if (craftUi.research) text = lang(propInfo(r.station).nameKey) + ": " + text;
        text += "  -  " + langf("UILABEL_CRAFT_TAKES", { recipeInputsText(r) });
        float right = btn.x - 8.0f * s;
        if (craftUi.research && !known) {
            const std::string cost = langf("UILABEL_RESEARCH_COST", { std::to_string(r.gizmos) });
            const float cw = renderer.listTextWidth(cost);
            renderer.drawListText(cost, right - cw, row.y + (row.h - textH) * 0.5f, gizmos >= r.gizmos ? green : theme::BAD);
            right -= cw + 10.0f * s;
        }
        const std::string shown = renderer.fitListText(text, right - (row.x + 8.0f * s));
        renderer.drawListText(shown, row.x + 8.0f * s, row.y + (row.h - textH) * 0.5f, picked || (craftUi.research && known) ? gold : white);
        if (shown != text && hot) renderer.noteTip(text, row);
        if (craftUi.research) {
            if (known) renderer.drawTextIn(btn, lang("UILABEL_RESEARCH_KNOWN"), green, Renderer::TextAlign::Left, 6.0f * s);
            else renderer.drawButton(btn, lang("UILABEL_RESEARCH_UNLOCK"), gizmos >= r.gizmos);
        } else {
            renderer.drawButton(btn, lang(picked ? "UILABEL_CRAFT_PICKED" : "UILABEL_CRAFT_PICK"), true, hot);
        }
    }

    if (!craftUi.research) {
        renderer.drawTextIn(L.keepLabel, lang("UILABEL_CRAFT_KEEP"), white);
        renderer.drawButton(L.keepDown, "-", order.keep > 0);
        renderer.drawField(L.keepBox, false);
        renderer.drawTextIn(L.keepBox, order.keep > 0 ? std::to_string(order.keep) : std::string(lang("UILABEL_CRAFT_KEEP_OFF")), gold,
                            Renderer::TextAlign::Center);
        renderer.drawButton(L.keepUp, "+", order.keep < 999);
        if (order.recipe >= 0 && order.recipe < (int)all.size()) {
            const int have = factionStock(world, FACTION_PLAYER, all[(size_t)order.recipe].item);
            renderer.drawTextIn(L.stock, langf("UILABEL_CRAFT_STOCK", { std::to_string(have) }), order.keep > 0 && have < order.keep ? green : dim);
        }
    }
    float y = L.help.y;
    for (const std::string& line : renderer.wrapListText(lang(craftUi.research ? "UILABEL_RESEARCH_HELP" : "UILABEL_CRAFT_ORDER_HELP"), L.help.w)) {
        if (y + textH > L.help.y + L.help.h + 2.0f) break;
        renderer.drawListText(line, L.help.x, y, dim);
        y += textH + 2.0f;
    }
}
