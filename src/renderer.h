#pragma once
#include <array>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <GL/glew.h>
#include <SDL3/SDL_opengl.h>
#include "camera.h"
#include "game_tables.h"
#include "map_theme.h"
#include "look.h"
#include "sky.h"
#include "ecs.h"
#include "factions.h"
#include "game_log.h"
#include "items.h"
#include "mobs.h"
#include "model.h"
#include "terrain_mesh.h"
#include "ui_types.h"
#include "props.h"
#include "overview.h"
#include "text_cache.h"

class LoadStages;
class Terrain;
struct BuildPlan;
struct FloatingNumber;
struct TradeLabel;
struct Puff;
struct PartyMember;
struct PartyUi;
struct PartyPanels;
struct Stats;
enum class StatId : int;
struct BehaviorRule;
struct SpokenLine;
struct DialogueOption;
struct Equipment;
struct Inventory;
struct ItemStack;
struct Storage;
struct Output;
struct TradeGhost;
struct TradeStatus;
struct SidebarLayout;
struct UnitPanelLayout;
struct WorldMapLayout;
struct DialogueLayout;
struct LootLayout;
struct StorageLayout;
struct TradeLayout;
struct OptimizeAllLayout;
struct QuantityLayout;
struct DisbandLayout;
struct ItemMenuLayout;
struct AltarLayout;
struct AltarTotals;
struct AltarRow;
struct SquadsLayout;
struct UnitCardLayout;
struct TitleLayout;
struct PercentPromptLayout;
namespace render_detail { struct Vertex; struct Batch; }

#include "renderer_types.h"

class Renderer {
public:
    bool init(TTF_Font* hudFont, TTF_Font* uiFont,
              const std::function<void(float, const std::string&)>& progress = {});
    void shutdown();

    void setDayMinutes(float m) { dayMinutes_ = m; }
    // From the Graphics settings: the clouds overhead, their shadows on the ground, and ground and water tiles laid so
    // they don't repeat (off: one plain repeating tile, the cheapest)
    // The cheapest look, for long tests where what is drawn does not matter (the Debug Room's raid tests): units are flat squares of
    // their faction's color (a beast pink), not posed models, and every model is its shape in flat gray, no colors or grain; no glow,
    // flames, fire light, clouds, ground items, names, emotes, puffs or floating numbers
    void setPlainUnits(bool on) { plainUnits_ = on; }
    bool plainUnits() const { return plainUnits_; }
    void setGraphicsOptions(bool clouds, bool cloudShadows, bool variedSurfaces) {
        cloudsOn_ = clouds;
        cloudShadowsOn_ = cloudShadows;
        variedSurfaces_ = variedSurfaces;
    }
    // The time the graphics card spends on the ground, the water and the clouds, in milliseconds a frame, smoothed over
    // the last frames. Only measured while switched on.
    struct PassTimes {
        float ground = 0.0f, water = 0.0f, clouds = 0.0f;
        float models = 0.0f, fires = 0.0f, ui = 0.0f;   // the props' and units' models, the fires' glow and flames, the interface
    };
    void setPassTimers(bool on) { passTimersOn_ = on; }
    PassTimes passTimes() const { return PassTimes{ groundTimer_.ms, waterTimer_.ms, cloudTimer_.ms, modelTimer_.ms, fireTimer_.ms, uiTimer_.ms }; }
    // From the Graphics settings: the world is drawn at this percent of the window's width and height and stretched to
    // fit, which costs fewer pixels. The interface is always drawn at the window's own size.
    void setRenderScale(int percent) { renderScale_ = percent; }
    // The detail distance from the settings, in tiles: props and units past it are not drawn
    void setDetailRange(int tiles) { detailRange_ = tiles; }
    // The view distance from the settings, in tiles: ground chunks wholly beyond it from the view's centre aren't drawn
    void setViewDistance(int tiles) { viewDistance_ = tiles; }
    // How far from the camera the chunks held reach, in tiles (past that the far ground is drawn)
    void setHeldReach(float tiles) { heldReach_ = tiles; }
    std::string renderScaleText() const;
    // The distances the ground's and water's detail is drawn to, in words, for the debug log
    std::string surfaceBandsText() const;
    // For measuring: off draws the ground's and water's detail at every distance, as it was before the distance bands
    void setSurfaceBands(bool on) { surfaceBands_ = on; }
    // A test map's strip (world tiles) where the ground's kinds run evenly along x instead of by noise (kGroundFS's uKindRamp);
    // all 0: none
    void setKindRamp(float x0, float z0, float x1, float z1) {
        kindRamp_[0] = x0;
        kindRamp_[1] = z0;
        kindRamp_[2] = x1;
        kindRamp_[3] = z1;
    }
    // Shows a map's theme at once. uploadTerrain sets it from the map when one loads.
    void setMapTheme(const MapTheme& theme);

    void uploadTerrain(const Terrain& t);

    void drawLoadingScreen(float progress, int winW, int winH, const std::string& label = std::string(),
                           const std::string& category = std::string(), bool backdrop = false);
    // Black over the whole window, this opaque (0 to 1), on top of whatever was drawn this frame: for fades
    void drawBlackOver(float opacity, int winW, int winH);
    // Picks one of the loading pictures again at random, for the next loading screen
    void pickLoadingArt();

    std::vector<ObjectId> entitiesAtPixel(World& w, const Camera& cam, float mx, float my, int winW, int winH);
    std::vector<ObjectId> propsAtPixel(World& w, const Camera& cam, float mx, float my, int winW, int winH);
    std::vector<ObjectId> groundItemsAtPixel(World& w, const Terrain& t, const Camera& cam, float mx, float my,
                                           int winW, int winH);
    ObjectId nearestGroundItem(const std::vector<ObjectId>& items, World& w, const Camera& cam, float mx, float my,
                             int winW, int winH);

    void drawFrame(World& w, const Terrain& t, const Camera& cam, const Selection& sel,
                   const std::vector<HudEntry>& hud, int winW, int winH);

    void drawPivotRing(const Camera& cam, const Terrain& t, float alpha, int winW, int winH);
    struct FormationHelpEntry {
        std::string key, label;
        std::vector<Vec2> dots;   // a little picture of what it does, with -z at the top
        bool current = false;
    };
    // The Form button's popout: one entry per row, scrolled when it does not all fit
    struct FormationMenuLayout {
        Rect box;
        std::vector<Rect> rows;   // the shown rows, entry first + i
        int first = 0, count = 0;
        Rect track, thumb;        // empty when everything fits
    };
    FormationMenuLayout formationMenuLayout(const Rect& button, int count, int scroll, int winH);
    void drawFormationMenu(const FormationMenuLayout& L, const std::vector<FormationHelpEntry>& entries, float mx, float my);
    void drawFormationPreview(const Camera& cam, const Terrain& t, const std::vector<Vec2>& spots, int winW, int winH);

    void setBuildSelected(const BuildPick& pick) { buildSelected_ = pick; }
    void setBuildInClaim(bool in) { buildInClaim_ = in; }
    void setDeveloperOpen(bool on) { developerOpen_ = on; }
    void setPlanPopupOpen(bool on) { planPopupOpen_ = on; }
    void setBuildPreview(BuildPreview p) { buildPreview_ = std::move(p); }
    // The Developer panel's Show Navmesh: the ground near the camera coloured by the piece of ground each tile is in, closed tiles in red
    void setShowNavmesh(bool on) { showNavmesh_ = on; }
    // Called once a frame with the game's clock: trees take up the new day's foliage a little after the day's first hour
    void setTreeClock(double clockSeconds);
    // A tree as its variant and stage make it. False if it could not be (the plain tree model is drawn).
    bool queueTree(ObjectId e, float x, float y, float z, float size, float yawJitter, RGBA tint);
    // The cutaway: inside a building, what stands on the floors above the one looked at is left out, drawn and picked
    struct Cutaway {
        bool on = false;
        int level = 0;
        std::unordered_set<long long> tiles;   // the building's tiles, by tileKey
    };
    void setCutaway(Cutaway c) { cutaway_ = std::move(c); }
    // Whether the cutaway leaves out what stands on this tile on this floor
    bool tileCutAway(int x, int z, int level) const { return cutaway_.on && level > cutaway_.level && cutaway_.tiles.count((long long)z * 1000003LL + x) > 0; }   // tileKey
    // Whether the cutaway leaves this out
    bool cutAway(World& w, ObjectId e) const;
    // Whether a click can't reach this: left out by the cutaway, or under the floor looked at
    bool pickHidden(World& w, ObjectId e) const;
    void drawBuildPreview(const Terrain& t);
    void drawNavmesh(World& w, const Terrain& t, const Camera& cam);
    void drawBuildSection(const SidebarLayout& L, float mx, float my);

    void drawActionCrystal(const Camera& cam, const Terrain& t, float x, float z, float alpha, int storey, int winW, int winH);
    // A pillar of light from the sky down to (x, z), as a boss lands: a glowing column, brightest at the ground, faded by alpha
    void drawLightPillar(const Camera& cam, const Terrain& t, float x, float z, float alpha, int winW, int winH);

    // renameText: the squad name being typed, or null when no squad is being renamed
    void drawUnitPanel(World& w, const UnitPanelLayout& L, const std::vector<ObjectId>& units, bool running,
                       int repView, const std::string* renameText = nullptr, int floorLevel = 0, bool floorManual = false, bool formOpen = false,
                       const std::string* factionNameEdit = nullptr);
    void drawWorldMap(const WorldMapLayout& L, const std::vector<MapDot>& dots, float cx, float cz, float span,
                      const WorldMapMarks& marks);
    void drawDialogue(const DialogueLayout& L, const std::vector<SpokenLine>& convo,
                      const std::vector<DialogueOption>& options);
    // Kept for a text and width asked about again (a panel's help text is wrapped every frame it shows), until the font changes
    std::vector<std::string> wrapListText(const std::string& text, float maxW);
    // The same in the UI font (word by word; a word wider than the line, as in Chinese, breaks between characters)
    std::vector<std::string> wrapUiText(const std::string& text, float maxW);
    // How tall the notice bar is for this text (it wraps to the window), from its top
    float noticeHeight(const std::string& text, int winW, int winH);
    std::vector<std::string> wrapListTextUncached(const std::string& text, float maxW);
    std::unordered_map<std::string, std::vector<std::string>> wrapListCache_;
    const void* wrapListFont_ = nullptr;
    int drawStatsTab(const SidebarLayout& L, const Stats& stats, float mx, float my, bool mob = false);
    void drawStatTip(const Stats& stats, StatId stat, float mx, float my);
    void drawInventorySidebar(const SidebarLayout& L, World& w, ObjectId unit, float mx, float my,
                              int dimSlot, int dimGear, int dragItem, bool editable);
    void drawBehaviorTip(const SidebarLayout& L, World& w, ObjectId unit, float mx, float my);
    // The text-overflow check (App's `overflow` control command): while on, every text drawn and every panel, box and button
    // plate is noted with where it went and in what order, to find text that runs out of its box, under a button or off the screen.
    // A scrim starts over: what lies under it was checked on its own screen.
    struct TextAuditText { std::string text; Rect r; Rect clip; bool clipped = false; int order = 0; std::string full; };   // full: what a cut-short text was
    // coveredAt: when a window drawn later first covered part of it; text drawn after that is the window's, not this box's
    struct TextAuditBox { Rect r; int order = 0; bool button = false; int coveredAt = 0x7fffffff; };
    struct TextAudit {
        bool on = false;
        bool world = false;   // drawing labels that belong to the world (names over heads, floating numbers): not menu text, not noted
        int order = 0;
        std::vector<TextAuditText> texts;
        std::vector<TextAuditBox> boxes;
        std::vector<std::pair<std::string, Rect>> dropped;   // wrapped text whose last lines did not fit its box, and the box
    };
    TextAudit textAudit;
    void auditText(const std::string& s, float x, float y, float w, float h) {
        if (textAudit.on && !textAudit.world && !s.empty() && w > 0.0f && h > 0.0f) {
            const auto cut = truncated_.find(s);
            textAudit.texts.push_back({ s, Rect{ x, y, w, h }, clip_, clipOn_, ++textAudit.order, cut != truncated_.end() ? cut->second : std::string() });
        }
    }
    void auditDropped(const std::string& s, const Rect& box) {
        if (textAudit.on) textAudit.dropped.push_back({ s, box });
    }
    // A panel drawn over what is already there (a window over a menu): what it mostly covers is behind it, not in it
    void auditCover(const Rect& r);
    void auditBox(const Rect& r, bool button) {
        if (!textAudit.on || textAudit.world || r.w <= 0.0f || r.h <= 0.0f) return;
        Rect seen = r;   // a box in a clipped list is only the part that shows
        if (clipOn_) {
            const float x0 = std::max(r.x, clip_.x), y0 = std::max(r.y, clip_.y);
            const float x1 = std::min(r.x + r.w, clip_.x + clip_.w), y1 = std::min(r.y + r.h, clip_.y + clip_.h);
            if (x1 <= x0 || y1 <= y0) return;
            seen = Rect{ x0, y0, x1 - x0, y1 - y0 };
        }
        textAudit.boxes.push_back({ seen, ++textAudit.order, button });
    }
    Rect clip_{};
    bool clipOn_ = false;
    void beginClip(const Rect& r);
    void endClip();
    void drawDraggedStack(float mx, float my, int item, int count);
    void drawItemCell(const Rect& r, int item, int count, float alpha = 1.0f);
    void drawPauseBar(bool hint);
    float pauseBarHeight(bool hint);
    void drawTradeLabels(const std::vector<TradeLabel>& labels, World& w, const Camera& cam, int winW, int winH);
    void drawPuffs(const std::vector<Puff>& puffs, const Camera& cam, int winW, int winH);
    void drawUiTextLarge(const std::string& s, float cx, float cy, float scale, RGBA tint);
    void drawLoot(const LootLayout& L, const std::string& name, const Equipment* worn, const Inventory* inv, float mx, float my);
    void drawStorage(const StorageLayout& L, const std::string& propName, const std::string& hint,
                     const Storage* storage, const Output* output, const std::string& status, int dragFrom,
                     float mx, float my, const std::string& toggleLabel = std::string(), int scroll = 0);
    void drawEmotes(World& w, const Camera& cam, int winW, int winH, bool playerNames, bool otherNames);
    void drawPropEmotes(World& w, const Camera& cam, int winW, int winH);
    void drawHoverCue(World& w, const Camera& cam, int winW, int winH, ObjectId u, EmoteId emote, bool namesShown);
    void drawPropProgress(World& w, const Camera& cam, int winW, int winH);
    void drawTrade(const TradeLayout& L, const std::string& npcName, const std::string& yourName, const Inventory* npcInv,
                   const std::vector<TradeGhost>& theirs, const std::vector<TradeGhost>& yours, int dragFrom,
                   const TradeStatus& status, bool showValue, float mx, float my);
    // The altar's roster. cols: each column's units, ghosts (units moving into it) included
    void drawAltarRoster(World& w, const AltarLayout& L, const std::array<std::vector<ObjectId>, 3>& cols,
                         const std::map<ObjectId, int>& moves, const AltarTotals& totals, ObjectId pinned, float mx, float my);
    // Manage Squads. heads: each column's squad name; totals: the line under the title (warn: drawn as a warning)
    struct SquadsRosterText {
        std::array<std::string, 2> heads, counts;
        std::array<bool, 2> full{};
        std::string totals;
        bool warn = false;
        bool canApply = false;
        int moveCount = 0;
    };
    void drawSquadsRoster(World& w, const SquadsLayout& L, const std::array<std::vector<ObjectId>, 2>& cols,
                          const std::map<ObjectId, int>& moves, const SquadsRosterText& text, ObjectId pinned, float mx, float my);
    // One unit's row in the roster or Manage Squads: portrait, name, levels, a tag at its right, and the move arrow
    // (pointing right, or left). A ghost is a unit moving in, until Apply.
    void drawRosterRow(World& w, const AltarRow& r, ObjectId u, bool ghost, const std::string& tag, bool pointRight,
                       const char* moveTipKey, ObjectId pinned, float mx, float my);
    void drawUnitCard(World& w, ObjectId u, const UnitCardLayout& C);
    // Appease Ghosts. ghosts: the Graveyard's ghosts in the order shown
    void drawGhostsWindow(World& w, const AltarLayout& L, const std::vector<ItemStack>& bones, const std::vector<size_t>& ghosts,
                          int bonesTotal);
    // Arrows over the units a box would select, while it is dragged
    void drawSelectArrows(World& w, const Camera& cam, const std::vector<ObjectId>& units, int winW, int winH);
    void drawOptimizeAll(const OptimizeAllLayout& L, int unitCount, int attackShare, const std::array<bool, 3>& toggles);
    void drawQuantityPrompt(const QuantityLayout& L, const std::string& itemName, int chosen, int available);
    void drawDisband(World& w, const DisbandLayout& L, ObjectId unit, float held);
    void drawNotice(const std::string& text, int winW, int winH, float top = -1.0f);   // top: below 0 for its usual place
    // With the labels, the menu is as wide as the longest needs
    ItemMenuLayout itemMenuLayout(float x, float y, int buttonCount, int winW, int winH, const std::vector<std::string>& labels = {});
    void drawItemMenu(const ItemMenuLayout& L, const std::vector<std::string>& labels, float mx, float my);

    void drawGroundLabels(World& w, const Terrain& t, const Camera& cam, int winW, int winH, float mx, float my);
    ObjectId groundItemAtPixel(World& w, const Terrain& t, const Camera& cam, float mx, float my, int winW, int winH,
                             bool labels = true);
    void drawGroundItemName(World& w, const Camera& cam, int winW, int winH, ObjectId item);

    void drawUnitNames(World& w, const Camera& cam, int winW, int winH, bool players, bool others);
    // barRow: the line (from 0) drawn over a bar filled barFill, with a mark at barMark; -1 for none
    void drawPropTooltip(const std::vector<std::string>& lines, float mx, float my, int barRow = -1, float barFill = 0.0f, float barMark = 0.0f,
                         bool barLit = false);
    void showItemTooltip(int item, int count, float mx, float my) { drawItemTooltip(item, count, mx, my); }

    void drawFloatingNumbers(const std::vector<FloatingNumber>& floats, const Camera& cam, int winW, int winH);
    GameLogLayout gameLogLayout(int winW, int winH, int tab, bool filterOpen, int offset, int lineCount,
                                    bool collapsed = false, const PanelPlace& place = PanelPlace{});
    void drawGameLog(const GameLogLayout& L, const std::vector<const LogLine*>& rows, const LogFilter& filter,
                       float mx, float my, const InfoTime& time = InfoTime{});
    // The Game tab's Filter menu, drawn after the other panels so that it is over them
    void drawGameLogFilter(const GameLogLayout& L, const LogFilter& filter, float mx, float my);

    void drawPartySetup(const std::vector<Button>& buttons, const std::vector<PartyMember>& p, const PartyUi& ui,
                        const PartyPanels& P, float mx, float my);
    void drawUnitPicture(int sprite, const Rect& r);
    // A diplomat's picture (an index into diplomats())
    void drawDiplomatPicture(int diplomat, const Rect& r, RGBA tint = RGBA{ 1.0f, 1.0f, 1.0f, 1.0f });
    void drawUnitModelPreview(int sprite, const Rect& r, float yaw);
    void drawMobPreview(MobKind kind, const Rect& r, float yaw);
    void drawModelPreview(const Model* m, const Rect& r, float yaw);
    // A Building Blueprint's pieces drawn as the game draws them, turned by yaw about the middle of the building and looked down
    // on, in r (the Build tab's Building Blueprint popout). The pieces' places are worked out once for each plan (forgetPlanPreview
    // makes it do so again).
    void drawPlanPreview(const BuildPlan& plan, const Rect& r, float yaw);
    void forgetPlanPreview() { planKey_.clear(); }
    const TextTex& mobPicture(MobKind kind) const;

    void beginUi(int winW, int winH);
    void endUi();
    void drawTitleBackground();
    void drawTitleHeader(const TitleLayout& L, const std::string& first, const std::string& second,
                         const std::vector<std::string>& news);
    void drawMenuItem(const Rect& r, const std::string& label, const std::string& sub, bool selected, bool enabled);
    void drawTitleFooter(const Rect& footer, const std::string& left, const std::string& right);
    void drawThemedPanel(const Rect& r);
    void setWorldPreview(int px, const std::vector<uint8_t>& rgba);
    void drawWorldPreview(const Rect& r);
    std::string fitListText(const std::string& text, float maxW) { return fitText(text, maxW, false); }
    // The same, telling the whole text when the pointer is over tipArea
    std::string fitListTextTip(const std::string& text, float maxW, const Rect& tipArea) { return fitTextTip(text, maxW, tipArea); }
    void drawUiTris(const std::vector<UiVert>& v);
    void drawRectGradientH(const Rect& r, RGBA left, RGBA right);
    void noteHover(const Rect& r);
    void setTitleFont(TTF_Font* font);
    void hoverFrameStart() { hoverAny_ = false; }
    bool hoverFrameEnd();
    void drawRect(const Rect& r, RGBA c);
    // The fires of the props in view this frame (props.txt flag fire): flames, and a warm glow as their light
    struct FireSpot {
        float x, y, z, size, seed;
        float energy = 0.0f;   // 0 to 1: a motivated faction's Altar burns bigger, brighter and quicker
        float floorY = -1e9f;  // the ground its glow lies on when that is not at the flames' own height (a torch hung high on a wall, or carried)
        bool lit = false;      // over the Motivation threshold: its flames rise much higher
        int kind = 0;          // 0 a fire; 1 a glow (props.txt's glow flag: its own color, no flames); 2 a glow with sparkles rising;
                               // 3 an item's glint on the ground (drawn after the lights are gathered: it lights nothing)
        float rgb[3] = { 1.0f, 0.56f, 0.24f };   // a glow's color
    };
    std::vector<FireSpot> fires_;
    std::vector<ObjectId> nearProps_;   // the props near the camera, looked at by the frame's drawing
    TextTex glow_;   // a soft round spot, bright in the middle
    void drawFires(const Camera& cam);
    // A straight line and a filled circle, in pixels (the Adjust tool's widget)
    void drawLine2D(float x0, float y0, float x1, float y1, float thick, RGBA c);
    void drawDisc(float x, float y, float radius, RGBA c);
    void drawRoundedRect(const Rect& r, float radius, RGBA c);
    void drawUiIcon(int icon, const Rect& r, RGBA tint = RGBA{ 1.0f, 1.0f, 1.0f, 1.0f });
    void drawIconText(float x, float y, float h, int icon, const std::string& text, RGBA tint);
    void drawIconLabel(const Rect& r, int icon, const std::string& text, RGBA tint, bool uiFont);
    void drawTitleBar(const Rect& bar, int icon, const std::string& title);
    void drawCollapseButton(const Rect& r, bool collapsed);
    void drawCloseButton(const Rect& r);
    void drawReputationList(World& w, const UnitPanelLayout& L, int repView);
    void drawSquadGrid(World& w, const UnitPanelLayout& L, const std::string* renameText);
    // The Faction tab's Settings: your faction's name and each rule, with an Edit button. factionNameEdit: the name being typed, or null.
    void drawFactionSettings(World& w, const UnitPanelLayout& L, const std::string* factionNameEdit);
    void drawLockButton(const Rect& r, bool locked);
    void drawButton(const Rect& r, const std::string& label, bool enabled, bool hovered);
    // The same, lit by the pointer being over it (what nearly every button wants)
    void drawButton(const Rect& r, const std::string& label, bool enabled = true);
    // A button that stays lit while on (a tool or tab that is picked), as well as when the pointer is over it
    void drawToggleButton(const Rect& r, const std::string& label, bool on, bool enabled = true);
    // Every button's plate (its fill, the stripe down its left and the bevel), for a button that draws its own face: lit when hovered,
    // picked or on. And the ink for its label.
    void drawButtonPlate(const Rect& r, bool enabled, bool lit, float stripeW, bool hot);
    RGBA buttonInk(bool enabled, bool lit, bool on);
    bool mouseOver(const Rect& r) const { return r.contains(mouseX_, mouseY_); }
    enum class TextAlign { Left, Center, Right };
    // Text in the middle of a box's height, cut to fit with the whole of it as the tip when the pointer is over it
    void drawTextIn(const Rect& r, const std::string& text, RGBA tint, TextAlign align = TextAlign::Left, float inset = 0.0f);
    // A window's chrome: a scrim over the game, the panel, the gold title and the close button (none when close is empty)
    void drawWindowFrame(const Rect& box, const Rect& title, const Rect& close, const std::string& text, bool scrim = true);
    // A list row at rest, under the pointer (hot) or picked (on)
    void drawRow(const Rect& r, bool hot, bool on = false);
    // A row with a check box and its label
    void drawCheckRow(const Rect& r, const std::string& label, bool on);
    // The background of a place to type, lit while being typed in
    void drawField(const Rect& r, bool active);
    // The depth every button has: a sheen over its top half, a lighter top edge and a darker bottom edge. Drawn over the button's fill.
    void drawBevel(const Rect& r, float strength = 1.0f);
    // A box with a 1 pixel border
    void drawBorderedBox(const Rect& r, RGBA border, RGBA fill);
    void drawScrollBar(const Rect& track, const Rect& thumb, bool hot = false);
    void drawScrim();
    void drawUiText(const std::string& s, float x, float y, RGBA tint);
    void drawUiTextCentered(const std::string& s, float cx, float y, RGBA tint);
    void setMouse(float x, float y) { mouseX_ = x; mouseY_ = y; }
    void noteTip(const std::string& full, const Rect& area);
    // A disc or ring on screen (from and to are turns in radians), and an item's picture centred at a point: the Research tree's nodes
    void uiRing(float cx, float cy, float outer, float inner, RGBA color) { drawRing(cx, cy, outer, inner, 0.0f, 6.2831853f, color); }
    void uiItemPicture(float cx, float cy, int item, float alpha) { drawItemPictureAt(cx, cy, item, alpha); }
    void drawUiTextInBox(const std::string& s, const Rect& box, RGBA tint);
    void drawUiTextScaled(const std::string& s, float x, float y, float k, RGBA tint);
    std::string fitShrinkText(const std::string& s, float boxW);
    float fitShrinkScale(const std::string& shown, float boxW, float boxH);
    float uiTextWidth(const std::string& s);
    float uiTextHeight(const std::string& s);
    float profileCardHeight(int H);

    void setListFont(TTF_Font* font);
    void setFonts(TTF_Font* hud, TTF_Font* ui, TTF_Font* list);
    void setMenuFonts(TTF_Font* hud, TTF_Font* ui, TTF_Font* list);
    void setMenuText(bool on) { text_.setMenuText(on); }
    bool menuText() const { return text_.menuText(); }
    void drawBigText(const std::string& text, float cx, float cy, float h, RGBA tint);

    void drawListText(const std::string& s, float x, float y, RGBA tint);
    // List text in a box: whole if it fits; else shrunk (to 60% at the least); else cut short as well. Its whole self is the tip.
    void drawListTextIn(const Rect& r, const std::string& text, RGBA tint, bool centered = true, float minScale = 0.6f);
    // Wrapped list text in a box, from its top: shrunk a little (to 70% at the least) when it needs more lines than the box has
    void drawListTextWrapped(const Rect& r, const std::string& text, RGBA tint);
    float listTextHeight(const std::string& s);
    float listTextWidth(const std::string& s);
    void drawListButton(const Rect& r, const std::string& label, bool hovered);
    void drawHoldButton(const Rect& r, const std::string& label, float fill);

    // A small picture of the world as last drawn, without the UI, kept beside a save to show in the save list
    // (renderer_preview.cpp). The next drawFrame takes it.
    void requestSceneGrab() { grabWanted_ = true; }
    // The latest picture, or null if none has been taken yet
    const std::vector<uint8_t>* sceneGrab(int& w, int& h) const;
    // What drawSavePreview shows: a saved picture file, or the latest grab. False if there is nothing to show.
    bool previewFromFile(const std::string& path);
    bool previewFromGrab();
    void drawSavePreview(const Rect& r);
    void forgetPreview() { previewKey_.clear(); }   // a picture file was written: read it again next time
    void releasePreviewGl();

private:
    void grabScene();
    bool grabWanted_ = false;
    std::vector<uint8_t> grab_;
    int grabW_ = 0, grabH_ = 0;
    unsigned grabCount_ = 0;
    GLuint grabFbo_[2] = { 0, 0 };
    GLuint grabTex_[2] = { 0, 0 };
    GLuint previewTex_ = 0;
    std::string previewKey_;
    bool previewShown_ = false;

    bool initGl();
    void loadLoadingArt();
    void loadPictures(LoadStages& stages);
    void loadUnitModels(LoadStages& stages);
    void loadMobArt(LoadStages& stages);
    void initSky();
    void makeTexels();
    void loadPropModels(LoadStages& stages);

    std::string fitText(const std::string& text, float maxW, bool ui);
    std::string fitTextTip(const std::string& text, float maxW, const Rect& tipArea);
    void drawBehaviorSection(const SidebarLayout& L, const std::vector<BehaviorRule>& rules, const std::string& task,
                             float mx, float my, bool editable, const std::array<bool, 4>& modes = {});
public:
    void drawPercentPrompt(const PercentPromptLayout& P, const std::string& title, const std::string& typed,
                           const std::string& range, const std::string& error, float mx, float my);

private:
    void drawSidebarScrollBar(const SidebarLayout& L);
    void drawWrappedText(const std::string& text, const Rect& box, RGBA tint);
    enum class CellLight { UnderMouse, WhenFilled };
    int drawStackGrid(const Rect& area, const std::vector<Rect>& cells, const ItemStack* stacks, size_t stackCount,
                      int skip, float mx, float my, CellLight light = CellLight::UnderMouse);
    void drawInteractionHeader(const Rect& bar, const Rect& nameBox, const std::string& name);
    void drawSmallButton(const Rect& r, const std::string& label, bool enabled, bool hovered);
    void drawRectGradient(const Rect& r, RGBA top, RGBA bottom);
    float digitCellWidth();
    float clockTextWidth(const std::string& s);
    void drawClockText(const std::string& s, float x, float y, RGBA tint);
    void drawItemTooltip(int item, int count, float mx, float my, const Equipment* compareTo = nullptr);
    float tipWidth(const std::vector<TipRow>& rows);
    float tipHeight(size_t rowCount);
    void drawTip(const std::vector<TipRow>& rows, float x, float y, float width);

    void drawQuadVerts(GLuint tex, const float* v, RGBA tint);
    void drawColorTris(const render_detail::Vertex* v, size_t count, const Mat4& mvp);
    void drawColorTris(const render_detail::Batch& b, const Mat4& mvp);
    void drawTexture(GLuint tex, float x, float y, float w, float h, RGBA tint);
    void drawPortrait(const TextTex& g, const Rect& square, float saturation);
    void drawUiQuad(GLuint tex, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
                    RGBA tint);
    void drawDot(float cx, float cy, float d);
    void pollOverview();
    OverviewBuilder overview_;
    const TextTex& uiIconTexture(int icon) { return uiIcons_.get(icon); }
    PictureCache uiIcons_{ "data/icon/", false, iconFile };
    GLuint overviewTex_ = 0;
    GLuint worldPreviewTex_ = 0;
    float overviewSize_ = 0.0f;
    float overviewExtent_ = 1.0f;
    GLuint dotTex_ = 0;
    GLuint dotWhiteTex_ = 0;
    float hudTop_ = 12.0f;

    const TextTex* itemTexture(int item);
    bool itemPixelSolid(int item, float u, float v);
    void drawItemPicture(const Rect& cell, int item, float alpha);
    void drawItemPictureAt(float cx, float cy, int item, float alpha);
    void drawFitted(const TextTex& g, const Rect& r, RGBA tint);

    void drawGlyph(const TextTex& g, float x, float y, float z, float h, RGBA tint);
    void drawLyingGlyph(const TextTex& g, float x, float y, float z, float h, RGBA tint, float toward);
    void setSaturation(float sat);
    float unitTop(World& w, ObjectId u);
    float unitHover(World& w, ObjectId u) const;
    float bedLift(World& w, ObjectId u) const;
    struct UnitPose {
        bool lying = false;
        bool carried = false;
        float lift = 0.0f;
    };
    UnitPose unitPose(World& w, ObjectId e) const;

    void drawModel(const Model& m, float x, float y, float z, float targetSize, float yaw = 0.0f);

    void drawHud(const std::vector<HudEntry>& lines, int winW, int winH);

    const TextTex& unitGlyph(World& w, ObjectId e) const;

    void drawGroundItems(World& w, const Terrain& t, const Camera& cam);

    struct GroundStack {
        Rect box;
        std::vector<ObjectId> items;
        std::vector<std::string> names;
        std::vector<Rect> rows;
        float dist2 = 0.0f;
    };
    std::vector<GroundStack> groundStacks(World& w, const Terrain& t, const Camera& cam, int winW, int winH);
    static bool topLabelRow(const std::vector<GroundStack>& stacks, float mx, float my, size_t& stack, size_t& row);

    const TextLine& uiLine(const std::string& s) { return text_.ui.line(s); }
    const TextLine& listLine(const std::string& s) { return text_.list.line(s); }
    void drawFontText(TextFont& f, const std::string& s, float x, float y, RGBA tint);

    GLuint colorProgram_ = 0, glyphProgram_ = 0;
    GLint uMVPColor_ = -1, uMVPGlyph_ = -1, uTint_ = -1, uSat_ = -1, uShine_ = -1, uFaction_ = -1, uHue_ = -1;

    GLuint dynVao_ = 0, dynVbo_ = 0;
    BuildPick buildSelected_;
    bool buildInClaim_ = false;
    bool planPopupOpen_ = false;   // the Build tab's Building Blueprint popout is open
    bool developerOpen_ = false;   // the Build tab's Developer spawn panel is open
    BuildPreview buildPreview_;
    bool showNavmesh_ = false;
    Cutaway cutaway_;
    GLuint glyphVao_ = 0, glyphVbo_ = 0;
    // glyphVbo_ holds GLYPH_RING_QUADS quads, each drawn from a place of its own: writing over one the card may still be reading
    // makes the driver wait for it. When the ring is full it is handed back to the driver and started again.
    // Set by drawFrame for drawTerrain to call once the ground and sea floor are down (the sky only fills what they left)
    std::function<void()> skyLater_;
    static constexpr int GLYPH_RING_QUADS = 4096;
    int glyphRingAt_ = 0;
    // Soft glowing quads (fires) with a color each, all drawn in one call
    GLuint glowProgram_ = 0, glowVao_ = 0, glowVbo_ = 0;
    GLint uMVPGlow_ = -1;
    std::vector<float> glowScratch_;
    struct TerrainChunk {
        GLuint vao = 0, vbo = 0, ebo = 0;
        GLsizei indexCount = 0;
        int step = 0;
        int nbStep[4] = { 0, 0, 0, 0 };
        bool stale = false;   // the chunk's data changed since the mesh was made
        uint32_t version = 0;
        ChunkBounds bounds{};
        // Each tile's ground color, CHUNK_TILE_APRON tiles past the chunk's edges too, so kGroundFS can draw the line between two
        // kinds of ground where it likes rather than along the tiles' grid
        GLuint tiles = 0;
    };
    static constexpr int CHUNK_TILE_APRON = 2;
    // The slots of the chunks the terrain holds, by chunk id, made as they are wanted and given back when the chunk is let go: a map's size sets
    // nothing here, only what is held round the camera
    std::unordered_map<int, TerrainChunk> chunks_;
    // The far ground in one coarse mesh, drawn past the chunks: the whole world's (Terrain::farField), or a window of it (below)
    GLuint farVao_ = 0, farVbo_ = 0, farEbo_ = 0;
    GLsizei farIndexCount_ = 0;
    const void* farFor_ = nullptr;   // the whole world's ground that farVao_ is the mesh of; null for a window, or nothing
    // The far ground in square patches (terrain_mesh.h), each a run of the index buffer with the box it fills: only the patches in view and in the
    // ring between the chunks held and the view distance are sent to the card (the whole of it is two million triangles on a big map)
    std::vector<FarPatch> farPatches_;
    // A map so big that one mesh of all of it (a fixed number of corners, so as far apart as the map is big) is coarser than a window of it with
    // the corners as close as the view distance asks (farWindowSpacing) has the far ground as that window, which follows the camera: asked for
    // from the map's source and made into a mesh on another thread, and swapped in when it is ready, so that the ground past what is held
    // is as fine on a map of 65536 tiles as on one of 8192.
    struct FarWindow {
        int spacing = 0;                // tiles between its corners; 0: none
        int originX = 0, originZ = 0;   // the tile its first corner is at
    };
    struct FarWindowMesh {
        FarWindow window;
        FarMesh mesh;
        float waterY = 0.0f;                     // the water level it was made for (farWaterLevel)
    };
    // The level of the water over the ground, or over a void of the line the ground is cut off at: buildFarMesh keeps ground that is above it
    // above it, so land a little over the sea is not drawn as sea past the chunks
    float farWaterLevel(const Terrain& t) const;
    float farWaterY_ = 0.0f;                     // the level the held far ground was made for
    FarWindow farWindowHeld_;                    // the window farVao_ is the mesh of (spacing 0: it is not a window)
    std::future<std::shared_ptr<FarWindowMesh>> farWindowJob_;
    std::shared_ptr<std::atomic<bool>> farWindowCancel_;
    bool farWindowFailed_ = false;                // the map's source can't make a window: it is not asked again
    // True if there is a window mesh to draw (which may be an older one, until the one being made is ready)
    bool updateFarWindow(const Terrain& t, const Camera& cam, int spacing);
    void startFarWindow(const Terrain& t, const Camera& cam, int spacing);
    void cancelFarWindow();
    void releaseFar();
    void uploadFarMesh(const FarMesh& mesh, float waterY);
    void buildFar(const Terrain::FarField& f, const Terrain& t);
    int terrainSize_ = 0;
    int chunksPerSide_ = 0;
    ChunkMesh chunkScratch_;
    void releaseTerrain();
    void releaseChunk(TerrainChunk& c);
    void buildChunk(const Terrain& t, const ChunkData& c, int id, int step, const int* nbStep);
    void prepareSurfaces(const Terrain& t, const Camera& cam);
    SkyLight frameSky_;   // the light on the ground and the water this frame (prepareSurfaces)
    void drawTerrain(const Terrain& t, const Camera& cam);

    // The uniforms of kSurfaceCommon, which the ground, water and cloud shaders all have
    struct SurfaceUniforms {
        GLint origin = -1, noise = -1, varied = -1, salt = -1, macro = -1, cloudShadow = -1, shadowSun = -1;
        GLint cloudShift = -1, cloudScale = -1, cloudHeight = -1, cloudOpacity = -1, cloudCover = -1, bands = -1;
        void find(GLuint prog);
    };
    struct TerrainShader {
        GLuint prog = 0;
        GLint viewProj = -1, eye = -1, seaY = -1, depthScale = -1, rockRgb = -1, rockSlope = -1, sunDir = -1;
        GLint voidCut = -1, groundTint = -1, tintAmount = -1, hole = -1;
        GLint sunLight = -1, ambient = -1, underwater = -1, fogColor = -1, fog = -1, tile = -1;
        GLint tileShift = -1, tileSize = -1, patch = -1, region = -1, kindRamp = -1;
        GLint tiles = -1, tilesOrigin = -1, hasTiles = -1;
        SurfaceUniforms common;
    };
    struct SeaShader {
        GLuint prog = 0;
        GLint viewProj = -1, center = -1, half = -1, eye = -1, sunDir = -1, sunLight = -1, ambient = -1, color = -1;
        GLint glitter = -1, glow = -1, mapSize = -1;
        GLint fogColor = -1, fog = -1, time = -1, opacity = -1, pattern = -1, speed = -1, fadeStart = -1, fadeEnd = -1, tile = -1;
        GLint tileShift = -1, tileSizes = -1, evenOut = -1;
        SurfaceUniforms common;
    };
    struct CloudShader {
        GLuint prog = 0;
        GLint viewProj = -1, center = -1, half = -1, eye = -1, layer = -1, lit = -1, fogColor = -1, fog = -1;
        GLint fadeStart = -1, fadeEnd = -1, edge = -1;
        SurfaceUniforms common;
    };
    // Worked out once a frame, in doubles, for every surface shader: the point near the camera that positions are measured
    // from, where each grid of tiles falls from it, and where the drifting clouds are
    struct SurfaceFrame {
        double originX = 0.0, originZ = 0.0;
        float groundShift[2] = {}, waterShift[4] = {};
        float macro[3] = {};
        float patch[3] = {};   // where the ground's patches of each kind fall (kGroundFS's uPatch)
        float region[3] = {};  // and the wide regions that lean one way or the other (uRegion)
        float cloudShift[4] = {}, cloudScale[2] = {}, cloudHeight[2] = {}, cloudOpacity[2] = {};
        float cloudCover = 0.5f, cloudShadow = 0.0f;
        float sun[3] = { 0.0f, 1.0f, 0.0f };
        float cloudLit[3] = { 1.0f, 1.0f, 1.0f };
        float fogColor[3] = {}, fog = 0.0f;
        bool clouds = false;
    };
    void setSurfaceUniforms(const SurfaceUniforms& u) const;
    void updateSurfaceFrame(const Camera& cam, const SkyLight& sky);
    void drawClouds(const Camera& cam);
    struct FloorShader {
        GLuint prog = 0;
        GLint mapSize = -1;
        GLint viewProj = -1, center = -1, half = -1, eye = -1, ambient = -1, sunLight = -1, underwater = -1, fogColor = -1, fog = -1;
    };
    TerrainShader groundShader_;
    SeaShader seaShader_;
    FloorShader floorShader_;
    CloudShader cloudShader_;
    SurfaceFrame surfaceFrame_;
    GLuint noiseTex_ = 0;
    uint32_t surfaceSeed_ = 0;
    bool cloudsOn_ = true, cloudShadowsOn_ = true, variedSurfaces_ = true;
    bool plainUnits_ = false;
    bool surfaceBands_ = true;
    int renderScale_ = 100;
    int detailRange_ = 256;
    int viewDistance_ = 1024;
    float heldReach_ = 256.0f;
    // The walls' and doors' tiles, worked out again only when a prop or a storey is added or removed (see drawWorld)
    struct BuildingTiles {
        bool valid = false;
        uint64_t propRevision = 0, storeyRevision = 0;
        std::unordered_set<long long> walls;   // by levelKey: walls and doors
        std::unordered_set<long long> doors;   // by levelKey: doors only
        std::unordered_set<long long> perim;   // by tileKey: every tile of a Perimeter Wall or Gate
        std::unordered_set<long long> floors;  // by levelKey: upper floors
    };
    BuildingTiles buildingTiles_;
    // The world is drawn into sceneTex_ in half floats, so lights can go past white, and resolveScene turns it into what the screen
    // shows (ldrTex_): the glow of bright light (bloom), the tone curve, the color grade. Both share sceneDepth_, so what is drawn
    // after the resolve (the selection rings) is still hidden behind things.
    GLuint sceneFbo_ = 0, sceneTex_ = 0, sceneDepth_ = 0;
    GLuint ldrFbo_ = 0, ldrTex_ = 0;
    int sceneW_ = 0, sceneH_ = 0, sceneWinW_ = 0, sceneWinH_ = 0;
    bool sceneActive_ = false;
    bool sceneResolved_ = false;
    bool sceneFailed_ = false;   // the card could not make the scene's pictures: the world is drawn straight to the window
    static constexpr int BLOOM_LEVELS = 5;
    GLuint bloomFbo_[BLOOM_LEVELS] = {}, bloomTex_[BLOOM_LEVELS] = {};
    int bloomW_[BLOOM_LEVELS] = {}, bloomH_[BLOOM_LEVELS] = {};
    GLuint postVao_ = 0, bloomDownProgram_ = 0, bloomUpProgram_ = 0, toneProgram_ = 0;
    void initPost();
    void releasePost();
    void resolveScene();
    // The lights of the frame: the sky's (from frameSky_) and the fires' (from fires_), set on a program that has the lighting code
    static constexpr int MAX_POINT_LIGHTS = 32;
    int pointLightCount_ = 0;
    float pointLightPos_[MAX_POINT_LIGHTS * 4] = {};   // x, y, z, reach
    float pointLightCol_[MAX_POINT_LIGHTS * 4] = {};   // r, g, b, unused
    void gatherPointLights();
    void setLightUniforms(GLuint program) const;
    bool modelsLit_ = false;   // the world's models are lit; the blueprint and party previews are not
    GLint uLitInst_ = -1;
    bool heldDragging_ = false;
    float heldBox_[4] = {};
    std::vector<HudEntry> heldHud_;
    void beginScene(int winW, int winH);
    void presentScene();
    void releaseScene();
    void drawFrameTop(bool dragging, const float* corners, const std::vector<HudEntry>& hud, int winW, int winH);
    struct PassTimer {
        GLuint query = 0;
        bool running = false, waiting = false;
        float ms = 0.0f;
    };
    PassTimer groundTimer_, waterTimer_, cloudTimer_, modelTimer_, fireTimer_, uiTimer_;
    bool passTimersOn_ = false;
    void passTimerBegin(PassTimer& t);
    void passTimerEnd(PassTimer& t);
    GLuint groundTex_ = 0, seaTex_ = 0;
    float kindRamp_[4] = {};   // setKindRamp
    uint32_t surfaceVersion_ = 0;
    GLuint emptyVao_ = 0;
    float skySun_[3] = { 0.0f, 1.0f, 0.0f };
    bool initTerrainGl();
    void releaseTerrainGl();
    void uploadSurfaceTiles(const Terrain& t);

    TTF_Font* titleFont_ = nullptr;
    std::map<std::string, TextTex> titleWords_;
    const TextTex& titleWord(const std::string& text);
    TextTex titleLogo_;
    TextTex loadingArt_;
    bool hoverAny_ = false;
    Rect hoverNow_, hoverLast_;
    bool hoverHad_ = false;
    float titleMouse_ = 0.0f;
    unsigned long long titleMouseAt_ = 0;
    std::vector<TextTex> mobSprites_;
    std::vector<TextTex> mobProfiles_;   // data/profile/<its model, or its picture>.png, by kind
    std::array<TextTex, UNIT_SPRITE_COUNT> profilePics_{};
    std::vector<TextTex> diplomatPics_;   // data/profile/diplomat/<picture>, by diplomat
    const TextTex& unitPortrait(World& w, ObjectId e) const;
    const TextTex& unitPicture(int n) const;
    std::array<Model, UNIT_SPRITE_COUNT> unitModels_{};
    std::array<const Model*, UNIT_SPRITE_COUNT> unitModelFor_{};
    std::vector<Model> mobModels_;
    float unitHeight(World& w, ObjectId e) const;
    const Model* unitModelNumber(int n) const;
    const Model* unitModel(World& w, ObjectId e) const;
    float unitAspect(World& w, ObjectId e) const;
    Mat4 unitWorldMatrix(World& w, ObjectId e, const Model& m, float yaw) const;
    void drawUnitModel(const Model& m, const Mat4& placement);
    RGBA unitFactionTint(World& w, ObjectId e) const;
    // A boss's Coloration, in turns of hue
    float unitHue(World& w, ObjectId e) const;
    struct UnitFacing {
        float x = 0.0f, z = 0.0f;   // where it was when it last chose a way to face
        float yaw = 0.0f;
        float want = 0.0f;          // the way it is turning to
        unsigned long long idleSince = 0;
        bool settled = false;
        float settleX = 0.0f, settleZ = 0.0f;
        unsigned long long turnedAt = 0;
    };
    std::map<ObjectId, UnitFacing> unitFacing_;
    // faceAt (x, z), when given, is what it turns to (a foe it fights beside); otherwise the way it has moved
    float unitYaw(ObjectId e, float x, float z, bool idle, const float* faceAt = nullptr);
    PictureCache itemPics_{ "data/item/", true, itemPictureFile };
    PictureCache emotePics_{ "data/emote/", false, emoteFile };
    PictureCache emoteBubble_{ "data/emote/", false, emoteBubbleFile };
    const TextTex* emoteTexture(EmoteId emote);
    // An emote as it shows over a unit or a prop: the one bubble all emotes share, then the emote's picture inside its window
    // (EMOTE_WINDOW: the same shares of the bubble as tools/make_emotes.py's WINDOW)
    void drawEmote(const TextTex& pic, const Rect& r);
    TextTex pink_;
    TextTex white_;
    struct PropHop {
        unsigned made = 0;
        float start = -1.0f;
    };
    std::map<ObjectId, PropHop> propHops_;
    void drawRing(float cx, float cy, float outer, float inner, float from, float to, RGBA color);
    std::vector<Model> propModels_;
    // Trees (tree_gen.h): a model for each variant of genes and stage of the year, made when first wanted and kept while its stage is the one
    // in use. Each tree keeps its own stage, which it takes up from the year once a day, a second or so to ten after the day's first hour.
    struct TreeVis {
        int stage = 0;
        float wait = 0.0f;
        unsigned seen = 0;
    };
    std::unordered_map<ObjectId, TreeVis> treeVis_;
    std::map<int, Model> treeModels_;
    GLuint treePalette_ = 0;
    long long treeDay_ = -1;
    int treeStageNow_ = 0;
    float treeWindow_ = 0.0f;
    unsigned treeFrame_ = 0;
    unsigned long long treeTicks_ = 0;
    const Model* treeModel(int variant, int stage, int detail);
    // Trees, boulders and ore far off are one flat picture each (data/billboard/), turned to the camera in eight steps: a tree's by
    // season (FarPicture::Spring to Winter), then the Boulder and the Ore. Each has a quad of its own with the picture as its texture.
    // Loaded the first time one is that far.
    enum FarPicture { FarSpring, FarSummer, FarAutumn, FarWinter, FarBoulder, FarOre, FarPictureCount };
    std::array<TextTex, FarPictureCount> farTex_{};
    std::array<Model, FarPictureCount> farQuad_{};
    bool farPicturesTried_ = false;
    bool loadFarPictures();
    // Queues a far-off picture standing at x y z, `width` wide, facing the camera in the nearest of eight directions
    void queueFarPicture(FarPicture which, float x, float y, float z, float width, RGBA tint);
public:
    // The prop's far-off picture, if it has one and it is far enough from the camera: queued, true
    bool queueFarProp(PropKind kind, float x, float y, float z, float size, RGBA tint);
private:
    Model altarFrame_, altarBanner_;   // altar_frame.glb and altar_banner.glb: the altar in the world is these two, with the banner tinted
    // A wall's other shapes (end, straight, corner, tee, cross), for each kind with the wall_rule flag
    std::vector<std::array<Model, 5>> wallShapes_;
    // The same in iron, crystal and stone, for the kinds made of a material: [kind][material - 1][0 plain, 1.. the wall shapes]
    static constexpr int MATERIAL_MODELS = 3;
    std::vector<std::array<std::array<Model, 6>, MATERIAL_MODELS>> materialModels_;
    std::array<Model, 4> stairSteps_;   // one step of stairs in each material (by BuildMaterial), stretched to each step's height
    // A Perimeter Wall tile facing north, in each material (by BuildMaterial) for each set of sides that have another piece beside them
    std::array<std::array<Model, 16>, 4> perimeterWalls_;
    Model towerManned_;                 // a Watchtower with someone up it: the one without its ladder
    const Model& propModel(PropKind kind) const;
    GLuint modelInstProgram_ = 0;
    GLint uVPInst_ = -1;
    GLint uGrainOnInst_ = -1;
    GLint uPlainInst_ = -1;
    GLint uSkinOnInst_ = -1;
    // The pose of every skinned copy queued this frame: a row of BONE_TEXELS texels each (a joint's matrix is four), sent to the card
    // with the copies
    static constexpr int BONE_TEXELS = Skeleton::MAX_JOINTS * 4;
    std::vector<float> boneRows_;
    int boneRowCount_ = 0;
    GLuint boneTex_ = 0;
    int boneTexRows_ = 0;
    // Queues a skinned model's copy in the pose that `joints` (jointCount matrices) gives
    void queueSkinnedModel(const Model& m, const Mat4& place, RGBA faction, float sat, float hue, const float* joints);
    // What a unit is doing, for the clip it plays (idle, walk, attack), kept from frame to frame by its id
    struct UnitAnim {
        double clock = -1.0;        // the game's clock when it was last seen
        float x = 0.0f, z = 0.0f;   // where it was at anchorClock: speed is measured from there, so jostling to and fro is no walk
        double anchorClock = -1.0;
        float speed = 0.0f;         // tiles a second of game time, smoothed
        float prevSwing = 0.0f;
        int clip = -1;
        float t = 0.0f;
        int fromClip = -1;
        float fromT = 0.0f;
        float fade = 1.0f;          // 0 just changed clip, 1 all the new one
        unsigned seen = 0;
        unsigned idleLoops = 0;     // idle loops finished: picks the next idle when the model has others (idle_...)
    };
    std::unordered_map<ObjectId, UnitAnim> unitAnims_;
    unsigned animFrame_ = 0;
    std::vector<float> poseJoints_;   // scratch: one unit's joint matrices
    // The joint matrices for a unit's pose this frame, in `out` (jointCount * 16 floats)
    void unitPoseJoints(World& w, ObjectId e, const Model& m, float x, float z, std::vector<float>& out);
    // Each building material's texture, by BuildMaterial (tools/make_building_textures.py), laid over its pieces
    std::array<TextTex, 4> surfaces_{};
    GLuint instVbo_ = 0;
    // One copy of a model in the world: where it is, and the faction color and saturation a unit is drawn with
    struct ModelInstance {
        Mat4 place;
        float faction[4];
        float sat;
        float hue;   // turns of hue shift
        float pad[2];
    };
    // Every model drawn this frame, each with its copies, so each model is one draw however many copies it has. The
    // lists keep their room from frame to frame.
    std::vector<std::pair<const Model*, std::vector<ModelInstance>>> instQueues_;
    std::unordered_map<const Model*, size_t> instSlot_;
    std::vector<ModelInstance> instUpload_;
    std::vector<std::pair<float, size_t>> instOrder_;   // this frame's models with copies, nearest first: how far, and which of instQueues_
    GLuint modelInstVao(const Model& m);
    struct PlanInstance {
        const Model* model;
        Mat4 place;
    };
    std::vector<PlanInstance> planInst_;   // the plan shown in the popout, as copies of models
    std::string planKey_;
    float planFocus_[3] = {};              // the middle of it, and how far across it is
    float planSpan_ = 1.0f;
    float propHue_ = 0.0f;   // what queueModel turns a model's hue by, in turns: the Dungeon Portal in its dungeon's color
    RGBA propTint_{ 0.0f, 0.0f, 0.0f, 0.0f };   // what queueModel tints a model with: red for a building being pulled down
    void queueModel(const Model& m, float x, float y, float z, float targetSize, float yaw);
    void queueModelMatrix(const Model& m, const Mat4& place, RGBA faction, float sat, float hue = 0.0f, float bone = -1.0f);
    void queuePropModel(PropKind kind, float x, float y, float z, float targetSize, float yaw);
    // An Altar: its frame, and its banners in the color of the faction that owns it (placed as the whole altar model is)
    void queueAltar(float x, float y, float z, float targetSize, float yaw, RGBA bannerColor);
    void drawModelInstances();
    static constexpr size_t HEAVY_MODEL_TRIANGLES = 5000;
    struct ModelDrawCount {
        int models = 0, copies = 0, draws = 0;
        long long triangles = 0;                // all the triangles sent
        int heavyCopies = 0;                    // copies of models over HEAVY_MODEL_TRIANGLES triangles (the units and mobs)
        long long heavyTriangles = 0;
    } modelDraws_;
public:
    // The last frame's instanced models: how many models, copies of them, and draw calls
    std::string modelDrawText() const;
private:
    float propTop(PropKind kind) const;
    float propBaseY(World& w, ObjectId e) const;

    TextCache text_;
    Mat4 pixels_{};
    int uiW_ = 0, uiH_ = 0;
    float uiScale() const { return uiH_ / 720.0f; }
    float mouseX_ = 0.0f, mouseY_ = 0.0f;
    std::string tip_;
    // Text that fitText cut to "..." this frame, by what it shows: hovering it where it is drawn shows the whole of it as the tip
    std::unordered_map<std::string, std::string> truncated_;
    void drawTip();

    Mat4 viewProj_{};

    GLuint skyProgram_ = 0, skyVao_ = 0, skyVbo_ = 0;
    GLint uSkyInvVP_ = -1, uSunDir_ = -1, uSunAlpha_ = -1, uZenith_ = -1, uHorizon_ = -1, uSunCol_ = -1;
    GLint uMoonDir_ = -1, uMoonAlpha_ = -1, uMoonCol_ = -1, uStarAlpha_ = -1;
    float dayMinutes_ = 360.0f;
    SkyColors sky_;
    bool hasTheme_ = false;
    bool seaBounded_ = false;
    MapTheme theme_;
    Look themeLook_;
    // The weather as it is shown now, which goes to the theme's over some seconds (a theme edited, or a map changed, never jumps), and
    // the clouds' own clock, which runs as fast as the wind blows so a gust never makes them leap
    WeatherLook weatherShown_;
    double weatherAt_ = 0.0, cloudClock_ = 0.0;
    bool weatherSnap_ = true;
    SkyColors themeSky_;
    float worldTint_[3] = { 1.0f, 1.0f, 1.0f };   // the light on props and units
    GLint uSkyKind_ = -1, uBlackBelow_ = -1, uSkyBaked_ = -1, uSkyUseBaked_ = -1, uTintInst_ = -1;
    GLuint skyCube_ = 0, skyBakeFbo_ = 0;
    bool skyBakeWanted_ = true;
    Uint64 skyBakeNotBefore_ = 0;   // a theme edited while dragging a slider is baked at most this often, not on every mouse move
    void bakeSky(int skyKind, const float* zenith, const float* horizon, float stars);
    float billX_ = 0.0f, billZ_ = 0.0f;   // a point far out in front of the camera (what billboards face), NOT where the camera is
    float eyeX_ = 0.0f, eyeY_ = 0.0f, eyeZ_ = 0.0f;   // where the camera is
};
