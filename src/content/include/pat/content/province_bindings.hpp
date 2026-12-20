#pragma once

#include "pat/core/result.hpp"
#include "pat/data/content_loader.hpp"
#include "pat/mapdata/map_data.hpp"
#include "pat/sim/entity_ids.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace pat::content {

/// A stable key and its raster/palette id. Zero is water and has no definition.
struct ProvinceMapKey {
    std::uint16_t map_id = 0;
    std::string key;
};

/// A definition in ContentRegistry::ids(), not a sim::ProvinceId. The scenario creates World rows
/// and keeps the map -> World correspondence separately (E4-T10, owner decision #201).
struct ProvinceBinding {
    std::uint16_t map_id = 0;
    core::StringId definition_id;
    [[nodiscard]] bool operator==(const ProvinceBinding&) const = default;
};

using ProvinceBindingsResult = core::Result<std::vector<ProvinceBinding>, std::vector<data::LoadError>>;

/// Checks a bijection: every map key has exactly one province definition and vice versa. Input map
/// ids and keys must be nonzero/nonempty and unique. Returns bindings sorted by numeric map id,
/// independent of input order. The registry must come from a successful load.
[[nodiscard]] ProvinceBindingsResult bind_provinces(const data::ContentRegistry& registry,
                                                    std::span<const ProvinceMapKey> keys);

/// Adapter for an already decoded PMD1 map: its dense ids 1..N produce keys p0001..pNNNN.
/// Validates the table id ordering; geometry validation remains mapdata::validate_map's job.
/// No map, save format or World state is changed.
[[nodiscard]] ProvinceBindingsResult bind_pmd1_provinces(const data::ContentRegistry& registry,
                                                         const mapdata::MapData& map);

/// Binding of a scenario's province definitions to any map (#824).
/// - `keys` given (a PMD2 map, `keys[id - 1]` from mapdata::load_map_province_keys): province `id`
///   binds to the definition mapdata::province_content_id(key); a map province without a definition is
///   background outside the game (other polities, islands). Every definition must be on the map.
/// - `keys` empty (PMD1 or a generated map, which have no keys): map id i binds to the i-th definition
///   in id order, so the map must have exactly as many provinces as there are definitions.
[[nodiscard]] ProvinceBindingsResult bind_scenario_provinces(const data::ContentRegistry& registry,
                                                             const mapdata::MapData& map,
                                                             std::span<const std::string> keys);

using SuccessionProvinceBindingsResult =
    core::Result<std::vector<sim::ProvinceId>, std::vector<data::LoadError>>;

/// Binds the four holdings of the built-in dynasty scenario to a keyed PMD2 map.
/// Indexed by one-based map id, with invalid entries for water and all other provinces.
[[nodiscard]] SuccessionProvinceBindingsResult bind_succession_provinces(const mapdata::MapData& map,
                                                                         std::span<const std::string> keys);

}  // namespace pat::content
