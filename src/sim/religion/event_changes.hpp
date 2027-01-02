#pragma once

#include "pat/sim/religion/tables.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace pat::sim {
class World;

namespace religion {

inline constexpr std::int32_t kMiddleBand = 1;

[[nodiscard]] constexpr std::int32_t metric_band(std::int32_t value_x100, const ReligionRules& rules) {
    if (value_x100 < 100 * rules.favor_band_low)
        return 0;
    return value_x100 > 100 * rules.favor_band_high ? 2 : kMiddleBand;
}

/// Copy the new rows after one atomic operation, before another operation can wrap the 64-row log.
void append_event_rows(std::vector<LogEntry>& out, const World& world, std::uint32_t cursor);

/// Monthly policy and a Council can change several metrics at once, without an individual Delta order.
using ChurchMetrics = std::array<std::int32_t, 4>;
[[nodiscard]] ChurchMetrics church_metrics(const ChurchState& state);
void append_metric_events(std::vector<LogEntry>& out,
                          const World& world,
                          const ChurchMetrics& previous,
                          const ReligionRules& rules);

}  // namespace religion
}  // namespace pat::sim
