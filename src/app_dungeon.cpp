// Dungeon Mode (dungeon.h): the Dungeon Lobby, the Portal, a party's run through a dungeon to its treasure, and back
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
#include "encumbrance.h"
#include "game_tables.h"
#include "items.h"
#include "level.h"
#include "selection.h"
#include "systems.h"
#include "systems_internal.h"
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

// The Bomb kinds, weakest first, and how many of each: the treasure's (more each mission) and the throne room's boss's (more still)
std::vector<std::pair<int, int>> bombHoard(int mission, bool boss) {
    const std::vector<int>& kinds = bombItems();
    const int counts[3] = { boss ? 10 + 2 * mission : 6 + 2 * mission, boss ? 4 + mission : 2 + mission, boss ? 2 + mission / 2 : mission / 2 };
    std::vector<std::pair<int, int>> out;
    for (size_t i = 0; i < kinds.size() && i < 3; ++i) {
        if (counts[i] > 0) out.push_back({ kinds[i], counts[i] });
    }
    return out;
}

// Never put down to make room: what opens the way, gets you out, or is the gold you came for
bool keptItem(int item) {
    if (item == itemTagged(ITEM_TAG_GOLD_COIN) || item == itemTagged(ITEM_TAG_DUNGEON_KEY) || item == itemTagged(ITEM_TAG_ESCAPE_FEATHER)) return true;
    const std::vector<int>& bombs = bombItems();
    return std::find(bombs.begin(), bombs.end(), item) != bombs.end();
}

float weightOfItem(int item) {
    const ItemDef* d = findItem(item);
    return d ? std::max(0.01f, d->weight) : 1.0f;
}

template <typename T> void copyPart(World& w, ObjectId from, ObjectId to) {
    const T* c = w.get<T>(from);
    if (!c) return;
    const T kept = *c;
    if (T* d = w.get<T>(to)) *d = kept;
    else w.add(to, kept);
}

// What a unit let go from the House leaves you: gold for its time with you (and what it carried, in the Hoard)
inline constexpr int DUNGEON_DISMISS_GOLD = 50;

// A list of items as "Bomb x10, Mega Bomb x3"
std::string itemList(const std::map<int, int>& items) {
    std::string out;
    for (const auto& [item, n] : items) {
        if (n <= 0) continue;
        if (!out.empty()) out += ", ";
        out += langf("UILABEL_RAID_TAKEN_ROW", { itemNameOf(item), std::to_string(n) });
    }
    return out;
}

// The bar at the top, its buttons, the end window and the House window
struct DungeonHudLayout {
    Rect box, end, list, back, demo, forfeit, feather, house;
    int listRows = 0;
    Rect houseBox, houseList, houseClose;
    int houseRows = 0;
    float houseRowH = 0.0f;
};
DungeonHudLayout layoutDungeonHud(int W, int H, float pauseBar) {
    DungeonHudLayout L;
    const float s = uiScaleFor((float)H);
    L.box = Rect{ 10.0f * s, std::max(70.0f * s, pauseBar > 0.0f ? pauseBar + 8.0f * s : 0.0f), 360.0f * s, 60.0f * s };
    L.demo = Rect{ L.box.x, L.box.y + L.box.h + 6.0f * s, 160.0f * s, 32.0f * s };
    L.forfeit = Rect{ L.demo.x + L.demo.w + 6.0f * s, L.demo.y, 140.0f * s, L.demo.h };
    L.feather = Rect{ L.box.x, L.demo.y + L.demo.h + 6.0f * s, 306.0f * s, L.demo.h };
    L.house = L.forfeit;
    const float ew = std::min((float)W - 40.0f * s, 540.0f * s), eh = std::min((float)H - 60.0f * s, 540.0f * s);
    L.end = Rect{ ((float)W - ew) * 0.5f, ((float)H - eh) * 0.5f, ew, eh };
    const float pad = 20.0f * s, bh = 38.0f * s, rowH = 22.0f * s;
    L.back = Rect{ L.end.x + pad, L.end.y + eh - pad - bh, ew - 2.0f * pad, bh };
    const float listTop = L.end.y + 262.0f * s, listBottom = L.back.y - 12.0f * s;
    L.list = Rect{ L.end.x + pad, listTop, ew - 2.0f * pad - 10.0f * s, std::max(0.0f, listBottom - listTop) };
    L.listRows = std::max(0, (int)(L.list.h / rowH));
    // The House: its title, then a row for each unit (yours out and about, then those kept), scrolled, and Close
    const float hw = std::min((float)W - 40.0f * s, 620.0f * s), hh = std::min((float)H - 60.0f * s, 600.0f * s);
    L.houseBox = Rect{ ((float)W - hw) * 0.5f, ((float)H - hh) * 0.5f, hw, hh };
    L.houseClose = Rect{ L.houseBox.x + pad, L.houseBox.y + hh - pad - bh, hw - 2.0f * pad, bh };
    const float top = L.houseBox.y + 64.0f * s;
    L.houseList = Rect{ L.houseBox.x + pad, top, hw - 2.0f * pad - 10.0f * s, std::max(0.0f, L.houseClose.y - 12.0f * s - top) };
    L.houseRowH = 34.0f * s;
    L.houseRows = std::max(0, (int)(L.houseList.h / L.houseRowH));
    return L;
}

// A row's buttons in the House window: the first (Store or Take Out) and the second (Dismiss)
void houseRowButtons(const Rect& row, float s, Rect& first, Rect& second) {
    const float bw = 170.0f * s, gap = 6.0f * s, h = row.h - 6.0f * s;
    second = Rect{ row.x + row.w - bw, row.y + 3.0f * s, bw, h };
    first = Rect{ second.x - gap - 120.0f * s, row.y + 3.0f * s, 120.0f * s, h };
}

}   // namespace

std::string App::dungeonLobbyPath() { return saveDir() + "/dungeon_lobby.sav"; }

ObjectId App::dungeonHouse() { return firstOfKind(world, "DungeonHouse"); }

bool App::housedUnit(ObjectId) { return false; }   // the House keeps its units out of the world (DungeonHouseRoll)

std::vector<ObjectId> App::dungeonParty() {
    std::vector<ObjectId> out;
    const ObjectId lead = dungeonHero();
    if (lead != NO_OBJECT) out.push_back(lead);
    for (ObjectId u : world.view<Entity, Commandable, Transform>()) {
        if (u == lead || factionOf(world, u) != FACTION_PLAYER || world.has<Mob>(u)) continue;
        out.push_back(u);
    }
    return out;
}

ObjectId App::dungeonHero() {
    auto ours = [&](ObjectId u) {
        return u != NO_OBJECT && world.has<Entity>(u) && world.has<Commandable>(u) && world.has<Transform>(u) && !world.has<Mob>(u) &&
               factionOf(world, u) == FACTION_PLAYER;
    };
    if (ours(dungeonUi.leader) && !outCold(world, dungeonUi.leader)) return dungeonUi.leader;
    for (ObjectId u : world.view<Entity, Commandable, Transform>()) {
        if (ours(u) && !outCold(world, u)) return dungeonUi.leader = u;
    }
    if (ours(dungeonUi.leader)) return dungeonUi.leader;
    for (ObjectId u : world.view<Entity, Commandable, Transform>()) {
        if (ours(u)) return u;
    }
    return NO_OBJECT;
}

bool App::dungeonRunning() {
    const DungeonState& d = world.resource<DungeonState>();
    return gameActive && d.on && d.inRun && !d.reached;
}

// The Frayed Merchant: beside the Frayed Bazaar, with Escape Feathers, Bombs of every kind, keys and herbs to trade for gold
void App::spawnFrayedMerchant() {
    for (ObjectId u : world.view<FrayedMerchant>()) world.destroy(u);
    const ObjectId u = spawnUnit(world, terrain, rng, FACTION_FACTIONLESS, DUNGEON_MERCHANT_X, DUNGEON_MERCHANT_Z);
    if (u == NO_OBJECT) return;
    world.add(u, FrayedMerchant{});
    if (Name* n = world.get<Name>(u)) n->text = lang("NPC_FRAYED_MERCHANT");
    if constexpr (UNIT_SPRITE_COUNT >= 3) {
        if (UnitSprite* sp = world.get<UnitSprite>(u)) sp->id = 3;
    }
    if (Behaviors* b = world.get<Behaviors>(u)) b->rules.clear();
    world.remove<Hostile>(u);
    if (!world.has<Neutral>(u)) world.add(u, Neutral{});
    if (Inventory* inv = world.get<Inventory>(u)) {
        *inv = Inventory{};
        const std::vector<int>& bombs = bombItems();
        const int stock[][2] = { { itemTagged(ITEM_TAG_ESCAPE_FEATHER), 6 }, { bombs.size() > 0 ? bombs[0] : 0, 30 }, { bombs.size() > 1 ? bombs[1] : 0, 12 },
                                 { bombs.size() > 2 ? bombs[2] : 0, 5 }, { itemTagged(ITEM_TAG_DUNGEON_KEY), 8 }, { 3, 10 },
                                 { itemTagged(ITEM_TAG_GOLD_COIN), 300 } };
        for (const auto& s : stock) {
            if (s[0] > 0) addToInventory(*inv, s[0], s[1]);
        }
    }
    Dialogue dg;
    dg.text = lang("NPC_FRAYED_MERCHANT_GREETING");
    dg.options.push_back(DialogueOption{ lang("NPC_FRAYED_MERCHANT_ASK"), lang("NPC_FRAYED_MERCHANT_WARES"), true });
    if (Dialogue* have = world.get<Dialogue>(u)) *have = dg;
    else world.add(u, dg);
}

void App::startDungeonMode() {
    const std::string path = dungeonLobbyPath();
    std::error_code ec;
    if (std::filesystem::exists(std::filesystem::u8path(path), ec)) {
        loadSave(path);
        if (gameActive && world.resource<DungeonState>().on) {
            if (world.resource<DungeonState>().layout < DUNGEON_LOBBY_LAYOUT) {
                // A Lobby made before its pieces last changed: made again, with your units, those in the House, scores and Hoard carried over
                const DungeonState kept = world.resource<DungeonState>();
                const DungeonHouseRoll roll = world.resource<DungeonHouseRoll>();
                std::vector<ItemStack> hoard;
                if (const ObjectId h = firstOfKind(world, "DungeonHoard"); h != NO_OBJECT) {
                    if (const Storage* st = world.get<Storage>(h)) hoard = st->slots;
                }
                std::vector<SaveUnit> carried;
                for (ObjectId u : dungeonParty()) carried.push_back(captureLoneUnit(world, u));
                makeDungeonLobby();
                DungeonState& d = world.resource<DungeonState>();
                d.mission = kept.mission;
                d.bestScore = kept.bestScore;
                d.totalScore = kept.totalScore;
                d.done = kept.done;
                world.resource<DungeonHouseRoll>() = roll;
                if (const ObjectId h = firstOfKind(world, "DungeonHoard"); h != NO_OBJECT) {
                    if (Storage* st = world.get<Storage>(h)) {
                        for (const ItemStack& s : hoard) {
                            if (s.item > 0 && s.count > 0) addToStore(*st, s.item, s.count);
                        }
                    }
                }
                if (!carried.empty()) {
                    const ObjectId fresh = dungeonHero();
                    const Transform at = fresh != NO_OBJECT ? *world.get<Transform>(fresh) : Transform{ DUNGEON_LOBBY_MID, DUNGEON_FLOOR_Y, DUNGEON_LOBBY_MID + 7.0f };
                    if (fresh != NO_OBJECT) world.destroy(fresh);
                    ObjectId first = NO_OBJECT;
                    for (size_t i = 0; i < carried.size(); ++i) {
                        carried[i].at = Transform{ at.x + (float)((int)i % 5 - 2) * 1.2f, at.y, at.z + (float)((int)i / 5) * 1.2f };
                        const ObjectId me = restoreLoneUnit(world, carried[i]);
                        if (first == NO_OBJECT) first = me;
                    }
                    dungeonUi.leader = first;
                    clearSelection(world);
                    world.add(first, Selected{});
                    focusCameraOnUnit(world, cam, first);
                }
                writeSave(dungeonLobbyPath(), lang("UILABEL_DUNGEON_LOBBY"), false);
                return;
            }
            // You start by the campfire, wherever you stood when the Lobby was saved (at the Portal, going down)
            const ObjectId hero = dungeonHero();
            const ObjectId fire = firstOfKind(world, "Campfire");
            if (fire != NO_OBJECT) {
                const Transform* ft = world.get<Transform>(fire);
                int i = 0;
                for (ObjectId u : dungeonParty()) {
                    Transform* ht = world.get<Transform>(u);
                    ht->x = ft->x + (float)(i % 5 - 2) * 1.2f;
                    ht->z = ft->z - 2.5f - (float)(i / 5) * 1.2f;
                    ht->y = terrain.heightAt(ht->x, ht->z);
                    ++i;
                }
            }
            spawnFrayedMerchant();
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
    // The Frayed Bazaar off to the west of the way to the Portal, facing the camp, its merchant beside it (made each time the Lobby is
    // entered) and a fountain before it
    put("FrayedBazaar", DUNGEON_BAZAAR_X, DUNGEON_BAZAAR_Z, 0.0f);
    put("DungeonFountain", DUNGEON_FOUNTAIN_X, DUNGEON_FOUNTAIN_Z, 0.0f);
    // The House, its door to the south, a table and stools before it, a torch by the door: your units kept out of the way
    const float cx = DUNGEON_COTTAGE_X0 + DUNGEON_COTTAGE_SIDE * 0.5f, cz = DUNGEON_COTTAGE_Z0 + DUNGEON_COTTAGE_SIDE * 0.5f;
    put("DungeonHouse", cx, cz, 0.0f);
    put("StandingTorch", cx + 1.9f, cz + 2.8f, 0.0f);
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
        if (std::abs(x - DUNGEON_BAZAAR_X) < 6.0f + room && z > DUNGEON_BAZAAR_Z - 3.0f - room && z < DUNGEON_FOUNTAIN_Z + 3.0f + room) return false;   // the Bazaar
        if (x > DUNGEON_COTTAGE_X0 - 5.0f && x < DUNGEON_COTTAGE_X0 + DUNGEON_COTTAGE_SIDE + 2.0f &&
            z > DUNGEON_COTTAGE_Z0 - 2.0f && z < DUNGEON_COTTAGE_Z0 + DUNGEON_COTTAGE_SIDE + 6.0f) return false;   // the House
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
    }
    const ObjectId hero = spawnUnit(world, terrain, rng, FACTION_PLAYER, mid + 0.5f, campZ - 2.0f);   // between the Altar and the campfire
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
    dungeonUi.leader = hero;
    spawnFrayedMerchant();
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
    const std::vector<ObjectId> party = dungeonParty();
    if (!state.on || state.inRun || party.empty()) return;
    // The Lobby as it is, then the party out of it, the leader first
    writeSave(dungeonLobbyPath(), lang("UILABEL_DUNGEON_LOBBY"), false);
    std::vector<SaveUnit> carried;
    for (ObjectId u : party) carried.push_back(captureLoneUnit(world, u));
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
    auto ground = [&](float x, float z) { return Transform{ x, terrain.heightAt(x, z), z }; };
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
    // Wagons and wheelbarrows left about, bones in the pits, glowing rocks in the lava, the throne
    for (const DungeonThing& p : plan->props) {
        PropKind k;
        if (propKindNamed(p.key, k)) makeProp(world, k, ground(p.x, p.z), p.yaw);
    }
    for (const DungeonLoot& l : plan->loot) spawnGroundItem(world, ground(l.x, l.z), l.item, l.count);
    makeProp(world, kindOf("DungeonTreasure"), Transform{ plan->treasureX, DUNGEON_FLOOR_Y, plan->treasureZ }, 0.0f);
    // Foes, the pits' wild animals, and the throne room's boss
    ObjectId boss = NO_OBJECT;
    for (const DungeonThing& m : plan->mobs) {
        MobKind kind = MobKind::None;
        if (!mobKindNamed(m.key, kind)) continue;
        const ObjectId e = spawnMob(world, terrain, rng, kind, FACTION_FACTIONLESS, m.x, m.z);
        if (m.boss) boss = e;
    }
    // The lost: standing where they were found, waiting
    std::vector<ObjectId> lost;
    for (const DungeonThing& r : plan->recruits) {
        const ObjectId u = spawnUnit(world, terrain, rng, FACTION_FACTIONLESS, r.x, r.z);
        if (u == NO_OBJECT) continue;
        if (Behaviors* b = world.get<Behaviors>(u)) b->rules.clear();
        world.remove<Hostile>(u);
        if (!world.has<Neutral>(u)) world.add(u, Neutral{});
        lost.push_back(u);
    }
    // The party at the way in, the leader in front with the run's Bombs
    std::vector<std::pair<int, int>> spots;
    {
        const int sx = (int)plan->spawnX, sz = (int)plan->spawnZ;
        for (int ring = 0; ring <= 8 && spots.size() < carried.size(); ++ring) {
            for (int dz = -ring; dz <= ring; ++dz) {
                for (int dx = -ring; dx <= ring; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dz)) != ring || !plan->open(sx + dx, sz + dz)) continue;
                    spots.push_back({ sx + dx, sz + dz });
                }
            }
        }
    }
    ObjectId me = NO_OBJECT;
    std::vector<ObjectId> partyNow;
    for (size_t i = 0; i < carried.size(); ++i) {
        const auto [tx, tz] = i < spots.size() ? spots[i] : std::pair<int, int>{ (int)plan->spawnX, (int)plan->spawnZ };
        carried[i].at = Transform{ tx + 0.5f, DUNGEON_FLOOR_Y, tz + 0.5f };
        const ObjectId u = restoreLoneUnit(world, carried[i]);
        if (me == NO_OBJECT) me = u;
        partyNow.push_back(u);
    }
    int given = 0;
    if (Inventory* inv = world.get<Inventory>(me)) {
        const int left = addToInventory(*inv, plainBomb(), DUNGEON_BOMBS);
        given = DUNGEON_BOMBS - left;
        if (left > 0) spawnGroundItem(world, Transform{ plan->spawnX + 1.0f, DUNGEON_FLOOR_Y, plan->spawnZ }, plainBomb(), left);
    }
    state.inRun = true;
    state.startClock = gs.clockSeconds;
    state.lootWorth = 0;
    state.loot.clear();
    state.reward.clear();
    state.reached = false;
    state.score = state.treasureWorth = state.quickBonus = 0;
    state.seconds = 0;
    world.resource<DungeonState>() = state;
    currentMap = MapChoice{ MAP_SOURCE_DUNGEON, "run", langf("UILABEL_DUNGEON_NAME", { std::to_string(state.mission) }), "run" };
    terrain.prepareNav();
    refreshBuildingTiles(world, terrain);
    rebuildBlocking(world, terrain);
    enterLevel();
    const bool demo = dungeonUi.demo;
    dungeonUi = DungeonUi{};
    dungeonUi.demo = demo;
    dungeonUi.plan = plan;
    for (ObjectId e : world.view<Lock, Prop, Transform>()) {
        const Transform* t = world.get<Transform>(e);
        dungeonUi.doorAt[tileKey(tileOf(t->x), tileOf(t->z))] = e;
    }
    dungeonUi.leader = me;
    dungeonUi.lost = lost;
    dungeonUi.boss = boss;
    dungeonUi.bossAt = Vec2{ plan->bossX, plan->bossZ };
    dungeonUi.givenBombs = given;
    // The others follow the leader
    if (partyNow.size() > 1 && me != NO_OBJECT) issueFollowOrder(world, std::vector<ObjectId>(partyNow.begin() + 1, partyNow.end()), me);
    clearSelection(world);
    world.add(me, Selected{});
    focusCameraOnUnit(world, cam, me);
    followUnit = me;
    primeStreaming(world, terrain, cam);
    screen = Screen::Playing;
    loading.fadeOut();
    showNotice(langf("UILABEL_DUNGEON_START_HINT", { std::to_string(DUNGEON_BOMBS) }), 8.0f);
}

void App::returnToDungeonLobby() { leaveDungeon(DungeonExit::Treasure); }

void App::leaveDungeon(DungeonExit how) {
    DungeonState state = world.resource<DungeonState>();
    const std::vector<ObjectId> party = dungeonParty();
    if (!state.on || !state.inRun || party.empty()) return;
    const bool lose = how == DungeonExit::Forfeit || how == DungeonExit::Fallen;
    if (lose) {
        // Nothing found is kept: what was picked up is taken back off the party, and the run's own Bombs with it
        std::map<int, int> takeBack = state.loot;
        takeBack[plainBomb()] += dungeonUi.givenBombs;
        for (auto& [item, n] : takeBack) {
            for (ObjectId u : party) {
                if (n <= 0) break;
                if (Inventory* inv = world.get<Inventory>(u)) n -= takeFromSlots(inv->slots.data(), INVENTORY_SLOTS, item, n);
            }
        }
    }
    std::vector<SaveUnit> carried;
    std::vector<ItemStack> haul;
    for (ObjectId u : party) {
        SaveUnit su = captureLoneUnit(world, u);
        // Back on their feet and whole, whatever befell them down there
        su.down.reset();
        su.corpseHours.reset();
        su.retreat.reset();
        su.needs.hp = su.needs.maxHp;
        su.followUnit = su.defendUnit = su.attackUnit = -1;
        su.move.reset();
        // What they carry goes into the Hoard; what they wear they keep
        for (const SaveSlot& s : su.stacks) haul.push_back(s.stack);
        su.stacks.clear();
        carried.push_back(std::move(su));
    }
    const int gold = itemTagged(ITEM_TAG_GOLD_COIN);
    if (how == DungeonExit::Treasure && state.reached) {
        if (gold > 0) haul.push_back(ItemStack{ gold, (int)(state.treasureWorth / std::max(1, valueOf(gold))) });
        for (const auto& [item, n] : state.reward) haul.push_back(ItemStack{ item, n });
        state.mission += 1;   // the next dungeon only once this one's treasure is found
    }
    long long worth = 0;
    for (const ItemStack& s : haul) worth += (long long)std::max(0, valueOf(s.item)) * s.count;
    state.inRun = false;
    state.reached = false;
    loadSave(dungeonLobbyPath());
    if (!gameActive || !world.resource<DungeonState>().on) return;
    // The units that stayed in the Lobby's file are the ones who left: they come back as they are now, round the campfire
    for (ObjectId u : world.view<Entity, Commandable>()) {
        if (factionOf(world, u) == FACTION_PLAYER && !world.has<Mob>(u)) world.destroy(u);
    }
    const ObjectId fire = firstOfKind(world, "Campfire");
    const Transform* ft = fire != NO_OBJECT ? world.get<Transform>(fire) : nullptr;
    const float fx = ft ? ft->x : DUNGEON_LOBBY_MID, fz = ft ? ft->z : DUNGEON_LOBBY_MID;
    ObjectId me = NO_OBJECT;
    for (size_t i = 0; i < carried.size(); ++i) {
        carried[i].at = Transform{ fx + (float)((int)i % 5 - 2) * 1.2f, DUNGEON_FLOOR_Y, fz - 2.5f - (float)((int)i / 5) * 1.2f };
        const ObjectId u = restoreLoneUnit(world, carried[i]);
        if (me == NO_OBJECT) me = u;
    }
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
    spawnFrayedMerchant();
    clearSelection(world);
    world.add(me, Selected{});
    focusCameraOnUnit(world, cam, me);
    const bool demo = dungeonUi.demo;
    dungeonUi = DungeonUi{};
    dungeonUi.demo = demo;
    dungeonUi.leader = me;
    if (demo) followUnit = me;
    writeSave(dungeonLobbyPath(), lang("UILABEL_DUNGEON_LOBBY"), false);
    switch (how) {
    case DungeonExit::Treasure: showNotice(langf("UILABEL_DUNGEON_BACK", { dgGrouped(stored) }), 6.0f); break;
    case DungeonExit::Feather: showNotice(langf("UILABEL_DUNGEON_ESCAPED", { dgGrouped(worth) }), 6.0f); break;
    case DungeonExit::Forfeit: showNotice(lang("UILABEL_DUNGEON_FORFEITED"), 6.0f); break;
    case DungeonExit::Fallen: showNotice(lang("UILABEL_DUNGEON_FALLEN"), 6.0f); break;
    }
}

bool App::useEscapeFeather() {
    const int feather = itemTagged(ITEM_TAG_ESCAPE_FEATHER);
    if (feather <= 0 || !dungeonRunning()) return false;
    for (ObjectId u : dungeonParty()) {
        Inventory* inv = world.get<Inventory>(u);
        if (!inv || countInSlots(inv->slots.data(), INVENTORY_SLOTS, feather) <= 0) continue;
        takeFromSlots(inv->slots.data(), INVENTORY_SLOTS, feather, 1);
        playSfx(Sfx::UiLoaded);
        fadeOutThen([this] { leaveDungeon(DungeonExit::Feather); });
        return true;
    }
    return false;
}

// One of the party picks up a ground item. With no room for it, the stack it carries worth least (never Bombs, keys, Escape Feathers or
// gold) is put down, if it is worth clearly less than what is picked up (Bombs, keys, feathers and gold always find room); and a load
// grown heavy sheds the things worth least for their weight.
bool App::partyPickUp(ObjectId u, ObjectId g) {
    Inventory* inv = world.get<Inventory>(u);
    GroundItem* gi = world.get<GroundItem>(g);
    const Transform* ut = world.get<Transform>(u);
    if (!inv || !gi || !ut) return false;
    DungeonState& d = world.resource<DungeonState>();
    auto putDown = [&](int slot) {
        ItemStack& s = inv->slots[(size_t)slot];
        const ObjectId dropped = spawnGroundItem(world, Transform{ ut->x, ut->y, ut->z }, s.item, s.count);
        dungeonUi.discarded.insert(dropped);
        // It no longer counts as found
        if (auto it = d.loot.find(s.item); it != d.loot.end()) {
            const int back = std::min(it->second, s.count);
            it->second -= back;
            d.lootWorth -= (long long)std::max(0, valueOf(s.item)) * back;
        }
        s = ItemStack{};
    };
    auto worstSlot = [&](long long& worth) {
        int worst = -1;
        for (int i = 0; i < INVENTORY_SLOTS; ++i) {
            const ItemStack& s = inv->slots[(size_t)i];
            if (s.item <= 0 || s.count <= 0 || keptItem(s.item)) continue;
            const long long w = (long long)std::max(0, valueOf(s.item)) * s.count;
            if (worst < 0 || w < worth) worst = i, worth = w;
        }
        return worst;
    };
    int left = addToInventory(*inv, gi->item, gi->count);
    if (left == gi->count) {
        const long long want = (long long)std::max(0, valueOf(gi->item)) * gi->count;
        long long worth = 0;
        const int worst = worstSlot(worth);
        if (worst >= 0 && (keptItem(gi->item) || worth * 5 < want * 4)) {
            putDown(worst);
            left = addToInventory(*inv, gi->item, gi->count);
        }
    }
    const int got = gi->count - left;
    if (got <= 0) return false;
    const int picked = gi->item;
    d.loot[picked] += got;
    d.lootWorth += (long long)std::max(0, valueOf(picked)) * got;
    gi->count = left;
    if (left <= 0) world.destroy(g);
    // Heavy junk: while the load slows it by more than half, the stack worth least for its weight goes, if it is worth less for its
    // weight than what was just picked up
    const float pickedDensity = (float)std::max(1, valueOf(picked)) / weightOfItem(picked);
    for (int guard = 0; guard < INVENTORY_SLOTS && encumbranceOf(world, u) > 0.5f; ++guard) {
        int worst = -1;
        float worstDensity = 0.0f;
        for (int i = 0; i < INVENTORY_SLOTS; ++i) {
            const ItemStack& s = inv->slots[(size_t)i];
            if (s.item <= 0 || s.count <= 0 || keptItem(s.item) || s.item == picked) continue;
            const float density = (float)std::max(1, valueOf(s.item)) / weightOfItem(s.item);
            if (worst < 0 || density < worstDensity) worst = i, worstDensity = density;
        }
        if (worst < 0 || worstDensity >= pickedDensity) break;
        putDown(worst);
    }
    playSfx(Sfx::Pickup);
    return true;
}

void App::dungeonPartyStep(float realDt) {
    DungeonState& d = world.resource<DungeonState>();
    const std::vector<ObjectId> party = dungeonParty();
    const ObjectId leader = dungeonHero();
    // Everyone down: back to the Lobby with nothing found
    bool anyUp = false;
    for (ObjectId u : party) anyUp = anyUp || !outCold(world, u);
    if (!anyUp) {
        dungeonUi.fallenFor += realDt;
        if (dungeonUi.fallenFor >= 3.0f) {
            dungeonUi.fallenFor = -1000.0f;   // once
            fadeOutThen([this] { leaveDungeon(DungeonExit::Fallen); });
        }
        return;
    }
    dungeonUi.fallenFor = 0.0f;
    // The lost: whoever of the party walks up to one is joined by them
    for (ObjectId& lostOne : dungeonUi.lost) {
        if (lostOne == NO_OBJECT) continue;
        if (!world.has<Entity>(lostOne)) {
            lostOne = NO_OBJECT;
            continue;
        }
        if (outCold(world, lostOne) || factionOf(world, lostOne) != FACTION_FACTIONLESS) continue;
        const Transform* lt = world.get<Transform>(lostOne);
        bool near = false;
        for (ObjectId u : party) {
            const Transform* ut = world.get<Transform>(u);
            near = near || (!outCold(world, u) && flatDistSq(ut->x, ut->z, lt->x, lt->z) <= 2.5f * 2.5f);
        }
        if (!near) continue;
        const ObjectId joined = spawnUnit(world, terrain, rng, FACTION_PLAYER, lt->x, lt->z);
        if (joined == NO_OBJECT) continue;
        copyPart<Name>(world, lostOne, joined);
        copyPart<Inventory>(world, lostOne, joined);
        copyPart<Equipment>(world, lostOne, joined);
        copyPart<UnitSprite>(world, lostOne, joined);
        copyPart<Body>(world, lostOne, joined);
        copyPart<Stats>(world, lostOne, joined);
        copyPart<Coloration>(world, lostOne, joined);
        world.destroy(lostOne);
        lostOne = NO_OBJECT;
        if (leader != NO_OBJECT) issueFollowOrder(world, { joined }, leader);
        playSfx(Sfx::UiLoaded);
        showNotice(langf("UILABEL_DUNGEON_RECRUITED", { nameOf(world, joined) }), 4.0f);
    }
    // The throne room's boss: when it falls, its hoard of Bombs spills out where it stood
    if (dungeonUi.boss != NO_OBJECT && !dungeonUi.bossDropped) {
        if (const Transform* bt = world.get<Transform>(dungeonUi.boss)) dungeonUi.bossAt = Vec2{ bt->x, bt->z };
        if (!world.has<Entity>(dungeonUi.boss) || outCold(world, dungeonUi.boss)) {
            dungeonUi.bossDropped = true;
            int k = 0;
            for (const auto& [item, n] : bombHoard(d.mission, true)) {
                const float a = (float)k++ * 2.1f;
                const float x = dungeonUi.bossAt.x + std::cos(a) * 0.8f, z = dungeonUi.bossAt.z + std::sin(a) * 0.8f;
                spawnGroundItem(world, Transform{ x, terrain.heightAt(x, z), z }, item, n);
            }
            const Mob* bm = world.get<Mob>(dungeonUi.boss);
            showNotice(langf("UILABEL_DUNGEON_BOSS_DROP", { bm ? lang(mobInfo(bm->kind).nameKey) : std::string() }), 5.0f);
            playSfx(Sfx::UiLoaded);
        }
    }
    // Keeping together under DEMO play: anyone of the party following nobody, with nothing else to do, follows the leader
    dungeonUi.partyWait -= realDt;
    if (dungeonUi.demo && dungeonUi.partyWait <= 0.0f && leader != NO_OBJECT) {
        dungeonUi.partyWait = 0.5f;
        std::vector<ObjectId> drift;
        for (ObjectId u : party) {
            if (u == leader || outCold(world, u)) continue;
            const FollowOrder* fo = world.get<FollowOrder>(u);
            if (fo && fo->target == leader) continue;
            if (!fo && systems_detail::hasPlayerOrder(world, u)) continue;
            drift.push_back(u);
        }
        if (!drift.empty()) issueFollowOrder(world, drift, leader);
    }
}

void App::updateDungeonMode(float realDt) {
    DungeonState& d = world.resource<DungeonState>();
    if (!gameActive || !d.on || screen != Screen::Playing || editing) return;
    const ObjectId hero = dungeonHero();
    const Transform* ht = hero != NO_OBJECT ? world.get<Transform>(hero) : nullptr;
    if (!ht) return;
    if (dungeonUi.demo) {
        // DEMO play runs everywhere, and goes at x4 when it first takes over a level
        runMode = true;
        if (!dungeonUi.paced) {
            dungeonUi.paced = true;
            session.speed = 4;
        }
        if (!session.paused) dungeonDemo(realDt);
    }
    if (!d.inRun) {
        dungeonUi.forfeitArmed = 0.0f;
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
            dungeonUi.houseOpen = false;
            fadeOutThen([this] { startDungeonRun(); });
        }
        return;
    }
    if (d.reached) return;
    if (dungeonUi.forfeitArmed > 0.0f) dungeonUi.forfeitArmed = std::max(0.0f, dungeonUi.forfeitArmed - realDt);
    if (session.paused) return;
    dungeonPartyStep(realDt);
    const std::vector<ObjectId> party = dungeonParty();
    // Loot near any of the party is picked up as they walk (not what they put down themselves)
    for (ObjectId u : party) {
        if (outCold(world, u)) continue;
        const Transform* ut = world.get<Transform>(u);
        for (ObjectId g : world.view<GroundItem, Transform>()) {
            if (dungeonUi.discarded.count(g)) continue;
            const Transform* gt = world.get<Transform>(g);
            if (flatDistSq(ut->x, ut->z, gt->x, gt->z) > DUNGEON_PICKUP_REACH * DUNGEON_PICKUP_REACH) continue;
            partyPickUp(u, g);
        }
    }
    // A locked door near any of them opens with a key one of them carries
    const int key = itemTagged(ITEM_TAG_DUNGEON_KEY);
    for (ObjectId u : party) {
        Inventory* inv = world.get<Inventory>(u);
        if (!inv || key <= 0 || outCold(world, u) || countInSlots(inv->slots.data(), INVENTORY_SLOTS, key) <= 0) continue;
        const Transform* ut = world.get<Transform>(u);
        for (ObjectId e : world.view<Lock, Prop, Transform>()) {
            Lock* l = world.get<Lock>(e);
            if (!l->locked || !propInfo(world.get<Prop>(e)->kind).door) continue;
            const Transform* et = world.get<Transform>(e);
            if (flatDistSq(ut->x, ut->z, et->x, et->z) > DUNGEON_KEY_REACH * DUNGEON_KEY_REACH) continue;
            takeFromSlots(inv->slots.data(), INVENTORY_SLOTS, key, 1);
            l->locked = false;
            playSfx(Sfx::UiToggle);
            showNotice(lang("UILABEL_DUNGEON_DOOR_OPENED"));
            break;
        }
    }
    // The treasure: reached by any of the party
    const Transform tr{ dungeonUi.plan ? dungeonUi.plan->treasureX : DUNGEON_SIZE * 0.5f, 0.0f, dungeonUi.plan ? dungeonUi.plan->treasureZ : DUNGEON_SIZE * 0.5f };
    bool there = false;
    for (ObjectId u : party) {
        const Transform* ut = world.get<Transform>(u);
        there = there || (!outCold(world, u) && flatDistSq(ut->x, ut->z, tr.x, tr.z) <= DUNGEON_TREASURE_REACH * DUNGEON_TREASURE_REACH);
    }
    if (there) {
        d.reached = true;
        d.seconds = dgSecondsAtX1(gs.clockSeconds - d.startClock);
        d.treasureWorth = dungeonTreasureWorth(d.mission);
        d.quickBonus = dungeonQuickBonus(d.mission, d.seconds);
        // Besides its gold: Bombs of every kind, more each mission, and an Escape Feather
        d.reward.clear();
        for (const auto& [item, n] : bombHoard(d.mission, false)) d.reward[item] += n;
        if (const int feather = itemTagged(ITEM_TAG_ESCAPE_FEATHER); feather > 0) d.reward[feather] += DUNGEON_ESCAPE_FEATHERS;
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
    const std::vector<ObjectId> party = dungeonParty();
    if (!endWindow) {
        renderer.drawButton(L.demo, lang(dungeonUi.demo ? "UILABEL_DUNGEON_DEMO_ON" : "UILABEL_DUNGEON_DEMO_OFF"), true, L.demo.contains(mouseX, mouseY));
        renderer.drawRect(L.box, RGBA{ 0.05f, 0.04f, 0.06f, 0.78f });
        const Rect row1{ L.box.x + pad, L.box.y + pad, L.box.w - 2.0f * pad, lineH };
        const Rect row2{ L.box.x + pad, L.box.y + L.box.h - pad - lineH, L.box.w - 2.0f * pad, lineH };
        if (!d.inRun) {
            renderer.drawButton(L.house, lang("UILABEL_DUNGEON_HOUSE"), true, L.house.contains(mouseX, mouseY));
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
        int keys = 0, bombs = 0, feathers = 0;
        const int key = itemTagged(ITEM_TAG_DUNGEON_KEY), feather = itemTagged(ITEM_TAG_ESCAPE_FEATHER);
        for (ObjectId u : party) {
            const Inventory* inv = world.get<Inventory>(u);
            if (!inv) continue;
            if (key > 0) keys += countInSlots(inv->slots.data(), INVENTORY_SLOTS, key);
            for (int b : bombItems()) bombs += countInSlots(inv->slots.data(), INVENTORY_SLOTS, b);
            if (feather > 0) feathers += countInSlots(inv->slots.data(), INVENTORY_SLOTS, feather);
        }
        const int seconds = d.reached ? d.seconds : dgSecondsAtX1(gs.clockSeconds - d.startClock);
        const std::string time = dgMinutes(seconds);
        const float timeW = renderer.listTextWidth(time);
        renderer.drawListTextIn(Rect{ row1.x, row1.y, row1.w - timeW - pad, row1.h },
                                langf("UILABEL_DUNGEON_NAME", { std::to_string(d.mission) }) + "  -  " +
                                    langf("UILABEL_DUNGEON_PARTY", { std::to_string(party.size()) }), accent, false);
        renderer.drawListText(time, row1.x + row1.w - timeW, row1.y, white);
        renderer.drawListTextIn(row2, langf("UILABEL_DUNGEON_RUN_COUNTS", { dgGrouped(d.lootWorth), std::to_string(keys), std::to_string(bombs) }), white, false);
        if (!d.reached) {
            renderer.drawButton(L.forfeit, lang(dungeonUi.forfeitArmed > 0.0f ? "UILABEL_DUNGEON_FORFEIT_SURE" : "UILABEL_DUNGEON_FORFEIT"), true,
                                L.forfeit.contains(mouseX, mouseY));
            if (feathers > 0) {
                renderer.drawButton(L.feather, langf("UILABEL_DUNGEON_FEATHER", { std::to_string(feathers) }), true, L.feather.contains(mouseX, mouseY));
            }
        }
        return;
    }
    if (!d.inRun && dungeonUi.houseOpen) {
        // The House: your units out and about, each with Store; then those kept, each with Take Out and Dismiss
        const DungeonHouseRoll& roll = world.resource<DungeonHouseRoll>();
        renderer.drawThemedPanel(L.houseBox);
        renderer.drawUiTextCentered(renderer.fitListText(langf("UILABEL_DUNGEON_HOUSE_TITLE", { std::to_string(roll.units.size()), std::to_string(DUNGEON_HOUSE_MOST) }),
                                                         L.houseBox.w - 40.0f * s),
                                    L.houseBox.x + L.houseBox.w * 0.5f, L.houseBox.y + 20.0f * s, accent);
        const int rows = (int)party.size() + (int)roll.units.size();
        dungeonUi.houseScroll = std::clamp(dungeonUi.houseScroll, 0, std::max(0, rows - L.houseRows));
        for (int i = 0; i < L.houseRows && dungeonUi.houseScroll + i < rows; ++i) {
            const int at = dungeonUi.houseScroll + i;
            const Rect row{ L.houseList.x, L.houseList.y + (float)i * L.houseRowH, L.houseList.w, L.houseRowH };
            Rect first, second;
            houseRowButtons(row, s, first, second);
            const Rect nameBox{ row.x, row.y + (row.h - lineH) * 0.5f, first.x - row.x - pad, lineH };
            renderer.drawRect(Rect{ row.x, row.y + row.h - 1.0f, row.w, 1.0f }, RGBA{ 1.0f, 1.0f, 1.0f, 0.08f });
            if (at < (int)party.size()) {
                const ObjectId u = party[(size_t)at];
                renderer.drawListTextIn(nameBox, nameOf(world, u), white, false);
                renderer.drawButton(first, lang("UILABEL_DUNGEON_HOUSE_STORE"), party.size() > 1 && (int)roll.units.size() < DUNGEON_HOUSE_MOST,
                                    first.contains(mouseX, mouseY));
            } else {
                const size_t k = (size_t)(at - (int)party.size());
                renderer.drawListTextIn(nameBox, roll.units[k].name.empty() ? lang("UILABEL_DUNGEON_HOUSE_KEPT") : roll.units[k].name, gray, false);
                renderer.drawButton(first, lang("UILABEL_DUNGEON_HOUSE_TAKE"), true, first.contains(mouseX, mouseY));
                const bool armed = dungeonUi.dismissArmed == (ObjectId)(k + 1);
                renderer.drawButton(second, armed ? lang("UILABEL_DUNGEON_HOUSE_DISMISS_SURE") : langf("UILABEL_DUNGEON_HOUSE_DISMISS", { std::to_string(DUNGEON_DISMISS_GOLD) }),
                                    true, second.contains(mouseX, mouseY));
            }
        }
        if (rows > L.houseRows && L.houseRows > 0) {
            const float share = (float)L.houseRows / (float)rows, along = (float)dungeonUi.houseScroll / (float)rows;
            renderer.drawRect(Rect{ L.houseList.x + L.houseList.w + 6.0f * s, L.houseList.y + L.houseList.h * along, 3.0f * s, L.houseList.h * share }, gray);
        }
        renderer.drawButton(L.houseClose, lang("UILABEL_DUNGEON_HOUSE_CLOSE"), true, L.houseClose.contains(mouseX, mouseY));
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
    // Besides its gold, the treasure gave Bombs and an Escape Feather
    renderer.drawListTextIn(Rect{ L.end.x + 20.0f * s, y - 4.0f * s, lineW, lineH }, langf("UILABEL_DUNGEON_REWARD", { itemList(d.reward) }), cyan, false);
    renderer.drawListTextIn(Rect{ L.list.x, L.list.y - 28.0f * s, L.list.w, lineH }, lang("UILABEL_DUNGEON_FOUND"), accent, false);
    std::vector<std::pair<int, int>> found;
    for (const auto& [item, n] : d.loot) {
        if (n > 0) found.push_back({ item, n });
    }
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
    DungeonState& d = world.resource<DungeonState>();
    if (!gameActive || !d.on || screen != Screen::Playing || editing) return false;
    const DungeonHudLayout L = layoutDungeonHud(winW, winH, session.paused ? renderer.pauseBarHeight(true) : 0.0f);
    const float s = uiScaleFor((float)winH);
    // The House window, over everything else
    if (!d.inRun && dungeonUi.houseOpen) {
        if (L.houseClose.contains(x, y)) {
            playSfx(Sfx::UiClick);
            dungeonUi.houseOpen = false;
            return true;
        }
        DungeonHouseRoll& roll = world.resource<DungeonHouseRoll>();
        const std::vector<ObjectId> party = dungeonParty();
        const int rows = (int)party.size() + (int)roll.units.size();
        for (int i = 0; i < L.houseRows && dungeonUi.houseScroll + i < rows; ++i) {
            const int at = dungeonUi.houseScroll + i;
            const Rect row{ L.houseList.x, L.houseList.y + (float)i * L.houseRowH, L.houseList.w, L.houseRowH };
            Rect first, second;
            houseRowButtons(row, s, first, second);
            if (at < (int)party.size()) {
                if (!first.contains(x, y)) continue;
                if (party.size() <= 1) {
                    showNotice(lang("UILABEL_DUNGEON_HOUSE_LAST"));
                } else if ((int)roll.units.size() >= DUNGEON_HOUSE_MOST) {
                    showNotice(lang("UILABEL_DUNGEON_HOUSE_FULL"));
                } else {
                    // Into the House: out of the world, kept as it is
                    const ObjectId u = party[(size_t)at];
                    SaveUnit su = captureLoneUnit(world, u);
                    su.followUnit = su.defendUnit = su.attackUnit = -1;
                    su.move.reset();
                    roll.units.push_back(std::move(su));
                    world.destroy(u);
                    if (dungeonUi.leader == u) dungeonUi.leader = NO_OBJECT;
                    playSfx(Sfx::Occupy);
                    writeSave(dungeonLobbyPath(), lang("UILABEL_DUNGEON_LOBBY"), false);
                }
                return true;
            }
            const size_t k = (size_t)(at - (int)party.size());
            if (first.contains(x, y)) {
                // Out of the House by its door
                const ObjectId house = dungeonHouse();
                const Transform* ht = house != NO_OBJECT ? world.get<Transform>(house) : nullptr;
                SaveUnit su = roll.units[k];
                const float ox = ht ? ht->x + (float)((int)(k % 3) - 1) * 0.9f : DUNGEON_LOBBY_MID, oz = ht ? ht->z + 3.2f : DUNGEON_LOBBY_MID;
                su.at = Transform{ ox, terrain.heightAt(ox, oz), oz };
                roll.units.erase(roll.units.begin() + (long)k);
                restoreLoneUnit(world, su);
                dungeonUi.dismissArmed = NO_OBJECT;
                playSfx(Sfx::Occupy);
                writeSave(dungeonLobbyPath(), lang("UILABEL_DUNGEON_LOBBY"), false);
                return true;
            }
            if (second.contains(x, y)) {
                if (dungeonUi.dismissArmed != (ObjectId)(k + 1)) {
                    dungeonUi.dismissArmed = (ObjectId)(k + 1);
                    playSfx(Sfx::UiToggle);
                    return true;
                }
                // Let go: they leave you gold, and what they carried, in the Hoard
                const SaveUnit su = roll.units[k];
                roll.units.erase(roll.units.begin() + (long)k);
                dungeonUi.dismissArmed = NO_OBJECT;
                if (const ObjectId hoard = firstOfKind(world, "DungeonHoard"); hoard != NO_OBJECT) {
                    if (Storage* st = world.get<Storage>(hoard)) {
                        if (const int gold = itemTagged(ITEM_TAG_GOLD_COIN); gold > 0) addToStore(*st, gold, DUNGEON_DISMISS_GOLD);
                        for (const SaveSlot& sl : su.stacks) addToStore(*st, sl.stack.item, sl.stack.count);
                    }
                }
                playSfx(Sfx::UiLoaded);
                showNotice(langf("UILABEL_DUNGEON_DISMISSED", { su.name, std::to_string(DUNGEON_DISMISS_GOLD) }), 4.0f);
                writeSave(dungeonLobbyPath(), lang("UILABEL_DUNGEON_LOBBY"), false);
                return true;
            }
        }
        return L.houseBox.contains(x, y);   // the window takes every click on it
    }
    if (L.demo.contains(x, y)) {
        playSfx(Sfx::UiToggle);
        dungeonUi.demo = !dungeonUi.demo;
        dungeonUi.demoGoal = Vec2{ -1.0f, -1.0f };
        dungeonUi.paced = false;
        followUnit = dungeonUi.demo ? dungeonHero() : NO_OBJECT;
        return true;
    }
    if (!d.inRun && L.house.contains(x, y)) {
        playSfx(Sfx::UiMenuOpen);
        dungeonUi.houseOpen = !dungeonUi.houseOpen;
        dungeonUi.houseScroll = 0;
        dungeonUi.dismissArmed = NO_OBJECT;
        return true;
    }
    if (d.inRun && !d.reached) {
        if (L.forfeit.contains(x, y)) {
            // Twice, to be sure: everything found is lost
            if (dungeonUi.forfeitArmed <= 0.0f) {
                dungeonUi.forfeitArmed = 3.0f;
                playSfx(Sfx::UiToggle);
            } else {
                dungeonUi.forfeitArmed = 0.0f;
                playSfx(Sfx::UiClick);
                fadeOutThen([this] { leaveDungeon(DungeonExit::Forfeit); });
            }
            return true;
        }
        if (L.feather.contains(x, y) && useEscapeFeather()) return true;
    }
    if (!d.inRun || !d.reached || !dungeonUi.endShown) return false;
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
    if (!gameActive || !d.on || screen != Screen::Playing) return false;
    const DungeonHudLayout L = layoutDungeonHud(winW, winH, 0.0f);
    if (!d.inRun && dungeonUi.houseOpen) {
        if (!L.houseBox.contains(x, y)) return false;
        dungeonUi.houseScroll = std::max(0, dungeonUi.houseScroll + (wheel > 0.0f ? -1 : 1));
        return true;
    }
    if (!d.reached || !dungeonUi.endShown) return false;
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
    out += " | party " + std::to_string(dungeonParty().size()) + ", housed " + std::to_string(world.resource<DungeonHouseRoll>().units.size());
    if (d.inRun && dungeonUi.plan) {
        const DungeonPlan& p = *dungeonUi.plan;
        int lava = 0, pits = 0, thrones = 0;
        std::string where;
        for (const DungeonRoom& r : p.rooms) {
            if (r.kind == DungeonRoomKind::Lava && !lava) where += " | lava room " + std::to_string((int)r.midX) + " " + std::to_string((int)r.midZ);
            if (r.kind == DungeonRoomKind::Pit && !pits) where += " | pit room " + std::to_string((int)r.midX) + " " + std::to_string((int)r.midZ);
            lava += r.kind == DungeonRoomKind::Lava;
            pits += r.kind == DungeonRoomKind::Pit;
            thrones += r.kind == DungeonRoomKind::Throne;
        }
        for (ObjectId u : dungeonUi.lost) {
            if (const Transform* lt = u != NO_OBJECT ? world.get<Transform>(u) : nullptr) {
                where += " | lost one " + std::to_string((int)lt->x) + " " + std::to_string((int)lt->z);
                break;
            }
        }
        out += where;
        int lostLeft = 0;
        for (ObjectId u : dungeonUi.lost) lostLeft += u != NO_OBJECT;
        out += " | rooms " + std::to_string(p.rooms.size()) + " (lava " + std::to_string(lava) + ", pits " + std::to_string(pits) + ", throne " +
               std::to_string(thrones) + "), doors " + std::to_string(p.doors.size()) + ", torches " + std::to_string(p.torches.size()) +
               ", mobs " + std::to_string(p.mobs.size()) + ", props " + std::to_string(p.props.size()) + ", lost " + std::to_string(lostLeft) + " of " +
               std::to_string(p.recruits.size()) + ", loot " + std::to_string(p.loot.size()) +
               " | spawn " + std::to_string((int)p.spawnX) + " " + std::to_string((int)p.spawnZ) + " | treasure " + std::to_string((int)p.treasureX) + " " +
               std::to_string((int)p.treasureZ);
        if (p.bossX >= 0.0f) out += " | boss " + std::to_string((int)p.bossX) + " " + std::to_string((int)p.bossZ) + (dungeonUi.bossDropped ? " (down)" : "");
        out += " | loot worth " + std::to_string(d.lootWorth) + (d.reached ? " | REACHED score " + std::to_string(d.score) : std::string());
    }
    out += " | best " + std::to_string(d.bestScore) + ", done " + std::to_string(d.done);
    return out;
}

// DEMO play: the game plays Dungeon Mode by itself, running, at x4 when it takes over. In the Lobby it walks to the Portal; in a dungeon
// the leader goes for loot close by, then anyone lost still to be found, else the treasure (else a key, else any loot it can reach), on
// the shortest way through the dungeon's own tiles, the others following it; it waits for any of them left far behind, and the party
// turns on foes that come near. A locked door on that way it opens with a key, or blows open with its Bombs, one at a time from the tile
// before it; with neither, a locked door is rock to it. It keeps clear of the throne room's boss until the party is four strong. With
// every pack full it uses an Escape Feather. After the treasure it goes back to the Lobby on its own, a few seconds after the end window.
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
    const std::vector<ObjectId> party = dungeonParty();
    // Every pack full: out with an Escape Feather and all that was found
    {
        bool full = !party.empty();
        for (ObjectId u : party) {
            const Inventory* inv = world.get<Inventory>(u);
            int empty = 0;
            if (inv) {
                for (const ItemStack& s : inv->slots) empty += s.item <= 0 || s.count <= 0;
            }
            full = full && inv && empty < 2;
        }
        if (full && useEscapeFeather()) return;
    }
    // Waiting for a Bomb: planting one, running from one, or one lit close by
    if (world.has<PlantBomb>(hero) || world.has<BombDodge>(hero)) return;
    for (ObjectId b : world.view<Fuse, Transform>()) {
        const Transform* bt = world.get<Transform>(b);
        if (flatDistSq(ht->x, ht->z, bt->x, bt->z) < 36.0f) return;
    }
    // A foe close by: the whole party goes for it
    {
        ObjectId foe = NO_OBJECT;
        float best = 5.5f * 5.5f;
        for (ObjectId m : world.view<Mob, Transform>()) {
            if (outCold(world, m) || factionOf(world, m) == FACTION_PLAYER) continue;
            const Transform* mt = world.get<Transform>(m);
            const float dd = flatDistSq(ht->x, ht->z, mt->x, mt->z);
            if (dd < best) best = dd, foe = m;
        }
        if (foe != NO_OBJECT) {
            std::vector<ObjectId> fighters;
            for (ObjectId u : party) {
                const AttackOrder* ao = world.get<AttackOrder>(u);
                if (!outCold(world, u) && (!ao || ao->target != foe)) fighters.push_back(u);
            }
            if (!fighters.empty()) issueAttackOrder(world, fighters, foe);
            dungeonUi.demoGoal = Vec2{ -1.0f, -1.0f };
            return;
        }
        // No foe near: the others go back to following
        std::vector<ObjectId> back;
        for (ObjectId u : party) {
            if (u != hero && world.has<AttackOrder>(u)) back.push_back(u);
        }
        if (!back.empty()) issueFollowOrder(world, back, hero);
        world.remove<AttackOrder>(hero);
    }
    // One of the party left far behind: the leader waits for them
    for (ObjectId u : party) {
        if (u == hero || outCold(world, u)) continue;
        const Transform* ut = world.get<Transform>(u);
        if (flatDistSq(ht->x, ht->z, ut->x, ut->z) > 8.0f * 8.0f) {
            if (dungeonUi.demoGoal.x >= 0.0f) issueMoveOrder(world, terrain, { hero }, Vec2{ ht->x, ht->z });
            dungeonUi.demoGoal = Vec2{ -1.0f, -1.0f };
            return;
        }
    }
    const DungeonPlan& p = *dungeonUi.plan;
    const Inventory* inv = world.get<Inventory>(hero);
    const int key = itemTagged(ITEM_TAG_DUNGEON_KEY);
    int keys = 0;
    for (ObjectId u : party) {
        if (const Inventory* pi = world.get<Inventory>(u); pi && key > 0) keys += countInSlots(pi->slots.data(), INVENTORY_SLOTS, key);
    }
    const int bombs = inv ? countInSlots(inv->slots.data(), INVENTORY_SLOTS, plainBomb()) : 0;
    auto lockedDoor = [&](int x, int z) {
        const auto it = dungeonUi.doorAt.find(tileKey(x, z));
        if (it == dungeonUi.doorAt.end()) return false;
        const Lock* l = world.get<Lock>(it->second);
        return l && l->locked;
    };
    const bool canOpen = keys > 0 || bombs > 0;
    // The boss's room is no place for a small party
    const bool shunBoss = dungeonUi.boss != NO_OBJECT && !dungeonUi.bossDropped && party.size() < 4 && dungeonUi.bossAt.x >= 0.0f;
    auto bossNear = [&](int x, int z) { return shunBoss && flatDistSq(x + 0.5f, z + 0.5f, dungeonUi.bossAt.x, dungeonUi.bossAt.z) < 10.0f * 10.0f; };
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
            if (bossNear(nx, nz)) continue;
            dist[(size_t)nz * n + nx] = dist[(size_t)at] + 1;
            queue.push_back(nz * n + nx);
        }
    }
    auto stepsTo = [&](float x, float z) {
        const int tx = tileOf(x), tz = tileOf(z);
        return tx < 0 || tz < 0 || tx >= n || tz >= n ? -1 : dist[(size_t)tz * n + tx];
    };
    // Where to: loot close by, else the lost, else the treasure, else the nearest key, else the nearest loot
    int bestSteps = -1;
    Vec2 target{ 0.0f, 0.0f };
    auto consider = [&](float x, float z, int most) {
        const int st = stepsTo(x, z);
        if (st < 0 || (most >= 0 && st > most) || (bestSteps >= 0 && st >= bestSteps)) return;
        bestSteps = st;
        target = Vec2{ x, z };
    };
    for (ObjectId g : world.view<GroundItem, Transform>()) {
        if (dungeonUi.discarded.count(g)) continue;
        const Transform* gt = world.get<Transform>(g);
        if (flatDistSq(ht->x, ht->z, gt->x, gt->z) < 14.0f * 14.0f) consider(gt->x, gt->z, 14);
    }
    if (bestSteps < 0) {
        for (ObjectId u : dungeonUi.lost) {
            if (u == NO_OBJECT || !world.has<Entity>(u) || outCold(world, u)) continue;
            const Transform* lt = world.get<Transform>(u);
            consider(lt->x, lt->z, -1);
        }
    }
    if (bestSteps < 0) consider(p.treasureX, p.treasureZ, -1);
    if (bestSteps < 0) {
        for (ObjectId g : world.view<GroundItem, Transform>()) {
            if (world.get<GroundItem>(g)->item != key) continue;
            const Transform* gt = world.get<Transform>(g);
            consider(gt->x, gt->z, -1);
        }
    }
    if (bestSteps < 0) {
        for (ObjectId g : world.view<GroundItem, Transform>()) {
            if (dungeonUi.discarded.count(g)) continue;
            const Transform* gt = world.get<Transform>(g);
            consider(gt->x, gt->z, -1);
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
