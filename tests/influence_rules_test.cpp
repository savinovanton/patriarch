#include "pat/content/influence_content.hpp"
#include "pat/data/content_schemas.hpp"
#include "pat/data/influence_schemas.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <limits>
#include <string>
#include <string_view>
#include <utility>

#include "court_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::sim;
using economy::Breakdown;

constexpr std::string_view kBalance = "balance/influence.pd";
constexpr DynastyId kHouse(0);

CharacterId new_member(World& world) {
    CharacterInit init;
    init.dynasty = kHouse;
    init.birth_date = Date::from_ymd(1670, 1, 1);
    const auto id = world.create_character(init);
    REQUIRE(id.valid());
    return id;
}

struct ModelHouse {
    World world{Date::from_ymd(1703, 5, 20), 768};
    CharacterId treasurer;
    InfluenceRules rules = InfluenceRules::defaults();
    MarriageRules marriage = MarriageRules::defaults();
    Breakdown breakdown;

    ModelHouse() {
        REQUIRE(world.enable_dynasty_mode());
        REQUIRE(world.create_dynasty(core::StringId(1)) == kHouse);
        world.add_honor(kHouse, marriage.ranks.min_honor[2]);
        world.set_dynasty_unity(kHouse, core::Fixed32::from_int(58));
        REQUIRE(world.set_court_favor(court::Favor{.dynasty = kHouse, .favor_x100 = 6200}));
        treasurer = new_member(world);
        add_office(11, treasurer);
        add_office(1, new_member(world));
    }

    void add_office(court::OfficeTypeId type, CharacterId holder) {
        court::Office office;
        office.type = type;
        office.holder = holder;
        office.since = world.today();
        REQUIRE(world.add_court_office(office));
    }

    InfluenceIncome income() {
        const InfluenceIncome computed = influence_income(world, rules, marriage, kHouse, &breakdown);
        CHECK(computed == influence_income(world, rules, marriage, kHouse));
        CHECK(breakdown.root().code == influence_term::kIncome);
        CHECK(breakdown.root().unit == economy::Unit::Hundredths);
        CHECK(breakdown.total() == computed.delta_x100);
        CHECK(breakdown.is_consistent());
        return computed;
    }

    void check_term(std::uint16_t code, std::int64_t value) const {
        const auto index = breakdown.find(code);
        CAPTURE(code);
        REQUIRE(index != economy::kNoNode);
        CHECK(breakdown.node(index).value == value);
    }
};

}  // namespace

TEST_CASE("influence rules: shipped exact hundredths match defaults and preserve existing content identity") {
    const auto source = court_fixture::shipped_source();
    data::MemorySource opt_in("influence");
    opt_in.add(std::string(kBalance), court_fixture::shipped_text(kBalance));
    const data::ContentSource* roots[] = {&source, &opt_in};
    const auto schema = data::content_schemas();
    const auto baseline = data::load_content(source, schema);
    REQUIRE(baseline.ok());
    const auto loaded = data::load_content(roots, schema);
    INFO(content::format_errors(loaded.errors));
    REQUIRE(loaded.ok());
    const auto result = content::build_influence_rules(loaded.registry);
    REQUIRE(result.has_value());
    const auto defaults = InfluenceRules::defaults();
    CHECK(result.value() == defaults);
    CHECK(result.value().hash() == defaults.hash());

    CHECK(loaded.registry.content_hash_excluding(data::kInfluenceRulesKind) ==
          baseline.registry.content_hash());
    for (const auto& table : baseline.registry.tables()) {
        for (const auto& object : table.objects()) {
            const auto* current = loaded.registry.find(object.object.kind, object.object.id);
            REQUIRE(current != nullptr);
            CHECK(current->id == object.id);
        }
    }
}

TEST_CASE("influence rules: balance overrides are validated and hashed in canonical office slot order") {
    auto text = court_fixture::shipped_text(kBalance);
    bool schema_error = false;
    bool rules_error = false;
    bool changed_hash = false;
    SUBCASE("trailing zeros and reordered offices keep the same typed hash") {
        court_fixture::replace_once(text, "unity_per_point = 0.01", "unity_per_point = 0.01000");
        court_fixture::replace_once(text,
                                    "bedchamberman = 0.4\n            orderly = 0.2",
                                    "orderly = 0.2\n            bedchamberman = 0.4");
    }
    SUBCASE("a single hundredth changes the rules hash") {
        court_fixture::replace_once(text, "bedchamberman = 0.4", "bedchamberman = 0.41");
        changed_hash = true;
    }
    SUBCASE("a fractional hundredth is rejected") {
        court_fixture::replace_once(text, "unity_per_point = 0.01", "unity_per_point = 0.011");
        schema_error = true;
    }
    SUBCASE("out-of-range permille is rejected by semantic validation") {
        court_fixture::replace_once(text, "favor_permille = 20", "favor_permille = 1001");
        rules_error = true;
    }
    SUBCASE("unknown office is rejected by the builder") {
        court_fixture::replace_once(text, "bedchamberman = 0.4", "unknown_office = 0.4");
        rules_error = true;
    }
    SUBCASE("rank list length is checked before assembly") {
        court_fixture::replace_once(text, "[0 0.25 0.5 1.0 1.5]", "[0 0.25 0.5 1.0]");
        rules_error = true;
    }

    auto source = court_fixture::shipped_source();
    source.add(std::string(kBalance), std::move(text));
    const auto loaded = data::load_content(source, data::content_schemas());
    if (schema_error) {
        REQUIRE(loaded.errors.size() == 1);
        CHECK(loaded.errors.front().diagnostic.code == data::ErrorCode::ValueOutOfRange);
        return;
    }
    INFO(content::format_errors(loaded.errors));
    REQUIRE(loaded.ok());
    const auto rules = content::build_influence_rules(loaded.registry);
    if (rules_error) {
        REQUIRE_FALSE(rules.has_value());
        REQUIRE(rules.error().size() == 1);
        CHECK(rules.error().front().diagnostic.code == data::ErrorCode::ContentRule);
        CHECK(rules.error().front().file == kBalance);
        return;
    }
    REQUIRE(rules.has_value());
    CHECK((rules.value().hash() != InfluenceRules::defaults().hash()) == changed_hash);
}

TEST_CASE("influence income: the model house gains 3.72 points with an additive explanation") {
    ModelHouse model;
    const auto initial = model.world.compute_hash();
    const auto result = model.income();
    CHECK(result == InfluenceIncome{372, 372, 0, 0, 372});
    model.check_term(influence_term::kHouse, 100);
    model.check_term(influence_term::kRank, 50);
    model.check_term(influence_term::kOffices, 190);
    model.check_term(influence_term::kOfficeFirst, 40);
    model.check_term(influence_term::kOfficeFirst + 10, 150);
    model.check_term(influence_term::kFavor, 24);
    model.check_term(influence_term::kUnity, 8);
    CHECK(model.world.compute_hash() == initial);

    const auto cap = influence_cap(model.world, model.rules, model.marriage, kHouse, &model.breakdown);
    CHECK(cap == 7600);
    CHECK(model.breakdown.root().code == influence_term::kCap);
    CHECK(model.breakdown.total() == cap);
    CHECK(model.breakdown.is_consistent());
    model.check_term(influence_term::kCapBase, 6000);
    model.check_term(influence_term::kCapRank, 1000);
    model.check_term(influence_term::kCapOffices, 600);
}

TEST_CASE("influence income: signed terms truncate toward zero before the monthly clamp") {
    ModelHouse model;
    REQUIRE(model.world.set_court_favor(court::Favor{.dynasty = kHouse, .favor_x100 = 4926}));
    model.world.set_dynasty_unity(kHouse, core::Fixed32::from_ratio(97, 2));
    CHECK(model.income().income_x100 == 338);
    model.check_term(influence_term::kFavor, -1);  // -1.48 hundredths
    model.check_term(influence_term::kUnity, -1);  // -1.5 hundredths
}

TEST_CASE("influence income: offices, disgrace and debt affect the same additive result") {
    ModelHouse model;
    REQUIRE(model.world.set_court_disgrace(
        court::Disgrace{.character = model.treasurer, .until = model.world.today() + 1}));
    REQUIRE(model.world.enable_economy());
    REQUIRE(model.world.set_initial_treasury(economy::AccountRef::of(kHouse), -1));
    model.rules.office_cap_x100 = 30;
    CHECK(model.income().income_x100 == 62);
    model.check_term(influence_term::kOffices, 30);
    model.check_term(influence_term::kOfficeClamp, -10);
    model.check_term(influence_term::kDisgrace, -50);
    model.check_term(influence_term::kArrears, -100);
    CHECK(influence_cap(model.world, model.rules, model.marriage, kHouse) == 7600);

    model.world.advance_day();
    CHECK(model.income().income_x100 == 112);
    model.check_term(influence_term::kDisgrace, 0);
    model.check_term(influence_term::kOfficeClamp, -160);
}

TEST_CASE("influence income: lost income, decay and the balance floor remain additive") {
    ModelHouse model;
    SUBCASE("monthly maximum caps the income") {
        model.rules.monthly_max_x100 = 300;
        CHECK(model.income() == InfluenceIncome{300, 300, 0, 0, 300});
        model.check_term(influence_term::kClamp, -72);
    }
    SUBCASE("room at the cap admits only part of the incoming influence") {
        REQUIRE(model.world.add_influence(kHouse, 7500, InfluenceReason::Start) == 7500);
        CHECK(model.income() == InfluenceIncome{372, 100, 272, 0, 100});
        model.check_term(influence_term::kLostOverCap, -272);
        CHECK(influence_shortfall(model.world, kHouse, 7501) == 1);
        CHECK(influence_shortfall(model.world, kHouse, 7500) == 0);
        CHECK(influence_shortfall(model.world, kHouse, std::numeric_limits<std::int32_t>::min()) == 0);
    }
    SUBCASE("a one-hundredth excess decays by one hundredth") {
        REQUIRE(model.world.add_influence(kHouse, 7601, InfluenceReason::Start) == 7601);
        CHECK(model.income() == InfluenceIncome{372, 0, 372, 1, -1});
        model.check_term(influence_term::kLostOverCap, -372);
        model.check_term(influence_term::kOverCapDecay, -1);
    }
    SUBCASE("negative income is constrained by the monthly minimum and available balance") {
        REQUIRE(model.world.enable_economy(kHouse));
        REQUIRE(model.world.set_initial_treasury(economy::AccountRef::of(kHouse), -1));
        REQUIRE(model.world.add_influence(kHouse, 30, InfluenceReason::Start) == 30);
        model.rules.arrears_x100 = 1000;
        CHECK(model.income() == InfluenceIncome{-200, 0, 0, 0, -30});
        model.check_term(influence_term::kFavor, 0);
        model.check_term(influence_term::kClamp, 452);
        model.check_term(influence_term::kBalanceFloor, 170);
    }
}
