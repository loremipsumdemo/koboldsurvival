#pragma once
#include <algorithm>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>
#include "camera.h"
#include "ecs.h"
#include "game_state.h"
#include "geometry.h"
#include "rng.h"
#include "savegame.h"
#include "terrain.h"

struct LevelData;

class Renderer;

struct MapChoice {
    std::string source;
    std::string stem;
    std::string name;
    std::string path;
};

// A map made by World Generation, from a file in the MAP folder
constexpr const char* MAP_SOURCE_FILE = "file";
// A Story Mode mission's map, baked into the game's data (data/story/<stem>.txt, story.h)
constexpr const char* MAP_SOURCE_STORY = "story";
// Dungeon Mode's ground (dungeon.h), made by code: the stem "lobby" is the Dungeon Lobby, the only one saved
constexpr const char* MAP_SOURCE_DUNGEON = "dungeon";

std::vector<MapChoice> listMaps();
// A map's nickname: a name of the player's own, shown before the map's own ("nickname (map)") to tell maps apart. It is only a label: the
// map and its file keep their names, and a map made again keeps its nickname. Kept in the MAP folder, in nicknames.txt, a line a map (its
// file name, a tab, the nickname). MapChoice::name is how the map is shown, nickname and all; the stem is its name.
inline constexpr size_t MAP_NICKNAME_CHARS = 24;
std::string mapNickname(const std::string& stem);
// An empty nickname takes it off. False if it could not be written down.
bool setMapNickname(const std::string& stem, const std::string& nickname);
// How a map is shown in a list: "nickname (stem)", or the stem alone for a map with no nickname
std::string mapDisplayName(const std::string& stem);
using LoadProgress = std::function<void(float, const std::string&)>;

// Reads a map into the terrain. On failure the terrain and the running game are left as they were.
// edits: for a map made by World Generation, its Map Editor edits (MAP/<name>.edits) are laid over its ground. Given, it is always edited (an empty set
// if the map has none yet) and is set to the edits the ground is made with, for the Map Editor to change.
struct MapEdits;
bool loadLevelGround(const MapChoice& c, Terrain& terrain, Renderer& renderer, std::string& err, const LoadProgress& progress = {},
                     std::shared_ptr<MapEdits>* edits = nullptr);
struct Scenario;
void buildLevel(World& world, Terrain& terrain, Rng& rng, unsigned seed, const Scenario& scenario, const LoadProgress& progress = {}, bool withFactions = true);
// The same, with what a level file says in place of the random set-up
void buildLevelFrom(World& world, Terrain& terrain, Rng& rng, unsigned seed, const LevelData& level);

// A new random level lays this many items on the ground, of random kinds, within this many tiles of where you start
constexpr int START_ITEM_COUNT = 32;
constexpr float START_ITEM_RANGE = 20.0f;
constexpr int STREAM_RADIUS = 4;
constexpr int STREAM_RADIUS_MAX = 12;   // chunks kept loaded round the focus however far you can see (768 tiles); the far ground is drawn past them
// The chunks kept loaded round the focus: enough to cover the view distance, at most STREAM_RADIUS_MAX
inline int streamRadiusFor(int viewDistance) { return std::min(STREAM_RADIUS_MAX, std::max(STREAM_RADIUS, (viewDistance + 63) / 64 + 1)); }
constexpr int STREAM_LOADS_PER_FRAME = 4;

std::vector<Vec2> streamFocuses(World& w, const Camera& cam);
void primeStreaming(World& w, Terrain& t, const Camera& cam);

void restoreWorld(World& world, Terrain& terrain, Rng& rng, const SaveData& d, const LoadProgress& progress = {});
SaveData captureWorld(World& w, const GameState& gs, const Camera& cam, const Rng& rng,
                      long long ts, const std::string& name, const MapChoice& map);
void applySaveCamera(const SaveCamera& c, Camera& cam);
// One unit taken out of a world and put into another (Dungeon Mode's character): what it is, wears, carries and knows, but no
// orders or links to props
SaveUnit captureLoneUnit(World& w, ObjectId u);
ObjectId restoreLoneUnit(World& w, const SaveUnit& su);
