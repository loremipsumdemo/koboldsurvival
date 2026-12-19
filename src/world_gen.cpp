#include "world_gen.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>
#include "surface_tiles.h"
#include "terrain_mesh.h"

namespace fs = std::filesystem;

namespace {
int floorDiv(int a, int b) {
    int q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) --q;
    return q;
}

int lattice(int ix, int iz, uint32_t seed) {
    uint32_t h = seed ^ ((uint32_t)ix * 0x9E3779B1u) ^ ((uint32_t)iz * 0x85EBCA77u);
    h ^= h >> 15;
    h *= 0xC2B2AE3Du;
    h ^= h >> 13;
    h *= 0x27D4EB2Fu;
    h ^= h >> 16;
    return (int)(h >> 16) - 32768;
}

// Smooth noise from -32768 to 32767, with a feature every period tiles
int noise(int x, int z, int period, uint32_t seed) {
    const int ix = floorDiv(x, period), iz = floorDiv(z, period);
    const int64_t fx = (int64_t)(x - ix * period) * 65536 / period;
    const int64_t fz = (int64_t)(z - iz * period) * 65536 / period;
    const int64_t tx = ((fx * fx) >> 16) * (3 * 65536 - 2 * fx) >> 16;
    const int64_t tz = ((fz * fz) >> 16) * (3 * 65536 - 2 * fz) >> 16;
    const int64_t a = lattice(ix, iz, seed), b = lattice(ix + 1, iz, seed);
    const int64_t c = lattice(ix, iz + 1, seed), d = lattice(ix + 1, iz + 1, seed);
    const int64_t top = a + (((b - a) * tx) >> 16);
    const int64_t bottom = c + (((d - c) * tx) >> 16);
    return (int)(top + (((bottom - top) * tz) >> 16));
}

int layered(int x, int z, int period, int octaves, uint32_t seed) {
    int64_t sum = 0;
    int weight = 256, total = 0;
    for (int i = 0; i < octaves; ++i) {
        sum += (int64_t)noise(x, z, std::max(2, period), seed + (uint32_t)i * 101u) * weight;
        total += weight;
        weight /= 2;
        period /= 2;
    }
    return (int)(sum / total);
}

// Sharp lines where layered noise crosses 0: mountain ridges. From 0 to 32767.
int ridged(int x, int z, int period, int octaves, uint32_t seed) {
    return 32767 - std::min(32767, 2 * std::abs(layered(x, z, period, octaves, seed)));
}

// How many times faster than a 1024 map's a bigger map's land rises as a share of its continent, so that its slopes keep the same size in tiles
int reliefReach(int size) { return std::clamp(size / 1024, 1, 16); }

constexpr int SLOPE_LIMIT = 900;   // the most a walkable tile's corners may differ, in thousandths of a tile

// How far in from the map's edge a walled map's wall reaches, in tiles, and how much it rises each tile
constexpr int WALL_BAND = 40;
constexpr int WALL_RISE = 2400;
constexpr int VOID_DEPTH = -24000;

// How far inside the wall a tile is, with the wall's foot wandering a little. Negative: in the wall.
int insideWall(const WorldGenSettings& s, int x, int z) {
    const int edge = std::min({ x, z, s.size - x, s.size - z });
    const int wander = (noise(x, z, 48, s.seed + 21) + 32768) * WALL_BAND / 65536;
    return edge - WALL_BAND - wander;
}

// Land at height h, sinking gently into water where above runs out, with no step at the shore
int shoreAt(int h, int above) {
    if (above <= 0) return std::max(above / 2, -9000);
    return 40 + (int)((int64_t)std::max(h, 0) * std::min(above, 2500) / 2500);
}

// The ground steps in flat shelves with sharp edges, for harsh shapes
int shelved(int h, int shelf) {
    const int floorOf = floorDiv(h, shelf), inShelf = h - floorOf * shelf;
    const int rest = shelf * 3 / 4;
    return floorOf * shelf + (inShelf < rest ? 0 : (inShelf - rest) * 4);
}

// A harsh, straight-sided shape in a grid of cells: a triangle or a four-sided shard, each turned its own way. Returns how far
// inside it this tile is, in tiles. Negative: outside it.
int shardInside(int x, int z, int cell, int fill, uint32_t seed, int& island) {
    // Directions around a circle, in 1024ths, so that this stays whole numbers
    static const int SIN[12] = { 0, 512, 887, 1024, 887, 512, 0, -512, -887, -1024, -887, -512 };
    const int cx = floorDiv(x, cell), cz = floorDiv(z, cell);
    int best = -100000;
    island = 0;
    for (int j = cz - 1; j <= cz + 1; ++j) {
        for (int i = cx - 1; i <= cx + 1; ++i) {
            const int a = lattice(i, j, seed) + 32768, b = lattice(i, j, seed + 31) + 32768, c = lattice(i, j, seed + 37) + 32768;
            if (c * 100 / 65536 >= fill) continue;
            const int px = i * cell + (a * cell >> 16), pz = j * cell + (b * cell >> 16);
            const int sx = x - px, sz = z - pz;
            const int picks = lattice(i, j, seed + 41) + 32768;
            const int sides = picks % 2 == 0 ? 3 : 4;
            const int turn = (picks >> 1) % 12;
            const int reach = cell * (sides == 3 ? 18 + (lattice(i, j, seed + 43) + 32768) * 24 / 65536 : 24 + (lattice(i, j, seed + 43) + 32768) * 28 / 65536) / 100;
            int far = -100000;
            for (int side = 0; side < sides; ++side) {
                const int at = (turn + side * 12 / sides) % 12;
                far = std::max(far, (sx * SIN[(at + 3) % 12] + sz * SIN[at]) >> 10);
            }
            const int inside = reach - far;
            if (inside > best) {
                best = inside;
                island = (int)((uint32_t)(i * 73 + j * 151) & 0xFFFFu);
            }
        }
    }
    return best;
}

// The whole-number square root of v, rounded down (the double's root is exact enough to start from, then set right)
int64_t isqrt(int64_t v) {
    if (v <= 0) return 0;
    int64_t r = (int64_t)std::sqrt((double)v);
    while (r * r > v) --r;
    while ((r + 1) * (r + 1) <= v) ++r;
    return r;
}

// A hash from 0 to 65535
int hash16(int i, int j, uint32_t seed) { return lattice(i, j, seed) + 32768; }

// The Dungeon Cavern's plan at a tile: a lattice of points (a room at each), halls along some of the lattice's edges, and between
// them open cavern or an oasis
enum class DungeonPart { Open, Floor, Wall, Oasis, Pool };
DungeonPart dungeonAt(const WorldGenSettings& s, int x, int z) {
    const uint32_t seed = s.seed;
    const int L = 96 - s.continents * 64 / 100;   // the Halls slider: from a hall every 96 tiles to one every 32
    const auto point = [&](int i, int j, int& px, int& pz) {
        px = i * L + L / 2 + lattice(i, j, seed + 201) * (L / 8) / 32768;
        pz = j * L + L / 2 + lattice(i, j, seed + 207) * (L / 8) / 32768;
    };
    const int ci = floorDiv(x, L), cj = floorDiv(z, L);
    bool floor = false, wall = false;
    for (int j = cj - 1; j <= cj + 1 && !floor; ++j) {
        for (int i = ci - 1; i <= ci + 1 && !floor; ++i) {
            int px = 0, pz = 0;
            point(i, j, px, pz);
            // The room: 10 to 18 tiles across, a wall 2 tiles thick round it, open toward its four neighbours
            const int r = 5 + hash16(i, j, seed + 202) * 5 / 65536;
            const int dx = x - px, dz = z - pz;
            const int d = (int)isqrt((int64_t)dx * dx + (int64_t)dz * dz);
            if (d < r) floor = true;
            else if (d < r + 2 && std::abs(dx) > 1 && std::abs(dz) > 1) wall = true;
            // The halls to the east and south of this point: 6 tiles of floor between walls 2 thick, with doorways in them
            for (int dir = 0; dir < 2 && !floor; ++dir) {
                if (hash16(i * 2 + dir, j, seed + 203) % 100 >= 60) continue;   // no hall on this edge: open cavern
                int qx = 0, qz = 0;
                point(i + (dir == 0 ? 1 : 0), j + (dir == 1 ? 1 : 0), qx, qz);
                const int64_t vx = qx - px, vz = qz - pz, len2 = vx * vx + vz * vz;
                const int64_t along = (int64_t)dx * vx + (int64_t)dz * vz;
                if (along < 0 || along > len2 || len2 == 0) continue;
                const int64_t d2 = (int64_t)dx * dx + (int64_t)dz * dz - along * along / len2;
                const int perp = (int)isqrt(d2);
                if (perp < 3) {
                    floor = true;
                } else if (perp < 5) {
                    const int len = (int)isqrt(len2), at = (int)(along / std::max<int64_t>(1, len));
                    const int side = (dx * vz - dz * vx) > 0 ? 1 : 0;
                    const bool doorway = at % 14 >= 5 && at % 14 <= 7 && hash16(i * 4 + dir * 2 + side, j * 64 + at / 14, seed + 204) % 3 == 0;
                    if (!doorway) wall = true;
                }
            }
        }
    }
    if (floor) return DungeonPart::Floor;
    if (wall) return DungeonPart::Wall;
    // Between the points: an oasis in some of the squares (the Oasis slider, about one in six at 50), a pool in its middle
    const int oi = floorDiv(x - L / 2, L), oj = floorDiv(z - L / 2, L);
    if (hash16(oi, oj, seed + 210) % 100 < s.moisture / 3) {
        const int ox = oi * L + L, oz = oj * L + L;
        const int d = (int)isqrt((int64_t)(x - ox) * (x - ox) + (int64_t)(z - oz) * (z - oz));
        if (d < L / 7) return DungeonPart::Pool;
        if (d < L / 2 - 6) return DungeonPart::Oasis;
    }
    return DungeonPart::Open;
}

// How strongly each kind of paint lies on a tile, from 0 to 256: the four nearest cells blended, so the edges are soft
int paintWeight(const WorldGenSettings& s, int x, int z, PaintKind kind) {
    if (s.paint.empty()) return 0;
    const int64_t fx = (int64_t)x * PAINT_CELLS * 256 / std::max(1, s.size) - 128, fz = (int64_t)z * PAINT_CELLS * 256 / std::max(1, s.size) - 128;
    const int cx = (int)(fx >> 8), cz = (int)(fz >> 8), tx = (int)(fx & 255), tz = (int)(fz & 255);
    const auto at = [&](int i, int j) {
        i = std::clamp(i, 0, PAINT_CELLS - 1);
        j = std::clamp(j, 0, PAINT_CELLS - 1);
        return s.paint[(size_t)j * PAINT_CELLS + i] == (uint8_t)kind ? 256 : 0;
    };
    const int top = at(cx, cz) + (at(cx + 1, cz) - at(cx, cz)) * tx / 256;
    const int bottom = at(cx, cz + 1) + (at(cx + 1, cz + 1) - at(cx, cz + 1)) * tx / 256;
    return top + (bottom - top) * tz / 256;
}
Biome biomeOf(const WorldGenSettings& s, int x, int z, int h, int rise, uint8_t& veg) {
    veg = 0;
    // Forest painted on dry land (World Generation's Paint tab)
    if (!s.paint.empty() && h >= 500 && rise <= SLOPE_LIMIT && paintWeight(s, x, z, PaintKind::Forest) > 128) {
        veg = 245;
        return Biome::Forest;
    }
    if (s.style == (int)MapStyle::DungeonCavern) {
        // Grass and trees round the oases' pools; stone everywhere else
        const DungeonPart part = dungeonAt(s, x, z);
        if (part == DungeonPart::Oasis && h >= 0 && rise <= SLOPE_LIMIT) {
            const int growth = layered(x, z, 24, 2, s.seed + 8) / 256 + (s.forests - 50) * 2;
            veg = (uint8_t)std::clamp(215 + growth / 2, 0, 255);
            return growth > 0 ? Biome::Forest : Biome::Grass;
        }
        if (part == DungeonPart::Floor && h >= 0) return rise > SLOPE_LIMIT ? Biome::CliffRock : Biome::Gravel;
    }
    if (s.style == (int)MapStyle::Cavern || s.style == (int)MapStyle::GalaxySea || s.style == (int)MapStyle::VoidIslands || s.style == (int)MapStyle::Caldera ||
        s.style == (int)MapStyle::DungeonCavern) {
        // Bare ground, with no snow or plants
        if (h < 0) return Biome::Silt;
        if (rise > SLOPE_LIMIT) return Biome::CliffRock;
        const int patch = layered(x, z, 96, 3, s.seed + 9);
        if (patch > 6000) return Biome::Gravel;
        return patch < -6000 ? Biome::Scree : Biome::Rock;
    }
    if (h < 0) return h > -1500 ? Biome::Beach : Biome::Silt;
    if (h < 500) return Biome::Beach;
    if (rise > SLOPE_LIMIT) return Biome::CliffRock;
    const uint32_t seed = s.seed;
    const int wet = layered(x, z, 512, 3, seed + 6) + (s.moisture - 50) * 400;
    const int warm = layered(x, z, 1024, 3, seed + 7) + (s.temperature - 50) * 400 - h / 2;
    if (h > 26000 || warm < -16000) return Biome::Snow;
    if (h > 15000) return Biome::Rock;
    if (warm > 8000 && wet < -3000) return wet < -7000 ? Biome::Desert : Biome::AridSoil;
    const int growth = layered(x, z, 64, 3, seed + 8) / 256 + wet / 256 + (s.forests - 50) * 2;
    veg = (uint8_t)std::clamp(225 + growth, 0, 255);
    return growth + (s.forests - 50) > 35 ? Biome::Forest : Biome::Grass;
}

void previewColor(const MapTheme& theme, Biome b, int h, uint8_t veg, int shade, uint8_t* px) {
    int r = 0, g = 0, bl = 0;
    if (h < 0 && !theme.waterShown) {
        px[0] = 4; px[1] = 3; px[2] = 10; px[3] = 255;
        return;
    }
    switch (b) {
    case Biome::Silt:
    case Biome::Beach:
        if (h < 0) {
            const int depth = std::clamp(-h / 40, 0, 256);
            const int top[3] = { (int)(theme.waterColor >> 16) & 255, (int)(theme.waterColor >> 8) & 255, (int)theme.waterColor & 255 };
            const int deep[3] = { (int)(theme.waterDeepColor >> 16) & 255, (int)(theme.waterDeepColor >> 8) & 255, (int)theme.waterDeepColor & 255 };
            r = top[0] + (deep[0] - top[0]) * depth / 256;
            g = top[1] + (deep[1] - top[1]) * depth / 256;
            bl = top[2] + (deep[2] - top[2]) * depth / 256;
        } else {
            r = 220; g = 205; bl = 160;
        }
        break;
    case Biome::Snow: r = 235; g = 240; bl = 245; break;
    case Biome::Rock: r = 125; g = 120; bl = 115; break;
    case Biome::CliffRock: r = 90; g = 85; bl = 82; break;
    case Biome::Desert: r = 214; g = 190; bl = 135; break;
    case Biome::AridSoil: r = 178; g = 148; bl = 104; break;
    case Biome::Road: r = 189; g = 161; bl = 110; break;
    case Biome::Lava: r = 242; g = 84; bl = 20; break;
    case Biome::Forest:
    default: {
        // As terrain_mesh.cpp colors them: the ground, pulled toward the canopy by its vegetation
        const int base[3] = { b == Biome::Forest ? 97 : 120, b == Biome::Forest ? 84 : 97, b == Biome::Forest ? 59 : 69 };
        const int canopy[3] = { 51, 87, 33 };
        const int share = veg * 115 / 255;   // of 256
        r = base[0] + (canopy[0] - base[0]) * share / 256;
        g = base[1] + (canopy[1] - base[1]) * share / 256;
        bl = base[2] + (canopy[2] - base[2]) * share / 256;
        break;
    }
    }
    if (h >= 0 && theme.groundTintAmount > 0) {
        const int amount = theme.groundTintAmount * 256 / 100;
        const int grey = (r + g + bl) / 3;
        r += (grey * (int)((theme.groundTint >> 16) & 255u) / 128 - r) * amount / 256;
        g += (grey * (int)((theme.groundTint >> 8) & 255u) / 128 - g) * amount / 256;
        bl += (grey * (int)(theme.groundTint & 255u) / 128 - bl) * amount / 256;
    }
    px[0] = (uint8_t)std::clamp(r + shade, 0, 255);
    px[1] = (uint8_t)std::clamp(g + shade, 0, 255);
    px[2] = (uint8_t)std::clamp(bl + shade, 0, 255);
    px[3] = 255;
}

class GeneratedSource : public ChunkSource {
public:
    explicit GeneratedSource(const WorldGenSettings& settings) : generator_(settings) {
        surface_.seed = settings.seed;
        surface_.ground = surfaceTilePixels(seededSpec(GROUND_TILE_SPEC, settings.seed));
        surface_.water = surfaceTilePixels(seededSpec(WATER_TILE_SPEC, settings.seed));
    }
    int size() const override { return generator_.settings().size; }
    float floorY() const override { return WORLD_GEN_FLOOR_Y; }
    const WorldSurface& surface() const override { return surface_; }
    bool streamed() const override { return true; }
    bool fill(int cx, int cz, ChunkData& out) const override {
        generator_.fill(cx, cz, out);
        return true;
    }
    bool picture(int px, std::vector<uint8_t>& rgba, const std::atomic<bool>& cancel) const override {
        rgba = generator_.preview(px, &cancel);
        return !rgba.empty();
    }
    bool farField(int res, std::vector<float>& heights, std::vector<uint8_t>& rgb, const std::atomic<bool>& cancel) const override {
        return generator_.farField(res, heights, rgb, cancel);
    }
    bool farFieldWindow(int x0, int z0, int spacing, int res, std::vector<float>& heights, std::vector<uint8_t>& rgb,
                        const std::atomic<bool>& cancel) const override {
        return generator_.farFieldWindow(x0, z0, spacing, res, heights, rgb, cancel);
    }
    const MapTheme* theme() const override { return &generator_.settings().theme; }
    bool walledIn() const override { return mapStyleInfo(generator_.settings().style).walled; }
    // The Dungeon Cavern keeps its trees to the oases and has more ore and crystal on the cave floor; every other style is as it was
    bool resourcesWeighted() const override { return generator_.settings().style == (int)MapStyle::DungeonCavern; }
    int resourcePercent(const char* propKey, int x, int z) const override {
        if (generator_.settings().style != (int)MapStyle::DungeonCavern) return 100;
        const DungeonPart part = dungeonAt(generator_.settings(), x, z);
        const std::string key = propKey;
        if (key == "Tree" || key == "Mushroom") return part == DungeonPart::Oasis ? 300 : (key == "Mushroom" ? 100 : 0);
        if (key == "Ore" || key == "DragonCrystal" || key == "SulfurDeposit") return part == DungeonPart::Oasis ? 40 : 170;
        return 100;
    }

private:
    WorldGenerator generator_;
    WorldSurface surface_;
};
}

const MapStyleInfo& mapStyleInfo(int style) {
    static const MapStyleInfo STYLES[] = {
        { "overworld", "UILABEL_STYLE_OVERWORLD", "UILABEL_STYLE_OVERWORLD_ABOUT", 0, false },
        { "valley", "UILABEL_STYLE_VALLEY", "UILABEL_STYLE_VALLEY_ABOUT", 0, true },
        { "archipelago", "UILABEL_STYLE_ARCHIPELAGO", "UILABEL_STYLE_ARCHIPELAGO_ABOUT", 0, false },
        { "cavern", "UILABEL_STYLE_CAVERN", "UILABEL_STYLE_CAVERN_ABOUT", 1, true },
        { "galaxy", "UILABEL_STYLE_GALAXY", "UILABEL_STYLE_GALAXY_ABOUT", 2, false },
        { "void", "UILABEL_STYLE_VOID", "UILABEL_STYLE_VOID_ABOUT", 3, false },
        { "caldera", "UILABEL_STYLE_CALDERA", "UILABEL_STYLE_CALDERA_ABOUT", 4, true },
        // The sliders, in order: Land, Continents, Warp, Hills, Mountains, Moisture, Temperature, Forests
        { "dungeon", "UILABEL_STYLE_DUNGEON", "UILABEL_STYLE_DUNGEON_ABOUT", 5, true,
          { "UILABEL_GEN_DRY_GROUND", "UILABEL_GEN_HALLS", nullptr, nullptr, "UILABEL_GEN_STALAGMITES", "UILABEL_GEN_OASIS", nullptr, nullptr } },
        { "delta", "UILABEL_STYLE_DELTA", "UILABEL_STYLE_DELTA_ABOUT", 0, false,
          { nullptr, "UILABEL_GEN_BRANCHES", "UILABEL_GEN_MEANDER", nullptr, nullptr, "UILABEL_GEN_MARSH", nullptr, nullptr } },
        { "mesa", "UILABEL_STYLE_MESA", "UILABEL_STYLE_MESA_ABOUT", 0, true,
          { "UILABEL_GEN_DRY_GROUND", "UILABEL_GEN_MESA_SIZE", nullptr, nullptr, "UILABEL_GEN_STEPS", nullptr, nullptr, nullptr } },
        { "craters", "UILABEL_STYLE_CRATERS", "UILABEL_STYLE_CRATERS_ABOUT", 0, true,
          { "UILABEL_GEN_DRY_CRATERS", "UILABEL_GEN_CRATER_SIZE", nullptr, nullptr, "UILABEL_GEN_CRATERS", nullptr, nullptr, nullptr } },
        { "fjords", "UILABEL_STYLE_FJORDS", "UILABEL_STYLE_FJORDS_ABOUT", 0, false,
          { nullptr, "UILABEL_GEN_INLETS", nullptr, nullptr, nullptr, nullptr, nullptr, nullptr } },
        { "plateaus", "UILABEL_STYLE_PLATEAUS", "UILABEL_STYLE_PLATEAUS_ABOUT", 0, true,
          { "UILABEL_GEN_DRY_CELLS", "UILABEL_GEN_CELL_SIZE", nullptr, nullptr, "UILABEL_GEN_STEPS", nullptr, nullptr, nullptr } },
        { "atoll", "UILABEL_STYLE_ATOLL", "UILABEL_STYLE_ATOLL_ABOUT", 0, false,
          { "UILABEL_GEN_RING", "UILABEL_GEN_LAGOON", nullptr, nullptr, "UILABEL_GEN_ISLETS", nullptr, nullptr, nullptr } },
        { "pass", "UILABEL_STYLE_PASS", "UILABEL_STYLE_PASS_ABOUT", 0, true,
          { nullptr, "UILABEL_GEN_PASSES", "UILABEL_GEN_BEND", nullptr, "UILABEL_GEN_RANGE", nullptr, nullptr, nullptr } },
    };
    return STYLES[std::clamp(style, 0, (int)MapStyle::Count - 1)];
}

int WorldGenerator::heightAt(int x, int z) const {
    const int h = s_.style == (int)MapStyle::Overworld ? overworldHeight(x, z) : styledHeight(x, z);
    return s_.paint.empty() ? h : paintedHeight(x, z, h);
}

int WorldGenerator::paintedHeight(int x, int z, int h) const {
    const int land = paintWeight(s_, x, z, PaintKind::Land), water = paintWeight(s_, x, z, PaintKind::Water);
    const int mountain = paintWeight(s_, x, z, PaintKind::Mountain), wall = paintWeight(s_, x, z, PaintKind::HallWall);
    if (land > 0) h += (std::max(h, 700) - h) * land / 256;
    if (water > 0) h += (std::min(h, -2500) - h) * water / 256;
    if (mountain > 0) h += (9000 + ridged(x, z, 64, 3, s_.seed + 391) / 3) * mountain / 256;
    if (wall > 0) h += (12000 + hash16(x, z, s_.seed + 392) % 2500 - h) * wall / 256;   // jagged, so it can't be walked
    return std::max(h, -24000);
}

int WorldGenerator::styledHeight(int x, int z) const {
    const uint32_t seed = s_.seed;
    const MapStyle style = (MapStyle)s_.style;
    // The harsh shapes are barely bent, or their straight sides would turn to curves
    const int warpBy = s_.warp * (style == MapStyle::GalaxySea || style == MapStyle::VoidIslands ? 12 : 80);
    const int wx = x + (int)(((int64_t)noise(x, z, 200, seed + 11) * warpBy) >> 22);
    const int wz = z + (int)(((int64_t)noise(x, z, 200, seed + 12) * warpBy) >> 22);
    const int centerX = wx - s_.size / 2, centerZ = wz - s_.size / 2;
    const int away = (int)std::min<int64_t>(((int64_t)std::abs(centerX) + std::abs(centerZ)) * 1000 / std::max(1, s_.size), 1000);   // 0 middle, 1000 far corner
    const int detail = layered(wx, wz, 96, 4, seed + 2) * s_.hills / 100;
    const int small = layered(x, z, 8, 2, seed + 5) * 120 / 32768;
    int h = 0;

    switch (style) {
    case MapStyle::WalledValley: {
        const int c = layered(wx, wz, std::max(128, s_.size * (110 - s_.continents) / 300), 4, seed + 1);
        h = 1200 + (c + (s_.land - 35) * 500) / 6 + detail / 8 + small;
        h = shoreAt(h, c + 9000 + (s_.land - 50) * 200);   // lakes
        if (h > 0) {
            const int range = layered(x, z, std::max(256, s_.size / 4), 2, seed + 3) - 6000;
            if (range > 0) h += (int)(((int64_t)std::min(range, 12000) * ridged(wx, wz, 128, 5, seed + 4) >> 15) * s_.mountains / 40);
        }
        break;
    }
    case MapStyle::Archipelago: {
        const int c = layered(wx, wz, std::max(64, s_.size * (110 - s_.continents) / 900), 3, seed + 1) + (s_.land - 62) * 400;
        h = c <= 0 ? std::max(c * 2, -14000) : 100 + std::min(c * reliefReach(s_.size), 6000) * 500 / 3000 + (detail + 8000) / 6 + small;
        // The sea all around the edge
        const int edge = std::min({ x, z, s_.size - x, s_.size - z }), band = std::max(32, s_.size / 12);
        if (edge < band && h > -800) h = std::min(h, h * edge / band - 3000 * (band - edge) / band);
        break;
    }
    case MapStyle::Cavern: {
        const int c = layered(wx, wz, std::max(96, s_.size * (110 - s_.continents) / 500), 3, seed + 1);
        h = 1100 + c / 12 + detail / 10 + small;
        h = shoreAt(h, c + 11000 + (s_.land - 50) * 200);   // acid pools
        // Stalagmites: thin sharp points standing up from the floor
        int island = 0;
        const int spike = shardInside(x, z, 20, 16 + s_.mountains / 3, seed + 51, island);
        if (spike > 0 && h > 0) h += spike * (1400 + (island % 8) * 220) * (40 + s_.mountains) / 85;
        break;
    }
    case MapStyle::GalaxySea: {
        int island = 0;
        const int inside = shardInside(wx, wz, std::max(96, s_.size * (110 - s_.continents) / 700), 45 + s_.land * 2 / 3, seed + 61, island) + layered(x, z, 18, 2, seed + 81) / 4000;
        h = inside <= 0 ? std::max(inside * 500, -16000) : 600 + inside * 260 + detail / 6;
        if (h > 0) {
            h += (int)(((int64_t)ridged(wx, wz, 96, 4, seed + 4)) * s_.mountains / 1100);
            h = shelved(h, 2400);
        }
        break;
    }
    case MapStyle::VoidIslands: {
        // Sheer-sided flat shelves over nothing: there is no water, and the renderer cuts off the ground far below
        int island = 0;
        int inside = shardInside(wx, wz, std::max(128, s_.size * (110 - s_.continents) / 500), 45 + s_.land * 2 / 3, seed + 71, island);
        inside += layered(x, z, 18, 2, seed + 81) / 4000;   // a broken edge
        // A large island in the middle of the map to start on
        const int middle = s_.size / 7 - std::max({ std::abs(centerX), std::abs(centerZ), (std::abs(centerX) * 2 + std::abs(centerZ)) / 3 + s_.size / 40 });
        if (middle > inside) {
            inside = middle;
            island = 7;
        }
        if (inside <= 0) return VOID_DEPTH;
        h = 1800 + (island % 8) * 1100 + (int)std::min<int64_t>(inside * 60, 1500) + detail / 7 + small;
        h += (int)(((int64_t)ridged(wx, wz, 72, 3, seed + 4)) * s_.mountains / 600);
        h = shelved(h, 2000);
        return std::max(h, 200);
    }
    case MapStyle::Caldera: {
        // A ring of land around a lava sea in the middle
        const int c = layered(wx, wz, std::max(96, s_.size * (110 - s_.continents) / 400), 3, seed + 1) / 30;
        const int sea = (100 - s_.land) * 5;   // how far out the sea reaches, in thousandths of the way to the corner
        h = (away - sea) * 12 + c + detail / 8 + small;
        h = h <= 0 ? std::max(h * 2, -14000) : 150 + std::min(h, 4800) / 2 + (int)((int64_t)std::max(h - 4800, 0) * s_.mountains / 40);
        break;
    }
    default:
        h = shapedHeight(x, z, wx, wz, detail, small);
        break;
    }

    if (mapStyleInfo(s_.style).walled) {
        const int inside = insideWall(s_, x, z);
        if (inside < 0) {
            const int jag = (layered(x, z, 16, 2, seed + 22) + 32768) / 40;
            // The Dungeon Cavern's walls rise twice as steeply: high walls round a cave
            h = std::max(h, 1500) + -inside * WALL_RISE * (style == MapStyle::DungeonCavern ? 2 : 1) + jag;
        }
    }
    return std::max(h, -24000);
}

// The styles made by math. Each works from the tile's own neighbourhood (hashes of the lattice cells round it), so chunks still come
// out the same in any order on any thread. wx, wz: the tile bent by the Warp slider; detail and small: styledHeight's roughness.
int WorldGenerator::shapedHeight(int x, int z, int wx, int wz, int detail, int small) const {
    const uint32_t seed = s_.seed;
    const int size = s_.size;
    // The sea round the edge, for the styles that are not walled in (as the Archipelago has)
    const auto seaAtEdge = [&](int h) {
        const int edge = std::min({ x, z, size - x, size - z }), band = std::max(32, size / 12);
        if (edge < band && h > -800) h = std::min(h, h * edge / band - 3000 * (band - edge) / band);
        return h;
    };
    switch ((MapStyle)s_.style) {
    case MapStyle::DungeonCavern: {
        // Halls and rooms of stone in a lattice (dungeonAt), open cavern between them as the Cavern style has, and oases
        switch (dungeonAt(s_, x, z)) {
        case DungeonPart::Floor:
            return 900 + small / 2;
        case DungeonPart::Wall:
            return 9000 + hash16(x, z, seed + 220) % 2500;   // jagged on top too, so no one stands on a wall
        case DungeonPart::Pool:
            return -1200;
        case DungeonPart::Oasis:
            return 1000 + detail / 12 + small;
        case DungeonPart::Open:
        default: {
            const int c = layered(x, z, 96, 3, seed + 1);
            int h = 1100 + c / 12 + detail / 10 + small;
            h = shoreAt(h, c + 11000 + (s_.land - 50) * 200);   // acid pools
            int island = 0;
            const int spike = shardInside(x, z, 20, 16 + s_.mountains / 3, seed + 51, island);
            if (spike > 0 && h > 0) h += spike * (1400 + (island % 8) * 220) * (40 + s_.mountains) / 85;
            return h;
        }
        }
    }
    case MapStyle::RiverDelta: {
        // The land falls from the north to the sea in the south; a river runs down it and splits into branches at the apex, with
        // islands and marsh between them and fords across
        const int coastZ = size * (78 + (s_.land - 50) / 5) / 100 + noise(x, 0, 128, seed + 301) * (size / 40) / 32768;
        const int u = coastZ - z;   // tiles inland
        int h = u <= 0 ? std::max(u * 60, -9000) : 120 + std::min(u, size / 2) * 7000 / std::max(1, size / 2) + detail / 10 + small;
        const int apexZ = size * 45 / 100, apexX = size / 2 + lattice(1, 2, seed + 302) * (size / 10) / 32768;
        const int amp = s_.warp * size / 2000 + 4;   // the Meander slider
        const auto meander = [&](int salt) { return noise(z, salt * 977, 96, seed + 310) * amp / 32768; };
        const int branches = 2 + s_.continents * 4 / 100;
        int nearest = 1 << 30, width = 0, which = 0;
        if (z <= apexZ) {
            const int rx = size / 2 + (apexX - size / 2) * z / std::max(1, apexZ) + meander(0) * (apexZ - z) / std::max(1, apexZ);
            nearest = std::abs(x - rx);
            width = 5;
        } else {
            const int span = std::max(1, coastZ - apexZ), along = std::min(z - apexZ, span);
            for (int b = 0; b < branches; ++b) {
                const int tx = size * (b + 1) / (branches + 1) + lattice(b, 3, seed + 303) * (size / (4 * (branches + 1))) / 32768;
                const int rx = apexX + (tx - apexX) * along / span + meander(b + 1) * along / span;
                if (std::abs(x - rx) < nearest) {
                    nearest = std::abs(x - rx);
                    which = b + 1;
                }
            }
            width = 3;
        }
        if (u > 0 && h > 0) {
            const bool ford = hash16(which, floorDiv(z, 48), seed + 304) % 4 == 0 && floorDiv(z, 1) % 48 >= 20 && floorDiv(z, 1) % 48 < 24;
            if (nearest < width) h = ford ? 140 : (which == 0 ? -1500 : -700);
            else if (nearest < width + 5) h = std::min(h, 120 + (nearest - width) * (h - 120) / 5);   // banks
            // Marsh between the branches (the Marsh slider)
            if (z > apexZ && nearest >= width + 3 && layered(x, z, 24, 2, seed + 320) > 24000 - s_.moisture * 120) h = -400;
        }
        return seaAtEdge(h);
    }
    case MapStyle::MesaCanyons: {
        // Flat-topped plateaus in steps (the Steps slider), canyons on the lowest step, and ramps up where a cell's hash says
        const int period = std::max(96, size * (110 - s_.continents) / 400);
        const int v = std::clamp((layered(wx, wz, period, 3, seed + 1) + 16384) * 2, 0, 65535);
        const int steps = 2 + s_.mountains / 25;
        const int level = v * steps / 65536;
        const int stepped = 500 + level * 2600, smooth = 500 + (int)((int64_t)v * steps * 2600 / 65536);
        int w = 0;
        const int ci = floorDiv(x, 64), cj = floorDiv(z, 64);
        for (int j = cj - 1; j <= cj + 1; ++j) {
            for (int i = ci - 1; i <= ci + 1; ++i) {
                if (hash16(i, j, seed + 331) % 100 >= 35) continue;
                const int px = i * 64 + hash16(i, j, seed + 332) % 64, pz = j * 64 + hash16(i, j, seed + 333) % 64;
                const int d = (int)isqrt((int64_t)(x - px) * (x - px) + (int64_t)(z - pz) * (z - pz));
                w = std::max(w, std::clamp((18 - d) * 256 / 9, 0, 256));
            }
        }
        int h = stepped + (smooth - stepped) * w / 256 + detail / 14 + small;
        if (level == 0 && w == 0 && layered(x, z, 64, 2, seed + 330) > 5000 + s_.land * 150) h = -800;   // pools in the canyons
        return h;
    }
    case MapStyle::CraterField: {
        // Craters at hashed points of a jittered grid (the Craters slider: how many): raised rims, bowls, a peak in the big ones;
        // some flooded (the Dry slider)
        const int cell = std::max(48, size * (110 - s_.continents) / 600);
        int h = 1400 + detail / 6 + small;
        bool lake = false;
        const int ci = floorDiv(x, cell), cj = floorDiv(z, cell);
        for (int j = cj - 1; j <= cj + 1; ++j) {
            for (int i = ci - 1; i <= ci + 1; ++i) {
                if (hash16(i, j, seed + 341) % 100 >= 40 + s_.mountains / 2) continue;
                const int px = i * cell + hash16(i, j, seed + 342) % cell, pz = j * cell + hash16(i, j, seed + 343) % cell;
                const int r = std::max(6, cell * (15 + hash16(i, j, seed + 344) % 30) / 100);
                const int d = (int)isqrt((int64_t)(x - px) * (x - px) + (int64_t)(z - pz) * (z - pz));
                const int64_t t = (int64_t)d * 1024 / r;
                if (t >= 1700) continue;
                const int64_t rim = (int64_t)r * 40, deep = (int64_t)r * 70;
                if (t < 1024) {
                    h += (int)(rim - (rim + deep) * (1024 * 1024 - t * t) / (1024 * 1024));
                    if (r > cell * 30 / 100 && t < 200) h += (int)(deep * 12 / 10 * (200 - t) / 200);   // the central peak
                    if (t < 880 && hash16(i, j, seed + 345) % 100 < (100 - s_.land) / 2) lake = true;
                } else {
                    h += (int)(rim * (1700 - t) / 676);
                }
            }
        }
        return lake ? std::min(h, -1500) : h;
    }
    case MapStyle::FjordCoast: {
        // A high coast on the west, cut by long narrow inlets (the Inlets slider: how close together), sheer-sided
        const int coastX = size * (20 + (100 - s_.land) / 5) / 100 + noise(0, z, 160, seed + 340) * (size / 24) / 32768;
        const int u = x - coastX;
        int h = u <= 0 ? -4000 : 1600 + std::min(u, 160) * 60 + detail / 5 + small + ridged(wx, wz, 128, 4, seed + 4) * s_.mountains / 200;
        if (u > 0) {
            const int spacing = std::max(24, 120 - s_.continents);
            const int k0 = floorDiv(z, spacing);
            for (int k = k0 - 1; k <= k0 + 1; ++k) {
                const int zk = k * spacing + spacing / 2 + lattice(k, 1, seed + 351) * (spacing / 4) / 32768;
                const int reach = size * (15 + hash16(k, 2, seed + 352) % 30) / 100;
                if (u >= reach) continue;
                const int halfW = (3 + hash16(k, 3, seed + 353) % 5) * (reach - u) / reach + 1;
                const int zc = zk + noise(x, k * 7, 64, seed + 350) * (spacing / 5) / 32768;
                if (std::abs(z - zc) <= halfW) h = -3000;
            }
        }
        return seaAtEdge(h);
    }
    case MapStyle::ShatteredPlateaus: {
        // Flat cells at different heights (nearest points: Voronoi), cliffs between, ramps across some borders
        const int cell = std::max(32, size * (110 - s_.continents) / 700);
        const int ci = floorDiv(x, cell), cj = floorDiv(z, cell);
        int64_t d1 = INT64_MAX, d2 = INT64_MAX;
        int a1 = 0, b1 = 0, a2 = 0, b2 = 0;
        for (int j = cj - 1; j <= cj + 1; ++j) {
            for (int i = ci - 1; i <= ci + 1; ++i) {
                const int px = i * cell + hash16(i, j, seed + 361) % cell, pz = j * cell + hash16(i, j, seed + 362) % cell;
                const int64_t d = (int64_t)(x - px) * (x - px) + (int64_t)(z - pz) * (z - pz);
                if (d < d1) {
                    d2 = d1; a2 = a1; b2 = b1;
                    d1 = d; a1 = i; b1 = j;
                } else if (d < d2) {
                    d2 = d; a2 = i; b2 = j;
                }
            }
        }
        const auto heightOf = [&](int i, int j) {
            if (hash16(i, j, seed + 363) % 100 < (100 - s_.land) / 4) return -1500;
            return 600 + hash16(i, j, seed + 364) % (2 + s_.mountains / 20) * 1800;
        };
        const int h1 = heightOf(a1, b1), h2 = heightOf(a2, b2);
        int h = h1;
        const int edge = (int)(isqrt(d2) - isqrt(d1));
        const bool lo = a1 < a2 || (a1 == a2 && b1 < b2);
        const int ramp = hash16(lo ? a1 * 31 + a2 : a2 * 31 + a1, lo ? b1 * 31 + b2 : b2 * 31 + b1, seed + 365) % 100;
        if (ramp < 30 && h1 > 0 && h2 > 0 && edge < 12) h = h1 + (h2 - h1) * (12 - edge) / 24;
        return h > 0 ? h + detail / 14 + small : h;
    }
    case MapStyle::Atoll: {
        // A ring of land round a lagoon (the Ring slider: how wide), broken by channels, islets inside (the Islets slider)
        const int cx = wx - size / 2, cz = wz - size / 2;
        const int ringR = size * (28 + s_.continents / 10) / 100, halfW = 6 + s_.land / 6;
        const int d = (int)isqrt((int64_t)cx * cx + (int64_t)cz * cz);
        const int off = std::abs(d - ringR);
        int h;
        if (off < halfW && noise(wx, wz, 40, seed + 371) > -22000) {
            h = 200 + (halfW - off) * 1200 / halfW + detail / 12 + small;
        } else if (d < ringR) {
            h = -700;   // the lagoon
            if (layered(wx, wz, 40, 2, seed + 372) > 22000 - s_.mountains * 120) h = 300 + small;
        } else {
            h = -std::min(6000, 700 + (off - halfW) * 400);   // the open sea
        }
        return seaAtEdge(h);
    }
    case MapStyle::MountainPass: {
        // Two lowlands split by a range along a bent line, crossed by two to four passes (the Passes slider)
        const int line = size / 2 + noise(x, 0, 256, seed + 381) * (size / 8) / 32768 * (s_.warp + 20) / 70;
        const int dist = std::abs(z - line);
        const int c = layered(wx, wz, 160, 3, seed + 1);
        int h = shoreAt(700 + detail / 6 + small, c + 12000 + (s_.land - 50) * 250);   // lakes in the lowlands
        const int reach = size * (6 + s_.mountains / 12) / 100;
        if (dist < reach && h > 0) {
            const int rise = (reach - dist) * 26000 / reach * (s_.mountains + 20) / 80 + ridged(wx, wz, 64, 3, seed + 4) * (reach - dist) / reach / 4;
            const int saddle = 600 * (reach - dist) / reach;
            int w = 256;
            const int passes = 2 + s_.continents * 2 / 100;
            for (int p = 0; p < passes; ++p) {
                const int px = size * (p + 1) / (passes + 1) + lattice(p, 4, seed + 382) * (size / (4 * (passes + 1))) / 32768;
                w = std::min(w, std::clamp(std::abs(x - px) - 10, 0, 10) * 256 / 10);
            }
            h += saddle + (rise - saddle) * w / 256;
        }
        return h;
    }
    default:
        return 0;
    }
}
int WorldGenerator::overworldHeight(int x, int z) const {
    const uint32_t seed = s_.seed;
    const int warpBy = s_.warp * 120;
    const int wx = x + (int)(((int64_t)noise(x, z, 300, seed + 11) * warpBy) >> 22);
    const int wz = z + (int)(((int64_t)noise(x, z, 300, seed + 12) * warpBy) >> 22);

    int c = layered(wx, wz, std::max(128, s_.size * (110 - s_.continents) / 200), 4, seed + 1);
    // The sea all around the edge, so the world ends in water
    const int edge = std::min({ x, z, s_.size - x, s_.size - z });
    const int band = std::max(32, s_.size / 8);
    if (edge < band) {
        const int64_t t = (int64_t)(band - edge) * 256 / band;
        c -= (int)(40000 * t * t >> 16);
    }
    const int above = c - (50 - s_.land) * 400;
    if (above <= 0) return std::max(above * 3 / 2, -24000);

    // Rises quickly off the shore, so low ground is only ever at the coast
    // The rises are measured in tiles, not in shares of a continent: on a bigger map a continent is wider, so the same rise from the shore
    // is reached over a shorter share of it (reach), and the relief is what a 1024 map has, not that stretched flat
    const int reach = reliefReach(s_.size);
    const int64_t up = (int64_t)above * reach;
    int64_t h = 100 + std::min<int64_t>(up, 3000) * 1100 / 3000 + std::min<int64_t>(up, 16000) * 2000 / 16000;
    const int inland = (int)std::min<int64_t>(up, 2000);
    h += (int64_t)(layered(wx, wz, 96, 4, seed + 2) + 32768) * s_.hills * 40 / 65536 * inland / 2000;
    const int range = layered(x, z, std::max(256, s_.size / 4), 2, seed + 3) - 3000;
    if (range > 0) {
        const int64_t ridge = ridged(wx, wz, 128, 5, seed + 4);
        h += ((int64_t)std::min(range, 16000) * ridge >> 15) * s_.mountains * 5 * inland / 2000 / 1000 * 6;
    }
    // Hills of the middle sizes, which a big map would otherwise lack between its continents and its small detail
    if (reach > 1) h += (int64_t)(layered(wx, wz, std::min(s_.size / 16, 1536), 3, seed + 7) + 32768) * s_.hills * 30 / 65536 * inland / 2000;
    h += (int64_t)layered(x, z, 8, 2, seed + 5) * 120 / 32768 * inland / 2000;
    return (int)std::max<int64_t>(h, 1);
}

void WorldGenerator::fill(int cx, int cz, ChunkData& out) const {
    out = emptyChunk(cx, cz);
    std::vector<int> corners((size_t)CHUNK_CORNERS * CHUNK_CORNERS);
    const int x0 = cx * CHUNK_TILES, z0 = cz * CHUNK_TILES;
    for (int j = 0; j < CHUNK_CORNERS; ++j) {
        for (int i = 0; i < CHUNK_CORNERS; ++i) {
            const int h = heightAt(x0 + i, z0 + j);
            corners[(size_t)j * CHUNK_CORNERS + i] = h;
            out.heights[(size_t)j * CHUNK_CORNERS + i] = (float)h / 1000.0f;
        }
    }
    for (int j = 0; j < CHUNK_TILES; ++j) {
        for (int i = 0; i < CHUNK_TILES; ++i) {
            const int* c = &corners[(size_t)j * CHUNK_CORNERS + i];
            const int a = c[0], b = c[1], d = c[CHUNK_CORNERS], e = c[CHUNK_CORNERS + 1];
            const int low = std::min({ a, b, d, e }), high = std::max({ a, b, d, e });
            const size_t t = (size_t)j * CHUNK_TILES + i;
            const int tx = x0 + i, tz = z0 + j;
            uint8_t veg = 0;
            out.biome[t] = (uint8_t)biomeOf(s_, tx, tz, (a + b + d + e) / 4, high - low, veg);
            out.veg[t] = veg;
            const bool inWall = mapStyleInfo(s_.style).walled && insideWall(s_, tx, tz) < 2;
            out.walk[t] = tx < s_.size && tz < s_.size && low > 0 && high - low <= SLOPE_LIMIT && !inWall ? 1 : 0;
        }
    }
}

std::vector<uint8_t> WorldGenerator::preview(int px, const std::atomic<bool>* cancel) const {
    std::atomic<bool> never{ false };
    const std::atomic<bool>& stop = cancel ? *cancel : never;
    // Runs body(row) for every row, sharing the rows out between threads
    const auto eachRow = [&](const auto& body) {
        std::atomic<int> next{ 0 };
        const auto work = [&]() {
            for (int j = next++; j < px && !stop.load(); j = next++) body(j);
        };
        const int helpers = std::clamp((int)std::thread::hardware_concurrency() - 2, 0, 15);
        std::vector<std::thread> threads;
        for (int i = 0; i < helpers; ++i) threads.emplace_back(work);
        work();
        for (std::thread& t : threads) t.join();
    };
    const auto tile = [&](int i) { return (int)((int64_t)i * s_.size / px); };

    std::vector<int> heights((size_t)px * px);
    eachRow([&](int j) {
        const int z = tile(j);
        for (int i = 0; i < px; ++i) heights[(size_t)j * px + i] = heightAt(tile(i), z);
    });
    std::vector<uint8_t> out((size_t)px * px * 4);
    eachRow([&](int j) {
        const int z = tile(j);
        for (int i = 0; i < px; ++i) {
            const int h = heights[(size_t)j * px + i];
            const int left = i > 0 ? heights[(size_t)j * px + i - 1] : h;
            const int above = j > 0 ? heights[(size_t)(j - 1) * px + i] : h;
            uint8_t veg = 0;
            const Biome b = biomeOf(s_, tile(i), z, h, 0, veg);
            const int shade = h > 0 ? std::clamp((int)(((int64_t)(h - left) + (h - above)) * 40 * px / s_.size / 256), -60, 60) : 0;
            previewColor(s_.theme, b, h, veg, shade, &out[((size_t)j * px + i) * 4]);
        }
    });
    if (stop.load()) out.clear();
    return out;
}

bool WorldGenerator::farFieldSampled(int res, const std::function<int(int)>& atX, const std::function<int(int)>& atZ, int helpers,
                                     std::vector<float>& heights, std::vector<uint8_t>& rgb, const std::atomic<bool>& stop) const {
    if (res < 2) return false;
    const auto eachRow = [&](const auto& body) {
        std::atomic<int> next{ 0 };
        const auto work = [&]() {
            for (int j = next++; j < res && !stop.load(); j = next++) body(j);
        };
        std::vector<std::thread> threads;
        for (int i = 0; i < helpers; ++i) threads.emplace_back(work);
        work();
        for (std::thread& t : threads) t.join();
    };
    std::vector<int> mm((size_t)res * res);
    eachRow([&](int j) {
        const int z = atZ(j);
        for (int i = 0; i < res; ++i) mm[(size_t)j * res + i] = heightAt(atX(i), z);
    });
    heights.resize((size_t)res * res);
    rgb.resize((size_t)res * res * 3);
    eachRow([&](int j) {
        const int z = atZ(j);
        const int ja = std::max(j - 1, 0), jb = std::min(j + 1, res - 1);
        const int spanZ = atZ(jb) - atZ(ja);
        for (int i = 0; i < res; ++i) {
            const size_t k = (size_t)j * res + i;
            const int h = mm[k];
            heights[k] = (float)h / 1000.0f;
            // How steep the ground is here, in thousandths of a tile a tile, as the range of a chunk's tile's corners is (steep ground is bare rock).
            // Taken over the far ground's cells it is smaller than the tiles' own, which are steeper on rough ground, so a little more is made of it:
            // that gives about as much bare rock as the chunks have.
            const int ia = std::max(i - 1, 0), ib = std::min(i + 1, res - 1);
            const int spanX = atX(ib) - atX(ia);
            const int slopeX = spanX > 0 ? (int)((int64_t)std::abs(mm[(size_t)j * res + ib] - mm[(size_t)j * res + ia]) / spanX) : 0;
            const int slopeZ = spanZ > 0 ? (int)((int64_t)std::abs(mm[(size_t)jb * res + i] - mm[(size_t)ja * res + i]) / spanZ) : 0;
            uint8_t veg = 0, px[3];
            const Biome b = biomeOf(s_, atX(i), z, h, (slopeX + slopeZ) * 7 / 5, veg);
            // The colors the chunks have for the ground (not the overview's, which has the water and the ground's tint in it: both are drawn over the far ground)
            biomeGroundColor(b, veg, (float)h / 1000.0f, px);
            rgb[k * 3] = px[0];
            rgb[k * 3 + 1] = px[1];
            rgb[k * 3 + 2] = px[2];
        }
    });
    return !stop.load();
}

bool WorldGenerator::farField(int res, std::vector<float>& heights, std::vector<uint8_t>& rgb, const std::atomic<bool>& stop) const {
    if (res < 2) return false;
    const auto at = [&](int i) { return (int)((int64_t)i * s_.size / (res - 1)); };
    return farFieldSampled(res, at, at, std::clamp((int)std::thread::hardware_concurrency() - 2, 0, 15), heights, rgb, stop);
}

bool WorldGenerator::farFieldWindow(int x0, int z0, int spacing, int res, std::vector<float>& heights, std::vector<uint8_t>& rgb,
                                    const std::atomic<bool>& stop) const {
    if (res < 2 || spacing < 1) return false;
    const auto atX = [&](int i) { return std::clamp(x0 + i * spacing, 0, s_.size); };
    const auto atZ = [&](int j) { return std::clamp(z0 + j * spacing, 0, s_.size); };
    // A window is remade while the game is played: it leaves most of the processor to the game
    return farFieldSampled(res, atX, atZ, std::clamp((int)std::thread::hardware_concurrency() / 2 - 1, 0, 7), heights, rgb, stop);
}

std::shared_ptr<const ChunkSource> generatedChunkSource(const WorldGenSettings& settings) {
    return std::make_shared<GeneratedSource>(settings);
}

std::string paintText(const std::vector<uint8_t>& paint) {
    // Runs of one kind, each "<kind>*<count>", joined by dots: one word, a few hundred bytes for a painted map
    std::string out;
    for (size_t i = 0; i < paint.size();) {
        size_t j = i;
        while (j < paint.size() && paint[j] == paint[i]) ++j;
        if (!out.empty()) out += '.';
        out += std::to_string((int)paint[i]) + "*" + std::to_string(j - i);
        i = j;
    }
    return out;
}

bool paintFromText(const std::string& text, std::vector<uint8_t>& out) {
    std::vector<uint8_t> paint;
    std::istringstream in(text);
    std::string run;
    while (std::getline(in, run, '.')) {
        const size_t star = run.find('*');
        if (star == std::string::npos) return false;
        const int kind = std::atoi(run.substr(0, star).c_str()), count = std::atoi(run.substr(star + 1).c_str());
        if (kind < 0 || kind >= (int)PaintKind::Count || count <= 0 || paint.size() + (size_t)count > (size_t)PAINT_CELLS * PAINT_CELLS) return false;
        paint.insert(paint.end(), (size_t)count, (uint8_t)kind);
    }
    if (paint.size() != (size_t)PAINT_CELLS * PAINT_CELLS) return false;
    // All of it None is no paint at all
    out = std::all_of(paint.begin(), paint.end(), [](uint8_t k) { return k == 0; }) ? std::vector<uint8_t>{} : paint;
    return true;
}

std::string safeFileName(const std::string& name) {
    std::string out;
    for (const char c : name) {
        // Bytes of a non-English letter (UTF-8, 0x80 and up) are kept, so names in other languages work; no ASCII punctuation
        const unsigned char u = static_cast<unsigned char>(c);
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_' || u >= 0x80;
        if (ok) out += c;
    }
    const size_t first = out.find_first_not_of(' ');
    if (first == std::string::npos) return "";
    return out.substr(first, out.find_last_not_of(' ') - first + 1);
}

std::string mapFilePath(const std::string& name) {
    return std::string(MAP_FOLDER) + "/" + name + ".map";
}

std::string mapFileText(const WorldGenSettings& s) {
    std::ostringstream out;
    out << "format 1\ngenerator " << WORLD_GEN_VERSION << "\nseed " << s.seed << "\nsize " << s.size << "\nland " << s.land
        << "\ncontinents " << s.continents << "\nwarp " << s.warp << "\nhills " << s.hills << "\nmountains " << s.mountains
        << "\nmoisture " << s.moisture << "\ntemperature " << s.temperature << "\nforests " << s.forests << "\n";
    if (s.style != (int)MapStyle::Overworld) out << "style " << mapStyleInfo(s.style).fileName << "\n";
    if (!s.paint.empty()) out << "paint " << paintText(s.paint) << "\n";
    const std::string theme = themeFileText(s.theme, s.themePreset);
    if (theme != std::string("theme ") + themePresets()[0].fileName + "\n") out << theme;
    return out.str();
}

bool sameGround(const WorldGenSettings& a, const WorldGenSettings& b) {
    // Give both the same theme, then what the file says of each is the same only if the rest of the recipe is
    WorldGenSettings alike = a;
    alike.theme = b.theme;
    alike.themePreset = b.themePreset;
    return mapFileText(alike) == mapFileText(b);
}

bool mapFromText(const std::string& text, WorldGenSettings& out, std::string& err) {
    WorldGenSettings s;
    std::istringstream in(text);
    std::string line;
    int format = 0, generator = 0;
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        std::string key;
        if (!(ls >> key) || key[0] == '#') continue;
        // A key this game doesn't know is skipped, so a newer file still opens as far as it can
        if (key == "format") ls >> format;
        else if (key == "generator") ls >> generator;
        else if (key == "seed") ls >> s.seed;
        else if (key == "size") ls >> s.size;
        else if (key == "land") ls >> s.land;
        else if (key == "continents") ls >> s.continents;
        else if (key == "warp") ls >> s.warp;
        else if (key == "hills") ls >> s.hills;
        else if (key == "mountains") ls >> s.mountains;
        else if (key == "moisture") ls >> s.moisture;
        else if (key == "temperature") ls >> s.temperature;
        else if (key == "forests") ls >> s.forests;
        else if (key == "paint") {
            std::string value;
            ls >> value;
            if (!paintFromText(value, s.paint)) { err = "its paint can't be read"; return false; }
        }
        else if (key == "style") {
            std::string name;
            ls >> name;
            for (int i = 0; i < (int)MapStyle::Count; ++i) {
                if (name == mapStyleInfo(i).fileName) s.style = i;
            }
        } else {
            std::string value;
            ls >> value;
            themeLineFromText(key, value, s.theme, s.themePreset);
        }
    }
    if (format != 1) { err = "not a version 1 map"; return false; }
    if (generator != WORLD_GEN_VERSION) { err = "made by generator " + std::to_string(generator) + ", which this game doesn't have"; return false; }
    if (s.size < 64 || s.size > WORLD_GEN_MAX_SIZE || s.size % CHUNK_TILES != 0) { err = "no valid size"; return false; }
    out = s;
    return true;
}

bool writeMapFile(const std::string& path, const WorldGenSettings& settings, std::string& err) {
    std::error_code ec;
    fs::create_directories(fs::u8path(path).parent_path(), ec);
    std::ofstream out(fs::u8path(path), std::ios::binary);
    out << mapFileText(settings);
    out.close();
    if (!out) { err = "could not write " + path; return false; }
    return true;
}

bool readMapFile(const std::string& path, WorldGenSettings& out, std::string& err) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    if (!in) { err = "could not read " + path; return false; }
    std::ostringstream all;
    all << in.rdbuf();
    return mapFromText(all.str(), out, err);
}

std::vector<std::string> listMapFiles() {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(fs::u8path(MAP_FOLDER), ec)) {
        if (entry.path().extension() == ".map") out.push_back(entry.path().stem().u8string());
    }
    std::sort(out.begin(), out.end());
    return out;
}
