#include "pat/core/fixed.hpp"
#include "pat/sim/court/appointment.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

#include "world_fixture.hpp"

namespace {

using namespace pat::sim;
using namespace pat::sim::court;
using pat::core::Fixed32;
using pat::core::StringId;

constexpr Date kToday = Date::from_ymd(1703, 5, 20);
constexpr OfficeTypeId kOrderly = 2;
constexpr OfficeTypeId kFavourite = 13;

struct Scene {
    World world{kToday, 387};
    CourtRules rules = CourtRules::defaults();
    CharacterId emperor;

    Scene() {
        REQUIRE(world.enable_dynasty_mode());
        emperor = person(house(), {});
        REQUIRE(world.set_dynasty_head(DynastyId(0), emperor));
    }

    DynastyId house(std::int32_t honor = 0) {
        const auto id =
            world.create_dynasty(StringId(static_cast<std::uint32_t>(world.dynasties().size() + 1)));
        REQUIRE(id.valid());
        world.add_honor(id, honor);
        return id;
    }

    CharacterId person(DynastyId house_id, Fixed32 martial, Fixed32 intrigue = {}) {
        CharacterInit init;
        init.dynasty = house_id;
        init.sex = Sex::Male;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        init.skills[static_cast<std::size_t>(Skill::Martial)] = martial;
        init.skills[static_cast<std::size_t>(Skill::Intrigue)] = intrigue;
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    OfficeDef& office() { return rules.offices[kOrderly - 1]; }

    Vacancy vacancy(std::uint32_t locus = 0, std::int32_t open_days = 0) {
        const auto id = world.add_court_vacancy({.type = kOrderly,
                                                 .locus = locus,
                                                 .opened = kToday - open_days,
                                                 .decide_by = kToday,
                                                 .previous_holder = {}});
        REQUIRE(id.has_value());
        return *world.find_court_vacancy(*id);
    }

    PetitionId petition(const Vacancy& vacancy,
                        DynastyId house_id,
                        CharacterId candidate,
                        economy::Kopecks gift = 0,
                        std::uint8_t flags = 0) {
        const auto id = world.add_court_petition({.vacancy = vacancy.id,
                                                  .petitioner = house_id,
                                                  .candidate = candidate,
                                                  .submitted = kToday,
                                                  .gift_kop = gift,
                                                  .flags = flags});
        REQUIRE(id.has_value());
        return *id;
    }
};

}  // namespace

TEST_CASE("court appointment: the eight terms explain the exact score retained for the decision") {
    Scene scene;
    const auto house_id = scene.house(159);
    const auto candidate = scene.person(house_id, Fixed32::from_ratio(13, 2), Fixed32::from_ratio(5, 2));
    const auto favourite = scene.person(house_id, {});
    REQUIRE(scene.world.set_dynasty_head(house_id, favourite));
    REQUIRE(scene.world.add_court_office(
        {.type = kFavourite, .holder = favourite, .appointer = {}, .since = kToday, .patron = {}}));
    REQUIRE(
        scene.world.set_court_favor({.dynasty = house_id, .favor_x100 = 5050, .party = Party::OldNobility}));
    REQUIRE(scene.world.add_opinion(scene.emperor, candidate, Fixed32::from_ratio(-21, 2), 401));
    scene.office().skill_weights[static_cast<std::size_t>(Skill::Martial)] = 1;
    scene.rules.balance.opinion_weight_permille = 300;

    const auto vacancy = scene.vacancy();
    const auto petition_id =
        scene.petition(vacancy, house_id, candidate, 12'600, kPetitionParty | kPetitionService);
    const auto* petition = scene.world.find_court_petition(petition_id);
    const auto preview =
        office_score(scene.world, scene.rules, scene.office(), candidate, scene.emperor, false, petition);
    CHECK(preview.terms == std::array<std::int32_t, kDecisionTerms>{9, 15, -3, 3, -15, 2, 15, 17});
    CHECK(preview.score == 43);

    const auto decision = appointment_decision(scene.world, scene.rules, vacancy, scene.emperor);
    REQUIRE(decision.has_value());
    REQUIRE(decision->result == DecisionResult::Appointed);
    REQUIRE(decision->contenders.size() == 1);
    CHECK(decision->contenders.front() == preview);

    const auto details = office_score_breakdown(decision->contenders.front());
    CHECK(details.is_consistent());
    CHECK(details.root().code == 14000);
    CHECK(details.total() == 43 * Fixed32::one_raw);
    for (std::size_t i = 0; i < preview.terms.size(); ++i) {
        const auto node = details.find(static_cast<std::uint16_t>(14001 + i));
        REQUIRE(node != economy::kNoNode);
        CHECK(details.node(node).value == preview.terms[i] * Fixed32::one_raw);
    }
}

TEST_CASE("court appointment: self nominations are capped and ties use honor then character ID") {
    Scene scene;
    scene.office().skill_weights.fill(0);
    scene.rules.balance.rank_cap = 0;
    scene.rules.balance.candidate_prefilter = 2;
    const auto lower = scene.person(scene.house(100), Fixed32::from_int(6));
    const auto high_house = scene.house(150);
    const auto first = scene.person(high_house, Fixed32::from_int(6));
    const auto second = scene.person(high_house, Fixed32::from_int(6));
    REQUIRE(lower < first);
    auto vacancy = scene.vacancy();

    auto decision = appointment_decision(scene.world, scene.rules, vacancy, scene.emperor);
    REQUIRE(decision.has_value());
    REQUIRE(decision->contenders.size() == 2);
    CHECK(decision->contenders[0].candidate == first);
    CHECK(decision->contenders[1].candidate == second);
    CHECK(decision->contenders[0].score == decision->contenders[1].score);
    CHECK(decision->result == DecisionResult::Postponed);

    const auto tied_score = decision->contenders[0].score;
    scene.rules.balance.min_utility = tied_score;
    decision = appointment_decision(scene.world, scene.rules, vacancy, scene.emperor);
    REQUIRE(decision.has_value());
    CHECK(decision->result == DecisionResult::Appointed);

    scene.rules.balance.min_utility = tied_score + 1;
    vacancy.postponed = static_cast<std::uint8_t>(scene.rules.balance.max_postponements);
    REQUIRE(scene.world.update_court_vacancy(vacancy));
    decision = appointment_decision(scene.world, scene.rules, vacancy, scene.emperor);
    REQUIRE(decision.has_value());
    CHECK(decision->result == DecisionResult::Appointed);
}

TEST_CASE(
    "court appointment: the player's petition displaces the lowest explanation and no nominee repeats") {
    Scene scene;
    const auto npc_house = scene.house();
    const auto first = scene.person(npc_house, Fixed32::from_int(15));
    for (int i = 0; i < 4; ++i)
        (void)scene.person(npc_house, Fixed32::from_int(12));
    const auto player_house = scene.house();
    const auto player = scene.person(player_house, Fixed32::from_int(6));
    REQUIRE(scene.world.set_dynasty_head(player_house, player));
    pat::test::start_game(scene.world, player_house);
    REQUIRE(scene.world.set_court_favor({.dynasty = player_house, .favor_x100 = 0}));
    const auto vacancy = scene.vacancy();
    const auto npc_petition = scene.petition(vacancy, npc_house, first, 25'000);
    const auto player_petition = scene.petition(vacancy, player_house, player);

    auto decision = appointment_decision(scene.world, scene.rules, vacancy, scene.emperor);
    REQUIRE(decision.has_value());
    REQUIRE(decision->contenders.size() == kDecisionContenders);
    CHECK(decision->contenders.front().petition == npc_petition);
    CHECK(decision->contenders.back().petition == player_petition);
    CHECK(std::ranges::count(decision->contenders, first, &Contender::candidate) == 1);

    REQUIRE(scene.world.remove_court_petition(player_petition));
    decision = appointment_decision(scene.world, scene.rules, vacancy, scene.emperor);
    REQUIRE(decision.has_value());
    CHECK(std::ranges::find(decision->contenders, player, &Contender::candidate) ==
          decision->contenders.end());
}

TEST_CASE("court appointment: relaxation observes the day, exact skill limits and hard denials") {
    Scene scene;
    scene.rules.balance.min_utility = -1000;
    scene.rules.balance.exceptional_max_skill_gap = 1;
    const auto candidate = scene.person(scene.house(), Fixed32::from_int(5));
    const auto below = scene.person(scene.house(1000), Fixed32::from_ratio(49, 10));
    const auto tonsured = scene.person(scene.house(1000), Fixed32::from_int(6));
    REQUIRE(scene.world.set_family_status(
        {.character = tonsured, .flags = family::kPersonTonsured, .tonsured_on = kToday}));
    const auto recent = scene.vacancy(0, scene.rules.balance.relax_after_days - 1);
    const auto old = scene.vacancy(1, scene.rules.balance.relax_after_days);

    auto decision = appointment_decision(scene.world, scene.rules, recent, scene.emperor);
    REQUIRE(decision.has_value());
    CHECK(decision->result == DecisionResult::NoCandidate);
    CHECK(decision->contenders.empty());

    decision = appointment_decision(scene.world, scene.rules, old, scene.emperor);
    REQUIRE(decision.has_value());
    REQUIRE(decision->contenders.size() == 1);
    CHECK(decision->result == DecisionResult::Appointed);
    CHECK(decision->exceptional);
    CHECK(decision->contenders.front().candidate == candidate);
    CHECK(decision->contenders.front() ==
          office_score(scene.world, scene.rules, scene.office(), candidate, scene.emperor, true));

    scene.world.set_character_skill(below, Skill::Martial, Fixed32::from_int(6));
    decision = appointment_decision(scene.world, scene.rules, old, scene.emperor);
    REQUIRE(decision.has_value());
    REQUIRE(decision->contenders.size() == 1);
    CHECK_FALSE(decision->exceptional);
    CHECK(decision->contenders.front().candidate == below);
    CHECK_FALSE(appointment_decision(scene.world, scene.rules, old, {}).has_value());
}
TEST_CASE("court appointment: a later feud disqualifies a petition in the exceptional pool") {
    Scene scene;
    scene.rules.balance.min_utility = -1000;
    scene.rules.balance.exceptional_max_skill_gap = 1;
    const auto house = scene.house();
    const auto head = scene.person(house, {});
    REQUIRE(scene.world.set_dynasty_head(house, head));
    const auto candidate = scene.person(house, Fixed32::from_int(5));
    const auto vacancy = scene.vacancy(0, scene.rules.balance.relax_after_days);
    const auto petition = scene.petition(vacancy, house, candidate);

    const auto before = appointment_decision(scene.world, scene.rules, vacancy, scene.emperor);
    REQUIRE(before.has_value());
    REQUIRE(before->result == DecisionResult::Appointed);
    REQUIRE(before->exceptional);
    REQUIRE(before->contenders.size() == 1);
    CHECK(before->contenders.front().petition == petition);

    REQUIRE(scene.world.set_feud_level(head, candidate, FeudLevel::Feud, kToday));
    const auto after = appointment_decision(scene.world, scene.rules, vacancy, scene.emperor);
    REQUIRE(after.has_value());
    CHECK(after->result == DecisionResult::NoCandidate);
    CHECK(after->contenders.empty());
    CHECK(scene.world.find_court_petition(petition) != nullptr);
}
