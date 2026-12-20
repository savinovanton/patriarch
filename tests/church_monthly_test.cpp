#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/date.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/sim/religion/church.hpp"
#include "pat/sim/religion/systems.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>

#include "world_fixture.hpp"

using namespace pat::sim;
namespace rel = pat::sim::religion;

namespace {

constexpr auto kStart = Date::from_ymd(1703, 1, 31);

rel::ChurchState starting_church() {
    rel::ChurchState church;
    church.authority_x100 = 6000;
    church.unity_x100 = 4500;
    church.dependence_x100 = 5500;
    church.head_since = church.agenda_since = kStart;
    return church;
}

World church_world(bool enabled = true) {
    World world(kStart, 7);
    REQUIRE(world.enable_dynasty_mode());
    const auto house = world.create_dynasty(pat::core::StringId(10));
    CharacterInit head;
    head.dynasty = house;
    head.sex = Sex::Male;
    head.birth_date = Date::from_ymd(1670, 1, 1);
    REQUIRE(world.create_character(head).valid());
    if (enabled)
        REQUIRE(world.enable_religion(rel::ReligionRules::defaults()));
    return world;
}

ProvinceId province(World& world, std::uint32_t key, std::int32_t thousands) {
    const auto id = world.create_province(
        pat::core::StringId(key), DynastyId(0), pat::core::Fixed32::from_int(thousands));
    REQUIRE(id.valid());
    return id;
}

void set_persecuted_share(World& world, ProvinceId province, std::uint16_t amount) {
    auto row = world.province_faith(province);
    row.faith[1] = 2;
    row.share_pm = {static_cast<std::uint16_t>(1000 - amount), amount, 0, 0};
    REQUIRE(world.set_province_faith(row));
}

std::int64_t term_value(const economy::Breakdown& breakdown, std::uint16_t code) {
    const auto node = breakdown.find(code);
    REQUIRE(node != economy::kNoNode);
    return breakdown.node(node).value;
}

void check_change_log(const World& world, rel::LogKind kind, std::int32_t previous, std::int32_t next) {
    CHECK(std::ranges::any_of(world.religion().log, [&](const rel::LogEntry& entry) {
        return entry.kind == kind && entry.date == world.today() && entry.subject == 0 && entry.a == next &&
               entry.b == previous;
    }));
}

}  // namespace

TEST_CASE("church monthly: documented starting targets and fixed point step") {
    const auto church = starting_church();
    const auto rules = rel::ReligionRules::defaults();
    const rel::ChurchMonthlyInputs inputs{.emperor_authority_x100 = 7000, .ob_avg_pm = 80};
    economy::Breakdown targets, agenda, policy;
    const auto plan = rel::plan_church_monthly(church, rules, inputs, kStart + 2, &targets, &agenda, &policy);

    CHECK(targets.root().code == 21400);
    CHECK(targets.is_consistent());
    CHECK(term_value(targets, 21401) == 4250);
    CHECK(term_value(targets, 21402) == 4100);
    CHECK(term_value(targets, 21403) == 6300);
    CHECK(plan.authority_x100 == 5913);
    CHECK(plan.unity_x100 == 4480);
    CHECK(plan.dependence_x100 == 5540);

    CHECK(agenda.root().code == 21410);
    CHECK(agenda.is_consistent());
    CHECK(term_value(agenda, 21411) == 5000);
    CHECK(term_value(agenda, 21412) == 1200);
    CHECK(term_value(agenda, 21413) == 2150);
    CHECK(plan.agenda == rel::ChurchAgenda::RestorePatriarchate);
    CHECK(policy.root().code == 21420);
    CHECK(policy.total() == 1);
}

TEST_CASE("church monthly: agenda loses only on utility and at its anniversary") {
    auto church = starting_church();
    church.head_form = rel::HeadForm::Synod;
    church.authority_x100 = 4000;
    church.dependence_x100 = 7600;
    church.agenda = rel::ChurchAgenda::ResistControl;
    auto rules = rel::ReligionRules::defaults();
    rel::ChurchMonthlyInputs inputs{.ob_avg_pm = 80};
    const auto anniversary = date_plus_months(kStart, 12);
    CHECK(rel::plan_church_monthly(church, rules, inputs, anniversary - 1).agenda ==
          rel::ChurchAgenda::ResistControl);

    inputs.ob_avg_pm = 79;  // 9.8 points of advantage falls below the hold bonus.
    CHECK(rel::plan_church_monthly(church, rules, inputs, anniversary).agenda ==
          rel::ChurchAgenda::ResistControl);
    inputs.ob_avg_pm = 80;  // Exactly 10 points of advantage qualifies on the anniversary.
    const auto plan = rel::plan_church_monthly(church, rules, inputs, anniversary);
    CHECK(plan.agenda == rel::ChurchAgenda::SuppressSchism);
    CHECK(plan.policy == rel::ChurchPolicy::Persecution);

    church.head_form = rel::HeadForm::Patriarch;
    church.authority_x100 = 5500;
    church.dependence_x100 = 4000;
    rules.agenda_hold_bonus = 0;
    inputs.ob_avg_pm = 0;
    CHECK(
        rel::plan_church_monthly(church, rules, inputs, anniversary).agenda ==
        rel::ChurchAgenda::ResistControl);  // The permanent head leaves only two eligible goals tied at zero.
}

TEST_CASE("church monthly: policy lock covers a crisis and thresholds are inclusive") {
    auto church = starting_church();
    church.agenda = rel::ChurchAgenda::SuppressSchism;
    church.policy = rel::ChurchPolicy::Persecution;
    church.authority_x100 = 4000;
    church.dependence_x100 = 5000;
    church.policy_locked_until = date_plus_months(kStart, 24);

    auto rules = rel::ReligionRules::defaults();
    rel::ChurchMonthlyInputs inputs{.crisis_phase = 2};
    const auto before_unlock = church.policy_locked_until - 1;
    CHECK(rel::plan_church_monthly(church, rules, inputs, before_unlock).policy ==
          rel::ChurchPolicy::Persecution);
    CHECK(rel::plan_church_monthly(church, rules, inputs, church.policy_locked_until).policy ==
          rel::ChurchPolicy::Tolerance);
    rules.policy_crisis_overrides_lock = true;
    CHECK(rel::plan_church_monthly(church, rules, inputs, before_unlock).policy ==
          rel::ChurchPolicy::Tolerance);

    const auto date = church.policy_locked_until;
    inputs.crisis_phase = 0;
    church.agenda_since = date;
    CHECK(rel::plan_church_monthly(church, rules, inputs, date).policy == rel::ChurchPolicy::Persecution);
    --church.dependence_x100;
    CHECK(rel::plan_church_monthly(church, rules, inputs, date).policy == rel::ChurchPolicy::Normal);
    church.authority_x100 = 2499;
    CHECK(rel::plan_church_monthly(church, rules, inputs, date).policy == rel::ChurchPolicy::Tolerance);
}

TEST_CASE("church monthly: population weights refresh the cache for the following month") {
    auto world = church_world();
    const auto rules = rel::ReligionRules::defaults();
    const auto small = province(world, 20, 100);
    (void)province(world, 21, 300);
    set_persecuted_share(world, small, 400);
    CHECK(rel::persecuted_share_pm(world, rules) == 200);
    REQUIRE(world.enable_economy());
    CHECK(rel::persecuted_share_pm(world, rules) == 100);

    auto meta = world.religion().meta;
    meta.ob_avg_pm = 80;
    REQUIRE(world.set_religion_meta(meta));
    REQUIRE(world.set_church_state(starting_church()));

    Simulation sim(std::move(world));
    install_religion_systems(sim);
    const auto& monthly = sim.tick();
    const auto system =
        std::ranges::find(monthly.systems, std::string_view{"church.monthly"}, &SystemRun::name);
    REQUIRE(system != monthly.systems.end());
    CHECK(system->cadence == Cadence::Monthly);
    CHECK(system->ran);
    CHECK(sim.world().religion().church.unity_x100 == 4500);
    CHECK(sim.world().religion().meta.ob_avg_pm == 80);
    REQUIRE(sim.pending_internal().size() == 1);
    CHECK(std::holds_alternative<cmd::AdjustChurchState>(sim.pending_internal().front().payload));
    const auto& applied = sim.tick();
    CHECK(applied.internal_commands.applied == 1);
    CHECK(sim.world().religion().church.unity_x100 == 4480);
    CHECK(sim.world().religion().meta.ob_avg_pm == 100);
    CHECK(sim.pending_internal().empty());
}

TEST_CASE("church conflict: dependence, persecution, share and the ceiling are explained in hundredths") {
    auto church = starting_church();
    church.policy = rel::ChurchPolicy::Tolerance;
    const auto rules = rel::ReligionRules::defaults();
    economy::Breakdown explain;

    CHECK(rel::church_conflict_x100(church, rules, 80, &explain) == 650);
    CHECK(explain.root().code == 21900);
    CHECK(explain.total() == 650);
    CHECK(explain.is_consistent());
    CHECK(term_value(explain, 21901) == 250);
    CHECK(term_value(explain, 21902) == 0);
    CHECK(term_value(explain, 21903) == 400);
    CHECK(term_value(explain, 21904) == 0);

    church.policy = rel::ChurchPolicy::Persecution;
    CHECK(rel::church_conflict_x100(church, rules, 80, &explain) == 1650);
    CHECK(term_value(explain, 21902) == 1000);
    CHECK(explain.is_consistent());

    church.dependence_x100 = 10'000;
    church.veto_heat_x100 = 10'000;
    CHECK(rel::church_conflict_x100(church, rules, 1000, &explain) == 10'000);
    CHECK(term_value(explain, 21905) == -8500);
    CHECK(explain.is_consistent());
}

TEST_CASE("church conflict: the due stability result uses the accepted input in either system order") {
    auto world = church_world(false);
    auto rules = std::make_shared<rel::ReligionRules>(rel::ReligionRules::defaults());
    rules->targets_dependence_emperor_pm = 0;  // Dependence stays at the Locum target of 55.
    rules->shares_owner_pull_micro = rules->shares_persecution_micro = rules->shares_diffusion_pm = 0;
    REQUIRE(world.enable_religion(*rules));
    const auto site = province(world, 20, 100);
    set_persecuted_share(world, site, 80);

    auto church = starting_church();
    church.policy = rel::ChurchPolicy::Tolerance;
    church.policy_locked_until = date_plus_months(kStart, 24);
    REQUIRE(world.set_church_state(church));
    crisis::Realm realm;
    realm.enabled = 1;
    realm.throne_house = realm.line_house = DynastyId(0);
    realm.emperor = world.living().front();
    realm.reign_start = kStart - 365;
    realm.authority_x100 = 7000;
    realm.stability_x100 = 5000;
    REQUIRE(world.set_crisis_realm(realm));

    Simulation sim(std::move(world));
    const auto install_crisis = [&] {
        crisis::install_monthly_system(
            sim,
            std::make_shared<const crisis::CrisisRules>(crisis::CrisisRules::defaults()),
            std::make_shared<const economy::EconomyRules>(economy::EconomyRules::defaults()),
            std::make_shared<const SuccessionRules>(SuccessionRules::defaults()));
    };
    SUBCASE("Church runs before stability") {
        install_religion_systems(sim, rules);
        install_crisis();
    }
    SUBCASE("stability runs before Church") {
        install_crisis();
        install_religion_systems(sim, rules);
    }

    constexpr auto slot = static_cast<std::size_t>(crisis::Component::Church);
    const auto church_input = [](const Command& command) {
        const auto* input = std::get_if<cmd::SetRealmInput>(&command.payload);
        return input != nullptr && input->slot == 2;
    };
    const auto check_pending = [&](std::int32_t expected) {
        const auto pending = sim.pending_internal();
        const auto input = std::ranges::find_if(pending, church_input);
        REQUIRE(input != pending.end());
        CHECK(std::ranges::count_if(pending, church_input) == 1);
        CHECK_FALSE(input->actor.valid());
        CHECK(std::get<cmd::SetRealmInput>(input->payload) == cmd::SetRealmInput{2, 1, expected});
    };
    const auto check_applied = [&](std::int32_t expected, std::int32_t target) {
        CHECK(sim.world().religion().church.conflict_sent_x100 == expected);
        CHECK(sim.world().crisis().realm.church_conflict_x100 == expected);
        CHECK(sim.world().crisis().realm.target_x100[slot] == target);
        const auto monthly =
            std::ranges::find_if(sim.command_log().entries(), [&](const LoggedCommand& entry) {
                const auto* state = std::get_if<cmd::SetRealmState>(&entry.command.payload);
                return entry.date == sim.world().today() && state != nullptr &&
                       state->kind != cmd::SetRealmState::kIllness;
            });
        REQUIRE(monthly != sim.command_log().entries().end());
        CHECK(monthly->accepted());
        const auto& calculated = std::get<cmd::SetRealmState>(monthly->command.payload);
        CHECK(calculated.church_conflict_x100 == expected);
        CHECK(calculated.target_x100[slot] == target);
    };

    CHECK(sim.tick().date == Date::from_ymd(1703, 2, 1));
    check_pending(650);
    CHECK(sim.world().religion().church.conflict_sent_x100 == 0);
    CHECK(sim.tick().internal_commands.rejected == 0);
    check_applied(650, -52);

    const auto march = Date::from_ymd(1703, 3, 1);
    sim.run_days(march - sim.world().today());
    CHECK(std::ranges::none_of(sim.pending_internal(), church_input));
    CHECK(sim.tick().internal_commands.rejected == 0);
    check_applied(650, -52);

    auto snapshot = sim.world();
    set_persecuted_share(snapshot, site, 120);
    sim.restore_state(std::move(snapshot), {});
    const auto april = Date::from_ymd(1703, 4, 1);
    sim.run_days(april - sim.world().today());
    check_pending(850);
    CHECK(sim.world().religion().church.conflict_sent_x100 == 650);
    CHECK(sim.tick().internal_commands.rejected == 0);
    check_applied(850, -68);
}

TEST_CASE("church monthly: twenty years respect both locks and preserve the vacancy") {
    auto world = church_world();
    const auto site = province(world, 20, 100);
    set_persecuted_share(world, site, 800);
    auto meta = world.religion().meta;
    meta.ob_avg_pm = 800;
    REQUIRE(world.set_religion_meta(meta));

    auto previous = starting_church();
    previous.policy = rel::ChurchPolicy::Tolerance;
    previous.policy_locked_until = date_plus_months(kStart, 24);
    REQUIRE(world.set_church_state(previous));
    Simulation sim(std::move(world));
    install_religion_systems(sim);

    std::int32_t agenda_changes = 0;
    std::int32_t policy_changes = 0;
    for (int month = 0; month < 240; ++month) {
        const auto boundary = sim.world().today().first_of_next_month() + 1;
        sim.run_days(boundary - sim.world().today());
        const auto& current = sim.world().religion().church;
        CHECK(current.authority_x100 >= 0);
        CHECK(current.authority_x100 <= 10'000);
        CHECK(current.unity_x100 >= 0);
        CHECK(current.unity_x100 <= 10'000);
        CHECK(current.dependence_x100 >= 0);
        CHECK(current.dependence_x100 <= 10'000);
        CHECK(current.head_form == rel::HeadForm::Locum);
        CHECK(current.head_since == kStart);

        if (current.agenda != previous.agenda) {
            ++agenda_changes;
            CHECK(boundary >= date_plus_months(previous.agenda_since, 12));
            CHECK(current.agenda_since == boundary);
            check_change_log(sim.world(),
                             rel::LogKind::AgendaChanged,
                             static_cast<std::int32_t>(previous.agenda),
                             static_cast<std::int32_t>(current.agenda));
        }
        if (current.policy != previous.policy) {
            ++policy_changes;
            CHECK(boundary >= previous.policy_locked_until);
            CHECK(current.policy_locked_until == date_plus_months(boundary, 24));
            check_change_log(sim.world(),
                             rel::LogKind::PolicyChanged,
                             static_cast<std::int32_t>(previous.policy),
                             static_cast<std::int32_t>(current.policy));
        }
        previous = current;
    }
    CHECK(agenda_changes > 0);
    CHECK(policy_changes > 0);
    for (const auto& entry : sim.command_log().entries()) {
        CHECK(entry.source == CommandSource::Internal);
        CHECK(entry.accepted());
    }
    CHECK(sim.world().rng().size() == 0);
    pat::test::require_valid(sim.world());
}

TEST_CASE("church monthly: both installation and enabled state are required") {
    auto seeded = church_world();
    REQUIRE(seeded.set_church_state(starting_church()));
    const auto before = seeded.religion();
    Simulation no_system(std::move(seeded));
    Simulation disabled(church_world(false));
    Simulation control(church_world(false));
    install_religion_systems(disabled);

    no_system.run_days(40);
    disabled.run_days(40);
    control.run_days(40);
    CHECK(no_system.world().religion() == before);
    CHECK(no_system.command_log().size() == 0);
    CHECK(disabled.world().compute_hash() == control.world().compute_hash());
    CHECK(disabled.command_log().size() == 0);
}
