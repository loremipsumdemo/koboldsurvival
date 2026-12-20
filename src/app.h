#pragma once
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <GL/glew.h>
#include <SDL3/SDL_opengl.h>
#include <SDL3_image/SDL_image.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <deque>
#include "diplomats.h"
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "loading.h"
#include "wall_pick.h"
#include "language.h"
#include "build_info.h"
#include "camera.h"
#include "camera_limit.h"
#include "ui_layout.h"
#include "components.h"
#include "ecs.h"
#include "renderer.h"
#include "game_state.h"
#include "rng.h"
#include "audio.h"
#include "pak.h"
#include "fonts.h"
#include "savegame.h"
#include "settings.h"
#include "settings_menu.h"
#include "altar_ui.h"
#include "behavior_groups.h"
#include "map_pick.h"
#include "squads.h"
#include "airship.h"
#include "wheelbarrow.h"
#include "display.h"
#include "inventory.h"
#include "party.h"
#include "party_ui.h"
#include "scenario.h"
#include "scenario_ui.h"
#include "map_editor_ui.h"
#include "need_behaviors.h"
#include "build.h"
#include "claims.h"
#include "mobs.h"
#include "combat.h"
#include "equip.h"
#include "textcase.h"
#include "items.h"
#include "build_plan.h"
#include "building.h"
#include "systems.h"
#include "terrain.h"
#include "ui_types.h"
#include "useitem.h"
#include "world_format.h"
#include "play_state.h"
#include "storage.h"
#include "trade.h"
#include "selection.h"
#include "simulation.h"
#include "level.h"
#include "menus.h"
#include "app_support.h"
#include "editor_ui.h"
#include "level_file.h"
#include "world_gen.h"
#include "timefmt.h"
#include "raid_mode.h"
#include "dungeon.h"

constexpr size_t HOVER_NAME_LIMIT = 10;
constexpr Uint64 DELETE_HOLD_MS = 3000;
constexpr size_t NAME_LIMIT = 32;
constexpr Uint64 UNSAVED_WARN_MS = 30000;

constexpr float TITLE_NAME_POINTS = 200.0f;

constexpr float WORK_SOUND_SECONDS = 1.6f;
constexpr float FORGE_SOUND_SECONDS = 3.0f;
constexpr float WORK_SOUND_RANGE = 30.0f;

// What lasts as long as one game: replaced whole whenever a level starts (enterLevel)
struct AppSession {
    Selection sel;
    bool groundView = false;   // the control command groundview's empty level: only the ground, with no menus
    std::map<ObjectId, Uint64> titanBeams;   // Titan Invasion: each titan seen, and when (SDL_GetTicks) its pillar of light began
    int unitPanelRow = 0;
    float unitPanelWheel = 0.0f;
    bool runMode = false;
    int repView = FACTION_PLAYER;
    float factionScroll[3] = { 0.0f, 0.0f, 0.0f };   // the Faction tab's tabs' scrolling, in pixels
    int factionSub = 0;                              // which of them shows (FACTION_SUB_*)
    bool factionThumbDrag = false;
    float factionThumbGrab = 0.0f;
    bool behaviorAddOpen = false;
    ObjectId behaviorUiUnit = NO_OBJECT;
    struct PercentPrompt {
        bool open = false;
        ObjectId unit = NO_OBJECT;
        int row = -1;
        BehaviorKind kind = BehaviorKind::Eat;
        std::string text;
        std::string error;
        bool faction = false;   // a percent of your faction's rules (ruleRow, a RuleRow), not a unit's behavior
        int ruleRow = 0;
    } percentPrompt;
    ObjectId lastLone = NO_OBJECT;
    float mapCx = 0.0f, mapCz = 0.0f, mapSpan = 0.0f;
    float moveMarkX = 0.0f, moveMarkZ = 0.0f, moveMarkTime = 0.0f;
    float mapDragX = 0.0f, mapDragY = 0.0f;
    bool mapDragging = false;
    float mapGrabX = 0.0f, mapGrabY = 0.0f;
    bool mapOpen = false;
    MapLayers mapLayers;   // what the world map shows, as its layer buttons were left (settings.mapLayers)
    bool rightHold = false;
    bool formationDrag = false;   // Alt and the right mouse button: placing the selected units
    float dragFromX = 0.0f, dragFromZ = 0.0f, dragToX = 0.0f, dragToZ = 0.0f;
    bool optimizeAllOpen = false;
    bool optimizeSliderDrag = false;
    float holdX = 0.0f, holdZ = 0.0f;
    bool itemDrag = false;
    ObjectId dragUnit = NO_OBJECT;
    int dragSlot = -1;
    int dragGear = -1;
    ItemStack dragExpect;   // what was picked up (the item and how many), confirmed in its slot when the drag is let go
    struct ItemMenu {
        bool open = false;
        ObjectId unit = NO_OBJECT;
        int slot = -1;
        float x = 0.0f, y = 0.0f;
    };
    ItemMenu itemMenu;
    float sidebarScroll = 0.0f;
    ObjectId sidebarScrollUnit = NO_OBJECT;
    std::map<ObjectId, float> workSoundTimers;
    size_t lastSelectionKey = 0;
    std::optional<Uint64> lastSaveTicks;
    bool leftDown = false, middleDown = false;
    ObjectId followUnit = NO_OBJECT;
    GameLog gameLog;
    std::vector<FloatingNumber> floatingNumbers;
    std::vector<Puff> puffs;
    std::vector<TradeLabel> tradeLabels;
    int logOffset = 0;
    size_t logSeen = 0;
    std::vector<QueuedSound> soundsToPlay;
    float autoTimer = 0.0f;
    float pivotAlpha = 0.0f;
    int pivotTopFloor = 0;   // the highest finished floor under the camera's pivot (0: the ground)
    float actionAlpha = 0.0f;
    float actionX = 0.0f, actionZ = 0.0f;
    int actionStorey = 0;   // the floor the action crystal stands on
    float simLeft = 0.0f;
    std::vector<std::pair<ObjectId, Transform>> simBefore;
    std::vector<std::pair<ObjectId, Transform>> simTrue;
};

// A diplomat portrait's tint for a faction color (app_diplomat.cpp)
RGBA diplomatTintOf(const FactionColor& c, float k = 1.0f, float a = 1.0f);

// The Debug View menu's switches (F4, app_debug_view.cpp), in the order the menu lists them
enum class DebugViewFlag : int { Grid = 0, Chunks, Navmesh, Claims, IdsUnits, IdsProps, IdsItems, Paths, Fights, Tasks, Health, Cursor, Fps, Count };
constexpr int DEBUG_VIEW_FLAGS = (int)DebugViewFlag::Count;

// A grass measuring run (KOBOLD_BENCH=grass, app_bench.cpp) is held to this many frames a second
inline constexpr int GRASS_BENCH_FPS = 240;

struct App : AppSession {
    int init();
    void run();
    void shutdown();
    void beginFrame();
    void handleEvent();
    void onTextInput();
    void onKeyDown();
    void onMouseWheel();
    void onMouseButtonDown();
    bool mouseDownOnPopups();
    bool pressOnDisband();
    bool pressOnOptimizeAll();
    bool pressOnWorldMap();
    bool pressOnTalk();
    void pressOnTrade(const TradeLayout& tl, float x, float y);
    bool pressOnContextMenu();
    bool pressOnStoreQuantity();
    bool pressOnLoot();
    bool pressOnStorage();
    bool pressOnPanelBars();
    bool pressOnLogFilter();
    bool pressOnFactionTabs();
    bool pressOnSelectMenu();
    bool pressOnFactionGrid();
    bool pressOnAltar();
    bool pressOnSquadScroll();
    bool pressToGrabPanel();
    bool mouseDownOnPanels();
    void onMouseButtonUp();
    void onMouseMotion();
    void update();
    void updateDeleteHold();
    void updateUnitPanelState();
    void updateRightHold();
    void updateTalkOrders();
    void stepGame();
    void stepSimulation();
    void updateCamera();
    void placeUnitsBetweenSteps();
    void putUnitsBack();
    void reportPropArrivals(const std::vector<PropArrival>& arrivals);
    void showWorkGains(const std::vector<WorkGain>& gains);
    void showEvents();
    void playWorkSounds();
    void autosaveTick();
    void closeStalePanels();
    void playQueuedSounds();
    void updateHover();
    void render();
    void drawScreenButtons(const std::vector<Button>& buttons);
    void drawMenuItems(Screen which, const std::vector<Button>& buttons);
    void dimScreen(float alpha);
    void drawMenuBackdrop();
    void drawTitleScreen();
    void drawSettingsScreen();
    void drawScenarioScreen();
    void drawPartyScreen();
    void drawPauseScreen();
    void drawSavePanel();
    void drawFrameOverlays();
    void drawPlayingScreen();
    void updateWorldMapView();
    void drawWorldOverlays();
    void drawGamePanels();
    ItemStack draggedStack();
    bool dragStillThere();
    void drawStoragePanel();
    void updateDisbandHold();
    float disbandHeldShare();
    void drawWorldMapPopup();
    void drawTalkOrTrade();

    // World Generation and the level editor (app_worldgen.cpp)
    static constexpr int WORLD_GEN_PREVIEW_PX = 320;
    struct EditorEntry {
        std::string label;
        EditorTool tool = EditorTool::None;   // None: a heading, which can't be picked
        int value = 0;
    };
    void openWorldGen();
    void defaultWorldGenName();
    bool worldHasSaves(const std::string& name) const;
    int worldSaveCount(const std::string& name) const;
    std::vector<std::pair<std::string, RGBA>> mapDeleteLines();
    void cancelMapDelete();
    void deleteWorldMap();
    std::vector<std::pair<std::string, RGBA>> mapOverwriteLines();
    void cancelMapOverwrite();
    std::vector<std::pair<std::string, RGBA>> bigSizeLines();
    void cancelBigSize();
    void confirmBigSize();
    // A map's nickname, set from the pencil beside it in a list of maps (World Generation's, and New Game's)
    NicknameUi nicknameUi;
    void openNickname(const std::string& stem);
    void closeNickname(bool keep);
    bool nicknameClick(float x, float y);   // true if the question took the click (it takes every one while it is open)
    void nicknameKey();
    void drawNicknameDialog();
    void drawPencil(const Rect& r);
    void refreshPlayedMaps();
    void stopWorldGenName();
    void worldGenChanged();
    void drawWorldGenScreen();
    void worldGenClick(float x, float y);
    void worldGenBarAt(int row, float x);
    void worldGenPaintAt(float x, float y);
    void worldGenPaintEnd();
    void worldGenPaintUndo();
    MapTheme& themeBeingEdited();
    int& themePresetBeingEdited();
    void themeEdited();
    bool devThemeShown() const;
    void openDevTheme();
    void devThemeRevert();
    void devThemeMakePermanent();
    void drawThemePanel(const Rect& area);
    bool themeClick(const Rect& area, float x, float y);
    void themeDragAt(float x);
    bool generateWorld(bool confirmed = false);
    void openLevelEditor(const std::string& mapName);
    void editorFocusCamera();
    void editorEdited();
    void editorRemember();
    void editorUndo();
    void stopEditorName();
    void setEditorTool(EditorTool tool, int picked);
    // The spawn list, shared by the level editor and the Build tab's Developer panel (app_spawn.cpp)
    std::vector<EditorEntry> spawnEntries(EditorTab tab);
    void drawSpawnPicker(SpawnPicker& p, const SpawnPickerLayout& L);
    bool spawnPickerClick(SpawnPicker& p, const SpawnPickerLayout& L, float x, float y);   // true when a row was picked
    // A key while a count is being typed into the spawn list: true if it took the key
    bool spawnPickerKey(SpawnPicker& p);
    void spawnPickerCommit(SpawnPicker& p, bool keep);
    void spawnPickerWheel(SpawnPicker& p, const SpawnPickerLayout& L, float x, float y, float notches);
    int gatherUnits();   // the Developer panel: every unit of yours to the ground floor around the camera's pivot; how many
    int spawnAt(SpawnPicker& p, float x, float z, bool levelIds, int storey = 0);   // places the pick (a cluster of them); how many
    void openDeveloper();
    void closeDeveloper();
    bool pressOnDeveloper();
    void drawDeveloper();
    void drawEditorPanel();
    bool editorMouseDown();
    void editorPlaceAt(float mx, float my);
    void editorEraseAt(float mx, float my);
    bool editorEraseSpawnAt(float x, float z);
    void editorNextNpc();
    void editorSpawnMarks(BuildPreview& bp);
    void drawEditorSpawnLabels();
    bool editorSave();
    bool editorLoad();
    bool editorDirty();
    void editorExit();
    // The Map Editor (app_map_editor.cpp), which is the Level Editor's screen with the terrain brushes in its panel
    bool mapEditing = false;
    MapEditorUi mapEdit;
    void openMapEditor(const std::string& mapName);
    void mapEditorReload(int x0, int z0, int x1, int z1);
    void mapEditorApply(float cx, float cz);
    void mapEditorEndStroke();
    void mapEditorUndo();
    bool mapEditorSave();
    void mapEditorUpdate();
    void mapEditorPreview(BuildPreview& bp);
    void drawMapEditorPanel();
    bool mapEditorMouseDown();
    bool mapEditorKeyDown();
    void cleanLevel();
    bool editorKeyDown();

    WorldGenUi worldGenUi;
    ThemeUi themeUi;
    // A list's scrollbar being dragged by its thumb (the theme panel's, the map list's, a spawn list's)
    struct BarDrag {
        enum Kind { None, Theme, Maps, Picker, Saves, Storage, Custom } kind = None;
        float grab = 0.0f;               // how far down the thumb it was taken
        SpawnPicker* picker = nullptr;   // for Picker: whose list
        std::function<void(float)> apply;   // for Custom: sets the list's scroll from where the thumb's top now is
        Rect track;                          // for Custom: which bar it is
    };
    BarDrag barDrag;
    void startBarDrag(BarDrag::Kind kind, const RowBar& bar, float y, SpawnPicker* picker);
    void moveBarDrag(float y);
    // A list's scrollbar: press it (true if the press was on it), and draw it. apply is called as the thumb is dragged, with where its top is.
    bool pressListBar(const RowBar& bar, float x, float y, std::function<void(float)> apply);
    void drawListBar(const RowBar& bar);
    Rect themeAreaNow();
    SpawnPickerLayout pickerView(const SpawnPicker& p, SpawnPickerLayout L);
    bool editing = false;
    LevelEditorUi editor;
    std::string pendingLevel;

    bool partyAction(Action action, int param);
    void partyRandomUnit();
    void partyDropPick(int param);
    bool savePanelAction(Action action, int param);
    void finishSave(bool ok);
    void clearQuestion();
    void enterLevel();
    void refreshSaves();
    void showNotice(const std::string& text, float seconds = 2.5f);
    void refuse(const std::string& text);
    // An order that cannot be carried out, said in the Game tab of the Information Panel (the Blocked orders filter) with the
    // place of the unit it is about, and with the error sound (for your own units only)
    void logBlocked(const std::string& text, ObjectId at);
    void goToLogLine(const LogLine& line);
    void closePanel();
    // levels: the level editor's levels for this map, in place of saved games
    void openPanel(bool saveMode, bool levels = false);
    int pickedIndex() const;
    bool panelCanConfirm() const;
    void pickSave(int index);
    void loadPicked();
    void writePreview(const std::string& savePath);
    void drawPanelSide(const PanelGeometry& g);
    bool wouldLoseProgress();
    enum class LeaveTo { Title, Desktop };
    void requestLeave(LeaveTo to);
    bool editorQuitWarned = false;   // closing the window from an editor with unsaved changes was warned about once
    void leave(LeaveTo to);
    void startMapLevel(const MapChoice& choice);
    void openParty(const MapChoice& choice);
    void openPartyMenu();
    void stopNameEdit();
    void closeDropdown();
    bool writeSave(const std::string& path, const std::string& name, bool autosave);
    void loadSave(std::string path);
    bool autosaveNow();
    void performDelete();
    void panWithKeys(float dt, bool edgeScroll);
    void applyAudio();
    void applyVideo();
    void saveSettingsFile();
    GearPrefs gearPrefs();
    void applyFontScale();
    void applyLanguage();
    void settingsCommit(const SettingsChange& c, bool save);
    void leaveSettings();
    void resetPanels();
    void settingsClick(float x, float y, int W, int H);
    void performAction(Action action, int param);
    UnitPanelLayout squadPanelLayout(int W, int H);
    std::vector<ObjectId> ownUnitList();   // the units of the squad the Squad tab shows
    void pickSquad(int squad, bool additive);
    void optimizeSquadGear();
    void optimizeSelectedGear();
    // The Optimize, Floor and Form buttons' dropdowns: 0 none open, 1 Optimize, 2 Floor, 3 Form
    static constexpr int SQUAD_MENU_FORM = 3;
    int squadMenu = 0;
    int formMenuScroll = 0;
    ItemMenuLayout squadMenuLayout();
    std::vector<std::string> squadMenuLabels();
    void runSquadMenu(int choice);
    // Floors: the one looked at follows the camera (Auto) or Q and E (Manual), Z back to Auto; the cutaway inside a
    // building; clicks that land on the highest floor seen under the pointer
    void updateFloorView();
    // What the cutaway was last worked out for: it is made again only when one of these changes
    struct CutawayKey {
        BuildingStamp stamp;
        int x = 0, z = 0, level = 0;
        bool inside = false;
        bool operator==(const CutawayKey& o) const { return stamp == o.stamp && x == o.x && z == o.z && level == o.level && inside == o.inside; }
    };
    CutawayKey cutawayKey;
    bool cutawayKeyValid = false;
    // Kept between frames so the per-frame build preview and hover work isn't made again when nothing it depends on changed
    struct SpotCache {
        bool filled = false, ok = false;
        PropKind kind = PropKind::Wagon;
        float x = 0.0f, z = 0.0f, yaw = 0.0f;
        int storey = 0;
        std::uint64_t props = 0, owners = 0, foundations = 0, storeys = 0, blueprints = 0;
        Uint64 tick = 0;
    };
    SpotCache spotCache;
    bool buildSpotOk(PropKind kind, float x, float z, int storey, const std::vector<Claim>& claims, float yaw = 0.0f);
    std::vector<std::array<float, 3>> campRings;   // the campfires whose rings show while a Bedroll is placed
    bool campRingsValid = false;
    std::uint64_t campRingsProps = 0, campRingsOwners = 0, campRingsBlueprints = 0;
    Uint64 campRingsTick = 0;
    std::vector<BuildPreview::Mark> bpBoxMarks;    // the Blueprint editor's box edge
    int bpBoxW = 0, bpBoxD = 0;
    struct HoverCache {
        bool filled = false, hasProps = false, hasUnits = false, hasItems = false;
        float x = 0.0f, y = 0.0f;
        Screen screen = Screen::Playing;
        int winW = 0, winH = 0;
        float focusX = 0.0f, focusY = 0.0f, focusZ = 0.0f, yaw = 0.0f, pitch = 0.0f, distance = 0.0f, lift = 0.0f;
        std::uint64_t revision = 0;
        Uint64 tick = 0;
        std::vector<ObjectId> props, units, items;
    };
    HoverCache hover;
    void stepFloor(int by);
    void floorAuto();
    void drawFloorBanner();
    void drawDemoBanner();   // the DEMO play tag while your faction's DEMO play is on (app_faction_rules.cpp)
    std::optional<std::pair<float, float>> pickFloor(float mx, float my, int& storey);
    std::optional<std::pair<float, float>> pickAbove(float mx, float my, std::optional<std::pair<float, float>> ground, float above);
    int clickStorey = 0;   // the floor the last order's click landed on
    long long holdPlanned = -1;   // a held right click: the tile and floor the units going by ladders were last sent to
    void pickClosestUnit();
    void runSelectMenu(int choice);
    ItemMenuLayout selectMenuLayout();
    void startSquadRename();
    void stopSquadRename(bool keep);
    bool squadKeyDown();
    void noteSquadOfSelection();
    void openAltar(int faction = FACTION_PLAYER);
    std::vector<ObjectId> flyAirshipsTo(const std::vector<ObjectId>& units, float x, float z);
    // The Build tab's foundations and pieces (app_building.cpp)
    bool buildPressAt(float gx, float gz);
    bool buildRelease();
    // The spots of a row of Perimeter Walls from where the drag began to the pointer, along the longer way, one wall's width apart
    std::vector<std::pair<float, float>> wallRow(float mx, float my);
    void updateBuildPaint();
    bool previewBuilding(BuildPreview& bp, float gx, float gz);
    // Picking what a foundation, wall or door is made of
    bool pressOnMaterialAsk();
    void drawMaterialAsk();
    bool pressOnCancelAsk();
    void drawCancelAsk();
    float cancelAskTextWidth();
    int cancelBlueprints(const std::vector<ObjectId>& list);
    void finishAreaTool();
    void drawFoundationSize();
    void startRename(ObjectId u);
    void openStoreFilter(ObjectId prop);
    bool ownDoor(ObjectId target);
    bool ownGate(ObjectId target);   // a finished Perimeter Gate of yours
    // A Stall's Stock window: your stores down the left, the one picked's items on the right to order hauled to the Stall
    void openStall(ObjectId stall);
    bool pressOnStall();
    void drawStall();
    void scrollStall(float mx, float my, float wheel);
    std::optional<std::pair<float, float>> buildPickAt(float mx, float my);
    // The side of a wall under the pointer, where a wall decoration is put (wall_pick.h)
    std::optional<WallSidePick> wallSideAt(float mx, float my);
    void markFloorTiles(BuildPreview& bp, int tx, int tz);
    bool pressOnStoreFilter();
    void drawStoreFilter();
    void openBehaviorGroups(ObjectId altarProp, int faction = FACTION_PLAYER);
    void openSchedule(ObjectId altarProp, int faction = FACTION_PLAYER);
    // The lists and schedules the window shows: yours, or what an NPC faction's units follow (worked out each time, view only)
    BehaviorGroups& groupsShown();
    // Set Perimeter (app_perimeter.cpp): the tiles of an Altar's Perimeter drawn on a copy, kept by Confirm
    ObjectId perimShowAltar = NO_OBJECT;   // See Perimeter: an NPC faction's Perimeter shown on the ground until perimShowUntil
    Uint64 perimShowUntil = 0;
    struct PerimeterUi : WindowDrag {   // x, y: where the window is (-1: the top middle)
        bool active = false;
        ObjectId altar = NO_OBJECT;
        float cx = 0.0f, cz = 0.0f, radius = 0.0f;   // its claim
        bool erase = false;                           // the tool: Draw or Erase
        std::set<std::pair<int, int>> draft;
        bool manual = false;   // drawn by hand (kept as it is): else it is kept automatically
        bool drag = false;
        int dragX = 0, dragZ = 0;
    };
    // The window that stays up while no unit of yours is in a squad (app_no_units.cpp), and what keeps the camera leashed (camera_limit.h)
    struct NoUnitsUi : WindowDrag {};
    NoUnitsUi noUnits;
    CameraLeash cameraLeash;
    bool noUnitsShown();
    bool pressOnNoUnits();
    void updateNoUnits();
    void drawNoUnitsPanel();
    PerimeterUi perim;
    void openPerimeter(ObjectId altarProp);
    void closePerimeter();
    void paintPerimeter(int x0, int z0, int x1, int z1, bool erase);
    bool pressOnPerimeter();
    bool releasePerimeter();
    void updatePerimeter();
    void perimeterPreview(BuildPreview& bp, float mx, float my);
    void drawPerimeterPanel();
    std::vector<BehaviorOption> groupTaskOptions();
    bool pressOnBehaviorGroups();
    void scrollBehaviorGroups(float mx, float my, float wheel);
    void drawBehaviorGroups();
    // The Schedule tab: a click or a drag over its hours paints them; a press on an Override switch flips it. True if it took the press.
    bool scheduleClick(float x, float y, bool press);
    void openGhosts(ObjectId altarProp);
    bool pressOnGhosts();
    void drawGhosts();
    std::vector<ItemStack> ghostBones();
    std::vector<size_t> ghostOrder();
    void finishRename(bool keep);
    bool pressOnRename();
    void drawRename();
    void openMapPick();
    // World Generation, the Map Editor or the Level Editor was opened from Freeplay's map page: leaving any of them goes back there
    // (else the editors go back to World Generation, and World Generation to the title screen)
    bool toolsFromFreeplay = false;
    void editorReturn(const std::string& mapStem, const std::string& level = std::string());
    void freeplayReturn(const std::string& mapStem, const std::string& level = std::string());
    void levelEditorSwitch(int to);
    void openWorldGenOn(const std::string& mapStem);
    bool worldGenOpenMap(const std::string& name);
    void worldGenBack();
    void drawDefaultWorldAsk();
    void makeDefaultWorld();
    void pickMap(int i);
    void pickLevel(int i);
    void updateMapPick();
    bool mapPickMouseDown();
    void mapPickWheel(float x, float y, float notches);
    void drawMapPickScreen();
    MapPickLayout mapPickLayout();
    std::array<std::vector<ObjectId>, 3> altarColumns();
    void applyAltarMoves();
    void drawAltar();
    // Manage Squads (app_altar.cpp)
    void openManageSquads();
    int squadsTarget(ObjectId u);
    std::array<std::vector<ObjectId>, 2> squadsColumns();
    int squadsCount(int squad);
    bool pressOnManageSquads();
    void scrollManageSquads(float x, float y, float notches);
    void applySquadMoves();
    void drawManageSquads();
    // The Build tab's Adjust tool (app_prop_adjust.cpp)
    struct AdjustView;
    AdjustView adjustView();
    int adjustHandleAt(const AdjustView& v, float mx, float my);
    bool adjustPress(float mx, float my);
    // A press on the widget's buttons or handles, which are drawn over the panels and so come before them
    bool pressOnAdjustWidget();
    void adjustMotion(float mx, float my);
    bool adjustRelease();
    void endPropAdjust(bool keep);
    void drawPropAdjust();
    // Research and Crafting Order (app_crafting.cpp)
    std::vector<int> craftRows();
    void openCraftWindow(ObjectId prop, bool research);
    bool pressOnCraftWindow();
    void scrollCraftWindow(float notches);
    bool pressOnResearchTree();   // the Research tree (research.h), in the craft window's place
    void drawResearchTree();
    void drawCraftWindow();
    // Faction Rules: your faction's rules for outsiders (app_faction_rules.cpp)
    // The Faction tab's Settings (app_faction_rules.cpp): an Edit button's menu of what a detail can be
    struct RuleMenu {
        bool open = false;
        int row = 0;   // 0 the name, then each of your rules
    } ruleMenu;
    std::vector<std::string> ruleMenuLabels();
    std::string colorFactionName();
    ItemMenuLayout ruleMenuLayout();
    void runRuleMenu(int choice);
    bool pressOnRuleMenu();
    bool pressOnFactionSettings(const UnitPanelLayout& fp, float x, float y);
    void drawRuleMenu();
    // Faction Info, from any Altar's menu: a faction's settings and setup, view only (app_faction_info.cpp)
    void openFactionInfo(int faction);
    bool pressOnFactionInfo();
    void drawFactionInfo();
    // When the selection changes and the Squad tab shows an emptied squad: the squad of the selected units instead
    void followSelectionSquad();
    bool sidebarUp();
    std::vector<BehaviorOption> behaviorOptionsFor(ObjectId u);
    SidebarLayout sidebarFor(int W, int H, float scroll);
    bool shownIsYours();
    void sortInventory(ObjectId unit);
    ObjectId corpseCarrier(ObjectId prop);
    void behaviorClick(ObjectId unit, const BehaviorHit& hit);
    void answerPercentPrompt(bool keep);
    bool behaviorExtraClick(ObjectId unit, const SidebarLayout& sl, float x, float y);
    bool unitPanelHovered(int W, int H);
    std::vector<std::string> menuLabels();
    // Uses the item in the slot; for a bomb, spots to plant it are picked, one bomb to a tile (bombs.h)
    void useSlot(ObjectId unit, int slot);
    // Whether a Bomb's spot is being picked (bombs.h): its carrier is still yours and up, and the Bomb is what is being placed
    bool bombPlacing();
    bool saplingPlacing();   // picking where a unit of yours plants a Sapling (land_work.h)
    // While a bomb's spots are picked: the tiles its blast would reach from the one under the pointer (orange outlines), and the
    // spots its carrier was already sent to (green)
    void bombPreview(BuildPreview& bp, int storey);
    GameLogLayout gameLogPanel(int W, int H);
    DialogueLayout dialogueBox(int W, int H);
    bool onTalkOrTrade(int W, int H, float x, float y);
    bool infoPanelClick(int W, int H, float tx, float ty);
    PanelPlace& placeOf(PanelId which);
    bool panelFolded(PanelId which);
    Rect shownPanel(PanelId which, int W, int H);
    Rect panelBarOf(PanelId which, int W, int H);
    std::pair<std::optional<PanelId>, int> grabAt(int W, int H, float x, float y);
    void setGrabCursor(int kind);
    void applyGrab(int W, int H, float x, float y);
    void endGrab(int W, int H);
    void setFolded(PanelId which, bool fold, int W, int H);
    void toggleLock(PanelId which);
    Rect lockRectOf(PanelId which, int W, int H);
    void drawPanelLock(PanelId which);
    bool gameLogHovered(int W, int H);
    WorldMapLayout worldMapFor(int W, int H);
    bool mapGroundAt(int W, int H, float x, float y, float& gx, float& gz);
    void markMove(float x, float z);
    FormationChoice formationChoice() const;
    bool formationKeyDown();
    void applyFormationKey(int index);   // 0..3 a shape, 4 tight or loose: what Alt and 1..5 do
    std::vector<Renderer::FormationHelpEntry> formationEntries();
    Renderer::FormationMenuLayout formMenuLayout();
    bool pressOnFormMenu();
    bool wheelOnFormMenu();
    void drawFormMenu();
    void finishFormationDrag();
    void beginRightHold(float x, float z);
    void moveSelectedTo(float x, float z);
    bool overPanels(float x, float y, int W, int H);
    bool mouseOverPanels();
    bool holdTarget(int W, int H, float x, float y, float& gx, float& gz);
    bool pointerOverPanels(int W, int H);
    void openTrade(bool free);
    void sayAs(ObjectId who, const std::string& text, bool player);
    void endTalk();
    void pauseForConversation();
    void endBrokenConversation();
    void requestTrade(bool npcSide, ObjectId owner, int slot);
    void confirmQuantity();
    void quantityClick(float qx, float qy);
    void requestStore(int slot);
    void showTraderInventory();
    void startTalk(ObjectId npc, ObjectId talker, bool shop);
    void tryStartTalk(ObjectId npc, ObjectId talker, std::vector<ObjectId> units, bool shop = false);
    void startFreeTrade(ObjectId other, ObjectId unit);
    bool noteLockedIn(const std::vector<ObjectId>& units);
    ObjectId menuTargetAt(float mx, float my);
    std::vector<ObjectId> menuActors(ObjectId target);
    bool talkable(ObjectId u);
    bool sells(ObjectId u);
    ObjectId putDownCarrier(ObjectId target);
    std::vector<play::MenuAction> menuActionsFor(ObjectId target);
    std::vector<std::string> contextLabels();
    ItemMenuLayout contextMenuLayout();
    bool openContextMenuOn(ObjectId target, float mx, float my, bool squadPanel = false);
    bool openContextMenu(float mx, float my);
    void talkOrWalkUp(ObjectId target, const std::vector<ObjectId>& actors, bool shop);
    void pickMenuAction(play::MenuAction a);
    bool pickWindowAction(play::MenuAction a, ObjectId target);
    bool pickPropAction(play::MenuAction a, ObjectId target, ObjectId clicked);
    void chooseOption(size_t i);

    GameSettings settings;
    UiFonts fonts;
    UiFonts menuFonts;
    int appliedMenuPercent = 0;
    int appliedFontScale = 0;
    std::string appliedFontPath;
    std::string appliedLanguage;
    // One window, made once. Destroying an OpenGL window and making another left the new one black on Windows.
    SDL_Window* window = nullptr;
    SDL_GLContext ctx = nullptr;
    DisplayInfo displayInfo;

    Renderer renderer;
    std::vector<TTF_Font*> nameFontOwned;

    Terrain terrain;
    World world;
    Rng rng;
    GameState gs;
    Camera cam;
    MapChoice currentMap;
    bool combatCollapsed = false, squadCollapsed = false;   // the Information and Squad panels start open (the Debug Room folds them)
    int factionTab = FACTION_TAB_SQUAD;
    bool selectMenuOpen = false;
    bool squadRenaming = false;
    std::string squadRenameText;
    int lastSquadTap = -1;
    unsigned long long lastSquadTapAt = 0;
    AltarUi altar;
    SquadsUi squadsUi;
    std::string factionRulesName;   // your faction's name as it is typed in the Faction tab (applied as it is typed)
    bool factionRulesNaming = false;
    void stopFactionRulesNaming();
    bool factionInfoOpen = false;
    // Diplomats (app_diplomat.cpp): the window of them all, and the banner of what they say
    bool diplomatOpen = false;
    int diplomatFaction = 0;   // the Altar's faction whose diplomat is lit
    // Character creation's faction color (app_faction_pick.cpp): the window of the 16, and the slot of the loop you pick (factions.h), -1 a random one
    bool factionPickOpen = false;
    int factionPick = -1;
    std::string factionNameText;   // what you name your faction (empty: its color's name), typed in that window
    bool factionNameEditing = false;
    void stopFactionNameEdit();
    std::string factionButtonText();
    void openFactionPick();
    int resolveFactionPick();
    bool pressOnFactionPick();
    void drawFactionPick();
    struct ChatLine {
        int diplomat = -1;
        int faction = -1;   // the faction it speaks for, whose color tints its portrait
        bool right = false;
        std::string text;
        bool replay = false;   // played again from the Diplomats tab: shown with (Replay) by the name
        // On the banner: where it is (0 the top place, 1 the one below), how seen it is, how darkened, and when it came
        float slot = 0.0f, slotTarget = 0.0f, alpha = 0.0f, dim = 0.0f;
        bool exiting = false;
        Uint64 shownAt = 0;
    };
    // What the diplomats said and what made them say it, kept for the Diplomats tab's * to play again
    struct DiplomatMemory {
        DiplomatEvent event = DiplomatEvent::Raid;
        int caller = 0, responder = 0, callerDiplomat = -1, responderDiplomat = -1;
        std::string call, response;
    };
    std::vector<DiplomatMemory> diplomatMemory;
    void queueDiplomatChat(const DiplomatMemory& m, bool replay);
    // Remembers and queues one call and response, given the language key they begin with (DIPLOMAT_RAID: _CALL, _RESPONSE, _TRIGGER)
    void diplomatSpeak(DiplomatEvent event, int caller, int responder, const std::string& base);
    void replayDiplomatEvent(int index);
    struct DiplomatChat {
        std::deque<ChatLine> queue, history;   // waiting to be shown; the last ten shown
        std::vector<ChatLine> shown;           // on the banner now, two at most
        Uint64 lastTick = 0, clock = 0;   // the banner's own clock (ms), which stands still while the game is paused
        float fade = 1.0f;       // the whole banner: fades out when no more is coming
        bool fadeOut = false;
        std::map<long long, double> last;      // the game clock when each event between two factions was last spoken of
    };
    DiplomatChat diplomatChat;
    void openDiplomats(int faction);
    bool pressOnDiplomats();
    void drawDiplomats();
    void updateDiplomatChat();

    // ---- Story Mode (app_story.cpp): the mission list, a mission's start, its goals on screen, its end
    int storyPick = 1;            // the mission picked on the list
    int storyScroll = 0;          // the first row shown of the list
    bool storyEndShown = false;   // the won or failed window has been put up (and the game paused) for this mission
    int storySpeed = 1;           // how many times real time a mission runs: 1 in play; the control file's "story" sets it for tests
    std::string storyReport();    // a mission's state in one line, for the control file
    void openStoryMenu();
    void drawStoryScreen();
    void storyScreenClick(float x, float y);
    bool wheelOnStoryList(float x, float y, float wheel);
    // Sets out a mission on its own baked map; demo: the DEMO-NPC plays it
    bool startStoryMission(int number, bool demo);
    std::string lastDemoTrade;    // what the trade window said of the demo's last trade (storyreport)
    void storyDemoTrade();        // the DEMO-NPC's trade steps, played through the trade window's rules
    void updateStoryLines();      // the mission's diplomat lines, to the banner and the Diplomats tab
    void drawStoryHud();          // the goals, the mission clock, and the won or failed window
    bool pressOnStoryHud(float x, float y);
    int storyBest(int number) const;   // the best time (seconds) a mission was won in, 0 for not yet
    int storyUnlocked() const;         // the highest mission that may be played

    // ---- Raid Mode (app_raid_mode.cpp; the rules in raid_mode.h): its screen (the town, defenders, time and the high scores), a
    // raid's start, the bar at the top (time left, score), the give-up question, the end window, and the high score file
    struct RaidUi {
        unsigned seed = 1;            // the town picked
        std::string seedText;         // the town's number being typed
        bool editingSeed = false;
        int defenders = 1;            // RaidDefenders: Watch
        int hours = 0;                // which of RAID_MODE_HOURS, or 3: days (below)
        int days = 3;                 // Timed: the days picked by the fourth time choice (1 to RAID_MOST_DAYS)
        bool manualSeed = false;      // Custom only: the town by its number (typed); otherwise each raid's town is a random one
        int kind = 0;                 // RaidKind: the tab picked
        int mission = 0;              // the mission picked (Missions tab)
        int bombers = 4, haulers = 4, bombs = 8, bigBombs = 4, customHours = 12;   // the Custom tab's numbers
        bool titans = true;           // Titan Invasion (raid_mode.h): Timed, Endless and Custom
        bool demoCamera = false;      // DEMO play: the camera follows the raiders (until you move it)
        ObjectId demoFollowed = NO_OBJECT;
        Uint64 demoNextPick = 0;
        bool endShown = false;        // this raid's end window is up and its score written
        int place = 0, of = 0;        // the score's place in its table, and how many are in it
        int endScroll = 0;            // the first row shown of the end window's loot list
        int aboutScroll = 0;          // the first row shown of the Raid screen's rules
        LeaveTo leaveTo = LeaveTo::Title;   // where a raid given up leaves to
        Screen askedFrom = Screen::Pause;   // where No goes back to
    };
    RaidUi raidUi;
    void openRaidMenu();
    void drawRaidScreen();
    void raidScreenClick(float x, float y);
    bool wheelOnRaidScreen(float wheel);     // the rules, when they need more rows than the screen has
    bool raidScreenKey(SDL_Keycode k);       // the town's number being typed: Backspace, Enter, Escape
    void raidScreenText(const char* text);
    void stopSeedEdit();
    bool startRaidMode(const RaidSetup& setup);
    RaidSetup raidSetupPicked();   // what the Raid screen's choices make
    bool raidRunning();           // a raid under way and not over: never saved, and leaving asks first
    void updateRaidMode();        // at the raid's end: the score written once and the window put up
    void drawRaidHud();           // the bar at the top, and the end window
    bool pressOnRaidHud(float x, float y);
    bool wheelOnRaidEnd(float x, float y, float wheel);
    void drawRaidGiveUp();
    std::string raidReport();     // the raid in one line, for the control file
    // Dungeon Mode (dungeon.h, app_dungeon.cpp)
    struct DungeonUi {
        std::shared_ptr<const DungeonPlan> plan;   // the dungeon being run
        float portalHeld = 0.0f;   // real seconds stood at the Portal
        int endScroll = 0;         // the first row shown of the end window's loot list
        bool endShown = false;
        // DEMO play: the game plays Dungeon Mode by itself (app_dungeon.cpp's dungeonDemo), the camera on your character
        bool demo = false;
        float demoWait = 0.0f;     // real seconds to the next look
        float endWait = 0.0f;      // real seconds the end window has been up
        Vec2 demoGoal{ -1.0f, -1.0f };
        float demoStill = 0.0f;    // real seconds it has made no headway
        Vec2 demoLast{ 0.0f, 0.0f };
        // Stuck on the ground's shape: where the leader has gone nowhere for DUNGEON_STUCK_SECONDS while sent somewhere (each noticed
        // once a spot; dungeon report and the log list them)
        DungeonStuckWatch stuck;
        std::vector<std::string> stuckCases;
        // The goals it was sent to in the last 30 s (live seconds, where): sent back to an old one 3 times is going back and forth too
        std::vector<std::pair<double, Vec2>> recentGoals;
        int goalFlips = 0;
        double runClock = 0.0;
        // Fog of war: the map shows only DungeonState::seen, and no marks elsewhere
        float seenWait = 0.0f;
        std::map<long long, ObjectId> doorAt;   // the run's doors, by tile
        // The party: its leader (the others follow it), the lost not yet found, the throne room's boss and whether its hoard of
        // Bombs has dropped, the Bombs the run gave (a forfeit takes them back), how long nobody has been on their feet, and the
        // ground items the party put down (never picked up again by it)
        ObjectId leader = NO_OBJECT;
        // The run's leader, the first of the party: the one you play again in the Lobby, even if another led while it was down
        ObjectId runLeader = NO_OBJECT;
        // The found past DUNGEON_PARTY_MOST: sent to the House, put in its roll when the party is back in the Lobby
        std::vector<SaveUnit> toHouse;
        std::vector<ObjectId> lost;
        ObjectId boss = NO_OBJECT;
        Vec2 bossAt{ -1.0f, -1.0f };
        bool bossDropped = false;
        int givenBombs = 0;
        float fallenFor = 0.0f;
        std::set<ObjectId> discarded;
        // DEMO play's followers fetching loot: who, what (a ground item or a chest or barrel), and the live seconds it gives up at
        std::map<ObjectId, std::pair<ObjectId, double>> fetching;
        float shareWait = 0.0f;   // seconds to the next evening out of the party's loads
        // The dungeon's chests and barrels not opened yet, with what each holds (plan->stashes' items); opened by walking up to one
        std::map<ObjectId, std::vector<std::pair<int, int>>> stashes;
        float partyWait = 0.0f;   // real seconds to the next look at who is following
        bool paced = false;       // DEMO play has set this level's pace (x4, running)
        float forfeitArmed = 0.0f;   // real seconds left to click Forfeit a second time
        // The House window in the Lobby: open, its scroll, and a dismissal waiting for a second click
        bool houseOpen = false;
        int houseScroll = 0;
        ObjectId dismissArmed = NO_OBJECT;
        bool portalOpen = false;
        float blockedFor = 0.0f;   // DEMO play: seconds the treasure has been out of reach only because of foes too strong to fight
        float braveFor = 0.0f;     // ...and then seconds it goes through them anyway
        float waitedFor = 0.0f;    // seconds the leader has waited for one left behind (at most 10, then on without them for 20)
        float noWaitFor = 0.0f;
        const char* doing = "";  // what DEMO play last chose (for the stuck notices)
        // Idle: the leader within a tile of idleAt for idleFor seconds, whatever it chose
        Vec2 idleAt{ -100.0f, -100.0f };
        float idleFor = 0.0f;
        bool idleNoticed = false;   // the Portal's window (its right-click): enter the same dungeon, or make a new one
    };
    DungeonUi dungeonUi;
    // The Dungeon panel (its bar, Demo and the rest): moved by its title bar, folded to it with -, kept across levels
    struct DungeonPanelUi : WindowDrag {
        bool folded = false;
    };
    DungeonPanelUi dungeonPanel;
    bool regenerateDungeon();     // the Portal's New Dungeon: false if it is too soon
    std::string dungeonLobbyPath();
    void startDungeonMode();      // from the title: the saved Dungeon Lobby, or a new one
    void makeDungeonLobby();
    void startDungeonRun();       // through the Portal: the Lobby saved, a new dungeon, the character in it
    void returnToDungeonLobby();  // after the treasure: the Lobby again, the loot in its Hoard
    ObjectId dungeonHero();       // your character
    bool dungeonRunning();        // in a dungeon, its treasure not reached: never saved
    void updateDungeonMode(float realDt);
    // How a run ends: the treasure found, an Escape Feather used (what was found is kept), forfeited or everyone down (nothing found
    // is kept). Every way leads back to the Lobby, the party healed
    enum class DungeonExit { Treasure, Feather, Forfeit, Fallen };
    void leaveDungeon(DungeonExit how);
    std::vector<ObjectId> dungeonParty();   // your units out and about (not in the House), the leader first
    bool housedUnit(ObjectId u);            // in the Lobby's House
    ObjectId dungeonHouse();
    ObjectId dungeonPortal();
    void keysOpenDoors(const std::vector<ObjectId>& units);
    void shareLoads();             // the heaviest laden of the party hands stacks to the lightest near them
    void followersFetch(const std::vector<Vec2>& danger);   // DEMO play: followers go for loot close by
    void revealAroundParty();
    std::vector<uint8_t>& seenTiles() { return world.resource<DungeonState>().seen; }
    const std::vector<uint8_t>& seenTiles() const { return const_cast<World&>(world).resource<DungeonState>().seen; }
    bool dungeonSeen(float x, float z) const;   // true outside a run
    // A unit stuck on the dungeon's ground: a notice on screen, a [dungeon] log line, and the text (where, what is round it). plan:
    // the dungeon or the Debug Room's pieces
    std::string noticeStuck(const DungeonPlan& plan, ObjectId unit, Vec2 goal, const std::string& who, DungeonStuckKind kind, const DungeonStuckWatch& w,
                            const std::string& doing = {});
    std::map<ObjectId, std::vector<std::pair<int, int>>> placeDungeonThings(const DungeonPlan& plan, bool lockDoors);
    void dungeonPartyStep(float realDt);    // recruiting the lost, keeping together, the boss's drop, everyone down
    bool partyPickUp(ObjectId u, ObjectId ground);   // one of the party picks up a ground item, putting down worse things to make room
    bool useEscapeFeather();
    void spawnFrayedMerchant();
    void dungeonDemo(float realDt);   // DEMO play's one step
    void drawDungeonHud(bool endWindow);   // false: the bar at the top and the Portal's count (under the windows); true: the end window
    bool pressOnDungeonHud(float x, float y);
    bool wheelOnDungeonEnd(float x, float y, float wheel);
    std::string dungeonReport();  // for the control file
    void drawDiplomatChat();
    int factionInfoFaction = 0;
    // The Research or Crafting Order window, and the prop it is for
    struct CraftUi {
        bool open = false;
        ObjectId prop = NO_OBJECT;
        bool research = false;
        int scroll = 0;
    };
    CraftUi craftUi;
    // The prop the Adjust tool has hold of, how it was before, and the handle being dragged
    struct PropAdjustUi {
        enum class Mode { Move = 0, Rotate, Scale };
        ObjectId prop = NO_OBJECT;
        PropVisual before;
        Mode mode = Mode::Move;
        int drag = -1;   // 0 to 2: the x, y or z arm or ring. 3: the middle. -1: none.
        float lastX = 0.0f, lastY = 0.0f;
    };
    PropAdjustUi propAdjust;
    // The Building Blueprints editor (app_blueprint.cpp)
    BlueprintUi bpEdit;
    void openBlueprintEditor();
    void blueprintExit();
    bool blueprintSave(bool overwriteConfirmed = false);
    void blueprintDelete(const std::string name);
    void refreshPlanList();
    void blueprintToggleNpc(size_t index);
    // The Build tab's Building Blueprint popout and the plan taken up from it to be laid in your claim (app_plan_popup.cpp)
    struct PlanPopup {
        bool open = false;
        int selected = 0, scroll = 0;
        int material = 0;   // a BuildMaterial
    };
    PlanPopup planPopup;
    struct PlanPick {
        bool active = false;
        BuildPlan plan;
        int turns = 0;
        int material = 0;
        BuildPlan turned;                // the plan turned that many times, with its footprint and foundation rectangles
        std::vector<bool> footprint;
        std::vector<PlanRect> rects;
        int turnedFor = -1;
    };
    PlanPick planPick;
    struct PlanSpotCache {
        bool filled = false, ok = false;
        int x = 0, z = 0, turns = 0;
        std::uint64_t props = 0, foundations = 0;
        Uint64 tick = 0;
    };
    PlanSpotCache planSpot;
    void togglePlanPopup();
    void closePlanPopup();
    bool pressOnPlanPopup();
    void scrollPlanPopup(float wheel);
    bool planPopupKey();
    void drawPlanPopup();
    void startPlanPick();
    void cancelPlanPick();
    bool planPickOrigin(float mx, float my, int& x, int& z);
    bool planSpotFree(const BuildPlan& turned, int x, int z, const std::vector<Claim>& claims, bool cached);
    void previewPlanPick(BuildPreview& bp, const std::vector<Claim>& claims);
    bool placePlanPick(float mx, float my);
    bool blueprintLoad(const std::string& name);
    void blueprintClear();
    bool blueprintKeyDown();
    bool pressOnBlueprint();
    void drawBlueprintPanel();
    void updateBlueprintEditor();
    // The Debug Room (app_debug_room.cpp): test scenes on flat ground with the game stopped, picked from its panel
    struct DebugRoom {
        bool active = false;
        bool zoned = false;       // the ground is a test's zones (zonedFlatSource), not the flat room: made flat again for the next scene
        int scene = 0;            // a DebugScene
        bool clockRuns = false;   // the hour goes by at DEBUG_ROOM_HOUR_SECONDS a game hour
        bool folded = true;       // the panel starts folded to its title bar (+ opens it)
        bool hideMenus = false;   // only the world is drawn (F1, or the panel's Hide Menus); a click brings the menus back
        // The places in the scene worth a close look, the first where the camera starts. Next View (or V) goes round them.
        struct Spot {
            std::string name;   // for capture file names: capture_<scene>_<spot>_...
            float x = 0.0f, z = 0.0f;
            float distance = 14.0f;
        };
        std::vector<Spot> spots;
        int spot = 0;
        // A live scene (Combat) runs the game: from Start until Pause, at `speed` times, and Reset sets it out again
        // the same as before (the same seed), so a run can be repeated exactly
        bool live = false;
        bool running = false;
        int speed = 1;
        int variant = 0;              // which set-up of the scene (a Combat set-up)
        double liveSeconds = 0.0;     // game seconds run since the scene was set out
        bool started = false;         // Start was pressed once since then (the player's side has been sent in)
        // The sides of a fight, for the report: each faction there and how many it brought
        struct Side {
            int faction = 0;
            std::string name;
            int brought = 0;
        };
        std::vector<Side> sides;
        double decidedAt = -1.0;      // when only one side was left standing, or -1
        double runUntil = -1.0;       // a control `run <seconds>`: pause when liveSeconds gets here (or the fight is decided)
        double nextSeek = 0.0;        // when idle fighters are next sent at the nearest foe (liveSeconds)
        // With assist off, the room leaves every fighter to the game's own AI (no sending idle ones at the nearest foe),
        // to test that AI: see the idle recorder
        bool assist = false;
        int sideScroll = 0;    // the first side line shown, when they do not all fit the panel
        int sceneScroll = 0;   // the first scene shown in the panel's scene list
        bool autoSpeed = true;   // the Siege picks its own speed: fast while quiet (night, most asleep or still), x1 otherwise
        bool timeOpen = true;  // the panel's Time and view section unfolded (folded by itself in a live scene)
        bool helpOpen = false; // the panel's help shown (its ? button)
        float bossHealth = BOSS_HEALTH, bossDamage = BOSS_DAMAGE;   // the Siege's boss tuning (BossTuning), kept across Reset
    };
    DebugRoom debugRoom;
    void lookAtDebugSpot(int spot);
    void openDebugRoom(int scene, int variant = 0);
    void buildDebugScene(int scene, int variant = 0);
    // The Debug Room's Dialogue scene (app_diplomat.cpp): its set-up's lines played through the banner, and checked (text there, fits
    // the card). dialogueCheck gives the report and counts; chatRoomSpeed is -1 outside that scene, 0 while it stands still, else its speed.
    void playDialogueSetUp();
    std::string raidLayoutReport();   // the control channel's raidlayout (app_raid_mode.cpp)
    // The Custom scene (app_debug_custom.cpp): the playground, and the put/give/say/label/custom commands; what was put is kept in
    // customLines and done again on Reset (custom save/load keep it as control/custom/<name>.txt)
    void buildCustomScene(int variant);
    void replayCustomLines();
    // The Dungeon scene (app_debug_dungeon.cpp): the generator's pieces (makeDungeonPieces) with a unit at the start of each walk; Start
    // sends them, and each that gets there within DUNGEON_WALK_SECONDS passes. dungeonWalksReport gives the failures and where they stuck.
    struct PieceWalker {
        ObjectId unit = NO_OBJECT;
        DungeonWalk walk;
        double arrived = -1.0;   // live seconds when it got there
        float best = 1e9f;       // the nearest it has come
        double bestAt = 0.0;     // when
        float lastX = 0.0f, lastZ = 0.0f;
        float travelled = 0.0f;  // tiles walked in all (much more than the way's length: it went round in circles)
        DungeonStuckWatch stuck;
        bool stuckSeen = false;   // noticed stuck at least once
        std::string stuckText;    // the last notice's text
    };
    std::vector<PieceWalker> pieceWalkers;
    std::shared_ptr<DungeonPlan> piecesPlan;
    void buildDungeonPiecesScene(int variant);
    void startPieceWalks();
    void pieceWalksStep();
    std::string dungeonWalksReport(bool all);
    std::string customCommand(const std::string& line, bool remember = true);
    // The world commands (app_console_cmds.cpp): ids, inv, give, take, equip, tp, kill, heal, remove, war, time ...; changed: the world was
    std::string worldCommand(const std::string& line, bool& changed);
    std::vector<ObjectId> objectsNamed(const std::string& who);
    std::vector<ObjectId> thingsUnderPointer();
    std::string describeThing(ObjectId e, bool full);
    std::vector<std::string> customLines;
    // The console (~, app_console.cpp): the control channel's commands typed in the game, "here" the ground under the pointer
    struct DevConsole {
        bool open = false;
        bool swallowText = false;
        std::string text;
        std::deque<std::string> lines;
        std::vector<std::string> history;
        int historyAt = -1;   // -1: typing a new line
        int scroll = 0;       // lines up from the newest
    };
    DevConsole console;
    // The Debug View menu (F4, app_debug_view.cpp): its switches, all off again on leaving the game
    struct DebugView {
        bool open = false;
        int scroll = 0;
        std::array<bool, DEBUG_VIEW_FLAGS> on{};
    };
    DebugView debugView;
    void resetDebugView();
    bool debugFlag(DebugViewFlag f) const;
    void drawDebugView();
    void drawDebugOverlays();
    bool pressOnDebugView();
    bool wheelOnDebugView(float x, float y, float dy);
    bool debugViewKey();
    std::string debugViewCommand(const std::string& what, const std::string& value);
    bool consoleAllowed() const;
    void openConsole(bool open);
    bool consoleKey();                     // true when the key was the console's
    bool consoleText(const char* text);    // true when the typing was the console's
    void runConsole(std::string line);
    void drawConsole();
    std::string dialogueCheck(int& lines, int& cut, int& missing);
    int chatRoomSpeed() const;
    void chatCard(float& textW, int& rows);   // the banner card's text width and how many rows of a line it shows
    void startDebugRun();
    std::string debugRoomReport();
    // The idle recorder (app_debug_room.cpp): fighters that stood over a second, neither moving nor striking, while a foe
    // still stood, and why. A summary, the longest samples, and (with path set) every case written to that file.
    std::string debugIdleReport(int samples, const std::string& path);
    void recordIdle();
    // A live scene's rules each simulation step (cages, sending your units on, the end of the fight, the recorder), so a
    // run is the same at any speed and Reset or a replay repeats it exactly
    void debugRoomStep();
    // Each faction's and the worst units' results: knockouts, damage, losses, idle time
    std::string debugScoresReport(int worst);
    // A live fight's history, a sample a game second: each side's units standing (not down, caged or dead) and active (not idle)
    std::string debugHistoryReport(double every);
    void drawFightCharts();
    // The control channel (app_control.cpp): with KOBOLD_CONTROL set, commands written to control/in.txt beside the game
    // are run each frame and answered in control/out.txt, so a script can drive the game without clicking
    struct Control {
        bool on = false;
        std::string dir;
        unsigned long long readTo = 0;   // how far into in.txt has been read
        std::string partial;          // a line not yet ended
        std::string waiting;          // the command whose answer waits (run <seconds>, shot), or empty
        int waitFrames = 0;
        std::string shotWaiting;      // a shot asked for while a test runs (answered out of turn, once written), or empty
        int shotFrames = 0;
        float pointerX = -1.0f, pointerY = -1.0f;   // hover X Y: where the game takes the pointer to be (the real one is not moved); -1: the real one
    };
    Control control;
    // The text-overflow check over every start-menu screen (app_text_check.cpp; `overflow` on the control channel)
    struct TextCheck {
        bool running = false;
        std::vector<std::pair<std::string, std::function<void()>>> steps;
        size_t step = 0;
        int frames = 0;
        int screens = 0, texts = 0;
        std::vector<std::string> findings;
        std::string only;   // overflow <words>: just those screens, the last left up
        bool inGame = false;   // started in a game: its windows and panels, not the start menus
    };
    void textCheckGameSteps();
    TextCheck textCheck;
    void textCheckStart(const std::string& only = {});
    void textCheckFrame();
    void textCheckRead(const std::string& stepName);
    std::string textCheckReport() const;
    void controlStart();
    void controlFrame();
    std::string controlCommand(const std::string& line);
    void controlReply(const std::string& command, const std::string& answer);
    void debugRoomExit();
    void updateDebugRoom();
    bool debugRoomKeyDown();
    bool pressOnDebugRoom();
    bool wheelOnDebugRoom(float x, float y, float wheel);
    // The Siege scene (app_debug_siege.cpp)
    void buildSiegeScene(float cx, float cz);
    void siegeStep();
    void siegeEvent(const std::string& text);
    std::string siegeReport();
    void siegeTour(float realDt);
    void siegeSetTour(int mode);   // 0 Altars, 1 units, 2 both; the camera tour starts again
    std::string siegeEvents(int last);
    // The Tests scene (app_debug_tests.cpp, docs/test-plan.md): short cases, each set out exactly, checked once a game second and
    // stopped once it passes or can no longer pass (a cap in game seconds, and 3 real minutes at most)
    struct TestRun {
        bool running = false;    // a list of cases is being run
        bool caseDone = false;   // the current case has stopped; the next is set out on the next frame
        int current = 0;
        std::vector<int> queue;
        std::vector<std::string> results;
        Uint64 realStart = 0;    // SDL_GetTicks when the current case was set out
        double realMostMs = 0.0;   // test <name> <seconds>: the real time each case may take; 0, its own (testRealMostMs)
        double hour = 12.0;      // the hour the case's scene starts at
        bool plain = false;      // the case draws the cheapest way (plain units, no clouds, plain ground): what is drawn does not matter to it
        bool plainThemed = false;   // the plain look's default theme is set (once, as a plain test starts)
        // Stats only (F3 in the Debug Room, or the control channel's `stats on`): a plain test draws no world, only its graph and a table
        // of how each side is doing, and gives the frame to the simulation instead (as many steps as fit in STATS_ONLY_FRAME_MS)
        bool statsOnly = false;
        bool statsSound = false;    // stats only plays the game's sound (its Sound button); off, it is quiet. No other mode is muted
        bool showDesigns = false;   // stats only: each set's base plan drawn from above (the Designs button)
        // The plan shown: the next every RAID_DESIGN_CYCLE_MS, unless one was clicked in the last RAID_DESIGN_HOLD_MS
        int designShown = 0;
        uint64_t designShownAt = 0, designPickedAt = 0;
        // The plan's view, turned like the game's camera: middle drag orbits (yaw, pitch), the wheel zooms, left drag pans
        float viewYaw = 0.6f, viewPitch = 0.95f, viewZoom = 1.0f, viewPanX = 0.0f, viewPanY = 0.0f, viewLastX = 0.0f, viewLastY = 0.0f;
        bool viewPanning = false, viewOrbiting = false;
        int viewFloor = -1;   // the highest floor shown (0 the ground floor), the ones over it hidden to see in; -1 every floor
        // The case's base: its faction, Altar, units and their roles
        int faction = 0, guards = 0, military = 0;
        float cx = 0.0f, cz = 0.0f;
        std::vector<ObjectId> units;
        // What the case keeps track of while it runs
        struct State {
            std::vector<ObjectId> ids, foes;
            std::vector<Vec2> spots;
            std::map<std::string, double> at;   // when each step was first seen (live seconds)
            std::set<ObjectId> worked, keepersWorked;
            std::array<std::string, 4> trail;   // raid.materials: each door's health as it changed
            std::vector<int> perHour;
            int builtAtHour = 0, hour = -1;
            double nextLook = 0.0;
            std::string note, why;
        };
        State state;
    };
    TestRun tests;
    bool statsMuted = false;   // the sound is off for stats only (applyAudio; set each frame in update)
    // The NPC sanity watch: NPC units that went on with something else for a while under threat (their village on alarm, a foe near)
    struct SanityWatch {
        std::map<ObjectId, int> badFor;   // game seconds each has been at it
        std::vector<std::string> flagged;
        int flaggedCount = 0;
        double nextLook = 0.0;
    };
    SanityWatch sanity;
    void buildTestScene();
    ObjectId toughBear(float x, float z);
    void testBase(int faction, float x, float z, int units, int guards, bool bows, int military = 0);
    void testSettle();
    int testCheck();
    void drawRaidGraph();   // the raid tests' live graph: each set's defenders' items kept and raiders' take, by game hour
    void drawRaidStats();   // stats only: the graph full size and a table of each set
    void drawRaidPanels(float x, float y, float w, float h);
    float drawRaidProgress(float x, float y, float w, bool statsLine);   // a raid test's day, pace, time to go and bar; the y under it
    float raidProgressHeight(bool statsLine);
    void drawRaidTown(float x, float y, float w, float h);   // raid.tunnel and raid.city: the share taken, by game hour
    void drawRaidTownFigures(float x, float y, float w);
    std::string testProgress();   // the control channel's `progress`: how far the test is and how long it has to go
    Rect raidHeadingBox();        // drawn: the heading's box over the world, above the graph
    Rect raidStatsButton();       // drawn: Stats Only, in the heading's box
    Rect raidWorldButton();       // stats only: Show the World, top right
    Rect raidSoundButton();       // stats only: Sound on or off, beside it
    void drawRaidButton(const Rect& b, const std::string& label, bool on);
    bool pressOnRaidButtons(float x, float y);   // a click on any of them (and Designs): whether it was one
    double testRealMostMs() const;
    double testToGoSeconds();
    Rect raidDesignsButton();   // stats only: the button that shows or hides the base plans, top right
    Rect raidDesignsPanel();                 // where the plans are drawn: the right half under the heading
    std::vector<Rect> raidDesignChips();     // a clickable name for each set's design, at the top of the panel
    Rect raidDesignView();                   // the plan's view, under the names and the key
    Rect raidFloorButton(bool up);           // the view's Floor up and Floor down buttons, top right of it
    int raidDesignFloors();                  // the floors of the design shown
    void drawRaidDesigns();
    bool statsOnlyNow() const { return tests.statsOnly && tests.running && tests.plain && debugRoom.active; }
    void testStep();
    void startNextTest();
    void testFrame();
    std::string testCommand(const std::string& which, double realMostSeconds = 0.0);
    std::string testSummary();
    void sanityTick();
    std::string sanityReport();
    std::string siegeCommand(const std::string& what, const std::string& value);
    void drawDebugRoomPanel();
    // Nothing but the world on screen: the Debug Room's Hide Menus, or a picture run
    bool menusHidden() const {
        if (screen != Screen::Playing) return false;
        if (capture.on) return !capture.menus;   // a picture run hides them, but for its one view that tests them
        if ((bench.on || bench.quit) && bench.grass) return true;   // its last view's picture is taken as it ends
        if (groundView) return true;
        return debugRoom.active && debugRoom.hideMenus;
    }
    std::string blueprintText();
    BuildPlan blueprintPlan();
    KillUi devKill;     // the Developer panel's Kill Entity tab
    SweepUi devClean;   // and its Clean tab
    DestroyUi devDestroy;   // and its Destroy tab
    SweepUi& sweepUi();
    void sweepClick(const DeveloperLayout& L, float x, float y);
    bool killEntity(ObjectId u);
    bool cleanItem(ObjectId g);
    int killAt(float mx, float my);
    int cleanAt(float mx, float my);
    int killAll();
    int cleanAll();
    bool destroyProp(ObjectId e);
    int destroyAt(float mx, float my);
    int destroyAll();
    void updateSweepHold();
    void drawSweepTab(const DeveloperLayout& L);
    SpawnPicker devSpawn;   // the Build tab's Developer panel (its Theme tab edits the world's theme, temporarily)
    // The Developer panel's theme: what the world has saved, and what is shown now. Changes are temporary until made permanent.
    bool devThemeLoaded = false;
    bool devShowNavmesh = false;   // the Developer panel: draw the navigation regions over the ground near the camera
    bool devThemeConfirm = false;   // Make permanent was pressed once: a second press changes the world's theme
    MapTheme devSavedTheme;
    int devSavedPreset = 0;
    MapTheme devTheme;
    int devThemePreset = 0;
    std::vector<ObjectId> lastSelection;   // the selection as followSelectionSquad last saw it
    BehaviorGroupsUi groupsUi;
    StoreFilterUi storeFilterUi;
    StallUi stallUi;
    RenamePrompt rename;
    GhostsUi ghostsUi;
    MapPickUi mapPick;
    std::unique_ptr<OverviewBuilder> mapPreview;
    std::unique_ptr<LayoutPlanner> layoutPlanner;
    bool unitOpen = true;   // the Unit Panel starts open (the Debug Room folds it)
    // The three panels as they were before the Debug Room folded them, put back when it closes: Information, Squad, Unit
    std::optional<std::array<bool, 3>> foldsBeforeDebugRoom;
    UnitTab unitTab = UnitTab::Inventory;
    PanelPlace squadPlace, unitPlace, logPlace;
    bool panelLocked[PANEL_COUNT] = { true, true, true };
    std::optional<PanelId> grabWhich;
    int grabKind = 0;
    bool squadThumbDrag = false;
    float squadThumbGrab = 0.0f;
    float grabMouseX = 0.0f, grabMouseY = 0.0f;
    float grabX = 0.0f, grabY = 0.0f, grabW = 0.0f, grabH = 0.0f;

    Screen screen = Screen::Title;
    int menuSel = -1;
    Screen menuScreen = Screen::Playing;
    float menuMouseX = -1.0f, menuMouseY = -1.0f;
    Screen backScreen = Screen::Title;
    SettingsMenuState settingsUi;

    Party party{};
    PartyUi partyUi;
    // Scenarios (scenario.h): the list New Game offers, the Outpost first, and Add Custom Scenario's screen (app_scenario.cpp)
    std::vector<Scenario> scenarioList;
    int scenarioPick = 0;   // into scenarioList
    int scenarioScroll = 0;
    int scenarioDescScroll = 0;   // lines of the picked scenario's description scrolled past (a long one scrolls in its box)
    int scenarioDescFor = -1;     // the scenario that scroll is for: another one picked starts at its top
    ScenarioEditUi scenarioEdit;
    void refreshScenarios();
    const Scenario& pickedScenario() const;
    std::string scenarioTitle(const Scenario& s) const;   // the Outpost's name in the language, else the file's
    std::string scenarioAbout(const Scenario& s) const;   // what it is: the Outpost's text, else the line its maker wrote and a summary
    void openScenarioEditor();
    void drawScenarioEditScreen();
    void scenarioEditClick(float x, float y);
    void scenarioSave(bool overwriteConfirmed);
    void scenarioEditKey();
    bool scenarioMayDiscard(const std::string& step);
    void scenarioEditText(const char* text);
    void scenarioEditWheel(float x, float y, float wheel);
    void stopScenarioText();
    MapChoice pendingMap;
    Rng partyRng;

    bool gameActive = false;

    bool panelOpen = false;
    bool panelSaveMode = false;
    Screen panelFrom = Screen::Title;
    LeaveTo leaveTo = LeaveTo::Title;
    Ask ask = Ask::None;
    std::optional<SaveSummary> pendingOverwrite;
    std::optional<SaveSummary> pendingLoad;
    std::optional<SaveSummary> pendingDelete;
    bool panelLevels = false;
    std::string pickedPath;   // the save or level picked in the list
    std::optional<LevelData> pickedLevel;   // the picked level, read for its details
    bool deleteHolding = false;
    Uint64 deleteHoldStart = 0;
    Rect deleteHoldRect;
    std::string saveName;
    size_t listOffset = 0;
    int viewH = 720;

    SortKey sortKey = SortKey::Time;
    bool sortAsc = false;

    std::vector<SaveSummary> saves;

    bool running = true;
    bool screenshotPending = false;
    bool screenshotByKey = false;   // the picture pending is F12's: it says where it went, whatever else is running
    float pressX = 0.0f, pressY = 0.0f;
    float lastX = 0.0f, lastY = 0.0f;
    std::string lastTitle;

    int infoTab = 1;
    LogFilter logFilter;
    bool logFilterOpen = false;

    std::string notice;
    float noticeSec = 0.0f;
    float chatBottom = 0.0f;
    bool dialogueNoticeDue = false;   // the Debug Room's Dialogue scene: its check is put up as a notice on its first frame
    float demoTagBottom = 0.0f;   // the bottom of the DEMO play tag as last drawn (0: not shown), so the chatter goes under it   // the bottom of the diplomat chatter cards drawn this frame (0: none), so a notice goes under them
    // Screen shake (a Bomb going off near the camera): how hard (0 to 1) and until when (SDL_GetTicks); fades over SHAKE_MS
    static constexpr float SHAKE_REACH = 30.0f;
    static constexpr Uint64 SHAKE_MS = 500;
    float shakeStrength = 0.0f;
    Uint64 shakeUntil = 0;
    bool noticeIsShot = false;   // the notice says where an F12 picture went (shown with the menus hidden too, never in the next one)

    Uint64 lastTicks = 0;
    // Fades (FADE_NS long): the first screen and the game come up out of black, and a menu goes to black before the game
    // is entered from it
    bool fadingIn = true;
    Uint64 fadeInFrom = 0;   // when the first, wholly black frame was shown; 0 before it
    std::function<void()> afterFadeOut;   // set while the screen goes to black: what to do once it is
    Uint64 fadeOutFrom = 0;
    void fadeOutThen(std::function<void()> then);
    static constexpr float SIM_STEP_SECONDS = 1.0f / 60.0f;
    static constexpr int SIM_MOST_STEPS_PER_FRAME = 5;
    static constexpr int STATS_ONLY_FRAME_MS = 100;   // stats only: the simulation's share of each frame (ten frames a second drawn)
    static constexpr int SIM_FAST_FRAME_MS = 18;      // above x1: the simulation's most of each frame; with drawing (8-12 ms in War) 30+ frames a second
    Uint64 fpsSince = 0;
    int fpsFrames = 0;
    std::string fpsText = "-- FPS";
    // A measuring run (see app_bench.cpp)
    struct Bench {
        bool on = false, measuring = false, quit = false;
        int step = 0, frames = 0;
        Uint64 since = 0, measureSince = 0;
        bool clouds = true, shadows = true, varied = true;
        int renderScale = 100;
        bool grass = false;        // KOBOLD_BENCH=grass: the empty grass map at set distances, a picture of each (see app_bench.cpp)
        bool wasLogging = false;   // Debug logging as it was before, put back when a grass run ends
        double worst = 0.0;        // the slowest frame of the view being measured, in milliseconds
        Uint64 lastFrame = 0;
        Camera saved;
        double ground = 0.0, water = 0.0, cloudMs = 0.0, models = 0.0, fires = 0.0, ui = 0.0;
    };
    Bench bench;
    void benchStart();
    void benchOpenGrass();
    // The ground alone, as an empty level at noon with the menus hidden (the control commands groundview and groundtest)
    void openEmptyGround(std::shared_ptr<const ChunkSource> source, const MapChoice& choice);
    void openGroundTest();
    void benchGrassFrame();
    void benchFrame();
    // A picture run (see app_capture.cpp)
    struct Capture {
        bool on = false, quit = false;
        int step = 0;
        Uint64 since = 0;
        float focusX = 0.0f, focusZ = 0.0f;
        std::string name;   // the file the next screenshot is saved as, without its ending
        std::string room;   // the Debug Room scene being taken (its key), or empty for a new game
        bool menus = false; // the view being taken is the one with the menus, panels and names on
        // A Debug Room scene's pictures, worked out when it opens (app_capture.cpp)
        struct Shot {
            std::string name;
            float hour = 12.0f, x = 0.0f, z = 0.0f, distance = 14.0f, pitch = 0.6f, yaw = 0.8f;
            bool menus = false;
        };
        std::vector<Shot> shots;
    };
    Capture capture;
    void captureStart();
    void captureFrame();
    // The debug log (see app_debug_log.cpp): what has been written so far, and what the next overview line sums up
    struct DebugLogState {
        bool on = false;
        std::string level;
        Uint64 since = 0, lastFrame = 0;
        int frames = 0;
        double worstMs = 0.0;
    };
    DebugLogState debugLogState;
    void debugLogFrame();
    void debugLogSession();
    void debugLogBuildTest();
    SDL_Event e{};

    std::chrono::steady_clock::time_point frameStart;
    int winW = 0, winH = 0;
    float dt = 0.0f;
    std::vector<HudEntry> hud;
    float mouseX = 0.0f, mouseY = 0.0f;
    std::vector<ObjectId> unitsUnderMouse, itemsUnderMouse;
    static constexpr unsigned long long PROP_TOOLTIP_DELAY_MS = 1000;
    ObjectId hoverProp = NO_OBJECT;   // the nearest prop under the mouse, while nothing covers it
    unsigned long long hoverPropSince = 0;
    std::optional<bool> mouseOnPanels;
};
