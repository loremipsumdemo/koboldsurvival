#include "chunk_source.h"
#include <algorithm>
#include <atomic>
#include <thread>
#include "surface_tiles.h"
#include "terrain_mesh.h"

namespace {
class FlatSource : public ChunkSource {
public:
    explicit FlatSource(int size) : size_(size) {
        surface_.ground = surfaceTilePixels(GROUND_TILE_SPEC);
        surface_.water = surfaceTilePixels(WATER_TILE_SPEC);
    }
    int size() const override { return size_; }
    float floorY() const override { return -2.0f; }
    const WorldSurface& surface() const override { return surface_; }
    bool streamed() const override { return false; }
    bool fill(int cx, int cz, ChunkData& out) const override {
        out = emptyChunk(cx, cz);
        const int across = std::clamp(size_ - cx * CHUNK_TILES, 0, CHUNK_TILES);
        const int down = std::clamp(size_ - cz * CHUNK_TILES, 0, CHUNK_TILES);
        for (int j = 0; j < down; ++j) std::fill_n(out.walk.begin() + (size_t)j * CHUNK_TILES, across, (uint8_t)1);
        return true;
    }

private:
    int size_;
    WorldSurface surface_;
};

class ZonedFlatSource : public ChunkSource {
public:
    ZonedFlatSource(int size, std::vector<uint8_t> open) : size_(size), open_(std::move(open)) {
        surface_.ground = surfaceTilePixels(GROUND_TILE_SPEC);
        surface_.water = surfaceTilePixels(WATER_TILE_SPEC);
    }
    int size() const override { return size_; }
    float floorY() const override { return -2.0f; }
    const WorldSurface& surface() const override { return surface_; }
    bool streamed() const override { return false; }
    bool fill(int cx, int cz, ChunkData& out) const override {
        out = emptyChunk(cx, cz);
        for (int j = 0; j < CHUNK_TILES; ++j) {
            for (int i = 0; i < CHUNK_TILES; ++i) {
                const int x = cx * CHUNK_TILES + i, z = cz * CHUNK_TILES + j;
                const bool in = x < size_ && z < size_ && open_[(size_t)z * size_ + x] != 0;
                out.walk[(size_t)j * CHUNK_TILES + i] = in ? 1 : 0;
                if (!in) out.biome[(size_t)j * CHUNK_TILES + i] = BIOME_VOID;
                else if (open_[(size_t)z * size_ + x] == 2) out.biome[(size_t)j * CHUNK_TILES + i] = (uint8_t)Biome::Road;
                else if (open_[(size_t)z * size_ + x] == 3) {   // a boulder: grey rock, not walkable
                    out.biome[(size_t)j * CHUNK_TILES + i] = (uint8_t)Biome::Rock;
                    out.walk[(size_t)j * CHUNK_TILES + i] = 0;
                }
            }
        }
        // Boulders stand up as mounds, so their steep sides are drawn as bare rock (flat ground is tinted by the map's theme, which
        // would hide them): a corner touching a boulder rises, unless it touches a road
        auto at = [&](int x, int z) { return x >= 0 && z >= 0 && x < size_ && z < size_ ? open_[(size_t)z * size_ + x] : (uint8_t)0; };
        for (int j = 0; j < CHUNK_CORNERS; ++j) {
            for (int i = 0; i < CHUNK_CORNERS; ++i) {
                const int x = cx * CHUNK_TILES + i, z = cz * CHUNK_TILES + j;
                int boulders = 0;
                bool road = false;
                for (int dz = -1; dz <= 0; ++dz) {
                    for (int dx = -1; dx <= 0; ++dx) {
                        const uint8_t v = at(x + dx, z + dz);
                        boulders += v == 3 ? 1 : 0;
                        road = road || v == 2;
                    }
                }
                if (boulders > 0 && !road) out.heights[(size_t)j * CHUNK_CORNERS + i] = 0.45f + 0.25f * (float)boulders;
            }
        }
        return true;
    }

private:
    int size_;
    std::vector<uint8_t> open_;
    WorldSurface surface_;
};

class WorldFolderSource : public ChunkSource {
public:
    WorldFolderSource(std::string folder, const WorldInfo& info, WorldSurface surface)
        : folder_(std::move(folder)), info_(info), surface_(std::move(surface)) {}
    int size() const override { return info_.size; }
    float floorY() const override { return info_.floorY / info_.heightScale; }
    const WorldSurface& surface() const override { return surface_; }
    bool streamed() const override { return true; }
    bool fill(int cx, int cz, ChunkData& out) const override { return readChunk(folder_, info_, cx, cz, out); }

private:
    std::string folder_;
    WorldInfo info_;
    WorldSurface surface_;
};
}

bool ChunkSource::farField(int res, std::vector<float>& heights, std::vector<uint8_t>& rgb, const std::atomic<bool>& cancel) const {
    const int n = size();
    if (res < 2 || n < 1) return false;
    const int cps = chunksPerSide(n);
    heights.assign((size_t)res * res, 0.0f);
    rgb.assign((size_t)res * res * 3, 0);
    // Which samples fall in each chunk, along an axis
    std::vector<std::vector<int>> samples((size_t)cps);
    for (int i = 0; i < res; ++i) {
        const int at = (int)((int64_t)i * n / (res - 1));
        samples[(size_t)std::min(at / CHUNK_TILES, cps - 1)].push_back(i);
    }
    std::atomic<int> nextRow{ 0 };
    const auto work = [&]() {
        for (int cz = nextRow++; cz < cps && !cancel.load(); cz = nextRow++) {
            if (samples[(size_t)cz].empty()) continue;
            for (int cx = 0; cx < cps; ++cx) {
                if (samples[(size_t)cx].empty()) continue;
                ChunkData c;
                if (!fill(cx, cz, c) || c.heights.size() < (size_t)CHUNK_CORNERS * CHUNK_CORNERS) continue;
                for (const int j : samples[(size_t)cz]) {
                    const int lz = std::min((int)((int64_t)j * n / (res - 1)) - cz * CHUNK_TILES, CHUNK_TILES);
                    for (const int i : samples[(size_t)cx]) {
                        const int lx = std::min((int)((int64_t)i * n / (res - 1)) - cx * CHUNK_TILES, CHUNK_TILES);
                        const size_t k = (size_t)j * res + i;
                        const float h = c.heights[(size_t)lz * CHUNK_CORNERS + lx];
                        heights[k] = h;
                        chunkTileColor(c, lx, lz, h, &rgb[k * 3]);
                    }
                }
            }
        }
    };
    const int helpers = std::clamp((int)std::thread::hardware_concurrency() - 2, 0, 7);
    std::vector<std::thread> threads;
    for (int i = 0; i < helpers; ++i) threads.emplace_back(work);
    work();
    for (std::thread& t : threads) t.join();
    return !cancel.load();
}

bool ChunkSource::farFieldWindow(int x0, int z0, int spacing, int res, std::vector<float>& heights, std::vector<uint8_t>& rgb,
                                 const std::atomic<bool>& cancel) const {
    const int n = size();
    if (res < 2 || spacing < 1 || n < 1) return false;
    const int cps = chunksPerSide(n);
    heights.assign((size_t)res * res, 0.0f);
    rgb.assign((size_t)res * res * 3, 0);
    // Where each corner is along an axis, and which of them fall in each chunk of it
    const auto at = [&](int origin, int i) { return std::clamp(origin + i * spacing, 0, n); };
    std::vector<std::vector<int>> acrossX((size_t)cps), acrossZ((size_t)cps);
    for (int i = 0; i < res; ++i) {
        acrossX[(size_t)std::min(at(x0, i) / CHUNK_TILES, cps - 1)].push_back(i);
        acrossZ[(size_t)std::min(at(z0, i) / CHUNK_TILES, cps - 1)].push_back(i);
    }
    std::atomic<int> nextRow{ 0 };
    const auto work = [&]() {
        for (int cz = nextRow++; cz < cps && !cancel.load(); cz = nextRow++) {
            if (acrossZ[(size_t)cz].empty()) continue;
            for (int cx = 0; cx < cps; ++cx) {
                if (acrossX[(size_t)cx].empty()) continue;
                ChunkData c;
                if (!fill(cx, cz, c) || c.heights.size() < (size_t)CHUNK_CORNERS * CHUNK_CORNERS) continue;
                for (const int j : acrossZ[(size_t)cz]) {
                    const int lz = std::min(at(z0, j) - cz * CHUNK_TILES, CHUNK_TILES);
                    for (const int i : acrossX[(size_t)cx]) {
                        const int lx = std::min(at(x0, i) - cx * CHUNK_TILES, CHUNK_TILES);
                        const size_t k = (size_t)j * res + i;
                        const float h = c.heights[(size_t)lz * CHUNK_CORNERS + lx];
                        heights[k] = h;
                        chunkTileColor(c, lx, lz, h, &rgb[k * 3]);
                    }
                }
            }
        }
    };
    // A window is remade while the game is played: it leaves most of the processor to the game
    const int helpers = std::clamp((int)std::thread::hardware_concurrency() / 2 - 1, 0, 7);
    std::vector<std::thread> threads;
    for (int i = 0; i < helpers; ++i) threads.emplace_back(work);
    work();
    for (std::thread& t : threads) t.join();
    return !cancel.load();
}

std::shared_ptr<const ChunkSource> flatChunkSource(int size) {
    return std::make_shared<FlatSource>(size);
}

std::shared_ptr<const ChunkSource> zonedFlatSource(int size, std::vector<uint8_t> open) {
    open.resize((size_t)size * size, 0);
    return std::make_shared<ZonedFlatSource>(size, std::move(open));
}

std::shared_ptr<const ChunkSource> worldFolderSource(const std::string& folder, std::string& err) {
    WorldInfo info;
    if (!readWorldInfo(folder, info, err)) return nullptr;
    WorldSurface surface;
    if (!readWorldSurface(folder, surface, err)) return nullptr;
    return std::make_shared<WorldFolderSource>(folder, info, std::move(surface));
}
