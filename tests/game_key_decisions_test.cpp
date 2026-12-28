#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/core/bytes.hpp"
#include "pat/sim/command_changes.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/court/tables.hpp"
#include "pat/sim/game/key_decisions.hpp"
#include "pat/sim/game/score.hpp"
#include "pat/sim/kinship.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "marriage_test_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat::sim;
using namespace pat::sim::game;
using economy::AccountRef;
using pat::core::Fixed32;

constexpr auto kStart = Date::from_ymd(1704, 2, 28);
constexpr std::int32_t kOpeningHonor = 100;
constexpr std::int32_t kReformHonor = 17;
constexpr std::int32_t kReformKopecks = 12'345;

constexpr std::uint16_t tag(CommandType type) {
    return static_cast<std::uint16_t>(type);
}

struct DecisionScene : pat::test::marriage::Scene {
    CharacterId elder;
    CharacterId younger;
    CharacterId other_heir;

    DecisionScene() : Scene(kStart, Date::from_ymd(1640, 1, 1), Date::from_ymd(1645, 1, 1)) {
        elder = person(groom_house, Sex::Male, Date::from_ymd(1660, 1, 1), groom);
        younger = person(groom_house, Sex::Male, Date::from_ymd(1670, 1, 1), groom);
        other_heir = person(bride_house, Sex::Male, Date::from_ymd(1670, 1, 1), {}, bride);
        REQUIRE(world.set_dynasty_head(groom_house, groom));
        REQUIRE(world.set_dynasty_head(bride_house, bride));
        world.set_dynasty_succession_law(bride_house, SuccessionLaw::Appointment);
        world.add_honor(groom_house, kOpeningHonor);
        world.set_dynasty_unity(groom_house, Fixed32::from_int(80));
        REQUIRE(world.enable_economy());
        REQUIRE(world.set_initial_treasury(AccountRef::of(groom_house), 90'000));
        pat::test::start_game(world, groom_house);
    }
};

SimulationConfig decision_config() {
    SimulationConfig config;
    config.game_rules = std::make_shared<const GameRules>();
    auto succession = SuccessionRules::defaults();
    succession.reform_money_kop = kReformKopecks;
    succession.reform_honor = kReformHonor;
    config.succession_rules = std::make_shared<const SuccessionRules>(succession);
    return config;
}

}  // namespace

TEST_CASE("game key decisions: the internal receipt round trips at tag 173") {
    const Command original{{},
                           cmd::RecordKeyDecision{.tag = tag(CommandType::ChooseEventOption),
                                                  .arg = 0x01234567,
                                                  .event = 0xFEDCBA98,
                                                  .option = 3,
                                                  .weight = 8}};
    CHECK(tag(type_of(original)) == 173);

    pat::core::ByteWriter writer;
    write_command(writer, original);
    pat::core::ByteReader reader(writer.data());
    Command decoded;
    REQUIRE(read_command(reader, decoded));
    CHECK(reader.at_end());
    CHECK(decoded == original);
}

TEST_CASE(
    "game key decisions: external player actions capture their own before state and finish on the due date") {
    DecisionScene scene;
    const auto config = decision_config();
    const auto player = scene.groom_house;
    const court::Favor opening_favor{.dynasty = player, .favor_x100 = court::kMinFavorX100};
    REQUIRE(scene.world.set_court_favor(opening_favor));
    Simulation simulation(scene.world, config);
    ReplayRecorder recorder(299, 310, kStart, 30);

    const Command premature{player, cmd::SetHeir{scene.younger, {}}};
    const Command adjust{{}, cmd::AdjustHonor{player, 7}};
    const Command reform{player, cmd::ChangeSuccessionLaw{SuccessionLaw::Appointment, scene.younger}};
    const Command appoint{player, cmd::SetHeir{scene.elder, {}}};
    const Command other{scene.bride_house, cmd::SetHeir{scene.other_heir, {}}};
    for (const auto& command : {premature, adjust, reform, appoint, other}) {
        REQUIRE(simulation.submit(command));
    }

    const auto& tick = simulation.tick();
    const Date decided = tick.date;
    const Date due = date_plus_months(decided, 12);
    CHECK(decided == Date::from_ymd(1704, 2, 29));
    CHECK(due == Date::from_ymd(1705, 2, 28));
    CHECK(tick.external_commands.applied == 4);
    CHECK(tick.external_commands.rejected == 1);
    recorder.after_tick(simulation);
    CHECK(std::ranges::count_if(simulation.command_log().entries(), [](const LoggedCommand& entry) {
              return entry.accepted() && entry.source == CommandSource::Internal &&
                     type_of(entry.command) == CommandType::RecordKeyDecision;
          }) == 2);
    REQUIRE(simulation.world().family_succession(scene.bride_house) != nullptr);
    CHECK(simulation.world().family_succession(scene.bride_house)->designated_heir == scene.other_heir);

    const auto& pending = simulation.world().game().decisions;
    REQUIRE(pending.size() == 2);
    CHECK(pending[0].tag == tag(CommandType::ChangeSuccessionLaw));
    CHECK(pending[0].arg == player.value());
    CHECK(pending[0].weight == 7);
    CHECK(pending[0].before.honor == kOpeningHonor + 7);
    CHECK(pending[0].before.treasury_rub == 900);
    CHECK(pending[1].tag == tag(CommandType::SetHeir));
    CHECK(pending[1].arg == scene.elder.value());
    CHECK(pending[1].weight == 6);
    CHECK(pending[1].before.honor == kOpeningHonor + 7 - kReformHonor);
    CHECK(pending[1].before.treasury_rub == 776);
    CHECK(pending[0].before.score > pending[1].before.score);
    CHECK(pending[0].seq < pending[1].seq);
    for (const auto& row : pending) {
        CHECK(row.date == decided);
        CHECK(row.after_due == due);
        CHECK(row.before.favor_x100 == opening_favor.favor_x100);
        CHECK(row.after.favor_x100 == kUnknownDecisionFavor);
        CHECK(row.flags == 0);
    }

    while (simulation.world().today() < due - 1) {
        (void)simulation.tick();
        recorder.after_tick(simulation);
    }
    REQUIRE(simulation.world().game().decisions.size() == 2);
    for (const auto& row : simulation.world().game().decisions) {
        CHECK(row.flags == 0);
        CHECK(row.after == DecisionSnapshot{});
    }

    auto saved = deserialize_save(serialize_save(simulation.world(), simulation.pending_internal()));
    REQUIRE(saved.has_value());
    CHECK(saved.value().world.game().decisions == simulation.world().game().decisions);
    Simulation resumed(scene.world, config);
    auto loaded = std::move(saved).value();
    World changed_world = loaded.world;
    const court::Favor changed_favor{.dynasty = player, .favor_x100 = court::kMaxFavorX100};
    REQUIRE(changed_world.set_court_favor(changed_favor));
    Simulation resumed_with_favor(scene.world, config);
    resumed_with_favor.restore_state(std::move(changed_world), loaded.pending_internal);
    resumed.restore_state(std::move(loaded.world), std::move(loaded.pending_internal));

    const Command due_day_change{{}, cmd::AdjustHonor{player, 13}};
    REQUIRE(simulation.submit(due_day_change));
    REQUIRE(resumed.submit(due_day_change));
    CHECK(simulation.tick().date == due);
    CHECK(resumed.tick().date == due);
    recorder.after_tick(simulation);
    CHECK(resumed.world().compute_hash() == simulation.world().compute_hash());

    const auto& completed = simulation.world().game().decisions;
    REQUIRE(completed.size() == 2);
    const auto expected_score =
        dynasty_score(simulation.world(), *config.game_rules, player, *config.succession_rules).total();
    for (const auto& row : completed) {
        CHECK((row.flags & kDecisionAfterFilled) != 0);
        CHECK(row.after.honor == kOpeningHonor + 7 - kReformHonor + 13);
        CHECK(row.after.treasury_rub == 776);
        CHECK(row.after.score == expected_score);
        CHECK(row.after.members == 3);
        CHECK(row.after.favor_x100 == opening_favor.favor_x100);
    }

    CHECK(resumed_with_favor.tick().date == due);
    const auto& changed = resumed_with_favor.world().game().decisions;
    REQUIRE(changed.size() == completed.size());
    for (const auto& row : changed) {
        CHECK((row.flags & kDecisionAfterFilled) != 0);
        CHECK(row.before.favor_x100 == opening_favor.favor_x100);
        CHECK(row.after.favor_x100 == changed_favor.favor_x100);
    }

    const auto recorded = recorder.finish(simulation);
    CHECK(recorded.commands == std::vector<ReplayCommand>{{decided, adjust},
                                                          {decided, reform},
                                                          {decided, appoint},
                                                          {decided, other},
                                                          {due, due_day_change}});
    auto replay = deserialize_replay(serialize_replay(recorded));
    REQUIRE(replay.has_value());
    Simulation playback(scene.world, config);
    const auto played = play_replay(playback, replay.value());
    CHECK_MESSAGE(played.ok, played.error);
    CHECK(playback.world().game().decisions == completed);
    CHECK(playback.world().compute_hash() == simulation.world().compute_hash());
}

TEST_CASE("game key decisions: internal orders and forged receipts never enter the journal") {
    DecisionScene scene;
    const auto player = scene.groom_house;
    scene.world.set_dynasty_succession_law(player, SuccessionLaw::Appointment);
    Simulation simulation(scene.world, decision_config());
    const Command internal_order{player, cmd::SetHeir{scene.younger, {}}};

    const cmd::RecordKeyDecision forged{
        .tag = tag(CommandType::SetHeir), .arg = scene.elder.value(), .weight = 6};
    const Command forged_internal{{}, forged};
    simulation.restore_state(scene.world, {internal_order, forged_internal});
    REQUIRE(simulation.submit({player, forged}));
    REQUIRE(simulation.submit({{}, forged}));
    const auto& tick = simulation.tick();
    CHECK(tick.internal_commands.applied == 1);
    CHECK(tick.internal_commands.rejected == 1);
    CHECK(tick.external_commands.applied == 0);
    CHECK(tick.external_commands.rejected == 2);
    CHECK(std::ranges::any_of(simulation.command_log().entries(), [&](const LoggedCommand& entry) {
        return entry.source == CommandSource::Internal && entry.command == forged_internal &&
               entry.outcome == Rejection::NotAuthorized;
    }));
    REQUIRE(simulation.world().family_succession(player) != nullptr);
    CHECK(simulation.world().family_succession(player)->designated_heir == scene.younger);
    CHECK(simulation.world().game().decisions.empty());
}

TEST_CASE("game key decisions: the current succession session opts in without changing older sessions") {
    using namespace pat::content;
    struct Version {
        SessionContent (*content)();
        World (*scenario)(std::uint64_t, DynastyId);
        bool has_decisions;
    };
    const std::array versions{
        Version{SessionContent::succession_v1, make_succession_scenario, false},
        Version{SessionContent::succession_v2, make_succession_v2_scenario, false},
        Version{SessionContent::succession_v3, make_succession_v3_scenario, true},
    };
    const auto player = kSuccessionHouses.front().dynasty;
    for (const auto& version : versions) {
        const auto content = version.content();
        CAPTURE(content.succession_scenario_key);
        auto simulation = assemble_session(content, version.scenario(7, player));
        const auto& world = simulation.world();
        const auto head = world.dynasties().head[player.index()];
        const auto siblings = kin::siblings_of(world, head);
        const auto heir = std::ranges::find_if(siblings, [&](CharacterId id) {
            return world.is_alive(id) && world.characters().sex[id.index()] == Sex::Male;
        });
        REQUIRE(heir != siblings.end());
        REQUIRE(simulation.submit({player, cmd::SetHeir{*heir, {}}}));
        CHECK(simulation.tick().external_commands.applied == 1);

        const auto& decisions = world.game().decisions;
        REQUIRE(decisions.size() == (version.has_decisions ? 1U : 0U));
        if (version.has_decisions) {
            CHECK(decisions.front().tag == tag(CommandType::SetHeir));
            CHECK(decisions.front().arg == heir->value());
        }
    }
}

TEST_CASE("game key decisions: the succession marriage decision belongs to the player's answer") {
    using namespace pat::content;
    using Result = family::NegotiationResult;

    const auto content = SessionContent::succession_v3();
    const auto player = kSuccessionHouses.front().dynasty;
    auto initial = make_succession_v3_scenario(7, player);
    REQUIRE(initial.family().negotiations.size() == 1);
    const auto envoy = initial.family().negotiations.front();
    REQUIRE(envoy.initiator != player);
    constexpr std::uint16_t kStartingFavor = 4'200;
    REQUIRE(initial.set_court_favor({.dynasty = player, .favor_x100 = kStartingFavor}));

    enum class Answer { Accept, Refuse, Expire };
    auto answer = Answer::Accept;
    SUBCASE("accept") {}
    SUBCASE("refuse") {
        answer = Answer::Refuse;
    }
    SUBCASE("let the answer deadline pass") {
        answer = Answer::Expire;
    }
    const auto expected = answer == Answer::Accept ? Result::Accepted : Result::Refused;

    auto simulation = assemble_session(content, std::move(initial));
    const auto& world = simulation.world();
    if (answer != Answer::Expire) {
        const cmd::RespondMarriage response{envoy.id, expected};
        REQUIRE(simulation.submit({player, response}));
        REQUIRE(simulation.tick().external_commands.applied == 1);
        REQUIRE(world.game().decisions.size() == 1);
        const auto row = world.game().decisions.front();
        CHECK(row.tag == tag(CommandType::RespondMarriage));
        CHECK(row.arg == envoy.groom.value());
        CHECK(row.option == static_cast<std::uint8_t>(response.result));
        CHECK(row.weight == content.game_rules.key_commands.respond_marriage);
        CHECK(row.before.favor_x100 == kStartingFavor);

        if (answer == Answer::Accept) {
            const auto* betrothal = world.family_betrothal_of(envoy.groom);
            REQUIRE(betrothal != nullptr);
            const auto wedding_id = betrothal->id;
            simulation.run_days(betrothal->wedding_not_before - world.today() + 1);
            CHECK(std::ranges::any_of(simulation.command_log().entries(), [&](const LoggedCommand& entry) {
                const auto* wed = std::get_if<cmd::Wed>(&entry.command.payload);
                return wed && wed->betrothal == wedding_id && entry.source == CommandSource::Internal &&
                       entry.accepted();
            }));
            CHECK(world.characters().spouse[envoy.groom.index()] == envoy.bride);
        } else {
            CHECK(world.family_betrothal_of(envoy.groom) == nullptr);
        }
        REQUIRE(world.game().decisions.size() == 1);
        CHECK(world.game().decisions.front() == row);
    } else {
        simulation.run_days(envoy.answer_due - world.today() + 1);
        CHECK(std::ranges::any_of(simulation.command_log().entries(), [&](const LoggedCommand& entry) {
            const auto* response = std::get_if<cmd::RespondMarriage>(&entry.command.payload);
            return response && response->negotiation == envoy.id && response->result == Result::Refused &&
                   entry.source == CommandSource::Internal && entry.accepted();
        }));
        CHECK(world.game().decisions.empty());
    }

    CHECK(world.find_family_negotiation(envoy.id) == nullptr);
    const auto& outcomes = world.family().outcomes;
    const auto outcome = std::ranges::find(outcomes, envoy.id, &family::NegotiationOutcome::negotiation);
    REQUIRE(outcome != outcomes.end());
    CHECK(outcome->result == expected);
}

TEST_CASE("game key decisions: conspiracy commands retain only public decision arguments") {
    DecisionScene scene;
    const auto config = decision_config();
    CommandContent content;
    content.game_rules = config.game_rules.get();
    content.succession = config.succession_rules.get();
    CommandChanges changes;
    const auto player = scene.groom_house;
    const std::array<Command, 3> commands{{
        {player, cmd::StartPlot{crisis::PlotKind::ChangeSovereign, scene.elder, scene.bride, scene.groom}},
        {player, cmd::ExecuteCoup{123}},
        {player, cmd::Denounce{123, scene.bride_house}},
    }};
    for (std::size_t i = 0; i < commands.size(); ++i)
        capture_player_decision(scene.world, commands[i], content, changes, i);
    REQUIRE(changes.decisions.size() == 3);
    CHECK(changes.decisions[0].row.weight == 8);
    CHECK(changes.decisions[0].row.arg == player.value());
    CHECK(changes.decisions[1].row.weight == 10);
    CHECK(changes.decisions[1].row.arg == player.value());
    CHECK(changes.decisions[2].row.weight == 6);
    CHECK(changes.decisions[2].row.arg == scene.bride_house.value());
}