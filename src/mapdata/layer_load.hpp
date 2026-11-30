#pragma once

#include "pat/mapdata/physical_layer.hpp"
#include "pat/mapdata/province_layer.hpp"

#include <cstdint>
#include <filesystem>
#include <span>

// Private helpers of the map loading path (load_map_set): the coast key of the physical layer is
// hashed once while it is read and then handed to the province checks instead of being recomputed
// (FNV over the whole WBOD raster, Geo-18 #790).

namespace pat::mapdata::detail {

/// read_physical / read_physical_file that also return the coast key the reader computed and
/// checked against the header bind_key.
[[nodiscard]] core::Result<PhysicalLayer, core::Error> read_physical_keyed(
    std::span<const std::uint8_t> bytes, const PhysicalReadOptions& options, std::uint64_t& coast);
[[nodiscard]] core::Result<PhysicalLayer, core::Error> read_physical_file_keyed(
    const std::filesystem::path& path, const PhysicalReadOptions& options, std::uint64_t& coast);

/// validate_provinces with the coast key of `physical` already known.
[[nodiscard]] core::Result<void, core::Error> validate_provinces_keyed(const PhysicalLayer& physical,
                                                                       const ProvinceLayer& provinces,
                                                                       std::uint64_t coast,
                                                                       unsigned threads);

}  // namespace pat::mapdata::detail
