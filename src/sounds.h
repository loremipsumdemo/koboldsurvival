#pragma once
#include <cstdint>
#include <string>
#include <vector>

class World;
using ObjectId = std::uint32_t;

enum class Sfx : int {
    UiClick,
    Hit,
    Miss,
    ItemMove,
    UiHover,
    UiBack,
    UiError,
    UiTab,
    UiToggle,
    UiSlider,
    UiMenuOpen,
    UiSaved,
    UiLoaded,
    UiPause,
    UiResume,
    UiSelect,
    UiOrder,
    Equip,
    Unequip,
    Drop,
    Pickup,
    Eat,
    Drink,
    Poison,
    WorkMining,
    WorkWoodcutting,
    WorkHerbalism,
    WorkCooking,
    WorkPump,
    WorkTraining,
    WorkLockpick,
    ForgeBurning,
    DoneOre,
    DoneTree,
    DoneMushroom,
    DoneCooking,
    DoneWater,
    DoneTraining,
    DoneForge,
    Unlocked,
    LockpickFailed,
    TradeDone,
    TradeFailed,
    Store,
    Take,
    TurnHostile,
    LockedIn,
    Occupy,
    GearChanged,
    Downed,
    LevelUp,
    TalkOpen,
    CarryUp,
    PutDown,
    Dies,
    Recovers,
    DanceStep,
    MotivationChime,
    TaskFailed,
    // A Bomb going off, by what it hit most (recorded: a base and a material layer mixed); each B straight after its A, and which of
    // the two plays is picked as it plays (explosionVariant)
    ExplosionWoodA, ExplosionWoodB, ExplosionStoneA, ExplosionStoneB, ExplosionMetalA, ExplosionMetalB, ExplosionCrystalA, ExplosionCrystalB,
    HitWood,
    HitStone,
    HitMetal,
    HitCrystal,
    Fuse,   // a lit Bomb's fuse burning, each second until it goes off
    Count
};

inline bool isCraftGatherSfx(Sfx s) {
    switch (s) {
    case Sfx::WorkMining: case Sfx::WorkWoodcutting: case Sfx::WorkHerbalism: case Sfx::WorkCooking:
    case Sfx::WorkPump: case Sfx::ForgeBurning:
    case Sfx::DoneOre: case Sfx::DoneTree: case Sfx::DoneMushroom: case Sfx::DoneCooking:
    case Sfx::DoneWater: case Sfx::DoneForge:
        return true;
    default:
        return false;
    }
}

struct SfxInfo {
    std::string file;
    bool ui = false;
};

// From data/sfx.txt
const SfxInfo& sfxInfo(Sfx s);

struct QueuedSound {
    Sfx sfx = Sfx::UiClick;
    bool placed = false;
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
void queueSound(World& w, Sfx s);
void queueSoundAt(World& w, Sfx s, float x, float y, float z);
void queueSoundFrom(World& w, Sfx s, ObjectId e);

constexpr float SOUND_FULL_DISTANCE = 15.0f;
constexpr float SOUND_SILENT_DISTANCE = 70.0f;
// A Bomb going off carries much further: at full volume within 60 tiles of the camera, fading out by 320, so it is heard from as far
// as the camera zooms out (200 tiles from what it looks at, where it plays at about a fifth) and from a base or two away
constexpr float EXPLOSION_FULL_DISTANCE = 60.0f;
constexpr float EXPLOSION_SILENT_DISTANCE = 320.0f;
constexpr float SOUND_PAN_EDGE = 0.6f;
inline bool isExplosionSfx(Sfx s) { return s >= Sfx::ExplosionWoodA && s <= Sfx::ExplosionCrystalB; }
// How loud a sound is this far from the camera: full near it, fading to nothing further out (an explosion over a far greater distance)
inline float soundGain(float distance, bool explosion = false) {
    const float full = explosion ? EXPLOSION_FULL_DISTANCE : SOUND_FULL_DISTANCE;
    const float silent = explosion ? EXPLOSION_SILENT_DISTANCE : SOUND_SILENT_DISTANCE;
    if (distance <= full) return 1.0f;
    if (distance >= silent) return 0.0f;
    const float f = (silent - distance) / (silent - full);
    return f * f;
}
inline float soundPan(float clipX) {
    const float x = clipX < -1.0f ? -1.0f : clipX > 1.0f ? 1.0f : clipX;
    return x * SOUND_PAN_EDGE;
}
