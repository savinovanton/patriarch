#include "pat/core/rng.hpp"
#include "pat/sim/date.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/religion/council.hpp"
#include "pat/sim/religion/systems.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <utility>
#include <variant>

#include "world_fixture.hpp"

using namespace pat::sim;
namespace rel = pat::sim::religion;

namespace {

constexpr auto kStart = Date::from_ymd(1703, 5, 20);
constexpr std::uint64_t kSeed = 1703;
constexpr auto kCouncilStream = "religion.council";

World council_world(const rel::ReligionRules& rules, Date today = kStart) {
    World world(today, kSeed);
    REQUIRE(world.enable_dynasty_mode());
    const auto house = world.create_dynasty(pat::core::StringId(10));
    REQUIRE(house.valid());
    CharacterInit head;
    head.dynasty = house;
    head.sex = Sex::Male;
    head.birth_date = Date::from_ymd(1670, 1, 1);
    const auto emperor = world.create_character(head);
    REQUIRE(emperor.valid());
    world.set_character_piety(emperor, pat::core::Fixed32::from_int(30));

    crisis::Realm realm;
    realm.enabled = 1;
    realm.throne_house = house;
    realm.line_house = house;
    realm.emperor = emperor;
    realm.reign_start = today - 365;
    realm.authority_x100 = 7000;
    REQUIRE(world.set_crisis_realm(realm));
    REQUIRE(world.enable_religion(rules));

    auto church = world.religion().church;
    church.authority_x100 = 6000;
    church.unity_x100 = 4500;
    church.dependence_x100 = 5500;
    church.policy_locked_until = today + 365;
    REQUIRE(world.set_church_state(church));
    return world;
}

void open_council(World& world, rel::HeadForm form, Date due) {
    auto church = world.religion().church;
    church.council_form = form;
    church.council_stage = rel::CouncilStage::Convened;
    church.council_opened = due - 90;
    church.council_due = due;
    REQUIRE(world.set_church_state(church));
}

cmd::AdvanceChurchHead pending_head_command(const Simulation& sim, std::uint8_t stage) {
    const auto pending = sim.pending_internal();
    const auto command = std::ranges::find_if(pending, [stage](const Command& candidate) {
        const auto* change = std::get_if<cmd::AdvanceChurchHead>(&candidate.payload);
        return change != nullptr && change->stage == stage;
    });
    REQUIRE(command != pending.end());
    return std::get<cmd::AdvanceChurchHead>(command->payload);
}

std::int64_t term_value(const economy::Breakdown& details, std::uint16_t code) {
    const auto term = details.find(code);
    REQUIRE(term != economy::kNoNode);
    return details.node(term).value;
}

}  // namespace

TEST_CASE("church council: pressure and imperial consent reproduce the religion model") {
    const auto rules = rel::ReligionRules::defaults();
    auto world = council_world(rules);
    auto church = world.religion().church;
    economy::Breakdown details;

    const auto pressure = rel::council_pressure(church, rules, 7000, &details);
    CHECK(pressure.form == rel::HeadForm::Patriarch);
    CHECK(pressure.pressure_x100 == 1750);
    REQUIRE(details.is_consistent());
    CHECK(details.root().code == 21500);
    CHECK(term_value(details, 21501) == 1750);
    CHECK(term_value(details, 21502) == -500);

    auto redirected = church;
    redirected.authority_x100 = 4000;
    redirected.dependence_x100 = 6300;
    redirected.council_pressure_x100 = 2000;
    const auto synodal_pressure = rel::council_pressure(redirected, rules, 7000);
    CHECK(synodal_pressure.form == rel::HeadForm::Synod);
    CHECK(synodal_pressure.pressure_x100 == 2300);

    church.authority_x100 = 4500;
    REQUIRE(world.set_church_state(church));
    CHECK(rel::emperor_church_consent_pm(world, rel::HeadForm::Patriarch, rules, &details) == 20);
    CHECK(details.root().code == 21550);
    CHECK(details.total() == 20);
    CHECK(details.is_consistent());
    CHECK(rel::emperor_church_consent_pm(world, rel::HeadForm::Synod, rules) == 900);

    church.council_support_x100 = 6000;
    REQUIRE(world.set_church_state(church));
    CHECK(rel::emperor_church_consent_pm(world, rel::HeadForm::Patriarch, rules) == 20);

    auto realm = world.crisis().realm;
    realm.authority_x100 = 4000;
    realm.phase = 2;
    realm.max_phase = 2;
    realm.phase_since = kStart;
    REQUIRE(world.set_crisis_realm(realm));
    world.set_character_piety(realm.emperor, pat::core::Fixed32::from_int(60));
    church.authority_x100 = 5000;
    church.council_support_x100 = 5000;
    REQUIRE(world.set_church_state(church));
    CHECK(rel::emperor_church_consent_pm(world, rel::HeadForm::Patriarch, rules, &details) == 680);
    CHECK(details.total() == 680);
    CHECK(details.is_consistent());
    CHECK(world.rng().size() == 0);
}

TEST_CASE("church council: monthly threshold convenes on the next command boundary without a draw") {
    auto balance = rel::ReligionRules::defaults();
    balance.council_grace_months = 0;
    const auto rules = std::make_shared<const rel::ReligionRules>(balance);
    auto world = council_world(*rules, Date::from_ymd(1703, 5, 31));
    auto church = world.religion().church;
    church.council_pressure_x100 = rules->council_threshold * 100;
    church.council_ready = world.today() + 2;  // Exactly the application boundary.
    bool can_convene = true;
    SUBCASE("threshold met and ready") {}
    SUBCASE("pressure below threshold") {
        church.council_pressure_x100 = 0;
        can_convene = false;
    }
    SUBCASE("cooldown still active") {
        church.council_ready = world.today() + 3;
        can_convene = false;
    }
    REQUIRE(world.set_church_state(church));

    Simulation sim(std::move(world));
    install_religion_systems(sim, rules);
    sim.tick();
    CHECK(sim.world().religion().church.council_stage == rel::CouncilStage::None);
    if (!can_convene) {
        sim.tick();
        CHECK(sim.world().religion().church.council_stage == rel::CouncilStage::None);
        CHECK(sim.world().religion().meta.councils == 0);
        CHECK(sim.world().rng().size() == 0);
        return;
    }
    CHECK(pending_head_command(sim, cmd::AdvanceChurchHead::kConvene).form ==
          static_cast<std::uint8_t>(rel::HeadForm::Patriarch));
    sim.tick();
    const auto& state = sim.world().religion();
    CHECK(state.church.council_stage == rel::CouncilStage::Convened);
    CHECK(state.church.council_form == rel::HeadForm::Patriarch);
    CHECK(state.church.council_opened == sim.world().today());
    CHECK(state.church.council_due == state.church.council_opened + rules->council_duration_days);
    CHECK(state.church.council_pressure_x100 == 0);
    CHECK(state.church.council_support_x100 == 0);
    CHECK(state.meta.councils == 1);
    REQUIRE_FALSE(state.log.empty());
    CHECK(state.log.back().kind == rel::LogKind::CouncilConvened);
    CHECK(sim.world().rng().size() == 0);
    pat::test::require_valid(sim.world());
}

TEST_CASE("church council: a vacant throne defers and then lets the Council lapse without a draw") {
    const auto rules = std::make_shared<const rel::ReligionRules>(rel::ReligionRules::defaults());
    auto world = council_world(*rules);
    const Date first_due = kStart + 1;
    open_council(world, rel::HeadForm::Patriarch, first_due);

    auto realm = world.crisis().realm;
    realm.emperor = {};
    realm.phase = 3;
    realm.max_phase = 3;
    realm.interregnum_since = kStart;
    realm.interregnum_until = kStart + 365;
    realm.interregnum_reason = crisis::InterregnumReason::NoHeir;
    REQUIRE(world.set_crisis_realm(realm));

    Simulation sim(std::move(world));
    install_religion_systems(sim, rules);
    sim.tick();
    CHECK(pending_head_command(sim, cmd::AdvanceChurchHead::kResolve).outcome == 0);
    sim.tick();
    CHECK(sim.world().religion().church.council_due == first_due + rules->council_vacancy_delay_days);
    CHECK(sim.world().religion().church.council_stage == rel::CouncilStage::Convened);
    CHECK(sim.world().rng().size() == 0);

    const Date lapse_due = first_due + 4 * rules->council_vacancy_delay_days;
    sim.run_days(lapse_due - sim.world().today());
    CHECK(pending_head_command(sim, cmd::AdvanceChurchHead::kResolve).outcome ==
          static_cast<std::uint8_t>(rel::CouncilOutcome::Lapsed));
    sim.tick();
    const auto& state = sim.world().religion();
    CHECK(state.church.council_stage == rel::CouncilStage::None);
    CHECK(state.church.council_due == kNoDate);
    CHECK(state.church.head_form == rel::HeadForm::Locum);
    CHECK(state.church.council_ready ==
          date_plus_months(sim.world().today(), rules->council_lapse_cooldown_months));
    CHECK(state.church.veto_heat_x100 == 0);
    CHECK(state.meta.vetoes == 0);
    REQUIRE_FALSE(state.log.empty());
    CHECK(state.log.back().kind == rel::LogKind::CouncilResolved);
    CHECK(state.log.back().a == static_cast<std::int32_t>(rel::CouncilOutcome::Lapsed));
    CHECK(sim.world().rng().size() == 0);
    pat::test::require_valid(sim.world());
}

TEST_CASE("church council: fabricated outcomes are rejected without rerolling or modifying the world") {
    const auto rules = rel::ReligionRules::defaults();
    auto world = council_world(rules);
    open_council(world, rel::HeadForm::Patriarch, world.today());
    const auto hash = world.compute_hash();
    CommandLog log;
    using Action = cmd::AdvanceChurchHead;
    const auto send = [&](Action c) {
        const Command command{{}, c};
        return process_commands(world, std::span(&command, 1), CommandSource::Internal, log).applied == 1;
    };
    CHECK_FALSE(send({Action::kResolve, 2, 1, 200, 200}));
    CHECK_FALSE(send({Action::kResolve, 2, 2, 200, 199}));
    CHECK_FALSE(send({Action::kResolve, 2, 3, 200, 199}));
    CHECK_FALSE(send({Action::kResolve, 2, 3, 200, 1000}));
    CHECK_FALSE(send({Action::kResolve, 2, 0, 0, 0}));
    CHECK_FALSE(send({Action::kSetHead, 4, 5, 0, 0}));
    CHECK(world.compute_hash() == hash);
    REQUIRE(send({Action::kSetHead, 3, 5, 0, 0}));
    CHECK(world.religion().church.council_stage == rel::CouncilStage::None);
    CHECK(world.religion().church.head_form == rel::HeadForm::Synod);
    CHECK(world.religion().church.agenda != rel::ChurchAgenda::RestorePatriarchate);
    CHECK(world.rng().size() == 0);
}

TEST_CASE("church council: imperial decision draws once and applies the saved outcome") {
    auto rules = rel::ReligionRules::defaults();
    auto form = rel::HeadForm::Patriarch;
    auto outcome = rel::CouncilOutcome::Elected;
    std::uint16_t consent = 1000;
    SUBCASE("patriarch elected") {}
    SUBCASE("synod established") {
        form = rel::HeadForm::Synod;
        outcome = rel::CouncilOutcome::SynodEstablished;
    }
    SUBCASE("imperial veto") {
        consent = 0;
        outcome = rel::CouncilOutcome::Vetoed;
    }
    for (auto& bound : rules.consent) {
        bound.min_pm = consent;
        bound.max_pm = consent;
    }
    const auto content = std::make_shared<const rel::ReligionRules>(rules);
    auto world = council_world(rules);
    open_council(world, form, kStart + 1);
    auto supported = world.religion().church;
    supported.council_support_x100 = 5000;
    REQUIRE(world.set_church_state(supported));
    Simulation sim(std::move(world));
    install_religion_systems(sim, content);

    CHECK(sim.world().rng().size() == 0);
    pat::core::RngStreams reference(kSeed);
    const auto roll = reference.stream(kCouncilStream).next_u64() % 1000;
    sim.tick();
    const auto resolve = pending_head_command(sim, cmd::AdvanceChurchHead::kResolve);
    CHECK(resolve.form == static_cast<std::uint8_t>(form));
    CHECK(resolve.outcome == static_cast<std::uint8_t>(outcome));
    CHECK(resolve.p_pm == consent);
    CHECK(resolve.roll == roll);
    CHECK(sim.world().rng().save() == reference.save());
    CHECK(sim.world().religion().church.head_form == rel::HeadForm::Locum);

    auto loaded = deserialize_save(serialize_save(sim.world(), sim.pending_internal()), &rules);
    REQUIRE(loaded.has_value());
    Simulation restored(World(kStart, kSeed));
    install_religion_systems(restored, content);
    restored.restore_state(std::move(loaded.value().world), std::move(loaded.value().pending_internal));
    sim.tick();
    restored.tick();
    CHECK(restored.world().compute_hash() == sim.world().compute_hash());
    CHECK(sim.world().rng().save() == reference.save());
    const auto& state = sim.world().religion();
    const auto& church = state.church;
    CHECK(church.council_stage == rel::CouncilStage::None);
    CHECK(church.council_due == kNoDate);
    CHECK(church.council_opened == kNoDate);
    CHECK(church.policy_locked_until == kStart + 365);
    CHECK(church.council_support_x100 == 0);

    const auto resolved = std::ranges::find(state.log, rel::LogKind::CouncilResolved, &rel::LogEntry::kind);
    REQUIRE(resolved != state.log.end());
    CHECK(resolved->a == static_cast<std::int32_t>(outcome));
    CHECK(resolved->b == static_cast<std::int32_t>(form));
    if (outcome == rel::CouncilOutcome::Vetoed) {
        CHECK(church.head_form == rel::HeadForm::Locum);
        CHECK(church.authority_x100 == 5500);
        CHECK(church.unity_x100 == 4200);
        CHECK(church.veto_heat_x100 == 2000);
        CHECK(church.council_ready == date_plus_months(sim.world().today(), rules.council_cooldown_months));
        CHECK(state.meta.vetoes == 1);
    } else {
        CHECK(church.head_form == form);
        CHECK(church.head_since == sim.world().today());
        CHECK(church.head_key != 0);
        CHECK(church.agenda != rel::ChurchAgenda::RestorePatriarchate);
        const auto changed = std::ranges::find(state.log, rel::LogKind::HeadChanged, &rel::LogEntry::kind);
        REQUIRE(changed != state.log.end());
        CHECK(changed->a == static_cast<std::int32_t>(form));
        CHECK(changed->b == static_cast<std::int32_t>(rel::HeadForm::Locum));
        CHECK(state.meta.vetoes == 0);
        if (form == rel::HeadForm::Patriarch) {
            CHECK(church.authority_x100 == 7000);
            CHECK(church.unity_x100 == 5500);
            CHECK(church.dependence_x100 == 4500);
        } else {
            CHECK(church.authority_x100 == 5500);
            CHECK(church.unity_x100 == 3500);
            CHECK(church.dependence_x100 == 7000);
        }
    }
    pat::test::require_valid(sim.world());
}
