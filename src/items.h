#pragma once
#include <cctype>
#include <string>
#include <vector>

struct ItemDef {
    int id = 0;
    std::string typeId;
    int maxStackSize = 1;
    std::string name;
    std::string baseName;
    std::string material;
    int tier = 0;
    std::string equipSlot;
    std::string description;
    float weight = 0.0f;
    int buyValue = 0;
    int sellValue = 0;
    int requiredLevel = 1;
    int attackValue = 0;
    int defenseValue = 0;
    std::string onUse;
    std::vector<std::string> tags;
    int cooksInto = 0;
    int smeltsInto = 0;   // what a Forge smelts it into (0: nothing)
    std::string setsDown;   // the prop key it becomes when a unit sets it down (a Sapling, a packed Wheelbarrow), or empty
    std::string picture;   // its file in data/item; picture in itemdb.txt, else its material and name (leather_cap.png)
};

bool spoilsOnGround(int item);
inline bool hasTag(const ItemDef& d, const std::string& tag) {
    for (const std::string& t : d.tags) {
        if (t == tag) return true;
    }
    return false;
}

bool parseItemDb(const std::string& text, std::vector<ItemDef>& out, std::string& err);

// Replaces the items. On a mistake the items are left as they were
bool loadItemDbText(const std::string& text, std::string& err);

const std::vector<ItemDef>& itemDatabase();

const ItemDef* findItem(int id);
// An item'"'"'s picture file in data/item, for the renderer
const std::string& itemPictureFile(int id);
// A name as a file name: lowercase, words joined by underscores ("Great Helm" is great_helm, "GearHead" gear_head)
inline std::string fileSlug(const std::string& text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = (unsigned char)text[i];
        if (std::isalnum(c)) {
            if (std::isupper(c) && i > 0 && std::islower((unsigned char)text[i - 1]) && !out.empty() && out.back() != '_') out += '_';
            out += (char)std::tolower(c);
        } else if (!out.empty() && out.back() != '_') {
            out += '_';
        }
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    return out;
}

// A stolen item is the same item marked with the faction it was taken from, in the high bits of its number, so it
// stays marked wherever it goes. findItem and the item's name and picture see through the mark.
inline constexpr int ITEM_STOLEN_SHIFT = 20;
inline constexpr int ITEM_BASE_MASK = (1 << ITEM_STOLEN_SHIFT) - 1;
inline int baseItemId(int id) { return id > 0 ? (id & ITEM_BASE_MASK) : id; }
inline int stolenFromOf(int id) { return id > 0 ? (id >> ITEM_STOLEN_SHIFT) - 1 : -1; }
inline bool isStolen(int id) { return stolenFromOf(id) >= 0; }
inline int markStolen(int id, int faction) { return id > 0 ? (baseItemId(id) | ((faction + 1) << ITEM_STOLEN_SHIFT)) : id; }

// The items the game asks for by name. Each is the tag of exactly one item in data/itemdb.txt.
inline constexpr const char* ITEM_TAG_COMMON_BONES = "common_bones";
inline constexpr const char* ITEM_TAG_GOLD_COIN = "gold_coin";
inline constexpr const char* ITEM_TAG_IRON_ORE = "iron_ore";
inline constexpr const char* ITEM_TAG_WOOD_LOG = "wood_log";
inline constexpr const char* ITEM_TAG_STONE = "stone";
inline constexpr const char* ITEM_TAG_IRON_INGOT = "iron_ingot";
inline constexpr const char* ITEM_TAG_DRAGON_CRYSTAL = "dragon_crystal";
// The first item with this tag, or 0
int itemTagged(const char* tag);

std::string itemDisplayName(const ItemDef& d);
std::string itemNameOf(int item);
std::string itemDisplayDescription(const ItemDef& d);

