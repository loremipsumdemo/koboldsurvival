#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <sstream>
#include "chunk_source.h"
#include "pak.h"
#include "story.h"
#include "surface_tiles.h"

// A Story Mode map, made by hand and baked to text (tools/make_story_maps.py writes them): data/story/<name>.txt.
//
//   size <n>                         the map is n by n tiles
//   tile <c> <ground> <height> <walk|block> [veg=<0..255>] [prop=<key>]
//                                    what the character c stands for: a ground type (biome.h's names: Grass, Sand, Forest,
//                                    Snow, Rock, Water, Road, ...), the height of its ground, whether it can be walked, how
//                                    green it is drawn, and a prop of nature that stands on it (a Tree, a Boulder...)
//   rows                             then n lines of n characters, row 0 at z 0
//   lift <step>                      optional, after the rows: then n lines of n characters 0-9 and a-z (0 to 35), each tile raised
//                                    by that many steps over its tile's height, for hills and slopes
//
// A corner's height is the mean of the tiles round it, so slopes come out smooth; water lies under the sea level (0).

namespace {
struct TileDef {
    uint8_t biome = 0;
    float height = 0.5f;
    bool walk = true;
    uint8_t veg = 0;
    std::string prop;
};

struct BakedMap {
    int size = 0;
    std::vector<uint8_t> biome, veg, walk;
    std::vector<float> height;   // per tile
    std::vector<StoryMapProp> props;
};

bool biomeNamed(const std::string& name, uint8_t& out) {
    static const char* NAMES[] = { "Grass", "Sand", "Forest", "Desert", "Snow", "Rock", "Water", "Shelf", "Beach", "Silt", "FrozenClay",
                                   "Clay", "Gravel", "AridSoil", "Scree", "Floodplain", "CliffRock", "Road" };
    for (size_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); ++i) {
        if (name == NAMES[i]) {
            out = (uint8_t)i;
            return true;
        }
    }
    return false;
}

bool parseBaked(const std::string& text, BakedMap& out, std::string& err) {
    std::istringstream in(text);
    std::string raw;
    std::map<char, TileDef> defs;
    int row = -1, lineNo = 0, liftRow = -1;
    float liftStep = 0.0f;
    while (std::getline(in, raw)) {
        ++lineNo;
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        if (liftRow >= 0) {
            if (liftRow >= out.size) break;
            if ((int)raw.size() < out.size) {
                err = "line " + std::to_string(lineNo) + ": a lift row shorter than the map";
                return false;
            }
            for (int x = 0; x < out.size; ++x) {
                const char c = raw[(size_t)x];
                const int level = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'z' ? 10 + c - 'a' : 0;
                out.height[(size_t)liftRow * out.size + x] += (float)level * liftStep;
            }
            ++liftRow;
            continue;
        }
        if (row >= out.size) {
            std::istringstream ls(raw);
            std::string word;
            if (ls >> word && word == "lift") {
                ls >> liftStep;
                liftRow = 0;
            }
            continue;
        }
        if (row >= 0) {
            if ((int)raw.size() < out.size) {
                err = "line " + std::to_string(lineNo) + ": a row shorter than the map";
                return false;
            }
            for (int x = 0; x < out.size; ++x) {
                const auto d = defs.find(raw[(size_t)x]);
                if (d == defs.end()) {
                    err = "line " + std::to_string(lineNo) + ": no tile '" + std::string(1, raw[(size_t)x]) + "'";
                    return false;
                }
                const size_t k = (size_t)row * out.size + x;
                out.biome[k] = d->second.biome;
                out.height[k] = d->second.height;
                out.walk[k] = d->second.walk ? 1 : 0;
                out.veg[k] = d->second.veg;
                if (!d->second.prop.empty()) out.props.push_back({ d->second.prop, (float)x + 0.5f, (float)row + 0.5f });
            }
            ++row;
            continue;
        }
        if (raw.empty() || raw[0] == '#') continue;
        std::istringstream ls(raw);
        std::string word;
        ls >> word;
        if (word == "size") {
            ls >> out.size;
            if (out.size < 16 || out.size > 1024) {
                err = "the size must be 16 to 1024";
                return false;
            }
            const size_t n = (size_t)out.size * out.size;
            out.biome.assign(n, 0);
            out.veg.assign(n, 0);
            out.walk.assign(n, 1);
            out.height.assign(n, 0.5f);
        } else if (word == "tile") {
            // The character may be any but a space: it is the first one after "tile "
            const size_t at = raw.find("tile") + 5;
            if (at >= raw.size()) {
                err = "line " + std::to_string(lineNo) + ": a tile with no character";
                return false;
            }
            const char c = raw[at];
            std::istringstream rest(raw.substr(at + 1));
            std::string ground, walk;
            TileDef d;
            rest >> ground >> d.height >> walk;
            if (!biomeNamed(ground, d.biome)) {
                err = "line " + std::to_string(lineNo) + ": no ground '" + ground + "'";
                return false;
            }
            d.walk = walk != "block";
            for (std::string opt; rest >> opt;) {
                if (opt.rfind("veg=", 0) == 0) d.veg = (uint8_t)std::clamp(std::atoi(opt.c_str() + 4), 0, 255);
                else if (opt.rfind("prop=", 0) == 0) d.prop = opt.substr(5);
            }
            defs[c] = d;
        } else if (word == "rows") {
            if (out.size == 0) {
                err = "rows before size";
                return false;
            }
            row = 0;
        }
    }
    if (row < out.size) {
        err = "fewer rows than the size";
        return false;
    }
    return true;
}

std::shared_ptr<const BakedMap> bakedMap(const std::string& name, std::string& err) {
    static std::mutex lock;
    static std::map<std::string, std::shared_ptr<const BakedMap>> cache;
    std::lock_guard<std::mutex> hold(lock);
    const auto found = cache.find(name);
    if (found != cache.end()) return found->second;
    const unsigned char* bytes = nullptr;
    size_t size = 0;
    const std::string file = "data/story/" + name + ".txt";
    if (!pakFind(file, bytes, size)) {
        err = file + " is not in data.pak";
        return nullptr;
    }
    auto made = std::make_shared<BakedMap>();
    std::string why;
    if (!parseBaked(std::string((const char*)bytes, size), *made, why)) {
        err = file + ": " + why;
        return nullptr;
    }
    cache[name] = made;
    return made;
}

class BakedSource : public ChunkSource {
public:
    explicit BakedSource(std::shared_ptr<const BakedMap> map) : map_(std::move(map)) {
        surface_.ground = surfaceTilePixels(GROUND_TILE_SPEC);
        surface_.water = surfaceTilePixels(WATER_TILE_SPEC);
    }
    int size() const override { return map_->size; }
    float floorY() const override { return -3.0f; }
    const WorldSurface& surface() const override { return surface_; }
    bool streamed() const override { return false; }
    bool walledIn() const override { return true; }
    bool fill(int cx, int cz, ChunkData& out) const override {
        out = emptyChunk(cx, cz);
        const int n = map_->size;
        for (int j = 0; j < CHUNK_TILES; ++j) {
            for (int i = 0; i < CHUNK_TILES; ++i) {
                const int x = cx * CHUNK_TILES + i, z = cz * CHUNK_TILES + j;
                const size_t ti = (size_t)j * CHUNK_TILES + i;
                if (x >= n || z >= n) {
                    out.biome[ti] = BIOME_VOID;
                    out.walk[ti] = 0;
                    continue;
                }
                const size_t k = (size_t)z * n + x;
                out.biome[ti] = map_->biome[k];
                out.veg[ti] = map_->veg[k];
                out.walk[ti] = map_->walk[k];
            }
        }
        for (int j = 0; j < CHUNK_CORNERS; ++j) {
            for (int i = 0; i < CHUNK_CORNERS; ++i) {
                const int x = cx * CHUNK_TILES + i, z = cz * CHUNK_TILES + j;
                // The mean of the tiles touching the corner; below the sea, the lowest of them, so water keeps its banks
                float sum = 0.0f, low = 1e9f;
                int count = 0;
                for (int dz = -1; dz <= 0; ++dz) {
                    for (int dx = -1; dx <= 0; ++dx) {
                        const int tx = std::clamp(x + dx, 0, n - 1), tz = std::clamp(z + dz, 0, n - 1);
                        const float h = map_->height[(size_t)tz * n + tx];
                        sum += h;
                        low = std::min(low, h);
                        ++count;
                    }
                }
                out.heights[(size_t)j * CHUNK_CORNERS + i] = low < 0.0f ? low : sum / (float)count;
            }
        }
        return true;
    }

private:
    std::shared_ptr<const BakedMap> map_;
    WorldSurface surface_;
};
}

std::shared_ptr<const ChunkSource> storyMapSource(const std::string& name, std::string& err) {
    const std::shared_ptr<const BakedMap> map = bakedMap(name, err);
    if (!map) return nullptr;
    return std::make_shared<BakedSource>(map);
}

std::vector<StoryMapProp> storyMapProps(const std::string& name) {
    std::string err;
    const std::shared_ptr<const BakedMap> map = bakedMap(name, err);
    return map ? map->props : std::vector<StoryMapProp>{};
}
