#include "pat/sim/army/advisor.hpp"
#include "pat/sim/army/front.hpp"
#include "pat/sim/army/upkeep.hpp"
#include "pat/sim/calendar.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/economy/ledger.hpp"
#include "pat/sim/save.hpp"

#include <algorithm>
#include <array>
#include <utility>
#include <variant>

#include "../src/sim/army/front_internal.hpp"
#include "army_battle_fixture.hpp"
#include "world_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::army;
using pat::test::army::add_rebels;
using pat::test::army::decisive;
using pat::test::army::MovementFixture;
constexpr Owner kHouse{OwnerKind::Dynasty, DynastyId(0)};

void open_call(World& world) {
    Front north;
    north.front = kNorthFront;
    north.state = FrontState::War;
    north.call_since = north.state_since = world.today();
    north.pressure_x100 = 6200;
    north.enemy_x100 = 6000;
    REQUIRE(world.set_front(north));
}

void install_defence(Simulation& simulation) {
    pat::test::army::install_battle(simulation);
    install_army_ai_system(simulation);
}

struct CrownFrontFixture : MovementFixture {
    static constexpr Owner crown{OwnerKind::Crown, {}};
    ArmyId guard = 0;

    explicit CrownFrontFixture(Date start = Date::from_ymd(1703, 7, 1)) : MovementFixture(start) {
        REQUIRE(world.set_province_owner_kind(ProvinceId(0), economy::OwnerKind::Crown));
        REQUIRE(world.add_manpower(crown, 1000) == 1000);
        REQUIRE(world.set_initial_treasury(economy::AccountRef::crown(), 10'000'000));
        REQUIRE(world.set_group_size(ProvinceId(0), economy::Group::Townsfolk, 20'000) == 20'000);
        auto regular = *world.find_army(id);
        REQUIRE(world.remove_army(id));
        regular.owner_kind = OwnerKind::Crown;
        regular.owner = {};
        regular.comp = {500, 0, 0, 0};
        const auto created = world.create_army(regular);
        REQUIRE(created);
        id = *created;
        regular.tag = ArmyTag::Guard;
        regular.comp = {2000, 0, 0, 0};
        const auto home = world.create_army(regular);
        REQUIRE(home);
        guard = *home;
        open_call(world);
        auto north = *world.find_front(kNorthFront);
        north.pressure_x100 = 5000;
        REQUIRE(world.set_front(north));
    }

    std::vector<Command> orders(std::span<const Command> pending = {}) const {
        return propose_army_commands(army_snapshot(world, content(), crown, pending), *config.army_rules);
    }
};
}  // namespace

TEST_CASE("army advisor: crown sends regulars to a revolt on its weekly turn and replay restores the march") {
    MovementFixture f;
    decisive(f);
    REQUIRE(f.world.set_province_owner_kind(ProvinceId(0), economy::OwnerKind::Crown));
    REQUIRE(f.world.set_province_owner_kind(ProvinceId(1), economy::OwnerKind::Crown));
    const auto rebel = add_rebels(f, ProvinceId(1), 200);
    auto regular = *f.world.find_army(f.id);
    regular.owner_kind = OwnerKind::Crown;
    regular.owner = {};
    regular.comp = {9000, 0, 0, 0};
    REQUIRE(f.world.remove_army(f.id));
    const auto regiment = f.world.create_army(regular);
    REQUIRE(regiment);
    regular.tag = ArmyTag::Guard;
    const auto guard = f.world.create_army(regular);
    REQUIRE(guard);

    Simulation live(f.world, f.config);
    install_defence(live);
    for (int day = 0; day < 7; ++day) {
        const auto& tick = live.tick();
        if (is_weekly_slot(0, tick.date))
            break;
        CHECK(live.pending_internal().empty());
    }
    REQUIRE(live.pending_internal().size() == 1);
    const auto& order = live.pending_internal().front();
    REQUIRE_FALSE(order.actor.valid());
    const auto* march = std::get_if<cmd::OrderMove>(&order.payload);
    REQUIRE(march);
    CHECK(march->army == *regiment);
    CHECK(march->target == ProvinceId(1));

    auto saved = deserialize_save(
        serialize_save(live.world(), live.pending_internal()), nullptr, f.config.army_routes.get());
    REQUIRE(saved);
    Simulation resumed(f.world, f.config);
    install_defence(resumed);
    resumed.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
    for (int day = 0; day < 24 && live.world().find_army(rebel); ++day) {
        REQUIRE(live.tick().internal_commands.rejected == 0);
        REQUIRE(resumed.tick().internal_commands.rejected == 0);
        CHECK(std::ranges::equal(live.pending_internal(), resumed.pending_internal()));
        CHECK(live.world().compute_hash() == resumed.world().compute_hash());
    }
    CHECK_FALSE(live.world().find_army(rebel));
    const auto* soldier = live.world().find_army(*regiment);
    REQUIRE(soldier);
    CHECK(soldier->province == ProvinceId(1));
    CHECK(soldier->wins == 1);
    const auto* home = live.world().find_army(*guard);
    REQUIRE(home);
    CHECK(home->province == ProvinceId(0));
    CHECK(home->battles == 0);
    CHECK(live.world().check_invariants().empty());
}

TEST_CASE("army advisor: crown musters for the isolated uprising its existing regiment cannot reach") {
    MovementFixture f;
    decisive(f);
    for (const auto p : {0U, 1U, 4U})
        REQUIRE(f.world.set_province_owner_kind(ProvinceId(p), economy::OwnerKind::Crown));
    constexpr Owner crown{OwnerKind::Crown, {}};
    REQUIRE(f.world.add_manpower(crown, 1000) == 1000);
    REQUIRE(f.world.set_initial_treasury(economy::AccountRef::crown(), 10'000'000));
    (void)add_rebels(f, ProvinceId(1), 200);
    (void)add_rebels(f, ProvinceId(4), 200);
    auto field = *f.world.find_army(f.id);
    field.owner_kind = OwnerKind::Crown;
    field.owner = {};
    REQUIRE(f.world.create_army(field));
    const auto snapshot = army_snapshot(f.world, f.content(), crown);
    const auto orders = propose_army_commands(snapshot, *f.config.army_rules);
    REQUIRE(orders.size() == 2);
    const auto* move = std::get_if<cmd::OrderMove>(&orders[0].payload);
    const auto* recruit = std::get_if<cmd::RaiseArmy>(&orders[1].payload);
    REQUIRE(move);
    REQUIRE(recruit);
    CHECK(move->target == ProvinceId(1));
    CHECK(recruit->province == ProvinceId(4));
    CHECK(recruit->owner_kind == OwnerKind::Crown);
    CHECK(check_raise(f.world, *f.config.army_rules, nullptr, {}, *recruit).empty());
}

TEST_CASE("army advisor: crown sends one regular to an active northern call at fifty pressure") {
    MovementFixture f;
    constexpr Owner crown{OwnerKind::Crown, {}};
    auto regular = *f.world.find_army(f.id);
    regular.comp = {3000, 0, 0, 0};
    regular.owner_kind = OwnerKind::Crown;
    regular.owner = {};
    REQUIRE(f.world.remove_army(f.id));
    const auto regiment = f.world.create_army(regular);
    REQUIRE(regiment);
    f.id = *regiment;
    const auto second = f.world.create_army(regular);
    REQUIRE(second);
    regular.tag = ArmyTag::Guard;
    const auto guard = f.world.create_army(regular);
    REQUIRE(guard);
    open_call(f.world);
    auto north = *f.world.find_front(kNorthFront);
    north.pressure_x100 = 5000;
    bool expected = true;
    SUBCASE("at the threshold") {}
    SUBCASE("below the threshold") {
        north.pressure_x100 = 4999;
        expected = false;
    }
    SUBCASE("war without a call") {
        north.call_since = kNoDate;
        expected = false;
    }
    SUBCASE("tension is not war") {
        north.state = FrontState::Tension;
        expected = false;
    }
    SUBCASE("guard alone stays home") {
        REQUIRE(f.world.remove_army(f.id));
        REQUIRE(f.world.remove_army(*second));
        expected = false;
    }
    REQUIRE(f.world.set_front(north));
    const auto orders =
        propose_army_commands(army_snapshot(f.world, f.content(), crown), *f.config.army_rules);
    if (!expected) {
        CHECK(orders.empty());
        return;
    }
    REQUIRE(orders.size() == 1);
    CHECK_FALSE(orders.front().actor.valid());
    const auto* send = std::get_if<cmd::AssignToFront>(&orders.front().payload);
    REQUIRE(send);
    CHECK(send->army == f.id);
    CHECK(send->front == kNorthFront);
    CHECK(check_front_assignment(f.world, *f.config.army_rules, {}, *send).empty());
    CHECK(propose_army_commands(army_snapshot(f.world, f.content(), crown, orders), *f.config.army_rules)
              .empty());
    CommandLog log;
    REQUIRE(process_commands(f.world, orders, CommandSource::Internal, log, f.content()).applied == 1);
    CHECK(f.world.find_army(f.id)->pos_kind == PosKind::OnFront);
    CHECK(propose_army_commands(army_snapshot(f.world, f.content(), crown), *f.config.army_rules).empty());
    CHECK(f.world.find_army(*guard)->pos_kind == PosKind::InProvince);
}

TEST_CASE("army advisor: visible uprising keeps crown regulars off the northern front") {
    MovementFixture f;
    decisive(f);
    REQUIRE(f.world.set_province_owner_kind(ProvinceId(0), economy::OwnerKind::Crown));
    REQUIRE(f.world.set_province_owner_kind(ProvinceId(1), economy::OwnerKind::Crown));
    constexpr Owner crown{OwnerKind::Crown, {}};
    auto regular = *f.world.find_army(f.id);
    regular.owner_kind = OwnerKind::Crown;
    regular.owner = {};
    REQUIRE(f.world.remove_army(f.id));
    const auto regiment = f.world.create_army(regular);
    REQUIRE(regiment);
    f.id = *regiment;
    const auto second = f.world.create_army(regular);
    REQUIRE(second);
    open_call(f.world);
    (void)add_rebels(f, ProvinceId(1), 200);
    const auto defence =
        propose_army_commands(army_snapshot(f.world, f.content(), crown), *f.config.army_rules);
    REQUIRE(defence.size() == 1);
    CHECK(std::holds_alternative<cmd::OrderMove>(defence.front().payload));
    // An already-covered uprising still prevents the spare regiment from leaving.
    CHECK(propose_army_commands(army_snapshot(f.world, f.content(), crown, defence), *f.config.army_rules)
              .empty());
}

TEST_CASE("army advisor: crown replaces a missing front regiment only for an unanswered active call") {
    CrownFrontFixture f;
    bool expected = true;
    SUBCASE("at fifty pressure with only an undersized home regular") {}
    SUBCASE("guard alone can stay home while a regular is recruited") {
        REQUIRE(f.world.remove_army(f.id));
    }
    SUBCASE("below fifty pressure") {
        auto north = *f.world.find_front(kNorthFront);
        north.pressure_x100 = 4999;
        REQUIRE(f.world.set_front(north));
        expected = false;
    }
    SUBCASE("war without a call") {
        auto north = *f.world.find_front(kNorthFront);
        north.call_since = kNoDate;
        REQUIRE(f.world.set_front(north));
        expected = false;
    }
    SUBCASE("tension is not war") {
        auto north = *f.world.find_front(kNorthFront);
        north.state = FrontState::Tension;
        REQUIRE(f.world.set_front(north));
        expected = false;
    }
    SUBCASE("an undersized front regiment allows a second contingent") {
        auto regular = *f.world.find_army(f.id);
        regular.pos_kind = PosKind::OnFront;
        regular.front = kNorthFront;
        REQUIRE(f.world.update_army(regular));
    }
    SUBCASE("another regular in training prevents duplicate recruiting") {
        auto regular = *f.world.find_army(f.id);
        regular.flags = kArmyTraining;
        regular.ready_on = f.world.today() + 10;
        REQUIRE(f.world.update_army(regular));
        expected = false;
    }
    SUBCASE("reserve one man short") {
        REQUIRE(f.world.spend_manpower(CrownFrontFixture::crown, 1) == 1);
        expected = false;
    }
    SUBCASE("no treasury district") {
        REQUIRE(f.world.set_province_owner_kind(ProvinceId(0), economy::OwnerKind::Church));
        expected = false;
    }
    const auto orders = f.orders();
    CHECK(f.world.find_army(f.guard)->pos_kind == PosKind::InProvince);
    if (!expected) {
        CHECK(orders.empty());
        return;
    }
    REQUIRE(orders.size() == 1);
    const auto* recruit = std::get_if<cmd::RaiseArmy>(&orders.front().payload);
    REQUIRE(recruit);
    CHECK_FALSE(orders.front().actor.valid());
    CHECK(recruit->owner_kind == OwnerKind::Crown);
    CHECK(recruit->tag == ArmyTag::Regular);
    CHECK(recruit->comp == Composition{1000, 0, 0, 0});
    CHECK(check_raise(f.world, *f.config.army_rules, nullptr, {}, *recruit).empty());
    CHECK(f.orders(orders).empty());
    CommandLog log;
    REQUIRE(process_commands(f.world, orders, CommandSource::Internal, log, f.content()).applied == 1);
    CHECK(f.orders().empty());
    const auto training = std::ranges::find_if(f.world.army().armies, [](const auto& unit) {
        return unit.owner_kind == OwnerKind::Crown && (unit.flags & kArmyTraining);
    });
    REQUIRE(training != f.world.army().armies.end());
    auto ready = *training;
    ready.flags &= ~kArmyTraining;
    ready.ready_on = kNoDate;
    REQUIRE(f.world.update_army(ready));
    const auto dispatch = f.orders();
    REQUIRE(dispatch.size() == 1);
    const auto* send = std::get_if<cmd::AssignToFront>(&dispatch.front().payload);
    REQUIRE(send);
    CHECK(send->army == ready.id);
    CHECK(check_front_assignment(f.world, *f.config.army_rules, {}, *send).empty());
    CHECK(f.world.find_army(f.guard)->pos_kind == PosKind::InProvince);
}

TEST_CASE("army advisor: a suitable home regular answers the front instead of buying a replacement") {
    CrownFrontFixture f;
    auto regular = *f.world.find_army(f.id);
    regular.comp = {1000, 0, 0, 0};
    REQUIRE(f.world.update_army(regular));
    const auto snapshot = army_snapshot(f.world, f.content(), CrownFrontFixture::crown);
    CHECK_FALSE(snapshot.muster);
    const auto orders = propose_army_commands(snapshot, *f.config.army_rules);
    REQUIRE(orders.size() == 1);
    REQUIRE(std::holds_alternative<cmd::AssignToFront>(orders.front().payload));
    CHECK(std::get<cmd::AssignToFront>(orders.front().payload).army == f.id);
}

TEST_CASE("army advisor: a covered visible uprising also prevents front replacement recruiting") {
    CrownFrontFixture f;
    REQUIRE(f.world.set_province_owner_kind(ProvinceId(1), economy::OwnerKind::Crown));
    (void)add_rebels(f, ProvinceId(1), 200);
    const std::vector<Command> pending{{{}, cmd::OrderMove{f.id, ProvinceId(1), 0}}};
    const auto snapshot = army_snapshot(f.world, f.content(), CrownFrontFixture::crown, pending);
    REQUIRE_FALSE(snapshot.threats.empty());
    CHECK(snapshot.threats.front().covered);
    CHECK_FALSE(snapshot.muster);
    CHECK(propose_army_commands(snapshot, *f.config.army_rules).empty());
}

TEST_CASE("army advisor: background protects houses without taking orders for the player or managed agents") {
    MovementFixture f;
    decisive(f);
    CharacterInit member;
    member.dynasty = DynastyId(0);
    member.birth_date = Date::from_ymd(1670, 1, 1);
    REQUIRE(f.world.create_character(member).valid());
    (void)add_rebels(f, ProvinceId(1), 200);
    bool background = false;
    SUBCASE("ordinary player") {
        pat::test::start_game(f.world, DynastyId(0));
    }
    SUBCASE("E17 agent and background share a scheduler") {
        REQUIRE(f.world.enable_ai(ai::Difficulty::Realistic, 0));
        ai::Agent agent;
        agent.dynasty = DynastyId(0);
        agent.due = f.world.today();
        SUBCASE("managed") {
            agent.mode = HouseAiMode::Agent;
        }
        SUBCASE("background") {
            background = true;
            agent.mode = HouseAiMode::Background;
        }
        REQUIRE(f.world.set_ai_agent(agent));
    }
    Simulation live(f.world, f.config);
    install_army_ai_system(live);
    for (int day = 0; day < 7; ++day) {
        const auto& tick = live.tick();
        if (background && is_weekly_slot(1, tick.date)) {
            REQUIRE(live.pending_internal().size() == 1);
            CHECK(live.pending_internal().front().actor == DynastyId(0));
            CHECK(std::holds_alternative<cmd::OrderMove>(live.pending_internal().front().payload));
        } else {
            CHECK(live.pending_internal().empty());
        }
    }
}

TEST_CASE("army advisor: the active call admits a single contingent and local safety takes priority") {
    MovementFixture f;
    decisive(f);
    open_call(f.world);
    const auto second = f.world.create_army(*f.world.find_army(f.id));
    REQUIRE(second);
    const auto propose = [&] {
        return propose_army_commands(army_snapshot(f.world, f.content(), kHouse), *f.config.army_rules);
    };
    REQUIRE(f.world.set_court_favor({.dynasty = DynastyId(0), .favor_x100 = 6000}));
    CHECK(propose().empty());
    REQUIRE(f.world.set_court_favor({.dynasty = DynastyId(0), .favor_x100 = 5999}));
    const auto call = propose();
    REQUIRE(call.size() == 1);
    const auto* send = std::get_if<cmd::AssignToFront>(&call.front().payload);
    REQUIRE(send);
    CHECK(send->army == f.id);
    CHECK(check_front_assignment(f.world, *f.config.army_rules, call.front().actor, *send).empty());
    CHECK(propose_army_commands(army_snapshot(f.world, f.content(), kHouse, call), *f.config.army_rules)
              .empty());

    (void)add_rebels(f, ProvinceId(1), 200);
    const auto defence = propose();
    REQUIRE(defence.size() == 1);
    CHECK(std::holds_alternative<cmd::OrderMove>(defence.front().payload));
}

TEST_CASE("army advisor: disband only an idle levy without a local threat") {
    MovementFixture f;
    auto levy = *f.world.find_army(f.id);
    levy.tag = ArmyTag::Levy;
    levy.levy_until = f.world.today() + 90;
    const auto id = f.world.create_army(levy);
    REQUIRE(id);
    const auto orders =
        propose_army_commands(army_snapshot(f.world, f.content(), kHouse), *f.config.army_rules);
    REQUIRE(orders.size() == 1);
    const auto* disband = std::get_if<cmd::DisbandArmy>(&orders.front().payload);
    REQUIRE(disband);
    CHECK(disband->army == *id);
    CHECK(disband->reason == cmd::ArmyDisbandReason::Owner);
    CHECK(check_disband(f.world, *f.config.army_rules, orders.front().actor, *disband).empty());
}

TEST_CASE("army advisor: second crown contingent requires a real aggregate front deficit") {
    CrownFrontFixture f;
    auto first = *f.world.find_army(f.id);
    first.pos_kind = PosKind::OnFront;
    first.front = kNorthFront;
    REQUIRE(f.world.update_army(first));
    auto home = first;
    home.pos_kind = PosKind::InProvince;
    home.front = 0;
    home.comp = {1000, 0, 0, 0};
    const auto spare = f.world.create_army(home);
    REQUIRE(spare);
    auto north = *f.world.find_front(kNorthFront);
    north.pressure_x100 = 10'000;
    REQUIRE(f.world.set_front(north));
    std::vector<Command> pending;
    bool expected = true;
    SUBCASE("pressure cap cannot hide the shortfall") {}
    SUBCASE("a second already deployed contingent closes the two regiment limit") {
        home.id = *spare;
        home.pos_kind = PosKind::OnFront;
        home.front = kNorthFront;
        REQUIRE(f.world.update_army(home));
        expected = false;
    }
    SUBCASE("a queued second contingent closes the two regiment limit") {
        pending.push_back({{}, cmd::AssignToFront{*spare, kNorthFront}});
        expected = false;
    }
    SUBCASE("an allied contingent supplies the missing defence") {
        auto ally = first;
        ally.owner_kind = OwnerKind::Dynasty;
        ally.owner = DynastyId(1);
        ally.comp = {3000, 0, 0, 0};
        REQUIRE(f.world.create_army(ally));
        expected = false;
    }
    SUBCASE("a recalled ally no longer supplies the missing defence") {
        auto ally = first;
        ally.owner_kind = OwnerKind::Dynasty;
        ally.owner = DynastyId(1);
        ally.comp = {3000, 0, 0, 0};
        const auto id = f.world.create_army(ally);
        REQUIRE(id);
        pending.push_back({DynastyId(1), cmd::RecallFromFront{*id, cmd::FrontRecall::Owner}});
    }
    SUBCASE("a queued ally supplies the missing defence") {
        auto ally = home;
        ally.owner_kind = OwnerKind::Dynasty;
        ally.owner = DynastyId(1);
        ally.comp = {3000, 0, 0, 0};
        const auto id = f.world.create_army(ally);
        REQUIRE(id);
        pending.push_back({DynastyId(1), cmd::AssignToFront{*id, kNorthFront}});
        expected = false;
    }
    SUBCASE("the current enemy level is pulled toward the next month before comparing") {
        north.enemy_x100 = 0;
        REQUIRE(f.world.set_front(north));
        auto rules = *f.config.army_rules;
        rules.front_enemy_pull_pm = 1000;
        f.config.army_rules = std::make_shared<const ArmyRules>(rules);
        // The small first contingent can cover zero enemy, but not the actual monthly pull.
    }
    SUBCASE("visible rebels retain priority over the second contingent") {
        (void)add_rebels(f, ProvinceId(1), 200);
        const auto orders = f.orders();
        CHECK(std::ranges::none_of(orders, [](const Command& order) {
            return std::holds_alternative<cmd::AssignToFront>(order.payload);
        }));
        return;
    }
    const auto before = f.world.compute_hash();
    const auto orders = f.orders(pending);
    CHECK(f.world.compute_hash() == before);
    CHECK(f.world.find_army(f.guard)->pos_kind == PosKind::InProvince);
    if (!expected) {
        CHECK(orders.empty());
        return;
    }
    REQUIRE(orders.size() == 1);
    const auto* send = std::get_if<cmd::AssignToFront>(&orders.front().payload);
    REQUIRE(send);
    CHECK(send->army == *spare);
    pending.insert(pending.end(), orders.begin(), orders.end());
    CHECK(f.orders(pending).empty());
}

TEST_CASE("army advisor: aggregate defence equal to mean assault does not justify a second contingent") {
    CrownFrontFixture f;
    auto first = *f.world.find_army(f.id);
    first.pos_kind = PosKind::OnFront;
    first.front = kNorthFront;
    REQUIRE(f.world.update_army(first));
    auto rules = *f.config.army_rules;
    rules.front_enemy_pull_pm = 0;
    rules.front_aggr = 1000;
    const std::array forces{FrontForce{&first, 0}};
    auto north = *f.world.find_front(kNorthFront);
    const auto defence = front_month(rules, north, forces, 500).defence;
    north.enemy_x100 = static_cast<std::int32_t>(defence);
    bool expected = false;
    SUBCASE("equality is enough") {}
    SUBCASE("one unit of unmet assault requires reinforcement") {
        ++north.enemy_x100;
        expected = true;
    }
    REQUIRE(f.world.set_front(north));
    f.config.army_rules = std::make_shared<const ArmyRules>(rules);
    const auto orders = f.orders();
    if (expected) {
        REQUIRE(orders.size() == 1);
        CHECK(std::holds_alternative<cmd::RaiseArmy>(orders.front().payload));
    } else {
        CHECK(orders.empty());
    }
}

TEST_CASE("army advisor: second front recruitment preserves reserve treasury and queue constraints") {
    CrownFrontFixture f;
    auto first = *f.world.find_army(f.id);
    first.pos_kind = PosKind::OnFront;
    first.front = kNorthFront;
    REQUIRE(f.world.update_army(first));
    bool expected = false;
    std::vector<Command> pending;
    SUBCASE("one recruit below the reserve threshold") {
        REQUIRE(f.world.spend_manpower(CrownFrontFixture::crown, 1) == 1);
    }
    SUBCASE("empty treasury") {
        const auto balance = f.world.treasury(economy::AccountRef::crown());
        REQUIRE(f.world.post_money(economy::AccountRef::crown(), economy::LedgerCode::Adjustment, -balance) ==
                -balance);
    }
    SUBCASE("a regular is already training") {
        auto trainee = first;
        trainee.pos_kind = PosKind::InProvince;
        trainee.front = 0;
        trainee.flags = kArmyTraining;
        trainee.ready_on = f.world.today() + 90;
        REQUIRE(f.world.create_army(trainee));
    }
    SUBCASE("a front recruitment order is already queued") {
        const auto orders = f.orders();
        REQUIRE(orders.size() == 1);
        REQUIRE(std::holds_alternative<cmd::RaiseArmy>(orders.front().payload));
        pending = orders;
    }
    SUBCASE("a funded and supplied second contingent can be recruited") {
        expected = true;
    }
    const auto orders = f.orders(pending);
    if (expected) {
        REQUIRE(orders.size() == 1);
        CHECK(std::holds_alternative<cmd::RaiseArmy>(orders.front().payload));
    } else {
        CHECK(orders.empty());
    }
}

TEST_CASE("army advisor: monthly receipts precede a coincident weekly front decision") {
    CrownFrontFixture f(Date::from_ymd(1700, 1, 1));
    REQUIRE(events_for(f.world.today()).new_month);
    REQUIRE(is_weekly_slot(0, f.world.today()));
    auto rules = *f.config.army_rules;
    rules.front_aggr = 1000;
    rules.front_enemy_pull_pm = 0;
    rules.front_loss_base_ppm = 100'000;
    rules.front_loss_pressure_ppm = 0;
    f.config.army_rules = std::make_shared<const ArmyRules>(rules);
    auto first = *f.world.find_army(f.id);
    first.comp = {2000, 0, 0, 0};
    first.pos_kind = PosKind::OnFront;
    first.front = kNorthFront;
    first.pay_arrears_months = 2;
    REQUIRE(f.world.update_army(first));
    auto home = first;
    home.pos_kind = PosKind::InProvince;
    home.front = 0;
    home.comp = {1000, 0, 0, 0};
    home.pay_arrears_months = 0;
    const auto spare = f.world.create_army(home);
    REQUIRE(spare);
    std::vector<Command> pending{
        {{},
         cmd::ApplyArmyAttrition{ProvinceId(0), cmd::AttritionReason::Pay, {pay_step(rules, first, true)}}}};
    const auto early =
        front::projected_forces(f.world, rules, f.config.army_routes.get(), pending, f.world.today() + 1);
    auto north = *f.world.find_front(kNorthFront);
    const auto paid = front::contingent(f.world, north, early.units);
    north.enemy_x100 = static_cast<std::int32_t>(front_month(rules, north, paid, 500).defence);
    REQUIRE(f.world.set_front(north));
    // Pay alone leaves exactly enough defence. No unissued monthly loss is forecast.
    CHECK(f.orders(pending).empty());
    const auto month = front_month(rules, north, paid, 500);
    pending.push_back({{},
                       cmd::SetFrontState{kNorthFront,
                                          cmd::FrontStep::Monthly,
                                          FrontState::War,
                                          cmd::FrontReason::Threshold,
                                          month.next.pressure_x100,
                                          month.next.enemy_x100,
                                          month.next.fatigue_x100,
                                          month.next.losses_month,
                                          month.crossed}});
    bool expected = true;
    bool experience_gained = false;
    SUBCASE("issued monthly casualties now require the spare regular") {}
    SUBCASE("the issued random outcome supplies its actual experience gain") {
        const auto issued = front_month(rules, north, paid, 0);
        auto& receipt = std::get<cmd::SetFrontState>(pending.back().payload);
        receipt.pressure = issued.next.pressure_x100;
        receipt.crossed = issued.crossed;
        expected = false;
        experience_gained = true;
    }
    SUBCASE("a queued armistice prevents deployment") {
        pending.push_back(
            {{},
             cmd::SetFrontState{
                 kNorthFront, cmd::FrontStep::State, FrontState::Truce, cmd::FrontReason::Event}});
        expected = false;
    }
    SUBCASE("a queued pressure adjustment closes the crown threshold") {
        pending.push_back({{},
                           cmd::SetFrontState{kNorthFront,
                                              cmd::FrontStep::Adjust,
                                              FrontState::War,
                                              cmd::FrontReason::Event,
                                              4999,
                                              north.enemy_x100,
                                              month.next.fatigue_x100}});
        expected = false;
    }
    const auto before = f.world.compute_hash();
    const auto projected =
        front::projected_forces(f.world, rules, f.config.army_routes.get(), pending, f.world.today() + 1);
    const auto orders = f.orders(pending);
    CHECK(f.world.compute_hash() == before);  // Includes the RNG state.
    if (expected) {
        REQUIRE(orders.size() == 1);
        const auto* send = std::get_if<cmd::AssignToFront>(&orders.front().payload);
        REQUIRE(send);
        CHECK(send->army == *spare);
    } else {
        CHECK(orders.empty());
    }
    REQUIRE(f.world.set_army_monthly_dates(f.world.today(), kNoDate));
    f.world.advance_day();
    CommandLog log;
    REQUIRE(process_commands(f.world, pending, CommandSource::Internal, log, f.content()).applied ==
            pending.size());
    const auto* actual_front = f.world.find_front(kNorthFront);
    REQUIRE(actual_front);
    CHECK(actual_front->state == projected.row.state);
    CHECK(actual_front->pressure_x100 == projected.row.pressure_x100);
    CHECK(actual_front->enemy_x100 == projected.row.enemy_x100);
    CHECK(actual_front->fatigue_x100 == projected.row.fatigue_x100);
    CHECK(actual_front->losses_month == projected.row.losses_month);
    const auto at = std::ranges::find(projected.units, f.id, &Army::id);
    REQUIRE(at != projected.units.end());
    const auto* actual = f.world.find_army(f.id);
    REQUIRE(actual);
    CHECK(actual->comp == at->comp);
    CHECK(actual->morale_x100 == at->morale_x100);
    CHECK(actual->experience == at->experience);
    CHECK(at->experience == first.experience + (experience_gained ? 1 : 0));
    const auto actual_forces = front::contingent(f.world, *actual_front, f.world.army().armies);
    const auto projected_forces = front::contingent(f.world, projected.row, projected.units);
    CHECK(front_month(rules, *actual_front, actual_forces, 500).defence ==
          front_month(rules, projected.row, projected_forces, 500).defence);
}

TEST_CASE("army advisor: an issued monthly receipt retains its command order casualty cohort") {
    CrownFrontFixture f(Date::from_ymd(1700, 1, 1));
    auto rules = *f.config.army_rules;
    rules.front_loss_base_ppm = 100'000;
    rules.front_loss_pressure_ppm = 0;
    auto first = *f.world.find_army(f.id);
    first.pos_kind = PosKind::OnFront;
    first.front = kNorthFront;
    REQUIRE(f.world.update_army(first));
    auto home = first;
    home.pos_kind = PosKind::InProvince;
    home.front = 0;
    home.comp = {1000, 0, 0, 0};
    const auto spare = f.world.create_army(home);
    REQUIRE(spare);
    const auto north = *f.world.find_front(kNorthFront);
    const Command send{{}, cmd::AssignToFront{*spare, kNorthFront}};
    std::vector<Command> pending;
    bool sent_before = false;
    SUBCASE("a contingent assigned before the receipt shares its losses") {
        pending.push_back(send);
        sent_before = true;
    }
    SUBCASE("a contingent assigned after the receipt does not share its losses") {}
    const auto opening = front::projected_forces(f.world, rules, nullptr, pending, f.world.today() + 1);
    const auto forces = front::contingent(f.world, north, opening.units);
    const auto month = front_month(rules, north, forces, 500);
    pending.push_back({{},
                       cmd::SetFrontState{kNorthFront,
                                          cmd::FrontStep::Monthly,
                                          FrontState::War,
                                          cmd::FrontReason::Threshold,
                                          month.next.pressure_x100,
                                          month.next.enemy_x100,
                                          month.next.fatigue_x100,
                                          month.next.losses_month,
                                          month.crossed}});
    if (!sent_before)
        pending.push_back(send);
    const auto projected = front::projected_forces(f.world, rules, nullptr, pending, f.world.today() + 1);
    const auto opening_unit = std::ranges::find(projected.units, f.id, &Army::id);
    REQUIRE(opening_unit != projected.units.end());
    CHECK(opening_unit->pos_kind == PosKind::None);  // 500 men fall below the regular minimum.
    const auto reinforcement = std::ranges::find(projected.units, *spare, &Army::id);
    REQUIRE(reinforcement != projected.units.end());
    CHECK(reinforcement->pos_kind == PosKind::OnFront);
    CHECK(reinforcement->size() == (sent_before ? 900 : 1000));
    pending.push_back({{}, cmd::RecallFromFront{*spare, cmd::FrontRecall::Owner}});
    const auto recalled = front::projected_forces(f.world, rules, nullptr, pending, f.world.today() + 1);
    const auto returned = std::ranges::find(recalled.units, *spare, &Army::id);
    REQUIRE(returned != recalled.units.end());
    CHECK(returned->pos_kind == PosKind::InProvince);
    CHECK(returned->ready_on == f.world.today() + 1 + rules.front_return_days);
    pending.push_back({{}, cmd::DisbandArmy{*spare, cmd::ArmyDisbandReason::Owner}});
    const auto dismissed = front::projected_forces(f.world, rules, nullptr, pending, f.world.today() + 1);
    const auto removed = std::ranges::find(dismissed.units, *spare, &Army::id);
    REQUIRE(removed != dismissed.units.end());
    CHECK(removed->pos_kind == PosKind::None);
}

TEST_CASE("army advisor: an issued monthly receipt crossing fifty sends crown relief in the same slot") {
    CrownFrontFixture f(Date::from_ymd(1700, 1, 1));
    REQUIRE(events_for(f.world.today()).new_month);
    REQUIRE(is_weekly_slot(0, f.world.today()));
    auto rules = *f.config.army_rules;
    rules.front_aggr = 1000;
    rules.front_enemy_pull_pm = 0;
    f.config.army_rules = std::make_shared<const ArmyRules>(rules);
    auto first = *f.world.find_army(f.id);
    first.comp = {1000, 0, 0, 0};
    first.pos_kind = PosKind::OnFront;
    first.front = kNorthFront;
    REQUIRE(f.world.update_army(first));
    auto home = first;
    home.pos_kind = PosKind::InProvince;
    home.front = 0;
    const auto spare = f.world.create_army(home);
    REQUIRE(spare);
    auto north = *f.world.find_front(kNorthFront);
    north.pressure_x100 = 4999;
    const auto forces = front::contingent(f.world, north, f.world.army().armies);
    const auto defence = front_month(rules, north, forces, 500).defence;
    north.enemy_x100 = static_cast<std::int32_t>(defence + 1);
    SUBCASE("the issued receipt reaches exactly fifty") {}
    SUBCASE("the issued receipt rises above fifty") {
        north.enemy_x100 += 100;
    }
    REQUIRE(f.world.set_front(north));
    CHECK(f.orders().empty());
    const auto month = front_month(rules, north, forces, 500);
    REQUIRE(month.next.pressure_x100 >= 5000);
    std::vector<Command> pending{{{},
                                  cmd::SetFrontState{kNorthFront,
                                                     cmd::FrontStep::Monthly,
                                                     FrontState::War,
                                                     cmd::FrontReason::Threshold,
                                                     month.next.pressure_x100,
                                                     month.next.enemy_x100,
                                                     month.next.fatigue_x100,
                                                     month.next.losses_month,
                                                     month.crossed}}};
    const auto before = f.world.compute_hash();
    const auto orders = f.orders(pending);
    CHECK(f.world.compute_hash() == before);
    REQUIRE(orders.size() == 1);
    const auto* send = std::get_if<cmd::AssignToFront>(&orders.front().payload);
    REQUIRE(send);
    CHECK(send->army == *spare);
    pending.insert(pending.end(), orders.begin(), orders.end());
    CHECK(f.orders(pending).empty());
    f.world.advance_day();
    CommandLog log;
    REQUIRE(process_commands(f.world, pending, CommandSource::Internal, log, f.content()).applied == 2);
    CHECK(f.world.find_front(kNorthFront)->pressure_x100 == month.next.pressure_x100);
    CHECK(f.world.find_army(*spare)->pos_kind == PosKind::OnFront);
    CHECK(f.world.find_army(f.guard)->pos_kind == PosKind::InProvince);
}
