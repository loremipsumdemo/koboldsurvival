#pragma once
// Felling: trees (props.txt flag fellable) are chopped down to stumps (flag stump) to make room, and stumps grow back.
// - A tree or stump marked with an X (FellMark) is cleared by its faction's citizens through Clear Junk: a tree is worked as
//   Debris is, by Woodcutting, and drops a few of its logs and leaves a Stump with the same mark; a Stump is Debris, worked
//   clear, and then the ground is free.
// - The NPC builders (npc_builders.cpp) mark what stands in the way of a Perimeter piece or a building (inWay), and lay the
//   piece once its ground is clear.
// - Every game hour each NPC faction marks every tree and stump inside its Altar's claim, to make room for its base, but
//   keeps one of them (one not in the way of anything) to harvest: unmarked, a kept stump is left to grow back.
// - A stump left standing grows back into a full tree 24 game hours after it was felled (looked at once a game hour).
// A tree nobody marked is a tree: harvested for logs for ever, as before.
#include "ecs.h"
#include "props.h"

#include <vector>

constexpr double FELL_HOURS = 1.0;      // hours of one worker's chopping to fell a tree (as Debris takes to clear)
constexpr int FELL_LOGS = 3;            // logs a felled tree drops beside its stump
constexpr float FELL_XP = 20.0f;        // Woodcutting for the one who fells it
constexpr double STUMP_REGROW_HOURS = 24.0;   // game hours from felling until a stump left standing is a tree again
constexpr float KEPT_TREE_AT = 0.55f;   // the tree a faction keeps is the one nearest this share of its claim's radius out

// The faction that means to clear this prop away (not saved: the builders and the hourly look mark again)
struct FellMark {
    int faction = 0;
    bool inWay = false;   // marked because a piece the faction is laying needs its ground (not just to make room)
};
// When a stump was felled (not saved: a loaded stump counts from the first hourly look)
struct StumpSince {
    double at = 0.0;
};
// The game hour felling last looked at
struct FellingClock {
    long long hour = -1;
};

PropKind stumpKind();
// Puts a prop of another kind where this one stands (its turn, floor, mark and owner kept), and takes this one away
ObjectId replaceProp(World& w, ObjectId e, PropKind kind);
PropKind treeKind();
// Whether a prop is one to be marked rather than broken when it is in the way: a fellable tree, or Debris (a Stump)
bool markedNotBroken(PropKind kind);
// Marks a prop for a faction to clear; true if it is now marked for that faction
bool markToFell(World& w, ObjectId prop, int faction, bool inWay);
// Chopping a marked tree, done by these workers: logs dropped, a Stump left in its place with the same mark
void fellTree(World& w, ObjectId tree, const std::vector<ObjectId>& workers);
// Once a game hour: stumps left standing for STUMP_REGROW_HOURS grow back, and each NPC faction marks the trees and stumps
// in its claim, but one
void fellingSystem(World& w);
