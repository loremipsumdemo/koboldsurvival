#include <algorithm>
#include "app.h"
#include "chunk_source.h"
#include "factions.h"
#include "level_file.h"
#include "world_gen.h"

using namespace play;

void LayoutPlanner::start(std::shared_ptr<const ChunkSource> source) {
    stop();
    cancel_ = false;
    {
        std::lock_guard<std::mutex> hold(lock_);
        done_ = false;
        plan_ = LayoutPlan{};
    }
    // A streamed map only has the ground near the camera to hand, so there is nothing to plan from
    if (!source || source->streamed()) return;
    worker_ = std::thread([this, source]() {
        Terrain ground(source);
        LayoutPlan plan = planRandomLayout(ground, false, &cancel_);
        if (cancel_) return;
        std::lock_guard<std::mutex> hold(lock_);
        plan_ = std::move(plan);
        done_ = true;
    });
}

void LayoutPlanner::stop() {
    cancel_ = true;
    if (worker_.joinable()) worker_.join();
}

bool LayoutPlanner::take(LayoutPlan& out) {
    std::lock_guard<std::mutex> hold(lock_);
    if (!done_) return false;
    done_ = false;
    out = plan_;
    return true;
}

// New Game's first page: the map and the level to start on, with a picture of the map and where the level puts things
MapPickLayout layoutMapPick(int W, int H, int maps, int levels, int mapScroll, int levelScroll) {
    const float s = uiScaleFor((float)H);
    const float pad = 20.0f * s, gap = 16.0f * s, head = 26.0f * s, rowH = 30.0f * s, rowGap = 4.0f * s;
    const float btnH = 36.0f * s, btnW = 170.0f * s;
    MapPickLayout L;
    const float boxW = std::min((float)W - 48.0f * s, 1000.0f * s), boxH = (float)H - 64.0f * s;
    L.box = Rect{ std::floor((W - boxW) * 0.5f), 32.0f * s, boxW, boxH };
    L.title = Rect{ L.box.x + pad, L.box.y + pad, boxW - 2.0f * pad, head };
    // Back and Next have short labels, so the three tool buttons between them get the room
    const float navW = 130.0f * s;
    L.back = Rect{ L.box.x + pad, L.box.y + boxH - pad - btnH, navW, btnH };
    L.next = Rect{ L.box.x + boxW - pad - navW, L.back.y, navW, btnH };
    {
        // World Generation and the two editors, side by side in the middle of the row (narrower when the window is)
        const float room = L.next.x - (L.back.x + L.back.w) - 2.0f * gap;
        const float ew = std::max(0.0f, std::min(1.4f * btnW, (room - 2.0f * gap) / 3.0f));
        const float ex = std::floor(L.box.x + (boxW - (3.0f * ew + 2.0f * gap)) * 0.5f);
        L.worldGen = Rect{ ex, L.back.y, ew, btnH };
        L.mapEditor = Rect{ ex + ew + gap, L.back.y, ew, btnH };
        L.levelEditor = Rect{ ex + 2.0f * (ew + gap), L.back.y, ew, btnH };
    }

    const float top = L.title.y + head + 10.0f * s, bottom = L.back.y - gap;
    const float listW = std::min(320.0f * s, boxW * 0.38f);
    const float listX = L.box.x + pad;
    // Maps take the top half of the column and levels the bottom half
    const float half = (bottom - top - gap) * 0.5f;
    // pencils: where a row has a pencil beside it (a map's, that sets its nickname), they are put here
    auto column = [&](float y, float h, int count, int scroll, Rect& heading, std::vector<Rect>& rows, int& first, RowBar& bar,
                      std::vector<Rect>* pencils) {
        heading = Rect{ listX, y, listW, head };
        const float listTop = y + head + 4.0f * s;
        const int visible = std::max(1, (int)std::floor((h - head - 4.0f * s + rowGap) / (rowH + rowGap)));
        first = std::clamp(scroll, 0, std::max(0, count - visible));
        bar = layoutRowBar(listX + listW - 8.0f * s, listTop, visible * (rowH + rowGap) - rowGap, s, count, visible, first);
        for (int i = first; i < count && i < first + visible; ++i) {
            const float rowY = listTop + (i - first) * (rowH + rowGap);
            const float rowW = listW - (bar.on() ? 12.0f * s : 0.0f) - (pencils ? rowH + 4.0f * s : 0.0f);
            rows.push_back(Rect{ listX, rowY, rowW, rowH });
            if (pencils) pencils->push_back(Rect{ listX + rowW + 4.0f * s, rowY, rowH, rowH });
        }
    };
    column(top, half, maps, mapScroll, L.mapsHead, L.mapRows, L.mapFirst, L.mapBar, &L.mapNick);
    column(top + half + gap, half, levels, levelScroll, L.levelsHead, L.levelRows, L.levelFirst, L.levelBar, nullptr);
    L.mapsArea = Rect{ listX, top, listW, half };
    L.levelsArea = Rect{ listX, top + half + gap, listW, half };

    const float px = listX + listW + gap + 8.0f * s, pw = L.box.x + boxW - pad - px;
    // Under the picture: room for the note, which can wrap to three lines (the editors' buttons are below it)
    const float side = std::max(0.0f, std::min(pw, bottom - top - head - 72.0f * s));
    L.previewHead = Rect{ px, top, pw, head };
    L.preview = Rect{ std::floor(px + (pw - side) * 0.5f), top + head + 4.0f * s, side, side };
    L.note = Rect{ px, L.preview.y + side + 4.0f * s, pw, 22.0f * s };
    return L;
}

MapPickLayout App::mapPickLayout() {
    return layoutMapPick(winW, winH, (int)mapPick.maps.size(), (int)mapPick.levels.size(), mapPick.mapScroll, mapPick.levelScroll);
}

void App::openMapPick() {
    mapPick = MapPickUi{};
    mapPick.maps = listMaps();
    pendingLevel.clear();
    screen = Screen::MapSelect;
    if (!mapPick.maps.empty()) pickMap(0);
}

// Leaving the Map Editor or the Level Editor: back to Freeplay's map and level page when the tools were opened from there,
// else to World Generation, on the map that was being edited
void App::editorReturn(const std::string& mapStem, const std::string& level) {
    if (toolsFromFreeplay) freeplayReturn(mapStem, level);
    else openWorldGenOn(mapStem);
}

// Freeplay's map and level page again, with that map picked (and its level, the one the Level Editor saves, if there is one now)
void App::freeplayReturn(const std::string& mapStem, const std::string& level) {
    toolsFromFreeplay = false;
    openMapPick();
    for (size_t i = 0; i < mapPick.maps.size(); ++i) {
        if (mapPick.maps[i].source != MAP_SOURCE_FILE || mapPick.maps[i].stem != mapStem) continue;
        if ((int)i != mapPick.map) pickMap((int)i);
        mapPick.mapScroll = (int)i;
        for (size_t k = 1; k < mapPick.levels.size(); ++k) {
            if (mapPick.levels[k] == (level.empty() ? mapStem : level)) pickLevel((int)k);
        }
        break;
    }
}

void App::pickMap(int i) {
    if (i < 0 || i >= (int)mapPick.maps.size()) return;
    mapPick.map = i;
    pendingMap = mapPick.maps[(size_t)i];
    mapPick.levels = { std::string() };
    for (const std::string& name : listLevelFiles(pendingMap.stem)) mapPick.levels.push_back(name);
    mapPick.levelScroll = 0;
    pickLevel(0);

    // The picture is made away from the frame loop, from the map's own source of ground
    mapPick.previewReady = false;
    std::string err;
    std::shared_ptr<const ChunkSource> source;
    if (pendingMap.source == MAP_SOURCE_FILE) {
        WorldGenSettings settings;
        if (readMapFile(pendingMap.path, settings, err)) source = generatedChunkSource(settings);
    } else {
        source = worldFolderSource(pendingMap.path, err);
    }
    if (!mapPreview) mapPreview = std::make_unique<OverviewBuilder>();
    if (!layoutPlanner) layoutPlanner = std::make_unique<LayoutPlanner>();
    mapPick.planReady = false;
    mapPick.plan = LayoutPlan{};
    layoutPlanner->start(source);
    if (!source) {
        mapPreview->stop();
        return;
    }
    mapPick.previewSize = source->size();
    mapPreview->start(source->size(), [source](int cx, int cz, ChunkData& c) { return source->fill(cx, cz, c); },
                      [source](int px, std::vector<uint8_t>& rgba, const std::atomic<bool>& cancel) { return source->picture(px, rgba, cancel); },
                      true);
}

void App::pickLevel(int i) {
    if (i < 0 || i >= (int)mapPick.levels.size()) return;
    mapPick.level = i;
    pendingLevel = mapPick.levels[(size_t)i];
    mapPick.levelData = LevelData{};
    mapPick.levelRead = false;
    if (pendingLevel.empty()) return;
    std::string err;
    mapPick.levelRead = readLevelFile(levelFilePath(pendingLevel), mapPick.levelData, err);
}

void App::updateMapPick() {
    if (layoutPlanner && layoutPlanner->take(mapPick.plan)) mapPick.planReady = true;
    OverviewPicture pic;
    if (!mapPreview || !mapPreview->take(pic) || pic.px <= 0) return;
    // The overview picture runs the other way from the map (its first row and column are the far edges, which is how the world map draws it).
    // Here it is turned back to the map's own way, as World Generation draws its picture and as the camps and units over it are placed.
    for (size_t a = 0, b = pic.rgba.size() / 4 - 1; a < b; ++a, --b) std::swap_ranges(&pic.rgba[a * 4], &pic.rgba[a * 4] + 4, &pic.rgba[b * 4]);
    renderer.setWorldPreview(pic.px, pic.rgba);
    mapPick.previewExtent = pic.extent();
    mapPick.previewReady = true;
}

bool App::mapPickMouseDown() {
    if (screen != Screen::MapSelect || e.button.button != SDL_BUTTON_LEFT) return false;
    const float mx = e.button.x, my = e.button.y;
    if (nicknameClick(mx, my)) return true;
    const MapPickLayout L = mapPickLayout();
    if (pressListBar(L.mapBar, mx, my, [this](float top) {
            const MapPickLayout M = mapPickLayout();
            mapPick.mapScroll = rowBarFirst(M.mapBar, (int)mapPick.maps.size(), (int)M.mapRows.size(), top);
        })) return true;
    if (pressListBar(L.levelBar, mx, my, [this](float top) {
            const MapPickLayout M = mapPickLayout();
            mapPick.levelScroll = rowBarFirst(M.levelBar, (int)mapPick.levels.size(), (int)M.levelRows.size(), top);
        })) return true;
    for (size_t i = 0; i < L.mapNick.size(); ++i) {
        if (!L.mapNick[i].contains(mx, my)) continue;
        openNickname(mapPick.maps[(size_t)(L.mapFirst + (int)i)].stem);
        return true;
    }
    for (size_t i = 0; i < L.mapRows.size(); ++i) {
        if (!L.mapRows[i].contains(mx, my)) continue;
        if (L.mapFirst + (int)i != mapPick.map) pickMap(L.mapFirst + (int)i);
        playSfx(Sfx::UiClick);
        return true;
    }
    for (size_t i = 0; i < L.levelRows.size(); ++i) {
        if (!L.levelRows[i].contains(mx, my)) continue;
        pickLevel(L.levelFirst + (int)i);
        playSfx(Sfx::UiClick);
        return true;
    }
    if (L.back.contains(mx, my)) {
        if (mapPreview) mapPreview->stop();
        if (layoutPlanner) layoutPlanner->stop();
        performAction(Action::ReturnToTitle, 0);
        return true;
    }
    // The picked map in World Generation, the Map Editor or the Level Editor; leaving any of them comes back here
    const bool editable = !mapPick.maps.empty() && pendingMap.source == MAP_SOURCE_FILE;
    if (L.worldGen.contains(mx, my)) {
        if (mapPreview) mapPreview->stop();
        if (layoutPlanner) layoutPlanner->stop();
        playSfx(Sfx::UiClick);
        toolsFromFreeplay = true;
        if (editable) openWorldGenOn(pendingMap.stem);
        else openWorldGen();
        return true;
    }
    if ((L.mapEditor.contains(mx, my) || L.levelEditor.contains(mx, my)) && editable) {
        if (mapPreview) mapPreview->stop();
        if (layoutPlanner) layoutPlanner->stop();
        playSfx(Sfx::UiClick);
        toolsFromFreeplay = true;
        const std::string stem = pendingMap.stem;
        if (L.mapEditor.contains(mx, my)) fadeOutThen([this, stem] { openMapEditor(stem); });
        else fadeOutThen([this, stem] { openLevelEditor(stem); });
        return true;
    }
    if (L.next.contains(mx, my) && !mapPick.maps.empty()) {
        if (mapPreview) mapPreview->stop();
        if (layoutPlanner) layoutPlanner->stop();
        playSfx(Sfx::UiClick);
        openParty(pendingMap);
        return true;
    }
    return true;
}

void App::mapPickWheel(float x, float y, float notches) {
    const MapPickLayout L = mapPickLayout();
    const int step = notches > 0.0f ? -1 : notches < 0.0f ? 1 : 0;
    if (L.mapsArea.contains(x, y)) mapPick.mapScroll = std::max(0, L.mapFirst + step);
    if (L.levelsArea.contains(x, y)) mapPick.levelScroll = std::max(0, L.levelFirst + step);
}

void App::drawMapPickScreen() {
    const float s = uiScaleFor(winH);
    const MapPickLayout L = mapPickLayout();
    mapPick.mapScroll = L.mapFirst;
    mapPick.levelScroll = L.levelFirst;
    const RGBA white{ 1.0f, 1.0f, 1.0f, 1.0f };
    const RGBA gray{ 0.80f, 0.72f, 0.64f, 1.0f };
    const RGBA accent{ 1.0f, 0.78f, 0.30f, 1.0f };
    renderer.beginUi(winW, winH);
    drawMenuBackdrop();
    renderer.drawThemedPanel(L.box);
    renderer.drawListText(lang("UILABEL_MAP_PICK_TITLE"), L.title.x, L.title.y, accent);
    renderer.drawListText(lang("UILABEL_MAP_PICK_MAPS"), L.mapsHead.x, L.mapsHead.y, gray);
    for (size_t i = 0; i < L.mapRows.size(); ++i) {
        const int at = L.mapFirst + (int)i;
        const bool picked = at == mapPick.map;
        const Rect& r = L.mapRows[i];
        renderer.drawToggleButton(r, mapPick.maps[(size_t)at].name, picked);
        // The pencil that sets this map's nickname
        const Rect& pencil = L.mapNick[i];
        const bool hot = !nicknameUi.open && renderer.mouseOver(pencil);
        renderer.drawButtonPlate(pencil, true, hot, 3.0f * s, hot);
        drawPencil(pencil);
        if (!nicknameUi.open) renderer.noteTip(lang("UILABEL_MAP_NICKNAME_TIP"), pencil);
    }
    drawListBar(L.mapBar);
    drawListBar(L.levelBar);
    renderer.drawListText(lang("UILABEL_MAP_PICK_LEVELS"), L.levelsHead.x, L.levelsHead.y, gray);
    for (size_t i = 0; i < L.levelRows.size(); ++i) {
        const int at = L.levelFirst + (int)i;
        const bool picked = at == mapPick.level;
        const Rect& r = L.levelRows[i];
        const std::string& name = mapPick.levels[(size_t)at];
        renderer.drawToggleButton(r, (name.empty() ? lang("UILABEL_LEVEL_RANDOM") : name), picked);
    }

    renderer.drawListText(lang("UILABEL_GEN_PREVIEW"), L.previewHead.x, L.previewHead.y, gray);
    renderer.drawRect(L.preview, RGBA{ 0.0f, 0.0f, 0.0f, 0.35f });
    const float th = renderer.listTextHeight("Ag");
    if (!mapPick.previewReady) {
        const std::string wait = lang("UILABEL_MAP_PICK_LOADING");
        renderer.drawListText(wait, L.preview.x + (L.preview.w - renderer.listTextWidth(wait)) * 0.5f, L.preview.y + (L.preview.h - th) * 0.5f, gray);
    } else {
        renderer.drawWorldPreview(L.preview);
        // What the level places, over the picture: your units, other units, mobs, props, and where you start
        const float k = L.preview.w / std::max(1.0f, mapPick.previewExtent);
        auto dot = [&](float x, float z, float side, RGBA c) {
            const float sx = L.preview.x + x * k, sy = L.preview.y + z * k;
            if (sx < L.preview.x || sy < L.preview.y || sx > L.preview.x + L.preview.w || sy > L.preview.y + L.preview.h) return;
            renderer.drawRect(Rect{ sx - side * 0.5f - 1.0f, sy - side * 0.5f - 1.0f, side + 2.0f, side + 2.0f }, RGBA{ 0.0f, 0.0f, 0.0f, 0.8f });
            renderer.drawRect(Rect{ sx - side * 0.5f, sy - side * 0.5f, side, side }, c);
        };
        if (mapPick.levelRead) {
            const float d = std::max(3.0f, 4.0f * s);
            for (const LevelObject& o : mapPick.levelData.objects) {
                if (o.type == LevelObject::Type::Prop) dot(o.x, o.z, d * 0.8f, RGBA{ 0.70f, 0.45f, 0.95f, 1.0f });
            }
            for (const LevelObject& o : mapPick.levelData.objects) {
                if (o.type == LevelObject::Type::Mob) dot(o.x, o.z, d, RGBA{ 0.75f, 0.75f, 0.75f, 1.0f });
                if (o.type == LevelObject::Type::Unit) {
                    dot(o.x, o.z, d, o.kind == FACTION_PLAYER ? RGBA{ 0.3f, 1.0f, 0.3f, 1.0f } : RGBA{ 1.0f, 0.4f, 0.3f, 1.0f });
                }
            }
            if (mapPick.levelData.hasSpawn) dot(mapPick.levelData.spawnX, mapPick.levelData.spawnZ, 9.0f * s, accent);
        }
        // A random set-up: each faction's camp, with the room it has round it, and where you start
        if (pendingLevel.empty() && mapPick.planReady) {
            for (const CampPlan& c : mapPick.plan.camps) {
                const FactionColor fc = factionColor(c.faction);
                const float side = std::max(6.0f, 2.0f * CAMP_ROOM * k);
                const float sx = L.preview.x + c.x * k, sy = L.preview.y + c.z * k;
                renderer.drawRect(Rect{ sx - side * 0.5f, sy - side * 0.5f, side, side }, RGBA{ fc.r, fc.g, fc.b, c.roomy ? 0.35f : 0.18f });
                dot(c.x, c.z, std::max(4.0f, 6.0f * s), RGBA{ fc.r, fc.g, fc.b, 1.0f });
            }
        }
    }
    const std::string note = pendingLevel.empty() ? (mapPick.planReady ? lang("UILABEL_MAP_PICK_CAMPS_NOTE") : lang("UILABEL_MAP_PICK_RANDOM_NOTE"))
                           : mapPick.levelRead ? lang("UILABEL_MAP_PICK_LEVEL_NOTE") : lang("UILABEL_MAP_PICK_LEVEL_BAD");
    float noteY = L.note.y;
    for (const std::string& line : renderer.wrapListText(note, L.note.w)) {
        renderer.drawListText(line, L.note.x, noteY, gray);
        noteY += th;
    }

    renderer.drawButton(L.back, lang("UILABEL_BACK"), true);
    renderer.drawButton(L.next, lang("UILABEL_NEXT"), !mapPick.maps.empty());
    // A map made from a world folder has no settings or edits to change, so only maps made by World Generation open in the editors
    const bool editable = !mapPick.maps.empty() && pendingMap.source == MAP_SOURCE_FILE;
    renderer.drawButton(L.worldGen, renderer.fitListText(lang("UILABEL_WORLD_GENERATION"), L.worldGen.w - 8.0f * s), true);
    if (!nicknameUi.open) renderer.noteTip(lang("UILABEL_MAP_PICK_WORLD_GEN_TIP"), L.worldGen);
    renderer.drawButton(L.mapEditor, renderer.fitListText(lang("UILABEL_MAP_EDITOR"), L.mapEditor.w - 8.0f * s), editable);
    renderer.drawButton(L.levelEditor, renderer.fitListText(lang("UILABEL_LEVEL_EDITOR"), L.levelEditor.w - 8.0f * s), editable);
    if (!nicknameUi.open) {
        renderer.noteTip(lang(editable ? "UILABEL_MAP_PICK_MAP_EDITOR_TIP" : "UILABEL_MAP_PICK_EDITORS_NONE"), L.mapEditor);
        renderer.noteTip(lang(editable ? "UILABEL_MAP_PICK_LEVEL_EDITOR_TIP" : "UILABEL_MAP_PICK_EDITORS_NONE"), L.levelEditor);
    }
    (void)white;
    drawNicknameDialog();
    renderer.endUi();
}
