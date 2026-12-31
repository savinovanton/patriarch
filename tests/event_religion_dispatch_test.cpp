#include "pat/sim/command_changes.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/religion/commands.hpp"
#include "pat/sim/religion/systems.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "religion_ai_fixture.hpp"
#include "state_sections_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::events;
namespace rel = pat::sim::religion;
using pat::test::religion_ai::Scene;
constexpr auto kScenario = static_cast<std::uint16_t>(rel::ReligionReason::Scenario);

Scope dynasty(DynastyId id) {
    return Scope::make(ScopeKind::Dynasty, id.value());
}
Scope character(CharacterId id) {
    return Scope::make(ScopeKind::Character, id.value());
}
Scope province(ProvinceId id) {
    return Scope::make(ScopeKind::Province, id.value());
}
Scope realm() {
    return Scope::make(ScopeKind::Realm, 0);
}

std::vector<Occurrence> religion_occurrences(std::span<const Occurrence> all) {
    std::vector<Occurrence> result;
    for (const auto& occurrence : all)
        if (occurrence.action >= action::kFaithChanged && occurrence.action <= action::kChurchCouncil)
            result.push_back(occurrence);
    return result;
}

std::vector<Occurrence>
collect(World& world, const CommandLog& log, std::span<const rel::LogEntry> changes = {}) {
    Dispatcher dispatcher(std::make_shared<EventSet>(), Catalog::engine());
    dispatcher.begin(world);
    dispatcher.collect_occurrences(world, log.entries(), {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, changes);
    return religion_occurrences(dispatcher.occurrences());
}

std::vector<Occurrence> with_action(const std::vector<Occurrence>& all, std::uint16_t action_code) {
    std::vector<Occurrence> result;
    for (const auto& occurrence : all)
        if (occurrence.action == action_code)
            result.push_back(occurrence);
    return result;
}

void root_is(const Occurrence& occurrence, Scope scope) {
    CHECK(occurrence.root_count == 1);
    CHECK(occurrence.roots[0] == scope);
    for (std::size_t i = 1; i < occurrence.roots.size(); ++i)
        CHECK(occurrence.roots[i] == Scope{});
    CHECK(occurrence.param2 == 0);
}

void execute(Scene& scene, const std::vector<Command>& commands, CommandLog& log, CommandChanges& changes) {
    const auto stats = process_commands(
        scene.world, commands, CommandSource::Internal, log, scene.content(), nullptr, nullptr, &changes);
    REQUIRE(stats.applied == commands.size());
    CHECK(stats.rejected == 0);
}

Command policy(const Scene& scene, std::uint8_t level) {
    return {
        {},
        cmd::SetChurchPolicy{level, static_cast<std::uint8_t>(scene.religion.policy_lock_months), kScenario}};
}
}  // namespace

TEST_CASE("event religion dispatch: action metadata fixes 150 through 155 roles and provided links") {
    const auto catalog = Catalog::engine();
    constexpr std::array names{"on_faith_changed",
                               "on_faith_share_threshold",
                               "on_church_state_changed",
                               "on_church_favor_threshold",
                               "on_church_agenda_changed",
                               "on_church_council"};
    constexpr std::array codes{action::kFaithChanged,
                               action::kFaithShareThreshold,
                               action::kChurchStateChanged,
                               action::kChurchFavorThreshold,
                               action::kChurchAgendaChanged,
                               action::kChurchCouncil};
    for (std::size_t i = 0; i < codes.size(); ++i) {
        CHECK(codes[i] == static_cast<std::uint16_t>(150 + i));
        const auto* entry = catalog.find_on_action(names[i]);
        REQUIRE(entry);
        CHECK(entry->code == codes[i]);
        CHECK(catalog.find_on_action_code(codes[i]) == entry);
        REQUIRE(entry->roles.size() == 1);
        const auto kind = i == 0 || i == 3 ? ScopeKind::Dynasty
                          : i == 1         ? ScopeKind::Province
                                           : ScopeKind::Realm;
        CHECK(entry->roles[0].kind == kind);
        CHECK(entry->roles[0].name == scope_kind_name(kind));
        if (i < 2) {
            REQUIRE(entry->provides.size() == 1);
            CHECK(entry->provides[0].name == (i == 0 ? "head" : "owner"));
            CHECK(entry->provides[0].kind == (i == 0 ? ScopeKind::Character : ScopeKind::Dynasty));
        } else {
            CHECK(entry->provides.empty());
        }
        CHECK(entry->pulse == PulseKind::None);
        CHECK_FALSE(entry->reserved);
        CHECK_FALSE(entry->dormant);
    }
}

TEST_CASE("event religion dispatch: accepted commands deliver all six actions once with stable parameters") {
    Scene scene;
    auto church = scene.world.religion().church;
    church.council_ready = scene.world.today();
    church.agenda_since = date_plus_months(scene.world.today(), -13);
    REQUIRE(scene.world.set_church_state(church));
    cmd::AdjustChurchState monthly;
    monthly.authority_x100 = church.authority_x100;
    monthly.unity_x100 = church.unity_x100;
    monthly.dependence_x100 = church.dependence_x100;
    monthly.veto_heat_x100 = church.veto_heat_x100;
    monthly.agenda = static_cast<std::uint8_t>(rel::ChurchAgenda::ResistControl);
    monthly.council_pressure_x100 = scene.religion.council_threshold * 100;
    const std::vector<Command> commands{
        {{}, cmd::ApplyFaithStance{scene.houses[1], 2, 2, cmd::ApplyFaithStance::kEvent}},
        {{}, cmd::AdjustChurchFavor{scene.houses[0], 2500, kScenario}},
        {{}, cmd::AdjustFaithShare{scene.provinces[0], 2, 200}},
        policy(scene, 2),
        {{}, monthly},
        {{}, cmd::AdvanceChurchHead{cmd::AdvanceChurchHead::kConvene, 2}},
        {{},
         cmd::AdvanceChurchHead{
             cmd::AdvanceChurchHead::kSetHead, 3, static_cast<std::uint8_t>(rel::CouncilOutcome::EventSet)}}};
    CommandLog log;
    CommandChanges changes;
    execute(scene, commands, log, changes);
    const auto occurrences = collect(scene.world, log, changes.religion_changes);
    REQUIRE(occurrences.size() == 9);
    const auto faith = with_action(occurrences, action::kFaithChanged);
    REQUIRE(faith.size() == 1);
    root_is(faith[0], dynasty(scene.houses[1]));
    CHECK(faith[0].provided[0] == character(scene.heads[1]));
    CHECK(faith[0].param == 2 + 256);
    const auto shares = with_action(occurrences, action::kFaithShareThreshold);
    REQUIRE(shares.size() == 2);
    CHECK(shares[0].param == 1 + 256);
    CHECK(shares[1].param == 2 + 256 * 2);
    for (const auto& share : shares) {
        root_is(share, province(scene.provinces[0]));
        CHECK(share.provided[0] == dynasty(scene.houses[0]));
    }
    const auto favor = with_action(occurrences, action::kChurchFavorThreshold);
    REQUIRE(favor.size() == 1);
    root_is(favor[0], dynasty(scene.houses[0]));
    CHECK(favor[0].param == 1);
    const auto state = with_action(occurrences, action::kChurchStateChanged);
    REQUIRE(state.size() == 2);
    CHECK(state[0].param == 1 + 256 * 2);
    CHECK(state[1].param == 2 + 256 * 3);
    const auto agenda = with_action(occurrences, action::kChurchAgendaChanged);
    REQUIRE(agenda.size() == 1);
    CHECK(agenda[0].param == 2 + 256);
    const auto council = with_action(occurrences, action::kChurchCouncil);
    REQUIRE(council.size() == 2);
    CHECK(council[0].param == 1 + 16 * 2);
    CHECK(council[1].param == 16 * 2 + 256 * 5);
    for (const auto& occurrence : occurrences)
        if (occurrence.action == action::kChurchStateChanged ||
            occurrence.action == action::kChurchAgendaChanged || occurrence.action == action::kChurchCouncil)
            root_is(occurrence, realm());
    // The persistent journal and accepted command payloads cannot replay last tick's occurrences.
    CHECK(collect(scene.world, log).empty());
}

TEST_CASE("event religion dispatch: metric bands include exact 30 and 70 in the middle") {
    Scene scene;
    auto church = scene.world.religion().church;
    church.authority_x100 = 0;
    REQUIRE(scene.world.set_church_state(church));
    std::vector<Command> commands;
    for (const auto delta : {3000, 4000, 1, -1, -4000, -1, 0}) {
        cmd::AdjustChurchState change;
        change.kind = cmd::AdjustChurchState::kDelta;
        change.field = cmd::AdjustChurchState::kAuthority;
        change.delta_x100 = delta;
        commands.push_back({{}, change});
    }
    CommandLog log;
    CommandChanges changes;
    execute(scene, commands, log, changes);
    REQUIRE(changes.religion_changes.size() == 6);
    const auto occurrences = collect(scene.world, log, changes.religion_changes);
    REQUIRE(occurrences.size() == 4);
    const std::array expected{3 + 256, 3 + 256 * 2, 3 + 256, 3};
    for (std::size_t i = 0; i < occurrences.size(); ++i) {
        CHECK(occurrences[i].action == action::kChurchStateChanged);
        CHECK(occurrences[i].param == expected[i]);
        root_is(occurrences[i], realm());
    }
}

TEST_CASE("event religion dispatch: rejected and disabled commands emit nothing and AI explanation kind 13 "
          "is excluded") {
    Scene scene;
    CommandLog log;
    CommandChanges changes;
    const std::array invalid{
        Command{{}, cmd::AdjustFaithShare{scene.provinces[0], 99, 200}},
        Command{scene.houses[0], cmd::AdjustChurchFavor{scene.houses[1], 5000, kScenario}}};
    CHECK(process_commands(
              scene.world, invalid, CommandSource::Internal, log, scene.content(), nullptr, nullptr, &changes)
              .rejected == invalid.size());
    CHECK(changes.religion_changes.empty());
    CHECK(collect(scene.world, log, changes.religion_changes).empty());
    const std::array start{Command{scene.houses[0], cmd::SetFaithStance{scene.houses[0], 2}}};
    REQUIRE(process_commands(
                scene.world, start, CommandSource::External, log, scene.content(), nullptr, nullptr, &changes)
                .applied == 1);
    const auto& religion_log = scene.world.religion().log;
    const auto explanation = std::ranges::find(religion_log, rel::LogKind::AiStance, &rel::LogEntry::kind);
    REQUIRE(explanation != religion_log.end());
    CHECK(std::ranges::none_of(changes.religion_changes,
                               [](const auto& row) { return row.kind == rel::LogKind::AiStance; }));
    CHECK(collect(scene.world, log, changes.religion_changes).empty());
    // The transient producer omits AI explanations, and the dispatcher also ignores
    // an authentic kind-13 row if a caller supplies it explicitly.
    auto supplied_changes = changes.religion_changes;
    supplied_changes.push_back(*explanation);
    CHECK(collect(scene.world, log, supplied_changes).empty());
    World disabled(scene.world.today(), 7);
    CommandLog disabled_log;
    CommandChanges disabled_changes;
    const std::array disabled_command{policy(scene, 2)};
    CHECK(process_commands(disabled,
                           disabled_command,
                           CommandSource::Internal,
                           disabled_log,
                           scene.content(),
                           nullptr,
                           nullptr,
                           &disabled_changes)
              .rejected == 1);
    CHECK(disabled_changes.religion_changes.empty());
    CHECK(collect(disabled, disabled_log).empty());
    Simulation simulation(std::move(disabled));
    install_religion_systems(simulation, std::make_shared<rel::ReligionRules>(scene.religion));
    const auto dispatcher =
        install_event_systems(simulation, std::make_shared<EventSet>(), Catalog::engine());
    (void)simulation.tick();
    CHECK(religion_occurrences(dispatcher->occurrences()).empty());
    CHECK(simulation.world().religion().log.empty());
}

TEST_CASE("event religion dispatch: absent optional head and owner links remain empty") {
    Scene scene;
    REQUIRE(scene.world.set_dynasty_head(scene.houses[1], {}));
    scene.world.set_province_owner(scene.provinces[0], {});
    CommandLog log;
    CommandChanges changes;
    execute(scene,
            {{{}, cmd::ApplyFaithStance{scene.houses[1], 2, 2, cmd::ApplyFaithStance::kEvent}},
             {{}, cmd::AdjustFaithShare{scene.provinces[0], 2, 200}}},
            log,
            changes);
    const auto occurrences = collect(scene.world, log, changes.religion_changes);
    REQUIRE(occurrences.size() == 3);
    for (const auto& occurrence : occurrences) {
        CHECK((occurrence.action == action::kFaithChanged ||
               occurrence.action == action::kFaithShareThreshold));
        for (const auto provided : occurrence.provided)
            CHECK(provided == Scope{});
    }
}

TEST_CASE("event religion dispatch: transient changes retain all 70 same-tick transitions beyond journal "
          "capacity") {
    Scene scene;
    std::vector<Command> commands;
    for (std::uint8_t i = 0; i < 70; ++i)
        commands.push_back(policy(scene, static_cast<std::uint8_t>(i % 2)));
    CommandLog log;
    CommandChanges changes;
    execute(scene, commands, log, changes);
    CHECK(scene.world.religion().log.size() == 64);
    REQUIRE(changes.religion_changes.size() == commands.size());
    const auto occurrences = collect(scene.world, log, changes.religion_changes);
    REQUIRE(occurrences.size() == commands.size());
    for (std::size_t i = 0; i < occurrences.size(); ++i) {
        CHECK(occurrences[i].action == action::kChurchStateChanged);
        CHECK(occurrences[i].param == 1 + 256 * static_cast<std::int32_t>(i % 2));
        root_is(occurrences[i], realm());
    }
}

TEST_CASE(
    "event religion dispatch: installed systems forward direct favor and share drift only on its tick") {
    Scene scene;
    auto faith = scene.world.dynasty_faith(scene.houses[1]);
    faith.faith = 2;
    faith.stance = rel::FaithStance::Schism;
    faith.favor_x100 = 3000;
    REQUIRE(scene.world.set_dynasty_faith(faith));
    auto shares = scene.world.province_faith(scene.provinces[1]);
    shares.share_pm = {901, 99, 0, 0};
    REQUIRE(scene.world.set_province_faith(shares));
    Simulation simulation(std::move(scene.world));
    const auto rules = std::make_shared<rel::ReligionRules>(scene.religion);
    install_religion_systems(simulation, rules);
    const auto dispatcher =
        install_event_systems(simulation, std::make_shared<EventSet>(), Catalog::engine());
    (void)simulation.tick();
    REQUIRE(simulation.world().today() == Date::from_ymd(1704, 1, 2));
    const auto occurrences = religion_occurrences(dispatcher->occurrences());
    REQUIRE(occurrences.size() == 2);
    const auto favor = with_action(occurrences, action::kChurchFavorThreshold);
    REQUIRE(favor.size() == 1);
    root_is(favor[0], dynasty(scene.houses[1]));
    CHECK(favor[0].param == -1);
    const auto minority = with_action(occurrences, action::kFaithShareThreshold);
    REQUIRE(minority.size() == 1);
    root_is(minority[0], province(scene.provinces[1]));
    CHECK(minority[0].provided[0] == dynasty(scene.houses[1]));
    CHECK(minority[0].param == 2 + 256);
    (void)simulation.tick();
    CHECK(religion_occurrences(dispatcher->occurrences()).empty());
    const auto bytes = pat::test::state_bytes(simulation.world());
    pat::core::ByteReader reader(bytes);
    auto loaded = World::load_state(reader, {}, rules.get());
    REQUIRE(loaded);
    REQUIRE(reader.at_end());
    Simulation restored(World(Date{}, 0));
    install_religion_systems(restored, rules);
    const auto again = install_event_systems(restored, std::make_shared<EventSet>(), Catalog::engine());
    restored.restore_state(std::move(loaded).value(), {});
    (void)restored.tick();
    CHECK(religion_occurrences(again->occurrences()).empty());
}
