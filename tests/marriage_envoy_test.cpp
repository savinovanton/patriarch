#include "pat/sim/command_log.hpp"
#include "pat/sim/marriage_candidates.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/marriage_score.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "marriage_test_fixture.hpp"
#include "state_sections_fixture.hpp"
#include "test_bytes.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat::sim;
using Denial = MarriageDenial;
using economy::AccountRef;
using economy::LedgerCode;

struct Scene : pat::test::marriage::Scene {
    MarriageRules rules = MarriageRules::defaults();

    Scene() {
        REQUIRE(world.set_dynasty_head(groom_house, groom));
        REQUIRE(world.set_dynasty_head(bride_house, bride));
    }

    Command send(DynastyId actor) const { return Command{actor, cmd::SendMarriageEnvoy{groom, bride, 0}}; }

    CommandContent content() const { return {nullptr, nullptr, &rules, nullptr, nullptr}; }

    void execute(const Command& command) {
        REQUIRE(validate(world, command, content()).has_value());
        apply(world, command, content());
        CHECK(world.check_invariants().empty());
    }

    void reject(const Command& command, Denial denial) {
        const auto before = world.compute_hash();
        const auto family_before = world.family();
        const auto result = validate(world, command, content());
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code == static_cast<std::uint16_t>(denial));
        CommandLog log;
        const std::array commands{command};
        const auto stats = process_commands(world, commands, CommandSource::External, log, content());
        CHECK(stats.applied == 0);
        CHECK(stats.rejected == 1);
        CHECK(world.compute_hash() == before);
        CHECK(world.family() == family_before);
    }
};

bool contains(const MarriageDenials& reasons, Denial reason) {
    return std::find(reasons.begin(), reasons.end(), reason) != reasons.end();
}

}  // namespace

TEST_CASE("marriage envoy: send and withdraw persist complete rows without economy") {
    Scene scene;
    scene.rules.negotiation.answer_days = 17;
    CHECK(can_seek_betrothal(scene.world, scene.rules, scene.groom));
    CHECK_FALSE(can_seek_betrothal(scene.world, scene.rules, CharacterId{}));
    scene.execute(scene.send(scene.bride_house));
    CHECK_FALSE(can_seek_betrothal(scene.world, scene.rules, scene.groom));
    CHECK_FALSE(can_seek_betrothal(scene.world, scene.rules, scene.bride));
    REQUIRE(scene.world.family().negotiations.size() == 1);
    const auto row = scene.world.family().negotiations.front();
    CHECK(row.id == 1);
    CHECK(row.initiator == scene.bride_house);
    CHECK(row.groom == scene.groom);
    CHECK(row.bride == scene.bride);
    CHECK(row.groom_house == scene.groom_house);
    CHECK(row.bride_house == scene.bride_house);
    CHECK(row.dowry_source == scene.bride_house);
    CHECK(row.sent == scene.world.today());
    CHECK(row.answer_due == row.sent + 17);
    CHECK(row.cost_kop == 0);
    CHECK(row.dowry_kop == standard_dowry(scene.world, scene.rules, scene.bride_house));
    CHECK(row.state == family::NegotiationState::Pending);
    CHECK(scene.world.family().next_negotiation_id == 2);
    const auto sent_notes = scene.world.chronicle(scene.bride_house);
    const auto sent_note = [](const ChronicleEntry& entry) {
        return entry.kind == ChronicleKind::Note && entry.param == 201;
    };
    REQUIRE(std::count_if(sent_notes.begin(), sent_notes.end(), sent_note) == 1);
    const auto note = std::find_if(sent_notes.begin(), sent_notes.end(), sent_note);
    CHECK(note->a == scene.groom);
    CHECK(note->b == scene.bride);
    const auto notes_before = scene.world.chronicle(scene.bride_house).size();
    scene.reject(Command{scene.groom_house, cmd::WithdrawMarriageEnvoy{row.id}}, Denial::NotInitiator);
    scene.execute(Command{scene.bride_house, cmd::WithdrawMarriageEnvoy{row.id}});
    CHECK(scene.world.family().negotiations.empty());
    REQUIRE(scene.world.family().outcomes.size() == 1);
    const auto& outcome = scene.world.family().outcomes.front();
    CHECK(outcome.negotiation == row.id);
    CHECK(outcome.initiator == scene.bride_house);
    CHECK(outcome.responder == scene.groom_house);
    CHECK(outcome.result == family::NegotiationResult::Withdrawn);
    CHECK(outcome.reason == 0);
    CHECK(outcome.score == 0);
    CHECK(std::all_of(outcome.terms.begin(), outcome.terms.end(), [](auto value) { return value == 0; }));
    CHECK(scene.world.chronicle(scene.bride_house).size() == notes_before);
    scene.reject(Command{scene.bride_house, cmd::WithdrawMarriageEnvoy{row.id}}, Denial::NegotiationNotFound);
}

TEST_CASE("marriage envoy: denials preserve all shared eligibility reasons and state") {
    Scene scene;
    SUBCASE("unknown") {
        scene.reject(Command{scene.groom_house, cmd::SendMarriageEnvoy{CharacterId(99999), scene.bride}},
                     Denial::NotAlive);
        const auto reasons = can_send_envoy(
            scene.world, scene.rules, scene.groom_house, CharacterId(99999), scene.bride, false);
        CHECK_FALSE(contains(reasons, Denial::TableFull));
    }
    SUBCASE("unauthorized") {
        scene.reject(scene.send(scene.third_house), Denial::NotYourMember);
    }
    SUBCASE("unknown actor keeps the domain refusal code") {
        const DynastyId unknown_house(99999);
        scene.reject(scene.send(unknown_house), Denial::NotYourMember);
        scene.execute(scene.send(scene.groom_house));
        const auto id = scene.world.family().negotiations.front().id;
        scene.reject(Command{unknown_house, cmd::WithdrawMarriageEnvoy{id}}, Denial::NotInitiator);
    }
    SUBCASE("shared reasons") {
        const auto head = scene.person(scene.groom_house, Sex::Male);
        REQUIRE(scene.world.set_dynasty_head(scene.groom_house, head));
        family::PersonStatus status;
        status.character = scene.groom;
        status.flags = family::kPersonTonsured | family::kPersonDisowned;
        status.tonsured_on = scene.world.today();
        status.disowned_on = scene.world.today();
        REQUIRE(scene.world.set_family_status(status));
        const MarriageCheckOptions options{true, false, scene.groom_house};
        const auto shared = check_marriage(scene.world, scene.rules, scene.groom, scene.bride, options);
        const auto envoy =
            can_send_envoy(scene.world, scene.rules, scene.groom_house, scene.groom, scene.bride, false);
        for (const auto denial : shared) {
            CHECK(contains(envoy, denial));
        }
        scene.reject(scene.send(scene.groom_house), Denial::Tonsured);
    }
    SUBCASE("archive") {
        REQUIRE(scene.world.die(scene.bride, CauseOfDeath::Illness));
        scene.reject(scene.send(scene.groom_house), Denial::NotAlive);
    }
    SUBCASE("duplicate and cap") {
        scene.rules.negotiation.max_parallel_negotiations = 1;
        scene.execute(scene.send(scene.groom_house));
        const auto reasons =
            can_send_envoy(scene.world, scene.rules, scene.groom_house, scene.groom, scene.bride, false);
        CHECK(contains(reasons, Denial::DuplicateNegotiation));
        CHECK(contains(reasons, Denial::HouseBusy));
        CHECK(contains(can_start_marriage_envoy(scene.world, scene.rules, scene.bride_house),
                       Denial::HouseBusy));
        scene.reject(scene.send(scene.groom_house), Denial::InNegotiation);
        const auto other_groom = scene.person(scene.groom_house, Sex::Male);
        const auto other_bride = scene.person(scene.third_house, Sex::Female);
        scene.reject(Command{scene.groom_house, cmd::SendMarriageEnvoy{other_groom, other_bride}},
                     Denial::HouseBusy);
    }
    SUBCASE("refusal cooldown") {
        scene.execute(scene.send(scene.groom_house));
        const auto issued = scene.world.family().negotiations.front().id;
        family::NegotiationOutcome refused;
        refused.negotiation = issued;
        refused.initiator = scene.groom_house;
        refused.responder = scene.bride_house;
        refused.groom = scene.groom;
        refused.bride = scene.bride;
        refused.sent = scene.world.today();
        refused.answered = scene.world.today();
        refused.result = family::NegotiationResult::Refused;
        refused.threshold = 1;
        refused.reason = 1;
        REQUIRE(scene.world.append_family_outcome(refused).has_value());
        REQUIRE(scene.world.close_family_negotiation(issued));
        scene.reject(scene.send(scene.bride_house), Denial::RecentlyRefused);
        scene.rules.negotiation.refusal_cooldown_days = 0;
        scene.execute(scene.send(scene.bride_house));
    }
    SUBCASE("counter exhausted") {
        const_cast<family::State&>(scene.world.family()).next_negotiation_id =
            std::numeric_limits<family::NegotiationId>::max();
        CHECK(contains(can_start_marriage_envoy(scene.world, scene.rules, scene.groom_house),
                       Denial::TableFull));
        scene.reject(scene.send(scene.groom_house), Denial::TableFull);
    }
    SUBCASE("withdrawal outcome counter exhausted") {
        scene.execute(scene.send(scene.groom_house));
        const_cast<family::State&>(scene.world.family()).next_outcome_seq =
            std::numeric_limits<family::OutcomeSequence>::max();
        scene.reject(Command{scene.groom_house, cmd::WithdrawMarriageEnvoy{1}}, Denial::TableFull);
    }
}

TEST_CASE("marriage envoy: player inbox switch only applies to incoming AI houses") {
    Scene scene;
    scene.rules.matchmaker.ai_may_propose_to_player = false;
    pat::test::start_game(scene.world, scene.bride_house);
    scene.reject(scene.send(scene.groom_house), Denial::PlayerInboxClosed);
    scene.reject(scene.send({}), Denial::PlayerInboxClosed);
    SUBCASE("outgoing player envoy") {
        scene.execute(scene.send(scene.bride_house));
    }
    SUBCASE("envoy between AI houses") {
        const auto other_bride = scene.person(scene.third_house, Sex::Female);
        scene.execute(Command{scene.groom_house, cmd::SendMarriageEnvoy{scene.groom, other_bride}});
    }
}

TEST_CASE("marriage envoy: player inbox allows two AI offers and one per sending house") {
    Scene scene;
    pat::test::start_game(scene.world, scene.bride_house);
    scene.rules.negotiation.max_parallel_negotiations = 4;
    const auto fourth_house = scene.world.create_dynasty({});
    const auto third_groom = scene.person(scene.third_house, Sex::Male);
    const auto fourth_groom = scene.person(fourth_house, Sex::Male);
    REQUIRE(scene.world.set_dynasty_head(scene.third_house, third_groom));
    REQUIRE(scene.world.set_dynasty_head(fourth_house, fourth_groom));

    scene.execute(scene.send(scene.groom_house));
    const auto second_groom = scene.person(scene.groom_house, Sex::Male);
    const auto second_bride = scene.person(scene.bride_house, Sex::Female);
    scene.reject(Command{scene.groom_house, cmd::SendMarriageEnvoy{second_groom, second_bride}},
                 Denial::PlayerInboxFull);

    const auto outgoing_bride = scene.person(scene.bride_house, Sex::Female);
    scene.execute(Command{scene.bride_house, cmd::SendMarriageEnvoy{second_groom, outgoing_bride}});
    scene.execute(Command{scene.third_house, cmd::SendMarriageEnvoy{third_groom, second_bride}});
    const auto newest_bride = scene.person(scene.bride_house, Sex::Female);
    const Command newest{fourth_house, cmd::SendMarriageEnvoy{newest_bride, fourth_groom}};
    scene.reject(newest, Denial::PlayerInboxFull);

    scene.execute(Command{scene.groom_house, cmd::WithdrawMarriageEnvoy{1}});
    scene.execute(newest);
}

TEST_CASE("marriage envoy: incoming refusal cooldown covers the same direction until day 90") {
    Scene scene;
    pat::test::start_game(scene.world, scene.bride_house);
    scene.execute(scene.send(scene.groom_house));
    const auto first = scene.world.family().negotiations.front();
    auto refused =
        family::negotiation_outcome(first, scene.world.today(), family::NegotiationResult::Refused);
    refused.reason = static_cast<std::uint16_t>(Denial::NoAnswer);
    REQUIRE(scene.world.append_family_outcome(refused).has_value());
    REQUIRE(scene.world.close_family_negotiation(first.id));

    const auto new_groom = scene.person(scene.groom_house, Sex::Male);
    const auto new_bride = scene.person(scene.bride_house, Sex::Female);
    const Command different_people{scene.groom_house, cmd::SendMarriageEnvoy{new_groom, new_bride}};
    scene.reject(different_people, Denial::RecentlyRefused);
    const auto outsider = scene.person(scene.third_house, Sex::Male);
    REQUIRE(scene.world.set_dynasty_head(scene.third_house, outsider));
    scene.execute(Command{scene.third_house, cmd::SendMarriageEnvoy{outsider, new_bride}});

    const auto last_day = refused.answered + scene.rules.matchmaker.player_pair_cooldown_days - 1;
    while (scene.world.today() < last_day) {
        (void)scene.world.advance_day();
    }
    scene.reject(scene.send(scene.groom_house), Denial::RecentlyRefused);
    (void)scene.world.advance_day();
    scene.reject(scene.send(scene.bride_house), Denial::RecentlyRefused);
    scene.execute(scene.send(scene.groom_house));
}

TEST_CASE("marriage envoy: expense and bounded refund affect only envoy ledger line") {
    Scene scene;
    REQUIRE(scene.world.enable_economy());
    const auto payer = AccountRef::of(scene.groom_house);
    const auto cost = envoy_cost(scene.rules, true);
    const Command command{scene.groom_house, cmd::SendMarriageEnvoy{scene.groom, scene.bride, 1}};
    SUBCASE("insufficient treasury") {
        REQUIRE(scene.world.set_initial_treasury(payer, cost - 1));
        scene.reject(command, Denial::InsufficientFunds);
        std::optional<family::Negotiation> preview;
        const auto denials = can_send_envoy(
            scene.world, scene.rules, scene.groom_house, scene.groom, scene.bride, true, nullptr, &preview);
        CHECK(contains(denials, Denial::InsufficientFunds));
        REQUIRE(preview.has_value());
        CHECK(preview->dowry_kop == standard_dowry(scene.world, scene.rules, scene.bride_house));
        CHECK(preview->answer_due == scene.world.today() + scene.rules.negotiation.answer_days);
        return;
    }
    REQUIRE(scene.world.set_initial_treasury(payer, cost));
    scene.rules.negotiation.withdraw_refund_permille = 333;
    SUBCASE("no refund") {
        scene.rules.negotiation.withdraw_refund_permille = 0;
    }
    SUBCASE("full refund") {
        scene.rules.negotiation.withdraw_refund_permille = 1000;
    }
    scene.execute(command);
    const auto& accounts = scene.world.economy().accounts;
    const auto payer_row = *scene.world.resolve_account(payer);
    CHECK(scene.world.treasury(payer) == 0);
    CHECK(accounts.open_line(payer_row, LedgerCode::MarriageEnvoy) == -cost);
    for (const auto code : economy::kLedgerCodes) {
        if (code != LedgerCode::MarriageEnvoy) {
            CHECK(accounts.open_line(payer_row, code) == 0);
        }
    }
    CHECK(scene.world.family().negotiations.front().cost_kop == cost);
    CHECK(scene.world.family().negotiations.front().dispensation == 1);
    scene.execute(Command{scene.groom_house, cmd::WithdrawMarriageEnvoy{1}});
    const auto refund = cost * scene.rules.negotiation.withdraw_refund_permille / 1000;
    CHECK(scene.world.treasury(payer) == refund);
    CHECK(accounts.open_line(payer_row, LedgerCode::MarriageEnvoy) == -cost + refund);
    CHECK(refund <= cost);
}

TEST_CASE("marriage envoy: system authority derives initiator and bypasses absent head") {
    Scene scene;
    REQUIRE(scene.world.set_dynasty_head(scene.groom_house, CharacterId()));
    CHECK(contains(can_start_marriage_envoy(scene.world, scene.rules, scene.groom_house),
                   Denial::NoActingHead));
    scene.reject(scene.send(scene.groom_house), Denial::NoActingHead);
    scene.execute(scene.send(DynastyId()));
    CHECK(scene.world.family().negotiations.front().initiator == scene.groom_house);
    scene.execute(Command{DynastyId(), cmd::WithdrawMarriageEnvoy{1}});
}

TEST_CASE("marriage envoy: reversed command inputs retain canonical parties and system payer") {
    Scene scene;
    REQUIRE(scene.world.enable_economy());
    const auto cost = envoy_cost(scene.rules, false);
    REQUIRE(scene.world.set_initial_treasury(AccountRef::of(scene.groom_house), cost));
    scene.execute(Command{DynastyId(), cmd::SendMarriageEnvoy{scene.bride, scene.groom, 0}});
    REQUIRE(scene.world.family().negotiations.size() == 1);
    const auto& row = scene.world.family().negotiations.front();
    CHECK(row.groom == scene.groom);
    CHECK(row.bride == scene.bride);
    CHECK(row.initiator == scene.groom_house);
    CHECK(row.dowry_source == scene.bride_house);
    CHECK(row.cost_kop == cost);
    CHECK(scene.world.treasury(AccountRef::of(scene.groom_house)) == 0);
    CHECK(scene.world.treasury(AccountRef::of(scene.bride_house)) == 0);
    const auto notes = scene.world.chronicle(scene.groom_house);
    const auto sent_note = [](const ChronicleEntry& entry) {
        return entry.kind == ChronicleKind::Note && entry.param == 201;
    };
    REQUIRE(std::count_if(notes.begin(), notes.end(), sent_note) == 1);
    const auto note = std::find_if(notes.begin(), notes.end(), sent_note);
    CHECK(note->a == scene.groom);
    CHECK(note->b == scene.bride);
}

TEST_CASE("marriage envoy: pending negotiation can be withdrawn after answer date") {
    Scene scene;
    scene.rules.negotiation.answer_days = 1;
    scene.execute(scene.send(scene.groom_house));
    (void)scene.world.advance_day();
    (void)scene.world.advance_day();
    scene.execute(Command{scene.groom_house, cmd::WithdrawMarriageEnvoy{1}});
    REQUIRE(scene.world.family().outcomes.size() == 1);
    CHECK(scene.world.family().outcomes.front().answered == scene.world.today());
}

TEST_CASE("marriage envoy: regent imperial ward and dispute caretaker have authority") {
    Scene scene;
    const auto ward = scene.person(scene.groom_house, Sex::Male, Date::from_ymd(1695, 1, 1));
    SUBCASE("council regent") {
        REQUIRE(scene.world.set_dynasty_head(scene.groom_house, ward));
        family::Regency regency;
        regency.dynasty = scene.groom_house;
        regency.ward = ward;
        regency.regent = scene.groom;
        regency.kind = family::RegencyKind::Council;
        regency.started = scene.world.today();
        REQUIRE(scene.world.set_family_regency(regency));
        CHECK(family_acting_head(scene.world, scene.groom_house) == scene.groom);
    }
    SUBCASE("imperial ward") {
        REQUIRE(scene.world.set_dynasty_head(scene.groom_house, ward));
        family::Regency regency;
        regency.dynasty = scene.groom_house;
        regency.ward = ward;
        regency.kind = family::RegencyKind::Imperial;
        regency.started = scene.world.today();
        REQUIRE(scene.world.set_family_regency(regency));
        CHECK(family_acting_head(scene.world, scene.groom_house) == ward);
    }
    SUBCASE("caretaker") {
        const auto predecessor = scene.person(scene.groom_house, Sex::Male);
        REQUIRE(scene.world.die(predecessor, CauseOfDeath::Illness));
        REQUIRE(scene.world.set_dynasty_head(scene.groom_house, {}));
        family::Dispute dispute;
        dispute.dynasty = scene.groom_house;
        dispute.predecessor = predecessor;
        dispute.opened = scene.world.today();
        dispute.resolve_by = scene.world.today() + 90;
        dispute.claimants_n = 2;
        dispute.claimants[0] = {scene.groom, 30};
        dispute.claimants[1] = {ward, 20};
        REQUIRE(scene.world.set_family_dispute(dispute));
        CHECK(family_acting_head(scene.world, scene.groom_house) == scene.groom);
    }
    scene.execute(scene.send(scene.groom_house));
}

TEST_CASE("marriage envoy: configured content survives tick save continuation and replay") {
    Scene scene;
    auto rules = std::make_shared<MarriageRules>(scene.rules);
    rules->negotiation.answer_days = 9;
    rules->money.dowry_base_kop = 12345;
    rules->money.dowry_min_kop = 12345;
    rules->money.dowry_max_kop = 12345;
    SimulationConfig config;
    config.marriage_rules = rules;
    const World initial = scene.world;
    Simulation live(initial, config);
    ReplayRecorder recorder(299, 811, initial.today(), 1);
    REQUIRE(live.submit(scene.send(scene.groom_house)));
    (void)live.tick();
    recorder.after_tick(live);
    REQUIRE(live.world().family().negotiations.size() == 1);
    CHECK(live.world().family().negotiations.front().dowry_kop == 12345);
    CHECK(live.world().family().negotiations.front().answer_due == live.world().today() + 9);
    auto loaded = deserialize_save(serialize_save(live.world(), live.pending_internal()));
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().world.compute_hash() == live.world().compute_hash());
    Simulation continued(std::move(loaded.value().world), config);
    REQUIRE(live.submit(Command{scene.groom_house, cmd::WithdrawMarriageEnvoy{1}}));
    REQUIRE(continued.submit(Command{scene.groom_house, cmd::WithdrawMarriageEnvoy{1}}));
    (void)live.tick();
    (void)continued.tick();
    recorder.after_tick(live);
    CHECK(continued.world().compute_hash() == live.world().compute_hash());
    const auto replay = recorder.finish(live);
    Simulation playback(initial, config);
    const auto result = play_replay(playback, replay);
    CHECK(result.ok);
    CHECK(result.error.empty());
    CHECK(playback.world().compute_hash() == live.world().compute_hash());
}

TEST_CASE("marriage envoy: configured faith reaches simulation validation") {
    Scene scene;
    const std::array<std::string_view, 3> faiths{"orthodox", "other", "orthodox"};
    SimulationConfig config;
    config.faith_policy = std::make_shared<FaithPolicy>(faiths);
    Simulation sim(scene.world, config);
    REQUIRE(sim.submit(scene.send(scene.groom_house)));
    CHECK(sim.tick().external_commands.rejected == 1);
    CHECK(sim.world().family().negotiations.empty());
}

TEST_CASE("marriage envoy: wire tags flags and truncation remain stable") {
    const std::array commands{
        Command{DynastyId(2), cmd::SendMarriageEnvoy{CharacterId(7), CharacterId(8), 1}},
        Command{DynastyId(2), cmd::WithdrawMarriageEnvoy{42}}};
    for (std::size_t i = 0; i < commands.size(); ++i) {
        pat::core::ByteWriter writer;
        write_command(writer, commands[i]);
        CHECK(writer.data().front() == static_cast<std::uint8_t>(64 + i));
        Command decoded;
        pat::core::ByteReader reader(writer.data());
        REQUIRE(read_command(reader, decoded));
        CHECK(decoded == commands[i]);
        CHECK(reader.at_end());
        for (std::size_t size = 0; size < writer.data().size(); ++size) {
            pat::core::ByteReader truncated(std::span<const std::uint8_t>(writer.data().data(), size));
            CHECK_FALSE(read_command(truncated, decoded));
        }
    }
    pat::core::ByteWriter writer;
    write_command(writer, commands.front());
    auto bad = writer.data();
    bad.back() = 2;
    pat::core::ByteReader reader(bad);
    Command decoded;
    CHECK_FALSE(read_command(reader, decoded));
    Scene scene;
    const auto invalid = validate(
        scene.world, Command{scene.groom_house, cmd::SendMarriageEnvoy{scene.groom, scene.bride, 2}});
    REQUIRE_FALSE(invalid.has_value());
    CHECK(invalid.error().reason == Rejection::InvalidArgument);
    CHECK(static_cast<int>(CommandType::AdjustHonor) == 5);
}

TEST_CASE("marriage envoy: evicted refusals keep directional house and personal cooldowns across saves") {
    Scene scene;
    constexpr std::uint16_t refusal_section = 25;
    constexpr std::uint32_t previous_schema = 22;
    constexpr auto refusal_part = static_cast<std::size_t>(ExtPart::MarriageRefusals);
    scene.rules.negotiation.refusal_cooldown_days = 120;
    REQUIRE(scene.rules.matchmaker.player_pair_cooldown_days == 90);
    pat::test::start_game(scene.world, scene.bride_house);

    scene.execute(scene.send(scene.groom_house));
    const auto first = scene.world.family().negotiations.front();
    auto refused =
        family::negotiation_outcome(first, scene.world.today(), family::NegotiationResult::Refused);
    refused.reason = static_cast<std::uint16_t>(Denial::NoAnswer);
    REQUIRE(scene.world.append_family_outcome(refused).has_value());
    REQUIRE(scene.world.close_family_negotiation(first.id));

    auto previous = pat::test::state_bytes(scene.world);
    pat::test::store_le<std::uint32_t>(previous, 0, previous_schema);
    const auto older = pat::test::load_state(previous);
    REQUIRE(older.has_value());
    CHECK(older.value().compute_hash() == scene.world.compute_hash());
    CHECK(older.value().family_recently_refused(scene.groom_house, scene.bride_house, 90));
    CHECK(older.value().compute_hash().ext[refusal_part] == 0);

    const auto outsider = scene.person(scene.third_house, Sex::Female);
    REQUIRE(scene.world.set_dynasty_head(scene.third_house, outsider));
    for (std::size_t i = 0; i < family::kNegotiationOutcomeRingSize; ++i) {
        scene.execute({scene.groom_house, cmd::SendMarriageEnvoy{scene.groom, outsider}});
        const auto id = scene.world.family().negotiations.front().id;
        scene.execute({scene.groom_house, cmd::WithdrawMarriageEnvoy{id}});
    }
    REQUIRE(scene.world.family().outcomes.size() == family::kNegotiationOutcomeRingSize);
    CHECK(std::ranges::none_of(scene.world.family().outcomes, [](const auto& outcome) {
        return outcome.result == family::NegotiationResult::Refused;
    }));
    CHECK(scene.world.family().next_outcome_seq == family::kNegotiationOutcomeRingSize + 2);
    auto bytes = pat::test::state_bytes(scene.world);
    const auto reloaded = pat::test::load_state(bytes);
    REQUIRE(reloaded.has_value());
    CHECK(reloaded.value().compute_hash() == scene.world.compute_hash());
    CHECK(reloaded.value().compute_hash().ext[refusal_part] != 0);

    // A previous writer only knew about the ring. Discarding the extension cannot resurrect a refusal.
    auto already_lost = pat::test::edit_sections(bytes, [&](auto& sections) {
        std::erase_if(sections.rows, [&](const auto& row) { return row.id == refusal_section; });
    });
    pat::test::store_le<std::uint32_t>(already_lost, 0, previous_schema);
    const auto legacy_without_history = pat::test::load_state(already_lost);
    REQUIRE(legacy_without_history.has_value());
    CHECK_FALSE(
        legacy_without_history.value().family_recently_refused(scene.groom_house, scene.bride_house, 90));
    CHECK_FALSE(legacy_without_history.value().family_recently_refused(scene.groom, scene.bride, 120));
    CHECK(legacy_without_history.value().compute_hash().ext[refusal_part] == 0);
    CHECK(legacy_without_history.value().compute_hash().ext[static_cast<std::size_t>(ExtPart::Negotiation)] ==
          reloaded.value().compute_hash().ext[static_cast<std::size_t>(ExtPart::Negotiation)]);

    const auto malformed_version = pat::test::edit_sections(
        bytes, [&](auto& sections) { pat::test::section(sections, refusal_section).version = 2; });
    pat::test::expect_rejected(malformed_version);
    const std::array malformed_words{
        std::pair{std::size_t{0}, static_cast<std::uint32_t>(family::kMaxRefusalCooldowns + 1)},
        std::pair{std::size_t{4}, std::numeric_limits<std::uint32_t>::max()},
        std::pair{std::size_t{12}, static_cast<std::uint32_t>((refused.answered + 1).days())},
        std::pair{std::size_t{20}, scene.bride.value()},
    };
    for (const auto& [offset, value] : malformed_words) {
        CAPTURE(offset);
        const auto invalid = pat::test::edit_sections(bytes, [&](auto& sections) {
            auto& body = pat::test::section(sections, refusal_section).body;
            pat::test::store_le(body, offset, value);
        });
        pat::test::expect_rejected(invalid);
    }
    const auto duplicated_key = pat::test::edit_sections(bytes, [&](auto& sections) {
        auto& body = pat::test::section(sections, refusal_section).body;
        const std::vector<std::uint8_t> row(body.begin() + 4, body.begin() + 16);
        body.insert(body.begin() + 16, row.begin(), row.end());
        pat::test::store_le<std::uint32_t>(body, 0, 2);
    });
    pat::test::expect_rejected(duplicated_key);
    pat::test::store_le<std::uint32_t>(bytes, 0, previous_schema);
    pat::test::expect_rejected(bytes);

    scene.world = reloaded.value();
    const auto new_groom = scene.person(scene.groom_house, Sex::Male);
    const auto new_bride = scene.person(scene.bride_house, Sex::Female);
    const auto reasons = [&](DynastyId actor, CharacterId a, CharacterId b) {
        return can_send_envoy(scene.world, scene.rules, actor, a, b, false);
    };
    const auto advance = [&](int day) {
        while (scene.world.today() < refused.answered + day) {
            (void)scene.world.advance_day();
        }
    };
    advance(89);
    CHECK(contains(reasons(scene.groom_house, new_groom, new_bride), Denial::RecentlyRefused));
    CHECK_FALSE(scene.world.family_recently_refused(scene.bride_house, scene.groom_house, 90));
    CHECK_FALSE(contains(reasons(scene.bride_house, new_groom, new_bride), Denial::RecentlyRefused));
    advance(90);
    CHECK_FALSE(contains(reasons(scene.groom_house, new_groom, new_bride), Denial::RecentlyRefused));
    CHECK(contains(reasons(scene.bride_house, scene.bride, scene.groom), Denial::RecentlyRefused));
    CHECK(scene.world.family_recently_refused(scene.bride, scene.groom, 120));
    advance(119);
    CHECK(contains(reasons(scene.bride_house, scene.groom, scene.bride), Denial::RecentlyRefused));
    advance(120);
    CHECK_FALSE(contains(reasons(scene.bride_house, scene.groom, scene.bride), Denial::RecentlyRefused));
}

TEST_CASE("marriage envoy: queued offers share the refusal capacity reserved by pending offers") {
    Scene scene;
    pat::test::start_game(scene.world, scene.bride_house);
    const auto pending_groom = scene.person(scene.groom_house, Sex::Male);
    const auto pending_bride = scene.person(scene.bride_house, Sex::Female);
    scene.execute({scene.bride_house, cmd::SendMarriageEnvoy{pending_groom, pending_bride}});
    const auto pending = scene.world.family().negotiations.front().id;
    const auto spare_groom = scene.person(scene.groom_house, Sex::Male);
    const auto spare_bride = scene.person(scene.bride_house, Sex::Female);

    // Leave one slot free after accounting for the unresolved offer.
    auto remaining = static_cast<std::uint32_t>(family::kMaxRefusalCooldowns - 2);
    const auto history_size = remaining;
    std::vector<DynastyId> older_houses;
    while (older_houses.empty() || older_houses.size() * (older_houses.size() - 1) < history_size) {
        older_houses.push_back(scene.world.create_dynasty({}));
    }
    pat::test::ByteWriter history;
    history.u32(history_size);
    for (const auto initiator : older_houses) {
        for (const auto responder : older_houses) {
            if (initiator != responder && remaining > 0) {
                history.u32(initiator.value());
                history.u32(responder.value());
                history.i32(scene.world.today().days());
                --remaining;
            }
        }
    }
    history.u32(0);  // No personal refusal entries yet.
    const auto bytes = pat::test::edit_sections(pat::test::state_bytes(scene.world), [&](auto& sections) {
        sections.rows.push_back({25, 1, history.take()});
        std::ranges::sort(sections.rows, {}, &pat::test::Section::id);
    });
    auto loaded = pat::test::load_state(bytes);
    REQUIRE(loaded.has_value());
    scene.world = std::move(loaded.value());

    const auto first = scene.send(scene.groom_house);
    const Command second{scene.bride_house, cmd::SendMarriageEnvoy{spare_groom, spare_bride}};
    REQUIRE(validate(scene.world, second, scene.content()).has_value());
    std::optional<family::Negotiation> reserved;
    REQUIRE(
        can_send_envoy(
            scene.world, scene.rules, scene.groom_house, scene.groom, scene.bride, false, nullptr, &reserved)
            .empty());
    REQUIRE(reserved.has_value());
    const auto denials = can_send_envoy(scene.world,
                                        scene.rules,
                                        scene.bride_house,
                                        spare_groom,
                                        spare_bride,
                                        false,
                                        nullptr,
                                        nullptr,
                                        std::span(&*reserved, 1));
    CHECK(denials == MarriageDenials{Denial::TableFull});

    scene.execute(first);
    const auto new_offer = scene.world.family().negotiations.back().id;
    scene.execute({scene.bride_house, cmd::RespondMarriage{new_offer, family::NegotiationResult::Refused}});
    scene.reject(second, Denial::TableFull);
    scene.execute({scene.bride_house, cmd::WithdrawMarriageEnvoy{pending}});
    REQUIRE(validate(scene.world, second, scene.content()).has_value());
    scene.reject(first, Denial::RecentlyRefused);
}

TEST_CASE("marriage envoy: either direction of a feud bars courtship until a truce") {
    Scene scene;
    const auto head = scene.person(scene.bride_house, Sex::Male, Date::from_ymd(1650, 1, 1));
    REQUIRE(scene.world.set_dynasty_head(scene.bride_house, head));
    REQUIRE(scene.world.set_feud_level(scene.bride, head, FeudLevel::Rivalry, scene.world.today()));
    CHECK(
        can_send_envoy(scene.world, scene.rules, scene.groom_house, scene.groom, scene.bride, false).empty());

    REQUIRE(scene.world.set_feud_level(head, scene.bride, FeudLevel::Feud, scene.world.today()));
    CHECK(scene.world.feud_level(scene.bride, head) == FeudLevel::Rivalry);
    const auto hash = scene.world.compute_hash();
    const auto denials =
        can_send_envoy(scene.world, scene.rules, scene.groom_house, scene.groom, scene.bride, false);
    CHECK(denials == MarriageDenials{Denial::FeudRefusal});
    CHECK_FALSE(can_seek_marriage(scene.world, scene.rules, scene.bride, scene.groom_house));
    const AdultEnvoyQuery planner(scene.world, scene.rules, scene.groom, nullptr, {});
    CHECK_FALSE(planner.offer(scene.bride).has_value());

    CandidateQuery query;
    query.member = scene.groom;
    query.house = scene.bride_house;
    const auto candidates = find_candidates(scene.world, scene.rules, query);
    REQUIRE(candidates.rows.size() == 1);
    CHECK(candidates.rows.front().person == scene.bride);
    CHECK(candidates.rows.front().denials == denials);
    CHECK(candidates.rows.front().denial == Denial::FeudRefusal);
    CHECK(scene.world.compute_hash() == hash);
    scene.reject(scene.send(scene.groom_house), Denial::FeudRefusal);
    scene.reject(scene.send(scene.bride_house), Denial::FeudRefusal);

    REQUIRE(scene.world.begin_truce(head, scene.bride, scene.world.today() + 1));
    CHECK(
        can_send_envoy(scene.world, scene.rules, scene.groom_house, scene.groom, scene.bride, false).empty());
    const AdultEnvoyQuery allowed(scene.world, scene.rules, scene.groom, nullptr, {});
    CHECK(allowed.offer(scene.bride).has_value());
    (void)scene.world.advance_day();
    CHECK(
        contains(can_send_envoy(scene.world, scene.rules, scene.groom_house, scene.groom, scene.bride, false),
                 Denial::FeudRefusal));
}
