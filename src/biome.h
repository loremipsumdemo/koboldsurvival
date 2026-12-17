#pragma once
#include <cstdint>

enum class Biome : uint8_t {
    Grass, Sand, Forest, Desert, Snow, Rock,
    Water, Shelf,
    Beach, Silt, FrozenClay, Clay, Gravel, AridSoil,
    Scree, Floodplain, CliffRock,
    Road,   // a road: packed tan grass, never made by the generator (painted, or laid by test scenes)
    Count,
    None = 255
};
// Not a ground type: a tile with no ground at all, for test zones (zonedFlatSource), drawn black. Never painted or saved
constexpr uint8_t BIOME_VOID = 254;
