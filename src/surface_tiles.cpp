#include "surface_tiles.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr int   TILE = SURFACE_TILE_SIZE;
constexpr float SLOPE_SCALE = 24.0f;

uint32_t hashCell(uint32_t x, uint32_t y, uint32_t seed) {
    uint32_t h = x * 0x27d4eb2du + y * 0x165667b1u + seed * 0x9e3779b9u;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return h;
}

float lattice(int x, int y, uint32_t seed) {
    const uint32_t h = hashCell(static_cast<uint32_t>(x), static_cast<uint32_t>(y), seed);
    return static_cast<float>(h & 0xFFFFFFu) / 16777216.0f;
}

float periodicNoise(float u, float v, int period, uint32_t seed) {
    const float fx = u * static_cast<float>(period);
    const float fy = v * static_cast<float>(period);
    const float ix = std::floor(fx);
    const float iy = std::floor(fy);
    const float tx = fx - ix;
    const float ty = fy - iy;
    const float sx = tx * tx * (3.0f - 2.0f * tx);
    const float sy = ty * ty * (3.0f - 2.0f * ty);

    const int x0 = static_cast<int>(ix) % period;
    const int y0 = static_cast<int>(iy) % period;
    const int x1 = (x0 + 1) % period;
    const int y1 = (y0 + 1) % period;

    const float a = lattice(x0, y0, seed);
    const float b = lattice(x1, y0, seed);
    const float c = lattice(x0, y1, seed);
    const float d = lattice(x1, y1, seed);
    const float top = a + (b - a) * sx;
    const float bottom = c + (d - c) * sx;
    return top + (bottom - top) * sy;
}

// Gradient (Perlin) noise that repeats every period cells, so the picture tiles without a seam. About -0.7 to 0.7.
float periodicGradient(float u, float v, int period, uint32_t seed) {
    const float fx = u * static_cast<float>(period);
    const float fy = v * static_cast<float>(period);
    const float ix = std::floor(fx);
    const float iy = std::floor(fy);
    const float tx = fx - ix;
    const float ty = fy - iy;
    auto fade = [](float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); };
    const int x0 = ((static_cast<int>(ix) % period) + period) % period;
    const int y0 = ((static_cast<int>(iy) % period) + period) % period;
    const int x1 = (x0 + 1) % period;
    const int y1 = (y0 + 1) % period;
    auto corner = [&](int cx, int cy, float dx, float dy) {
        const float a = static_cast<float>(hashCell(static_cast<uint32_t>(cx), static_cast<uint32_t>(cy), seed) & 0xFFFFu) *
                        (6.2831853f / 65536.0f);
        return std::cos(a) * dx + std::sin(a) * dy;
    };
    const float a = corner(x0, y0, tx, ty);
    const float b = corner(x1, y0, tx - 1.0f, ty);
    const float c = corner(x0, y1, tx, ty - 1.0f);
    const float d = corner(x1, y1, tx - 1.0f, ty - 1.0f);
    const float sx = fade(tx), sy = fade(ty);
    const float top = a + (b - a) * sx;
    const float bottom = c + (d - c) * sx;
    return top + (bottom - top) * sy;
}

uint32_t mixSeed(uint32_t s) {
    s ^= s >> 16;
    s *= 0x7feb352du;
    s ^= s >> 15;
    s *= 0x846ca68bu;
    s ^= s >> 16;
    return s;
}

unsigned char encode(float v) {
    const long q = std::lround((v * 0.5f + 0.5f) * 255.0f);
    return static_cast<unsigned char>(std::clamp(q, 0L, 255L));
}
}

// How one kind of ground's tile is made: how many blades, how long and wide (pixels), how strongly the clumps decide where they
// grow (a blade is kept when a random number is under keepBase + keepClump * the clump noise), how rough the soil under them
// is, and how many pebbles lie in it
struct GrassLook {
    int blades;
    float lengthMin, lengthRange, widthMin, widthRange;
    float keepBase, keepClump;
    float soil;
    int pebbles;
};
constexpr GrassLook GRASS_LOOK{ 7600, 6.0f, 9.0f, 0.9f, 0.8f, 0.4f, 0.8f, 1.0f, 0 };
constexpr GrassLook LUSH_LOOK{ 11000, 9.0f, 12.0f, 1.0f, 0.9f, 0.35f, 0.9f, 1.0f, 0 };
constexpr GrassLook DRY_LOOK{ 4200, 5.0f, 6.0f, 0.8f, 0.6f, 0.2f, 0.9f, 1.3f, 60 };
constexpr GrassLook DIRT_LOOK{ 700, 3.0f, 5.0f, 0.7f, 0.5f, 0.05f, 0.9f, 1.7f, 280 };

// Grass: soft soil, then thousands of short tapered blades laid over it, thicker in clumps and thin in the gaps between them. Each
// blade is a stroke from its root to its tip, lying any way round (it is seen from above), a little bent, highest along its middle
// line and at its root. Pebbles, if any, are round bumps in the soil under the blades. Everything wraps round the tile's edges, so
// the tile still repeats without a seam.
std::vector<float> grassHeights(uint32_t seed, const GrassLook& look) {
    const std::size_t count = static_cast<std::size_t>(TILE) * TILE;
    std::vector<float> h(count);
    for (int y = 0; y < TILE; ++y) {
        for (int x = 0; x < TILE; ++x) {
            const float u = static_cast<float>(x) / TILE, v = static_cast<float>(y) / TILE;
            h[static_cast<std::size_t>(y) * TILE + x] = look.soil * (0.18f * periodicNoise(u, v, 24, seed + 7u) + 0.08f * periodicNoise(u, v, 64, seed + 8u));
        }
    }
    uint32_t state = mixSeed(seed ^ 0xA5A5u);
    auto next = [&]() {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>((state >> 8) & 0xFFFFu) / 65536.0f;
    };
    for (int p = 0; p < look.pebbles; ++p) {
        const float rx = next() * TILE, ry = next() * TILE;
        const float radius = 1.2f + next() * 2.6f;
        const float tall = 0.25f + 0.25f * next();
        const int reach = static_cast<int>(radius) + 1;
        for (int oy = -reach; oy <= reach; ++oy) {
            for (int ox = -reach; ox <= reach; ++ox) {
                const float d2 = (static_cast<float>(ox * ox + oy * oy)) / (radius * radius);
                if (d2 >= 1.0f) continue;
                const int xx = ((static_cast<int>(std::floor(rx)) + ox) % TILE + TILE) % TILE;
                const int yy = ((static_cast<int>(std::floor(ry)) + oy) % TILE + TILE) % TILE;
                float& cell = h[static_cast<std::size_t>(yy) * TILE + xx];
                cell = std::max(cell, tall + 0.2f * std::sqrt(1.0f - d2));
            }
        }
    }
    for (int b = 0; b < look.blades; ++b) {
        const float rx = next() * TILE, ry = next() * TILE;
        // Clumps: a blade is kept more often where the clump noise is high
        const float clump = periodicNoise(rx / TILE, ry / TILE, 6, seed + 3u) * 0.75f + periodicNoise(rx / TILE, ry / TILE, 14, seed + 4u) * 0.25f;
        if (next() > look.keepBase + look.keepClump * clump) continue;
        const float angle = next() * 6.2831853f;
        const float length = look.lengthMin + next() * look.lengthRange;
        const float width = look.widthMin + next() * look.widthRange;
        const float bend = (next() - 0.5f) * 0.9f;
        const float tall = 0.55f + 0.45f * next();
        const float ca = std::cos(angle), sa = std::sin(angle);
        const int reach = static_cast<int>(length + width + 2.0f);
        for (int oy = -reach; oy <= reach; ++oy) {
            for (int ox = -reach; ox <= reach; ++ox) {
                // Along the blade (0 at its root, 1 at its tip) and across it, bent sideways the further along it is
                const float px = static_cast<float>(ox), py = static_cast<float>(oy);
                const float along = (px * ca + py * sa) / length;
                if (along < 0.0f || along > 1.0f) continue;
                const float across = (-px * sa + py * ca) - bend * along * along * length * 0.5f;
                const float half = width * (1.0f - 0.85f * along);   // tapers to its tip
                const float d = std::fabs(across) / half;
                if (d >= 1.0f) continue;
                const float value = tall * (1.0f - 0.35f * along) * (1.0f - d * d);
                const int xx = ((static_cast<int>(std::floor(rx)) + ox) % TILE + TILE) % TILE;
                const int yy = ((static_cast<int>(std::floor(ry)) + oy) % TILE + TILE) % TILE;
                float& cell = h[static_cast<std::size_t>(yy) * TILE + xx];
                cell = std::max(cell, 0.2f + value);
            }
        }
    }
    return h;
}

// A height field as tile pixels: the slope as a normal in red, green and blue, and the height (scaled to 0 to 1) in alpha
std::vector<uint8_t> tilePixels(const std::vector<float>& height, float slope) {
    float lo = 1e9f, hi = -1e9f;
    for (const float s : height) {
        lo = std::min(lo, s);
        hi = std::max(hi, s);
    }
    const float range = std::max(hi - lo, 1e-5f);
    auto at = [&](int x, int y) {
        const int xx = (x + TILE) % TILE;
        const int yy = (y + TILE) % TILE;
        return (height[static_cast<std::size_t>(yy) * TILE + xx] - lo) / range;
    };
    std::vector<uint8_t> pixels(height.size() * 4);
    for (int y = 0; y < TILE; ++y) {
        for (int x = 0; x < TILE; ++x) {
            const float dx = (at(x + 1, y) - at(x - 1, y)) * slope;
            const float dy = (at(x, y + 1) - at(x, y - 1)) * slope;
            const float len = std::sqrt(dx * dx + dy * dy + 1.0f);
            uint8_t* p = &pixels[(static_cast<std::size_t>(y) * TILE + x) * 4];
            p[0] = encode(-dx / len);
            p[1] = encode(-dy / len);
            p[2] = encode(1.0f / len);
            p[3] = static_cast<uint8_t>(std::lround(at(x, y) * 255.0f));
        }
    }
    return pixels;
}

// Blades have steep sides a pixel or two wide: their slopes are taken more gently than the soft noise's
constexpr float GRASS_SLOPE = SLOPE_SCALE * 0.22f;

// Fine grit: a little random height on every pixel
void addGrit(std::vector<float>& h, uint32_t seed, float amount) {
    for (int y = 0; y < TILE; ++y) {
        for (int x = 0; x < TILE; ++x) {
            h[static_cast<std::size_t>(y) * TILE + x] += amount * lattice(x, y, seed);
        }
    }
}

// Round pebbles laid in, the taller winning
void addPebbles(std::vector<float>& h, uint32_t seed, int count, float rMin, float rRange, float tall) {
    uint32_t state = mixSeed(seed ^ 0x9E3Bu);
    auto next = [&]() {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>((state >> 8) & 0xFFFFu) / 65536.0f;
    };
    for (int p = 0; p < count; ++p) {
        const float rx = next() * TILE, ry = next() * TILE;
        const float radius = rMin + next() * rRange;
        const float top = tall * (0.6f + 0.4f * next());
        const int reach = static_cast<int>(radius) + 1;
        for (int oy = -reach; oy <= reach; ++oy) {
            for (int ox = -reach; ox <= reach; ++ox) {
                const float d2 = static_cast<float>(ox * ox + oy * oy) / (radius * radius);
                if (d2 >= 1.0f) continue;
                const int xx = ((static_cast<int>(std::floor(rx)) + ox) % TILE + TILE) % TILE;
                const int yy = ((static_cast<int>(std::floor(ry)) + oy) % TILE + TILE) % TILE;
                float& cell = h[static_cast<std::size_t>(yy) * TILE + xx];
                cell = std::max(cell, top * std::sqrt(1.0f - d2));
            }
        }
    }
}

// Ripples the wind leaves in sand (or ridges in packed snow): waves along a direction that fits the tile a whole number of times
// (kx, ky), bent by noise so they wander, with a gentle back and a steeper face
std::vector<float> rippleHeights(uint32_t seed, int kx, int ky, float bendBy, float sharp) {
    std::vector<float> h(static_cast<std::size_t>(TILE) * TILE);
    for (int y = 0; y < TILE; ++y) {
        for (int x = 0; x < TILE; ++x) {
            const float u = static_cast<float>(x) / TILE, v = static_cast<float>(y) / TILE;
            const float bend = bendBy * (periodicNoise(u, v, 4, seed + 1u) - 0.5f) + 0.4f * bendBy * (periodicNoise(u, v, 9, seed + 2u) - 0.5f);
            const float phase = static_cast<float>(kx) * u + static_cast<float>(ky) * v + bend;
            const float f = phase - std::floor(phase);
            const float wave = f < sharp ? f / sharp : (1.0f - f) / (1.0f - sharp);   // up slowly, down fast
            const float strength = 0.6f + 0.4f * periodicNoise(u, v, 6, seed + 3u);
            h[static_cast<std::size_t>(y) * TILE + x] = wave * wave * (3.0f - 2.0f * wave) * strength;
        }
    }
    return h;
}

// Soft lumps at a few sizes (drifts of snow)
std::vector<float> lumpHeights(uint32_t seed) {
    std::vector<float> h(static_cast<std::size_t>(TILE) * TILE);
    for (int y = 0; y < TILE; ++y) {
        for (int x = 0; x < TILE; ++x) {
            const float u = static_cast<float>(x) / TILE, v = static_cast<float>(y) / TILE;
            h[static_cast<std::size_t>(y) * TILE + x] = 0.55f * periodicNoise(u, v, 5, seed) + 0.3f * periodicNoise(u, v, 12, seed + 1u) +
                                                       0.15f * periodicNoise(u, v, 32, seed + 2u);
        }
    }
    return h;
}

std::vector<uint8_t> groundLayerPixels(GroundLayer layer, uint32_t seed) {
    const uint32_t s = mixSeed(seed ^ (0x51ED27u * static_cast<uint32_t>(layer + 1)));
    switch (layer) {
        case GroundSand: {
            std::vector<float> h = rippleHeights(s, 9, 4, 2.2f, 0.7f);
            addGrit(h, s + 5u, 0.12f);
            addPebbles(h, s + 6u, 14, 0.8f, 1.2f, 0.9f);
            return tilePixels(h, SLOPE_SCALE * 0.22f);
        }
        case GroundSandCoarse: {
            std::vector<float> h(static_cast<std::size_t>(TILE) * TILE);
            for (int y = 0; y < TILE; ++y) {
                for (int x = 0; x < TILE; ++x) {
                    const float u = static_cast<float>(x) / TILE, v = static_cast<float>(y) / TILE;
                    h[static_cast<std::size_t>(y) * TILE + x] = 0.25f * periodicNoise(u, v, 10, s) + 0.1f * periodicNoise(u, v, 40, s + 1u);
                }
            }
            addGrit(h, s + 5u, 0.18f);
            addPebbles(h, s + 6u, 420, 0.7f, 1.6f, 0.8f);
            addPebbles(h, s + 7u, 26, 2.0f, 2.5f, 1.0f);
            return tilePixels(h, SLOPE_SCALE * 0.3f);
        }
        case GroundSnow: {
            std::vector<float> h = lumpHeights(s);
            addGrit(h, s + 5u, 0.035f);   // the sparkle: tiny facets that catch the sun
            return tilePixels(h, SLOPE_SCALE * 0.45f);
        }
        case GroundSnowCrust: {
            std::vector<float> h = rippleHeights(s, 3, 7, 3.0f, 0.82f);
            const std::vector<float> lumps = lumpHeights(s + 9u);
            for (std::size_t i = 0; i < h.size(); ++i) h[i] = 0.6f * h[i] + 0.4f * lumps[i];
            addGrit(h, s + 5u, 0.05f);
            return tilePixels(h, SLOPE_SCALE * 0.4f);
        }
        default: {
            const GrassLook& look = layer == GroundLush ? LUSH_LOOK : layer == GroundDry ? DRY_LOOK : layer == GroundDirt ? DIRT_LOOK : GRASS_LOOK;
            return tilePixels(grassHeights(s, look), GRASS_SLOPE);
        }
    }
}

std::vector<uint8_t> surfaceTilePixels(const SurfaceTileSpec& spec) {
    const std::size_t count = static_cast<std::size_t>(TILE) * TILE;
    if (spec.grass) return tilePixels(grassHeights(spec.seed, GRASS_LOOK), GRASS_SLOPE);

    const bool ridged = spec.ridged;
    auto octave = [ridged](float u, float v, int period, uint32_t s) {
        const float n = periodicNoise(u, v, period, s);
        return ridged ? 1.0f - std::fabs(2.0f * n - 1.0f) : n;
    };

    std::vector<float> height(count);
    float lo = 1e9f;
    float hi = -1e9f;
    for (int y = 0; y < TILE; ++y) {
        for (int x = 0; x < TILE; ++x) {
            const float u = static_cast<float>(x) / TILE;
            const float v = static_cast<float>(y) / TILE;
            const int base = spec.basePeriod;
            float s = 0.5f * octave(u, v, base, spec.seed)
                    + 0.3f * octave(u, v, base * 2, spec.seed + 1u)
                    + 0.2f * octave(u, v, base * 4, spec.seed + 2u);
            if (ridged) s *= s;
            height[static_cast<std::size_t>(y) * TILE + x] = s;
            lo = std::min(lo, s);
            hi = std::max(hi, s);
        }
    }
    const float range = std::max(hi - lo, 1e-5f);

    auto at = [&](int x, int y) {
        const int xx = (x + TILE) % TILE;
        const int yy = (y + TILE) % TILE;
        return (height[static_cast<std::size_t>(yy) * TILE + xx] - lo) / range;
    };

    std::vector<uint8_t> pixels(count * 4);
    for (int y = 0; y < TILE; ++y) {
        for (int x = 0; x < TILE; ++x) {
            const float dx = (at(x + 1, y) - at(x - 1, y)) * SLOPE_SCALE;
            const float dy = (at(x, y + 1) - at(x, y - 1)) * SLOPE_SCALE;
            const float len = std::sqrt(dx * dx + dy * dy + 1.0f);

            uint8_t* p = &pixels[(static_cast<std::size_t>(y) * TILE + x) * 4];
            p[0] = encode(-dx / len);
            p[1] = encode(-dy / len);
            p[2] = encode(1.0f / len);
            p[3] = static_cast<uint8_t>(std::lround(at(x, y) * 255.0f));
        }
    }
    return pixels;
}

SurfaceTileSpec seededSpec(SurfaceTileSpec spec, uint32_t worldSeed) {
    if (worldSeed != 0) spec.seed ^= mixSeed(worldSeed);
    return spec;
}

std::vector<uint8_t> skyNoisePixels(uint32_t worldSeed) {
    constexpr int N = SKY_NOISE_SIZE;
    const uint32_t seed = mixSeed(worldSeed ^ 0x5bd1e995u);
    struct Channel {
        int basePeriod;
        int octaves;
        uint32_t salt;
    };
    // Clouds get more octaves for ragged edges; the ground's slow changes need few
    const Channel channels[4] = { { 4, 6, 11u }, { 3, 6, 23u }, { 2, 4, 37u }, { 5, 4, 41u } };
    std::vector<uint8_t> pixels(static_cast<std::size_t>(N) * N * 4);
    std::vector<float> value(static_cast<std::size_t>(N) * N);
    for (int c = 0; c < 4; ++c) {
        const Channel& ch = channels[c];
        float lo = 1e9f, hi = -1e9f;
        for (int y = 0; y < N; ++y) {
            for (int x = 0; x < N; ++x) {
                const float u = static_cast<float>(x) / N, v = static_cast<float>(y) / N;
                float sum = 0.0f, weight = 1.0f;
                int period = ch.basePeriod;
                for (int o = 0; o < ch.octaves; ++o) {
                    sum += weight * periodicGradient(u, v, period, seed + ch.salt + static_cast<uint32_t>(o) * 101u);
                    weight *= 0.5f;
                    period *= 2;
                }
                value[static_cast<std::size_t>(y) * N + x] = sum;
                lo = std::min(lo, sum);
                hi = std::max(hi, sum);
            }
        }
        const float range = std::max(hi - lo, 1e-5f);
        for (std::size_t i = 0; i < value.size(); ++i) {
            pixels[i * 4 + static_cast<std::size_t>(c)] = static_cast<uint8_t>(std::lround((value[i] - lo) / range * 255.0f));
        }
    }
    return pixels;
}

