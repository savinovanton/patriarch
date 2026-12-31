#include "event_changes.hpp"

#include "pat/sim/world.hpp"

#include <cstddef>

namespace pat::sim::religion {

void append_event_rows(std::vector<LogEntry>& out, const World& world, std::uint32_t cursor) {
    const auto& log = world.religion().log;
    auto first = log.size();
    while (first > 0 && log[first - 1].seq > cursor)
        --first;
    for (; first < log.size(); ++first) {
        const auto& row = log[first];
        switch (row.kind) {
            case LogKind::StanceApplied:
            case LogKind::PolicyChanged:
            case LogKind::AgendaChanged:
            case LogKind::HeadChanged:
            case LogKind::CouncilConvened:
            case LogKind::CouncilResolved:
            case LogKind::ShareBand:
            case LogKind::FavorBand:
            case LogKind::Metric:
                out.push_back(row);
                break;
            case LogKind::StanceStarted:
            case LogKind::StanceCancelled:
            case LogKind::Donation:
            case LogKind::AiStance:
                break;
        }
    }
}

ChurchMetrics church_metrics(const ChurchState& state) {
    return {state.authority_x100, state.unity_x100, state.dependence_x100, state.veto_heat_x100};
}

void append_metric_events(std::vector<LogEntry>& out,
                          const World& world,
                          const ChurchMetrics& previous,
                          const ReligionRules& rules) {
    const auto current = church_metrics(world.religion().church);
    for (std::size_t i = 0; i < current.size(); ++i) {
        if (metric_band(previous[i], rules) != metric_band(current[i], rules)) {
            // These are derived tick data. They never evict player-facing records from the saved log.
            out.push_back({0, world.today(), LogKind::Metric, 0, current[i], previous[i]});
        }
    }
}

}  // namespace pat::sim::religion
