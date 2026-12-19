// Dungeon Mode (dungeon.h): the Dungeon Lobby, the Portal, a run through a dungeon to its treasure, and back
#include "app.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <random>
#include "bombs.h"
#include "building.h"
#include "calendar.h"
#include "chunk_source.h"
#include "claims.h"
#include "commerce.h"
#include "dungeon.h"
#include "game_tables.h"
#include "items.h"
#include "level.h"
#include "selection.h"
#include "systems.h"
using namespace play;

namespace {

int dgSecondsAtX1(double gameSeconds) { return (int)std::lround(gameSeconds / SECONDS_PER_HOUR * DAY_REAL_SECONDS / 24.0); }

std::string dgMinutes(int seconds) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "%d:%02d", seconds / 60, seconds % 60);
    return buf;
}

// 12345 as 12,345
std::string dgGrouped(long long n) {
    const std::string digits = std::to_string(n < 0 ? -n : n);
    std::string out = n < 0 ? "-" : "";
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return out;
}

float flatDistSq(float ax, float az, float bx, float bz) { return (ax - bx) * (ax - bx) + (az - bz) * (az - bz); }

PropKind kindOf(const char* key) {
    PropKind k = PropKind::Barrel;
    propKindNamed(key, k);
    return k;
}

bool isKind(World& w, ObjectId e, const char* key) {
    const Prop* p = w.get<Prop>(e);
    PropKind k;
    return p && propKindNamed(key, k) && p->kind == k;
}

ObjectId firstOfKind(World& w, const char* key) {
    for (ObjectId e : w.view<Prop, Transform>()) {
        if (isKind(w, e, key)) return e;
    }
    return NO_OBJECT;
}

int plainBomb() {
    const std::vector<int>& kinds = bombItems();
    return kinds.empty() ? 0 : kinds.front();
}

// The end window and the top bar
struct DungeonHudLayout {
    Rect box, end, list, back, demo;
    int listRows = 0;
};
DungeonHudLayout layoutDungeonHud(int W, int H, float pauseBar) {
    DungeonHudLayout L;
    const float s = uiScaleFor((float)H);
    L.box = Rect{ 10.0f * s, std::max(70.0f * s, pauseBar > 0.0f ? pauseBar + 8.0f * s : 0.0f), 360.0f * s, 60.0f * s };
    L.demo = Rect{ L.box.x, L.box.y + L.box.h + 6.0f * s, 160.0f * s, 32.0f * s };
    const float ew = std::min((float)W - 40.0f * s, 540.0f * s), eh = std::min((float)H - 60.0f * s, 520.0f * s);
    L.end = Rect{ ((float)W - ew) * 0.5f, ((float)H - eh) * 0.5f, ew, eh };
    const float pad = 20.0f * s, bh = 38.0f * s, rowH = 22.0f * s;
    L.back = Rect{ L.end.x + pad, L.end.y + eh - pad - bh, ew - 2.0f * pad, bh };
    const float listTop = L.end.y + 230.0f * s, listBottom = L.back.y - 12.0f * s;
    L.list = Rect{ L.end.x + pad, listTop, ew - 2.0f * pad - 10.0f * s, std::max(0.0f, listBottom - listTop) };
    L.listRows = std::max(0, (int)(L.list.h / rowH));
    return L;
}

}   // namespace

std::string App::dungeonLobbyPath() { return saveDir() + "/dungeon_lobby.sav"; }

ObjectId App::dungeonHero() {
    for (ObjectId u : world.view<Entity, Commandable, Transform>()) {
        if (factionOf(world, u) == FACTION_PLAYER && !outCold(world, u)) return u;
    }
    for (ObjectId u : world.view<Entity, Commandable, Transform>()) {
        if (factionOf(world, u) == FACTION_PLAYER) return u;
    }
    return NO_OBJECT;
}

bool App::dungeonRunning() {
    const DungeonState& d = world.resource<DungeonState>();
    return gameActive && d.on && d.inRun && !d.reached;
}

void App::startDungeonMode() {
    const std::string path = dungeonLobbyPath();
    std::error_code ec;
    if (std::filesystem::exists(std::filesystem::u8path(path), ec)) {
        loadSave(path);
        if (gameActive && world.resource<DungeonState>().on) {
            ObjectId hero = dungeonHero();
            if (world.resource<DungeonState>().layout < DUNGEON_LOBBY_LAYOUT) {
                // A Lobby made before its pieces last changed: made again, with your character, scores and Hoard carried over
                const DungeonState kept = world.resource<DungeonState>();
                std::vector<ItemStack> hoard;
                if (const ObjectId h = firstOfKind(world, "DungeonHoard"); h != NO_OBJECT) {
                    if (const Storage* st = world.get<Storage>(h)) hoard = st->slots;
                }
                const bool had = hero != NO_OBJECT;
                SaveUnit carried = had ? captureLoneUnit(world, hero) : SaveUnit{};
                makeDungeonLobby();
                DungeonState& d = world.resource<DungeonState>();
                d.mission = kept.mission;
                d.bestScore = kept.bestScore;
                d.totalScore = kept.totalScore;
                d.done = kept.done;
                if (const ObjectId h = firstOfKind(world, "DungeonHoard"); h != NO_OBJECT) {
                    if (Storage* st = world.get<Storage>(h)) {
                        for (const ItemStack& s : hoard) {
                            if (s.item > 0 && s.count > 0) addToStore(*st, s.item, s.count);
                        }
                    }
                }
                if (had) {
                    const ObjectId fresh = dungeonHero();
                    const Transform at = fresh != NO_OBJECT ? *world.get<Transform>(fresh) : Transform{ DUNGEON_LOBBY_MID, DUNGEON_FLOOR_Y, DUNGEON_LOBBY_MID + 7.0f };
                    if (fresh != NO_OBJECT) world.destroy(fresh);
                    carried.at = at;
                    const ObjectId me = restoreLoneUnit(world, carried);
                    clearSelection(world);
                    world.add(me, Selected{});
                    focusCameraOnUnit(world, cam, me);
                }
                writeSave(dungeonLobbyPath(), lang("UILABEL_DUNGEON_LOBBY"), false);
                return;
            }
            // You start by the campfire, wherever you stood when the Lobby was saved (at the Portal, going down)
            const ObjectId fire = firstOfKind(world, "Campfire");
            if (hero != NO_OBJECT && fire != NO_OBJECT) {
                Transform* ht = world.get<Transform>(hero);
                const Transform* ft = world.get<Transform>(fire);
                ht->x = ft->x;
                ht->z = ft->z - 2.5f;
                ht->y = terrain.heightAt(ht->x, ht->z);
            }
            clearSelection(world);
            if (hero != NO_OBJECT) {
                world.add(hero, Selected{});
                focusCameraOnUnit(world, cam, hero);
            }
            return;
        }
    }
    makeDungeonLobby();
}

void App::makeDungeonLobby() {
    renderer.pickLoadingArt();
    LoadingScreen loading(window, renderer);
    loading.show(0.2f, lang("LOADING_MAP"));
    audio::stopTracks();
    resetPlayState();
    world = World{};
    terrain.open(dungeonLobbySource());
    renderer.uploadTerrain(terrain);
    rng.gen.seed((unsigned)std::chrono::steady_clock::now().time_since_epoch().count());
    loading.show(0.6f, lang("LOADING_WORLD"));
    gs = GameState{};
    gs.clockSeconds = 12.0 * SECONDS_PER_HOUR;
    const float mid = DUNGEON_LOBBY_MID;
    // Everything stands on the ground (makeProp puts a prop at the height it is given)
    auto ground = [&](float x, float z) { return Transform{ x, terrain.heightAt(x, z), z }; };
    auto put = [&](const char* key, float x, float z, float yaw) { return makeProp(world, kindOf(key), ground(x, z), yaw); };
    // The Altar holds the whole meadow as your claim
    const ObjectId altar = placeBuiltProp(world, terrain, PropKind::Altar, mid + 0.5f, mid + 0.5f, 0.0f, FACTION_PLAYER);
    if (altar != NO_OBJECT) world.add(altar, ClaimGrowth{ (int)std::ceil((DUNGEON_LOBBY_RADIUS - CLAIM_RADIUS) / CLAIM_GROWTH_STEP) });
    // The camp south of the Altar: the campfire with benches round it, the Hoard and storage for show
    const float campZ = mid + 5.0f;
    placeBuiltProp(world, terrain, PropKind::Campfire, mid + 0.5f, campZ + 0.5f, 0.0f, FACTION_PLAYER);
    put("Bench", mid + 0.5f, campZ + 3.0f, 0.0f);
    put("Bench", mid - 2.0f, campZ + 0.5f, 1.5707963f);
    put("Bench", mid + 3.0f, campZ + 0.5f, 1.5707963f);
    placeBuiltProp(world, terrain, kindOf("DungeonHoard"), mid - 4.5f, campZ - 2.5f, 0.0f, FACTION_PLAYER);
    put("Barrel", mid - 6.0f, campZ - 3.0f, 0.0f);
    put("Barrel", mid - 6.5f, campZ - 1.6f, 0.6f);
    put("LockedChest", mid + 4.5f, campZ - 2.5f, 0.0f);
    put("WoodStockpile", mid + 6.5f, campZ - 2.0f, 1.5707963f);
    put("StandingTorch", mid - 3.0f, campZ + 4.5f, 0.0f);
    put("StandingTorch", mid + 4.0f, campZ + 4.5f, 0.0f);
    // The Portal near the north edge, facing the camp, a torch either side of the way to it
    put("DungeonPortal", DUNGEON_PORTAL_X, DUNGEON_PORTAL_Z, 0.0f);
    put("StandingTorch", DUNGEON_PORTAL_X - 3.0f, DUNGEON_PORTAL_Z + 3.0f, 0.0f);
    put("StandingTorch", DUNGEON_PORTAL_X + 3.0f, DUNGEON_PORTAL_Z + 3.0f, 0.0f);
    // The cottage, its door to the south, a table and stools before it, a torch by the door
    const float cx = DUNGEON_COTTAGE_X0 + DUNGEON_COTTAGE_SIDE * 0.5f, cz = DUNGEON_COTTAGE_Z0 + DUNGEON_COTTAGE_SIDE * 0.5f;
    put("Cottage", cx, cz, 0.0f);
    put("StandingTorch", cx + 1.6f, cz + 2.8f, 0.0f);
    put("Table", cx - 0.5f, cz + 4.5f, 0.0f);
    put("Stool", cx - 1.7f, cz + 4.5f, 0.0f);
    put("Stool", cx + 0.7f, cz + 4.5f, 0.0f);
    put("WaterPump", cx - 3.5f, cz + 1.0f, 0.0f);
    // The sheep pen: fence lengths from one border tile's middle to the next, the gate in the north side; sheep inside
    for (int x = DUNGEON_PEN_X0; x < DUNGEON_PEN_X1; ++x) {
        put(x == DUNGEON_PEN_GATE_X ? "FenceGate" : "Fence", x + 1.0f, DUNGEON_PEN_Z0 + 0.5f, 0.0f);
        put("Fence", x + 1.0f, DUNGEON_PEN_Z1 + 0.5f, 0.0f);
    }
    for (int z = DUNGEON_PEN_Z0; z < DUNGEON_PEN_Z1; ++z) {
        put("Fence", DUNGEON_PEN_X0 + 0.5f, z + 1.0f, 1.5707963f);
        put("Fence", DUNGEON_PEN_X1 + 0.5f, z + 1.0f, 1.5707963f);
    }
    for (int i = 0; i < 4; ++i) {
        const float sx = DUNGEON_PEN_X0 + 2.5f + (float)(i % 2) * 4.0f, sz = DUNGEON_PEN_Z0 + 2.5f + (float)(i / 2) * 3.0f;
        spawnMob(world, terrain, rng, MobKind::Sheep, mobFaction(MobKind::Sheep), sx, sz);
    }
    // The marble pillars round the rim
    for (int i = 0; i < DUNGEON_PILLARS; ++i) {
        int px = 0, pz = 0;
        dungeonPillarTile(i, px, pz);
        put("MarblePillar", px + 0.5f, pz + 0.5f, 0.0f);
    }
    // Clear of the pieces above: for the trees, flowers and boulders
    auto clear = [&](float x, float z, float room) {
        if (!dungeonLobbyGrass((int)x, (int)z)) return false;
        if (std::abs(x - mid) < 9.0f && z > mid - 6.0f && z < campZ + 7.0f) return false;              // the camp
        if (std::abs(x - DUNGEON_PORTAL_X) < 5.0f && z < mid - 3.0f) return false;                      // the way to the Portal
        if (x > DUNGEON_COTTAGE_X0 - 5.0f && x < DUNGEON_COTTAGE_X0 + DUNGEON_COTTAGE_SIDE + 2.0f &&
            z > DUNGEON_COTTAGE_Z0 - 2.0f && z < DUNGEON_COTTAGE_Z0 + DUNGEON_COTTAGE_SIDE + 6.0f) return false;   // the cottage
        if (x > DUNGEON_PEN_X0 - room && x < DUNGEON_PEN_X1 + 1.0f + room && z > DUNGEON_PEN_Z0 - room && z < DUNGEON_PEN_Z1 + 1.0f + room) return false;
        const float dx = x - mid, dz = z - mid;
        return dx * dx + dz * dz < (DUNGEON_PILLAR_RING - 2.0f) * (DUNGEON_PILLAR_RING - 2.0f);   // inside the pillars
    };
    // What has been put down so far, and how much room it takes, so a tree never stands on a boulder or a flower in a tree
    std::vector<std::array<float, 3>> taken;
    auto roomy = [&](float x, float z, float r) {
        for (const auto& t : taken) {
            const float dx = x - t[0], dz = z - t[1], need = r + t[2];
            if (dx * dx + dz * dz < need * need) return false;
        }
        return true;
    };
    auto take = [&](float x, float z, float r) { taken.push_back({ x, z, r }); };
    // Trees round the pool, and a few over the meadow
    const PropKind tree = PropKind::Tree;
    for (int i = 0; i < 7; ++i) {
        const float a = (float)i / 7.0f * 6.2831853f + (float)rng.range(-10, 10) * 0.02f;
        const float r = 1.25f + (float)rng.range(0, 30) * 0.01f;
        const float x = DUNGEON_POOL_X + std::cos(a) * DUNGEON_POOL_RX * r, z = DUNGEON_POOL_Z + std::sin(a) * DUNGEON_POOL_RZ * r;
        if (!clear(x, z, 2.0f) || !roomy(x, z, 1.6f)) continue;
        makeProp(world, tree, ground(x, z), (float)rng.range(0, 628) * 0.01f);
        take(x, z, 1.6f);
    }
    for (int i = 0, placed = 0; i < 60 && placed < 9; ++i) {
        const float a = (float)rng.range(0, 628) * 0.01f, r = (float)rng.range(12, 27);
        const float x = mid + std::cos(a) * r, z = mid + std::sin(a) * r;
        if (!clear(x, z, 3.0f) || !roomy(x, z, 1.6f)) continue;
        makeProp(world, tree, ground(x, z), (float)rng.range(0, 628) * 0.01f);
        take(x, z, 1.6f);
        ++placed;
    }
    // A few boulders, then flowers all over
    for (int i = 0, placed = 0; i < 80 && placed < 5; ++i) {
        const float a = (float)rng.range(0, 628) * 0.01f, r = (float)rng.range(14, 27);
        const float x = mid + std::cos(a) * r, z = mid + std::sin(a) * r;
        if (!clear(x, z, 2.0f) || !roomy(x, z, 1.2f)) continue;
        put("Boulder", x, z, (float)rng.range(0, 628) * 0.01f);
        take(x, z, 1.2f);
        ++placed;
    }
    for (int i = 0, placed = 0; i < 300 && placed < 40; ++i) {
        const float a = (float)rng.range(0, 628) * 0.01f, r = (float)rng.range(3, 28) + (float)rng.range(0, 99) * 0.01f;
        const float x = mid + std::cos(a) * r, z = mid + std::sin(a) * r;
        if (!clear(x, z, 1.0f) || !roomy(x, z, 0.5f)) continue;
        put("Flowers", x, z, (float)rng.range(0, 628) * 0.01f);
        take(x, z, 0.5f);
        ++placed;
    }
    // Rocks adrift in the void round the meadow, at different heights, apart from each other
    for (int i = 0; i < 34; ++i) {
        const float a = (float)i / 34.0f * 6.2831853f + (float)rng.range(-12, 12) * 0.01f;
        const float r = (float)rng.range(37, 64);
        const float x = mid + std::cos(a) * r, z = mid + std::sin(a) * r;
        if (x < 1.0f || z < 1.0f || x > DUNGEON_LOBBY_SIZE - 1.0f || z > DUNGEON_LOBBY_SIZE - 1.0f) continue;
        const bool big = rng.range(0, 2) == 0;
        if (!roomy(x, z, big ? 2.4f : 1.2f)) continue;
        take(x, z, big ? 2.4f : 1.2f);
        makeProp(world, kindOf(big ? "FloatingRock" : "FloatingRockSmall"),
                 Transform{ x, DUNGEON_FLOOR_Y + (float)rng.range(1, 14) + (big ? 2.0f : 0.0f), z }, (float)rng.range(0, 628) * 0.01f);
    }    const ObjectId hero = spawnUnit(world, terrain, rng, FACTION_PLAYER, mid + 0.5f, campZ - 2.0f);   // between the Altar and the campfire
    DungeonState& d = world.resource<DungeonState>();
    d = DungeonState{};
    d.on = true;
    d.layout = DUNGEON_LOBBY_LAYOUT;
    currentMap = MapChoice{ MAP_SOURCE_DUNGEON, "lobby", lang("UILABEL_DUNGEON_LOBBY"), "lobby" };
    terrain.prepareNav();
    refreshBuildingTiles(world, terrain);
    rebuildBlocking(world, terrain);
    enterLevel();
    const bool demo = dungeonUi.demo;
    dungeonUi = DungeonUi{};
    dungeonUi.demo = demo;
    clearSelection(world);
    if (hero != NO_OBJECT) {
        world.add(hero, Selected{});
        focusCameraOnUnit(world, cam, hero);
    }
    primeStreaming(world, terrain, cam);
    screen = Screen::Playing;
    loading.fadeOut();
    writeSave(dungeonLobbyPath(), lang("UILABEL_DUNGEON_LOBBY"), false);
    showNotice(lang("UILABEL_DUNGEON_LOBBY_HINT"), 8.0f);
}

void App::startDungeonRun() {
    DungeonState state = world.resource<DungeonState>();
    const ObjectId hero = dungeonHero();
    if (!state.on || state.inRun || hero == NO_OBJECT) return;
    // The Lobby as it is, then the character out of it
    writeSave(dungeonLobbyPath(), lang("UILABEL_DUNGEON_LOBBY"), false);
    SaveUnit carried = captureLoneUnit(world, hero);
    const uint32_t seed = (uint32_t)std::random_device{}() ^ (uint32_t)std::chrono::steady_clock::now().time_since_epoch().count();
    auto plan = std::make_shared<DungeonPlan>(makeDungeon(state.mission, seed));

    renderer.pickLoadingArt();
    LoadingScreen loading(window, renderer);
    loading.show(0.2f, lang("LOADING_MAP"));
    audio::stopTracks();
    resetPlayState();
    world = World{};
    terrain.open(dungeonChunkSource(plan));
    renderer.uploadTerrain(terrain);
    rng.gen.seed(seed);
    loading.show(0.6f, lang("LOADING_WORLD"));
    gs = GameState{};
    gs.clockSeconds = 12.0 * SECONDS_PER_HOUR;
    // Wall torches on the rock: each on the face of the rock tile beside its floor tile, as one hangs on a wall (build.h)
    const PropKind torch = kindOf("WallTorch");
    const float out = wallDecorOut(propInfo(torch));
    for (const DungeonTorch& t : plan->torches) {
        const int wx = t.x + SIDE_DX[t.side], wz = t.z + SIDE_DZ[t.side], face = (t.side + 2) % 4;
        makeProp(world, torch, Transform{ wx + 0.5f + SIDE_DX[face] * out, DUNGEON_FLOOR_Y, wz + 0.5f + SIDE_DZ[face] * out }, (float)face * 1.5707963f);
    }
    // Locked wooden doors, nobody's, in a stone wall line across the corridor: a wall piece either side of the door, and a block on
    // the rock at each end (it hides the rock's slope there, so the line meets the rock with no gap)
    const PropKind stoneWall = kindOf("DungeonStoneWall"), stoneBlock = kindOf("DungeonStoneBlock");
    for (const DungeonDoor& dr : plan->doors) {
        for (int k : { -2, -1, 1, 2 }) {
            const int tx = dr.alongX ? dr.x : dr.x + k, tz = dr.alongX ? dr.z + k : dr.z;
            const ObjectId piece = makeProp(world, std::abs(k) == 1 ? stoneWall : stoneBlock, Transform{ tx + 0.5f, 0.0f, tz + 0.5f },
                                            dr.alongX ? 1.5707963f : 0.0f);
            if (Transform* pt = world.get<Transform>(piece)) pt->y = DUNGEON_FLOOR_Y;
        }
    }
    for (const DungeonDoor& dr : plan->doors) {
        const ObjectId door = placeBuiltProp(world, terrain, PropKind::WoodDoor, dr.x + 0.5f, dr.z + 0.5f, dr.alongX ? 1.5707963f : 0.0f, FACTION_FACTIONLESS);
        if (door == NO_OBJECT) continue;
        if (Lock* l = world.get<Lock>(door)) {
            l->locked = true;
            l->faction = FACTION_FACTIONLESS;
        } else {
            world.add(door, Lock{ true, propInfo(PropKind::WoodDoor).lockLevel, FACTION_FACTIONLESS });
        }
    }
    const PropKind mushroom = kindOf("GlowMushroom");
    for (const auto& [x, z] : plan->mushrooms) makeProp(world, mushroom, Transform{ x + 0.5f, DUNGEON_FLOOR_Y, z + 0.5f }, (float)((x * 7 + z * 13) % 628) * 0.01f);
    for (const DungeonLoot& l : plan->loot) spawnGroundItem(world, Transform{ l.x, DUNGEON_FLOOR_Y, l.z }, l.item, l.count);
    makeProp(world, kindOf("DungeonTreasure"), Transform{ plan->treasureX, DUNGEON_FLOOR_Y, plan->treasureZ }, 0.0f);
    // Your character at the way in, with the run's Bombs
    carried.at = Transform{ plan->spawnX, DUNGEON_FLOOR_Y, plan->spawnZ };
    const ObjectId me = restoreLoneUnit(world, carried);
    if (Inventory* inv = world.get<Inventory>(me)) {
        const int left = addToInventory(*inv, plainBomb(), DUNGEON_BOMBS);
        if (left > 0) spawnGroundItem(world, Transform{ plan->spawnX + 1.0f, DUNGEON_FLOOR_Y, plan->spawnZ }, plainBomb(), left);
    }
    state.inRun = true;
    state.startClock = gs.clockSeconds;
    state.lootWorth = 0;
    state.loot.clear();
    state.reached = false;
    state.score = state.treasureWorth = state.quickBonus = 0;
    state.seconds = 0;
    world.resource<DungeonState>() = state;
    currentMap = MapChoice{ MAP_SOURCE_DUNGEON, "run", langf("UILABEL_DUNGEON_NAME", { std::to_string(state.mission) }), "run" };
    terrain.prepareNav();
    refreshBuildingTiles(world, terrain);
    rebuildBlocking(world, terrain);
    enterLevel();
    dungeonUi.plan = plan;
    dungeonUi.doorAt.clear();
    for (ObjectId e : world.view<Lock, Prop, Transform>()) {
        const Transform* t = world.get<Transform>(e);
        dungeonUi.doorAt[tileKey(tileOf(t->x), tileOf(t->z))] = e;
    }
    dungeonUi.demoGoal = Vec2{ -1.0f, -1.0f };
    dungeonUi.endWait = 0.0f;
    dungeonUi.portalHeld = 0.0f;
    dungeonUi.endShown = false;
    dungeonUi.endScroll = 0;
    clearSelection(world);
    world.add(me, Selected{});
    focusCameraOnUnit(world, cam, me);
    followUnit = me;
    primeStreaming(world, terrain, cam);
    screen = Screen::Playing;
    loading.fadeOut();
    showNotice(langf("UILABEL_DUNGEON_START_HINT", { std::to_string(DUNGEON_BOMBS) }), 8.0f);
}

void App::returnToDungeonLobby() {
    DungeonState state = world.resource<DungeonState>();
    const ObjectId hero = dungeonHero();
    if (!state.on || !state.inRun || hero == NO_OBJECT) return;
    SaveUnit carried = captureLoneUnit(world, hero);
    // What it carries goes into the Hoard; what it wears it keeps
    std::vector<ItemStack> haul;
    for (const SaveSlot& s : carried.stacks) haul.push_back(s.stack);
    carried.stacks.clear();
    const int gold = itemTagged(ITEM_TAG_GOLD_COIN);
    if (gold > 0 && state.reached) haul.push_back(ItemStack{ gold, (int)(state.treasureWorth / std::max(1, valueOf(gold))) });
    if (state.reached) state.mission += 1;   // the next dungeon only once this one's treasure is found
    state.inRun = false;
    state.reached = false;
    loadSave(dungeonLobbyPath());
    if (!gameActive || !world.resource<DungeonState>().on) return;
    // The character that stayed in the Lobby's file is the one who left: it comes back as it is now, by the campfire
    for (ObjectId u : world.view<Entity, Commandable>()) {
        if (factionOf(world, u) == FACTION_PLAYER) world.destroy(u);
    }
    const ObjectId fire = firstOfKind(world, "Campfire");
    const Transform* ft = fire != NO_OBJECT ? world.get<Transform>(fire) : nullptr;
    carried.at = Transform{ ft ? ft->x : DUNGEON_LOBBY_MID, DUNGEON_FLOOR_Y, (ft ? ft->z : DUNGEON_LOBBY_MID) - 2.5f };
    const ObjectId me = restoreLoneUnit(world, carried);
    int stored = 0;
    if (const ObjectId hoard = firstOfKind(world, "DungeonHoard"); hoard != NO_OBJECT) {
        if (Storage* st = world.get<Storage>(hoard)) {
            for (const ItemStack& s : haul) {
                const int left = addToStore(*st, s.item, s.count);
                stored += s.count - left;
            }
        }
    }
    DungeonState& d = world.resource<DungeonState>();
    d = state;
    clearSelection(world);
    world.add(me, Selected{});
    focusCameraOnUnit(world, cam, me);
    const bool demo = dungeonUi.demo;
    dungeonUi = DungeonUi{};
    dungeonUi.demo = demo;
    if (demo) followUnit = me;
    writeSave(dungeonLobbyPath(), lang("UILABEL_DUNGEON_LOBBY"), false);
    showNotice(langf("UILABEL_DUNGEON_BACK", { dgGrouped(stored) }), 6.0f);
}

void App::updateDungeonMode(float realDt) {
    DungeonState& d = world.resource<DungeonState>();
    if (!gameActive || !d.on || screen != Screen::Playing || editing) return;
    const ObjectId hero = dungeonHero();
    const Transform* ht = hero != NO_OBJECT ? world.get<Transform>(hero) : nullptr;
    if (!ht) return;
    if (dungeonUi.demo && !session.paused) dungeonDemo(realDt);
    if (!d.inRun) {
        // The Lobby: standing at the Portal counts down, then it takes you
        const ObjectId portal = firstOfKind(world, "DungeonPortal");
        const Transform* pt = portal != NO_OBJECT ? world.get<Transform>(portal) : nullptr;
        const bool at = pt && flatDistSq(ht->x, ht->z, pt->x, pt->z) <= DUNGEON_PORTAL_REACH * DUNGEON_PORTAL_REACH && !outCold(world, hero);
        if (!at || session.paused) {
            if (!at) dungeonUi.portalHeld = 0.0f;
            return;
        }
        if (dungeonUi.portalHeld <= 0.0f) playSfx(Sfx::UiMenuOpen);
        dungeonUi.portalHeld += realDt;
        if (dungeonUi.portalHeld >= DUNGEON_PORTAL_SECONDS) {
            dungeonUi.portalHeld = -1000.0f;   // once
            fadeOutThen([this] { startDungeonRun(); });
        }
        return;
    }
    if (d.reached) return;
    // Loot near the character is picked up as it walks
    Inventory* inv = world.get<Inventory>(hero);
    if (inv) {
        std::vector<ObjectId> taken;
        for (ObjectId g : world.view<GroundItem, Transform>()) {
            const Transform* gt = world.get<Transform>(g);
            if (flatDistSq(ht->x, ht->z, gt->x, gt->z) > DUNGEON_PICKUP_REACH * DUNGEON_PICKUP_REACH) continue;
            GroundItem& gi = *world.get<GroundItem>(g);
            const int left = addToInventory(*inv, gi.item, gi.count);
            const int got = gi.count - left;
            if (got <= 0) continue;
            d.loot[gi.item] += got;
            d.lootWorth += (long long)std::max(0, valueOf(gi.item)) * got;
            gi.count = left;
            if (left <= 0) taken.push_back(g);
            playSfx(Sfx::Pickup);
        }
        for (ObjectId g : taken) world.destroy(g);
    }
    // A locked door near it opens with a key
    const int key = itemTagged(ITEM_TAG_DUNGEON_KEY);
    if (inv && key > 0 && countInSlots(inv->slots.data(), INVENTORY_SLOTS, key) > 0) {
        for (ObjectId e : world.view<Lock, Prop, Transform>()) {
            Lock* l = world.get<Lock>(e);
            if (!l->locked || !propInfo(world.get<Prop>(e)->kind).door) continue;
            const Transform* et = world.get<Transform>(e);
            if (flatDistSq(ht->x, ht->z, et->x, et->z) > DUNGEON_KEY_REACH * DUNGEON_KEY_REACH) continue;
            takeFromSlots(inv->slots.data(), INVENTORY_SLOTS, key, 1);
            l->locked = false;
            playSfx(Sfx::UiToggle);
            showNotice(lang("UILABEL_DUNGEON_DOOR_OPENED"));
            break;
        }
    }
    // The treasure
    const Transform tr{ dungeonUi.plan ? dungeonUi.plan->treasureX : DUNGEON_SIZE * 0.5f, 0.0f, dungeonUi.plan ? dungeonUi.plan->treasureZ : DUNGEON_SIZE * 0.5f };
    if (flatDistSq(ht->x, ht->z, tr.x, tr.z) <= DUNGEON_TREASURE_REACH * DUNGEON_TREASURE_REACH && !outCold(world, hero)) {
        d.reached = true;
        d.seconds = dgSecondsAtX1(gs.clockSeconds - d.startClock);
        d.treasureWorth = dungeonTreasureWorth(d.mission);
        d.quickBonus = dungeonQuickBonus(d.mission, d.seconds);
        d.score = d.lootWorth + d.treasureWorth + d.quickBonus;
        d.bestScore = std::max(d.bestScore, d.score);
        d.totalScore += d.score;
        d.done += 1;
        dungeonUi.endShown = true;
        dungeonUi.endScroll = 0;
        followUnit = NO_OBJECT;
        playSfx(Sfx::UiLoaded);
    }
}

void App::drawDungeonHud(bool endWindow) {
    const DungeonState& d = world.resource<DungeonState>();
    if (!gameActive || !d.on || screen != Screen::Playing || editing) return;
    const DungeonHudLayout L = layoutDungeonHud(winW, winH, session.paused ? renderer.pauseBarHeight(true) : 0.0f);
    const float s = uiScaleFor((float)winH);
    const RGBA white{ 1.0f, 1.0f, 1.0f, 1.0f }, gray{ 0.80f, 0.72f, 0.64f, 1.0f }, accent{ 1.0f, 0.78f, 0.30f, 1.0f }, cyan{ 0.45f, 0.95f, 1.0f, 1.0f };
    const float pad = 8.0f * s, lineH = renderer.listTextHeight("Ag");
    if (!endWindow) {
    renderer.drawButton(L.demo, lang(dungeonUi.demo ? "UILABEL_DUNGEON_DEMO_ON" : "UILABEL_DUNGEON_DEMO_OFF"), true, L.demo.contains(mouseX, mouseY));
    renderer.drawRect(L.box, RGBA{ 0.05f, 0.04f, 0.06f, 0.78f });
    const Rect row1{ L.box.x + pad, L.box.y + pad, L.box.w - 2.0f * pad, lineH };
    const Rect row2{ L.box.x + pad, L.box.y + L.box.h - pad - lineH, L.box.w - 2.0f * pad, lineH };
    const ObjectId hero = dungeonHero();
    const Inventory* inv = hero != NO_OBJECT ? world.get<Inventory>(hero) : nullptr;
    if (!d.inRun) {
        renderer.drawListTextIn(row1, lang("UILABEL_DUNGEON_LOBBY") + "  -  " + langf("UILABEL_DUNGEON_NEXT", { std::to_string(d.mission) }), accent, false);
        renderer.drawListTextIn(row2, langf("UILABEL_DUNGEON_BEST", { dgGrouped(d.bestScore), std::to_string(d.done) }), gray, false);
        if (dungeonUi.portalHeld > 0.0f) {
            const int left = std::max(1, (int)std::ceil(DUNGEON_PORTAL_SECONDS - dungeonUi.portalHeld));
            const std::string text = langf("UILABEL_DUNGEON_PORTAL_COUNT", { std::to_string(d.mission), std::to_string(left) });
            const float w = std::min((float)winW - 40.0f * s, renderer.uiTextWidth(text) + 40.0f * s), h = renderer.uiTextHeight("Ag") + 20.0f * s;
            const Rect r{ ((float)winW - w) * 0.5f, (float)winH * 0.3f, w, h };
            renderer.drawRect(r, RGBA{ 0.02f, 0.10f, 0.14f, 0.85f });
            renderer.drawUiTextInBox(text, r, cyan);
        }
        return;
    }
    const int key = itemTagged(ITEM_TAG_DUNGEON_KEY);
    const int keys = inv && key > 0 ? countInSlots(inv->slots.data(), INVENTORY_SLOTS, key) : 0;
    const int bombs = inv ? countInSlots(inv->slots.data(), INVENTORY_SLOTS, plainBomb()) : 0;
    const int seconds = d.reached ? d.seconds : dgSecondsAtX1(gs.clockSeconds - d.startClock);
    const std::string time = dgMinutes(seconds);
    const float timeW = renderer.listTextWidth(time);
    renderer.drawListTextIn(Rect{ row1.x, row1.y, row1.w - timeW - pad, row1.h }, langf("UILABEL_DUNGEON_NAME", { std::to_string(d.mission) }), accent, false);
    renderer.drawListText(time, row1.x + row1.w - timeW, row1.y, white);
    renderer.drawListTextIn(row2, langf("UILABEL_DUNGEON_RUN_COUNTS", { dgGrouped(d.lootWorth), std::to_string(keys), std::to_string(bombs) }), white, false);
    return;
    }
    if (!d.inRun || !d.reached || !dungeonUi.endShown) return;
    // The end: the score and what was found
    renderer.drawThemedPanel(L.end);
    const float cx = L.end.x + L.end.w * 0.5f, lineW = L.end.w - 40.0f * s;
    float y = L.end.y + 22.0f * s;
    renderer.drawUiTextCentered(renderer.fitListText(lang("UILABEL_DUNGEON_TREASURE_FOUND"), lineW), cx, y, accent);
    y += 46.0f * s;
    renderer.drawUiTextCentered(renderer.fitListText(langf("UILABEL_DUNGEON_SCORE", { dgGrouped(d.score) }), lineW), cx, y, white);
    y += 34.0f * s;
    const std::string lines[3] = {
        langf("UILABEL_DUNGEON_SCORE_LOOT", { dgGrouped(d.lootWorth) }),
        langf("UILABEL_DUNGEON_SCORE_TREASURE", { dgGrouped(d.treasureWorth) }),
        langf("UILABEL_DUNGEON_SCORE_QUICK", { dgGrouped(d.quickBonus), dgMinutes(d.seconds) }),
    };
    for (const std::string& line : lines) {
        renderer.drawUiTextCentered(renderer.fitListText(line, lineW), cx, y, gray);
        y += 26.0f * s;
    }
    renderer.drawListTextIn(Rect{ L.list.x, L.list.y - 28.0f * s, L.list.w, lineH }, lang("UILABEL_DUNGEON_FOUND"), accent, false);
    std::vector<std::pair<int, int>> found(d.loot.begin(), d.loot.end());
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return (long long)valueOf(a.first) * a.second > (long long)valueOf(b.first) * b.second; });
    const float rowH = 22.0f * s;
    if (found.empty()) {
        renderer.drawUiTextCentered(lang("UILABEL_DUNGEON_NOTHING_FOUND"), cx, L.list.y, gray);
    } else {
        dungeonUi.endScroll = std::clamp(dungeonUi.endScroll, 0, std::max(0, (int)found.size() - L.listRows));
        for (int i = 0; i < L.listRows && dungeonUi.endScroll + i < (int)found.size(); ++i) {
            const auto& [item, n] = found[(size_t)(dungeonUi.endScroll + i)];
            const float ry = L.list.y + (float)i * rowH;
            const std::string worth = dgGrouped((long long)std::max(0, valueOf(item)) * n);
            const float ww = renderer.listTextWidth(worth);
            renderer.drawListTextIn(Rect{ L.list.x, ry, L.list.w - ww - 12.0f * s, lineH }, langf("UILABEL_RAID_TAKEN_ROW", { itemNameOf(item), std::to_string(n) }), white, false);
            renderer.drawListText(worth, L.list.x + L.list.w - ww, ry, accent);
        }
        if ((int)found.size() > L.listRows && L.listRows > 0) {
            const float share = (float)L.listRows / (float)found.size(), along = (float)dungeonUi.endScroll / (float)found.size();
            renderer.drawRect(Rect{ L.list.x + L.list.w + 6.0f * s, L.list.y + L.list.h * along, 3.0f * s, L.list.h * share }, gray);
        }
    }
    renderer.drawButton(L.back, lang("UILABEL_DUNGEON_TO_LOBBY"), true, L.back.contains(mouseX, mouseY));
}

bool App::pressOnDungeonHud(float x, float y) {
    const DungeonState& d = world.resource<DungeonState>();
    if (gameActive && d.on && screen == Screen::Playing && !editing &&
        layoutDungeonHud(winW, winH, session.paused ? renderer.pauseBarHeight(true) : 0.0f).demo.contains(x, y)) {
        playSfx(Sfx::UiToggle);
        dungeonUi.demo = !dungeonUi.demo;
        dungeonUi.demoGoal = Vec2{ -1.0f, -1.0f };
        followUnit = dungeonUi.demo ? dungeonHero() : NO_OBJECT;
        return true;
    }
    if (!gameActive || !d.on || !d.inRun || !d.reached || !dungeonUi.endShown || screen != Screen::Playing) return false;
    const DungeonHudLayout L = layoutDungeonHud(winW, winH, 0.0f);
    if (L.back.contains(x, y)) {
        playSfx(Sfx::UiClick);
        dungeonUi.endShown = false;
        fadeOutThen([this] { returnToDungeonLobby(); });
        return true;
    }
    return L.end.contains(x, y);   // the window takes every click on it
}

bool App::wheelOnDungeonEnd(float x, float y, float wheel) {
    const DungeonState& d = world.resource<DungeonState>();
    if (!gameActive || !d.on || !d.reached || !dungeonUi.endShown || screen != Screen::Playing) return false;
    const DungeonHudLayout L = layoutDungeonHud(winW, winH, 0.0f);
    if (!L.end.contains(x, y)) return false;
    dungeonUi.endScroll = std::max(0, dungeonUi.endScroll + (wheel > 0.0f ? -1 : 1));
    return true;
}

std::string App::dungeonReport() {
    const DungeonState& d = world.resource<DungeonState>();
    if (!d.on) return "not in Dungeon Mode";
    const ObjectId hero = dungeonHero();
    const Transform* ht = hero != NO_OBJECT ? world.get<Transform>(hero) : nullptr;
    std::string out = d.inRun ? "dungeon " + std::to_string(d.mission) : "lobby, next dungeon " + std::to_string(d.mission);
    if (ht) out += " | at " + std::to_string((int)ht->x) + " " + std::to_string((int)ht->z);
    if (d.inRun && dungeonUi.plan) {
        const DungeonPlan& p = *dungeonUi.plan;
        out += " | rooms " + std::to_string(p.rooms.size()) + ", doors " + std::to_string(p.doors.size()) + ", torches " + std::to_string(p.torches.size()) +
               ", mushrooms " + std::to_string(p.mushrooms.size()) + ", loot " + std::to_string(p.loot.size()) +
               " | spawn " + std::to_string((int)p.spawnX) + " " + std::to_string((int)p.spawnZ) + " | treasure " + std::to_string((int)p.treasureX) + " " +
               std::to_string((int)p.treasureZ);
        out += " | loot worth " + std::to_string(d.lootWorth) + (d.reached ? " | REACHED score " + std::to_string(d.score) : std::string());
    }
    out += " | best " + std::to_string(d.bestScore) + ", done " + std::to_string(d.done);
    return out;
}

// DEMO play: the game plays Dungeon Mode by itself. In the Lobby it walks to the Portal; in a dungeon it goes for loot close by, else
// the treasure (else a key, else any loot it can reach), on the shortest way through the dungeon's own tiles. A locked door on that
// way it opens with a key, or blows open with its Bombs, one at a time from the tile before it; with neither, a locked door is rock to
// it. After the treasure it goes back to the Lobby on its own, a few seconds after the end window comes up.
void App::dungeonDemo(float realDt) {
    DungeonState& d = world.resource<DungeonState>();
    const ObjectId hero = dungeonHero();
    const Transform* ht = hero != NO_OBJECT ? world.get<Transform>(hero) : nullptr;
    if (!ht || outCold(world, hero)) return;
    // Made no headway since the last look: the order is sent again
    const float moved = flatDistSq(ht->x, ht->z, dungeonUi.demoLast.x, dungeonUi.demoLast.z);
    auto send = [&](Vec2 goal) {
        const bool same = flatDistSq(goal.x, goal.z, dungeonUi.demoGoal.x, dungeonUi.demoGoal.z) < 0.25f;
        if (same && dungeonUi.demoStill < 3.0f) return;
        issueMoveOrder(world, terrain, { hero }, goal);
        dungeonUi.demoGoal = goal;
        dungeonUi.demoStill = 0.0f;
    };
    if (!d.inRun) {
        const ObjectId portal = firstOfKind(world, "DungeonPortal");
        const Transform* pt = portal != NO_OBJECT ? world.get<Transform>(portal) : nullptr;
        dungeonUi.demoWait -= realDt;
        if (!pt || dungeonUi.demoWait > 0.0f) return;
        dungeonUi.demoWait = 0.5f;
        dungeonUi.demoStill = moved < 0.09f ? dungeonUi.demoStill + 0.5f : 0.0f;
        dungeonUi.demoLast = Vec2{ ht->x, ht->z };
        if (flatDistSq(ht->x, ht->z, pt->x, pt->z) > DUNGEON_PORTAL_REACH * DUNGEON_PORTAL_REACH * 0.5f) send(Vec2{ pt->x, pt->z + 1.2f });
        return;
    }
    if (d.reached) {
        dungeonUi.endWait += realDt;
        if (dungeonUi.endShown && dungeonUi.endWait > 5.0f) {
            dungeonUi.endShown = false;
            fadeOutThen([this] { returnToDungeonLobby(); });
        }
        return;
    }
    dungeonUi.demoWait -= realDt;
    if (dungeonUi.demoWait > 0.0f || !dungeonUi.plan) return;
    dungeonUi.demoWait = 0.5f;
    dungeonUi.demoStill = moved < 0.09f ? dungeonUi.demoStill + 0.5f : 0.0f;
    dungeonUi.demoLast = Vec2{ ht->x, ht->z };
    // Waiting for a Bomb: planting one, running from one, or one lit close by
    if (world.has<PlantBomb>(hero) || world.has<BombDodge>(hero)) return;
    for (ObjectId b : world.view<Fuse, Transform>()) {
        const Transform* bt = world.get<Transform>(b);
        if (flatDistSq(ht->x, ht->z, bt->x, bt->z) < 36.0f) return;
    }
    const DungeonPlan& p = *dungeonUi.plan;
    const Inventory* inv = world.get<Inventory>(hero);
    const int key = itemTagged(ITEM_TAG_DUNGEON_KEY);
    const int keys = inv && key > 0 ? countInSlots(inv->slots.data(), INVENTORY_SLOTS, key) : 0;
    const int bombs = inv ? countInSlots(inv->slots.data(), INVENTORY_SLOTS, plainBomb()) : 0;
    auto lockedDoor = [&](int x, int z) {
        const auto it = dungeonUi.doorAt.find(tileKey(x, z));
        if (it == dungeonUi.doorAt.end()) return false;
        const Lock* l = world.get<Lock>(it->second);
        return l && l->locked;
    };
    const bool canOpen = keys > 0 || bombs > 0;
    // Steps from the character to every tile it can reach
    const int n = p.size;
    std::vector<int> dist((size_t)n * n, -1);
    std::vector<int> queue;
    queue.reserve(1 << 16);
    const int sx = std::clamp(tileOf(ht->x), 0, n - 1), sz = std::clamp(tileOf(ht->z), 0, n - 1);
    dist[(size_t)sz * n + sx] = 0;
    queue.push_back(sz * n + sx);
    for (size_t q = 0; q < queue.size(); ++q) {
        const int at = queue[q], x = at % n, z = at / n;
        for (int side = 0; side < 4; ++side) {
            const int nx = x + SIDE_DX[side], nz = z + SIDE_DZ[side];
            if (nx < 0 || nz < 0 || nx >= n || nz >= n || dist[(size_t)nz * n + nx] >= 0 || !p.open(nx, nz)) continue;
            if (!canOpen && lockedDoor(nx, nz)) continue;
            dist[(size_t)nz * n + nx] = dist[(size_t)at] + 1;
            queue.push_back(nz * n + nx);
        }
    }
    auto stepsTo = [&](float x, float z) {
        const int tx = tileOf(x), tz = tileOf(z);
        return tx < 0 || tz < 0 || tx >= n || tz >= n ? -1 : dist[(size_t)tz * n + tx];
    };
    // Where to: loot close by, else the treasure, else the nearest key, else the nearest loot
    int bestSteps = -1;
    Vec2 target{ 0.0f, 0.0f };
    auto consider = [&](float x, float z, int most, bool keysOnly) {
        (void)keysOnly;
        const int st = stepsTo(x, z);
        if (st < 0 || (most >= 0 && st > most) || (bestSteps >= 0 && st >= bestSteps)) return;
        bestSteps = st;
        target = Vec2{ x, z };
    };
    for (ObjectId g : world.view<GroundItem, Transform>()) {
        const Transform* gt = world.get<Transform>(g);
        if (flatDistSq(ht->x, ht->z, gt->x, gt->z) < 14.0f * 14.0f) consider(gt->x, gt->z, 14, false);
    }
    if (bestSteps < 0) consider(p.treasureX, p.treasureZ, -1, false);
    if (bestSteps < 0) {
        for (ObjectId g : world.view<GroundItem, Transform>()) {
            if (world.get<GroundItem>(g)->item != key) continue;
            const Transform* gt = world.get<Transform>(g);
            consider(gt->x, gt->z, -1, true);
        }
    }
    if (bestSteps < 0) {
        for (ObjectId g : world.view<GroundItem, Transform>()) {
            const Transform* gt = world.get<Transform>(g);
            consider(gt->x, gt->z, -1, false);
        }
    }
    if (bestSteps < 0) return;
    // The way there, from the target back down the steps to the character
    std::vector<std::pair<int, int>> way;
    int x = tileOf(target.x), z = tileOf(target.z);
    way.push_back({ x, z });
    while (dist[(size_t)z * n + x] > 0) {
        for (int side = 0; side < 4; ++side) {
            const int nx = x + SIDE_DX[side], nz = z + SIDE_DZ[side];
            if (nx < 0 || nz < 0 || nx >= n || nz >= n || dist[(size_t)nz * n + nx] != dist[(size_t)z * n + x] - 1) continue;
            x = nx;
            z = nz;
            break;
        }
        way.push_back({ x, z });
    }
    std::reverse(way.begin(), way.end());
    for (size_t i = 1; i < way.size(); ++i) {
        if (!lockedDoor(way[i].first, way[i].second)) continue;
        // A locked door ahead: to the tile before it, then a key (updateDungeonMode uses it there) or a Bomb
        const auto [bx, bz] = way[i - 1];
        if (std::abs(bx - tileOf(ht->x)) + std::abs(bz - tileOf(ht->z)) <= 1) {
            if (keys <= 0 && bombs > 0) orderPlantBomb(world, hero, bx + 0.5f, bz + 0.5f, 0, plainBomb());
            return;
        }
        send(Vec2{ bx + 0.5f, bz + 0.5f });
        return;
    }
    const auto [wx, wz] = way[std::min(way.size() - 1, (size_t)16)];
    send(Vec2{ wx + 0.5f, wz + 0.5f });
}