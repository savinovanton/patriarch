#include "pat/content/names_content.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/core/string_interner.hpp"
#include "pat/game/servants_view.hpp"
#include "pat/sim/conception.hpp"
#include "pat/sim/court/payroll.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>

#include "save_campaign_fixture.hpp"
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
    core::StringInterner strings;
    sim::ServantNames names;
    Scene(std::int64_t funds = 100'000) {
        REQUIRE(world.enable_dynasty_mode());
        for (auto house : {kCrown, kHouse}) {
            REQUIRE(world.create_dynasty(strings.intern("house")) == house);
            sim::CharacterInit init;
            init.dynasty = house;
            init.birth_date = sim::Date::from_ymd(1670, 1, 1);
            const auto head = world.create_character(init);
            REQUIRE(world.set_dynasty_head(house, head));
        }
        test::start_game(world, kHouse);
        REQUIRE(world.enable_economy(kCrown));
        REQUIRE(world.set_initial_treasury(sim::economy::AccountRef::of(kHouse), funds));
        const data::DirectorySource source(PATRIARCH_DATA_DIR);
        auto loaded = content::load_names_content(source);
        REQUIRE(loaded.has_value());
        names.pools = std::make_shared<sim::NamePools>(std::move(loaded).value().pools);
        names.ids = sim::intern_given_names(*names.pools, strings);
        REQUIRE(world.set_court_market(sim::court_month(kToday), 397));
    }
    game::CourtContext context() const {
        return {test::ui_localizer(),
                world,
                kHouse,
                {.court = &rules, .servant_names = &names},
                {.names = &strings, .house = {}}};
    }
    void hire(std::uint8_t role, std::uint8_t index = 0) {
        const sim::Command command{kHouse,
                                   sim::cmd::HireServant{static_cast<sim::court::ServantRole>(role), index}};
        REQUIRE(sim::validate(world, command, context().rules).has_value());
        sim::apply(world, command, context().rules);
    }
};
}  // namespace

TEST_CASE("Servants orders respect the quoted market, treasury and the actual employee") {
    Scene s;
    const auto hire = game::build_hire_view(s.context(), 1, 2);
    REQUIRE(hire.can_hire);
    auto stale = hire;
    ++stale.market_month;
    CHECK_FALSE(game::servant_hire_order(s.context(), stale));
    stale = hire;
    ++stale.fee_kop;
    CHECK_FALSE(game::servant_hire_order(s.context(), stale));
    stale = hire;
    ++stale.treasury_kop;
    CHECK_FALSE(game::servant_hire_order(s.context(), stale));
    stale = hire;
    stale.candidates.clear();
    CHECK_FALSE(game::servant_hire_order(s.context(), stale));

    const auto start = game::servant_hire_order(s.context(), hire);
    REQUIRE(start);
    CHECK(start->actor == kHouse);
    const auto* payload = std::get_if<sim::cmd::HireServant>(&start->payload);
    REQUIRE(payload);
    CHECK(payload->role == sim::court::ServantRole::Steward);
    CHECK(payload->index == 2);
    sim::apply(s.world, *start, s.context().rules);
    CHECK_FALSE(game::servant_hire_order(s.context(), hire));
    const auto fresh = game::build_servants_view(s.context());
    REQUIRE(fresh.roles.front().servant);
    auto release = game::build_fire_view(s.context(), fresh.roles.front().servant->id);
    ++release.wage_now_kop;
    CHECK_FALSE(game::servant_fire_order(s.context(), release));
    --release.wage_now_kop;
    const auto stop = game::servant_fire_order(s.context(), release);
    REQUIRE(stop);
    sim::apply(s.world, *stop, s.context().rules);
    CHECK_FALSE(game::servant_fire_order(s.context(), release));
}

TEST_CASE("Servants in the M1 menu use the same named market before and after restoring day one") {
    auto opening = test::prepare_save_campaign();
    auto live = content::launch_campaign(opening.session, std::move(opening.world), opening.commands);
    const auto house = sim::game::player_dynasty(live.world());
    REQUIRE(opening.definition);
    const auto& names = opening.definition->registry->ids();
    const auto context = [house, &names](const sim::Simulation& run) {
        return game::CourtContext{
            test::ui_localizer(), run.world(), house, run.installed_rules(), {.names = &names, .house = {}}};
    };
    REQUIRE(live.installed_rules().servant_names);
    const auto opening_view = game::build_hire_view(context(live), 1);
    CHECK_FALSE(opening_view.can_hire);
    CHECK_FALSE(opening_view.refusal.empty());
    auto file = sim::deserialize_save(sim::serialize_save(live.world(), live.pending_internal()));
    REQUIRE(file.has_value());
    auto resumed = content::assemble_session(
        opening.session, std::move(file.value().world), std::move(file.value().pending_internal));
    (void)live.tick();
    (void)resumed.tick();
    const auto offer = game::build_hire_view(context(live), 1, 1);
    REQUIRE(offer.choice());
    CHECK(offer.choice()->name != test::ui_localizer().format("ui.servants_view.unknown_name"));
    REQUIRE(offer.can_hire);
    const auto start = game::servant_hire_order(context(live), offer);
    const auto again = game::servant_hire_order(context(resumed), offer);
    REQUIRE(start);
    REQUIRE(again);
    REQUIRE(live.submit(*start));
    REQUIRE(resumed.submit(*again));
    CHECK(live.tick().external_commands.applied == 1);
    CHECK(resumed.tick().external_commands.applied == 1);
    const auto staff = game::build_servants_view(context(resumed));
    REQUIRE(staff.roles.front().servant);
    CHECK(staff.roles.front().servant->wage_kop == offer.wage_kop);
    CHECK(staff.roles.front().servant->name == offer.choice()->name);
    CHECK(live.world().compute_hash() == resumed.world().compute_hash());
}

TEST_CASE("Servants view projects an empty household and a deterministic three-person market") {
    Scene s;
    const auto hash = s.world.compute_hash();
    const auto overview = game::build_servants_view(s.context());
    REQUIRE(overview.available);
    CHECK_FALSE(overview.dynasty_name.empty());
    CHECK(overview.filled == 0);
    REQUIRE(overview.total == 4);
    CHECK(overview.monthly_wage_kop == 0);
    CHECK_FALSE(overview.loyalty_note.empty());
    for (const auto& role : overview.roles) {
        CHECK(role.state == ui::ServantRoleState::Free);
        CHECK_FALSE(role.servant.has_value());
        CHECK(role.can_hire);
        CHECK_FALSE(role.can_fire);
        CHECK_FALSE(role.name.empty());
        const auto hire = game::build_hire_view(s.context(), role.role, 1);
        REQUIRE(hire.candidates.size() == sim::kServantMarketCandidates);
        REQUIRE(hire.can_hire);
        const auto check = sim::check_hire(
            s.world, s.rules, &s.names, kHouse, static_cast<sim::court::ServantRole>(role.role), 1);
        REQUIRE(check.candidate.has_value());
        CHECK(hire.fee_kop == check.candidate->fee_kop);
        CHECK(hire.wage_kop == check.candidate->wage_kop);
        CHECK(hire.remaining_kop == hire.treasury_kop - hire.fee_kop);
        CHECK(hire.candidates[1].name == s.strings.view(check.candidate->name));
        const auto expected = game::court_explanation(test::ui_localizer(), sim::hire_cost(*check.candidate));
        CHECK(hire.breakdown.value == expected.value);
        CHECK(hire.breakdown.terms.size() == expected.terms.size());
    }
    CHECK(s.world.compute_hash() == hash);
}

TEST_CASE("Servants hire preview matches the fee applied and fire preview removes only its monthly wage") {
    Scene s;
    const auto hire = game::build_hire_view(s.context(), 1, 2);
    const auto before = s.world.treasury(sim::economy::AccountRef::of(kHouse));
    s.hire(1, 2);
    CHECK(s.world.treasury(sim::economy::AccountRef::of(kHouse)) == before - hire.fee_kop);
    const auto overview = game::build_servants_view(s.context());
    REQUIRE(overview.roles.front().servant.has_value());
    CHECK(overview.filled == 1);
    CHECK(overview.monthly_wage_kop == hire.wage_kop);
    CHECK(overview.roles.front().servant->wage_kop == hire.wage_kop);
    CHECK_FALSE(overview.roles.front().can_hire);
    const auto id = overview.roles.front().servant->id;
    const auto fire = game::build_fire_view(s.context(), id);
    REQUIRE(fire.can_fire);
    CHECK(fire.wage_now_kop == hire.wage_kop);
    CHECK(fire.wage_after_kop == 0);
    CHECK_FALSE(fire.consequence.empty());
    const sim::Command command{kHouse, sim::cmd::FireServant{id}};
    REQUIRE(sim::validate(s.world, command, s.context().rules).has_value());
    sim::apply(s.world, command, s.context().rules);
    const auto after = game::build_servants_view(s.context());
    CHECK(after.filled == 0);
    CHECK(after.monthly_wage_kop == fire.wage_after_kop);
    CHECK(s.world.treasury(sim::economy::AccountRef::of(kHouse)) == before - hire.fee_kop);
}

TEST_CASE("Servants full staff retains arrears, loyalty boundaries and conditional loyalty explanations") {
    Scene s;
    for (const auto& role : s.rules.servants)
        s.hire(role.slot);
    auto ids = s.world.court_servants_of(kHouse, sim::court::ServantRole::Steward);
    REQUIRE(ids.size() == 1);
    auto servant = *s.world.find_court_servant(ids.front());
    servant.loyalty = 20;
    servant.arrears = 2;
    REQUIRE(s.world.update_court_servant(servant));
    const auto hash = s.world.compute_hash();
    auto view = game::build_servants_view(s.context());
    REQUIRE(view.filled == view.total);
    REQUIRE(view.filled == 4);
    std::int64_t wages = 0;
    for (const auto& role : view.roles) {
        REQUIRE(role.servant.has_value());
        CHECK(role.can_fire);
        CHECK_FALSE(role.can_hire);
        wages += role.servant->wage_kop;
    }
    CHECK(view.monthly_wage_kop == wages);
    const auto& card = *view.roles.front().servant;
    CHECK(card.loyalty == 20);
    CHECK(card.loyalty_band == ui::ServantLoyaltyBand::Unreliable);
    CHECK(view.loyalty_note == test::ui_localizer().format("ui.servants_view.loyalty_note"));
    CHECK_FALSE(view.loyalty_note.empty());
    CHECK(card.arrears == 2);
    CHECK_FALSE(card.since.empty());
    const auto paid = game::court_explanation(test::ui_localizer(),
                                              sim::court::servant_loyalty_change(s.rules, servant, false));
    const auto late = game::court_explanation(test::ui_localizer(),
                                              sim::court::servant_loyalty_change(s.rules, servant, true));
    CHECK(card.loyalty_breakdown.value == paid.value);
    CHECK(card.loyalty_if_late.value == late.value);
    CHECK(s.world.compute_hash() == hash);
    servant.loyalty = static_cast<std::uint8_t>(s.rules.balance.unreliable_below);
    REQUIRE(s.world.update_court_servant(servant));
    view = game::build_servants_view(s.context());
    CHECK(view.roles.front().servant->loyalty_band == ui::ServantLoyaltyBand::Reliable);
}

TEST_CASE("Servants hire shortage uses the actual fee and invalid or private snapshots expose no staff") {
    Scene s(0);
    const auto hash = s.world.compute_hash();
    const auto hire = game::build_hire_view(s.context(), 1);
    REQUIRE(hire.available);
    CHECK_FALSE(hire.can_hire);
    CHECK(hire.remaining_kop == -hire.fee_kop);
    CHECK(hire.shortage.tone == ui::TipTone::Warning);
    CHECK_FALSE(hire.shortage.lines.empty());
    CHECK(std::ranges::any_of(hire.denials, [](const auto& d) {
        return d.code == static_cast<std::uint16_t>(sim::CourtDenial::CannotAfford);
    }));
    CHECK_FALSE(game::build_hire_view(s.context(), 255).can_hire);
    CHECK_FALSE(game::build_hire_view(s.context(), 1, 3).can_hire);
    CHECK_FALSE(game::build_fire_view(s.context(), 999).can_fire);
    auto context = s.context();
    context.viewer = kCrown;
    const auto foreign = game::build_servants_view(context);
    CHECK_FALSE(foreign.available);
    CHECK(foreign.roles.empty());
    CHECK_FALSE(game::build_hire_view(context, 1).available);
    CHECK_FALSE(game::build_fire_view(context, 1).servant.has_value());
    auto disabled_context = s.context();
    disabled_context.rules.court = nullptr;
    CHECK_FALSE(game::build_servants_view(disabled_context).available);
    CHECK(s.world.compute_hash() == hash);
}
