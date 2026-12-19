#include "npc_steward.h"

#include "build.h"
#include "building.h"
#include "calendar.h"
#include "claims.h"
#include "equip.h"
#include "factions.h"
#include "game_log.h"
#include "language.h"
#include "hostility.h"
#include "inventory.h"
#include "items.h"
#include "land_work.h"
#include "mobs.h"
#include "prop_index.h"
#include "props.h"
#include "recipes.h"
#include "research.h"
#include "systems.h"
#include "systems_internal.h"
#include "wheelbarrow.h"
#include "world_labels.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace systems_detail;

namespace {
constexpr int STEWARD_GEAR_TRIPS = 2;        // tool and gear fetches sent a faction an hour
constexpr float STEWARD_TRIP_SECONDS = 240.0f;   // an errand not done by then (seconds of play) is given up
constexpr float STEWARD_HAUL_SECONDS = 900.0f;   // a haul: there and back, and the Load
constexpr int STEWARD_HAUL_HOURS = 6;
constexpr int STEWARD_FORGE_LOW = 4;        // a Forge holding fewer items than this is brought a load
constexpr int STEWARD_FORGE_LOAD = 10;
constexpr int STEWARD_SULFUR_WANTED = 24;   // Sulfur kept for Bombs
constexpr int STEWARD_INGOTS_WANTED = 60;
constexpr int STEWARD_BOMBERS = 3;       // Fortified a faction at war arms with Bombs at dusk
constexpr int STEWARD_BOMBS_EACH = 4;
constexpr float STEWARD_HAUL_REACH = 50.0f;   // how far past its claim it looks for a deposit to bring home
constexpr float STEWARD_FEED_REACH = 20.0f;   // spent nodes this far past its claim are fed too

PropKind kindNamed(const char* key) {
    PropKind k = PropKind::Wagon;
    return propKindNamed(key, k) ? k : PropKind::Wagon;
}
bool hasKind(const char* key) {
    PropKind k{};
    return propKindNamed(key, k);
}

bool unitInClaim(World& w, ObjectId u, const Claim& c) {
    const Transform* tr = w.get<Transform>(u);
    return tr && std::hypot(tr->x - c.x, tr->z - c.z) <= c.radius;
}

// Free for an errand: nothing ordered, nothing under way, standing in the claim
bool idleFor(World& w, ObjectId u, const Claim& c) {
    if (!w.has<Entity>(u) || w.has<Mob>(u) || outCold(w, u) || w.has<Carried>(u)) return false;
    if (w.has<Working>(u) || w.has<PropOrder>(u) || w.has<CraftJob>(u) || w.has<StewardTrip>(u) || w.has<BuildJob>(u)) return false;
    if (w.has<PlantOrder>(u) || w.has<ReplantAt>(u) || w.has<Pushing>(u) || hasPlayerOrder(w, u)) return false;
    return unitInClaim(w, u, c);
}

int countHeld(World& w, ObjectId u, int item) {
    int n = 0;
    if (const Inventory* inv = w.get<Inventory>(u)) n += countInSlots(inv->slots.data(), INVENTORY_SLOTS, item);
    if (const Equipment* eq = w.get<Equipment>(u)) {
        for (int it : eq->items) n += it == item ? 1 : 0;
    }
    return n;
}

// The faction's stores (not benches, Altars or stalls), finished
std::vector<ObjectId> storesOf(World& w, const std::vector<Claim>& claims, int faction) {
    std::vector<ObjectId> out;
    for (ObjectId s : w.view<Storage, Prop, Transform>()) {
        const PropInfo& info = propInfo(w.get<Prop>(s)->kind);
        if (info.advanced || info.claimsLand || info.stall || info.wheelbarrow || w.has<Blueprint>(s)) continue;
        if (propOfFaction(w, claims, s, faction)) out.push_back(s);
    }
    return out;
}

int storeCount(World& w, ObjectId s, int item) {
    const Storage* st = w.get<Storage>(s);
    return st ? countInSlots(st->slots.data(), (int)st->slots.size(), item) : 0;
}

// The nearest store of these holding the item that the unit may open
ObjectId nearestWith(World& w, const std::vector<Claim>& claims, const std::vector<ObjectId>& stores, ObjectId u, int item) {
    const Transform* ut = w.get<Transform>(u);
    ObjectId best = NO_OBJECT;
    float bestD2 = 0.0f;
    for (ObjectId s : stores) {
        if (!ut || storeCount(w, s, item) <= 0 || lockShutFor(w, claims, s, u)) continue;
        const float d2 = distSq(*w.get<Transform>(s), *ut);
        if (best == NO_OBJECT || d2 < bestD2) {
            best = s;
            bestD2 = d2;
        }
    }
    return best;
}

// Items with these recipe keys' products, for the tool kinds
std::vector<int> toolItems(ToolKind kind) {
    std::vector<int> out;
    for (int id = 1; id < 1000; ++id) {
        if (findItem(id) && toolSpeedOfItem(id, kind) > 0.0f) out.push_back(id);
    }
    return out;
}
const std::vector<int>& toolItemsCached(ToolKind kind) {
    static const std::vector<int> lists[3] = { toolItems(ToolKind::Shovel), toolItems(ToolKind::Pickaxe), toolItems(ToolKind::Hatchet) };
    return lists[(int)kind];
}

int recipeItem(const char* key) {
    const int r = recipeNamed(key);
    return r >= 0 ? recipes()[(size_t)r].item : 0;
}

// Paid for from the stores, leaving STEWARD_BUILD_RESERVE of what it builds with (Wood Logs, Stone) for its builders, unless it is
// a tool or ammunition (spare: a Hatchet pays its log back in faster felling, and archers with no arrows can't fight)
constexpr int STEWARD_BUILD_RESERVE = 10;
bool affordable(World& w, int faction, int recipe, bool spare) {
    for (const RecipeInput& in : recipes()[(size_t)recipe].inputs) {
        const bool building = in.item == materialItem(BuildMaterial::Wood) || in.item == materialItem(BuildMaterial::Stone);
        if (factionStock(w, faction, in.item) < in.count + (building && !spare ? STEWARD_BUILD_RESERVE : 0)) return false;
    }
    return true;
}

struct Want {
    const char* recipe;      // the better one, used when researched and paid for
    const char* fallback;    // else this (or nullptr)
    int target;              // how many the faction should have
    int have;                // how many it has, stores and units together
    bool first = false;      // made before anything else while it has none (a Shovel: prospecting, and so research, wait on one)
    bool spare = false;      // made even from the builders' last logs and stone (tools, arrows)
};

// The faction's units, citizens and Fortified
struct Folk {
    std::vector<ObjectId> all, citizens, fortified;
};
Folk folkOf(World& w, int faction) {
    Folk f;
    for (ObjectId u : w.view<Entity, Transform, Inventory>()) {
        if (w.has<Mob>(u) || factionOf(w, u) != faction || outCold(w, u)) continue;
        f.all.push_back(u);
        if (w.has<Fortified>(u)) f.fortified.push_back(u);
        else if (w.has<Citizen>(u)) f.citizens.push_back(u);
    }
    return f;
}

int unitsWithTool(World& w, const std::vector<ObjectId>& units, ToolKind kind) {
    int n = 0;
    for (ObjectId u : units) n += hasTool(w, u, kind) ? 1 : 0;
    return n;
}
int storedOfItems(World& w, int faction, const std::vector<int>& items) {
    int n = 0;
    for (int it : items) n += factionStock(w, faction, it);
    return n;
}

int heldByAll(World& w, const Folk& f, int faction, int item) {
    int n = factionStock(w, faction, item);
    for (ObjectId u : f.all) n += countHeld(w, u, item);
    return n;
}

// Picks the order for one bench from its wants: the one furthest short that the faction can make now
void setBenchOrder(World& w, int faction, ObjectId bench, const std::vector<Want>& wants, StewardCounts& log) {
    const Prop* bp = w.get<Prop>(bench);
    int bestRecipe = -1, bestShort = 0, bestKeep = 0;
    for (const Want& want : wants) {
        const int shortBy = want.target - want.have + (want.first && want.have <= 0 ? 1000 : 0);
        if (shortBy <= bestShort) continue;
        int pick = -1;
        for (const char* key : { want.recipe, want.fallback }) {
            if (!key) continue;
            const int r = recipeNamed(key);
            if (r < 0 || recipes()[(size_t)r].station != bp->kind || !recipeUnlocked(w, faction, r) || !affordable(w, faction, r, want.spare)) continue;
            pick = r;
            break;
        }
        if (pick < 0) continue;
        bestRecipe = pick;
        bestShort = shortBy;
        // The order's stock is counted in the stores alone
        bestKeep = factionStock(w, faction, recipes()[(size_t)pick].item) +
                   std::max(1, std::min(shortBy, want.target - want.have) / std::max(1, recipes()[(size_t)pick].count));
    }
    const CraftOrder* now = w.get<CraftOrder>(bench);
    if (bestRecipe < 0) {
        // Nothing short: the order stops making more
        if (now && now->keep > 0 && now->recipe >= 0) setCraftOrder(w, bench, now->recipe, 0);
        return;
    }
    if (now && now->recipe == bestRecipe && now->keep == bestKeep) return;
    if (setCraftOrder(w, bench, bestRecipe, bestKeep)) ++log.orders;
}

// The benches of a kind the faction has: finished, and how many wait to be built
void benchesOf(World& w, const std::vector<Claim>& claims, int faction, PropKind kind, std::vector<ObjectId>& done, int& pending) {
    for (ObjectId p : w.view<Prop, Transform>()) {
        if (w.get<Prop>(p)->kind != kind || !propOfFaction(w, claims, p, faction)) continue;
        if (w.has<Blueprint>(p)) ++pending;
        else done.push_back(p);
    }
}

// A spot round the Altar where the prop may stand: rings out to six tenths of the claim, from the hour
bool laySpot(World& w, Terrain& t, const std::vector<Claim>& claims, const Claim& c, PropKind kind, unsigned seed) {
    for (int k = 0; k < 40; ++k) {
        const float turn = (float)((seed + (unsigned)k * 2399u) % 6283u) * 0.001f;
        const float r = 6.0f + (float)(k % 8) * std::max(1.0f, (c.radius * 0.6f - 6.0f) / 8.0f);
        float x = 0.0f, z = 0.0f;
        snapBuildSpot(kind, c.x + std::cos(turn) * r, c.z + std::sin(turn) * r, x, z);
        if (checkBuildSpot(w, t, kind, x, z, 0, c.owner, &claims, 0.0f) != BuildCheck::Ok) continue;
        if (placeCostedProp(w, t, kind, x, z, 0.0f, c.owner) != NO_OBJECT) return true;
    }
    return false;
}

void startTrip(World& w, ObjectId u, StewardTrip trip) {
    clearOrders(w, u);
    holdTasks(w, u);
    w.add(u, trip);
}

// An open spot about this share of the claim's radius out from its Altar with open ground all round it (room to put down what a
// vehicle carries), or false
bool openSpot(World& w, Terrain& t, const Claim& c, unsigned seed, float share, float& x, float& z) {
    for (int k = 0; k < 24; ++k) {
        const float turn = (float)((seed + (unsigned)k * 2399u) % 6283u) * 0.001f;
        const float r = std::max(5.0f, c.radius * share);
        x = std::floor(c.x + std::cos(turn) * r) + 0.5f;
        z = std::floor(c.z + std::sin(turn) * r) + 0.5f;
        bool clear = true;
        for (int dz = -1; dz <= 1 && clear; ++dz) {
            for (int dx = -1; dx <= 1 && clear; ++dx) clear = plantSpotOk(w, t, x + (float)dx, z + (float)dz, 0, c.owner);
        }
        if (clear) return true;
    }
    return false;
}

// A free spot near the Altar to put something down, or false
bool homeSpot(World& w, Terrain& t, const Claim& c, unsigned seed, float& x, float& z) {
    for (int k = 0; k < 24; ++k) {
        const float turn = (float)((seed + (unsigned)k * 1777u) % 6283u) * 0.001f;
        const float r = 4.0f + (float)(k % 6) * 1.5f;
        x = std::floor(c.x + std::cos(turn) * r) + 0.5f;
        z = std::floor(c.z + std::sin(turn) * r) + 0.5f;
        if (plantSpotOk(w, t, x, z, 0, c.owner)) return true;
    }
    return false;
}

void stewardFaction(World& w, Terrain& t, const std::vector<Claim>& claims, const Claim& c, long long hour) {
    StewardCounts& log = w.resource<StewardLog>().by[c.owner];
    const int f = c.owner;
    const Folk folk = folkOf(w, f);
    if (folk.all.empty()) return;
    const unsigned seed = (unsigned)hour * 2654435761u + (unsigned)f * 97u;
    const std::vector<ObjectId> stores = storesOf(w, claims, f);
    std::vector<ObjectId> idle;
    for (ObjectId u : folk.citizens) {
        if (idleFor(w, u, c)) idle.push_back(u);
    }
    auto takeIdle = [&](auto pred) {
        for (size_t i = 0; i < idle.size(); ++i) {
            if (!pred(idle[i])) continue;
            const ObjectId u = idle[i];
            idle.erase(idle.begin() + (long)i);
            return u;
        }
        return NO_OBJECT;
    };

    // 1. Workbenches, one waiting at a time
    static const char* BENCHES[] = { "ToolBench", "Forge", "AmmoBench", "WeaponBench", "ArmorBench", "BombMachine" };
    std::map<std::string, std::vector<ObjectId>> benches;
    int pending = 0;
    for (const char* key : BENCHES) {
        if (!hasKind(key)) continue;
        benchesOf(w, claims, f, kindNamed(key), benches[key], pending);
    }
    // And the stockpiles for what they make, once the bench that makes it stands: ore, ingots and sulfur by the Forge, Bombs by the
    // Bomb Machine (automation.cpp puts each kind in its own stockpile first)
    static const std::pair<const char*, const char*> PILES[] = {
        { "OreStockpile", "Forge" }, { "IronStockpile", "Forge" }, { "SulfurStockpile", "Forge" }, { "BombStockpile", "BombMachine" } };
    std::map<std::string, std::vector<ObjectId>> piles;
    for (const auto& [key, after] : PILES) {
        if (hasKind(key)) benchesOf(w, claims, f, kindNamed(key), piles[key], pending);
    }
    if (pending == 0) {
        bool laid = false;
        for (const char* key : BENCHES) {
            if (!hasKind(key) || !benches[key].empty()) continue;
            if (laySpot(w, t, claims, c, kindNamed(key), seed)) ++log.stations;
            laid = true;
            break;   // the first it lacks, or none this hour
        }
        for (const auto& [key, after] : PILES) {
            if (laid || !hasKind(key) || !piles[key].empty() || benches[after].empty()) continue;
            if (laySpot(w, t, claims, c, kindNamed(key), seed ^ 0x9e3779b9u)) ++log.stations;
            break;
        }
    }

    // 2. Crafting Orders on the finished benches
    const int n = (int)folk.citizens.size();
    const int shovels = unitsWithTool(w, folk.citizens, ToolKind::Shovel) + storedOfItems(w, f, toolItemsCached(ToolKind::Shovel));
    const int picks = unitsWithTool(w, folk.citizens, ToolKind::Pickaxe) + storedOfItems(w, f, toolItemsCached(ToolKind::Pickaxe));
    const int hatchets = unitsWithTool(w, folk.citizens, ToolKind::Hatchet) + storedOfItems(w, f, toolItemsCached(ToolKind::Hatchet));
    int barrows = 0, wagons = 0;
    for (ObjectId p : w.view<Prop, Owner>()) {
        if (w.get<Owner>(p)->faction != f) continue;
        const PropInfo& info = propInfo(w.get<Prop>(p)->kind);
        if (info.wheelbarrow) ++(info.pulled ? wagons : barrows);
    }
    barrows += heldByAll(w, folk, f, recipeItem("PackedWheelbarrow"));
    wagons += heldByAll(w, folk, f, recipeItem("PackedWagon"));
    int unarmed = 0;
    for (ObjectId u : folk.fortified) {
        const Equipment* eq = w.get<Equipment>(u);
        if (eq && eq->items[GearSlot::MainHand] == 0) ++unarmed;
    }
    const int fighters = (int)folk.fortified.size();
    const std::map<std::string, std::vector<Want>> wants{
        { "ToolBench", { { "Hatchet", "StoneHatchet", std::max(1, n / 3), hatchets, false, true },
                         { "Pickaxe", "StonePickaxe", std::max(1, n / 4), picks, false, true },
                         { "Shovel", "StoneShovel", std::max(1, n / 6), shovels, true, true },
                         { "PackedWheelbarrow", nullptr, 1, barrows },
                         { "PackedWagon", nullptr, n >= 12 ? 1 : 0, wagons } } },
        { "AmmoBench", { { "WoodArrows", nullptr, std::min(120, 30 + 10 * fighters), factionStock(w, f, recipeItem("WoodArrows")), false, true } } },
        { "WeaponBench", { { "ShortSword", "Dagger", unarmed + 1, factionStock(w, f, recipeItem("ShortSword")) + factionStock(w, f, recipeItem("Dagger")) },
                           { "ShortBow", nullptr, fighters > 4 ? 2 : 0, factionStock(w, f, recipeItem("ShortBow")) } } },
        { "ArmorBench", { { "Helm", "Hood", 2, factionStock(w, f, recipeItem("Helm")) + factionStock(w, f, recipeItem("Hood")) },
                          { "Tunic", nullptr, 2, factionStock(w, f, recipeItem("Tunic")) },
                          { "Boots", nullptr, 2, factionStock(w, f, recipeItem("Boots")) } } },
        { "BombMachine", { { "Bombs", nullptr, 8, factionStock(w, f, recipeItem("Bombs")) },
                           { "MegaBombs", nullptr, 2, factionStock(w, f, recipeItem("MegaBombs")) } } },
    };
    for (const auto& [key, list] : wants) {
        for (ObjectId bench : benches[key]) setBenchOrder(w, f, bench, list, log);
    }

    // 3. Research: the first open node it can pay for, by branch
    {
        const int widgets = widgetsHeld(w, f);
        int pick = -1;
        for (const char* branch : { "Tools", "Weapons", "Ammunition", "Armor" }) {
            for (int i = 0; i < (int)researchNodes().size() && pick < 0; ++i) {
                const ResearchNode& node = researchNodes()[(size_t)i];
                if (node.branch == branch && !nodeDone(w, f, i) && nodeOpen(w, f, i) && node.widgets <= widgets) pick = i;
            }
            if (pick >= 0) break;
        }
        if (pick >= 0 && researchNode(w, f, pick)) ++log.researched;
    }

    // 4. Prospecting while research is left to pay for
    bool researchLeft = false;
    for (int i = 0; i < (int)researchNodes().size(); ++i) researchLeft |= !nodeDone(w, f, i);
    if (researchLeft) {
        const ObjectId u = takeIdle([&](ObjectId v) { return hasTool(w, v, ToolKind::Shovel) && !w.has<ProspectedAt>(v); });
        const ObjectId again = u != NO_OBJECT ? u : takeIdle([&](ObjectId v) {
            const ProspectedAt* at = w.get<ProspectedAt>(v);
            return hasTool(w, v, ToolKind::Shovel) && at && w.resource<WorldClock>().seconds - at->seconds >= PROSPECT_COOLDOWN_HOURS * SECONDS_PER_HOUR;
        });
        if (again != NO_OBJECT) {
            StewardTrip trip;
            trip.kind = StewardTrip::Kind::Prospect;
            startTrip(w, again, trip);   // takes the Shovel in hand at once (it has one), then prospects
            ++log.prospects;
        } else {
            // None carries a Shovel: one fetches one from the stores
            for (int item : toolItemsCached(ToolKind::Shovel)) {
                const ObjectId v = idle.empty() ? NO_OBJECT : idle.front();
                const ObjectId s = v != NO_OBJECT ? nearestWith(w, claims, stores, v, item) : NO_OBJECT;
                if (s == NO_OBJECT) continue;
                idle.erase(idle.begin());
                StewardTrip trip;
                trip.kind = StewardTrip::Kind::Prospect;
                trip.store = s;
                trip.item = item;
                startTrip(w, v, trip);
                ++log.prospects;
                break;
            }
        }
    }

    // 5. Tools for citizens with none, the kind fewest carry first; weapons and armour for unarmed Fortified
    int sent = 0;
    for (ObjectId u : std::vector<ObjectId>(idle)) {
        if (sent >= STEWARD_GEAR_TRIPS) break;
        if (hasTool(w, u, ToolKind::Hatchet) || hasTool(w, u, ToolKind::Pickaxe) || hasTool(w, u, ToolKind::Shovel)) continue;
        std::vector<std::pair<int, ToolKind>> order{ { unitsWithTool(w, folk.citizens, ToolKind::Hatchet), ToolKind::Hatchet },
                                                     { unitsWithTool(w, folk.citizens, ToolKind::Pickaxe), ToolKind::Pickaxe },
                                                     { unitsWithTool(w, folk.citizens, ToolKind::Shovel), ToolKind::Shovel } };
        std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        bool went = false;
        for (const auto& [count, kind] : order) {
            for (int item : toolItemsCached(kind)) {
                const ObjectId s = nearestWith(w, claims, stores, u, item);
                if (s == NO_OBJECT) continue;
                StewardTrip trip;
                trip.kind = StewardTrip::Kind::Gear;
                trip.store = s;
                trip.item = item;
                startTrip(w, u, trip);
                idle.erase(std::find(idle.begin(), idle.end(), u));
                ++sent;
                ++log.gear;
                went = true;
                break;
            }
            if (went) break;
        }
    }
    for (ObjectId u : folk.fortified) {
        if (sent >= STEWARD_GEAR_TRIPS * 2) break;
        if (!idleFor(w, u, c)) continue;
        const Equipment* eq = w.get<Equipment>(u);
        if (!eq) continue;
        std::vector<int> items;
        if (eq->items[GearSlot::MainHand] == 0) items = { recipeItem("ShortSword"), recipeItem("Dagger"), recipeItem("Knife") };
        else if (eq->items[GearSlot::Head] == 0) items = { recipeItem("Helm"), recipeItem("Hood") };
        else if (eq->items[GearSlot::Torso] == 0) items = { recipeItem("Tunic") };
        else if (eq->items[GearSlot::Feet] == 0) items = { recipeItem("Boots") };
        for (int item : items) {
            const ObjectId s = item > 0 ? nearestWith(w, claims, stores, u, item) : NO_OBJECT;
            if (s == NO_OBJECT) continue;
            StewardTrip trip;
            trip.kind = StewardTrip::Kind::Gear;
            trip.store = s;
            trip.item = item;
            startTrip(w, u, trip);
            ++sent;
            ++log.gear;
            break;
        }
    }

    // 5b. At war, at dusk: up to STEWARD_BOMBERS of its Fortified take STEWARD_BOMBS_EACH Bombs each from the stores, and so raid
    // (raid.h: an NPC unit carrying Bombs joins its faction's band)
    if (hour % 24 == 18) {
        bool war = false;
        for (const Claim& o : claims) war = war || (!o.camp && o.owner != f && factionsHostile(w, f, o.owner));
        const int bomb = recipeItem("Bombs");
        int armed = 0;
        for (ObjectId u : folk.fortified) armed += countHeld(w, u, bomb) > 0 ? 1 : 0;
        for (ObjectId u : folk.fortified) {
            if (!war || bomb <= 0 || armed >= STEWARD_BOMBERS || factionStock(w, f, bomb) < STEWARD_BOMBS_EACH) break;
            if (!idleFor(w, u, c) || countHeld(w, u, bomb) > 0) continue;
            const ObjectId s = nearestWith(w, claims, stores, u, bomb);
            if (s == NO_OBJECT) break;
            StewardTrip trip;
            trip.kind = StewardTrip::Kind::Gear;
            trip.store = s;
            trip.item = bomb;
            trip.count = STEWARD_BOMBS_EACH;
            startTrip(w, u, trip);
            ++armed;
            ++log.bombers;
        }
    }

    // 5c. The Forges supplied: Sulfur Ore while Sulfur is short (Bombs need it), else Iron Ore while ingots are
    {
        static const int sulfurOre = [] {
            for (int id = 1; id < 1000; ++id) {
                const ItemDef* d = findItem(id);
                if (d && hasTag(*d, "sulfur_ore")) return id;
            }
            return 0;
        }();
        static const int ironOre = [] {
            for (int id = 1; id < 1000; ++id) {
                const ItemDef* d = findItem(id);
                if (d && hasTag(*d, ITEM_TAG_IRON_ORE)) return id;
            }
            return 0;
        }();
        static const int sulfur = [] {
            for (int id = 1; id < 1000; ++id) {
                const ItemDef* d = findItem(id);
                if (d && hasTag(*d, "sulfur")) return id;
            }
            return 0;
        }();
        for (ObjectId forge : benches["Forge"]) {
            const Storage* fs = w.get<Storage>(forge);
            if (!fs || idle.empty()) break;
            int inside = 0;
            for (const ItemStack& s : fs->slots) inside += s.count > 0 ? s.count : 0;
            if (inside >= STEWARD_FORGE_LOW) continue;
            int item = 0;
            if (sulfurOre > 0 && factionStock(w, f, sulfur) < STEWARD_SULFUR_WANTED && factionStock(w, f, sulfurOre) > inside) item = sulfurOre;
            else if (ironOre > 0 && factionStock(w, f, materialItem(BuildMaterial::Iron)) < STEWARD_INGOTS_WANTED && factionStock(w, f, ironOre) > inside) item = ironOre;
            if (item == 0) continue;
            const ObjectId v = idle.front();
            const ObjectId s = nearestWith(w, claims, stores, v, item);
            if (s == NO_OBJECT) continue;
            idle.erase(idle.begin());
            StewardTrip trip;
            trip.kind = StewardTrip::Kind::Supply;
            trip.store = s;
            trip.item = item;
            trip.count = STEWARD_FORGE_LOAD;
            trip.target = forge;
            startTrip(w, v, trip);
            ++log.supplies;
        }
    }

    // 6. Spent nodes fed Stone
    {
        std::vector<ObjectId> nearby;
        propsNear(w, c.x, c.z, c.radius + STEWARD_FEED_REACH, nearby);
        for (ObjectId p : nearby) {
            if (!w.has<Prop>(p) || w.has<LandJobMark>(p) || w.has<Regrow>(p) || !propTakesLandJob(w, p, LandJob::FeedStone)) continue;
            const Transform* pt = w.get<Transform>(p);
            const Claim* other = claimAt(claims, pt->x, pt->z);
            if (other && other->owner != f) continue;   // in another's claim
            const int need = propInfo(w.get<Prop>(p)->kind).regrowStone;
            const ObjectId carrier = takeIdle([&](ObjectId v) { return countHeld(w, v, landStoneItem()) >= need; });
            if (carrier != NO_OBJECT) {
                if (orderLandJob(w, t, carrier, p, LandJob::FeedStone)) {
                    if (PropOrder* po = w.get<PropOrder>(carrier)) po->automatic = false;
                    ++log.feeds;
                }
                break;
            }
            const ObjectId v = idle.empty() ? NO_OBJECT : idle.front();
            const ObjectId s = v != NO_OBJECT ? nearestWith(w, claims, stores, v, landStoneItem()) : NO_OBJECT;
            if (s == NO_OBJECT || storeCount(w, s, landStoneItem()) < need) break;
            idle.erase(idle.begin());
            StewardTrip trip;
            trip.kind = StewardTrip::Kind::Feed;
            trip.store = s;
            trip.item = landStoneItem();
            trip.count = need;
            trip.target = p;
            startTrip(w, v, trip);
            ++log.feeds;
            break;   // one a faction an hour
        }
    }

    // 7. Vehicles: a packed one set down by the Altar; an idle Wheelbarrow brings a deposit home
    const int packed = recipeItem("PackedWheelbarrow");
    ObjectId freeBarrow = NO_OBJECT;
    for (ObjectId p : w.view<Prop, Owner, Transform>()) {
        if (w.get<Owner>(p)->faction != f || w.has<Blueprint>(p)) continue;
        const PropInfo& info = propInfo(w.get<Prop>(p)->kind);
        if (!info.wheelbarrow || pusherOf(w, p) != NO_OBJECT || hasCargo(w, p) || cargoRoom(w, p) <= 0) continue;
        freeBarrow = p;
        break;
    }
    if (freeBarrow == NO_OBJECT && packed > 0 && !idle.empty()) {
        const ObjectId v = idle.front();
        const ObjectId s = nearestWith(w, claims, stores, v, packed);
        float x = 0.0f, z = 0.0f;
        if (s != NO_OBJECT && homeSpot(w, t, c, seed, x, z)) {
            idle.erase(idle.begin());
            StewardTrip trip;
            trip.kind = StewardTrip::Kind::SetDown;
            trip.store = s;
            trip.item = packed;
            trip.x = x;
            trip.z = z;
            startTrip(w, v, trip);
            ++log.setDowns;
        }
    }
    if (freeBarrow != NO_OBJECT && hour % STEWARD_HAUL_HOURS == (long long)(f % STEWARD_HAUL_HOURS) && !idle.empty()) {
        // A deposit of a kind with none inside the claim, outside it within reach and in no one else's claim
        for (const char* key : { "Ore", "SulfurDeposit" }) {
            if (!hasKind(key)) continue;
            const PropKind kind = kindNamed(key);
            std::vector<ObjectId> nearby;
            propsNear(w, c.x, c.z, c.radius + STEWARD_HAUL_REACH, nearby);
            bool inside = false;
            ObjectId best = NO_OBJECT;
            float bestD = 0.0f;
            for (ObjectId p : nearby) {
                const Prop* pp = w.get<Prop>(p);
                if (!pp || pp->kind != kind || w.has<LandJobMark>(p) || !propInfo(kind).movable) continue;
                const Transform* pt = w.get<Transform>(p);
                const float d = std::hypot(pt->x - c.x, pt->z - c.z);
                if (d <= c.radius) {
                    inside = true;
                    break;
                }
                if (claimAt(claims, pt->x, pt->z)) continue;
                if (best == NO_OBJECT || d < bestD) {
                    best = p;
                    bestD = d;
                }
            }
            if (inside || best == NO_OBJECT) continue;
            float x = 0.0f, z = 0.0f;
            if (!openSpot(w, t, c, seed ^ 0x5bd1e995u, 0.3f, x, z) && !homeSpot(w, t, c, seed ^ 0x5bd1e995u, x, z)) break;
            // One with a Pickaxe pries it loose four times as fast or more
            ObjectId v = takeIdle([&](ObjectId q) { return hasTool(w, q, ToolKind::Pickaxe); });
            if (v == NO_OBJECT) {
                v = idle.front();
                idle.erase(idle.begin());
            }
            StewardTrip trip;
            trip.kind = StewardTrip::Kind::Haul;
            trip.phase = StewardTrip::Phase::ToBarrow;
            trip.target = best;
            trip.store = freeBarrow;   // the vehicle
            trip.count = 0;            // spots tried to unload at
            trip.x = x;
            trip.z = z;
            startTrip(w, v, trip);
            ++log.hauls;
            break;
        }
    }
}

// Walks u to a prop to use it from its work spot; true once there
bool reachProp(World& w, Terrain& t, ObjectId u, ObjectId prop, PropAction action, StewardTrip& trip, float dt) {
    constexpr float REACH = PROP_REACH + 0.3f;
    if (cameToWork(w, u, prop, REACH)) {
        trip.stuck = 0.0f;
        return true;
    }
    if (const WorkPlace* wp = w.get<WorkPlace>(u); (!wp || wp->prop != prop) && !walkingNow(w, u)) {
        WorkPlace place;
        const Vec2 to = workTarget(w, t, u, prop, action, place);
        walkSoloTo(w, t, u, to, storeyOf(w, prop));
        if (place.prop != NO_OBJECT) w.add(u, place);
        return false;
    }
    if (!walkingNow(w, u)) {
        trip.stuck += dt;
        if (trip.stuck > 1.0f && trip.stuck - dt <= 1.0f) {
            const Transform* pt = w.get<Transform>(prop);
            if (pt) walkSoloTo(w, t, u, Vec2{ pt->x, pt->z }, storeyOf(w, prop));
        }
    }
    return false;
}

bool reachSpot(World& w, Terrain& t, ObjectId u, float x, float z, StewardTrip& trip, float dt) {
    const Transform* ut = w.get<Transform>(u);
    if (!ut) return false;
    if (std::hypot(ut->x - x, ut->z - z) <= 1.5f) return true;
    if (!walkingNow(w, u)) {
        trip.stuck += dt;
        if (trip.stuck <= dt * 1.5f || (trip.stuck > 2.0f && trip.stuck - dt <= 2.0f)) walkSoloTo(w, t, u, Vec2{ x, z }, 0);
        if (trip.stuck > 6.0f) return std::hypot(ut->x - x, ut->z - z) <= 4.0f;   // as near as it gets
    }
    return false;
}

// Takes up to count of the item from the store into the pack; how many
int fetchFrom(World& w, ObjectId u, ObjectId store, int item, int count) {
    Storage* st = w.get<Storage>(store);
    Inventory* inv = w.get<Inventory>(u);
    if (!st || !inv) return 0;
    const int want = std::min(count, slotsRoomFor(inv->slots.data(), INVENTORY_SLOTS, item));
    const int took = want > 0 ? takeFromSlots(st->slots.data(), (int)st->slots.size(), item, want) : 0;
    if (took <= 0) return 0;
    addToInventory(*inv, item, took);
    propStorageChanged(w, store);
    queueItemMove(w, store, u, item, took);
    return took;
}

// The shovel it carries into its main hand
bool shovelToHand(World& w, ObjectId u) {
    if (shovelInHand(w, u)) return true;
    Inventory* inv = w.get<Inventory>(u);
    if (!inv) return false;
    for (int slot = 0; slot < INVENTORY_SLOTS; ++slot) {
        const ItemStack& s = inv->slots[(size_t)slot];
        if (s.count <= 0 || toolSpeedOfItem(s.item, ToolKind::Shovel) <= 0.0f) continue;
        std::string why;
        return equipFromInventory(w, u, slot, idx(GearSlot::MainHand), why);
    }
    return false;
}
}  // namespace

// DEMO play on a faction of yours with no Altar (a nomadic start, or one that lost it): it settles as a landless NPC faction does
// when a game starts, with a finished Altar at the nearest place with room near the middle of its units (an Altar takes Wood
// Logs, and with no claim nothing would gather them). Everything else DEMO play runs from that Altar's claim.
static void settleDemoFaction(World& w, Terrain& t) {
    if (!runsByItself(w, FACTION_PLAYER)) return;
    for (ObjectId p : w.view<Prop, Owner>()) {
        if (w.get<Owner>(p)->faction == FACTION_PLAYER && propInfo(w.get<Prop>(p)->kind).claimsLand) return;   // built or laid
    }
    float sx = 0.0f, sz = 0.0f;
    int n = 0;
    ObjectId first = NO_OBJECT;
    for (ObjectId u : w.view<Commandable, Entity, Transform>()) {
        if (factionOf(w, u) != FACTION_PLAYER || w.has<Upstairs>(u)) continue;
        const Transform* ut = w.get<Transform>(u);
        sx += ut->x;
        sz += ut->z;
        if (first == NO_OBJECT) first = u;
        ++n;
    }
    if (n == 0) return;
    float x = 0.0f, z = 0.0f;
    if (!findAltarSite(w, t, sx / (float)n, sz / (float)n, x, z)) return;
    const ObjectId altar = placeBuiltProp(w, t, PropKind::Altar, x, z, 0.0f, FACTION_PLAYER);
    if (altar == NO_OBJECT) return;
    queueLog(w, langf("MISC_DEMO_ALTAR", { factionName(FACTION_PLAYER) }), LogKind::Claim, LogWho(first, altar));
}

void stewardHour(World& w, Terrain& t) {
    const long long hour = (long long)(w.resource<WorldClock>().seconds / SECONDS_PER_HOUR);
    settleDemoFaction(w, t);
    const std::vector<Claim>& claims = cachedClaims(w);
    for (const Claim& c : claims) {
        if (c.camp || isMobFaction(c.owner) || !runsByItself(w, c.owner)) continue;
        stewardFaction(w, t, claims, c, hour);
    }
}

void stewardTripSystem(World& w, Terrain& t, float dt) {
    for (ObjectId u : w.view<StewardTrip>()) {
        StewardTrip& trip = *w.get<StewardTrip>(u);
        auto end = [&](bool letGo) {
            if (letGo && barrowOf(w, u) != NO_OBJECT) stopPushing(w, u);
            w.remove<StewardTrip>(u);
            w.remove<SoloMove>(u);
            w.remove<Route>(u);
            w.remove<WorkPlace>(u);
        };
        trip.age += dt;
        const float limit = trip.kind == StewardTrip::Kind::Haul ? STEWARD_HAUL_SECONDS : STEWARD_TRIP_SECONDS;
        if (!w.has<Entity>(u) || outCold(w, u) || w.has<Carried>(u) || hasPlayerOrder(w, u) || trip.age > limit) {
            ++w.resource<StewardLog>().by[factionOf(w, u)].givenUp;
            end(true);
            continue;
        }
        holdTasks(w, u);
        if (trip.kind == StewardTrip::Kind::Haul) {
            auto stop = [&](const char* why, bool letGo) {
                ++w.resource<StewardLog>().by[factionOf(w, u)].ends[why];
                end(letGo);
            };
            const ObjectId barrow = trip.store;
            if (!w.has<Prop>(barrow)) {
                stop("nobarrow", true);
                continue;
            }
            if (trip.phase == StewardTrip::Phase::ToBarrow) {
                if (!w.has<Prop>(trip.target) || (pusherOf(w, barrow) != NO_OBJECT && pusherOf(w, barrow) != u)) {
                    stop("taken", false);
                    continue;
                }
                const Transform* bt = w.get<Transform>(barrow);
                if (!reachSpot(w, t, u, bt->x, bt->z, trip, dt)) continue;
                if (!startPushing(w, u, barrow)) {
                    stop("nohold", false);
                    continue;
                }
                trip.phase = StewardTrip::Phase::Loading;
                trip.stuck = 0.0f;
                if (!orderLandJob(w, t, u, trip.target, LandJob::Load)) {
                    stop("noload", true);
                    continue;
                }
                if (PropOrder* po = w.get<PropOrder>(u)) po->automatic = false;
                continue;
            }
            if (trip.phase == StewardTrip::Phase::Loading) {
                if (hasCargo(w, barrow) || !w.has<Prop>(trip.target)) {
                    if (!hasCargo(w, barrow)) {
                        stop("nodegone", true);
                        continue;
                    }
                    endPropTasks(w, u);
                    trip.phase = StewardTrip::Phase::Home;
                    trip.stuck = 0.0f;
                    continue;
                }
                if (!w.has<PropOrder>(u) && !w.has<Working>(u)) stop("loadstopped", true);   // the job came to nothing
                continue;
            }
            // Home: unloaded by the Altar, and let go
            if (!reachSpot(w, t, u, trip.x, trip.z, trip, dt)) continue;
            if (unloadCargo(w, t, barrow)) {
                ++w.resource<StewardLog>().by[factionOf(w, u)].unloads;
                end(true);
            } else if (++trip.count <= 6) {
                // No room beside it there: on to an open spot further out in the claim
                const Claim* home = nullptr;
                for (const Claim& c : cachedClaims(w)) {
                    if (!c.camp && c.owner == factionOf(w, u)) home = &c;
                }
                float x = 0.0f, z = 0.0f;
                if (!home || !openSpot(w, t, *home, (unsigned)u * 2654435761u + (unsigned)trip.count * 977u, 0.35f + 0.08f * (float)trip.count, x, z)) {
                    stop("nounload", true);
                } else {
                    trip.x = x;
                    trip.z = z;
                    trip.stuck = 0.0f;
                }
            } else {
                stop("nounload", true);
            }
            continue;
        }
        // The errands that start at a store
        if (trip.store != NO_OBJECT && trip.phase == StewardTrip::Phase::Fetch) {
            if (!w.has<Storage>(trip.store) || storeCount(w, trip.store, trip.item) <= 0) {
                end(false);
                continue;
            }
            if (!reachProp(w, t, u, trip.store, PropAction::Store, trip, dt)) {
                if (trip.stuck > 12.0f) end(false);
                continue;
            }
            if (fetchFrom(w, u, trip.store, trip.item, trip.count) <= 0) {
                end(false);
                continue;
            }
            trip.store = NO_OBJECT;
        }
        if (trip.kind == StewardTrip::Kind::Supply) {
            // Carried to the Forge and put in
            if (!w.has<Storage>(trip.target)) {
                end(false);
                continue;
            }
            if (!reachProp(w, t, u, trip.target, PropAction::Store, trip, dt)) {
                if (trip.stuck > 12.0f) end(false);
                continue;
            }
            Inventory* inv = w.get<Inventory>(u);
            Storage* st = w.get<Storage>(trip.target);
            const int have = inv ? countInSlots(inv->slots.data(), INVENTORY_SLOTS, trip.item) : 0;
            const int left = have > 0 ? addToStore(*st, trip.item, have) : 0;
            if (have - left > 0) {
                takeFromSlots(inv->slots.data(), INVENTORY_SLOTS, trip.item, have - left);
                propStorageChanged(w, trip.target);
                queueItemMove(w, u, trip.target, trip.item, have - left);
            }
            end(false);
            continue;
        }
        w.remove<SoloMove>(u);
        w.remove<Route>(u);
        w.remove<WorkPlace>(u);
        switch (trip.kind) {
        case StewardTrip::Kind::Gear: {
            std::string why;
            optimizeGear(w, u, why);   // a weapon or armour is worn; a tool stays in the pack, where it counts
            break;
        }
        case StewardTrip::Kind::Prospect:
            if (shovelToHand(w, u)) prospect(w, t, u);
            break;
        case StewardTrip::Kind::Feed:
            if (w.has<Prop>(trip.target) && orderLandJob(w, t, u, trip.target, LandJob::FeedStone)) {
                if (PropOrder* po = w.get<PropOrder>(u)) po->automatic = false;
            }
            break;
        case StewardTrip::Kind::SetDown:
            orderPlant(w, t, u, trip.x, trip.z, trip.item);
            break;
        default: break;
        }
        // The next step's order (a prospect's dig, a feed, a set-down) now holds the unit; the errand is over
        w.remove<StewardTrip>(u);
    }
}
