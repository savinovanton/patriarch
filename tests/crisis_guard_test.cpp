#include "pat/sim/army/rules.hpp"
#include "pat/sim/army/upkeep.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis/guard.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/succession_rules.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <variant>

namespace {

using namespace pat::sim;
using namespace pat::sim::crisis;
using pat::core::Fixed32;

constexpr auto kStart = Date::from_ymd(1703, 4, 30);
constexpr std::uint64_t kSeed = 412;
constexpr DynastyId kCrown{0}, kLoyal{1}, kHostile{2};
constexpr court::OfficeTypeId kColonel = 8;
constexpr court::OfficeTypeId kGeneral = 9;

struct Fixture {
    World world{kStart, kSeed};
    CourtRules court_rules = CourtRules::defaults();
    CrisisRules rules = CrisisRules::defaults();
    CharacterId emperor;
    CharacterId loyal;
    CharacterId hostile;

    Fixture() {
        REQUIRE(world.enable_dynasty_mode());
        for (const auto house : {kCrown, kLoyal, kHostile}) {
            REQUIRE(world.create_dynasty(pat::core::StringId(house.value() + 1U)) == house);
            REQUIRE(world.set_dynasty_head(house, person(house)));
            world.add_honor(house, 600);
        }
        emperor = person(kCrown);
        loyal = person(kLoyal);
        hostile = person(kHostile);
        REQUIRE(world.enable_economy(kCrown));
        const auto crown_head = world.dynasties().head[kCrown.index()];
        const auto loyal_head = world.dynasties().head[kLoyal.index()];
        const auto hostile_head = world.dynasties().head[kHostile.index()];
        REQUIRE(world.add_opinion(loyal_head, emperor, Fixed32::from_int(65), 1));
        REQUIRE(world.add_opinion(hostile_head, emperor, Fixed32::from_int(-40), 1));
        REQUIRE(world.add_opinion(loyal_head, crown_head, Fixed32::from_int(-80), 1));
        REQUIRE(world.add_opinion(loyal, emperor, Fixed32::from_int(-90), 1));
        Realm realm;
        realm.enabled = 1;
        realm.emperor = emperor;
        realm.line_house = realm.throne_house = kCrown;
        realm.reign_start = kStart - 100;
        realm.guard_control_x100 = 2000;
        realm.stability_x100 = rules.balance.stability_base * 100;
        realm.band = 1;
        REQUIRE(world.set_crisis_realm(realm));
    }

    CharacterId person(DynastyId house) {
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = Date::from_ymd(1663, 1, 1);
        init.skills.fill(Fixed32::from_int(15));
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    court::OfficeId appoint(court::OfficeTypeId type, std::uint32_t locus, CharacterId holder) {
        const auto office = world.add_court_office({.type = type,
                                                    .locus = locus,
                                                    .holder = holder,
                                                    .appointer = kCrown,
                                                    .since = kStart,
                                                    .patron = {}});
        REQUIRE(office.has_value());
        return *office;
    }

    void enable_armies() {
        REQUIRE(world.create_province(pat::core::StringId(100), kCrown, Fixed32::from_int(100)) ==
                ProvinceId(0));
        REQUIRE(world.enable_army(ProvinceId(0)));
    }

    army::ArmyId add_guard(std::uint8_t arrears = 0) {
        army::Army row;
        row.owner_kind = army::OwnerKind::Crown;
        row.tag = army::ArmyTag::Guard;
        row.pos_kind = army::PosKind::InProvince;
        row.province = row.home = ProvinceId(0);
        row.comp = {1500, 0, 0, 0};
        row.morale_x100 = 7500;
        row.supply_x100 = 10000;
        row.pay_arrears_months = arrears;
        row.raised_on = kStart;
        const auto id = world.create_army(row);
        REQUIRE(id.has_value());
        return *id;
    }

    Simulation simulation(bool with_court = true) const {
        Simulation sim(world);
        if (with_court) {
            sim.set_court_content(std::make_shared<const CourtRules>(court_rules));
        }
        install_monthly_system(
            sim,
            std::make_shared<const CrisisRules>(rules),
            std::make_shared<const economy::EconomyRules>(economy::EconomyRules::defaults()),
            std::make_shared<const SuccessionRules>(SuccessionRules::defaults()));
        return sim;
    }
};

std::int64_t term_value(const economy::Breakdown& explanation, std::uint16_t code) {
    const auto node = explanation.find(code);
    REQUIRE(node != economy::kNoNode);
    return explanation.node(node).value;
}

}  // namespace

TEST_CASE("crisis guard: fixed colonel seats use each active holder's house opinion of the sovereign") {
    Fixture f;
    f.appoint(kGeneral, 0, f.hostile);
    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, 0) == 2000);
    f.appoint(kColonel, 0, f.loyal);
    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, 0) == 4975);
    f.appoint(kColonel, 1, f.hostile);
    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, 0) == 6375);

    family::PersonStatus status;
    status.character = f.hostile;
    status.flags = family::kPersonTonsured;
    status.tonsured_on = kStart;
    REQUIRE(f.world.set_family_status(status));
    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, 0) == 4975);

    f.court_rules.offices[kColonel - 1].seats.slots = 1;
    f.rules.balance.guard_loyalty_pm = 151;
    economy::Breakdown explanation;
    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, 0, &explanation) == 6981);
    CHECK(explanation.is_consistent());
    CHECK(explanation.find(16415) != economy::kNoNode);
}

TEST_CASE("crisis guard: negative crown treasury and shift explain control and both clamps") {
    Fixture f;
    const auto crown = economy::AccountRef::crown();
    REQUIRE(f.world.set_initial_treasury(economy::AccountRef::of(kLoyal), 100));
    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, 0) == 2000);
    REQUIRE(f.world.set_initial_treasury(crown, -1));

    economy::Breakdown explanation;
    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, 500, &explanation) == 1500);
    CHECK(explanation.root().code == 16410);
    CHECK(explanation.total() == Fixed32::from_int(15).raw());
    CHECK(term_value(explanation, 16411) == Fixed32::from_int(60).raw());
    CHECK(term_value(explanation, 16412) == Fixed32::from_int(-40).raw());
    CHECK(term_value(explanation, 16413) == Fixed32::from_int(-10).raw());
    CHECK(term_value(explanation, 16414) == Fixed32::from_int(5).raw());
    CHECK(explanation.find(16415) == economy::kNoNode);
    CHECK(explanation.is_consistent());

    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, -2500, &explanation) == 0);
    CHECK(term_value(explanation, 16415) == Fixed32::from_int(15).raw());
    CHECK(explanation.is_consistent());
    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, 10000, &explanation) == 10000);
    CHECK(term_value(explanation, 16415) == Fixed32::from_int(-10).raw());
    CHECK(explanation.is_consistent());
}

TEST_CASE("crisis guard: real guard size morale and arrears replace the treasury penalty") {
    Fixture f;
    const auto crown = economy::AccountRef::crown();
    REQUIRE(f.world.set_initial_treasury(crown, -1));
    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, 0) == 1000);
    f.enable_armies();
    const auto id = f.add_guard();
    economy::Breakdown explanation;
    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, 0, &explanation) == 1900);
    CHECK(term_value(explanation, 16413) == 0);
    CHECK(term_value(explanation, 16416) == -250 * std::int64_t{Fixed32::one_raw} / 100);
    CHECK(term_value(explanation, 16417) == 150 * std::int64_t{Fixed32::one_raw} / 100);
    CHECK(explanation.is_consistent());

    REQUIRE(f.world.post_money(crown, economy::LedgerCode::Adjustment, 2) == 2);
    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, 0) == 1900);
    auto row = *f.world.find_army(id);
    row.pay_arrears_months = 2;
    REQUIRE(f.world.update_army(row));
    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, 0, &explanation) == 1100);
    CHECK(term_value(explanation, 16413) == Fixed32::from_int(-8).raw());
    CHECK(term_value(explanation, 16416) == -250 * std::int64_t{Fixed32::one_raw} / 100);
    CHECK(term_value(explanation, 16417) == 150 * std::int64_t{Fixed32::one_raw} / 100);
    CHECK(explanation.is_consistent());
    REQUIRE(f.world.post_money(crown, economy::LedgerCode::Adjustment, -2) == -2);
    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, 0) == 1100);

    using Control = cmd::SetGuardControl;
    CHECK(adjust_guard_control(f.world, f.court_rules, f.rules, 500) == Control{1600, 500, Control::kShift});
    const auto monthly = monthly_guard_control(f.world, f.court_rules, f.rules);
    REQUIRE(monthly.has_value());
    CHECK(*monthly == Control{1100, 0, Control::kMonthly});
}

TEST_CASE("crisis guard: missing real guard is a size penalty without a treasury penalty") {
    Fixture f;
    f.enable_armies();
    REQUIRE(f.world.set_initial_treasury(economy::AccountRef::crown(), -1));
    economy::Breakdown explanation;
    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, 0, &explanation) == 1000);
    CHECK(term_value(explanation, 16416) == Fixed32::from_int(-10).raw());
    CHECK(term_value(explanation, 16417) == 0);
    CHECK(term_value(explanation, 16413) == 0);
    CHECK(explanation.is_consistent());
}

TEST_CASE("crisis guard: configured army rules reach calculations and both command paths") {
    Fixture f;
    f.enable_armies();
    const auto id = f.add_guard(2);
    auto military = army::ArmyRules::defaults();
    military.guard_target_size = 1000;
    military.guard_morale_pivot_x100 = 6000;
    military.guard_morale_slope = 500;
    military.guard_pay_step_x100 = 250;
    military.guard_absent_x100 = -1700;
    economy::Breakdown explanation;
    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, 0, &explanation, &military) == 2750);
    CHECK(term_value(explanation, 16416) == Fixed32::from_int(5).raw());
    CHECK(term_value(explanation, 16417) == 750 * std::int64_t{Fixed32::one_raw} / 100);
    CHECK(term_value(explanation, 16413) == Fixed32::from_int(-5).raw());
    CHECK(explanation.is_consistent());
    using Control = cmd::SetGuardControl;
    CHECK(adjust_guard_control(f.world, f.court_rules, f.rules, 100, {}, &military) ==
          Control{2850, 100, Control::kShift});
    const auto monthly = monthly_guard_control(f.world, f.court_rules, f.rules, {}, &military);
    REQUIRE(monthly.has_value());
    CHECK(*monthly == Control{2750, 0, Control::kMonthly});

    REQUIRE(f.world.remove_army(id));
    CHECK(calculate_guard_control(f.world, f.court_rules, f.rules, 0, &explanation, &military) == 300);
    CHECK(term_value(explanation, 16416) == -1700 * std::int64_t{Fixed32::one_raw} / 100);
    CHECK(explanation.is_consistent());
}

TEST_CASE("crisis guard: the last regiment disbanded on a monthly boundary produces one distinct shock") {
    Fixture f;
    f.enable_armies();
    const auto first = f.add_guard();
    const auto second = f.add_guard();
    auto sim = f.simulation();
    using Control = cmd::SetGuardControl;
    const auto disband = [](army::ArmyId id) {
        return Command{{}, cmd::DisbandArmy{id, cmd::ArmyDisbandReason::Event}};
    };
    sim.restore_state(f.world, {disband(first), disband(second), disband(second)});
    const auto& tick = sim.tick();
    REQUIRE(tick.events.new_month);
    CHECK(tick.internal_commands.applied == 2);
    CHECK(tick.internal_commands.rejected == 1);
    REQUIRE(sim.world().army().armies.empty());
    int shocks = 0;
    for (const auto& order : sim.pending_internal()) {
        const auto* control = std::get_if<Control>(&order.payload);
        if (!control || control->reason == Control::kMonthly)
            continue;
        ++shocks;
        CHECK(*control == Control{0, -2000, Control::kDestroyed});
    }
    REQUIRE(shocks == 1);
    (void)sim.tick();
    CHECK(sim.world().crisis().realm.guard_shift_x100 == -2000);
    for (const auto& order : sim.pending_internal())
        CHECK_FALSE(std::holds_alternative<Control>(order.payload));
}

TEST_CASE("crisis guard: consecutive unpaid months shock the realm only on the unreliable transition") {
    Fixture f;
    f.enable_armies();
    const auto id = f.add_guard(2);
    auto row = *f.world.find_army(id);
    row.morale_x100 = 4000;
    REQUIRE(f.world.update_army(row));
    REQUIRE(f.world.set_army_monthly_dates(kStart, kNoDate));
    auto sim = f.simulation();
    const auto pay = [](const army::Army& unit) {
        return Command{{},
                       cmd::ApplyArmyAttrition{unit.province,
                                               cmd::AttritionReason::Pay,
                                               {army::pay_step(army::ArmyRules::defaults(), unit, true)}}};
    };
    sim.restore_state(f.world, {pay(row)});
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    REQUIRE(sim.world().find_army(id) != nullptr);
    CHECK((sim.world().find_army(id)->flags & army::kArmyUnreliable) != 0);
    using Control = cmd::SetGuardControl;
    int shocks = 0;
    for (const auto& order : sim.pending_internal()) {
        if (const auto* control = std::get_if<Control>(&order.payload);
            control && control->reason == Control::kUnreliable) {
            ++shocks;
            CHECK(control->shift_x100 == -1500);
        }
    }
    REQUIRE(shocks == 1);
    (void)sim.tick();
    CHECK(sim.world().crisis().realm.guard_shift_x100 == -1500);
    auto resumed = sim.world();
    REQUIRE(resumed.set_army_monthly_dates(resumed.today(), kNoDate));
    sim.restore_state(resumed, {pay(*resumed.find_army(id))});
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    REQUIRE(sim.world().find_army(id) != nullptr);
    CHECK(sim.world().find_army(id)->pay_arrears_months == 4);
    for (const auto& order : sim.pending_internal())
        CHECK_FALSE(std::holds_alternative<Control>(order.payload));
}

TEST_CASE("crisis guard: a batch accumulates bribe and capital shifts and monthly decay moves toward zero") {
    Fixture f;
    using Control = cmd::SetGuardControl;
    const Command bribe{{}, adjust_guard_control(f.world, f.court_rules, f.rules, 1200)};
    CHECK(std::get<Control>(bribe.payload) == Control{3200, 1200, Control::kShift});
    const std::array first{bribe};
    const auto capital = adjust_guard_control(f.world, f.court_rules, f.rules, -2500, first);
    CHECK(capital == Control{700, -1300, Control::kShift});

    const std::array<Command, 3> pending{bribe, Command{{}, capital}, Command{kLoyal, Control{0, 0}}};
    const auto monthly = monthly_guard_control(f.world, f.court_rules, f.rules, pending);
    REQUIRE(monthly.has_value());
    CHECK(*monthly == Control{1000, -1000, Control::kMonthly});

    for (const auto shift : {-100, 100, 300}) {
        const std::array<Command, 1> earlier{Command{{}, Control{2000 + shift, shift, Control::kShift}}};
        const auto decay = monthly_guard_control(f.world, f.court_rules, f.rules, earlier);
        REQUIRE(decay.has_value());
        CHECK(*decay == Control{2000, 0, Control::kMonthly});
    }
    CHECK_FALSE(monthly_guard_control(f.world, f.court_rules, f.rules));

    const auto high = adjust_guard_control(
        f.world, f.court_rules, f.rules, std::numeric_limits<std::int32_t>::max(), first);
    CHECK(high == Control{10000, 10000, Control::kShift});
    const auto low = adjust_guard_control(
        f.world, f.court_rules, f.rules, std::numeric_limits<std::int32_t>::min(), pending);
    CHECK(low == Control{0, -10000, Control::kShift});
}

TEST_CASE("crisis guard: plot pull scales access contributions and stops at guard control") {
    Fixture f;
    Plot plot;
    plot.organizer = kLoyal;
    plot.organizer_char = f.loyal;
    plot.candidate = f.loyal;
    plot.target = f.emperor;
    plot.created = kStart;
    const auto id = f.world.add_crisis_plot(plot);
    REQUIRE(id.has_value());

    constexpr auto access = static_cast<std::size_t>(Contribution::Access);
    const auto* leader = f.world.find_crisis_plot_member(*id, f.loyal);
    REQUIRE(leader != nullptr);
    auto organizer = *leader;
    organizer.contrib[access] = 8;
    REQUIRE(f.world.update_crisis_plot_member(organizer));
    PlotMember member;
    member.plot = *id;
    member.character = f.hostile;
    member.dynasty = kHostile;
    member.joined = kStart;
    member.role = PlotRole::Member;
    member.contrib[access] = 15;
    REQUIRE(f.world.add_crisis_plot_member(member));
    CHECK(plot_guard_pull_x100(f.world, *id, f.rules) == 2000);
    f.rules.balance.guard_access_to_guard_pm = 750;
    CHECK(plot_guard_pull_x100(f.world, *id, f.rules) == 1725);
}

TEST_CASE("crisis guard: system actor and source are required before a snapshot can be committed") {
    Fixture f;
    using Control = cmd::SetGuardControl;
    const CommandContent content{.court = &f.court_rules, .crisis = &f.rules};
    const Command system{{}, Control{4500, 400, Control::kShift}};
    CHECK(static_cast<std::uint16_t>(type_of(system)) == 159);
    CHECK(validate(f.world, system, content, CommandSource::Internal).has_value());
    const auto external = validate(f.world, system, content);
    REQUIRE_FALSE(external.has_value());
    CHECK(external.error().reason == Rejection::NotAuthorized);
    const auto house = validate(f.world, {kLoyal, system.payload}, content, CommandSource::Internal);
    REQUIRE_FALSE(house.has_value());
    CHECK(house.error().reason == Rejection::NotAuthorized);

    for (const auto bad :
         {Control{-1, 0}, Control{10001, 0}, Control{0, -10001}, Control{0, 10001}, Control{0, 0, 2}}) {
        const auto verdict = validate(f.world, {{}, bad}, content, CommandSource::Internal);
        REQUIRE_FALSE(verdict.has_value());
        CHECK(verdict.error().reason == Rejection::InvalidArgument);
    }
    World disabled{kStart, kSeed};
    const auto off = validate(disabled, system, content, CommandSource::Internal);
    REQUIRE_FALSE(off.has_value());
    CHECK(off.error().reason == Rejection::InvalidState);

    auto sim = f.simulation(false);
    REQUIRE(sim.submit(system));
    CHECK(sim.tick().external_commands.rejected == 1);
    REQUIRE(sim.command_log().size() == 1);
    CHECK(sim.command_log().entries().front().outcome == Rejection::NotAuthorized);
    REQUIRE(sim.pending_internal().size() == 1);
    CHECK(std::holds_alternative<cmd::SetRealmState>(sim.pending_internal().front().payload));
    (void)sim.tick();
    CHECK(sim.world().crisis().realm.guard_control_x100 == 2000);
    CHECK(sim.world().crisis().realm.guard_shift_x100 == 0);
}

TEST_CASE("crisis guard: monthly control sees replacement appointments and is reproduced by replay") {
    Fixture f;
    using Control = cmd::SetGuardControl;
    const auto old = f.appoint(kColonel, 0, f.hostile);
    auto realm = f.world.crisis().realm;
    realm.guard_control_x100 = 3400;
    REQUIRE(f.world.set_crisis_realm(realm));
    auto sim = f.simulation();
    REQUIRE(sim.submit({kCrown, cmd::DismissOffice{old}}));
    REQUIRE(sim.submit({kCrown, cmd::AssignOffice{kColonel, 0, f.loyal, 0, {}}}));

    ReplayRecorder recorder(kSeed, 412, kStart, 1);
    const auto& month = sim.tick();
    REQUIRE(month.events.new_month);
    REQUIRE(month.external_commands.applied == 2);
    recorder.after_tick(sim);
    REQUIRE(sim.pending_internal().size() == 2);
    const auto* pending = std::get_if<Control>(&sim.pending_internal().back().payload);
    REQUIRE(pending != nullptr);
    CHECK(*pending == Control{4975, 0, Control::kMonthly});
    // The second day also opens seats at court. Verify both pending crisis orders and account
    // for the extra internal orders individually.
    const auto offset = sim.command_log().size();
    const auto& second = sim.tick();
    REQUIRE(second.internal_commands.rejected == 0);
    const auto accepted = sim.command_log().entries().subspan(offset);
    REQUIRE(accepted.size() == second.internal_commands.applied);
    REQUIRE(accepted.size() >= 3);
    CHECK(std::holds_alternative<cmd::SetRealmState>(accepted[0].command.payload));
    const auto* change = std::get_if<cmd::SetCrisisPhase>(&accepted[1].command.payload);
    REQUIRE(change != nullptr);
    CHECK(*change == cmd::SetCrisisPhase{1, 0, 1});
    CHECK(std::holds_alternative<Control>(accepted[2].command.payload));
    for (const auto& extra : accepted.subspan(3)) {
        CHECK(std::holds_alternative<cmd::OpenVacancy>(extra.command.payload));
    }
    recorder.after_tick(sim);
    CHECK(sim.world().crisis().realm.guard_control_x100 == 4975);

    const auto log = CommandLog::deserialize(sim.command_log().serialize());
    REQUIRE(log.has_value());
    CHECK(log.value() == sim.command_log());

    const auto replay = deserialize_replay(serialize_replay(recorder.finish(sim)));
    REQUIRE(replay.has_value());
    auto playback = f.simulation();
    CHECK(play_replay(playback, replay.value()).ok);
    CHECK(playback.world().compute_hash() == sim.world().compute_hash());
    CHECK(playback.command_log() == sim.command_log());
}
