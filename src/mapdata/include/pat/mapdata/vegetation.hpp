#pragma once

#include "pat/mapdata/map_data.hpp"

#include <cstdint>
#include <span>

// Vegetation densities (E5-A7, ADR-0007 section 3.7): how they are made. The layer itself
// (VegetationLayer) lives in map_data.hpp, its chunks in nature_layer.hpp.
//
//   - generate_vegetation: procedural densities for the test map and for maps without land-cover data,
//     from the surface material, elevation, slope, the row (north is cold) and noise;
//   - vegetation_from_planes: real densities from the stage-1 file vegetation.u8 (land-cover fractions
//     per pixel, tools/geo/stage1.py), pooled into cells.
//
// Offline tooling like map_gen: floating point and threads are allowed; the result is the same for the
// same input whatever the number of threads.

namespace pat::mapdata {

struct VegetationParams {
    std::uint8_t shift = 1;  ///< Cell = 2^shift x 2^shift pixels (0..3); see kDefaultVegetationShift.
    std::uint64_t seed = 1;  ///< Seed of the patch noise.
    unsigned threads = 0;    ///< 0 = hardware concurrency.
};

/// Procedural densities of a map (any MapData with heights, materials and the water rule of the map).
/// Water pixels are 0; per pixel the densities add up to at most 255, so do the cells.
[[nodiscard]] VegetationLayer generate_vegetation(const MapData& map, const VegetationParams& params = {});

/// Pools per-pixel densities into cells: `planes` holds kVegetationCount planes of width x height
/// bytes one after another (the order of the Vegetation enum), `land` one byte per pixel (0 = water).
/// Water pixels count as 0; a pixel whose densities add up to more than 255 is scaled down first; a
/// cell is floor(sum / pixels of the cell). Sizes must match (checked by the caller).
[[nodiscard]] VegetationLayer vegetation_from_planes(std::uint32_t width,
                                                     std::uint32_t height,
                                                     std::span<const std::uint8_t> planes,
                                                     std::span<const std::uint8_t> land,
                                                     std::uint8_t shift,
                                                     unsigned threads = 0);

}  // namespace pat::mapdata
