#include "pat/sim/army/advisor.hpp"
#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/march_forecast.hpp"
#include "pat/sim/army/siege.hpp"

#include <array>
#include <variant>
#include <vector>

#include "army_battle_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::army;
using pat::test::army::add_rebels;
using pat::test::army::decisive;
using pat::test::army::MovementFixture;
const Owner kHouse{OwnerKind::Dynasty, DynastyId(0)};

std::vector<cmd::OrderMove> moves(const std::vector<Command>& commands) {
    std::vector<cmd::OrderMove> result;
    for (const auto& command : commands) {
        if (const auto* move = std::get_if<cmd::OrderMove>(&command.payload)) {
            result.push_back(*move);
        }
    }
    return result;
}

void validate_advice(const MovementFixture& f, const std::vector<Command>& commands) {
    for (const auto& command : commands) {
        if (const auto* move = std::get_if<cmd::OrderMove>(&command.payload)) {
            CHECK(check_move(f.world, *f.config.army_rules, f.config.army_routes.get(), command.actor, *move)
                      .empty());
        } else if (const auto* siege = std::get_if<cmd::OrderSiege>(&command.payload)) {
            CHECK(check_siege(f.world, command.actor, *siege).empty());
        } else {
            FAIL_CHECK("suppression scene produced an unrelated command");
        }
    }
}

void strengthen(MovementFixture& f) {
    decisive(f);
    auto unit = *f.world.find_army(f.id);
    unit.comp = {12'000, 0, 0, 0};
    REQUIRE(f.world.update_army(unit));
}

std::vector<Command> advice(const MovementFixture& f, std::span<const Command> pending = {}) {
    return propose_army_commands(army_snapshot(f.world, f.content(), kHouse, pending), *f.config.army_rules);
}
}  // namespace

TEST_CASE("Army advisor chooses the nearest legal march rather than the lowest army id") {
    MovementFixture f;
    strengthen(f);
    auto near = *f.world.find_army(f.id);
    near.province = near.home = ProvinceId(1);
    const auto near_id = f.world.create_army(near);
    REQUIRE(near_id);
    const auto rebel = add_rebels(f, ProvinceId(2), 200);
    const auto snapshot = army_snapshot(f.world, f.content(), kHouse);
    const ArmyAdvisor advisor(snapshot, *f.config.army_rules);
    REQUIRE(advisor.eta_days(f.id, ProvinceId(2)));
    REQUIRE(advisor.eta_days(*near_id, ProvinceId(2)));
    CHECK(*advisor.eta_days(*near_id, ProvinceId(2)) < *advisor.eta_days(f.id, ProvinceId(2)));
    CHECK(advisor.threat(ProvinceId(2)));
    REQUIRE(advisor.estimate_battle(*near_id, rebel));
    const auto commands = propose_army_commands(snapshot, *f.config.army_rules);
    const auto orders = moves(commands);
    REQUIRE(orders.size() == 1);
    CHECK(orders[0].army == *near_id);
    CHECK(orders[0].target == ProvinceId(2));
    validate_advice(f, commands);
}

TEST_CASE("Army advisor battle preview shares march supply and battle arithmetic without mutation") {
    MovementFixture f;
    const auto rebel = add_rebels(f, ProvinceId(2), 2000);
    const auto before = f.world.compute_hash();
    const auto rng = f.world.rng().save();
    const auto snapshot = army_snapshot(f.world, f.content(), kHouse);
    const ArmyAdvisor advisor(snapshot, *f.config.army_rules);
    const auto forecast = march_forecast(f.world,
                                         *f.config.army_rules,
                                         *f.config.army_routes,
                                         *f.world.find_army(f.id),
                                         ProvinceId(2),
                                         f.world.today() + 1);
    REQUIRE(forecast);
    CHECK(advisor.eta_days(f.id, ProvinceId(2)) == forecast->days);
    auto attacker = *f.world.find_army(f.id);
    attacker.supply_x100 = forecast->supply_x100;
    CHECK(attacker.supply_x100 < f.world.find_army(f.id)->supply_x100);
    const auto expected =
        estimate_battle(*f.config.army_rules, attacker, *f.world.find_army(rebel), BattleContext{});
    const auto estimate = advisor.estimate_battle(f.id, rebel);
    REQUIRE(estimate);
    CHECK(estimate->sides == expected.sides);
    CHECK(estimate->p_win_pm == expected.p_win_pm);
    CHECK(estimate->p_win_pm < 650);
    const auto commands = propose_army_commands(snapshot, *f.config.army_rules);
    CHECK(moves(commands).empty());
    CHECK(advisor.threat(ProvinceId(2)));
    CHECK(f.world.compute_hash() == before);
    CHECK(f.world.rng().save() == rng);
    CHECK(moves(propose_army_commands(snapshot, *f.config.army_rules)) == moves(commands));
}

TEST_CASE("Army advisor cannot bypass the first defender by choosing a weaker army in the same province") {
    MovementFixture f;
    decisive(f);
    const auto first = add_rebels(f, ProvinceId(1), 8'000);
    const auto second = add_rebels(f, ProvinceId(1), 200);
    const auto snapshot = army_snapshot(f.world, f.content(), kHouse);
    const ArmyAdvisor advisor(snapshot, *f.config.army_rules);
    const auto strong = advisor.estimate_battle(f.id, first);
    const auto weak = advisor.estimate_battle(f.id, second);
    REQUIRE(strong);
    REQUIRE(weak);
    CHECK(strong->p_win_pm < f.config.army_rules->ai_attack_min_pm);
    CHECK(weak->p_win_pm >= f.config.army_rules->ai_attack_min_pm);
    CHECK(propose_army_commands(snapshot, *f.config.army_rules).empty());
}

TEST_CASE("Army advisor suppresses house threats only on owned territory") {
    MovementFixture f;
    strengthen(f);
    f.world.set_province_owner(ProvinceId(1), DynastyId(1));
    (void)add_rebels(f, ProvinceId(1), 200);
    const auto snapshot = army_snapshot(f.world, f.content(), kHouse);
    const ArmyAdvisor advisor(snapshot, *f.config.army_rules);
    CHECK(advisor.threat(ProvinceId(1)));
    CHECK(moves(advice(f)).empty());
    CHECK_FALSE(advisor.eta_days(f.id, ProvinceId(1)));
}

TEST_CASE("Army advisor does not change sibling decisions when a hidden enemy changes") {
    MovementFixture f;
    strengthen(f);
    for (std::uint32_t p = 2; p < 5; ++p) {
        f.world.set_province_owner(ProvinceId(p), DynastyId(1));
    }
    (void)add_rebels(f, ProvinceId(1), 200);
    const auto hidden = add_rebels(f, ProvinceId(3), 500);
    const auto before_snapshot = army_snapshot(f.world, f.content(), kHouse);
    const ArmyAdvisor before(before_snapshot, *f.config.army_rules);
    const auto commands = propose_army_commands(before_snapshot, *f.config.army_rules);
    REQUIRE(moves(commands).size() == 1);
    CHECK_FALSE(before.threat(ProvinceId(3)));
    CHECK_FALSE(before.estimate_battle(f.id, hidden));
    auto changed = *f.world.find_army(hidden);
    changed.comp = {30'000, 0, 0, 0};
    changed.quality = 99;
    REQUIRE(f.world.update_army(changed));
    const auto after_snapshot = army_snapshot(f.world, f.content(), kHouse);
    const ArmyAdvisor after(after_snapshot, *f.config.army_rules);
    CHECK_FALSE(after.threat(ProvinceId(3)));
    CHECK_FALSE(after.estimate_battle(f.id, hidden));
    CHECK(moves(propose_army_commands(after_snapshot, *f.config.army_rules)) == moves(commands));
}

TEST_CASE("Army advisor reserves units and pending target coverage") {
    MovementFixture f;
    strengthen(f);
    (void)add_rebels(f, ProvinceId(1), 200);
    (void)add_rebels(f, ProvinceId(2), 200);
    const auto commands = advice(f);
    const auto orders = moves(commands);
    REQUIRE(orders.size() == 1);
    CHECK(orders[0].army == f.id);
    validate_advice(f, commands);
    CHECK(moves(advice(f, commands)).empty());

    auto support = *f.world.find_army(f.id);
    const auto support_id = f.world.create_army(support);
    REQUIRE(support_id);
    const std::array<Command, 1> pending{{{DynastyId(0), cmd::OrderMove{f.id, ProvinceId(1), 0}}}};
    const auto additional = advice(f, pending);
    const auto remaining = moves(additional);
    REQUIRE(remaining.size() == 1);
    CHECK(remaining[0].army == *support_id);
    CHECK(remaining[0].target == ProvinceId(2));
    validate_advice(f, additional);
}

TEST_CASE("Army advisor leaves the crown guard in place") {
    MovementFixture f;
    strengthen(f);
    auto guard = *f.world.find_army(f.id);
    guard.owner_kind = OwnerKind::Crown;
    guard.owner = DynastyId{};
    guard.tag = ArmyTag::Guard;
    REQUIRE(f.world.remove_army(f.id));
    const auto created = f.world.create_army(guard);
    REQUIRE(created);
    f.id = *created;
    REQUIRE(f.world.set_province_owner_kind(ProvinceId(0), economy::OwnerKind::Crown));
    REQUIRE(f.world.set_province_owner_kind(ProvinceId(1), economy::OwnerKind::Crown));
    (void)add_rebels(f, ProvinceId(1), 200);
    const auto snapshot = army_snapshot(f.world, f.content(), Owner{OwnerKind::Crown, DynastyId{}});
    const auto commands = propose_army_commands(snapshot, *f.config.army_rules);
    for (const auto& move : moves(commands)) {
        CHECK(move.army != f.id);
    }
}

TEST_CASE("Army advisor orders a legal local siege and shares the weekly forecast") {
    MovementFixture f;
    Fortress fort;
    fort.province = ProvinceId(0);
    fort.level = 2;
    fort.holder = FortHolder::Rebels;
    fort.garrison = fort.garrison_max = 400;
    fort.stores_days = 90;
    REQUIRE(f.world.set_fortress(fort));
    const auto snapshot = army_snapshot(f.world, f.content(), kHouse);
    const ArmyAdvisor advisor(snapshot, *f.config.army_rules);
    CHECK(advisor.threat(ProvinceId(0)));
    const auto forecast = advisor.estimate_siege(f.id, ProvinceId(0));
    REQUIRE(forecast);
    Siege siege;
    siege.province = ProvinceId(0);
    siege.besieger_kind = OwnerKind::Dynasty;
    siege.besieger = DynastyId(0);
    siege.lead_army = f.id;
    siege.started = f.world.today() + 1;
    const std::array<Army, 1> attackers{*f.world.find_army(f.id)};
    const auto expected = siege_week(*f.config.army_rules, siege, fort, attackers, false);
    CHECK(forecast->fortress == expected.fortress);
    CHECK(forecast->siege.progress_pm == expected.siege.progress_pm);
    CHECK(forecast->attacker_losses == expected.attacker_losses);
    CHECK(forecast->capitulated == expected.capitulated);
    const auto commands = propose_army_commands(snapshot, *f.config.army_rules);
    REQUIRE(commands.size() == 1);
    const auto* order = std::get_if<cmd::OrderSiege>(&commands[0].payload);
    REQUIRE(order);
    CHECK(order->army == f.id);
    CHECK(order->province == ProvinceId(0));
    validate_advice(f, commands);
    CHECK(advice(f, commands).empty());
}
