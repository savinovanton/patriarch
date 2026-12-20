#pragma once

#include "pat/sim/entity_ids.hpp"
#include "pat/ui/house_standing.hpp"

#include <cstdint>
#include <string_view>

namespace pat::loc {
class Localizer;
}

namespace pat::sim {
class World;
struct MarriageRules;
}  // namespace pat::sim

namespace pat::game {

[[nodiscard]] std::string_view honor_rank_key(const sim::MarriageRules& marriage,
                                              std::int32_t honor) noexcept;

/// Read-only current standing and retained history for a house in dynasty mode.
[[nodiscard]] ui::HouseStanding house_standing(const loc::Localizer& loc,
                                               const sim::World& world,
                                               sim::DynastyId dynasty,
                                               const sim::MarriageRules* marriage = nullptr);

}  // namespace pat::game
