#pragma once
#include <vector>
#include "ecs.h"
#include "props.h"
#include "terrain.h"

// A Trap (props.txt flag trap): a jaw trap on the ground, built like any prop and owned by its builder's faction.
//  - Open, it snaps shut on the first unit or beast hostile to its owner that steps within TRAP_REACH of its middle, on its floor:
//    TRAP_DAMAGE to it, and it is held where it stands for TRAP_HOLD_SECONDS (TrapHeld: it cannot walk, it can still swing).
//  - Shut, it catches nobody, and stays shut after letting go until it is reset: a unit of its owner's walks to it and opens it
//    again (ResetTrap). An NPC faction sends its nearest free unit within TRAP_RESET_REACH once no foe is within TRAP_SAFE_REACH.
//  - Not saved: a Trap from a save is open, and whoever it held is free.
inline constexpr float TRAP_REACH = 0.55f;
inline constexpr float TRAP_HOLD_SECONDS = 20.0f;
inline constexpr int TRAP_DAMAGE = 15;
inline constexpr float TRAP_RESET_REACH = 30.0f;
inline constexpr float TRAP_SAFE_REACH = 6.0f;
inline constexpr float TRAP_RESET_GIVE_UP_SECONDS = 30.0f;
inline constexpr float TRAP_LOOK_SECONDS = 1.0f;

struct TrapState {
    bool shut = false;
};
// Held by a Trap (or, with no trap, held where it is for a while by the game: the Debug Room's raid tests pen defenders so)
struct TrapHeld {
    ObjectId trap = NO_OBJECT;
    float left = 0.0f;
};
// An order: walk to the Trap and open it again
struct ResetTrap {
    ObjectId trap = NO_OBJECT;
    float waited = 0.0f;
    bool sent = false;
};
struct TrapLook {
    float left = 0.0f;
    unsigned long long props = ~0ULL, blueprints = ~0ULL;   // the revisions the list was made at
    std::vector<ObjectId> traps;
};

PropKind trapKind();
bool trapShut(World& w, ObjectId trap);
void resetTrap(World& w, ObjectId trap, ObjectId by);
void orderResetTrap(World& w, ObjectId unit, ObjectId trap);
void trapSystem(World& w, Terrain& t, float dt);
