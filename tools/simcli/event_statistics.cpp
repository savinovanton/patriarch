#include "event_statistics.hpp"

#include "pat/sim/events/dispatch.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdio>
#include <format>
#include <limits>
#include <string_view>
#include <vector>

namespace pat::tools {
namespace {

using namespace sim;
using namespace sim::events;

constexpr std::size_t outcome(HistoryOutcome value) {
    return static_cast<std::size_t>(value);
}

std::uint64_t firings(const OutcomeCounts& counts) {
    return counts[outcome(HistoryOutcome::Fired)] + counts[outcome(HistoryOutcome::Demoted)];
}

bool observe_history(const State& state, std::uint32_t& next, EventSample& sample) {
    const auto target = state.meta.next_history_seq;
    if (target == next) {
        return target != std::numeric_limits<std::uint32_t>::max();
    }
    const auto first = std::ranges::lower_bound(state.history, next, {}, &HistoryEntry::seq);
    for (auto entry = first; entry != state.history.end(); ++entry) {
        if (entry->seq != next || next == std::numeric_limits<std::uint32_t>::max()) {
            return false;
        }
        ++sample.events[entry->event_key][outcome(entry->outcome)];
        ++next;
    }
    return next == target && target != std::numeric_limits<std::uint32_t>::max();
}

void print(const std::string& line) {
    std::fputs(line.c_str(), stdout);
}

void print_player(std::span<const EventSample> samples, const std::string& player) {
    print(std::format("\n### Scripted player: {}\n\n"
                      "| Seed | Days | Offered | With 2+ choices | Critical | Meaningful/month | Cadence |\n"
                      "|---:|---:|---:|---:|---:|---:|---|\n",
                      player));
    for (const EventSample& sample : samples) {
        ModalCounts total;
        for (const auto& [month, counts] : sample.months) {
            (void)month;
            total.offered += counts.offered;
            total.meaningful += counts.meaningful;
            total.critical += counts.critical;
        }
        // Q11.2 translates to one meaningful decision every 14–28 game days. No rounding at the bounds.
        const std::string_view cadence =
            total.meaningful * 28U < static_cast<std::uint64_t>(sample.days)   ? "below target"
            : total.meaningful * 14U > static_cast<std::uint64_t>(sample.days) ? "above target"
                                                                               : "in target";
        print(std::format("| {} | {} | {} | {} | {} | {:.2f} | {} |\n",
                          sample.seed,
                          sample.days,
                          total.offered,
                          total.meaningful,
                          total.critical,
                          static_cast<double>(total.meaningful) * (365.25 / 12.0) / sample.days,
                          cadence));
    }
    print("\nNonzero calendar months (zero months still count in the cadence):\n\n"
          "| Seed | Month | Offered | With 2+ choices | Critical |\n"
          "|---:|---|---:|---:|---:|\n");
    for (const EventSample& sample : samples) {
        for (const auto& [month, counts] : sample.months) {
            print(std::format("| {} | {:04}-{:02} | {} | {} | {} |\n",
                              sample.seed,
                              month.first,
                              month.second,
                              counts.offered,
                              counts.meaningful,
                              counts.critical));
        }
    }
}

}  // namespace

core::Result<EventSample>
observe_events(Simulation& simulation, int years, std::uint64_t seed, DynastyId player) {
    using Result = core::Result<EventSample>;
    EventSample sample;
    sample.seed = seed;
    const Date start = simulation.world().today();
    const Date last = anniversary_in_year(start, start.year() + years);
    sample.days = last - start;
    std::uint32_t next = simulation.world().event_state().meta.next_history_seq;
    bool answer_submitted = false;
    while (simulation.world().today() < last) {
        const auto& tick = simulation.tick();
        if (answer_submitted &&
            (tick.external_commands.applied != 1 || tick.external_commands.rejected != 0)) {
            return Result::err({1, "scripted player answer was rejected"});
        }
        const World& world = simulation.world();
        if (!observe_history(world.event_state(), next, sample)) {
            return Result::err({1,
                                std::format("event history sequence gap or exhausted counter at tick {}; "
                                            "statistics would be incomplete",
                                            simulation.tick_count())});
        }
        answer_submitted = false;
        if (!player.valid() || world.event_state().queue.empty()) {
            continue;
        }
        const auto queue = player_queue(world, player);
        if (queue.empty()) {
            continue;
        }
        const Instance* row = world.find_event_instance(queue.front());
        if (row == nullptr || row->avail_mask == 0) {
            return Result::err({1, "scripted player queue returned no valid option"});
        }
        const auto date = world.today().ymd();
        auto& counts = sample.months[{date.year, date.month}];
        ++counts.offered;
        counts.meaningful += std::popcount(row->avail_mask) >= 2 ? 1U : 0U;
        const EventDef* event = simulation.event_set()->find(row->event_key);
        if (event != nullptr && event->urgency == Urgency::Critical) {
            ++counts.critical;
        }
        if (world.today() < last) {
            const auto option = static_cast<std::uint8_t>(std::countr_zero(row->avail_mask));
            if (!simulation.submit(Command{player, cmd::ChooseEventOption{row->instance, option}})) {
                return Result::err({1, "scripted player could not submit an answer"});
            }
            answer_submitted = true;
        }
    }
    return Result::ok(std::move(sample));
}

void print_event_statistics(const EventSet& events,
                            std::span<const EventSample> samples,
                            int years,
                            std::uint64_t spam_per_century,
                            const std::string& player,
                            const std::string& roster) {
    print(std::format("## Event statistics: {} sample(s), {} game year(s) each, first seed {}, "
                      "set {:016x}, spam threshold > {}/century\n\n",
                      samples.size(),
                      years,
                      samples.front().seed,
                      events.hash(),
                      spam_per_century));
    print(roster.empty() ? "World: legacy M1 (no roster)\n\n"
                         : std::format("World: roster-only {} (no map/economy)\n\n", roster));
    if (!player.empty()) {
        print_player(samples, player);
        return;
    }
    print("| Event | Fired total | Mean/100y | Median/100y | P95/100y | Demoted | Aborted | Chain depth | "
          "Rejected effect | Cancelled | Disabled | State full | Flag |\n"
          "|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|\n");
    for (const EventDef& event : events.events) {
        std::vector<std::uint64_t> data;
        data.reserve(samples.size());
        OutcomeCounts total{};
        for (const EventSample& sample : samples) {
            const auto it = sample.events.find(event.key);
            const OutcomeCounts counts = it == sample.events.end() ? OutcomeCounts{} : it->second;
            data.push_back(firings(counts));
            for (std::size_t i = 0; i < total.size(); ++i) {
                total[i] += counts[i];
            }
        }
        std::ranges::sort(data);
        const auto size = data.size();
        const double scale = 100.0 / years;
        const double mean = static_cast<double>(firings(total)) / static_cast<double>(size) * scale;
        const double median =
            (static_cast<double>(data[(size - 1) / 2]) + static_cast<double>(data[size / 2])) * (scale / 2.0);
        const double p95 = static_cast<double>(data[(95 * size + 99) / 100 - 1]) * scale;
        const std::string_view flag = firings(total) == 0                           ? "dead in sample"
                                      : p95 > static_cast<double>(spam_per_century) ? "spam"
                                                                                    : "";
        print(std::format("| {} | {} | {:.2f} | {:.2f} | {:.2f} | {} | {} | {} | {} | {} | {} | {} | {} |\n",
                          event.id,
                          firings(total),
                          mean,
                          median,
                          p95,
                          total[outcome(HistoryOutcome::Demoted)],
                          total[outcome(HistoryOutcome::Aborted)],
                          total[outcome(HistoryOutcome::ChainDepthExceeded)],
                          total[outcome(HistoryOutcome::EffectRejected)],
                          total[outcome(HistoryOutcome::Cancelled)],
                          total[outcome(HistoryOutcome::Disabled)],
                          total[outcome(HistoryOutcome::StateFull)],
                          flag));
    }
}

}  // namespace pat::tools
