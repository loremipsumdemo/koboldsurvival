#include "diplomats.h"
#include "app.h"
#include "profile.h"
#include "raid_mode.h"

using namespace play;

namespace {
const RGBA LIST_WHITE{ 1.0f, 1.0f, 1.0f, 1.0f };
const RGBA LIST_GRAY{ 0.68f, 0.60f, 0.54f, 1.0f };
const RGBA LIST_HOVER{ 0.961f, 0.788f, 0.459f, 1.0f };
const RGBA LIST_HINT{ 0.957f, 0.902f, 0.796f, 1.0f };
const RGBA LIST_MARKED{ 1.0f, 0.62f, 0.62f, 1.0f };

void drawListHeaders(Renderer& r, const PanelGeometry& g, float s, const std::string& timeLabel, bool byName, bool ascending) {
    const float innerX = g.listX, innerW = g.listW;
    const float y = g.headerY + (g.headerH - r.listTextHeight("Ag")) * 0.5f;
    auto label = [&](const std::string& text, bool active) { return active ? text + (ascending ? "  ^" : "  v") : text; };
    r.drawListText(label(lang("UILABEL_NAME"), byName), innerX + 12.0f * s, y, byName ? LIST_WHITE : LIST_GRAY);
    r.drawListText(lang("UILABEL_TYPE"), innerX + COL_TYPE * innerW, y, LIST_GRAY);
    r.drawListText(label(timeLabel, !byName), innerX + COL_TIME * innerW, y, !byName ? LIST_WHITE : LIST_GRAY);
}

// picked: the row the right side shows, drawn lit like a hovered one
void drawListRow(Renderer& r, const Rect& rect, bool hot, bool picked, float s, const std::string& name, const std::string& type,
                 RGBA typeTint, const std::string& time) {
    r.drawButton(rect, "", true, hot || picked);
    if (picked) r.drawRect(Rect{ rect.x, rect.y, 4.0f * s, rect.h }, theme::GOLD);
    const float y = rect.y + (rect.h - r.listTextHeight("Ag")) * 0.5f;
    const RGBA tint = hot || picked ? LIST_HOVER : LIST_WHITE;
    // Each column starts where its header does, unless the one after it needs the room: the time keeps to the row's right edge,
    // the type moves left of the time, and the name is cut short (its whole self shown when pointed at) before the type
    const float pad = 12.0f * s, gap = 10.0f * s, right = rect.x + rect.w - 8.0f * s;
    const float nameX = rect.x + pad;
    const float typeW = r.listTextWidth(type);
    std::string timeShown = time;
    float timeX = std::min(rect.x + COL_TIME * rect.w, right - r.listTextWidth(time));
    if (timeX < nameX + typeW + 2.0f * gap) {   // a very narrow row: the time takes what is left after the type
        timeX = nameX + typeW + 2.0f * gap;
        timeShown = r.fitListText(time, std::max(0.0f, right - timeX));
    }
    const float typeX = std::min(rect.x + COL_TYPE * rect.w, timeX - gap - typeW);
    r.drawListText(r.fitListTextTip(name, std::max(0.0f, typeX - gap - nameX), rect), nameX, y, tint);
    r.drawListText(type, typeX, y, typeTint);
    r.drawListText(timeShown, timeX, y, tint);
}

// "2026-11-09 14:05", for the details beside the list
std::string savedAtText(long long ms) {
    std::time_t t = (std::time_t)(ms / 1000);
    std::tm tmv{};
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    char out[32];
    std::strftime(out, sizeof(out), "%Y-%m-%d %H:%M", &tmv);
    return out;
}
}

// The right side of the save panel: the picture, the name again, and the details. Saving shows the game (or level) as
// it is now; loading shows the picked save.
void App::drawPanelSide(const PanelGeometry& g) {
    const float s = uiScaleFor(winH);
    const Rect& p = g.preview;
    const int i = pickedIndex();
    const SaveSummary* picked = i >= 0 ? &saves[(size_t)i] : nullptr;
    // Saving under a name that a save already has overwrites it: its picture and details are shown, so you know what you are replacing
    const SaveSummary* overwrite = nullptr;
    if (panelSaveMode && !panelLevels) {
        const std::string typed = trimmedName(saveName);
        if (picked && picked->name == typed) {
            overwrite = picked;
        } else {
            for (const SaveSummary& sv : saves) {
                if (!typed.empty() && sv.name == typed) overwrite = &sv;
            }
        }
    }
    const bool live = panelSaveMode && !overwrite;   // the world as it is now, for a new name
    if (overwrite) picked = overwrite;
    renderer.drawRect(p, theme::WELL);
    bool shown = false;
    if (live) shown = renderer.previewFromGrab();
    else if (picked) shown = renderer.previewFromFile(savePreviewPath(picked->path));
    const float inset = 2.0f * s;
    if (shown) {
        renderer.drawSavePreview(Rect{ p.x + inset, p.y + inset, p.w - 2.0f * inset, p.h - 2.0f * inset });
    } else {
        const char* key = live || picked ? "UILABEL_SAVE_NO_PICTURE" : panelLevels ? "UILABEL_LEVEL_PICK" : "UILABEL_SAVE_PICK";
        const std::string text = renderer.fitListText(lang(key), p.w - 16.0f * s);
        renderer.drawListText(text, p.x + (p.w - renderer.listTextWidth(text)) * 0.5f,
                              p.y + (p.h - renderer.listTextHeight("Ag")) * 0.5f, LIST_GRAY);
    }
    if (!live && !picked) return;

    float y = g.detailsY;
    const float lineH = renderer.listTextHeight("Ag") + 8.0f * s;
    const auto line = [&](const std::string& text, RGBA tint) {
        renderer.drawListText(renderer.fitListText(text, g.detailsW), p.x, y, tint);
        y += lineH;
    };
    const auto clockLines = [&](double clock) {
        if (clock < 0.0) return;
        line(langf("UILABEL_SAVE_IN_GAME", { formatDate(clock), formatTime(clock) }), LIST_WHITE);
        line(langf("UILABEL_DAYS_PASSED", { std::to_string(dayIndexOf(clock)) }), LIST_WHITE);
    };
    const auto countLines = [&](int entities, int props, int items, bool spawn) {
        line(langf("UILABEL_EDITOR_COUNTS", { std::to_string(entities), std::to_string(props), std::to_string(items) }), LIST_WHITE);
        line(lang(spawn ? "UILABEL_LEVEL_SPAWN_SET" : "UILABEL_LEVEL_SPAWN_UNSET"), LIST_GRAY);
    };

    if (live) {
        const std::string name = trimmedName(saveName);
        line(name.empty() ? lang("UILABEL_SAVE_TYPE_NAME") : name, name.empty() ? LIST_GRAY : theme::GOLD);
        line(langf("UILABEL_SAVE_MAP", { currentMap.name }), LIST_WHITE);
        if (panelLevels) {
            countLines((int)world.count<Entity>(), (int)world.count<Prop>(), (int)world.count<GroundItem>(), world.resource<LevelInfo>().spawnSet);
        } else {
            clockLines(gs.clockSeconds);
        }
        return;
    }
    line(picked->name, theme::GOLD);
    line(langf("UILABEL_SAVE_MAP", { picked->mapName.empty() ? picked->mapStem : picked->mapName }), LIST_WHITE);
    if (panelLevels) {
        if (pickedLevel) {
            int entities = 0, props = 0, items = 0;
            for (const LevelObject& o : pickedLevel->objects) {
                if (o.type == LevelObject::Type::Prop) ++props;
                else if (o.type == LevelObject::Type::Item) ++items;
                else ++entities;
            }
            countLines(entities, props, items, pickedLevel->hasSpawn);
        }
    } else {
        clockLines(picked->clock);
        line(lang(picked->autosave ? "UILABEL_AUTOSAVE" : "UILABEL_MANUAL_SAVE"), picked->autosave ? LIST_MARKED : LIST_WHITE);
    }
    line(langf("UILABEL_SAVE_SAVED_AT", { savedAtText(picked->timestamp) }), LIST_GRAY);
}

void App::drawScreenButtons(const std::vector<Button>& buttons) {
    for (const Button& b : buttons) {
        renderer.drawButton(b.rect, b.label, b.enabled);
    }
}

void App::drawMenuItems(Screen which, const std::vector<Button>& buttons) {
    if (menuScreen != which) {
        menuScreen = which;
        menuSel = -1;
        for (size_t i = 0; i < buttons.size(); ++i) {
            if (buttons[i].enabled) { menuSel = (int)i; break; }
        }
    }
    const bool moved = mouseX != menuMouseX || mouseY != menuMouseY;
    menuMouseX = mouseX;
    menuMouseY = mouseY;
    for (size_t i = 0; i < buttons.size(); ++i) {
        if (moved && buttons[i].enabled && buttons[i].rect.contains(mouseX, mouseY)) menuSel = (int)i;
    }
    // Every item is there at once, drawn as the game's buttons are
    for (size_t i = 0; i < buttons.size(); ++i) {
        const Button& b = buttons[i];
        const std::string sub = b.action == Action::Language ? languageDisplayName() : std::string();
        renderer.drawMenuItem(b.rect, b.label, sub, (int)i == menuSel && b.enabled, b.enabled);
    }
}

void App::dimScreen(float alpha) {
    renderer.drawRect(Rect{ 0.0f, 0.0f, (float)winW, (float)winH }, RGBA{ 0.0f, 0.0f, 0.0f, alpha });
}

void App::drawMenuBackdrop() {
    renderer.drawTitleBackground();
    dimScreen(0.45f);
}

void App::drawTitleScreen() {
    renderer.beginUi(winW, winH);
    renderer.drawTitleBackground();
    {
        const TitleLayout tl = layoutTitle(winW, winH);
        renderer.drawTitleHeader(tl, lang("GAME_TITLE_FIRST"), lang("GAME_TITLE_SECOND"),
                                 messageOfTheDay());
        drawMenuItems(Screen::Title, layoutButtons(Screen::Title, winW, winH, saves));
        renderer.drawTitleFooter(tl.footer, BUILD_STAMP, std::string());
    }
    renderer.endUi();
}

void App::drawSettingsScreen() {
    renderer.beginUi(winW, winH);
    drawMenuBackdrop();
    const std::vector<RowSpec> rows = settingsRows(settingsUi.tab, settings, displayInfo);
    drawSettingsMenu(renderer, layoutSettings(winW, winH, rows, settingsUi), rows, settingsUi, mouseX, mouseY);
    renderer.endUi();
}

void App::drawScenarioScreen() {
    const float s = uiScaleFor(winH);
    const ScenarioLayout sl = layoutScenario(winW, winH, (int)scenarioList.size(), scenarioScroll);
    scenarioScroll = sl.first;
    const RGBA white{ 1.0f, 1.0f, 1.0f, 1.0f };
    const RGBA gray{ 0.80f, 0.72f, 0.64f, 1.0f };
    const RGBA accent{ 1.0f, 0.78f, 0.30f, 1.0f };
    renderer.beginUi(winW, winH);
    drawMenuBackdrop();
    renderer.drawThemedPanel(sl.box);
    renderer.drawListText(lang("UILABEL_SCENARIO"), sl.heading.x, sl.heading.y, gray);
    const std::string name = scenarioTitle(pickedScenario());
    renderer.drawUiTextInBox(name, Rect{ sl.name.x, sl.name.y, sl.name.w, sl.name.h }, accent);
    // The description: as many lines as its box holds; a longer one scrolls with the wheel over it, with a bar at its side
    const float lh = renderer.listTextHeight("Ag");
    if (scenarioDescFor != scenarioPick) {
        scenarioDescFor = scenarioPick;
        scenarioDescScroll = 0;
    }
    const float barW = 6.0f * s;
    std::vector<std::string> about = renderer.wrapListText(scenarioAbout(pickedScenario()), sl.desc.w);
    const int fit = std::max(1, (int)((sl.desc.h + 0.5f) / lh));
    if ((int)about.size() > fit) about = renderer.wrapListText(scenarioAbout(pickedScenario()), sl.desc.w - barW - 6.0f * s);
    const int most = std::max(0, (int)about.size() - fit);
    scenarioDescScroll = std::clamp(scenarioDescScroll, 0, most);
    float ty = sl.desc.y;
    for (int k = scenarioDescScroll; k < (int)about.size() && k < scenarioDescScroll + fit; ++k, ty += lh) {
        renderer.drawListText(about[(size_t)k], sl.desc.x, ty, white);
    }
    if (most > 0) {
        const Rect track{ sl.desc.x + sl.desc.w - barW, sl.desc.y, barW, (float)fit * lh };
        const float thumbH = std::max(12.0f * s, track.h * (float)fit / (float)about.size());
        const Rect thumb{ track.x, track.y + (track.h - thumbH) * (float)scenarioDescScroll / (float)most, barW, thumbH };
        renderer.drawScrollBar(track, thumb, renderer.mouseOver(track));
    }
    renderer.drawRect(Rect{ sl.list.x, sl.list.y - 8.0f * s, sl.list.w, 1.0f * s }, RGBA{ 0.588f, 0.196f, 0.259f, 1.0f });
    for (size_t i = 0; i < sl.rows.size(); ++i) {
        const int id = sl.first + (int)i;
        const Rect& r = sl.rows[i];
        renderer.drawButton(r, renderer.fitListText(scenarioTitle(scenarioList[(size_t)id]), r.w - 20.0f * s), true);
        if (id == scenarioPick) {
            renderer.drawRect(Rect{ r.x, r.y, 5.0f * s, r.h }, accent);
            renderer.drawRect(Rect{ r.x, r.y, r.w, 2.0f * s }, accent);
            renderer.drawRect(Rect{ r.x, r.y + r.h - 2.0f * s, r.w, 2.0f * s }, accent);
            renderer.drawRect(Rect{ r.x + r.w - 2.0f * s, r.y, 2.0f * s, r.h }, accent);
        }
    }
    drawListBar(sl.bar);
    renderer.drawButton(sl.back, lang("UILABEL_BACK"), true);
    renderer.drawButton(sl.next, lang("UILABEL_CONTINUE"), true);
    renderer.endUi();
}

void App::drawPartyScreen() {
    const std::vector<DropEntry> drop = dropdownEntries(party, partyUi);
    renderer.beginUi(winW, winH);
    drawMenuBackdrop();
    renderer.drawPartySetup(layoutPartySetup(winW, winH, party, partyUi, drop, factionButtonText()), party, partyUi,
                            partyPanels(winW, winH), mouseX, mouseY);
    drawFactionPick();
    renderer.endUi();
}

void App::drawPauseScreen() {
    renderer.setMenuText(false);
    renderer.drawFrame(world, terrain, cam, sel, {}, winW, winH);
    renderer.beginUi(winW, winH);
    dimScreen(0.55f);
    renderer.drawPauseBar(false);
    renderer.setMenuText(true);
    drawMenuItems(Screen::Pause, layoutButtons(Screen::Pause, winW, winH, saves, !world.resource<RaidModeState>().on && !world.resource<DungeonState>().inRun));
    renderer.endUi();
}

void App::drawSavePanel() {
    const float s = uiScaleFor(winH);
    PanelGeometry g = panelGeometry(winW, winH);
    const RGBA white = LIST_WHITE, gray = LIST_GRAY;
    const float cx = g.box.x + g.box.w * 0.5f, listCx = g.listX + g.listW * 0.5f;
    const char* title = panelLevels ? (panelSaveMode ? "UILABEL_SAVE_LEVEL" : "UILABEL_LOAD_LEVEL")
                                    : (panelSaveMode ? "UILABEL_SAVE_GAME" : "UILABEL_LOAD_GAME");

    renderer.beginUi(winW, winH);
    dimScreen(0.25f);
    renderer.drawThemedPanel(g.box);
    renderer.drawUiTextCentered(uiUpper(lang(title)), cx, g.box.y + g.pad, white);

    if (ask != Ask::None) {
        DialogGeometry d = questionGeometry(winW, winH);
        renderer.drawThemedPanel(d.box);
        if (ask == Ask::Overwrite) {
            std::string who = pendingOverwrite ? pendingOverwrite->name : std::string();
            renderer.drawUiTextCentered(langf("MISC_OVERWRITE_Q", { who }),
                                        d.box.x + d.box.w * 0.5f, d.box.y + 36.0f * s, white);
        } else if (ask == Ask::LoadUnsaved) {
            std::string who = pendingLoad ? pendingLoad->name : std::string();
            renderer.drawUiTextCentered(langf("MISC_LOAD_Q", { who }),
                                        d.box.x + d.box.w * 0.5f, d.box.y + 30.0f * s, white);
            renderer.drawUiTextCentered(lang("UILABEL_UNSAVED_WARNING"),
                                        d.box.x + d.box.w * 0.5f, d.box.y + 36.0f * s + 48.0f * s, white);
        } else if (ask == Ask::LeaveUnsaved) {
            renderer.drawUiTextCentered(lang("MISC_LEAVE_Q"), d.box.x + d.box.w * 0.5f, d.box.y + 30.0f * s, white);
            renderer.drawUiTextCentered(lang("UILABEL_UNSAVED_WARNING"),
                                        d.box.x + d.box.w * 0.5f, d.box.y + 36.0f * s + 48.0f * s, white);
        } else {
            const std::string who = pendingDelete ? pendingDelete->name : std::string();
            renderer.drawUiTextCentered(langf("MISC_DELETE_Q", { who }),
                                        d.box.x + d.box.w * 0.5f, d.box.y + 30.0f * s, white);
            renderer.drawUiTextCentered(lang("UILABEL_HOLD_DELETE"),
                                        d.box.x + d.box.w * 0.5f, d.box.y + 36.0f * s + 48.0f * s, white);
        }
        for (const Button& b : layoutPanel(winW, winH, panelSaveMode, ask, saves, listOffset,
                                           panelFrom == Screen::Title, panelCanConfirm())) {
            if (b.action == Action::DeleteHold) {
                const float fill = deleteHolding
                    ? std::min(1.0f, (float)(SDL_GetTicks() - deleteHoldStart) / (float)DELETE_HOLD_MS)
                    : 0.0f;
                renderer.drawHoldButton(b.rect, b.label, fill);
            } else {
                drawScreenButtons({ b });
            }
        }
    } else {
        if (panelSaveMode) {
            renderer.drawRect(g.nameBox, RGBA{ 0.14f, 0.06f, 0.075f, 1.0f });
            float textY = g.nameBox.y + g.nameBox.h * 0.22f;
            bool cursorOn = (SDL_GetTicks() / 500) % 2 == 0;
            renderer.drawUiText(saveName + (cursorOn ? "|" : ""), g.nameBox.x + 12.0f, textY, white);
        } else {
            renderer.drawUiTextCentered(lang(panelLevels ? "UILABEL_CLICK_LEVEL" : "UILABEL_CLICK_SAVE"),
                                        listCx, g.nameBox.y + g.nameBox.h * 0.22f, gray);
        }

        drawListHeaders(renderer, g, s, lang("UILABEL_TIME"), sortKey == SortKey::Name, sortAsc);

        if (saves.empty()) {
            renderer.drawUiTextCentered(lang(panelLevels ? "UILABEL_NO_LEVELS" : "UILABEL_NO_SAVES"), listCx,
                                        g.listTop + g.nameBox.h * 0.22f, gray);
        }
        drawPanelSide(g);

        const RowBar listBar = saveListBar(winW, winH, saves.size(), listOffset);
        if (listBar.on()) renderer.drawScrollBar(listBar.track, listBar.thumb, barDrag.kind == BarDrag::Saves || renderer.mouseOver(listBar.track));

        for (const Button& b : layoutPanel(winW, winH, panelSaveMode, Ask::None, saves, listOffset,
                                           panelFrom == Screen::Title, panelCanConfirm())) {
            const bool isHover = b.rect.contains(mouseX, mouseY);
            if (b.action == Action::LoadSlot) {
                const SaveSummary& sv = saves[b.param];
                const std::string type = panelLevels ? uiUpper(lang("UILABEL_MAP_PICK_LEVELS"))
                                                     : sv.autosave ? lang("UILABEL_AUTO") : lang("UILABEL_MANUAL");
                drawListRow(renderer, b.rect, isHover, sv.path == pickedPath, s, sv.name, type,
                            sv.autosave ? LIST_MARKED : LIST_WHITE, savedAtText(sv.timestamp));
            } else if (b.action == Action::SortName || b.action == Action::SortTime) {
                continue;
            } else if (b.action == Action::DeleteSave) {
                renderer.drawListButton(b.rect, lang("UILABEL_DELETE"), isHover);
            } else {
                renderer.drawButton(b.rect, b.label, b.enabled, isHover);
            }
        }
    }
    renderer.endUi();
}

void App::drawFrameOverlays() {
    renderer.beginUi(winW, winH);
    if (percentPrompt.open) {
        if (percentPrompt.faction) {
            const RuleRow row = (RuleRow)percentPrompt.ruleRow;
            renderer.drawPercentPrompt(layoutPercentPrompt(winW, winH), lang(ruleRowKey(row)), percentPrompt.text,
                                       langf("UILABEL_BEHAVIOR_PROMPT_RANGE", { "0", std::to_string(ruleNumberMax(row)) }),
                                       percentPrompt.error, mouseX, mouseY);
        } else if (screen != Screen::Playing || !world.has<Behaviors>(percentPrompt.unit)) {
            answerPercentPrompt(false);
        } else {
            const char* title = percentPrompt.kind == BehaviorKind::Eat    ? "UILABEL_BEHAVIOR_PROMPT_EAT"
                                : percentPrompt.kind == BehaviorKind::Heal ? "UILABEL_BEHAVIOR_PROMPT_HEAL"
                                                                           : "UILABEL_BEHAVIOR_PROMPT_REST";
            const PercentRange range = percentRange(percentPrompt.kind);
            renderer.drawPercentPrompt(layoutPercentPrompt(winW, winH), lang(title), percentPrompt.text,
                                       langf("UILABEL_BEHAVIOR_PROMPT_RANGE", { std::to_string(range.lo), std::to_string(range.hi) }),
                                       percentPrompt.error, mouseX, mouseY);
        }
    }
    // An F12 picture's notice shows with the menus hidden too (it is how one knows the picture was saved), but never in the next
    // F12 picture
    if (noticeSec > 0.0f && (noticeIsShot ? !(screenshotPending && screenshotByKey) : !menusHidden())) renderer.drawNotice(notice, winW, winH, chatBottom > 0.0f ? chatBottom + 6.0f * uiScaleFor((float)winH) : -1.0f);
    chatBottom = 0.0f;   // drawn again next frame if the chatter still shows
    drawDebugView();   // F4's overlays and menu (app_debug_view.cpp)
    drawConsole();   // over everything
    ++fpsFrames;
    if (const Uint64 at = SDL_GetTicks(); at - fpsSince >= 500) {
        fpsText = std::to_string((int)std::lround(fpsFrames * 1000.0 / (double)(at - fpsSince))) + " FPS";
        // What the graphics card spends on each of the big surfaces, in milliseconds a frame
        if ((settings.showFps || debugFlag(DebugViewFlag::Fps)) && !bench.on && screen == Screen::Playing) {
            const Renderer::PassTimes times = renderer.passTimes();
            char passes[96];
            std::snprintf(passes, sizeof passes, "   ground %.2f  water %.2f  clouds %.2f ms", times.ground, times.water, times.clouds);
            fpsText += passes;
            // What is loaded and in view range (the view distance round the camera), and how many there are in all
            const float range = (float)viewDistanceTiles(settings), range2 = range * range;
            int units = 0, unitsAll = 0, props = 0, propsAll = 0, items = 0, itemsAll = 0;
            auto near = [&](const Transform* t) {
                const float dx = t->x - cam.focusX, dz = t->z - cam.focusZ;
                return dx * dx + dz * dz <= range2;
            };
            for (ObjectId o : world.view<Entity, Transform>()) {
                if (world.has<GroundItem>(o)) continue;
                ++unitsAll;
                if (near(world.get<Transform>(o))) ++units;
            }
            for (ObjectId o : world.view<Prop, Transform>()) {
                ++propsAll;
                if (near(world.get<Transform>(o))) ++props;
            }
            for (ObjectId o : world.view<GroundItem, Transform>()) {
                ++itemsAll;
                if (near(world.get<Transform>(o))) ++items;
            }
            char counts[128];
            std::snprintf(counts, sizeof counts, "   in range / all: units+mobs %d/%d  props %d/%d  items %d/%d", units, unitsAll, props, propsAll, items, itemsAll);
            fpsText += counts;
        }
        fpsSince = at;
        fpsFrames = 0;
    }
    if (statsOnlyNow()) drawRaidStats();
    else if (tests.running && tests.plain && debugRoom.active) drawRaidGraph();
    if ((settings.showFps || debugFlag(DebugViewFlag::Fps)) && !menusHidden()) {
        const float pad = 4.0f, tw = renderer.uiTextWidth(fpsText), th = renderer.uiTextHeight(fpsText);
        const float bx = 6.0f, by = (float)winH - th - 2.0f * pad - 6.0f;
        renderer.drawRect(Rect{ bx, by, tw + 2.0f * pad, th + 2.0f * pad }, RGBA{ 0.0f, 0.0f, 0.0f, 0.85f });
        renderer.drawUiText(fpsText, bx + pad, by + pad, theme::TEXT);
    }
    renderer.endUi();

    if (screenshotPending) {
        screenshotPending = false;
        const std::string saved = saveScreenshot(window, capture.name);
        // F12 always says where its picture went, in every mode and with a control or picture run going. Those runs' own pictures say
        // nothing: they follow one another, and none of them should show the notice of the one before
        if (screenshotByKey) {
            showNotice(saved.empty() ? std::string(lang("MISC_SCREENSHOT_FAILED")) : langf("MISC_SCREENSHOT_SAVED", { "screenshots/" + saved }));
            noticeIsShot = true;
        }
        screenshotByKey = false;
    }
}

void App::render() {
    renderer.setDayMinutes(timeOfDayMinutes(gs.clockSeconds));
    renderer.setGraphicsOptions(settings.clouds, settings.cloudShadows, settings.variedSurfaces);
    renderer.setRenderScale(settings.renderScale);
    renderer.setDetailRange(settings.detailRange);
    renderer.setViewDistance(viewDistanceTiles(settings));
    renderer.setHeldReach((float)streamRadiusFor(viewDistanceTiles(settings)) * (float)CHUNK_TILES);
    // A test drawn plain: the cheapest look, whatever the hour (always noon's light, the theme's defaults, no clouds or grain, units as
    // squares, half the pixels, a short view). Off: the raid tests draw with the player's own graphics settings. Turn it back on for a
    // long series of heavy test runs
    constexpr bool DRAW_TESTS_PLAIN = false;
    const bool plainTest = DRAW_TESTS_PLAIN && tests.running && tests.plain && debugRoom.active;
    renderer.setPlainUnits(plainTest);
    if (plainTest) {
        renderer.setGraphicsOptions(false, false, false);
        renderer.setDayMinutes(12.0f * 60.0f);
        renderer.setRenderScale(50);
        renderer.setDetailRange(40);
        renderer.setViewDistance(96);
        if (!tests.plainThemed) renderer.setMapTheme(MapTheme{});
    }
    tests.plainThemed = plainTest;
    if (bench.on) {
        renderer.setGraphicsOptions(bench.clouds, bench.shadows, bench.varied);
        renderer.setRenderScale(bench.renderScale);
    }
    renderer.setPassTimers(settings.showFps || debugFlag(DebugViewFlag::Fps) || settings.debugLogging || bench.on);
    if (screen != Screen::Title && screen != Screen::Pause) menuScreen = screen;
    renderer.setMenuText(screen != Screen::Playing);
    renderer.hoverFrameStart();
    switch (screen) {
    case Screen::Title: drawTitleScreen(); break;
    case Screen::Settings: drawSettingsScreen(); break;
    case Screen::Playing:
        if (statsOnlyNow()) {
            renderer.beginUi(winW, winH);
            renderer.drawRect(Rect{ 0.0f, 0.0f, (float)winW, (float)winH }, RGBA{ 0.05f, 0.05f, 0.07f, 1.0f });
            renderer.endUi();
        } else {
            drawPlayingScreen();
        }
        break;
    case Screen::MapSelect: drawMapPickScreen(); break;
    case Screen::ScenarioSelect: drawScenarioScreen(); break;
    case Screen::PartySetup: drawPartyScreen(); break;
    case Screen::WorldGen: drawWorldGenScreen(); break;
    case Screen::ScenarioEdit: drawScenarioEditScreen(); break;
    case Screen::DefaultWorldAsk: drawDefaultWorldAsk(); break;
    case Screen::StorySelect: drawStoryScreen(); break;
    case Screen::RaidSelect: drawRaidScreen(); break;
    case Screen::RaidGiveUp: drawRaidGiveUp(); break;
    case Screen::Pause: drawPauseScreen(); break;
    }
    if (panelOpen) drawSavePanel();
    drawFrameOverlays();
}
