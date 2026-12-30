#include "pat/game/army_reports.hpp"
#include "pat/game/army_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/front_math.hpp"

#include <array>

#include "army_battle_fixture.hpp"
#include "army_view_fixture.hpp"

namespace {
using namespace pat;
using namespace pat::sim;
using namespace pat::sim::army;
using pat::test::army::MovementFixture;

BattleReport historical(MovementFixture& fixture) {
    auto lead = *fixture.world.find_army(fixture.id);
    lead.comp = {2400, 100, 100, 50};
    REQUIRE(fixture.world.update_army(lead));
    CharacterInit init;
    init.dynasty = DynastyId(0);
    init.birth_date = Date::from_ymd(1663, 10, 1);
    lead.commander = fixture.world.create_character(init);
    REQUIRE(lead.commander.valid());
    const auto rebel = pat::test::army::add_rebels(fixture, ProvinceId(0), 1800);
    const auto enemy = *fixture.world.find_army(rebel);
    BattleContext battle;
    battle.martial = {10, 0};
    auto report = resolve_battle(*fixture.config.army_rules, lead, enemy, battle, 412, {});
    report.date = fixture.world.today();
    report.province = ProvinceId(0);
    report.sides[0].fate = CommanderFate::Wounded;
    const auto seq = fixture.world.append_battle_report(report);
    REQUIRE(seq);
    report.seq = *seq;
    return report;
}

void front(MovementFixture& fixture) {
    Front row;
    row.front = kNorthFront;
    row.state = FrontState::War;
    row.state_since = fixture.world.today();
    row.call_since = fixture.world.today();
    row.pressure_x100 = 4321;
    row.enemy_x100 = 6000;
    row.fatigue_x100 = 1250;
    REQUIRE(fixture.world.set_front(row));
}

ArmyId deploy(MovementFixture& fixture, DynastyId owner, std::uint32_t size) {
    auto row = *fixture.world.find_army(fixture.id);
    row.owner = owner;
    row.comp = {size, 0, 0, 0};
    row.pos_kind = PosKind::OnFront;
    row.front = kNorthFront;
    const auto id = fixture.world.create_army(row);
    REQUIRE(id);
    return *id;
}
}  // namespace

TEST_CASE("Army detail keeps newest first and links every entry to its recorded report") {
    MovementFixture f;
    const auto first = historical(f);
    auto next = first;
    next.seq = 0;
    next.kind = BattleKind::Assault;
    next.sides[1].army = 0;
    next.sides[0].fate = CommanderFate::Unharmed;
    const auto second = f.world.append_battle_report(next);
    REQUIRE(second);
    const auto ctx = test::army::view_context(f);
    const auto view = pat::game::build_army_view(ctx, f.id);
    REQUIRE(view);
    const auto& records = view->panel.reports;
    REQUIRE(records.size() == 2);
    CHECK(records.front().id == std::to_string(*second));
    CHECK(records.front().summary ==
          ctx.loc.format("ui.army.view.assault_losses", {loc::Arg("n", army_size(next.sides[0].losses))}));
    CHECK(records.back().id == std::to_string(first.seq));
    CHECK(records.back().victory == (first.winner_side == 0));
    CHECK(records.back().summary ==
          ctx.loc.format("ui.army.view.losses", {loc::Arg("n", army_size(first.sides[0].losses))}));
}

TEST_CASE("Army battle report bridge preserves recorded sides losses factors and probabilities") {
    MovementFixture fixture;
    const auto saved = historical(fixture);
    const auto ctx = test::army::view_context(fixture);
    const auto hash = fixture.world.compute_hash();
    const auto rng = fixture.world.rng().save();
    const auto view = pat::game::build_battle_report_view(ctx, saved.seq);
    REQUIRE(view);
    CHECK(view->report == saved.seq);
    CHECK(view->date == pat::game::format_date(ctx.loc, saved.date));
    CHECK(view->p_win_pm == saved.p_win_pm);
    CHECK(view->probability ==
          pat::game::format_breakdown_value(ctx.loc, economy::Unit::Permille, saved.p_win_pm, false));
    economy::Breakdown probability;
    battle_probability_breakdown(saved, probability);
    CHECK(view->probability_explanation == pat::game::army_explanation(ctx, probability));
    for (std::size_t i = 0; i < saved.sides.size(); ++i) {
        const auto& side = saved.sides[i];
        CHECK(view->sides[i].army == side.army);
        CHECK(view->sides[i].winner == (i == saved.winner_side));
        CHECK(view->sides[i].power == side.power);
        CHECK(view->sides[i].people == army_size(side.comp_before));
        CHECK(view->sides[i].lost == army_size(side.losses));
        economy::Breakdown power, losses;
        battle_power_breakdown(side, power);
        battle_losses_breakdown(side, losses);
        CHECK(view->sides[i].power_explanation == pat::game::army_explanation(ctx, power));
        CHECK(view->sides[i].losses_explanation == pat::game::army_explanation(ctx, losses));
        for (std::size_t k = 0; k < kBranchCount; ++k) {
            CHECK(view->sides[i].branches[k].before == side.comp_before[k]);
            CHECK(view->sides[i].branches[k].lost == side.losses[k]);
        }
    }
    CHECK(view->sides[0].fate == ctx.loc.format("ui.army.report.fate.wounded"));
    std::size_t displayed = 0;
    for (const auto& factor : battle_deciding_factors(saved)) {
        if (factor.contribution == 0)
            continue;
        REQUIRE(displayed < view->deciding_factors.size());
        CHECK(view->deciding_factors[displayed].code == factor.code);
        CHECK(view->deciding_factors[displayed].contribution == factor.contribution);
        ++displayed;
    }
    CHECK(displayed == view->deciding_factors.size());
    CHECK(fixture.world.compute_hash() == hash);
    CHECK(fixture.world.rng().save() == rng);
    REQUIRE(fixture.world.remove_army(saved.sides[0].army));
    REQUIRE(fixture.world.remove_army(saved.sides[1].army));
    auto changed = ArmyRules::defaults();
    changed.branches[0].cv = 100;
    changed.battle_p_min = 200;
    auto historical_context = test::army::view_context(fixture);
    historical_context.rules.army = &changed;
    CHECK(pat::game::build_battle_report_view(historical_context, saved.seq) == view);
    CHECK_FALSE(pat::game::build_battle_report_view(historical_context, saved.seq + 1));
}

TEST_CASE("Army battle report bridge applies current visibility and viewer availability") {
    MovementFixture fixture;
    auto saved = historical(fixture);
    for (std::uint32_t p = 1; p < fixture.world.provinces().size(); ++p)
        fixture.world.set_province_owner(ProvinceId(p), DynastyId(1));
    saved.province = ProvinceId(4);
    saved.sides[0].owner = DynastyId(1);
    saved.sides[0].commander = {};
    saved.sides[0].fate = CommanderFate::Unharmed;
    const auto hidden = fixture.world.append_battle_report(saved);
    REQUIRE(hidden);
    CHECK_FALSE(pat::game::build_battle_report_view(test::army::view_context(fixture), *hidden));
    auto invalid = test::army::view_context(fixture);
    invalid.viewer = DynastyId(99);
    CHECK_FALSE(pat::game::build_battle_report_view(invalid, saved.seq));
    CHECK_FALSE(pat::game::build_front_view(invalid));
}

TEST_CASE("Army front bridge exposes public totals and only the viewer's service and summons") {
    MovementFixture fixture;
    CHECK_FALSE(pat::game::build_front_view(test::army::view_context(fixture)));
    front(fixture);
    const auto first = deploy(fixture, DynastyId(0), 600);
    const auto second = deploy(fixture, DynastyId(0), 600);
    const auto foreign = deploy(fixture, DynastyId(1), 3000);
    FrontContribution own;
    own.front = kNorthFront;
    own.dynasty = DynastyId(0);
    own.points_x100 = 275;
    own.losses = 41;
    own.since = fixture.world.today();
    REQUIRE(fixture.world.set_front_contribution(own));
    auto other = own;
    other.dynasty = DynastyId(1);
    other.points_x100 = 9999;
    other.losses = 999;
    REQUIRE(fixture.world.set_front_contribution(other));
    const auto ctx = test::army::view_context(fixture);
    const auto hash = fixture.world.compute_hash();
    const auto rng = fixture.world.rng().save();
    const auto view = pat::game::build_front_view(ctx);
    REQUIRE(view);
    CHECK(view->state_code == static_cast<std::uint8_t>(FrontState::War));
    CHECK(view->pressure_x100 == 4321);
    CHECK(view->people == 4200);
    CHECK(view->own_people == 1200);
    CHECK(view->contribution.points_x100 == 275);
    CHECK(view->contribution.lost == 41);
    CHECK(view->summoned);
    CHECK(view->summons_satisfied);  // Combined service qualifies despite each unit being below 1000.
    CHECK_FALSE(view->summons_overdue);
    const std::array forces{FrontForce{fixture.world.find_army(first), 0},
                            FrontForce{fixture.world.find_army(second), 0},
                            FrontForce{fixture.world.find_army(foreign), 0}};
    const auto& rules = *fixture.config.army_rules;
    CHECK(view->defence == front_month(rules, *fixture.world.find_front(kNorthFront), forces, 0).defence);
    CHECK(view->power == front_power(rules, *forces[0].unit, 0) + front_power(rules, *forces[1].unit, 0) +
                             front_power(rules, *forces[2].unit, 0));
    CHECK(fixture.world.compute_hash() == hash);
    CHECK(fixture.world.rng().save() == rng);
    other.points_x100 = 1;
    other.losses = 1;
    REQUIRE(fixture.world.set_front_contribution(other));
    CHECK(pat::game::build_front_view(test::army::view_context(fixture)) == view);
    auto row = *fixture.world.find_front(kNorthFront);
    row.state = FrontState::Truce;
    row.call_since = kNoDate;
    REQUIRE(fixture.world.set_front(row));
    const auto truce = pat::game::build_front_view(test::army::view_context(fixture));
    REQUIRE(truce);
    CHECK(truce->people == 0);
    CHECK(truce->power == 0);
    CHECK(truce->defence == 0);
    CHECK_FALSE(truce->summoned);
}

TEST_CASE("Army front summons becomes overdue exactly on its configured deadline") {
    MovementFixture fixture;
    front(fixture);
    auto rules = std::make_shared<ArmyRules>(*fixture.config.army_rules);
    rules->front_call_grace_days = 2;
    fixture.config.army_rules = rules;
    auto view = pat::game::build_front_view(test::army::view_context(fixture));
    REQUIRE(view);
    CHECK(view->summoned);
    CHECK_FALSE(view->summons_overdue);
    CHECK(view->contribution.points_x100 == 0);
    (void)fixture.world.advance_day();
    CHECK_FALSE(pat::game::build_front_view(test::army::view_context(fixture))->summons_overdue);
    (void)fixture.world.advance_day();
    CHECK(pat::game::build_front_view(test::army::view_context(fixture))->summons_overdue);
}
