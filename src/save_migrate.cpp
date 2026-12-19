#include "savegame.h"
#include <cmath>
#include <sstream>

// Each step turns the lines of one version's file into the next version's. A step describes files that already exist, so
// once written it never changes, and its tables must not be replaced by the game's own: those will move on.
namespace {
using Lines = std::vector<std::string>;

// The word at this place in the line (0 is the line's key), as where it starts and how long it is
bool wordAt(const std::string& line, size_t place, size_t& start, size_t& length) {
    start = 0;
    for (size_t i = 0; i < place; ++i) {
        start = line.find(' ', start);
        if (start == std::string::npos) return false;
        ++start;
    }
    const size_t end = line.find(' ', start);
    length = (end == std::string::npos ? line.size() : end) - start;
    return true;
}

// Replaces a word that is a number with that place in names. False if it is not one.
template <size_t N>
bool nameWord(std::string& line, size_t place, const char* const (&names)[N], bool minusOneIsNone = false) {
    size_t start = 0, length = 0;
    if (!wordAt(line, place, start, length)) return false;
    const std::string word = line.substr(start, length);
    int number = -2;
    std::istringstream in(word);
    if (!(in >> number)) return false;
    if (minusOneIsNone && number == -1) {
        line.replace(start, length, "-");
        return true;
    }
    if (number < 0 || number >= (int)N) return false;
    line.replace(start, length, names[number]);
    return true;
}

template <size_t N>
bool namePlaces(std::string& line, const char* const (&names)[N]) {
    std::istringstream in(line);
    std::string key, unit, value, out;
    in >> key >> unit;
    out = key + " " + unit;
    for (size_t i = 0; i < N; ++i) {
        if (!(in >> value)) return false;
        out += std::string(" ") + names[i] + " " + value;
    }
    line = out;
    return true;
}

// Version 6 named props, mobs, behaviors and stats by number, so a new one made every older file unreadable.
const char* const V6_PROPS[] = {
    "Wagon", "Campfire", "Bedroll", "Bed", "Barrel", "Ore", "Tree", "Boulder", "Mushroom", "Bones", "Wall", "Stall",
    "LockedChest", "PrisonerCage", "Chair", "Bench", "Stool", "Table", "EndTable", "RoundTable", "MetalTable",
    "StandingTorch", "SupportBeam", "TrainingDummy", "RawFoodStorage", "FoodStorage", "WeaponRack", "ArmorStand",
    "WaterTank", "WaterPump", "Forge", "Altar", "Debris", "Shop", "Farm", "Turbine", "Stove",
};
const char* const V6_MOBS[] = {
    "-", "Bear", "Cow", "Chicken", "Boar", "Wolf", "Deer", "Rabbit", "Fish", "Crab", "Lizard",
    "Snake", "Pig", "Sheep", "Duck", "Turtle", "Bat", "Frog", "Gorlicorn", "Griffin", "Manticore",
};
const char* const V6_BEHAVIORS[] = {
    "Eat", "Heal", "Share", "AutoHarvest", "AutoHaul", "Patrol", "Roam", "Rest", "LeaveBed", "Rescue", "PatrolSpawn",
};
const char* const V6_STATS[] = {
    "Strength", "Dexterity", "Vitality", "Agility", "Intelligence", "Wisdom", "Charisma", "Melee", "Projectiles", "Arcane",
    "Block", "Mining", "Herbalism", "Woodcutting", "Skinning", "Farming", "Cooking", "Smelting", "Forging", "Carpentry",
    "Stoneworking", "Lockpicking", "Thievery", "Medical",
};
constexpr const char* V6_SIZES = "sizes 37 20 24 11 8 32 12";

bool upgrade6to7(Lines& lines) {
    Lines out;
    out.reserve(lines.size());
    for (std::string& line : lines) {
        std::string key;
        std::istringstream(line) >> key;
        bool ok = true;
        if (key == "sizes") {
            if (line != V6_SIZES) return false;   // from a version 6 game with other lists
            continue;
        }
        if (key == "prop") ok = nameWord(line, 1, V6_PROPS);
        else if (key == "unit") ok = nameWord(line, 6, V6_MOBS);
        else if (key == "stats" || key == "xpparts") ok = namePlaces(line, V6_STATS);
        else if (key == "task") ok = nameWord(line, 3, V6_BEHAVIORS) && nameWord(line, 4, V6_PROPS, true);
        else if (key == "step") ok = nameWord(line, 2, V6_BEHAVIORS);
        if (!ok) return false;
        out.push_back(std::move(line));
    }
    lines = std::move(out);
    return true;
}

// Version 8 added the squad, citizen, squadname and squadat lines. A version 7 file has none of them, so it needs no
// change: its units are put in squads once it loads.
bool upgrade7to8(Lines&) { return true; }
// Version 9 added the ghost lines, for the Graveyard. A version 8 file has none: nobody has died yet, as far as it knows.
bool upgrade8to9(Lines&) { return true; }
// Version 10 added the foundation, blueprint and upstairs lines. A version 9 file has no buildings to tell of.
bool upgrade9to10(Lines&) { return true; }
// Version 11 added the material line. A version 10 piece without one is wood, as it was.
bool upgrade10to11(Lines&) { return true; }
// Version 12 added the bgroup, btask and citgroup lines, for behavior groups. A version 11 file has none: its citizens
// follow Group 1, which starts as the Citizen Default Behavior.
bool upgrade11to12(Lines&) { return true; }
// Version 13 added the storefilter line (a general store's Allowed Items) and the storeslisted line. A version 12 store
// without one allows the default, and its stores get their haul tasks in the Citizen Default Behavior on loading.
bool upgrade12to13(Lines&) { return true; }
// Version 14 added the groundedit line, for ground a foundation levelled. A version 13 file's ground is the map's own.
bool upgrade13to14(Lines&) { return true; }
// Version 15 adds "retreat" (a beaten unit of another faction's) and "outdoor" (a bedroll or campfire in the open):
// an older save has neither
bool upgrade14to15(Lines&) { return true; }
// Version 16 adds "floormove" (a walk to another floor) and the Stone material (material 3). An older save has neither.
// Its floors were stacked a slab short; that is put right on loading (settleBuildingsAfterLoad), not here.
bool upgrade15to16(Lines&) { return true; }
// Version 17 adds "factionrules" (a faction's rules for outsiders, where they were changed in play), "color" (a boss's
// coloring), "taming" (hours in a Taming Cage) "visual" (a prop drawn apart from where it stands), "research" (a recipe a faction has
// researched) and "craftorder" (an Advanced Crafting prop's recipe and stock). An older save keeps the rules of data/factions.txt, its bosses are
// given a coloring on loading, and its caged animals start taming afresh. Its Nomads (faction 6) are the Factionless, by the same number.
bool upgrade16to17(Lines&) { return true; }
// Version 18 drops the foundation line's entrances (a gate list nothing used) and the Tame Animals task (taming takes time
// alone). A step 17 file's foundation lines lose their last word, and its Tame Animals tasks and steps are removed.
bool upgrade17to18(Lines& lines) {
    Lines out;
    out.reserve(lines.size());
    for (std::string& line : lines) {
        std::string key;
        std::istringstream(line) >> key;
        size_t start = 0, length = 0;
        if (key == "foundation") {
            if (!wordAt(line, 6, start, length)) return false;
            line.erase(start - 1);
        } else if (key == "task" || key == "step" || key == "btask") {
            if (!wordAt(line, key == "btask" ? 2 : (key == "step" ? 2 : 3), start, length)) return false;
            if (line.compare(start, length, "TameAnimals") == 0) continue;
        }
        out.push_back(std::move(line));
    }
    lines = std::move(out);
    return true;
}

// Version 19 adds "claimsteps" (how far an Altar's claim has grown) and "plansite" (a building an NPC faction is building from a
// plan). An older save has neither: its claims are as they were, and no faction is building from a plan.
bool upgrade18to19(Lines&) { return true; }

// Version 20 adds "story" (a Story Mode mission being played) and "storytag" (the units and props it names), and calls the
// "patron" line "diplomat" (both are read). An older save is not a story mission.
bool upgrade19to20(Lines&) { return true; }

// Version 21 writes a "plansite" plan name's spaces as '|' (a name with a space did not read back before, so an older save has
// none) and adds "plandone" (an NPC building finished, kept for its repairs). An older save's finished buildings kept no site.
bool upgrade20to21(Lines&) { return true; }

// Version 22 makes a wall four doors strong, not ten: the health a version 21 file keeps for a finished piece with a wall's health
// (walls, foundation tiles, stairs and slopes, Perimeter Walls and Watchtowers: anything built on WALL_HEALTH) is 0.4 of what it
// was, hurt or not. Such a piece's greatest health was a wall's 600 times its material's toughness (1, 2, 2.5 or 3), and ten
// times that for a Perimeter Wall or four for a Watchtower; a blueprint of one has the prop's own (30 times its size), which
// stays. Its "health" lines name the prop by its place among the "prop" lines.
const char* const V21_WALL_STRONG[] = { "Foundation", "WoodWall", "Stairs", "PerimeterWall", "Slope", "Watchtower" };
constexpr double V21_WALL_SCALE = 4.0 / 10.0;
bool v21WallHealth(double most) {
    for (double tough : { 1.0, 2.0, 2.5, 3.0 }) {
        for (double times : { 1.0, 4.0, 10.0 }) {
            if (std::abs(most - 600.0 * tough * times) < 0.01) return true;
        }
    }
    return false;
}
bool upgrade21to22(Lines& lines) {
    std::vector<bool> wallStrong;   // by prop, in file order
    for (std::string& line : lines) {
        std::istringstream in(line);
        std::string key;
        in >> key;
        if (key == "prop") {
            std::string prop;
            in >> prop;
            bool strong = false;
            for (const char* k : V21_WALL_STRONG) strong = strong || prop == k;
            wallStrong.push_back(strong);
        } else if (key == "health") {
            long long i = -1;
            double value = 0.0, most = 0.0;
            if (!(in >> i >> value >> most)) return false;
            if (i < 0 || i >= (long long)wallStrong.size() || !wallStrong[(size_t)i] || !v21WallHealth(most)) continue;
            std::ostringstream out;
            out << "health " << i << ' ' << value * V21_WALL_SCALE << ' ' << most * V21_WALL_SCALE;
            line = out.str();
        }
    }
    return true;
}

// Version 23 adds the land work (land_work.h): "nodetaken" (what an Ore or Dragon Crystal has given), "regrow" (a fed spent one or a
// planted Sapling: game seconds until it grows back), "cargo" (a Boulder or the like loaded in a vehicle) and "roadtile" (a tile dug
// into a road). An older save has none of them: its Ore has given nothing yet.
bool upgrade22to23(Lines&) { return true; }

// Version 24 adds "dungeon" (Dungeon Mode, in the Dungeon Lobby's saves: dungeon.h). An older save has none: it is not the Lobby.
bool upgrade23to24(Lines&) { return true; }
// Version 25 adds "housed" (a unit kept in the Dungeon Lobby's House, not in the world). An older save has none.
bool upgrade24to25(Lines&) { return true; }

struct Step {
    int from;
    bool (*upgrade)(Lines&);
};
constexpr Step STEPS[] = {
    { 6, upgrade6to7 },
    { 7, upgrade7to8 },
    { 8, upgrade8to9 },
    { 9, upgrade9to10 },
    { 10, upgrade10to11 },
    { 11, upgrade11to12 },
    { 12, upgrade12to13 },
    { 13, upgrade13to14 },
    { 14, upgrade14to15 },
    { 15, upgrade15to16 },
    { 16, upgrade16to17 },
    { 17, upgrade17to18 },
    { 18, upgrade18to19 },
    { 19, upgrade19to20 },
    { 20, upgrade20to21 },
    { 21, upgrade21to22 },
    { 22, upgrade22to23 },
    { 23, upgrade23to24 },
    { 24, upgrade24to25 },
};
}

bool upgradeSaveLines(std::vector<std::string>& lines) {
    if (lines.empty()) return false;
    std::istringstream first(lines[0]);
    std::string key;
    int version = 0;
    if (!(first >> key >> version) || key != "version" || version < SAVE_OLDEST_VERSION || version > SAVE_VERSION) return false;
    for (const Step& step : STEPS) {
        if (step.from < version) continue;
        if (!step.upgrade(lines)) return false;
    }
    lines[0] = "version " + std::to_string(SAVE_VERSION);
    return true;
}
