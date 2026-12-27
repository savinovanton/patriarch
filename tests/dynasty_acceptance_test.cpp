#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/sim/marriage_check.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/succession_regency.hpp"

#include <algorithm>
#include <cstdint>
#include <utility>

#include "marriage_test_fixture.hpp"
#include "save_replay.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::sim;

constexpr Date kStart = Date::from_ymd(1703, 1, 1);
constexpr Date kMajority = Date::from_ymd(1703, 8, 15);

struct FamilyStory : test::marriage::Scene {
    DynastyId council_house;
    CharacterId father;
    CharacterId bride_head;
    CharacterId ward_father;
    CharacterId widow;
    CharacterId ward;
    CharacterId council_head;
    CharacterId older_claimant;
    CharacterId younger_claimant;

    FamilyStory() : Scene(kStart, Date::from_ymd(1659, 10, 1), Date::from_ymd(1679, 10, 1)) {
        father = groom;
        groom = person(groom_house, Sex::Male, Date::from_ymd(1685, 10, 1), father);
        (void)person(groom_house, Sex::Male, Date::from_ymd(1689, 10, 1), father);
        REQUIRE(world.set_dynasty_head(groom_house, father));
        world.set_dynasty_succession_law(groom_house, SuccessionLaw::Majorat);
        world.add_honor(groom_house, 100);

        bride_head = person(bride_house, Sex::Male, Date::from_ymd(1663, 10, 1));
        REQUIRE(world.set_dynasty_head(bride_house, bride_head));

        ward_father = person(third_house, Sex::Male, Date::from_ymd(1664, 10, 1));
        widow = person(bride_house, Sex::Female, Date::from_ymd(1667, 10, 1));
        REQUIRE(world.marry(ward_father, widow));
        ward = person(third_house, Sex::Male, Date::from_ymd(1687, 8, 15), ward_father, widow);
        REQUIRE(world.set_dynasty_head(third_house, ward_father));

        council_house = world.create_dynasty(core::StringId(3));
        REQUIRE(council_house.valid());
        council_head = person(council_house, Sex::Male, Date::from_ymd(1658, 10, 1));
        older_claimant = person(council_house, Sex::Male, Date::from_ymd(1676, 10, 1), council_head);
        younger_claimant = person(council_house, Sex::Male, Date::from_ymd(1678, 10, 1), council_head);
        REQUIRE(world.set_dynasty_head(council_house, council_head));
        world.set_dynasty_succession_law(council_house, SuccessionLaw::FamilyCouncil);

        REQUIRE(world.enable_economy());
        for (const auto house : {groom_house, bride_house}) {
            REQUIRE(world.set_initial_treasury(economy::AccountRef::of(house), 100'000));
        }
        test::start_game(world, bride_house, game::Goal::Survive, content::kDynastyScenarioKey);
        acknowledge_scenario_characters();
    }
};

}  // namespace

TEST_CASE("dynasty.v1 DYN-A4: half siblings cannot start negotiations through another house") {
    auto scene = test::marriage::half_siblings();
    test::start_game(scene.world, scene.groom_house, game::Goal::Survive, content::kDynastyScenarioKey);
    const auto session = content::SessionContent::dynasty_v1();
    REQUIRE(session.marriage_rules);
    const auto original = scene.world.compute_hash();
    const Command envoy{scene.groom_house, cmd::SendMarriageEnvoy{scene.groom, scene.bride, 0}};
    const auto verdict =
        validate(scene.world, envoy, CommandContent{.marriage = session.marriage_rules.get()});
    REQUIRE_FALSE(verdict.has_value());
    CHECK(verdict.error().code == static_cast<std::uint16_t>(MarriageDenial::BloodKinship));
    CHECK(scene.world.compute_hash() == original);

    auto history = content::assemble_session(session, std::move(scene.world));
    REQUIRE(history.submit(envoy));
    CHECK(history.tick().external_commands.rejected == 1);
    CHECK(history.world().family().negotiations.empty());
}

TEST_CASE("dynasty.v1 DYN-A2 A3 A5 A7: succession and a negotiated wedding survive save and replay") {
    const FamilyStory story;
    test::require_valid(story.world);
    const auto session = content::SessionContent::dynasty_v1();
    REQUIRE(session.marriage_rules);
    CHECK(session.replay_id == content::kDynastyScenarioId);
    const auto& rules = *session.marriage_rules;
    auto history = content::assemble_session(session, story.world);
    const auto& world = history.world();
    ReplayRecorder recorder(world.rng().master_seed(), session.replay_id, world.today(), 1);
    const auto recorded_tick = [&] {
        (void)history.tick();
        recorder.after_tick(history);
    };

    for (const auto deceased : {story.father, story.ward_father, story.council_head}) {
        REQUIRE(history.submit(Command{{}, cmd::Die{deceased, CauseOfDeath::Illness}}));
    }
    recorded_tick();
    REQUIRE(history.last_report().external_commands.applied == 3);

    const auto& houses = world.dynasties();
    const auto& people = world.characters();
    CHECK(age_years(people.birth_date[story.groom.index()], world.today()) == 17);
    CHECK(houses.head[story.groom_house.index()] == story.groom);
    CHECK(houses.unity[story.groom_house.index()] ==
          story.world.dynasties().unity[story.groom_house.index()]);
    const auto accessions =
        world.query_chronicle(story.groom_house, world.today(), world.today(), ChronicleKind::HeadChanged);
    REQUIRE(accessions.size() == 1);
    CHECK(accessions.front().a == story.father);
    CHECK(accessions.front().b == story.groom);
    CHECK(accessions.front().param == static_cast<std::int32_t>(HeirReason::EldestSon));

    const auto* regency = world.family_regency(story.third_house);
    REQUIRE(regency != nullptr);
    CHECK(regency->ward == story.ward);
    CHECK(regency->kind == family::RegencyKind::Mother);
    CHECK(family_acting_head(world, story.third_house) == story.widow);
    CHECK(people.dynasty[story.widow.index()] == story.bride_house);

    const auto* dispute = world.family_dispute(story.council_house);
    REQUIRE(dispute != nullptr);
    CHECK(dispute->reason == family::DisputeReason::CloseScores);
    REQUIRE(dispute->claimants_n == 2);
    CHECK(dispute->claimants[0].character == story.older_claimant);
    CHECK(dispute->claimants[1].character == story.younger_claimant);
    CHECK(dispute->claimants[0].score > dispute->claimants[1].score);
    CHECK(family_acting_head(world, story.council_house) == story.older_claimant);
    CHECK_FALSE(houses.head[story.council_house.index()].valid());

    REQUIRE(history.submit(Command{story.groom_house, cmd::SendMarriageEnvoy{story.groom, story.bride, 0}}));
    recorded_tick();
    REQUIRE(history.last_report().external_commands.applied == 1);
    for (int day = 0; day < 5; ++day) {
        recorded_tick();
    }

    // One save captures all three active processes under the ordinary dynasty session.
    const auto* envoy = world.family_negotiation_of(story.groom);
    REQUIRE(envoy != nullptr);
    CHECK(world.today() > envoy->sent);
    REQUIRE(world.today() < envoy->answer_due);
    const auto negotiation = envoy->id;
    const auto promised_dowry = envoy->dowry_kop;
    REQUIRE(promised_dowry > 0);
    REQUIRE(world.family_regency(story.third_house) != nullptr);
    REQUIRE(world.family_dispute(story.council_house) != nullptr);

    auto summary = summary_from_world(world);
    summary.scenario = content::kDynastyScenarioKey;
    auto save = deserialize_save(serialize_save(world, history.pending_internal(), summary));
    REQUIRE(save.has_value());
    REQUIRE(session.save_error(save.value().world).empty());
    auto resumed = content::assemble_session(
        session, std::move(save.value().world), std::move(save.value().pending_internal));
    const auto compare_resume = [&] {
        CAPTURE(world.today().days());
        CHECK(resumed.world().compute_hash() == world.compute_hash());
        CHECK(std::ranges::equal(resumed.pending_internal(), history.pending_internal()));
    };
    std::size_t replayed = 0;
    const auto step = [&] {
        recorded_tick();
        replayed += test::replay_saved_day(resumed, history.command_log());
        compare_resume();
    };
    const auto submit = [&](const Command& command) {
        REQUIRE(history.submit(command));
        step();
        REQUIRE(history.last_report().external_commands.applied == 1);
    };
    compare_resume();

    const auto groom_account = economy::AccountRef::of(story.groom_house);
    const auto bride_account = economy::AccountRef::of(story.bride_house);
    const auto prior_groom_money = world.treasury(groom_account);
    const auto prior_bride_money = world.treasury(bride_account);
    submit(
        Command{story.bride_house, cmd::RespondMarriage{negotiation, family::NegotiationResult::Accepted}});

    CHECK(world.family_negotiation_of(story.groom) == nullptr);
    const auto* engagement = world.family_betrothal_of(story.groom);
    REQUIRE(engagement != nullptr);
    CHECK(engagement->origin == family::BetrothalOrigin::Negotiation);
    const auto wedding = engagement->wedding_not_before + 1;
    while (world.today() < wedding) {
        step();
    }

    const auto* marriage = world.family_marriage_of(story.groom);
    REQUIRE(marriage != nullptr);
    CHECK(marriage->bride == story.bride);
    CHECK(marriage->state == family::MarriageState::Active);
    CHECK(people.spouse[story.groom.index()] == story.bride);
    CHECK(marriage->dowry_kop == promised_dowry);
    CHECK(world.treasury(groom_account) == prior_groom_money + promised_dowry);
    CHECK(world.treasury(bride_account) == prior_bride_money - promised_dowry);
    const auto marriage_id = marriage->id;
    const auto honor = houses.honor[story.groom_house.index()];
    const auto opinion = world.get_opinion(story.bride_head, story.groom);
    const auto refund = economy::mul_permille(promised_dowry, rules.consequences.tonsure_refund_permille);
    REQUIRE(refund > 0);
    submit(Command{story.groom_house, cmd::Tonsure{story.bride}});

    CHECK(world.is_tonsured(story.bride));
    CHECK_FALSE(people.spouse[story.groom.index()].valid());
    CHECK_FALSE(people.spouse[story.bride.index()].valid());
    CHECK(houses.honor[story.groom_house.index()] == honor - rules.consequences.tonsure_honor);
    CHECK(world.get_opinion(story.bride_head, story.groom) < opinion);
    const auto* closed = world.find_family_marriage(marriage_id);
    REQUIRE(closed != nullptr);
    CHECK(closed->state == family::MarriageState::Closed);
    CHECK(closed->end_reason == family::MarriageEndReason::Tonsure);
    CHECK(closed->refunded_kop == refund);
    CHECK(world.treasury(groom_account) == prior_groom_money + promised_dowry - refund);
    CHECK(world.treasury(bride_account) == prior_bride_money - promised_dowry + refund);

    while (world.today() < kMajority) {
        step();
    }
    CHECK(world.family_regency(story.third_house) == nullptr);
    CHECK(family_acting_head(world, story.third_house) == story.ward);
    const auto notes = world.query_chronicle(story.third_house, kStart, world.today(), ChronicleKind::Note);
    CHECK(std::ranges::count(notes, kNoteRegencyEnded, &ChronicleEntry::param) == 1);

    CHECK(world.family_dispute(story.council_house) == nullptr);
    const auto winner = houses.head[story.council_house.index()];
    REQUIRE((winner == story.older_claimant || winner == story.younger_claimant));
    const auto loser = winner == story.older_claimant ? story.younger_claimant : story.older_claimant;
    CHECK(world.get_opinion(loser, winner) < core::Fixed32{});
    CHECK(houses.unity[story.council_house.index()] <
          story.world.dynasties().unity[story.council_house.index()]);
    test::require_valid(world);
    CHECK(replayed == 2);  // Only the answer and tonsure fall after the saved negotiation.

    const auto replay = deserialize_replay(serialize_replay(recorder.finish(history)));
    REQUIRE(replay.has_value());
    auto playback = content::assemble_session(session, story.world);
    const auto result = play_replay(playback, replay.value());
    CAPTURE(result.error);
    REQUIRE(result.ok);
    CHECK(playback.world().compute_hash() == world.compute_hash());
    CHECK(std::ranges::equal(playback.pending_internal(), history.pending_internal()));
}
