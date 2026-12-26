// E8-T24 pins the negotiated marriages and succession systems with the accepted E7-T19 tables.
#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/sim/family_systems.hpp"
#include "pat/sim/kinship.hpp"
#include "pat/sim/marriage_matchmaker.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

namespace content = pat::content;
namespace sim = pat::sim;

}  // namespace

TEST_CASE("golden dynasty.v1: seeded history with negotiations and succession matches the accepted hash") {
    const auto path = std::filesystem::path(PATRIARCH_TEST_DATA_DIR) / "dynasty_v1_golden.txt";
    std::ifstream input(path);
    std::uint64_t seed = 0;
    int days = 0;
    std::uint64_t expected = 0;
    REQUIRE(static_cast<bool>(input >> seed >> days >> std::hex >> expected));
    REQUIRE(days > 0);

    auto history = content::assemble_session(content::SessionContent::dynasty_v1(),
                                             content::make_dynasty_scenario(seed));
    REQUIRE(history.world().check_invariants().empty());
    history.run_days(days);
    CHECK(history.world().check_invariants().empty());
    CHECK(history.world().compute_hash().total == expected);
}

TEST_CASE("dynasty.v1 DYN-A1: the founding house has births over five years") {
    const auto session = content::SessionContent::dynasty_v1();
    std::uint64_t within_range = 0;
    constexpr std::uint64_t kSeeds = 5;
    for (std::uint64_t seed = 1; seed <= kSeeds; ++seed) {
        CAPTURE(seed);
        auto world = content::make_dynasty_scenario(seed);
        const auto day = world.today();
        REQUIRE(world.dynasties().size() == 4);
        CHECK(world.living().size() == 48);
        const sim::CharacterId head = world.dynasties().head.front();
        REQUIRE(world.is_alive(head));
        const sim::CharacterId spouse = world.characters().spouse[head.index()];
        REQUIRE(world.is_alive(spouse));
        CHECK(sim::age_years(world.characters().birth_date[head.index()], day) == 45);
        CHECK(sim::age_years(world.characters().birth_date[spouse.index()], day) == 30);
        CHECK(sim::kin::children_of(world, head).size() == 3);
        const auto house = world.characters().dynasty[head.index()];
        const std::size_t initial_slots = world.characters().ids.capacity();

        auto history = content::assemble_session(session, std::move(world));
        history.run_days(sim::anniversary_in_year(day, day.year() + 5).days() - day.days());
        const auto& people = history.world().characters();
        std::size_t births = 0;
        for (std::size_t index = initial_slots; index < people.ids.capacity(); ++index) {
            const sim::CharacterId child(static_cast<std::uint32_t>(index));
            if (history.world().exists(child) && people.dynasty[index] == house) {
                ++births;
            }
        }
        if (births >= 1 && births <= 4) {
            ++within_range;
        }
        CAPTURE(births);
        CHECK(history.world().check_invariants().empty());
    }
    CHECK(within_range > kSeeds / 2);
}

TEST_CASE("succession.v1: starts with the Sheremetevs under appointment law") {
    const auto world = content::make_succession_scenario(7);
    REQUIRE(world.check_invariants().empty());
    const auto& setup = world.game().setup;
    REQUIRE(setup.present == 1);
    CHECK(setup.scenario_key == content::kSuccessionScenarioKey);
    CHECK(setup.player == sim::DynastyId(0));
    CHECK(world.dynasties().succession_law[setup.player.index()] == sim::SuccessionLaw::Appointment);
    const auto head = world.dynasties().head[setup.player.index()];
    REQUIRE(world.is_alive(head));
    CHECK(world.characters().planned_death[head.index()] == world.today() + content::kSuccessionDays);
}

TEST_CASE("succession.v1: loading keeps the legacy tick order and replay version") {
    const auto legacy = content::SessionContent::succession_v1();
    auto fresh = content::assemble_session(legacy, content::make_succession_scenario(7));
    (void)fresh.tick();
    auto summary = sim::summary_from_world(fresh.world());
    summary.scenario = fresh.world().game().setup.scenario_key;
    auto saved = sim::deserialize_save(sim::serialize_save(fresh.world(), fresh.pending_internal(), summary));
    REQUIRE(saved.has_value());
    const auto selected = content::SessionContent::for_succession_scenario(saved.value().summary.scenario);
    REQUIRE(selected.has_value());
    CHECK(selected->replay_id == pat::core::fnv1a64("succession.v1"));
    CHECK(selected->save_error(saved.value().world).empty());
    CHECK_FALSE(content::SessionContent::succession_v2().save_error(saved.value().world).empty());
    auto resumed = content::assemble_session(
        *selected, std::move(saved.value().world), std::move(saved.value().pending_internal));
    const auto& tick = resumed.tick();
    std::vector<std::string_view> names;
    for (const auto& system : tick.systems) {
        names.push_back(system.name);
    }
    const std::vector<std::string_view> expected{
        "dynasty.mortality",
        "dynasty.opinions",
        "dynasty.standing",
        "dynasty.health",
        "dynasty.conception",
        "dynasty.education",
        "dynasty.v1.matchmaker",
        "succession.regency",
        "succession.dispute",
        "game.score",
    };
    CHECK(names == expected);
    (void)fresh.tick();
    CHECK(resumed.world().compute_hash() == fresh.world().compute_hash());
    CHECK(std::ranges::equal(resumed.pending_internal(), fresh.pending_internal()));
}

TEST_CASE("succession.v2: every house can choose among free matches with a pending incoming envoy") {
    const auto session = content::SessionContent::succession_v2();
    REQUIRE(session.marriage_rules);
    CHECK(session.marriage_rules == content::succession_v2_marriage_rules());
    CHECK(session.replay_id == pat::core::fnv1a64("succession.v2"));
    CHECK(session.replay_id != content::SessionContent::succession_v1().replay_id);

    for (const auto& house : content::kSuccessionHouses) {
        CAPTURE(house.key);
        const auto world = content::make_succession_v2_scenario(7, house.dynasty);
        CHECK(world.check_invariants().empty());
        REQUIRE(world.dynasties().size() == 4);
        REQUIRE(world.game().setup.player == house.dynasty);
        CHECK(world.game().setup.scenario_key == "succession.v2");
        CHECK(session.save_error(world).empty());
        CHECK_FALSE(content::SessionContent::succession_v1().save_error(world).empty());
        CHECK_FALSE(world.economy_present());
        REQUIRE(world.game().goals.size() == 1);
        CHECK(world.game().goals.front().goal == sim::game::Goal::Survive);
        CHECK(world.dynasties().succession_law[house.dynasty.index()] == sim::SuccessionLaw::Appointment);
        const auto head = world.dynasties().head[house.dynasty.index()];
        REQUIRE(world.is_alive(head));
        CHECK(world.characters().planned_death[head.index()] == world.today() + content::kSuccessionDays);
        REQUIRE(world.family().negotiations.size() == 1);
        const auto& opening = world.family().negotiations.front();
        CHECK(opening.initiator != house.dynasty);
        CHECK(sim::family::negotiation_responder(opening) == house.dynasty);
        CHECK(opening.cost_kop == 0);
        CHECK(opening.answer_due == world.today() + session.marriage_rules->negotiation.answer_days);
        CHECK_FALSE(world.characters().spouse[opening.bride.index()].valid());

        const sim::CommandContent rules{.marriage = session.marriage_rules.get()};
        std::size_t best_choice_count = 0;
        for (const auto member : world.members_of(house.dynasty)) {
            const auto matches = sim::rank_matches(world, *session.marriage_rules, member);
            std::size_t legal = 0;
            for (const auto& match : matches) {
                const auto& terms = match.terms;
                const sim::Command offer{house.dynasty,
                                         sim::cmd::SendMarriageEnvoy{terms.groom, terms.bride, 0}};
                legal += sim::validate(world, offer, rules).has_value() ? 1 : 0;
            }
            best_choice_count = std::max(best_choice_count, legal);
        }
        CHECK(best_choice_count >= 2);
    }
}

TEST_CASE("succession.v2: saving preserves the player's choice on the opening envoy") {
    const auto player = content::kSuccessionHouses[2].dynasty;
    auto start = content::make_succession_v2_scenario(7, player);
    REQUIRE(start.family().negotiations.size() == 1);
    const auto envoy = start.family().negotiations.front();
    const auto v2 = content::SessionContent::succession_v2();
    std::vector<sim::RankedMatch> candidates;
    for (const auto member : start.members_of(player)) {
        candidates = sim::rank_matches(start, *v2.marriage_rules, member);
        if (candidates.size() >= 2)
            break;
    }
    REQUIRE(candidates.size() >= 2);
    const auto chosen = candidates[1].terms;
    const sim::Command sent{player, sim::cmd::SendMarriageEnvoy{chosen.groom, chosen.bride, 0}};
    auto live = content::assemble_session(v2, std::move(start));
    REQUIRE(live.submit(sent));
    REQUIRE(live.tick().external_commands.applied == 1);
    const auto& negotiations = live.world().family().negotiations;
    const auto outgoing = std::ranges::find(negotiations, player, &sim::family::Negotiation::initiator);
    REQUIRE(outgoing != negotiations.end());
    CHECK(outgoing->groom == chosen.groom);
    CHECK(outgoing->bride == chosen.bride);
    CHECK(outgoing->cost_kop == 0);
    const auto player_envoy = *outgoing;

    auto summary = sim::summary_from_world(live.world());
    summary.scenario = live.world().game().setup.scenario_key;
    auto saved = sim::deserialize_save(sim::serialize_save(live.world(), live.pending_internal(), summary));
    REQUIRE(saved.has_value());
    REQUIRE(saved.value().summary.scenario == "succession.v2");
    const auto session = content::SessionContent::for_succession_scenario(saved.value().summary.scenario);
    REQUIRE(session.has_value());
    REQUIRE(session->save_error(saved.value().world).empty());
    auto resumed = content::assemble_session(
        *session, std::move(saved.value().world), std::move(saved.value().pending_internal));
    CHECK(resumed.world().game().setup.player == player);
    const auto* pending = resumed.world().find_family_negotiation(envoy.id);
    REQUIRE(pending != nullptr);
    CHECK(*pending == envoy);
    const auto* pending_outgoing = resumed.world().find_family_negotiation(player_envoy.id);
    REQUIRE(pending_outgoing != nullptr);
    CHECK(*pending_outgoing == player_envoy);

    auto answer = sim::family::NegotiationResult::Accepted;
    SUBCASE("accept") {}
    SUBCASE("refuse") {
        answer = sim::family::NegotiationResult::Refused;
    }
    const sim::Command response{player, sim::cmd::RespondMarriage{envoy.id, answer}};
    REQUIRE(
        sim::validate(resumed.world(), response, {.marriage = session->marriage_rules.get()}).has_value());
    REQUIRE(resumed.submit(response));
    const auto& report = resumed.tick();
    REQUIRE(report.external_commands.applied == 1);
    CHECK(report.external_commands.rejected == 0);
    const auto system_count = [&](std::string_view name) {
        return std::ranges::count(report.systems, name, &sim::SystemRun::name);
    };
    CHECK(system_count(sim::kMarriageMatchmakerSystemName) == 1);
    CHECK(system_count(sim::kMarriageNegotiationsSystemName) == 1);
    CHECK(system_count(sim::kMarriageWeddingsSystemName) == 1);
    CHECK(system_count("succession.regency") == 1);
    CHECK(system_count("succession.dispute") == 1);
    CHECK(system_count("dynasty.v1.matchmaker") == 0);
    CHECK(resumed.world().find_family_negotiation(envoy.id) == nullptr);
    const auto& outcomes = resumed.world().family().outcomes;
    const auto recorded =
        std::ranges::find(outcomes, envoy.id, &sim::family::NegotiationOutcome::negotiation);
    REQUIRE(recorded != outcomes.end());
    CHECK(recorded->responder == player);
    CHECK(recorded->result == answer);
    for (const auto& command : resumed.pending_internal()) {
        CHECK_FALSE(std::holds_alternative<sim::cmd::Marry>(command.payload));
        if (std::holds_alternative<sim::cmd::SendMarriageEnvoy>(command.payload)) {
            CHECK(command.actor != player);
        }
    }

    if (answer == sim::family::NegotiationResult::Accepted) {
        for (int day = 0; day < session->marriage_rules->negotiation.wedding_delay_days + 3; ++day)
            (void)resumed.tick();
        CHECK(resumed.world().characters().spouse[envoy.groom.index()] == envoy.bride);
    } else {
        CHECK_FALSE(resumed.world().characters().spouse[envoy.bride.index()].valid());
    }
    CHECK_FALSE(resumed.world().economy_present());
    CHECK(resumed.world().check_invariants().empty());
}
