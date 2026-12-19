#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

constexpr int SURFACE_TILE_SIZE = 256;
constexpr std::size_t SURFACE_TILE_BYTES = (std::size_t)SURFACE_TILE_SIZE * SURFACE_TILE_SIZE * 4;

struct SurfaceTileSpec {
    uint32_t seed;
    int basePeriod;
    bool ridged;
    bool grass = false;   // short blades of grass in clumps over a soft soil, instead of noise (the ground's tile)
};

constexpr SurfaceTileSpec GROUND_TILE_SPEC{ 1234u, 12, false, true };
constexpr SurfaceTileSpec WATER_TILE_SPEC{ 777u, 6, false };

std::vector<uint8_t> surfaceTilePixels(const SurfaceTileSpec& spec);

// The ground is drawn from GROUND_LAYERS tiles of the same size, one texture with a layer each, and its shader picks one per
// spot by slow noise (patches, as a map made of several kinds of ground): layer 0 is the map's own grass tile (the terrain's
// surface().ground), and these are the others, made by the renderer from the map's seed and never saved.
constexpr int GROUND_LAYERS = 8;
enum GroundLayer {
    GroundGrass = 0, GroundLush = 1, GroundDry = 2, GroundDirt = 3,   // grass, lushest to barest (dirt is also all other ground's)
    GroundSand = 4, GroundSandCoarse = 5,                             // sand: wind ripples, and coarse sand with pebbles
    GroundSnow = 6, GroundSnowCrust = 7                               // snow: soft drifts, and wind-packed crust
};
std::vector<uint8_t> groundLayerPixels(GroundLayer layer, uint32_t seed);
// The same kind of tile, different for each world seed. Seed 0 gives the spec as it is.
SurfaceTileSpec seededSpec(SurfaceTileSpec spec, uint32_t worldSeed);

// A seamless picture of soft noise, SKY_NOISE_SIZE square, made when a map loads and never saved: red and green are the two
// layers of cloud, blue and alpha the slow changes across the ground and water (brightness and bumpiness)
constexpr int SKY_NOISE_SIZE = 256;
std::vector<uint8_t> skyNoisePixels(uint32_t worldSeed);
