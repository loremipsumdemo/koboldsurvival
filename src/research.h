#pragma once
#include <string>
#include <vector>
#include "ecs.h"
// The Research tree (data/research.txt), opened from an Altar of yours (or a Research Table).
//  - Each node unlocks some Crafting Recipes (recipes.h: the ones with a gizmos column above 0 are locked until their
//    node is done), costs Widgets (the item keyed Gizmo), and needs other nodes done first. Nodes sit in branches
//    (Weapons, Armor, Ammunition, Tools), drawn as columns, each node a row below the deepest node it needs.
//  - Widgets are spent from the faction's stores in its claim first, then from its units' packs.
//  - A node is done when every recipe it unlocks is researched, so saves need nothing of their own: they keep the
//    researched recipes, as before.
//  - Widgets come from Prospecting (prospect.h).
struct ResearchNode {
    std::string key;                 // RESEARCH_<KEY>_NAME and _DESC in the language files
    std::string branch;              // RESEARCH_BRANCH_<BRANCH>
    int icon = 0;                    // the item whose picture is its icon
    int widgets = 1;                 // its cost
    std::vector<int> needs;          // into researchNodes()
    std::vector<int> recipes;        // into recipes()
    int depth = 0;                   // its row: one below the deepest node it needs
};
// Reads data/research.txt. Run after the recipes are loaded.
bool loadResearch(const std::string& text, std::string& err);
const std::vector<ResearchNode>& researchNodes();
// The branches in the order they first appear
const std::vector<std::string>& researchBranches();
std::string researchNodeName(int node);
std::string researchNodeDesc(int node);
bool nodeDone(World& w, int faction, int node);
// Done, or every node it needs done
bool nodeOpen(World& w, int faction, int node);
// Widgets a faction can spend: in its stores in its claim, and in its units' packs
int widgetsHeld(World& w, int faction);
// Spends the node's Widgets and researches its recipes. False if it is done, not open, or too dear.
bool researchNode(World& w, int faction, int node);
// Problems with the tree (a locked recipe in no node, or in two), for the data check
std::vector<std::string> researchProblems();
