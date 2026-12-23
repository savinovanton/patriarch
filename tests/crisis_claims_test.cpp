#include "pat/sim/command.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/religion/rules.hpp"
#include "pat/sim/runner.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/traits.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <memory>

namespace {

using namespace pat::sim;
using namespace pat::sim::crisis;
using pat::core::Fixed32;

constexpr auto kToday = Date::from_ymd(1703, 5, 20);
constexpr DynastyId kLine{0};
constexpr DynastyId kRival{1};
constexpr DynastyId kAllied{2};
constexpr DynastyId kNeutral{3};

struct Fixture {
    World world{kToday, 1703};
    CrisisRules crisis = CrisisRules::defaults();
    SuccessionRules succession = SuccessionRules::defaults();
    CharacterId emperor;
    CommandContent content{};

    Fixture() {
        REQUIRE(world.enable_dynasty_mode());
        for (const auto house : {kLine, kRival, kAllied, kNeutral}) {
            REQUIRE(world.create_dynasty(pat::core::StringId(house.value() + 1U)) == house);
        }
        emperor = person(kLine, 50);
        Realm realm;
        realm.enabled = 1;
        realm.throne_house = kLine;
        realm.line_house = kLine;
        realm.emperor = emperor;
        realm.reign_start = kToday - 10;
        realm.guard_control_x100 = 4000;
        REQUIRE(world.set_crisis_realm(realm));
        content.crisis = &crisis;
        content.succession = &succession;
    }

    CharacterId person(DynastyId house, int age, CharacterId father = {}, Sex sex = Sex::Male) {
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = Date::from_ymd(kToday.year() - age, 1, 1);
        init.sex = sex;
        init.father = father;
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    [[nodiscard]] ClaimStrength score(CharacterId claimant, economy::Breakdown* explanation = nullptr) const {
        return claim_strength(world, claimant, emperor, content, explanation);
    }

    void support(DynastyId house, CharacterId claimant) {
        REQUIRE(world.set_crisis_claim_support({house, claimant, kToday}, true));
    }

    void council_seat(CharacterId holder, std::uint32_t locus) {
        court::Office row;
        row.type = 12;  // duma_boyar
        row.locus = locus;
        row.holder = holder;
        row.since = kToday;
        REQUIRE(world.add_court_office(row));
    }

    PlotId plot(CharacterId claimant, DynastyId organizer_house, std::int16_t access) {
        Plot row;
        row.organizer = organizer_house;
        row.organizer_char = person(organizer_house, 36);
        row.candidate = claimant;
        row.target = emperor;
        row.created = kToday;
        const auto id = world.add_crisis_plot(row);
        REQUIRE(id);
        const auto* member = world.find_crisis_plot_member(*id, row.organizer_char);
        REQUIRE(member != nullptr);
        auto updated = *member;
        updated.contrib[static_cast<std::size_t>(Contribution::Access)] = access;
        REQUIRE(world.update_crisis_plot_member(updated));
        return *id;
    }
};

std::int64_t term_value(const economy::Breakdown& explanation, std::uint16_t code) {
    const auto node = explanation.find(code);
    REQUIRE(node != economy::kNoNode);
    return explanation.node(node).value;
}

std::int32_t points_raw(std::int32_t hundredths) {
    return Fixed32::from_ratio(hundredths, 100).raw();
}

}  // namespace

TEST_CASE("throne claims: kinship and appointment use the E7 blood degree and E8 order") {
    Fixture f;
    const auto first = f.person(kLine, 20, f.emperor);
    const auto second = f.person(kLine, 20, f.emperor);
    const auto minor = f.person(kLine, 8, f.emperor);
    CHECK(f.score(first).strength_x100 == 6000);
    CHECK(f.score(first).rank == 1);
    CHECK(f.score(second).rank == 2);
    CHECK(f.score(second).strength_x100 == 5300);
    CHECK(f.score(minor).rank == 3);
    CHECK(f.score(minor).blood);

    family::SuccessionState designation;
    designation.dynasty = kLine;
    designation.designated_heir = second;
    REQUIRE(f.world.set_family_succession(designation));
    CHECK(f.score(second).strength_x100 == 6300);
    f.world.set_dynasty_succession_law(kLine, SuccessionLaw::Appointment);
    CHECK(f.score(second).strength_x100 == 8300);
    CHECK(f.score(second).rank == 2);

    family::PersonStatus status;
    status.character = first;
    status.flags = family::kPersonDisowned;
    status.disowned_on = kToday;
    REQUIRE(f.world.set_family_status(status));
    CHECK_FALSE(f.score(first).blood);
    CHECK(f.score(first).rank == 0);

    auto realm = f.world.crisis().realm;
    realm.emperor = {};
    realm.interregnum_since = kToday;
    realm.interregnum_until = kToday + 90;
    realm.interregnum_reason = InterregnumReason::Contested;
    realm.phase = kCoupWindowPhase;
    realm.max_phase = kCoupWindowPhase;
    REQUIRE(f.world.set_crisis_realm(realm));
    REQUIRE(f.world.die(f.emperor, CauseOfDeath::Illness));
    f.content.succession = nullptr;
    CHECK(f.score(second).blood);  // The actual predecessor may be archived.
    const auto vacant = claim_strength(f.world, second, {}, f.content);
    CHECK_FALSE(vacant.blood);
    CHECK(vacant.rank > 0);
}

TEST_CASE("throne claims: a blessing contributes whole points and only cancels an existing penalty") {
    Fixture f;
    const auto claimant = f.person(kRival, 34);
    const auto spouse = f.person(kLine, 25, f.emperor, Sex::Female);
    REQUIRE(f.world.marry(claimant, spouse));
    auto rules = religion::ReligionRules::defaults();
    economy::Breakdown score, blessing;
    const auto evaluate = [&] {
        const auto result = claim_strength(f.world, claimant, f.emperor, f.content, &score, &blessing);
        CHECK(score.is_consistent());
        CHECK(f.score(claimant).strength_x100 == result.strength_x100);
        return result.strength_x100;
    };
    const auto baseline = evaluate();
    REQUIRE(baseline == 500);
    CHECK(term_value(score, 16010) == points_raw(baseline));  // Founding prestige.
    CHECK(blessing.empty());
    f.content.religion = &rules;
    CHECK(evaluate() == baseline);
    CHECK(blessing.empty());

    REQUIRE(f.world.enable_religion(rules));
    auto church = f.world.religion().church;
    church.authority_x100 = 6000;
    church.head_form = religion::HeadForm::Locum;
    REQUIRE(f.world.set_church_state(church));
    auto faith = f.world.dynasty_faith(kRival);
    faith.favor_x100 = 6000;
    REQUIRE(f.world.set_dynasty_faith(faith));
    CHECK(evaluate() == baseline + 1000);
    REQUIRE(blessing.is_consistent());
    CHECK(blessing.total() == points_raw(2500));
    CHECK(term_value(score, 16009) == points_raw(1000));
    CHECK(term_value(score, 21600) == blessing.total());
    CHECK(score.node(score.find(21600)).parent == score.find(16009));
    CHECK(term_value(score, 16021) == points_raw(-1500));
    CHECK(score.node(score.find(16021)).factor_permille == 400);
    CHECK(score.find(16020) == economy::kNoNode);
    church.head_form = religion::HeadForm::Patriarch;
    REQUIRE(f.world.set_church_state(church));
    CHECK(evaluate() == baseline + 1400);

    SUBCASE("a runner lends the same rules as its simulation, including a custom claim weight") {
        f.crisis.claims.support_w_church_pm = 750;
        SimulationConfig config;
        config.crisis_rules = std::make_shared<const CrisisRules>(f.crisis);
        config.religion_rules = std::make_shared<const religion::ReligionRules>(rules);
        SimulationRunner runner(Simulation(f.world, config));
        const auto snapshot = runner.latest_snapshot();
        const auto installed = runner.installed_rules();
        const auto result = claim_strength(*snapshot, claimant, f.emperor, installed);
        CHECK(result.strength_x100 == baseline + 2700);
        CHECK(evaluate() == result.strength_x100);
    }
    SUBCASE("at the threshold the relief is capped at the remaining outside-line penalty") {
        church.authority_x100 = 10000;
        REQUIRE(f.world.set_church_state(church));
        faith.favor_x100 = 3999;
        REQUIRE(f.world.set_dynasty_faith(faith));
        CHECK(evaluate() == baseline + 1500);
        CHECK(score.find(16020) == economy::kNoNode);
        faith.favor_x100 = 4000;
        REQUIRE(f.world.set_dynasty_faith(faith));
        CHECK(evaluate() == baseline + 2600);
        CHECK(term_value(score, 16020) == points_raw(1000));
        CHECK(term_value(score, 16011) == points_raw(-500));
        f.crisis.claims.penalty_outside_line = -20;
        CHECK(evaluate() == baseline + 3100);
        CHECK(term_value(score, 16020) == points_raw(500));
        CHECK(term_value(score, 16011) == 0);
    }
    SUBCASE("Schism removes the blessing and relief, even with a zero threshold") {
        rules.blessing_soften_min = 0;
        faith.stance = religion::FaithStance::Schism;
        faith.faith = rules.stance_costs[0].faith;
        faith.favor_x100 = 3000;
        REQUIRE(f.world.set_dynasty_faith(faith));
        CHECK(evaluate() == baseline);
        CHECK(term_value(score, 16009) == 0);
        CHECK(score.find(16020) == economy::kNoNode);
        CHECK(blessing.is_consistent());
    }
    SUBCASE("missing rules never leave a stale blessing in a reused explanation") {
        f.content.religion = nullptr;
        CHECK(evaluate() == baseline);
        CHECK(blessing.empty());
        CHECK(score.find(21600) == economy::kNoNode);
    }
}

TEST_CASE("throne claims: marriage and occupied Duma seats give additive relief") {
    Fixture f;
    const auto claimant = f.person(kRival, 34);
    const auto bride = f.person(kLine, 24, f.emperor, Sex::Female);
    REQUIRE(f.world.marry(claimant, bride));
    f.council_seat(f.emperor, 0);
    f.council_seat(f.person(kAllied, 45), 1);
    f.council_seat(f.person(kNeutral, 39), 2);
    f.support(kAllied, claimant);
    f.support(kNeutral, bride);

    economy::Breakdown explanation;
    const auto score = f.score(claimant, &explanation);
    CHECK(score.marriage);
    CHECK_FALSE(score.blood);
    CHECK(score.rank == 0);
    CHECK(score.strength_x100 == 2333);
    CHECK(f.score(claimant).strength_x100 == score.strength_x100);
    CHECK(explanation.root().code == 16000);
    CHECK(explanation.root().unit == economy::Unit::Points);
    CHECK(explanation.is_consistent());
    CHECK(term_value(explanation, 16002) == points_raw(1500));
    CHECK(term_value(explanation, 16006) == 0);
    CHECK(term_value(explanation, 16007) == points_raw(500));
    CHECK(term_value(explanation, 16011) == points_raw(-167));
    CHECK(term_value(explanation, 16014) == points_raw(-3000));
    CHECK(term_value(explanation, 16015) == points_raw(1500));

    f.support(kNeutral, claimant);
    CHECK(f.score(claimant, &explanation).strength_x100 == 3000);
    CHECK(term_value(explanation, 16011) == 0);
    CHECK(explanation.is_consistent());
}

TEST_CASE("throne claims: house support uses the weight of living party members") {
    Fixture f;
    const auto claimant = f.person(kLine, 20, f.emperor);
    const auto rival = f.person(kRival, 35);
    (void)f.person(kAllied, 44);
    const auto last_neutral = f.person(kNeutral, 39);

    CourtRules court_rules = CourtRules::defaults();
    court_rules.balance.party_base_weight = 30;
    court_rules.balance.party_honor_cap = 600;
    court_rules.balance.party_honor_div = 8;
    f.content.court = &court_rules;
    f.crisis.claims.support_houses_max = 13;
    f.world.add_honor(kLine, -10);
    f.world.add_honor(kRival, 800);
    f.world.add_honor(kAllied, 500);
    f.world.add_honor(kNeutral, 400);

    court::Favor crown;
    crown.dynasty = kLine;
    crown.party = court::Party::OldNobility;
    REQUIRE(f.world.set_court_favor(crown));
    court::Favor supporter;
    supporter.dynasty = kRival;
    supporter.party = court::Party::NewService;
    REQUIRE(f.world.set_court_favor(supporter));
    court::Favor nonpartisan;
    nonpartisan.dynasty = kAllied;
    nonpartisan.favor_x100 += 1;
    REQUIRE(f.world.set_court_favor(nonpartisan));
    court::Favor extinct;
    extinct.dynasty = kNeutral;
    extinct.party = court::Party::NewService;
    REQUIRE(f.world.set_court_favor(extinct));

    f.support(kLine, rival);
    f.support(kRival, claimant);
    f.support(kAllied, claimant);
    f.support(kNeutral, claimant);
    REQUIRE(f.world.die(last_neutral, CauseOfDeath::Illness));
    REQUIRE(f.world.dynasty_extinct(kNeutral));
    REQUIRE(f.world.court_favor_row(kNeutral) != nullptr);
    REQUIRE(f.world.find_crisis_claim_support(kNeutral) != nullptr);

    economy::Breakdown explanation;
    // The crown contributes 30 to the denominator, the rival contributes 105 to both sums.
    CHECK(f.score(claimant, &explanation).strength_x100 == 7011);
    CHECK(term_value(explanation, 16006) == points_raw(1011));
    CHECK(explanation.is_consistent());

    court_rules.balance.party_base_weight = 0;
    court_rules.balance.party_honor_cap = 0;
    CHECK(f.score(claimant, &explanation).strength_x100 == 6000);
    CHECK(term_value(explanation, 16006) == 0);
    CHECK(explanation.is_consistent());

    // Larger legal weights require a 64-bit numerator even with only two supporters.
    nonpartisan.party = court::Party::OldNobility;
    REQUIRE(f.world.set_court_favor(nonpartisan));
    f.world.add_honor(kRival, 9000);
    f.world.add_honor(kAllied, 9000);
    court_rules.balance.party_base_weight = 100000;
    court_rules.balance.party_honor_cap = 100000;
    court_rules.balance.party_honor_div = 1;
    f.crisis.claims.support_houses_max = 100;
    CHECK(f.score(claimant, &explanation).strength_x100 == 10000);
    CHECK(term_value(explanation, 16006) == points_raw(6868));
    CHECK(explanation.is_consistent());
}

TEST_CASE("throne claims: force depends on guard access and separate houses before pressing") {
    Fixture f;
    const auto claimant = f.person(kRival, 33);
    const auto smaller = f.plot(claimant, kRival, 20);
    const auto larger = f.plot(claimant, kAllied, 80);
    f.crisis.balance.guard_access_to_guard_pm = 500;
    CHECK(plot_guard_pull_x100(f.world, smaller, f.crisis) == 1000);
    CHECK(plot_guard_pull_x100(f.world, larger, f.crisis) == 4000);
    f.crisis.balance.guard_access_to_guard_pm = 750;
    CHECK(plot_guard_pull_x100(f.world, larger, f.crisis) == 4000);  // capped by guard control
    f.support(kRival, claimant);
    CHECK_FALSE(f.score(claimant).force);
    f.support(kAllied, claimant);
    CHECK(f.world.find_crisis_claim(claimant) == nullptr);
    CHECK(f.score(claimant).force);

    economy::Breakdown explanation;
    CHECK(f.score(claimant, &explanation).strength_x100 == 0);
    CHECK(explanation.is_consistent());
    CHECK(term_value(explanation, 16005) == points_raw(600));
    CHECK(term_value(explanation, 16018) == points_raw(1000));
    CHECK(term_value(explanation, 16013) == points_raw(900));

    REQUIRE(f.world.remove_crisis_plot(larger));
    CHECK_FALSE(f.score(claimant).force);
}

TEST_CASE("throne claims: penalties and the upper clamp remain visible") {
    Fixture f;
    const auto child = f.person(kLine, 27, f.emperor);
    f.world.set_character_legitimacy(child, Legitimacy::Illegitimate);
    TraitCatalog traits;
    traits.definitions.emplace_back().id = 1;
    traits.definitions.back().key = "disgraced";
    f.content.traits = &traits;
    REQUIRE(f.world.set_character_traits(child, std::array<std::uint16_t, 1>{1}));
    economy::Breakdown explanation;

    const auto score = f.score(child, &explanation);
    CHECK(score.blood);
    CHECK(score.rank == 0);
    CHECK(score.strength_x100 == 2000);
    CHECK(term_value(explanation, 16012) == points_raw(-2500));
    CHECK(explanation.is_consistent());

    f.crisis.claims.blood[0] = 100;
    f.crisis.claims.legal[0] = 80;
    f.succession.illegitimate_inherit = true;
    CHECK(f.score(child, &explanation).strength_x100 == 10000);
    CHECK(term_value(explanation, 16013) == points_raw(-6000));
    CHECK(explanation.is_consistent());
}
