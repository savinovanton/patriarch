#pragma once

#include "pat/sim/army/province_graph.hpp"
#include "pat/sim/army/tables.hpp"
#include "pat/sim/economy/breakdown.hpp"

namespace pat::sim::army {

namespace march_term {
inline constexpr std::uint16_t kTotal = 18200;
inline constexpr std::uint16_t kLength = 18201;
inline constexpr std::uint16_t kSpeed = 18202;
inline constexpr std::uint16_t kTerrain = 18203;
inline constexpr std::uint16_t kSeason = 18204;
inline constexpr std::uint16_t kRoad = 18205;
inline constexpr std::uint16_t kRounding = 18206;
}  // namespace march_term

/// Slowest branch meeting the exact share threshold (ties use Branch order).
/// Empty compositions use Infantry; if no branch meets the configured threshold,
/// the slowest present branch is used. No absent branch limits a nonempty army.
[[nodiscard]] Branch limiting_branch(const ArmyRules&, const Composition&) noexcept;

/// MIL-A1: destination terrain and departure month, using the canonical edge_days formula.
/// Breakdown values are whole days (Unit::Score): length is the baseline time at 1 km/day,
/// followed by deltas of truncated travel times at each actual velocity, then final rounding.
/// The speed node's factor is speed_kmd * 1000; limiting_branch identifies its branch.
[[nodiscard]] EdgeTime march_time(const ArmyRules&,
                                  const Composition&,
                                  const GraphEdge&,
                                  Terrain destination,
                                  Date departure,
                                  economy::Breakdown* out = nullptr);

}  // namespace pat::sim::army
