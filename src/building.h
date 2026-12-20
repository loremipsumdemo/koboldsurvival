#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "behavior.h"
#include "build.h"
#include "claims.h"
#include "ecs.h"
#include "geometry.h"
#include "sounds.h"
#include "terrain.h"

// Buildings. A foundation is laid tile by tile: dragging a rectangle (at least 3 by 3 to start a building) lays one
// foundation tile per tile, and a rectangle of any size touching a foundation of yours extends it. Every piece (the
// foundation tiles, then walls, doors, ladders and upper floors on them) starts as a blueprint that needs its material
// brought to it and then building, both done by Auto-Construct. Walls, doors, ladders, upper floors and other props go
// on any floor: the ground floor (the foundation) or an upper floor, which is level 1, 2 and so on. A ladder on a floor
// climbs to the floor above. A piece isn't finished while a unit stands where it goes or on a tile beside it (so nobody is
// walled into a corner): the unit is asked to move, and the piece is tried again later.
inline constexpr int FOUNDATION_MIN = 3;
inline constexpr int FOUNDATION_MAX = 64;
inline constexpr int STOREY_MAX = 7;                 // the top floor: 8 floors in all, the ground floor 0 to 7
inline constexpr float BLUEPRINT_REACH = 8.0f;       // logs are handed over and building is done from this far, on the builder's floor or one above or below
inline constexpr float BUILD_STAND_OFF = 1.5f;       // a builder walks to this much short of that reach, not up to the piece
inline constexpr float FLOOR_HEIGHT = 2.4f;          // walls' height: the upper floor sits on them
inline constexpr float FLOOR_THICK = 0.14f;          // an upper floor's slab
inline constexpr float FLOOR_TOP = FLOOR_HEIGHT + FLOOR_THICK;   // where a unit on the first upper floor stands
inline constexpr float CLIMB_SECONDS = 1.5f;
// A drop off the edge of an upper floor (a unit with no other way down, or one whose floor falls in): a step off the edge in
// FALL_STEP_SECONDS with a little hop, then a fall at FALL_GRAVITY tiles per second per second, and FALL_DAMAGE_PER_STOREY of its
// greatest health lost for each storey it falls (at least 1). A walk plans a drop only when nothing else gets it down from where it
// is (planRoute), never one that would knock it out, and at most DROP_SPOTS_PER_PART edges of a floor's part are offered.
inline constexpr float FALL_STEP_SECONDS = 0.3f;
inline constexpr float FALL_GRAVITY = 20.0f;
inline constexpr float FALL_DAMAGE_PER_STOREY = 0.15f;
inline constexpr int DROP_SPOTS_PER_PART = 6;
inline constexpr float DROP_COST = 40.0f;   // what a drop counts for in planning a route, as tiles walked, on top of the walk
inline constexpr float WALL_CLIMB_SECONDS = 30.0f;   // up the outside of a Perimeter Wall, by a unit of its faction that cannot get to a Gate
inline constexpr float WALL_CLIMB_SEARCH = 24.0f;    // how far from a unit a wall is looked for to send it up
inline constexpr float WALL_CLIMB_REACH = 1.6f;      // how near the wall's edge a unit must be to start up it
inline constexpr double BUILD_SPEED = 4.0;           // every piece builds this many times faster than props.txt's build_seconds
inline constexpr float BLOCKED_RETRY_SECONDS = 4.0f; // a piece with a unit in the way waits this long before it is tried again
inline constexpr float BUILD_GIVE_UP_SECONDS = 12.0f;
inline constexpr double DOOR_HEALTH = 60.0;
inline constexpr double WALL_HEALTH = 4.0 * DOOR_HEALTH;    // a wall (and the foundation under it) takes four times the breaking a door does
inline constexpr float SIGHT_BLOCK_PERIMETER = 2.54f;       // a Perimeter Wall or Watchtower base blocks sight up to a floor's height
inline constexpr double PERIMETER_STRENGTH = 10.0;   // a Perimeter Wall or Gate takes ten times what a wall or door does
inline constexpr int FLOOR_SPAN = 4;   // how far an upper floor reaches out from what holds it up (collapseCheck)
inline constexpr float AT_DOOR_FORGET_SECONDS = 0.5f;
// A foundation is laid only on ground it can be levelled from: its corners, the rest of its building's and (once one of
// its tiles is finished) the building's level may differ by at most this much
inline constexpr float FOUNDATION_LEVEL_SPREAD = 1.5f;

// How far above the ground a floor's top is: 0 for the ground floor. Each storey is a wall's height plus the slab on
// top of it, so a wall ends just under the slab above it and never pokes through.
inline float storeyBaseHeight(int level) { return level <= 0 ? 0.0f : level * FLOOR_TOP; }
// The underside of the upper floor at this level: it rests on the tops of the walls below
inline float floorSlabHeight(int level) { return level <= 0 ? 0.0f : storeyBaseHeight(level) - FLOOR_THICK; }
// The floor something this far above the ground stands on
inline int storeyAtHeight(float aboveGround) {
    if (aboveGround < FLOOR_HEIGHT * 0.5f) return 0;
    return std::max(1, (int)std::lround(aboveGround / FLOOR_TOP));
}

// A foundation: the tiles it covers. Each is a single tile now; older saves had whole rectangles, split when opened.
struct Foundation {
    int x0 = 0, z0 = 0, w = 0, h = 0;
    bool contains(int x, int z) const { return x >= x0 && z >= z0 && x < x0 + w && z < z0 + h; }
    bool onEdge(int x, int z) const { return contains(x, z) && (x == x0 || z == z0 || x == x0 + w - 1 || z == z0 + h - 1); }
};
inline long long tileKey(int x, int z) { return (long long)z * 1000003LL + (long long)x; }
inline long long levelKey(int x, int z, int level) { return tileKey(x, z) * 16 + level; }
// The tile a coordinate is in
inline int tileOf(float v) { return (int)std::floor(v); }
// Which of the four quarter turns a yaw is nearest (0 to 3)
inline int dirOfYaw(float yaw) { return (((int)std::lround(yaw / 1.5707963f)) % 4 + 4) % 4; }

// A piece not finished yet: the material brought to it so far, and how far it is built
struct Blueprint {
    int supplied = 0;
    double progress = 0.0;
    float retryIn = 0.0f;
    // Laid from a Building Blueprint (build_plan.h) by you or an NPC faction: an Auto Placed Blueprint. A piece placed by hand, or
    // one that is built, is not. A building with any Auto Placed Blueprint left is not finished; cancelling one just takes it off.
    bool autoPlaced = false;
    // An Auto Placed piece laid ahead of the floor or foundation it stands on: drawn faint, never built or supplied, until its
    // stage (below) is reached, when the pieces before it are built.
    bool ghost = false;
    int stage = 0;   // the plan's stage it is of (planStageOf)
};
// A free blueprint (a prop whose props.txt materials is 0): nothing is brought to it and nobody builds it. It finishes itself
// FREE_BUILD_HOURS of game time after it is placed (a unit standing on it is asked to move first), and is let go if it is still
// not finished FREE_BUILD_EXPIRE_HOURS after. Saved.
inline constexpr double FREE_BUILD_HOURS = 1.0;
inline constexpr double FREE_BUILD_EXPIRE_HOURS = 24.0;
struct FreeBuild {
    double hours = 0.0;
};
// On every piece of an NPC building that is being pulled down (npc_builders.h): drawn tinted red. Saved.
struct Condemned {};

// A unit climbing a ladder, up or down, or walking up or down stairs. Not saved.
struct Climbing {
    ObjectId ladder = NO_OBJECT;   // a ladder or stairs
    float left = 0.0f;
    bool down = false;
    float whole = CLIMB_SECONDS;   // seconds the whole climb takes
    // Stairs: the walk, point to point (from where it set off, over the steps, to where it gets off), and where on it
    // (by distance) it hops from one height to the next, as heights above the ground at the bottom step
    struct Hop {
        float at, from, to;
    };
    std::vector<Vec2> path;
    std::vector<Hop> hops;
    float startHeight = 0.0f;
    // A Slope: no hops, the height going from startHeight to endHeight along the whole walk
    bool smooth = false;
    float endHeight = 0.0f;
    // The outside of a Perimeter Wall (WALL_CLIMB_SECONDS): `ladder` is the wall, and the unit ends on its walkway
    bool wall = false;
    // A drop (startDrop): `ladder` is NO_OBJECT; `path` is the spot it steps off from and the one it lands on, startHeight and
    // endHeight heights in the world, and it lands on storey `landing` (0 the ground), losing `hurt` health
    bool drop = false;
    int landing = 0;
    int hurt = 0;
};

// A unit's building task under way: fetching logs from a store, bringing them to a blueprint, or building it. Not saved.
struct BuildJob {
    enum class Phase { Fetch, Deliver, Build };
    Phase phase = Phase::Deliver;
    ObjectId target = NO_OBJECT;
    ObjectId source = NO_OBJECT;
    int item = 0;   // the building material being brought
    float stuck = 0.0f;
};

// An order of yours to construct one blueprint (Construct on its right-click menu): the unit fetches and brings what it wants and builds it,
// job after job (BuildJob), until it stands. Any other order of yours ends it, as does the blueprint going or the unit waiting too long on
// materials. Not saved.
struct ConstructOrder {
    ObjectId blueprint = NO_OBJECT;
    float idle = 0.0f;   // how long it has had no job to start on the blueprint, in seconds
};
constexpr float CONSTRUCT_WAIT_SECONDS = 20.0f;

// A unit held back by a locked door it may not pass. Not saved.
struct AtDoor {
    ObjectId door = NO_OBJECT;
    float since = 0.0f;
};

// A walk that goes up or down ladders: walks on one floor each, each but the last ending at a ladder it climbs. Not saved.
struct RouteLeg {
    int storey = 0;
    Vec2 to{ 0.0f, 0.0f };
    ObjectId ladder = NO_OBJECT;
    Vec2 off{ 0.0f, 0.0f };   // a leg that climbs: where it gets off (stairs down: the tile beside the bottom step)
    bool drop = false;        // a leg that ends in a drop off the floor's edge at `to`, landing at `off` on storey `landing`
    int landing = 0;
};
struct Route {
    std::vector<RouteLeg> legs;
    size_t leg = 0;
    bool planned = false;
    Vec2 goal{ 0.0f, 0.0f };
};

// What a foundation, wall, door or floor is made of: Wood Logs, Stone, Iron Ingots (shown as Metal) or Dragon Crystals.
// The tougher, the harder to break. The numbers are saved, so Stone, added last, comes after Crystal; MATERIAL_TIERS
// gives the order they are offered in, weakest first.
enum class BuildMaterial : int { Wood = 0, Iron, Crystal, Stone, Count };
inline constexpr BuildMaterial MATERIAL_TIERS[(int)BuildMaterial::Count] = { BuildMaterial::Wood, BuildMaterial::Stone,
                                                                              BuildMaterial::Iron, BuildMaterial::Crystal };
struct Material {
    BuildMaterial kind = BuildMaterial::Wood;
};
// Whether this kind is made of a material picked when it is placed (a foundation, wall, door, floor, ladder or stairs)
bool takesMaterial(PropKind kind);
BuildMaterial materialOf(World& w, ObjectId prop);
// The sound of a building piece taking a blow, by what it is made of (wood, stone, iron, Dragon Crystal); Hit for any other prop
Sfx pieceHitSound(World& w, ObjectId prop);
// The item a material is, and how many times tougher than wood it is
int materialItem(BuildMaterial m);
double materialToughness(BuildMaterial m);
const char* materialNameKey(BuildMaterial m);

// Set when walls appear or go, so the terrain's closed tiles are worked out again
// What the walkable ground and the foundation decks need: dirty for all of it (a game just opened), or else just the
// tiles a building piece was finished or lost on, which refreshBuildingTiles updates and replans the walks that cross
struct BuildingsChanged {
    bool dirty = true;
    std::vector<std::pair<int, int>> tiles;
};
void buildingTilesChanged(World& w, int x0, int z0, int x1, int z1);
void refreshBuildingTiles(World& w, Terrain& t);

// The ground reshaped in play, kept with the game: corner heights by Terrain::cornerKey. The Terrain holds the same, to
// sample; this is what a save keeps.
struct GroundEdits {
    std::unordered_map<long long, float> corners;
};
// Sets a corner's height in the world and on the terrain
void editGroundCorner(World& w, Terrain& t, int x, int z, float h);
// The ground under a building is levelled when its first foundation tile is finished: every unfinished foundation tile
// of the building, to the level of its finished tiles (or, with none finished yet, to the average of its ground). What
// stands on the reshaped ground moves with it.
void levelFoundationGround(World& w, Terrain& t, ObjectId foundation);

// Every building piece by where it is, made in one pass over the props: for the checks that look at many tiles
struct BuildingMap {
    std::unordered_map<long long, ObjectId> foundation;   // tileKey: a foundation tile
    std::unordered_map<long long, ObjectId> piece;        // levelKey: a wall, door or ladder on that floor
    std::unordered_map<long long, ObjectId> floor;        // levelKey: an upper floor (level 1 and up)
    std::unordered_map<long long, ObjectId> stairTop;     // levelKey: the top step of stairs, a tile of the floor above them
    std::unordered_map<long long, ObjectId> perimTop;     // levelKey (level 1): the walkway on top of a Perimeter Wall or Gate (not its spike rows)
};
// The tiles under Perimeter pieces whose ground cannot be walked (water, say): a piece may stand across such a gap as long as one of its
// tiles is on ground, but the walkway on top of it is closed over those tiles too
struct PerimGaps {
    std::unordered_set<long long> tiles;   // tileKey
};
// Notes which of a Perimeter piece's tiles are on unwalkable ground (done when it is placed or loaded)
void notePerimeterGround(World& w, const Terrain& t, ObjectId piece);
BuildingMap buildingMap(World& w);
// The same map kept until the props, foundations or floors change (their component revisions say so), and the foundation tiles
// joined to a tile kept with it, so a check made many times in a frame (the placement preview) works the world out once. Only
// to be read at once: what it gives is replaced when the buildings change, so don't hold it across a change to them.
const BuildingMap& cachedBuildingMap(World& w);
const std::vector<long long>& cachedBuildingTiles(World& w, int x, int z);
// Changes when anything cachedBuildingMap is made from does
struct BuildingStamp {
    std::uint64_t props = 0, foundations = 0, storeys = 0;
    bool operator==(const BuildingStamp& o) const { return props == o.props && foundations == o.foundations && storeys == o.storeys; }
    bool operator!=(const BuildingStamp& o) const { return !(*this == o); }
};
BuildingStamp buildingStamp(World& w);
// Laying many pieces at once (placePlanInstant): mark the kept map before laying one, then addToBuildingMap with what was laid. If that
// piece is the only change since the mark, it is put into the kept map; otherwise the map is made again when next asked for, as always.
struct BuildingMapMark {
    BuildingStamp stamp;
    size_t props = 0;
};
BuildingMapMark markBuildingMap(World& w);
void addToBuildingMap(World& w, ObjectId e, const BuildingMapMark& mark);
// Whether a unit on this floor (1 the first upper floor, and so on) can stand on this tile: a finished floor with no finished wall or
// stairs' step on it. The stuck system uses it to find units standing where they cannot.
bool floorTileOpen(World& w, const BuildingMap& m, int x, int z, int level);
// A finished floor of owner's (any owner for -1) on this tile and level: the foundation for level 0, else an upper floor
// or the top step of stairs from the floor below
bool floorSurfaceOn(World& w, const BuildingMap& m, int x, int z, int level, int owner = -1);
// Stairs standing on this floor whose step this tile is: the step (0 the bottom, 2 the top), or -1
int stairsStepAt(World& w, const BuildingMap& m, int x, int z, int level, ObjectId& stairs);

// For the Developer's Show Navmesh: what path planning walks on above the ground, near a tile. Each upper floor tile a unit can stand on
// (the walkways on Perimeter Walls and Gates are floor 1) with the part of its floor it is in (tiles of one part can be walked between),
// and each way between floors (a Ladder, Stairs or a Slope) from where it is got onto to where it comes out.
struct NavFloorTile {
    int x = 0, z = 0, level = 0, part = 0;
};
struct NavClimb {
    Vec2 foot{}, top{};
    int level = 0;          // the floor its foot is on
    bool topOpen = false;   // false: it comes out nowhere a unit can stand, so planning does not use it
    bool stairs = false;    // stairs or a Slope; else a ladder
};
void navFloorsNear(World& w, int x, int z, int reach, std::vector<NavFloorTile>& tiles, std::vector<NavClimb>& climbs);

enum class PieceCheck {
    Ok,
    TooSmall,
    TooBig,
    Unwalkable,
    Blocked,
    OutsideClaim,
    NeedsFoundation,
    FoundationUnfinished,
    Taken,
    NeedsFloor,
    TooSteep,
    NearPerimeter,   // a foundation may not touch a Perimeter Wall or Gate
};
const char* pieceRefusalKey(PieceCheck c);

// The sides of a Perimeter piece (a rectangle of tiles) that have no other Perimeter piece beside them: bits 1 north, 2 east, 4 south,
// 8 west (the same order as a facing: 0 north, 1 east, 2 south, 3 west). has says whether a tile is one of a Perimeter piece's.
int perimeterOpenSides(const std::function<bool(int, int)>& has, int x0, int z0, int x1, int z1);
// The open sides that carry spikes: all of them but the one behind the piece (opposite its facing), which is its walkway's inner edge
inline int perimeterSpikeSides(int open, int facing) { return open & ~(1 << ((facing + 2) % 4)); }

// Whether the tiles of this rectangle are on or directly beside (a side, not a corner) a Perimeter Wall or Gate, blueprints too:
// no foundation goes there
bool touchesPerimeterPiece(World& w, int x0, int z0, int x1, int z1);
// Whether a rectangle of tiles (a Perimeter piece's) is on or directly beside a foundation tile, blueprints too
bool touchesFoundation(World& w, int x0, int z0, int x1, int z1);

int woodLogItem();
// A prop that is not a building piece, placed from the Build tab: finished at once when props.txt gives it no materials,
// else a blueprint of the placer's faction that is built like any piece
ObjectId placeCostedProp(World& w, const Terrain& t, PropKind kind, float x, float z, float yaw, int owner, int storey = 0);
// A free blueprint of this prop for the owner (above), whatever its kind. Only the developer's placing skips it.
ObjectId placeFreeBlueprint(World& w, const Terrain& t, PropKind kind, float x, float z, float yaw, int owner, int storey = 0);
// Free blueprints grow, finish and expire as game hours pass
void freeBuildSystem(World& w, Terrain& t, double gameHours);
bool isBuildingPiece(PropKind kind);
// Building material this piece needs in all (one unit for most), and seconds of building at Carpentry 1
int materialsNeeded(World& w, ObjectId prop);
double buildSecondsNeeded(World& w, ObjectId prop);
bool isFinished(World& w, ObjectId prop);
// Tiles a piece covers
void pieceTiles(World& w, ObjectId prop, int& x0, int& z0, int& x1, int& z1);

// The foundation tile here, or NO_OBJECT
ObjectId foundationAt(World& w, int x, int z);
// A wall, door or ladder on this tile and floor, or NO_OBJECT
ObjectId groundPieceAt(World& w, int x, int z, int level = 0);
// A finished upper floor on this tile at this level (1 and up), or NO_OBJECT
ObjectId upperFloorAt(World& w, int x, int z, int level = 1);
// Whether this tile has a finished floor of the faction's on this level: its foundation (level 0) or an upper floor
bool floorSurfaceAt(World& w, int x, int z, int level, int owner);
// The foundation tiles joined to this one, side by side: one building
std::vector<long long> buildingTiles(const BuildingMap& map, int x, int z);

// Every building (its foundation tiles joined side by side) in the world, and how far it has come. A building is complete
// when all its foundation is built, it is at least 3 by 3, every edge tile of its ground floor has a built wall or door
// (a 3 by 3 has 7 walls and a door), and it has a built door.
struct BuildingCluster {
    int owner = -1;
    BuildMaterial material = BuildMaterial::Wood;   // what its first foundation tile is made of
    std::vector<long long> tiles;                   // by tileKey
    int x0 = 0, z0 = 0, x1 = 0, z1 = 0;             // the box round it
    bool foundationBuilt = false;                   // no foundation tile is still a blueprint
    bool complete = false;
    float centerX() const { return (float)(x0 + x1 + 1) * 0.5f; }
    float centerZ() const { return (float)(z0 + z1 + 1) * 0.5f; }
};
std::vector<BuildingCluster> buildingClusters(World& w, const BuildingMap& m);

PieceCheck checkFoundation(World& w, const Terrain& t, int x0, int z0, int x1, int z1, int owner = FACTION_PLAYER);
// Lays a foundation tile on every tile of the rectangle that has none: the first laid, or NO_OBJECT
ObjectId placeFoundation(World& w, const Terrain& t, int x0, int z0, int x1, int z1, int owner = FACTION_PLAYER,
                         BuildMaterial material = BuildMaterial::Wood);

// A piece on this floor (level) of a tile.
// Stairs go on 3 tiles in a row, x and z the middle one, rising toward dir (0 north, 1 east, 2 south, 3 west). Their
// bottom step is stepped onto from any open floor tile beside it, and their top step is a tile of the floor above. Their
// steps can't be walked across on the floor they stand on.
PieceCheck checkPiece(World& w, PropKind kind, int x, int z, int owner = FACTION_PLAYER, int level = 0, int dir = 0);
// The floor tile a ladder placed at (x, z) on this level would open up: the owner's floor (or roof) tile right over it with
// nothing standing on it, which goes when the ladder is placed (no debris), so a finished building can be built higher. NO_OBJECT if none.
ObjectId ladderHatch(World& w, const BuildingMap& m, int x, int z, int level, int owner);
ObjectId placePiece(World& w, const Terrain& t, PropKind kind, int x, int z, int owner = FACTION_PLAYER,
                    BuildMaterial material = BuildMaterial::Wood, int level = 0, int dir = 0);
// A ghost: an Auto Placed Blueprint of this plan stage laid with none of placePiece's rules, ahead of the foundation or floor it
// stands on (a piece that costs nothing, or a level the game has no floor for, gives NO_OBJECT). Nothing builds or supplies it
// until it is made a real blueprint (Blueprint::ghost off).
ObjectId placeGhostPiece(World& w, const Terrain& t, PropKind kind, int x, int z, int owner, BuildMaterial material, int level, int dir,
                         int stage);
// Stairs: the step a direction takes, and the direction stairs rise toward
inline constexpr int STAIRS_DX[4] = { 0, 1, 0, -1 };
inline constexpr int STAIRS_DZ[4] = { -1, 0, 1, 0 };
inline constexpr float STAIRS_SECONDS = 1.2f;
int stairsDir(World& w, ObjectId stairs);
// Upper floors not held up fall in: a tile is held up by a finished wall, door, ladder or stairs under it, or by such a tile of its own
// floor at most FLOOR_SPAN tiles away across floor tiles (no floating platforms)
void collapseCheck(World& w);
// A building (its foundation tiles, by tileKey) being pulled down (npc_builders.h): asks the units on its ground floor to walk out,
// and says whether any are still there
bool evacuateBuilding(World& w, Terrain& t, const std::vector<long long>& tiles);
// Takes the whole building down at once: every piece of it goes, blueprints and ghosts too; props, items and units above the ground
// floor are put down on it
void pullDownBuilding(World& w, Terrain& t, const std::vector<long long>& tiles);
// Every blueprint of the same owner joined to this one: those of the same building (its foundation tiles side by side), those on the
// floors above and below, and those beside one another, so an overhang or a prop hung off a tile that is joined to the building comes
// with it. The blueprint itself is among them.
std::vector<ObjectId> connectedBlueprints(World& w, ObjectId start);

// Material is brought to a blueprint: how much it took
int supplyBlueprint(World& w, ObjectId blueprint, int logs);
// Builds every blueprint at once, material and time and all (the Building Blueprints editor): foundations and the pieces on them
// in as many passes as it takes
void finishAllBlueprints(World& w, Terrain& t);
// Finishes a blueprint whose building is done. False, with the units in the way asked to move, if any stand there.
bool finishBlueprint(World& w, Terrain& t, ObjectId prop);
// The terrain's closed tiles, from the finished walls
void rebuildBlocking(World& w, Terrain& t);

// The one place that says which ground tiles a piece closes (and so what the stuck system must break to get through it): a finished
// wall closes its tile, stairs their steps, a Perimeter Wall or Watchtower every tile it covers, a Gate only while shut. A piece of
// any new kind that closes ground is added here, and everything that reads the closed tiles (rebuildBlocking, refreshBuildingTiles,
// stuck.cpp) follows. False if the piece closes none (a foundation, an upper floor, an open gate, a prop that stands about). With
// `blueprints`, a piece not yet built is asked as if it were finished: where a blueprint will close the ground.
struct BlockFootprint {
    std::vector<std::pair<int, int>> tiles;
    float sight = 0.0f;   // the height it blocks sight to, 0 for none
};
bool blockFootprint(World& w, ObjectId piece, BlockFootprint& out, bool blueprints = false);

// A wall's shape and turn, from the walls and doors around it on its floor: 0 none around (a post), 1 end, 2 straight,
// 3 corner, 4 tee, 5 cross. Each shape is modelled for its arms east, south, west and north, and turned by yaw.
struct WallShape {
    int shape = 0;
    float yaw = 0.0f;
};
WallShape wallShapeOf(World& w, ObjectId wall);
WallShape wallShapeFor(int mask);

// A Perimeter Gate stands open unless it is shut (its Lock is locked): a shut one is a wall to everyone, of any faction
bool gateShut(World& w, ObjectId gate);
// Opens or shuts a finished Gate: the ground under it is closed or freed at once, and walks through it planned again
void setGateShut(World& w, ObjectId gate, bool shut);
// Whether a finished piece of yours can be rebuilt in a better material (not a foundation or floor, which hold up what is on them)
bool canUpgradePiece(World& w, ObjectId piece);
// The materials above the piece's, weakest first
std::vector<BuildMaterial> upgradesFor(World& w, ObjectId piece);
// The piece becomes a blueprint of the better material, to be supplied and built again
void upgradePiece(World& w, ObjectId piece, BuildMaterial to);
// The same for any owner's finished piece, with no check of the material's order (an NPC base's keeper rebuilding in stone): until it is
// built again it is a blueprint, and stops nothing
void rebuildPieceIn(World& w, ObjectId piece, BuildMaterial to);
// Your Fortified units' gates shut at night once everyone of yours is asleep, and open again when anyone wakes
void gateSystem(World& w, double clockSeconds, float dt);
// Whether u may walk through this door: it is unlocked, or u is of its faction or an ally of it
bool doorLets(World& w, ObjectId door, ObjectId u);
// World resource: factions that never pick a lock (they break a locked door or go round). Not saved (the Debug Room's raid tests,
// which measure what bombs cost: every unit can pick a level-1 door)
struct NoLockpicking {
    std::set<int> factions;
};
// Strangers held back by a door or wall they are hostile to pick a door's lock if they can, and smash it if not
void doorSystem(World& w, float dt);

// Whether a bed may be used by this unit: a bed on a faction's foundation is that faction's alone, unless set Public
bool bedOpenTo(World& w, ObjectId bed, ObjectId u);
// The faction whose building a bed stands in, or -1 for none
int bedHouseOwner(World& w, ObjectId bed);

// Ladders and the upper floors
bool canClimbUp(World& w, ObjectId ladder);
// Where a unit stands to climb up a ladder or stairs (their foot: for stairs, an open tile beside the bottom step, the
// one in front first), and where it steps off at the top (for stairs, their top step)
Vec2 climbFoot(World& w, ObjectId ladder);
bool climbTop(World& w, ObjectId ladder, Vec2& out);
// Whether u may start up (or down) this ladder or stairs from where it stands: inside their building, on their floor
// (or the one above to go down), within a tile of their foot (or head). Not from outside, through a wall.
bool atClimbSpot(World& w, ObjectId u, ObjectId ladder);
// off: stairs down, the tile beside the bottom step to get off onto (else the one nearest the unit)
bool startClimb(World& w, const Terrain& t, ObjectId u, ObjectId ladder, const Vec2* off = nullptr);
// Drops (FALL_STEP_SECONDS and on, above):
//   dropLanding  where something over tile (x, z), above storey `level`, comes down: the first floor under it that a unit can stand on
//                (a floor, a stairs' top, a Perimeter walkway), or else the ground (0). False if a wall, a door, stairs or a Perimeter
//                Wall stands in the way first, or the ground there is closed.
//   fallDamage   the health a unit loses falling this many storeys
//   startDrop    u, upstairs within a tile of the middle of floor tile `edge`, steps off it into the open tile beside it whose middle is
//                `to`, and falls to storey `landing` there. False if u is further, the edge tile is no longer a floor it can stand on, the
//                open tile is not beside it, has floor on u's storey or no longer comes down on `landing`, or u is out cold or already
//                climbing. A unit whose floor is gone from under it falls the same way, by itself, straight down (climbSystem).
bool dropLanding(World& w, const Terrain& t, int x, int z, int level, int& landing);
int fallDamage(World& w, ObjectId u, int storeys);
bool startDrop(World& w, const Terrain& t, ObjectId u, Vec2 edge, Vec2 to, int landing);
// Up the outside of a Perimeter Wall, for a unit of the wall's own faction that can reach the wall but has no way to any Gate of that
// faction (a walk there would be planned over the ground or by a Slope to the walkways, and finds none). It takes WALL_CLIMB_SECONDS and
// ends on the wall's walkway, from where Climb Down brings the unit to the inside (a unit of an NPC faction goes on down by itself).
bool canScalePerimeter(World& w, const Terrain& t, ObjectId u, ObjectId wall);
// Whether a unit could walk over the ground from one spot to another, the walls and shut Gates in the way as they are (a way over the walls
// by a Slope is not counted): the navigation regions say so on a map that has them, a search of the open ground (stuckReachable) on a
// bigger one
bool walkOverGround(World& w, const Terrain& t, Vec2 from, Vec2 to);
// Where a unit stands to climb a wall: the open tile against its outer face that the unit can walk to. False if there is none.
bool wallFoot(World& w, const Terrain& t, ObjectId u, ObjectId wall, Vec2& out);
// Starts the climb from beside the wall (WALL_CLIMB_REACH). False if the unit may not climb it from where it stands.
bool startWallClimb(World& w, const Terrain& t, ObjectId u, ObjectId wall);
// The nearest wall within WALL_CLIMB_SEARCH that the unit may climb, or NO_OBJECT
ObjectId scalableWall(World& w, const Terrain& t, ObjectId u);
bool isUpstairs(World& w, ObjectId u);
// The unit heads for a spot: on its own floor, or by way of ladders on another
void moveUpstairs(World& w, Terrain& t, ObjectId u, Vec2 target);
// An order to walk to a spot on this floor, by way of ladders if need be
void moveToFloor(World& w, Terrain& t, ObjectId u, Vec2 target, int storey);
// The nearest finished floor tile's middle on this level to target, within range tiles of it (0 for anywhere)
Vec2 nearestFloorSpot(World& w, ObjectId foundation, Vec2 target, int level = 1);
void climbSystem(World& w, Terrain& t, float dt);

// Walking anywhere, across floors: a walk on the unit's own floor, or else a Route by way of ladders. storey -1: the
// unit's own floor if the target tile has one there, else the ground.
void planSoloMove(World& w, Terrain& t, ObjectId e, Vec2 target);
void walkSoloTo(World& w, Terrain& t, ObjectId e, Vec2 target, int storey = -1);
// Units following a Route, and units chasing a foe on another floor
void routeSystem(World& w, Terrain& t, float dt);

// The building tasks: Auto-Haul Blueprint Supplies and Auto-Construct. `only` (a blueprint) keeps the step to that one, as an order of yours does.
bool startBuildStep(World& w, Terrain& t, ObjectId u, Behaviors& b, BehaviorRule& r, ObjectId only = NO_OBJECT);
// Sends these units to construct a blueprint of yours, by hand: each brings what it needs and builds it. How many could start.
int issueConstructOrder(World& w, Terrain& t, const std::vector<ObjectId>& units, ObjectId blueprint);
void constructOrderSystem(World& w, Terrain& t, float dt);
void buildJobSystem(World& w, Terrain& t, float dt);
// The whole building step: jobs, climbing, routes, doors, and the terrain's closed tiles
void buildingSystem(World& w, Terrain& t, float dt);
// Pieces on a foundation tile that is going: they go too, and units above come down
void foundationLost(World& w, ObjectId foundation);
// After a game is opened: older foundations split into tiles, and the floors of things above the ground worked out
void settleBuildingsAfterLoad(World& w, Terrain& t);
