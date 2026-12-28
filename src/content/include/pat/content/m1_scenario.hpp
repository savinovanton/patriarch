#pragma once

#include "pat/content/m1_content.hpp"
#include "pat/content/m1_economy_content.hpp"
#include "pat/content/province_bindings.hpp"
#include "pat/core/result.hpp"
#include "pat/data/content_registry.hpp"
#include "pat/data/content_source.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/sim/demography.hpp"
#include "pat/sim/game/score.hpp"
#include "pat/sim/traits.hpp"
#include "pat/sim/world.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace pat::sim::events {
class EventSet;
}

namespace pat::content {

struct M1Definitions {
    data::ContentRegistry registry;
    std::vector<ProvinceBinding> bindings;
    // Indexed by raster id. Entry 0 is water.
    std::vector<std::string> province_names;
    loc::Localizer localizer;
    sim::DemographyRules demography;
    std::vector<HonorRank> honor_ranks;
    std::shared_ptr<const sim::TraitCatalog> traits;
    std::shared_ptr<const sim::economy::EconomyRules> economy_rules = {};
    std::shared_ptr<const M1EconomyContent> economy = {};
    /// Validated together with the definitions during dev hot reload.
    std::shared_ptr<const sim::events::EventSet> event_set = {};
    sim::game::GameRules game_rules = {};
};

struct M1Scenario {
    sim::World world;
    std::uint64_t replay_id;
    std::uint64_t content_hash;  // Simulation compatibility hash, excluding presentation-only ranks.
    // Both arrays use the raster id. Entry 0 is water.
    std::vector<sim::ProvinceId> map_to_world;
    std::vector<std::string> province_names;
    // World name ids refer to this registry's interner.
    data::ContentRegistry registry;
    sim::DemographyRules demography;
    std::vector<HonorRank> honor_ranks;
    std::shared_ptr<const sim::TraitCatalog> traits;
    std::shared_ptr<const sim::economy::EconomyRules> economy_rules = {};
    sim::game::GameRules game_rules = {};
};

/// Seed-specific state built without consuming the validated definitions or borrowing their storage.
struct M1World {
    sim::World world;
    std::uint64_t replay_id;
    std::uint64_t content_hash;
    std::vector<sim::ProvinceId> map_to_world;
};

/// Provinces of M1: the 324 provinces of Russia on 1 January 1703 (#824), data/provinces/m1.pd.
inline constexpr std::uint32_t kM1ProvinceCount = 324;

/// A generated stand-in for the 1703 map with one province per M1 definition (headless runs, tests and
/// the spike without --map): its map id i is the i-th province definition in id order.
[[nodiscard]] mapdata::GenParams m1_map_params();

/// Loads and validates M1 definitions and Russian labels against the map's provinces
/// (bind_scenario_provinces: `map_keys` of a PMD2 map, or none for a generated/PMD1 map).
/// The caller validates the geometry when preparing the map.
[[nodiscard]] core::Result<M1Definitions> load_m1_definitions(const data::ContentSource& source,
                                                              const mapdata::MapData& map,
                                                              std::span<const std::string> map_keys = {});

/// Reuses definitions loaded and localized by load_m1_definitions for this map and these keys.
/// Preserves load_m1_scenario's geometry validation and constructs a fresh World with the given seed.
[[nodiscard]] core::Result<M1World> build_m1_world(const M1Definitions& definitions,
                                                   const mapdata::MapData& map,
                                                   std::uint64_t seed,
                                                   std::span<const std::string> map_keys = {});

/// Loads the M1 definitions and Russian labels, validates a map without keys, then builds the initial
/// world. World provinces follow the definitions in id order whatever the map, so the real map and the
/// generated stand-in give the same world. Gameplay systems and historical scenario setup are
/// installed separately.
[[nodiscard]] core::Result<M1Scenario> load_m1_scenario(const std::filesystem::path& root,
                                                        const mapdata::MapData& map,
                                                        std::uint64_t seed,
                                                        std::span<const std::string> map_keys = {});

}  // namespace pat::content
