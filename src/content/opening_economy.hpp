#pragma once

#include "pat/content/m1_economy_content.hpp"
#include "pat/content/province_bindings.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/world.hpp"

#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pat::content::detail {

struct ProvinceSeed {
    std::string key;
    core::StringId name;
    sim::economy::ProvinceKind kind;
    std::string owner;
};

using OpeningDynasties = std::map<std::string, sim::DynastyId, std::less<>>;
using OpeningProvinces = std::map<std::string, sim::ProvinceId, std::less<>>;

/// Resolve the raster after world allocation. Water and territory outside the scenario keep invalid ids.
[[nodiscard]] core::Result<std::vector<sim::ProvinceId>>
opening_map_to_world(const data::ContentRegistry& registry,
                     std::span<const ProvinceBinding> bindings,
                     const OpeningProvinces& ids,
                     std::size_t map_provinces);

[[nodiscard]] core::Result<std::vector<std::string>>
opening_province_names(const data::ContentRegistry& registry,
                       std::span<const ProvinceBinding> bindings,
                       const loc::Localizer& localizer,
                       std::size_t map_provinces);

/// Province definitions in id order, independent of the map.
core::Result<std::vector<ProvinceSeed>> opening_provinces(const data::ContentRegistry& registry);

/// Lint and live opening use identical resolution for separate and shared Crown accounts.
[[nodiscard]] core::Result<sim::DynastyId> opening_crown_account(const OpeningDynasties& dynasties,
                                                                 const sim::economy::EconomyRules& rules,
                                                                 std::string_view crown);
[[nodiscard]] core::Result<sim::DynastyId> opening_treasury_owner(const OpeningDynasties& dynasties,
                                                                  const M1EconomyContent& economy,
                                                                  sim::DynastyId crown_dynasty,
                                                                  std::string_view key);

/// Allocate the same stable province ids for full scenarios and rosters without production or trade.
core::Result<OpeningProvinces> install_opening_provinces(sim::World& world,
                                                         const OpeningDynasties& dynasties,
                                                         std::span<const ProvinceSeed> provinces,
                                                         std::span<const HoldingDef> overrides = {});

/// The caller configures economy mode and hash and creates dynasties before adding province rows.
core::Result<OpeningProvinces> install_opening_economy(sim::World& world,
                                                       const OpeningDynasties& dynasties,
                                                       std::span<const ProvinceSeed> provinces,
                                                       const sim::economy::EconomyRules& rules,
                                                       const M1EconomyContent& economy);

}  // namespace pat::content::detail
