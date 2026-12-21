#include "pat/core/string_interner.hpp"
#include "pat/game/relations_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/sim/relations_commands.hpp"
#include "pat/sim/relations_rules.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "ui_loc_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::sim;
using core::Fixed32;

constexpr Fixed32 points(int value) {
    return Fixed32::from_int(value);
}

struct House {
    World world{Date::from_ymd(1703, 5, 20), 757};
    DynastyId id;
    core::StringInterner names;
    std::vector<CharacterId> members;

    explicit House(std::size_t count = 4) {
        REQUIRE(world.enable_dynasty_mode());
        id = world.create_dynasty({});
        for (std::size_t i = 0; i < count; ++i) {
            CharacterInit init;
            init.dynasty = id;
            init.birth_date = Date::from_ymd(1670, 1, 1);
            init.name = names.intern("Member " + std::to_string(i));
            members.push_back(world.create_character(init));
            REQUIRE(members.back().valid());
        }
        REQUIRE(world.set_dynasty_head(id, members.front()));
    }

    void opinion(std::size_t from, std::size_t to, int value, OpinionReason reason = 42) {
        REQUIRE(world.add_opinion(members[from], members[to], points(value), reason));
    }

    void level(std::size_t from, std::size_t to, FeudLevel value) {
        REQUIRE(world.set_feud_level(members[from], members[to], value, world.today()));
    }

    void enable_funds(bool funded) {
        REQUIRE(world.enable_economy(id));
        if (funded) {
            REQUIRE(world.set_initial_treasury(economy::AccountRef::of(id), 100'000));
            REQUIRE(world.add_influence(id, 10'000, InfluenceReason::Start) == 10'000);
        }
    }
};

template <typename View, typename Preview>
void check_payment(const View& view, const Preview& expected, FeudPayment pay) {
    CHECK(view.allowed == expected.allowed);
    CHECK(view.pay == static_cast<ui::RelationPayment>(pay));
    CHECK(view.cost_kop == expected.cost_kop);
    CHECK(view.cost_influence_x100 == expected.cost_influence_x100);
    CHECK(view.money_shortfall == expected.money_shortfall);
    CHECK(view.influence_shortfall_x100 == expected.influence_shortfall_x100);
    REQUIRE(view.denials.size() == expected.denials.size());
    for (std::size_t i = 0; i < view.denials.size(); ++i) {
        CHECK(view.denials[i].code == static_cast<std::uint8_t>(expected.denials[i]));
        CHECK_FALSE(view.denials[i].key.empty());
        CHECK_FALSE(view.denials[i].label.empty());
    }
}

template <typename View>
void check_debit(const World& before, const World& after, DynastyId actor, const View& view) {
    const auto account = economy::AccountRef::of(actor);
    const bool uses_money = view.pay == ui::RelationPayment::Money;
    CHECK(before.treasury(account) - after.treasury(account) == (uses_money ? view.cost_kop : 0));
    CHECK(before.influence_x100(actor) - after.influence_x100(actor) ==
          (uses_money ? 0 : view.cost_influence_x100));
}

}  // namespace

TEST_CASE("relations bridge: character rows sort by directed level, opinion and id before capping") {
    House house(34);
    const auto& m = house.members;
    house.opinion(0, 33, -5);
    house.opinion(33, 0, -70);
    house.level(33, 0, FeudLevel::Feud);
    house.opinion(0, 3, -45);
    house.opinion(0, 2, -45);
    house.opinion(0, 1, -41);
    house.level(0, 3, FeudLevel::Rivalry);
    house.level(0, 2, FeudLevel::Rivalry);
    house.level(0, 1, FeudLevel::Rivalry);
    const auto hash = house.world.compute_hash();

    const auto rows =
        pat::game::relation_rows_view(test::ui_localizer(), house.world, house.id, m[0], {}, &house.names);

    REQUIRE(rows.size() == 30);
    CHECK(rows[0].target.value() == m[2].value());
    CHECK(rows[1].target.value() == m[3].value());
    CHECK(rows[2].target.value() == m[1].value());
    CHECK(rows[3].target.value() == m[33].value());
    CHECK(rows[3].name == "Member 33");
    CHECK(rows[3].opinion == points(-5));
    CHECK(rows[3].level == ui::RelationLevel::None);
    CHECK(rows[3].reverse_opinion == points(-70));
    CHECK(rows[3].reverse_level == ui::RelationLevel::Feud);
    CHECK(rows[3].effective_level == ui::RelationLevel::Feud);
    CHECK(rows.back().target.value() == m[29].value());
    CHECK(house.world.compute_hash() == hash);
}

TEST_CASE(
    "relations bridge: the directed tooltip projects named reasons, remainder and configured thresholds") {
    House house;
    const auto& m = house.members;
    house.opinion(1, 2, -28, 42);
    house.opinion(1, 2, -12, 45);
    house.opinion(1, 2, -4, 41);
    house.opinion(2, 1, -26, 44);
    house.level(1, 2, FeudLevel::Rivalry);
    house.level(2, 1, FeudLevel::Cooling);
    bool folded = false;
    SUBCASE("three named sources") {}
    SUBCASE("simulation already folded weaker sources into other") {
        house.opinion(1, 2, -2, 44);
        folded = true;
    }
    const auto hash = house.world.compute_hash();
    auto rules = RelationsRules::defaults();
    rules.enter[2] = points(-68);
    const CommandContent content{.relations = &rules};
    const auto& loc = test::ui_localizer();

    const auto forward = pat::game::relation_tooltip_view(loc, house.world, house.id, m[1], m[2], content);
    REQUIRE(forward);
    CHECK(forward->row.opinion == points(folded ? -46 : -44));
    CHECK(forward->row.level == ui::RelationLevel::Rivalry);
    CHECK(forward->current_threshold == points(-40));
    CHECK(forward->next_level == ui::RelationLevel::Feud);
    CHECK(forward->threshold == points(-68));
    CHECK(forward->points_to_threshold == points(folded ? 22 : 24));
    const auto& sources = forward->row.sources;
    REQUIRE(sources.size() == (folded ? 2 : 3));
    CHECK(sources[0].reason == 42);
    CHECK(sources[0].key == "relations.reason.code_42");
    CHECK(sources[0].label == loc.format(sources[0].key));
    CHECK(sources[0].value == points(-28));
    CHECK(sources[1].reason == 45);
    CHECK(sources[1].value == points(-12));
    if (!folded) {
        CHECK(sources[2].reason == 41);
        CHECK(sources[2].value == points(-4));
    }
    CHECK(forward->row.other == points(folded ? -6 : 0));

    const auto reverse = pat::game::relation_tooltip_view(loc, house.world, house.id, m[2], m[1], content);
    REQUIRE(reverse);
    CHECK(reverse->row.opinion == points(-26));
    CHECK(reverse->row.reverse_opinion == forward->row.opinion);
    CHECK(reverse->row.level == ui::RelationLevel::Cooling);
    CHECK(reverse->row.reverse_level == ui::RelationLevel::Rivalry);
    CHECK(reverse->current_threshold == points(-20));
    CHECK(reverse->next_level == ui::RelationLevel::Rivalry);
    CHECK(reverse->threshold == points(-40));
    CHECK(reverse->points_to_threshold == points(14));
    CHECK(house.world.compute_hash() == hash);
}

TEST_CASE("relations bridge: conflicts show a mutual feud once and forecast unity with truces") {
    House house;
    const auto& m = house.members;
    house.opinion(1, 2, -70);
    house.opinion(2, 1, -65);
    house.level(1, 2, FeudLevel::Feud);
    house.level(2, 1, FeudLevel::Feud);
    house.opinion(1, 3, -70);
    house.level(1, 3, FeudLevel::Feud);
    const auto truce_until = house.world.today() + 30;
    REQUIRE(house.world.begin_truce(m[1], m[3], truce_until));
    house.opinion(2, 3, -45);
    house.level(2, 3, FeudLevel::Rivalry);
    house.opinion(0, 1, -41);
    house.level(0, 1, FeudLevel::Rivalry);
    const auto hash = house.world.compute_hash();
    const auto& loc = test::ui_localizer();

    const auto view = pat::game::house_conflicts_view(loc, house.world, house.id);

    CHECK(view.dynasty.value() == house.id.value());
    CHECK(view.unity == house.world.dynasties().unity[house.id.index()]);
    CHECK(view.counts == std::array<std::uint32_t, 4>{0, 0, 2, 2});
    REQUIRE(view.pairs.size() == 4);
    const auto& mutual = view.pairs[0];
    CHECK(mutual.a.value() == m[1].value());
    CHECK(mutual.b.value() == m[2].value());
    CHECK(mutual.opinion_ab == points(-70));
    CHECK(mutual.opinion_ba == points(-65));
    CHECK(mutual.level_ab == ui::RelationLevel::Feud);
    CHECK(mutual.level_ba == ui::RelationLevel::Feud);
    CHECK(mutual.peak == ui::RelationLevel::Feud);
    REQUIRE(mutual.sources_ab.size() == 1);
    REQUIRE(mutual.sources_ba.size() == 1);
    CHECK(mutual.sources_ab[0].value == points(-70));
    CHECK(mutual.sources_ba[0].value == points(-65));
    const auto& truce = view.pairs[1];
    CHECK(truce.a.value() == m[1].value());
    CHECK(truce.b.value() == m[3].value());
    CHECK(truce.truce_until.days == truce_until.days());

    economy::Breakdown breakdown;
    (void)relation_unity_pressure(
        RelationsRules::defaults(), {.cooling = 1, .rivalry = 2, .mutual_feud = 1}, view.unity, &breakdown);
    const auto expected = pat::game::breakdown_explanation(
        loc, breakdown, {.signed_total = true, .label = [&loc](const economy::BreakdownNode& term) {
                             return loc.format("relations.term.code_" + std::to_string(term.code));
                         }});
    CHECK(view.unity_breakdown.label == expected.label);
    CHECK(view.unity_breakdown.value == expected.value);
    CHECK(view.unity_breakdown.terms == expected.terms);
    CHECK(house.world.compute_hash() == hash);
}

TEST_CASE("relations bridge: mediation preview matches the selected payment and simulation outcome") {
    House house;
    const auto& m = house.members;
    house.opinion(1, 2, -48);
    house.opinion(2, 1, -43);
    house.level(1, 2, FeudLevel::Rivalry);
    house.level(2, 1, FeudLevel::Rivalry);
    bool funded = true;
    cmd::MediateFeud payload{m[1], m[2], FeudMediationMode::Reconcile};
    SUBCASE("allowed with money") {}
    SUBCASE("allowed with influence") {
        payload.pay = FeudPayment::Influence;
    }
    SUBCASE("denied with money") {
        funded = false;
    }
    SUBCASE("denied with influence") {
        payload.pay = FeudPayment::Influence;
        funded = false;
    }
    house.enable_funds(funded);
    const auto hash = house.world.compute_hash();
    auto rules = RelationsRules::defaults();
    rules.mediation.reconcile_cost_kop = 4200;
    const CommandContent content{.relations = &rules};
    const Command command{house.id, payload};

    const auto view =
        pat::game::mediation_preview(test::ui_localizer(), house.world, house.id, payload, content);
    const auto expected = preview_mediation(house.world, house.id, payload, content);
    check_payment(view, expected, payload.pay);
    CHECK(view.allowed == funded);
    CHECK(view.cost_kop > 0);
    CHECK(view.cost_influence_x100 > 0);
    CHECK(view.power == expected.power);
    CHECK_FALSE(view.explanation.terms.empty());
    CHECK(view.delta_ab == expected.delta_ab);
    CHECK(view.delta_ba == expected.delta_ba);
    CHECK(view.level_ab == static_cast<ui::RelationLevel>(expected.level_ab));
    CHECK(view.level_ba == static_cast<ui::RelationLevel>(expected.level_ba));
    CHECK(view.cooldown_until.days == expected.cooldown_until.days());
    CHECK(view.truce_until.days == expected.truce_until.days());
    CHECK(view.unity_delta == expected.unity_delta);
    CHECK(house.world.compute_hash() == hash);

    const auto verdict = validate(house.world, command, content);
    if (funded) {
        REQUIRE(verdict);
        auto applied = house.world;
        apply(applied, command, content);
        check_debit(house.world, applied, house.id, view);
        CHECK(applied.get_opinion(m[1], m[2]) - house.world.get_opinion(m[1], m[2]) == view.delta_ab);
        CHECK(applied.get_opinion(m[2], m[1]) - house.world.get_opinion(m[2], m[1]) == view.delta_ba);
        const auto* pair = applied.feud_pair(m[1], m[2]);
        REQUIRE(pair != nullptr);
        CHECK(view.cooldown_until.days == pair->mediation_ready.days());
        CHECK(view.truce_until.days == pair->truce_until.days());
        CHECK(applied.dynasties().unity[house.id.index()] - house.world.dynasties().unity[house.id.index()] ==
              view.unity_delta);
    } else {
        REQUIRE_FALSE(verdict);
        REQUIRE_FALSE(view.denials.empty());
        CHECK(view.denials.front().code == verdict.error().code);
    }
}

TEST_CASE("relations bridge: gift preview matches the selected payment and effects on the enemy") {
    House house;
    const auto& m = house.members;
    house.opinion(1, 2, -45);
    house.level(1, 2, FeudLevel::Rivalry);
    bool funded = true;
    cmd::GiftToMember payload{m[1], FeudPayment::Money, 1250};
    SUBCASE("allowed with money") {}
    SUBCASE("allowed with influence") {
        payload.pay = FeudPayment::Influence;
        payload.amount = 125;
    }
    SUBCASE("denied with money") {
        funded = false;
    }
    SUBCASE("denied with influence") {
        payload.pay = FeudPayment::Influence;
        payload.amount = 125;
        funded = false;
    }
    house.enable_funds(funded);
    const auto hash = house.world.compute_hash();
    const Command command{house.id, payload};
    const auto view = pat::game::gift_preview(test::ui_localizer(), house.world, house.id, payload);
    const auto expected = preview_gift(house.world, house.id, payload);
    check_payment(view, expected, payload.pay);
    CHECK(view.allowed == funded);
    CHECK(view.cost_kop > 0);
    CHECK(view.cost_influence_x100 > 0);
    CHECK(view.amount == payload.amount);
    CHECK(view.recipient.value() == m[1].value());
    CHECK(view.head.value() == m[0].value());
    CHECK(view.enemy.value() == m[2].value());
    CHECK(view.delta_head == expected.delta_head);
    CHECK(view.delta_enemy == expected.delta_enemy);
    CHECK(house.world.compute_hash() == hash);

    const auto verdict = validate(house.world, command);
    if (funded) {
        REQUIRE(verdict);
        auto applied = house.world;
        apply(applied, command);
        check_debit(house.world, applied, house.id, view);
        CHECK(applied.get_opinion(m[1], m[0]) - house.world.get_opinion(m[1], m[0]) == view.delta_head);
        CHECK(applied.get_opinion(m[1], m[2]) - house.world.get_opinion(m[1], m[2]) == view.delta_enemy);
    } else {
        REQUIRE_FALSE(verdict);
        REQUIRE_FALSE(view.denials.empty());
        CHECK(view.denials.front().code == verdict.error().code);
    }
}
