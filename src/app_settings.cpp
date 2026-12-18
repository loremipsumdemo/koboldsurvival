#include "user_files.h"
#include "app.h"

using namespace play;

void App::applyAudio() {
    audio::setGlobal(settings.globalVolume, settings.globalOn && !statsMuted);   // stats only is quiet unless its Sound is on
    audio::setBus(audio::Bus::Music, settings.musicVolume, settings.musicOn);
    audio::setBus(audio::Bus::Ambient, settings.ambientVolume, settings.ambientOn);
    audio::setBus(audio::Bus::Effects, settings.effectsVolume, settings.effectsOn);
    audio::setBus(audio::Bus::Interface, settings.interfaceVolume, settings.interfaceOn);
}

void App::applyVideo() {
    displayInfo = queryDisplays(settings.monitor);
    applyDisplay(window, settings, displayInfo);
    SDL_GL_SetSwapInterval(settings.vsync ? 1 : 0);
}

void App::saveSettingsFile() { saveSettings(settings, settingsFilePath()); }

void App::applyFontScale() {
    if (settings.fontScale == appliedFontScale && settings.fontPath == appliedFontPath
        && settings.language == appliedLanguage) return;
    UiFonts next = openUiFonts(settings.fontScale, settings.fontPath, settings.language);
    if (!next.valid()) {
        closeUiFonts(next);
        return;
    }
    renderer.setFonts(next.hud, next.ui, next.list);
    closeUiFonts(fonts);
    fonts = next;
    appliedMenuPercent = 0;
    std::vector<TTF_Font*> nextName;
    if (TTF_Font* f = openFontChain(TITLE_NAME_POINTS, true, settings.fontPath, settings.language, nextName)) {
        renderer.setTitleFont(f);
        closeFonts(nameFontOwned);
        nameFontOwned = nextName;
    }
    appliedFontScale = settings.fontScale;
    appliedFontPath = settings.fontPath;
    appliedLanguage = settings.language;
}

void App::applyLanguage() {
    std::string err;
    if (!loadLanguage(settings.language, err)) {
        showNotice(langf("MISC_LANGUAGE_FALLBACK", { err }));
        settings.language = LANGUAGE_DEFAULT_ID;
        loadLanguage(settings.language, err);
        saveSettingsFile();
    }
    // What the world holds as words already said: each NPC's dialogue, made in the language of its day, is made again in this one
    for (ObjectId u : world.view<Dialogue>()) *world.get<Dialogue>(u) = defaultDialogue();
}

void App::settingsCommit(const SettingsChange& c, bool save) {
    if (!c.any) return;
    if (c.display) applyVideo();
    else if (c.vsync) SDL_GL_SetSwapInterval(settings.vsync ? 1 : 0);
    if (c.audio) applyAudio();
    if (c.language) {
        applyLanguage();
        party = scenarioParty(pickedScenario(), partyRng);
    }
    if (c.fonts || c.language) applyFontScale();
    if (save) saveSettingsFile();
}

void App::leaveSettings() {
    settingsUi.openRow = -1;
    settingsUi.dragRow = -1;
    settingsUi.dragBar = false;
    screen = backScreen;
}

void App::resetPanels() {
    squadPlace = defaultPanelPlace(PanelId::Squad);
    logPlace = defaultPanelPlace(PanelId::Info);
    unitPlace = defaultPanelPlace(PanelId::Unit);
    for (int i = 0; i < PANEL_COUNT; ++i) {
        panelLocked[i] = true;
        settings.panels[(size_t)i] = {};
    }
    saveSettingsFile();
}

void App::settingsClick(float x, float y, int W, int H) {
    const std::vector<RowSpec> rows = settingsRows(settingsUi.tab, settings, displayInfo);
    const SettingsLayout L = layoutSettings(W, H, rows, settingsUi);
    const SettingsClick c = hitSettings(L, rows, x, y);
    switch (c.kind) {
    case ClickKind::None: case ClickKind::CloseDropdown: case ClickKind::LevelDrag: case ClickKind::ScrollBar: break;
    case ClickKind::Tab: playSfx(Sfx::UiTab); break;
    case ClickKind::ToggleRow: case ClickKind::LevelToggle: playSfx(Sfx::UiToggle); break;
    case ClickKind::OpenDropdown: playSfx(Sfx::UiMenuOpen); break;
    case ClickKind::Back: playSfx(Sfx::UiBack); break;
    default: playSfx(Sfx::UiClick); break;
    }
    switch (c.kind) {
    case ClickKind::ScrollBar:
        // On the thumb: held where it was grabbed. On the track: the thumb's middle goes there.
        settingsUi.dragBar = true;
        settingsUi.barGrab = L.area.thumb.contains(x, y) ? y - L.area.thumb.y : L.area.thumb.h * 0.5f;
        settingsUi.scroll = scrollOffsetAt(L.area, y - settingsUi.barGrab);
        break;
    case ClickKind::Tab:
        settingsSelectTab(settingsUi, static_cast<SettingsTab>(c.index));
        break;
    case ClickKind::OpenDropdown:
        settingsOpenDropdown(settingsUi, rows, c.row);
        break;
    case ClickKind::CloseDropdown:
        settingsCloseDropdown(settingsUi);
        break;
    case ClickKind::PickOption:
        settingsCloseDropdown(settingsUi);
        settingsCommit(pickOption(rows[c.row].id, rows[c.row].options[c.index], settings), true);
        break;
    case ClickKind::ToggleRow:
    case ClickKind::LevelToggle:
        settingsCommit(setRowOn(rows[c.row].id, !rows[c.row].on, settings), true);
        break;
    case ClickKind::LevelDrag:
        settingsUi.dragRow = c.row;
        settingsCommit(setRowLevel(rows[c.row].id, c.index, settings), false);
        break;
    case ClickKind::Defaults:
        settingsCloseDropdown(settingsUi);
        settingsCommit(resetAllSettings(settings), true);
        break;
    case ClickKind::Action:
        if (rows[c.row].id == RowId::ResetPanels) resetPanels();
        break;
    case ClickKind::Back:
        leaveSettings();
        break;
    case ClickKind::None:
        break;
    }
}
