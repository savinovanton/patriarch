#pragma once

#include "pat/sim/date.hpp"
#include "pat/sim/entity_ids.hpp"

#include <optional>
#include <string>

namespace pat::sim {
class World;
}

namespace pat::simcli {

struct AiReportFilter {
    std::optional<sim::DynastyId> house;
    std::optional<sim::Date> from;
    std::optional<sim::Date> to;
};

/// Saved DecisionLog only (docs/dev/ai-model.md sections 4.6 and 11); never evaluates decisions.
/// Date bounds are inclusive. Rows sort by date, house, then their original ring order.
/// The unfiltered text starts with saved lifetime totals when AI is enabled. CSV always includes
/// its stable header. Unknown codes retain their numbers.
[[nodiscard]] std::string ai_report(const sim::World& world, const AiReportFilter& filter, bool csv);

}  // namespace pat::simcli
