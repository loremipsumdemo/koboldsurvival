#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "chunk.h"
#include "world_format.h"

struct MapTheme;

// Where a world's ground comes from. Terrain asks for chunks one at a time, as it needs them, and never needs the whole
// map at once. A source that works out its chunks instead of reading them only has to be another of these.
class ChunkSource {
public:
    virtual ~ChunkSource() = default;

    virtual int size() const = 0;
    virtual float floorY() const = 0;
    virtual const WorldSurface& surface() const = 0;
    // True: only the chunks around the camera and units are held for drawing. False: all of them always are.
    virtual bool streamed() const = 0;
    // The same chunk every time, whatever was asked for before. False if there is none. Called from other threads too, so
    // it must not change anything.
    virtual bool fill(int cx, int cz, ChunkData& out) const = 0;
    // A picture of the whole map, px wide and high, row 0 at z 0 and column 0 at x 0, for a source that can make one without
    // going through every chunk. False if it can't, or if cancel was set. Called from other threads too.
    virtual bool picture(int px, std::vector<uint8_t>& rgba, const std::atomic<bool>& cancel) const {
        (void)px; (void)rgba; (void)cancel;
        return false;
    }
    // The ground of the whole map worked out coarsely, res by res corners 1 / (res - 1) of the map's size apart (row 0 at z 0, column 0 at
    // x 0): heights as chunks hold them, and rgb colours, for drawing what lies past the chunks that are held. False if it can't, or if
    // cancel was set. Called from other threads too.
    // The ground it makes by default is from reading every chunk that holds a sample, in the background.
    virtual bool farField(int res, std::vector<float>& heights, std::vector<uint8_t>& rgb, const std::atomic<bool>& cancel) const;
    // The same for a window of the world, for a map too big for the far ground to be one mesh of all of it and fine enough: res by res corners
    // spacing tiles apart, the first at tile (x0, z0). A corner past the map's edge takes the nearest point on it. False if it can't, or if cancel
    // was set. Called from other threads too.
    // The ground it makes by default is from reading every chunk that holds a sample, in the background.
    virtual bool farFieldWindow(int x0, int z0, int spacing, int res, std::vector<float>& heights, std::vector<uint8_t>& rgb,
                                const std::atomic<bool>& cancel) const;
    // How this map looks, for a source that has a theme. Null: as surface() says, as it always was.
    virtual const MapTheme* theme() const { return nullptr; }
    // True: the world ends in walls, so its water stops at the map's edge instead of running on to the horizon
    virtual bool walledIn() const { return false; }
    // How often a kind of resource node (by its props.txt key) is found at a tile, in percent of its usual chance; only asked when
    // resourcesWeighted() (the map styles that say where their resources go), so every other map's nodes stay where they were
    virtual bool resourcesWeighted() const { return false; }
    virtual int resourcePercent(const char* /*propKey*/, int /*x*/, int /*z*/) const { return 100; }
};

// Flat ground with no water, all of it walkable
std::shared_ptr<const ChunkSource> flatChunkSource(int size);
// Flat ground with no water where open[z * size + x] is set; elsewhere no ground at all: not walkable, drawn black (BIOME_VOID).
// For test zones (the Debug Room's raid tests). Where open is 2 the ground is Road; 3, a boulder (grey Rock, not walkable)
std::shared_ptr<const ChunkSource> zonedFlatSource(int size, std::vector<uint8_t> open);
// A world folder (world_format.h). Null, with the reason in err, if it can't be read.
std::shared_ptr<const ChunkSource> worldFolderSource(const std::string& folder, std::string& err);
