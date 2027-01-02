#include "pat/sim/court_rules.hpp"
#include "pat/sim/religion/commands.hpp"
#include "pat/sim/religion/stance.hpp"
#include "pat/sim/religion/systems.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <variant>
#include <vector>

using namespace pat::sim;
using pat::core::Fixed32;
namespace rel = pat::sim::religion;

namespace {

constexpr Date kStart = Date::from_ymd(1703, 12, 31);
constexpr Date kJanuary = Date::from_ymd(1704, 1, 1);
constexpr Date kJuly = Date::from_ymd(1704, 7, 1);
constexpr auto kSupport = static_cast<std::uint8_t>(rel::FaithStance::Support);
constexpr auto kSchism = static_cast<std::uint8_t>(rel::FaithStance::Schism);

struct Scene {
    std::shared_ptr<rel::ReligionRules> rules =
        std::make_shared<rel::ReligionRules>(rel::ReligionRules::defaults());
    World world{kStart, 7};
    DynastyId house;
    CharacterId head;

    Scene() {
        // Isolate the transition price from monthly favour drift.
        rules->favor_inertia_pm = 0;
        rules->favor_piety_k_pm = 0;
        REQUIRE(world.enable_dynasty_mode());
        house = world.create_dynasty(pat::core::StringId(10));
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        head = world.create_character(init);
        REQUIRE(head.valid());
        REQUIRE(world.set_dynasty_head(house, head));
        init.birth_date = Date::from_ymd(1680, 1, 1);
        REQUIRE(world.create_character(init).valid());
        world.add_honor(house, 120);
        world.set_dynasty_unity(house, Fixed32::from_int(60));
    }

    void enable_religion() {
        REQUIRE(world.enable_religion(*rules));
        auto row = world.dynasty_faith(house);
        row.favor_x100 = 6000;
        REQUIRE(world.set_dynasty_faith(row));
    }

    Command set(std::uint8_t target) const { return {house, cmd::SetFaithStance{house, target}}; }
    Command apply(std::uint8_t target, std::uint8_t faith, std::uint8_t source) const {
        return {{}, cmd::ApplyFaithStance{house, target, faith, source}};
    }
    CommandContent content() const { return {.religion = rules.get()}; }

    Simulation simulation(bool court_enabled) const {
        Simulation result(world);
        if (court_enabled)
            result.set_court_content(std::make_shared<CourtRules>(CourtRules::defaults()));
        install_religion_systems(result, rules);
        return result;
    }
};

std::int64_t term_value(const economy::Breakdown& details, std::uint16_t code) {
    const auto term = details.find(code);
    REQUIRE(term != economy::kNoNode);
    return details.node(term).value;
}

void check_denial(const World& world,
                  const Command& command,
                  const CommandContent& content,
                  rel::Denial code,
                  Date retry_on = kNoDate) {
    auto source = CommandSource::External;
    if (std::holds_alternative<cmd::ApplyFaithStance>(command.payload)) {
        // An external apply must never bypass the source gate. The event or
        // scheduled transition itself still needs its own specific rejection.
        const auto external = validate(world, command, content, source);
        REQUIRE_FALSE(external);
        CHECK(external.error().reason == Rejection::NotAuthorized);
        CHECK(external.error().code == static_cast<std::uint16_t>(rel::Denial::InternalOnly));
        source = CommandSource::Internal;
    }
    const auto verdict = validate(world, command, content, source);
    REQUIRE_FALSE(verdict);
    CHECK(verdict.error().code == static_cast<std::uint16_t>(code));
    CHECK(verdict.error().retry_on == retry_on);
}

std::vector<CommandType> accepted_stance_effects(const CommandLog& log, Date on) {
    std::vector<CommandType> result;
    for (const auto& entry : log.entries()) {
        const auto type = type_of(entry.command);
        if (entry.date == on && entry.accepted() &&
            (type == CommandType::ApplyFaithStance || type == CommandType::AdjustFavor ||
             type == CommandType::AdjustHonorWithReason || type == CommandType::AdjustUnity))
            result.push_back(type);
    }
    return result;
}

}  // namespace

TEST_CASE("religion stance: REL-A2 completes both directions and applies each price once") {
    Scene scene;
    *scene.rules = rel::ReligionRules::defaults();
    scene.enable_religion();
    Date preview_cooldown;
    const auto preview = rel::faith_stance_preview(
        scene.world, scene.house, rel::FaithStance::Schism, *scene.rules, true, &preview_cooldown);
    REQUIRE(preview.is_consistent());
    CHECK(preview.root().code == 21800);
    CHECK(term_value(preview, 21801) == -6000);
    CHECK(term_value(preview, 21802) == -2500);
    CHECK(term_value(preview, 21803) == -4000);
    CHECK(term_value(preview, 21804) == -1000);
    CHECK(term_value(preview, 21805) == 0);
    CHECK(preview.total() == -13500);
    CHECK(preview_cooldown == Date::from_ymd(1709, 7, 1));

    auto sim = scene.simulation(true);
    REQUIRE(sim.submit(scene.set(kSchism)));
    sim.tick();
    auto row = sim.world().dynasty_faith(scene.house);
    CHECK(row.stance == rel::FaithStance::Support);
    CHECK(row.pending_target == kSchism);
    CHECK(row.pending_since == kJanuary);
    CHECK(row.pending_due == kJuly);
    CHECK(row.favor_x100 == 4000);
    CHECK(sim.world().court_favor_x100(scene.house) == 5000);

    sim.run_days((kJuly - 1) - sim.world().today());
    REQUIRE(std::ranges::any_of(sim.pending_internal(), [](const Command& command) {
        return type_of(command) == CommandType::ApplyFaithStance;
    }));
    CHECK(sim.world().dynasty_faith(scene.house).stance == rel::FaithStance::Support);
    sim.tick();
    row = sim.world().dynasty_faith(scene.house);
    const Date ready = Date::from_ymd(1709, 7, 1);
    CHECK(row.stance == rel::FaithStance::Schism);
    CHECK(row.faith == 2);
    CHECK(row.pending_target == 0);
    CHECK(row.pending_since == kNoDate);
    CHECK(row.pending_due == kNoDate);
    CHECK(row.since == kJuly);
    CHECK(row.cooldown_until == ready);
    CHECK(row.cooldown_until == preview_cooldown);
    CHECK(row.favor_x100 == 0);
    CHECK(sim.world().court_favor_x100(scene.house) == 2500);
    CHECK(sim.world().dynasties().honor[scene.house.index()] == 80);
    CHECK(sim.world().dynasties().unity[scene.house.index()] == Fixed32::from_int(50));
    CHECK(sim.world().religion().meta.stance_changes == 1);
    CHECK(sim.world().religion_transitions().empty());
    const std::vector effects{CommandType::ApplyFaithStance,
                              CommandType::AdjustFavor,
                              CommandType::AdjustHonorWithReason,
                              CommandType::AdjustUnity};
    CHECK(accepted_stance_effects(sim.command_log(), kJuly) == effects);

    sim.run_days(Date::from_ymd(1708, 1, 1) - sim.world().today());
    check_denial(sim.world(), scene.set(kSupport), scene.content(), rel::Denial::Cooldown, ready);
    sim.run_days((ready - 1) - sim.world().today());
    REQUIRE(sim.submit(scene.set(kSupport)));
    sim.tick();
    const Date return_due = Date::from_ymd(1710, 1, 1);
    CHECK(sim.world().dynasty_faith(scene.house).pending_due == return_due);
    sim.run_days(return_due - sim.world().today());
    row = sim.world().dynasty_faith(scene.house);
    CHECK(row.stance == rel::FaithStance::Support);
    CHECK(row.faith == 1);
    CHECK(row.favor_x100 == 2000);
    CHECK(row.since == return_due);
    CHECK(row.cooldown_until == Date::from_ymd(1715, 1, 1));
    CHECK(sim.world().court_favor_x100(scene.house) == 1300);
    CHECK(sim.world().dynasties().honor[scene.house.index()] == 60);
    CHECK(sim.world().dynasties().unity[scene.house.index()] == Fixed32::from_int(45));
    CHECK(sim.world().religion().meta.stance_changes == 2);
    CHECK(accepted_stance_effects(sim.command_log(), return_due) == effects);

    sim.tick();
    CHECK(accepted_stance_effects(sim.command_log(), return_due + 1).empty());
    CHECK(sim.world().religion().meta.stance_changes == 2);
}

TEST_CASE("religion stance: player cancellation retains the fee and discards a stale completion") {
    Scene scene;
    scene.enable_religion();
    auto sim = scene.simulation(true);
    REQUIRE(sim.submit(scene.set(kSchism)));
    sim.tick();
    check_denial(sim.world(), scene.set(kSchism), scene.content(), rel::Denial::TransitionPending);
    REQUIRE(sim.submit(scene.set(kSupport)));
    sim.tick();
    const auto row = sim.world().dynasty_faith(scene.house);
    CHECK(row.stance == rel::FaithStance::Support);
    CHECK(row.pending_target == 0);
    CHECK(row.favor_x100 == 4000);
    CHECK(row.cooldown_until == Date::from_ymd(1705, 1, 2));
    CHECK(sim.world().religion_transitions().empty());
    const auto& entry = sim.world().religion().log.back();
    CHECK(entry.kind == rel::LogKind::StanceCancelled);
    CHECK(entry.a == kSchism);
    CHECK(entry.b == kSupport);

    sim.run_days((kJuly - 1) - sim.world().today());
    auto world = *sim.snapshot();
    sim.restore_state(std::move(world), {scene.apply(kSchism, 2, cmd::ApplyFaithStance::kTransition)});
    sim.tick();
    CHECK(accepted_stance_effects(sim.command_log(), kJuly).empty());
    CHECK(sim.world().dynasty_faith(scene.house).favor_x100 == 4000);
    CHECK(sim.world().dynasties().honor[scene.house.index()] == 120);
    CHECK(sim.world().religion().meta.stance_changes == 0);
}

TEST_CASE("religion stance: head death on the completion boundary cancels queued costs") {
    Scene scene;
    scene.enable_religion();
    auto sim = scene.simulation(true);
    REQUIRE(sim.submit(scene.set(kSchism)));
    sim.tick();
    sim.run_days((kJuly - 1) - sim.world().today());
    std::vector<Command> pending{{{}, cmd::Die{scene.head, CauseOfDeath::OldAge}}};
    pending.insert(pending.end(), sim.pending_internal().begin(), sim.pending_internal().end());
    REQUIRE(pending.size() > 1);
    auto world = *sim.snapshot();
    sim.restore_state(std::move(world), std::move(pending));
    sim.tick();

    CHECK_FALSE(sim.world().is_alive(scene.head));
    CHECK_FALSE(sim.world().dynasty_extinct(scene.house));
    const auto row = sim.world().dynasty_faith(scene.house);
    CHECK(row.stance == rel::FaithStance::Support);
    CHECK(row.favor_x100 == 4000);
    CHECK(row.pending_target == 0);
    CHECK(sim.world().religion_transitions().empty());
    CHECK(accepted_stance_effects(sim.command_log(), kJuly).empty());
    CHECK(sim.world().court_favor_x100(scene.house) == 5000);
    CHECK(sim.world().dynasties().honor[scene.house.index()] == 120);
    CHECK(sim.world().dynasties().unity[scene.house.index()] == Fixed32::from_int(60));
}

TEST_CASE("religion stance: validates source, authority, reserved targets and configured prices") {
    Scene scene;
    check_denial(scene.world, scene.set(kSchism), scene.content(), rel::Denial::Disabled);
    scene.rules->stance_transition_months = 1;
    scene.rules->stance_cooldown_years = 2;
    scene.rules->stance_schism_start_favor = -15;
    scene.rules->stance_costs[0] = {5, -17, -33, -8, 2};
    scene.enable_religion();
    const auto outsider = scene.world.create_dynasty(pat::core::StringId(11));
    check_denial(scene.world,
                 {outsider, cmd::SetFaithStance{scene.house, kSchism}},
                 scene.content(),
                 rel::Denial::NotAuthorized);
    check_denial(scene.world,
                 {scene.house, cmd::SetFaithStance{DynastyId(99), kSchism}},
                 scene.content(),
                 rel::Denial::NoHouse);
    REQUIRE(scene.world.set_dynasty_head(scene.house, {}));
    check_denial(scene.world, scene.set(kSchism), scene.content(), rel::Denial::NotAuthorized);
    REQUIRE(scene.world.set_dynasty_head(scene.house, scene.head));
    check_denial(scene.world, scene.set(kSupport), scene.content(), rel::Denial::SameStance);
    check_denial(scene.world, scene.set(0), scene.content(), rel::Denial::BadValue);
    for (const auto target : {rel::FaithStance::Convert, rel::FaithStance::Found})
        check_denial(scene.world,
                     scene.set(static_cast<std::uint8_t>(target)),
                     scene.content(),
                     rel::Denial::StanceReserved);
    check_denial(scene.world, scene.apply(kSchism, 2, 0), scene.content(), rel::Denial::BadValue);
    check_denial(scene.world,
                 scene.apply(kSchism, 99, cmd::ApplyFaithStance::kEvent),
                 scene.content(),
                 rel::Denial::UnknownFaith);
    check_denial(scene.world,
                 scene.apply(kSchism, 1, cmd::ApplyFaithStance::kEvent),
                 scene.content(),
                 rel::Denial::BadValue);
    check_denial(scene.world,
                 {scene.house, cmd::ApplyFaithStance{scene.house, kSchism, 2, cmd::ApplyFaithStance::kEvent}},
                 scene.content(),
                 rel::Denial::NotAuthorized);
    check_denial(scene.world,
                 {{}, cmd::ApplyFaithStance{DynastyId(99), kSchism, 2, cmd::ApplyFaithStance::kEvent}},
                 scene.content(),
                 rel::Denial::NoHouse);

    const auto event = scene.apply(kSchism, 2, cmd::ApplyFaithStance::kEvent);
    CommandLog log;
    CHECK(
        process_commands(scene.world, {&event, 1}, CommandSource::External, log, scene.content()).rejected ==
        1);
    CHECK(log.entries().back().outcome == Rejection::NotAuthorized);

    auto sim = scene.simulation(false);
    REQUIRE(sim.submit(scene.set(kSchism)));
    sim.tick();
    CHECK(sim.world().dynasty_faith(scene.house).favor_x100 == 4500);
    check_denial(sim.world(),
                 scene.apply(kSchism, 2, cmd::ApplyFaithStance::kTransition),
                 scene.content(),
                 rel::Denial::TransitionPending);
    const Date due = Date::from_ymd(1704, 2, 1);
    sim.run_days(due - sim.world().today());
    const auto row = sim.world().dynasty_faith(scene.house);
    CHECK(row.since == due);
    CHECK(row.favor_x100 == 500);
    CHECK(row.cooldown_until == Date::from_ymd(1706, 2, 1));
    CHECK(sim.world().court_favor_x100(scene.house) == 5000);
    CHECK(sim.world().dynasties().honor[scene.house.index()] == 87);
    CHECK(sim.world().dynasties().unity[scene.house.index()] == Fixed32::from_int(52));

    REQUIRE(
        process_commands(scene.world, {&event, 1}, CommandSource::Internal, log, scene.content()).applied ==
        1);
    const auto event_row = scene.world.dynasty_faith(scene.house);
    CHECK(event_row.stance == rel::FaithStance::Schism);
    CHECK(event_row.favor_x100 == 3000);
    CHECK(event_row.pending_target == 0);
    CHECK(scene.world.dynasties().honor[scene.house.index()] == 120);
    CHECK(scene.world.dynasties().unity[scene.house.index()] == Fixed32::from_int(60));
    CHECK(scene.world.religion().log.back().kind == rel::LogKind::StanceApplied);
    CHECK(scene.world.religion().log.back().a == kSchism);
    CHECK(scene.world.religion().log.back().b == kSupport);
}
