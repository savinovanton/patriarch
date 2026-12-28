#include "campaign_statistics.hpp"

#include "pat/sim/simulation.hpp"

#include <format>
#include <ostream>

#include "house_statistics.hpp"

namespace pat::tools {

bool report_campaign_statistics(sim::Simulation& simulation,
                                sim::Date start,
                                int years,
                                std::uint64_t seed,
                                std::uint64_t content_hash,
                                std::ostream& out) {
    // launch_campaign processes the start date for a player. An unbound observer
    // starts in assemble_session with the same opening date still to be processed.
    if (simulation.next_tick_date() == start)
        (void)simulation.tick();
    if (years <= 0 || simulation.world().today() != start)
        return false;
    const auto finish = sim::anniversary_in_year(start, start.year() + years);
    CrisisSample sample;
    HouseSample house(simulation.world());
    std::size_t cursor = 0;
    for (int day = 0; day <= finish - start; ++day) {
        if (day > 0 && simulation.tick().date != start + day)
            return false;
        const auto entries = simulation.command_log().entries();
        if (entries.size() < cursor)
            return false;
        sample.observe_commands(entries.subspan(cursor));
        cursor = entries.size();
        if (!sample.observe(simulation.world().crisis(), day) ||
            (house.house.valid() && !house.observe(simulation.world())))
            return false;
    }
    const auto& realm = simulation.world().crisis().realm;
    const auto& phases = sample.phase_days;
    out << std::format(R"(campaign_stats {{"seed":{},"content":"{:016x}","start":{},"years":{},"days":{},)"
                       R"("phase_days":[{},{},{},{}],"first_plots":{},"first_window":{},)"
                       R"("vacant_days":{},"occupied_window_days":{},"plots":{},"reports":{},)"
                       R"("attempts":{},"success":{},"partial":{},"failed":{},"exposed":{},)"
                       R"("low":{},"high":{},"zero":[{},{},{}],"full":[{},{},{}]}})",
                       seed,
                       content_hash,
                       start.year(),
                       years,
                       finish - start,
                       phases[0],
                       phases[1],
                       phases[2],
                       phases[3],
                       sample.first_plots,
                       sample.first_window,
                       sample.vacant_days,
                       sample.occupied_window_days,
                       realm.next_plot_id - 1,
                       realm.next_denunciation_id - 1,
                       sample.attempts,
                       sample.success,
                       sample.partial,
                       sample.failed,
                       sample.exposed,
                       sample.low,
                       sample.high,
                       sample.zero.days,
                       sample.zero.longest,
                       sample.zero.tail,
                       sample.full.days,
                       sample.full.longest,
                       sample.full.tail)
        << '\n';
    if (house.house.valid()) {
        if (house.annual.size() != static_cast<std::size_t>(years) + 1)
            return false;
        out << R"(campaign_house {"first_wedding":)" << house.first_wedding << R"(,"extinct":)"
            << house.extinct << R"(,"annual":[)";
        const char* separator = "";
        for (const auto& year : house.annual) {
            out << separator
                << std::format("[{},{},{},{}]", year.day, year.members, year.honor, year.treasury);
            separator = ",";
        }
        out << "]}\n";
    }
    return static_cast<bool>(out);
}

}  // namespace pat::tools
