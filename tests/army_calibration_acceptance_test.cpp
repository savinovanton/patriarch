#include "pat/content/campaign.hpp"
#include "pat/content/graph_content.hpp"
#include "pat/content/load_errors.hpp"
#include "pat/sim/game/query.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string_view>
#include <utility>

#include "../src/content/campaign_army.hpp"
#include "army_calibration_metrics.hpp"

namespace {
std::uint64_t calibration_world_count() {
    const auto* value = std::getenv("PAT_ARMY_CALIBRATION_ACCEPTANCE");
    if (value && std::string_view(value) == "1")
        return 100;
    if (value && std::string_view(value) == "seed-1")
        return 1;
    return 0;
}
}  // namespace

TEST_CASE("army calibration acceptance: one hundred unplayed M1 twenty year war campaigns") {
    const auto world_count = calibration_world_count();
    if (world_count == 0)
        return;

    using namespace pat;
    const data::DirectorySource source(PATRIARCH_DATA_DIR);
    // Load the immutable graph once. Binding still uses each fresh campaign's own province IDs.
    const auto graph = content::load_province_graph_content(source, content::kM1GraphId);
    REQUIRE_MESSAGE(graph.has_value(), (graph ? "" : content::format_errors(graph.error())));

    // seed-1 reuses the unchanged first world; the original switch still covers all one hundred.
    for (std::uint64_t seed = 1; seed <= world_count; ++seed) {
        CAPTURE(seed);
        auto prepared = content::prepare_campaign(PATRIARCH_DATA_DIR, seed, std::nullopt, nullptr);
        REQUIRE_MESSAGE(prepared.has_value(), (prepared ? "" : prepared.error().message));
        auto& candidate = prepared.value();
        REQUIRE(candidate.definition);
        REQUIRE(candidate.commands.empty());
        REQUIRE_FALSE(sim::game::player_dynasty(candidate.world).valid());
        REQUIRE_FALSE(candidate.world.ai_enabled());
        REQUIRE_FALSE(candidate.world.army_enabled());

        auto bound = content::detail::prepare_campaign_army(
            candidate.world, *candidate.definition, sim::army::FrontState::War, graph.value());
        REQUIRE_MESSAGE(bound.has_value(), (bound ? "" : bound.error().message));
        candidate.session.army =
            std::make_shared<const content::detail::CampaignArmy>(std::move(bound).value());
        const auto military = candidate.session.army;
        REQUIRE(military->rules);
        REQUIRE(military->routes);
        auto simulation = content::assemble_session(candidate.session, std::move(candidate.world));
        REQUIRE(simulation.installed_rules().army == military->rules.get());
        REQUIRE(simulation.installed_rules().army_routes == military->routes.get());
        REQUIRE_FALSE(simulation.world().ai_enabled());
        REQUIRE_FALSE(sim::game::player_dynasty(simulation.world()).valid());
        const auto* front = simulation.world().find_front(sim::army::kNorthFront);
        REQUIRE(front);
        REQUIRE(front->state == sim::army::FrontState::War);

        const auto start = simulation.world().today();
        const auto finish = sim::date_plus_months(start, 20 * 12);
        REQUIRE(simulation.next_tick_date() == start);
        test::army::Calibration metrics(*military->rules, military->routes.get());
        metrics.initial(simulation.world());
        while (simulation.next_tick_date() < finish) {
            const auto first_entry = simulation.command_log().size();
            const auto& report = simulation.tick();
            CAPTURE(report.date.days());
            REQUIRE_FALSE(sim::game::player_dynasty(simulation.world()).valid());
            REQUIRE_FALSE(simulation.world().ai_enabled());
            metrics.day(simulation.world(), simulation.command_log().entries().subspan(first_entry));
        }
        // The opening date is processed by assemble_session. The next unprocessed game date
        // measures the complete half-open interval, including that opening date exactly once.
        REQUIRE(simulation.next_tick_date() == finish);
        REQUIRE(simulation.world().today() == finish - 1);
        const auto elapsed_days = simulation.next_tick_date() - start;
        REQUIRE(elapsed_days == finish - start);
        std::cout << metrics.line(seed) << " from=" << sim::to_string(start)
                  << " until_exclusive=" << sim::to_string(finish) << " elapsed_days=" << elapsed_days
                  << " calendar=Julian player=absent E17=disabled\n";
    }
}
