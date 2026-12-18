#include "research.h"
#include <algorithm>
#include <map>
#include <sstream>
#include "claims.h"
#include "inventory.h"
#include "items.h"
#include "language.h"
#include "recipes.h"
#include "systems_internal.h"

using namespace systems_detail;

namespace {
std::vector<ResearchNode>& nodes() {
    static std::vector<ResearchNode> n;
    return n;
}
std::vector<std::string>& branches() {
    static std::vector<std::string> b;
    return b;
}
std::string upper(std::string s) {
    for (char& c : s) c = (char)std::toupper((unsigned char)c);
    return s;
}
}

bool loadResearch(const std::string& text, std::string& err) {
    std::vector<ResearchNode> out;
    std::vector<std::string> outBranches;
    std::map<std::string, int> byKey;
    std::istringstream in(text);
    std::string line;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos || line[start] == '#') continue;
        std::istringstream ls(line);
        std::string word, needs, recipesText;
        ResearchNode n;
        ls >> word >> n.key >> n.branch >> n.icon >> n.widgets >> needs >> recipesText;
        const std::string at = "line " + std::to_string(lineNo) + ": ";
        if (ls.fail() || word != "node") {
            err = at + "not 'node <key> <branch> <icon item> <widgets> <needs,...|-> <recipe,...>'";
            return false;
        }
        if (byKey.count(n.key)) {
            err = at + "node " + n.key + " is listed twice";
            return false;
        }
        if (!findItem(n.icon) || n.widgets < 1) {
            err = at + "its icon is no item, or its cost is below 1";
            return false;
        }
        std::istringstream np(needs);
        std::string part;
        while (needs != "-" && std::getline(np, part, ',')) {
            const auto it = byKey.find(part);
            if (it == byKey.end()) {
                err = at + "needs " + part + ", which is not a node above it";
                return false;
            }
            n.needs.push_back(it->second);
            n.depth = std::max(n.depth, out[(size_t)it->second].depth + 1);
        }
        std::istringstream rp(recipesText);
        while (std::getline(rp, part, ',')) {
            const int r = recipeNamed(part);
            if (r < 0) {
                err = at + part + " is not a recipe in data/recipes.txt";
                return false;
            }
            n.recipes.push_back(r);
        }
        if (n.recipes.empty()) {
            err = at + "unlocks no recipe";
            return false;
        }
        if (std::find(outBranches.begin(), outBranches.end(), n.branch) == outBranches.end()) outBranches.push_back(n.branch);
        byKey[n.key] = (int)out.size();
        out.push_back(n);
    }
    nodes() = out;
    branches() = outBranches;
    return true;
}

const std::vector<ResearchNode>& researchNodes() { return nodes(); }
const std::vector<std::string>& researchBranches() { return branches(); }

std::string researchNodeName(int node) { return lang("RESEARCH_" + upper(nodes()[(size_t)node].key) + "_NAME"); }
std::string researchNodeDesc(int node) { return lang("RESEARCH_" + upper(nodes()[(size_t)node].key) + "_DESC"); }

bool nodeDone(World& w, int faction, int node) {
    for (int r : nodes()[(size_t)node].recipes) {
        if (!recipeUnlocked(w, faction, r)) return false;
    }
    return true;
}

bool nodeOpen(World& w, int faction, int node) {
    for (int n : nodes()[(size_t)node].needs) {
        if (!nodeDone(w, faction, n)) return false;
    }
    return true;
}

namespace {
// Every slot a faction's Widgets may be in: its stores in its claim first, then its units' packs
std::vector<ItemStack*> widgetSlots(World& w, int faction) {
    std::vector<ItemStack*> out;
    const std::vector<Claim> claims = claimsOf(w);
    for (ObjectId s : w.view<Prop, Transform, Storage>()) {
        if (w.has<Blueprint>(s) || !propOfFaction(w, claims, s, faction)) continue;
        for (ItemStack& st : w.get<Storage>(s)->slots) {
            if (st.count > 0 && isGizmo(st.item)) out.push_back(&st);
        }
    }
    for (ObjectId u : w.view<Entity, Inventory>()) {
        if (w.has<Mob>(u) || factionOf(w, u) != faction) continue;
        for (ItemStack& st : w.get<Inventory>(u)->slots) {
            if (st.count > 0 && isGizmo(st.item)) out.push_back(&st);
        }
    }
    return out;
}
}

int widgetsHeld(World& w, int faction) {
    int n = 0;
    for (const ItemStack* s : widgetSlots(w, faction)) n += s->count;
    return n;
}

bool researchNode(World& w, int faction, int node) {
    if (node < 0 || node >= (int)nodes().size() || nodeDone(w, faction, node) || !nodeOpen(w, faction, node)) return false;
    const ResearchNode& n = nodes()[(size_t)node];
    std::vector<ItemStack*> slots = widgetSlots(w, faction);
    int held = 0;
    for (const ItemStack* s : slots) held += s->count;
    if (held < n.widgets) return false;
    int left = n.widgets;
    for (ItemStack* s : slots) {
        const int take = std::min(left, s->count);
        s->count -= take;
        left -= take;
        if (s->count <= 0) *s = ItemStack{};
        if (left <= 0) break;
    }
    for (int r : n.recipes) setResearched(w, faction, recipes()[(size_t)r].key);
    queueLog(w, langf("MISC_NODE_RESEARCHED", { factionName(faction), researchNodeName(node) }), LogKind::Other, faction != FACTION_PLAYER, Tint::Green);
    queueSound(w, Sfx::Unlocked);
    return true;
}

std::vector<std::string> researchProblems() {
    std::vector<std::string> out;
    std::vector<int> in(recipes().size(), 0);
    for (const ResearchNode& n : nodes()) {
        for (int r : n.recipes) ++in[(size_t)r];
    }
    for (size_t r = 0; r < recipes().size(); ++r) {
        const Recipe& rec = recipes()[r];
        if (rec.gizmos > 0 && in[r] != 1) out.push_back("recipe " + rec.key + " is locked (gizmos above 0) but is in " + std::to_string(in[r]) + " research nodes, not 1");
        if (rec.gizmos <= 0 && in[r] > 0) out.push_back("recipe " + rec.key + " is in a research node but known from the start (gizmos 0)");
    }
    return out;
}
