#include "pat/sim/command_log.hpp"
#include "pat/sim/court/appointment.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/relations_causes.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>

namespace {

using namespace pat::sim;
using pat::core::Fixed32;

constexpr auto kStart = Date::from_ymd(1703, 5, 20);
constexpr DynastyId kCrown(0);
constexpr DynastyId kHouse(1);
constexpr court::OfficeTypeId kVoivode = 5;
constexpr std::uint16_t kAmbitious = 1;
constexpr std::uint16_t kProud = 9;

struct Scene {
    World world{kStart, 759};
    CourtRules court_rules = CourtRules::defaults();
    RelationsRules relations_rules = RelationsRules::defaults();
    CharacterId emperor;
    CharacterId founder;
    CharacterId head;

    explicit Scene(int head_skill = 0) {
        REQUIRE(world.enable_dynasty_mode());
        REQUIRE(world.create_dynasty({}) == kCrown);
        REQUIRE(world.create_dynasty({}) == kHouse);
        emperor = person(1650, 0, {}, kCrown);
        founder = person(1625, 0);
        head = person(1650, head_skill, founder);
        REQUIRE(world.set_dynasty_head(kCrown, emperor));
        REQUIRE(world.set_dynasty_head(kHouse, head));
        REQUIRE(world.enable_economy(kCrown));
    }

    CharacterId person(int born, int skill, CharacterId father = {}, DynastyId dynasty = kHouse) {
        CharacterInit init;
        init.dynasty = dynasty;
        init.birth_date = Date::from_ymd(born, 1, 1);
        init.father = father;
        init.skills.fill(Fixed32::from_int(skill));
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    ProvinceId province() {
        const auto id = world.create_province({}, {}, Fixed32::from_int(100));
        REQUIRE(id.valid());
        REQUIRE(world.set_province_owner_kind(id, economy::OwnerKind::Crown));
        return id;
    }

    Command assign(ProvinceId place, CharacterId recipient, DynastyId actor = kCrown) const {
        return {actor, cmd::AssignOffice{kVoivode, place.value(), recipient, 0, head}};
    }

    cmd::DecideAppointment decide(ProvinceId place, CharacterId recipient, economy::Kopecks gift = 0) {
        const auto id = world.add_court_vacancy({.type = kVoivode,
                                                 .locus = place.value(),
                                                 .opened = world.today(),
                                                 .decide_by = world.today(),
                                                 .previous_holder = {}});
        REQUIRE(id.has_value());
        if (gift > 0) {
            REQUIRE(world
                        .add_court_petition({.vacancy = *id,
                                             .petitioner = kHouse,
                                             .candidate = recipient,
                                             .submitted = world.today(),
                                             .gift_kop = gift})
                        .has_value());
        }
        const auto* vacancy = world.find_court_vacancy(*id);
        REQUIRE(vacancy != nullptr);
        auto decision = court::appointment_decision(world, court_rules, *vacancy, emperor);
        REQUIRE(decision.has_value());
        REQUIRE(decision->result == court::DecisionResult::Appointed);
        REQUIRE_FALSE(decision->contenders.empty());
        REQUIRE(decision->contenders.front().candidate == recipient);
        return *decision;
    }

    ApplyStats run(const Command& command, CommandSource source, bool with_relations = true) {
        CommandLog log;
        return process_commands(
            world,
            std::array{command},
            source,
            log,
            CommandContent{.court = &court_rules, .relations = with_relations ? &relations_rules : nullptr});
    }

    int cause(CharacterId from, CharacterId to, OpinionReason reason) const {
        const auto sources = world.opinion_sources(from, to);
        const auto found = std::ranges::find(sources, reason, &OpinionSource::reason);
        return found == sources.end() ? 0 : found->value.to_int();
    }
};

}  // namespace

TEST_CASE("court relations: direct appointment uses ambition, the ambitious trait, eligibility and score") {
    Scene s;
    const auto place = s.province();
    const auto recipient = s.person(1670, 12);
    CHECK(relations::reason_key(relations::kOfficePassedOver) == "relations.reason.code_43");
    const auto threshold = s.person(1670, 12);
    const auto ambitious = s.person(1670, 12);
    const auto proud = s.person(1670, 12);
    const auto below_threshold = s.person(1670, 12);
    const auto below_score = s.person(1670, 10);
    const auto too_young = s.person(1680, 20);
    s.world.set_character_ambition(threshold, Fixed32::from_int(40));
    s.world.set_character_ambition(proud, Fixed32::from_int(39));
    s.world.set_character_ambition(below_threshold, Fixed32::from_int(39));
    s.world.set_character_ambition(below_score, Fixed32::from_int(100));
    s.world.set_character_ambition(too_young, Fixed32::from_int(100));
    REQUIRE(s.world.set_character_traits(ambitious, std::array{kAmbitious}));
    REQUIRE(s.world.set_character_traits(proud, std::array{kProud}));

    REQUIRE(s.run(s.assign(place, recipient), CommandSource::External).applied == 1);
    for (const auto passed_over : {threshold, ambitious}) {
        CHECK(s.cause(passed_over, recipient, relations::kOfficePassedOver) == -8);
        CHECK(s.cause(passed_over, s.head, relations::kOfficePassedOver) == -4);
    }
    for (const auto other : {proud, below_threshold, below_score, too_young}) {
        CHECK(s.cause(other, recipient, relations::kOfficePassedOver) == 0);
        CHECK(s.cause(other, s.head, relations::kOfficePassedOver) == 0);
    }
}

TEST_CASE("court relations: a head who receives the office incurs only the recipient penalty") {
    Scene s(12);
    const auto place = s.province();
    const auto son = s.person(1674, 12, s.head);
    s.world.set_character_ambition(son, Fixed32::from_int(40));
    s.relations_rules.causes.office_passed_over = 7;

    REQUIRE(s.run(s.assign(place, s.head), CommandSource::External).applied == 1);
    CHECK(s.cause(son, s.head, relations::kOfficePassedOver) == -7);
    CHECK(s.cause(son, s.head, relations::kFavouritism) == 0);
}

TEST_CASE("court relations: an internal decision counts the winner's petition and applies each cause once") {
    Scene s;
    const auto place = s.province();
    const auto recipient = s.person(1670, 12, s.head);
    const auto peer = s.person(1671, 12, s.head);
    s.world.set_character_ambition(peer, Fixed32::from_int(40));
    economy::Kopecks gift = 0;
    SUBCASE("equally qualified brother") {}
    SUBCASE("the winner's gift makes the brother's score lower") {
        gift = 2 * s.court_rules.balance.gift_unit_kop;
    }

    const auto decision = s.decide(place, recipient, gift);
    REQUIRE(decision.contenders.size() == 2);
    REQUIRE(decision.contenders[1].candidate == peer);
    if (gift == 0) {
        CHECK(decision.contenders[0].score == decision.contenders[1].score);
    } else {
        CHECK(decision.contenders[0].score > decision.contenders[1].score);
    }

    const Command command{{}, decision};
    // The appointment emits two additional internal commands for opinion and favour.
    const auto stats = s.run(command, CommandSource::Internal);
    REQUIRE(stats.rejected == 0);
    REQUIRE(stats.applied == 3);
    CHECK(s.cause(peer, recipient, relations::kOfficePassedOver) == (gift == 0 ? -8 : 0));
    CHECK(s.cause(peer, s.head, relations::kOfficePassedOver) == (gift == 0 ? -4 : 0));
    CHECK(s.cause(peer, recipient, relations::kFavouritism) == -2);
    CHECK(s.cause(peer, s.head, relations::kFavouritism) == -5);
    const auto hash = s.world.compute_hash();
    CHECK(s.run(command, CommandSource::Internal).rejected == 1);
    CHECK(s.world.compute_hash() == hash);
}

TEST_CASE("court relations: equally qualified exceptional nominees can also feel passed over") {
    Scene s;
    const auto place = s.province();
    const auto recipient = s.person(1670, 7);
    const auto peer = s.person(1671, 7);
    const auto ineligible = s.person(1672, 4);
    s.court_rules.balance.relax_after_days = 0;
    s.court_rules.balance.min_utility = 0;
    for (const auto other : {peer, ineligible})
        s.world.set_character_ambition(other, Fixed32::from_int(40));
    const auto decision = s.decide(place, recipient);
    REQUIRE(decision.exceptional);
    REQUIRE(decision.contenders.size() == 2);
    REQUIRE(decision.contenders.front().score == decision.contenders.back().score);
    REQUIRE(s.run({{}, decision}, CommandSource::Internal).rejected == 0);
    CHECK(s.cause(peer, recipient, relations::kOfficePassedOver) == -8);
    CHECK(s.cause(ineligible, recipient, relations::kOfficePassedOver) == 0);
}

TEST_CASE("court relations: favouritism stays in the recipient's kinship row and skips a prior holder") {
    Scene s;
    const auto prior = s.person(1654, 12, s.founder);
    const auto recipient = s.person(1656, 12, s.founder);
    const auto brother = s.person(1659, 12, s.founder);
    const auto son = s.person(1674, 12, s.head);
    const auto underage = s.person(1690, 12, s.head);
    const auto earlier = s.province();
    REQUIRE(s.run(s.assign(earlier, prior), CommandSource::External, false).applied == 1);
    SUBCASE("the earlier recipient still holds his office") {}
    SUBCASE("the earlier recipient resigned but his appointment remains in the chronicle") {
        const auto* office = s.world.court_office_at(kVoivode, earlier.value());
        REQUIRE(office != nullptr);
        const Command resign{kHouse, cmd::ResignOffice{office->id, cmd::OfficeResignReason::Voluntary}};
        REQUIRE(s.run(resign, CommandSource::External).applied == 1);
        CHECK(s.world.court_offices_of(prior).empty());
    }
    const auto place = s.province();

    REQUIRE(s.run(s.assign(place, recipient), CommandSource::External).applied == 1);
    CHECK(s.cause(brother, s.head, relations::kFavouritism) == -5);
    CHECK(s.cause(brother, recipient, relations::kFavouritism) == -2);
    for (const auto ignored : {prior, son, underage}) {
        CHECK(s.cause(ignored, s.head, relations::kFavouritism) == 0);
        CHECK(s.cause(ignored, recipient, relations::kFavouritism) == 0);
    }
}

TEST_CASE("court relations: appointment opinions respect separate reason caps") {
    Scene s;
    const auto place = s.province();
    const auto recipient = s.person(1670, 12, s.head);
    const auto peer = s.person(1671, 12, s.head);
    s.world.set_character_ambition(peer, Fixed32::from_int(40));
    REQUIRE(s.world.add_opinion(peer, recipient, Fixed32::from_int(-22), relations::kOfficePassedOver));
    REQUIRE(s.world.add_opinion(peer, s.head, Fixed32::from_int(-23), relations::kOfficePassedOver));
    REQUIRE(s.world.add_opinion(peer, recipient, Fixed32::from_int(-7), relations::kFavouritism));
    REQUIRE(s.world.add_opinion(peer, s.head, Fixed32::from_int(-18), relations::kFavouritism));

    REQUIRE(s.run(s.assign(place, recipient), CommandSource::External).applied == 1);
    CHECK(s.cause(peer, recipient, relations::kOfficePassedOver) == -24);
    CHECK(s.cause(peer, s.head, relations::kOfficePassedOver) == -24);
    CHECK(s.cause(peer, recipient, relations::kFavouritism) == -8);
    CHECK(s.cause(peer, s.head, relations::kFavouritism) == -20);
}

TEST_CASE("court relations: rejected or legacy appointments leave house causes untouched") {
    Scene s;
    const auto place = s.province();
    const auto recipient = s.person(1670, 12, s.head);
    const auto peer = s.person(1671, 12, s.head);
    s.world.set_character_ambition(peer, Fixed32::from_int(40));
    const auto before = s.world.compute_hash();

    CHECK(s.run(s.assign(place, recipient, kHouse), CommandSource::External).rejected == 1);
    CHECK(s.world.compute_hash() == before);
    SUBCASE("direct legacy appointment") {
        REQUIRE(s.run(s.assign(place, recipient), CommandSource::External, false).applied == 1);
    }
    SUBCASE("legacy internal decision") {
        const auto decision = s.decide(place, recipient);
        const auto ready = s.world.compute_hash();
        CHECK(s.run({{}, decision}, CommandSource::External).rejected == 1);
        CHECK(s.world.compute_hash() == ready);
        const auto stats = s.run({{}, decision}, CommandSource::Internal, false);
        REQUIRE(stats.rejected == 0);
        REQUIRE(stats.applied == 3);
    }
    for (const auto reason : {relations::kOfficePassedOver, relations::kFavouritism}) {
        CHECK(s.cause(peer, recipient, reason) == 0);
        CHECK(s.cause(peer, s.head, reason) == 0);
    }
}
