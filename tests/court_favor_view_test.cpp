#include "pat/game/court_favor_view.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/favor.hpp"
#include "pat/sim/court/parties.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/court_rules.hpp"

#include <doctest/doctest.h>

#include <array>
#include <numeric>
#include <utility>

#include "ui_loc_fixture.hpp"
#include "world_fixture.hpp"

namespace {
using namespace pat;
constexpr sim::DynastyId kCrown{0};
constexpr sim::DynastyId kHouse{1};
constexpr auto kToday = sim::Date::from_ymd(1703, 5, 20);
struct Scene {
    sim::World world{kToday, 397};
    sim::CourtRules rules = sim::CourtRules::defaults();
    sim::CharacterId emperor;
    explicit Scene(std::int64_t funds = 1'000'000) {
        REQUIRE(world.enable_dynasty_mode());
        for (std::uint32_t i = 0; i < 4; ++i) {
            const sim::DynastyId house{i};
            REQUIRE(world.create_dynasty(core::StringId(i)) == house);
            sim::CharacterInit init;
            init.dynasty = house;
            init.birth_date = sim::Date::from_ymd(1670, 1, 1);
            const auto head = world.create_character(init);
            REQUIRE(world.set_dynasty_head(house, head));
            if (house == kCrown)
                emperor = head;
        }
        test::start_game(world, kHouse);
        REQUIRE(world.enable_economy(kCrown));
        REQUIRE(world.set_initial_treasury(sim::economy::AccountRef::of(kHouse), funds));
    }
    game::CourtContext context() const {
        return {test::ui_localizer(), world, kHouse, {.court = &rules}, {}};
    }
};
}  // namespace

TEST_CASE("Court favor projects current balance and next monthly change without recording a past trend") {
    Scene s;
    REQUIRE(s.world.set_court_favor({.dynasty = kHouse, .favor_x100 = 6200, .services = 2}));
    const auto hash = s.world.compute_hash();
    const auto view = game::build_favor_view(s.context());
    REQUIRE(view.available);
    CHECK(view.value_x100 == 6200);
    CHECK(view.max_x100 == sim::court::kMaxFavorX100);
    CHECK(view.services == 2);
    CHECK(view.band == ui::FavorBand::Normal);
    const auto monthly = sim::court::monthly_favor(s.world, s.rules, kHouse);
    CHECK(view.projected_change_x100 == monthly.total());
    const auto expected = game::court_explanation(test::ui_localizer(), monthly);
    CHECK(view.breakdown.value == expected.value);
    CHECK(view.breakdown.terms.size() == expected.terms.size());
    CHECK(view.projection_label.find("Прогноз") != std::string::npos);
    CHECK_FALSE(view.can_gift);
    CHECK_FALSE(view.gift_refusal.empty());
    CHECK(s.world.compute_hash() == hash);
}

TEST_CASE("Court favor bands follow supplied rule thresholds including their exact boundaries") {
    Scene s;
    s.rules.balance.favor_low_x100 = 3000;
    s.rules.balance.favor_high_x100 = 7000;
    const std::array<std::pair<int, ui::FavorBand>, 4> cases{{{2999, ui::FavorBand::Low},
                                                              {3000, ui::FavorBand::Normal},
                                                              {7000, ui::FavorBand::Normal},
                                                              {7001, ui::FavorBand::High}}};
    for (const auto& [value, band] : cases) {
        REQUIRE(s.world.set_court_favor({.dynasty = kHouse, .favor_x100 = value}));
        const auto view = game::build_favor_view(s.context());
        CHECK(view.value_x100 == value);
        CHECK(view.low_x100 == 3000);
        CHECK(view.high_x100 == 7000);
        CHECK(view.band == band);
    }
}

TEST_CASE("Court favor gift preview matches applied payment and remaining monthly allowance") {
    Scene s;
    sim::court::Favor favor;
    favor.dynasty = kHouse;
    favor.gift_month = sim::court_month(kToday);
    favor.gift_points_x100 = s.rules.balance.gift_month_cap_x100 - 5;
    REQUIRE(s.world.set_court_favor(favor));
    constexpr std::int64_t amount = 100'000;
    const auto before_hash = s.world.compute_hash();
    const auto view = game::build_favor_view(s.context(), amount);
    REQUIRE(view.can_gift);
    CHECK(view.gift_kop == amount);
    CHECK(view.gift_month_remaining_x100 == 5);
    CHECK(view.gift_change_x100 == 5);
    CHECK(view.remaining_kop == view.treasury_kop - amount);
    const auto expected = game::court_explanation(test::ui_localizer(),
                                                  sim::court::gift_preview(s.world, s.rules, kHouse, amount));
    CHECK(view.gift_preview.value == expected.value);
    CHECK(s.world.compute_hash() == before_hash);
    const sim::Command command{kHouse, sim::cmd::GiftToEmperor{kHouse, amount}};
    REQUIRE(sim::validate(s.world, command, s.context().rules).has_value());
    sim::apply(s.world, command, s.context().rules);
    CHECK(s.world.court_favor_x100(kHouse) == view.value_x100 + view.gift_change_x100);
    CHECK(s.world.treasury(sim::economy::AccountRef::of(kHouse)) == view.remaining_kop);
    const auto capped = game::build_favor_view(s.context(), amount);
    CHECK(capped.gift_month_remaining_x100 == 0);
    CHECK(capped.gift_change_x100 == 0);
    CHECK(capped.can_gift);  // The cap limits favor gained; it does not forbid giving money.
}

TEST_CASE("Court favor party percentages and membership reuse standings with stable rounding") {
    Scene s;
    auto empty = game::build_favor_view(s.context());
    REQUIRE(empty.parties.size() == 3);
    CHECK(std::accumulate(empty.parties.begin(), empty.parties.end(), 0, [](int sum, const auto& row) {
              return sum + row.share_percent;
          }) == 0);
    for (std::uint8_t party = 1; party <= 3; ++party) {
        REQUIRE(s.world.set_court_favor(
            {.dynasty = sim::DynastyId(party), .party = static_cast<sim::court::Party>(party)}));
    }
    const auto hash = s.world.compute_hash();
    const auto view = game::build_favor_view(s.context());
    const auto standing = sim::court::party_standing(s.world, s.rules, s.emperor);
    REQUIRE(view.parties.size() == 3);
    CHECK(std::accumulate(view.parties.begin(), view.parties.end(), 0, [](int sum, const auto& row) {
              return sum + row.share_percent;
          }) == 100);
    CHECK(view.parties[0].share_percent == 34);
    CHECK(view.parties[1].share_percent == 33);
    CHECK(view.parties[2].share_percent == 33);
    for (const auto& row : view.parties) {
        const auto* original = standing.find(static_cast<sim::court::Party>(row.party));
        REQUIRE(original != nullptr);
        CHECK(row.share_percent == original->share_percent);
        CHECK(row.cohesion_pm == original->cohesion_pm);
        CHECK(row.strength == original->strength);
        CHECK(row.my_membership == (row.party == 1));
        CHECK_FALSE(row.name.empty());
        CHECK_FALSE(row.agenda.empty());
        const auto expected =
            game::court_explanation(test::ui_localizer(), sim::court::party_standing_breakdown(*original));
        CHECK(row.breakdown.value == expected.value);
        CHECK(row.breakdown.terms.size() == expected.terms.size());
    }
    CHECK(s.world.compute_hash() == hash);
}

TEST_CASE("Court favor rejects invalid gifts and guards private or unavailable snapshots") {
    Scene s(500);
    for (const auto amount : {std::int64_t{-1}, std::int64_t{0}, std::int64_t{501}}) {
        const auto view = game::build_favor_view(s.context(), amount);
        CHECK_FALSE(view.can_gift);
        CHECK_FALSE(view.gift_refusal.empty());
        CHECK(view.remaining_kop == 500);
    }
    const auto hash = s.world.compute_hash();
    auto foreign = s.context();
    foreign.viewer = sim::DynastyId(2);
    const auto view = game::build_favor_view(foreign, 100);
    CHECK_FALSE(view.available);
    CHECK(view.parties.empty());
    CHECK_FALSE(view.can_gift);
    auto missing = s.context();
    missing.rules.court = nullptr;
    CHECK_FALSE(game::build_favor_view(missing).available);
    CHECK(s.world.compute_hash() == hash);
}
