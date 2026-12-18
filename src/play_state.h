#pragma once
#include <string>
#include <vector>
#include "components.h"
#include "ecs.h"
#include "props.h"

namespace play {
constexpr float MOVE_MARK_SECONDS = 3.0f;
constexpr float TALK_COOLDOWN = 1.0f;

enum class MenuAction { Talk, Shop, Trade, Follow, Defend, Attack, AttackUnprovoked, Inventory, Use, Occupy, Place,
                        Unlock, Lock, PickUp, PutDown, Disband, Destroy, Evacuate,
                        ManageUnits, Rename, AppeaseGhosts, BehaviorGroups, Schedule, FactionInfo, SeeUnits, SeeGroups, SeeSchedule, SeePerimeter, SeeDiplomat, StoreFilter, CancelBuild, Construct, Climb, ClimbDown,
                        BedPublic, BedPrivate, StockStall, ManStall, DealWith, GetOut, CraftOrder, Research, Recruit, CancelAllBuild, SetPerimeter, OpenGate, CloseGate,
                        UpgradeStone, UpgradeIron, UpgradeCrystal, DepositAll, Fell, DigUp, LoadCargo, FeedStone, Unload, DigRoad, Prospect };
struct ContextMenu {
    bool open = false;
    float x = 0.0f, y = 0.0f;
    ObjectId target = NO_OBJECT;
    std::vector<MenuAction> actions;
};

struct QuantityPrompt {
    bool open = false;
    bool npcSide = false;
    ObjectId owner = NO_OBJECT;
    int slot = -1;
    int item = 0;
    std::string name;
    int chosen = 1;
    int available = 0;
    bool toStorage = false;
};

// UI state that lasts as long as one game and names entities of its world. ObjectId ids restart with each world, so all
// of it is replaced whenever a level starts (resetPlayState).
struct PlaySession {
    ObjectId dialogueUnit = NO_OBJECT;
    ObjectId dialoguePlayer = NO_OBJECT;
    std::vector<SpokenLine> dialogueConvo;
    bool tradeOpen = false;
    bool freeTrade = false;
    float talkCooldown = 0.0f;
    bool paused = false;
    bool autoPaused = false;
    int speed = 1;   // how many times real time the game runs (the Information panel's Speed tab: 1, 2, 4 or 8)
    BuildPick buildPick;
    ObjectId bombUnit = NO_OBJECT;   // planting bombs (bombs.h): the unit of yours that carries them, while their spots are picked...
    int setDownItem = 0;   // with saplingUnit: the packed vehicle (or other sets_down item) being set down, 0 for a Sapling
    ObjectId saplingUnit = NO_OBJECT;   // planting a Sapling (land_work.h): the unit of yours that carries it, while its spot is picked
    int bombItem = 0;                // ...and which kind: the Bomb, Mega Bomb or Omega Bomb
    // A foundation being dragged out from this tile, and the tile last painted with a piece
    bool foundationDrag = false;
    bool floorDrag = false;   // upper floors being dragged out, from dragTileX, dragTileZ
    int dragTileX = 0, dragTileZ = 0;
    bool paintPiece = false;
    bool wallDrag = false;   // a row of Perimeter Walls being dragged out from wallX, wallZ (the spot of the first)
    float wallX = 0.0f, wallZ = 0.0f;
    long long lastPaintTile = -1;
    // What a foundation, wall or door is made of (an int of BuildMaterial), and the kind waiting for that choice
    int buildMaterial = 0;
    // The floor looked at: 0 the ground floor, 1 the first upper floor, up to STOREY_MAX. Auto: the floor of the unit the
    // camera follows; Manual: Q and E step it down and up, and Z goes back to Auto.
    int floorLevel = 0;
    bool floorManual = false;
    // The floor what is being placed goes on: the highest finished floor seen under the pointer (upper floors: the one
    // looked at)
    int buildLevel = 0;
    int buildDir = 0;   // stairs being placed: the way they rise (0 north, 1 east, 2 south, 3 west), turned with R; a Perimeter piece: its quarter turns
    bool askMaterial = false;
    PropKind askKind = PropKind::Wagon;
    bool areaDrag = false;   // an area of Deconstruct or Cancel Construction being dragged out from dragTileX, dragTileZ
    // Cancel All Construction asks first, with every blueprint it would cancel
    bool askCancel = false;
    std::vector<ObjectId> cancelList;
    std::vector<TradeGhost> tradeNpc;
    std::vector<TradeGhost> tradePlayer;
    int tradeNpcDrag = -1;
    ObjectId storageProp = NO_OBJECT;
    ObjectId storageUnit = NO_OBJECT;
    int storageDrag = -1;
    // What a drag from the open store picked up, confirmed against the store when it is let go
    ObjectId storageDragProp = NO_OBJECT;
    int storageDragAt = -1;   // its slot in the store, or -1 for one of the output cells
    ItemStack storageDragExpect;
    int storageScroll = 0;   // rows scrolled down in a big store's window
    ContextMenu contextMenu;
    ObjectId disbandTarget = NO_OBJECT;
    unsigned long long disbandHeldAt = 0;
    ObjectId lootUnit = NO_OBJECT;
    ObjectId lootBy = NO_OBJECT;
    ObjectId inspectUnit = NO_OBJECT;
    QuantityPrompt quantity;
};
extern PlaySession session;

void resetPlayState();
void closeStorage();
void closeLoot();
void clearTradeTable();
}
