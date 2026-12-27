#include "pat/core/string_interner.hpp"
#include "pat/sim/court/party_weight.hpp"
#include "pat/sim/crisis/agenda.hpp"
#include "pat/sim/crisis/agenda_economy.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/economy/modifiers.hpp"
#include "pat/sim/economy/policy.hpp"
#include "pat/sim/economy/settlement.hpp"
#include "pat/sim/economy/taxes.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/succession_rules.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>

#include "economy_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::crisis;
using namespace pat::sim::economy;

namespace {

constexpr DynastyId kCrown(0);
constexpr DynastyId kHouse(1);

World make_world(Date today, DynastyId shared_treasury = {}) {
    World world(today, 1703);
    REQUIRE(world.enable_dynasty_mode());
    CharacterId emperor;
    for (std::uint32_t i = 0; i < 3; ++i) {
        const auto house = world.create_dynasty(pat::core::StringId(i + 100));
        REQUIRE(house == DynastyId(i));
        if (i < 2) {
            CharacterInit person;
            person.dynasty = house;
            person.birth_date = Date::from_ymd(1670, 1, 1);
            const auto head = world.create_character(person);
            REQUIRE(head.valid());
            REQUIRE(world.set_dynasty_head(house, head));
            if (house == kCrown) {
                emperor = head;
            }
        }
    }
    REQUIRE(world.enable_economy(shared_treasury));

    Realm realm;
    realm.enabled = 1;
    realm.throne_house = realm.line_house = kCrown;
    realm.emperor = emperor;
    realm.reign_start = today;
    REQUIRE(world.set_crisis_realm(realm));
    return world;
}

void set_agenda(World& world, std::int8_t war, std::int8_t taxes, std::int8_t purges) {
    auto realm = world.crisis().realm;
    const auto date = world.today();
    realm.agenda = {{{static_cast<std::uint8_t>(ProjectKind::War), war, date, 0},
                     {static_cast<std::uint8_t>(ProjectKind::Taxes), taxes, date, 0},
                     {static_cast<std::uint8_t>(ProjectKind::Purges), purges, date, 0}}};
    realm.agenda_date = date;
    REQUIRE(world.set_crisis_realm(realm));
}

Kopecks closed_line(const World& world, AccountRef account, LedgerCode code) {
    const auto row = world.resolve_account(account);
    const auto line = ledger_index(code);
    REQUIRE(row.has_value());
    REQUIRE(line.has_value());
    return world.economy().accounts.ring_lines(*row, 0)[*line];
}

Simulation agenda_simulation(World world) {
    Simulation sim(std::move(world));
    auto rules = std::make_shared<const CrisisRules>(CrisisRules::defaults());
    sim.set_court_content(std::make_shared<const CourtRules>(CourtRules::defaults()));
    sim.set_crisis_content(rules);
    sim.add_system(make_agenda_system(std::move(rules)));
    return sim;
}

}  // namespace

TEST_CASE("Emperor project upkeep is posted once and only against the crown") {
    const auto before = Date::from_ymd(1703, 1, 1);
    const auto next = Date::from_ymd(1703, 2, 1);
    const auto crisis = std::make_shared<const CrisisRules>(CrisisRules::defaults());
    const ExpenseSources sources{make_agenda_expense_source(crisis)};

    for (const auto holder : {DynastyId{}, kCrown}) {
        auto world = make_world(before, holder);
        REQUIRE(world.set_initial_treasury(AccountRef::crown(), 100000));
        REQUIRE(world.set_initial_treasury(AccountRef::of(kHouse), 10000));
        set_agenda(world, 2, 0, 1);
        const auto report = settle_month(world, pat::test::default_rules(), sources, next);
        REQUIRE(report.closed);
        CHECK(report.other_expenses == 43000);
        CHECK(closed_line(world, AccountRef::crown(), LedgerCode::ArmyUpkeep) == -35000);
        CHECK(closed_line(world, AccountRef::crown(), LedgerCode::CourtUpkeep) == -8000);
        CHECK(world.treasury(AccountRef::crown()) == 57000);
        CHECK(world.treasury(AccountRef::of(kHouse)) == 10000);
        CHECK(closed_line(world, AccountRef::of(kHouse), LedgerCode::ArmyUpkeep) == 0);
        CHECK(closed_line(world, AccountRef::of(kHouse), LedgerCode::CourtUpkeep) == 0);
        if (!holder.valid()) {
            CHECK(world.treasury(AccountRef::of(kCrown)) == 0);
        }
    }
}

TEST_CASE("Emperor taxes change crown income and fiscal pressure without changing the house rate") {
    auto world = make_world(Date::from_ymd(1703, 1, 1));
    const auto& economy = pat::test::default_rules();
    const auto rules = CrisisRules::defaults();
    const auto succession = SuccessionRules::defaults();
    const auto crown =
        world.create_province(pat::core::StringId(10), kCrown, pat::core::Fixed32::from_int(1));
    const auto other =
        world.create_province(pat::core::StringId(11), kHouse, pat::core::Fixed32::from_int(1));
    REQUIRE(world.set_province_owner_kind(crown, OwnerKind::Crown));
    for (const auto province : {crown, other}) {
        (void)world.set_group_size(province, Group::Peasants, 12000);
        world.economy_columns_mut().tax_policy[province.index()] = kPolicyDefault;
    }
    const auto fiscal = [&]() {
        const auto aggregates = collect_realm_aggregates(world, rules, economy, succession);
        return calculate_stability(world.crisis().realm, rules, aggregates)
            .input_x100[static_cast<std::size_t>(Component::Fiscal)];
    };
    const auto initial = fiscal();
    CHECK(agenda_crown_tax_shift(world) == 0);
    const auto normal = step_province_taxes(world, economy, crown, 0).gross_total();
    REQUIRE(normal > 0);
    const auto before = world.treasury(AccountRef::crown());
    REQUIRE(rebuild_modifier_cache(world, economy, nullptr) == 2);
    set_agenda(world, 0, 3, 0);
    CHECK_FALSE(world.modifier_cache().clean(crown.index()));
    CHECK(world.modifier_cache().clean(other.index()));
    REQUIRE(refresh_modifier_cache(world, economy, nullptr) == 1);
    set_agenda(world, 1, 3, 0);
    CHECK(world.modifier_cache().clean(crown.index()));
    CHECK(agenda_crown_tax_shift(world) == 3);
    CHECK(effective_tax_level(world, economy, crown) == economy.tax.level_count - 1);
    CHECK(effective_tax_level(world, economy, other) == economy.tax.default_level);
    CHECK(fiscal() < initial);
    CHECK(step_province_taxes(world, economy, crown, 0).gross_total() > normal);
    CHECK(world.treasury(AccountRef::crown()) > before + normal);
    set_agenda(world, 0, -2, 0);
    CHECK(agenda_crown_tax_shift(world) == -2);
    CHECK(effective_tax_level(world, economy, crown) == 0);
    CHECK(effective_tax_level(world, economy, other) == economy.tax.default_level);
    REQUIRE(refresh_modifier_cache(world, economy, nullptr) == 1);
    REQUIRE(world.set_crisis_realm(Realm{}));
    CHECK_FALSE(world.modifier_cache().clean(crown.index()));
    CHECK(world.modifier_cache().clean(other.index()));
    CHECK(effective_tax_level(world, economy, crown) == economy.tax.default_level);
}

TEST_CASE("Annual emperor quotas use the new levels, apply January 2 and add recruits from 1705") {
    const auto court_rules = CourtRules::defaults();
    for (const auto year : {1704, 1705}) {
        const auto january = Date::from_ymd(year, 1, 1);
        const auto deadline = Date::from_ymd(year + 1, 1, 1);
        auto world = make_world(january - 1);
        REQUIRE(world.set_initial_treasury(AccountRef::crown(), 20000));
        set_agenda(world, 0, -2, 0);
        auto realm = world.crisis().realm;
        realm.flags = kRealmAtWar;
        realm.stability_x100 = 6000;
        REQUIRE(world.set_crisis_realm(realm));
        const auto weight = court::party_weight(world.dynasties().honor[kHouse.index()], court_rules.balance);
        auto simulation = agenda_simulation(std::move(world));

        const auto& first = simulation.tick();
        CHECK(simulation.world().today() == january);
        CHECK(first.internal_commands.applied == 0);
        CHECK(simulation.world().economy().quotas.size() == 0);
        const auto count = year == 1705 ? std::size_t{2} : std::size_t{1};
        const auto pending = simulation.pending_internal();
        REQUIRE(pending.size() == count + 1);
        REQUIRE(std::holds_alternative<cmd::SetEmperorAgenda>(pending.front().payload));
        const auto& agenda = std::get<cmd::SetEmperorAgenda>(pending.front().payload);
        CHECK(agenda.slots[0].level == 2);
        CHECK(agenda.slots[1].level == 2);
        const auto& money = std::get<cmd::SetQuota>(pending[1].payload);
        CHECK(money.dynasty == kHouse);
        CHECK(money.kind == QuotaKind::Money);
        CHECK(money.amount == weight * 230);
        CHECK(money.period_start == january);
        CHECK(money.deadline == deadline);
        if (year == 1705) {
            const auto& recruits = std::get<cmd::SetQuota>(pending.back().payload);
            CHECK(recruits.dynasty == kHouse);
            CHECK(recruits.kind == QuotaKind::Recruits);
            CHECK(recruits.amount == weight * 2);
            CHECK(recruits.period_start == january);
            CHECK(recruits.deadline == deadline);
        }

        auto loaded = deserialize_save(serialize_save(simulation.world(), pending));
        REQUIRE(loaded.has_value());
        auto resumed = agenda_simulation(make_world(january - 1));
        resumed.restore_state(std::move(loaded.value().world), std::move(loaded.value().pending_internal));
        const auto& second = simulation.tick();
        CHECK(simulation.world().today() == january + 1);
        CHECK(second.internal_commands.rejected == 0);
        // Day two also opens vacant court offices. Account for them separately from the agenda.
        const auto entries = simulation.command_log().entries();
        const auto appointments = std::ranges::count_if(entries, [](const auto& entry) {
            return entry.accepted() && std::holds_alternative<cmd::OpenVacancy>(entry.command.payload);
        });
        CHECK(second.internal_commands.applied == count + 1 + static_cast<std::size_t>(appointments));
        REQUIRE(entries.size() >= count + 1);
        CHECK(std::holds_alternative<cmd::SetEmperorAgenda>(entries.front().command.payload));
        for (std::size_t i = 1; i <= count; ++i)
            CHECK(std::holds_alternative<cmd::SetQuota>(entries[i].command.payload));
        CHECK(simulation.world().economy().quotas.size() == count);
        CHECK(simulation.world().crisis().realm.war_fatigue_x100 == 140);
        CHECK(simulation.pending_internal().empty());
        (void)resumed.tick();
        CHECK(resumed.world().compute_hash() == simulation.world().compute_hash());
        CHECK(resumed.command_log() == simulation.command_log());
    }
}

TEST_CASE("Monthly agenda shares one draw, retains the level date and designates an heir once") {
    constexpr auto start = Date::from_ymd(1705, 1, 31);
    auto world = make_world(start);
    auto realm = world.crisis().realm;
    realm.flags = kRealmAtWar;
    realm.stability_x100 = 6000;
    REQUIRE(world.set_crisis_realm(realm));
    set_agenda(world, 1, -2, 0);
    world.set_dynasty_succession_law(kCrown, SuccessionLaw::Appointment);
    CharacterInit son{};
    son.dynasty = kCrown;
    son.father = realm.emperor;
    son.birth_date = Date::from_ymd(1690, 1, 1);
    const auto heir = world.create_character(son);
    REQUIRE(heir.valid());

    auto simulation = agenda_simulation(world);
    auto expected = world.rng();
    ReplayRecorder recorder(1703, 410, start, 7);
    for (int month : {2, 3}) {
        const auto start_of_month = Date::from_ymd(1705, month, 1);
        while (simulation.world().today() < start_of_month + 1) {
            (void)simulation.tick();
            recorder.after_tick(simulation);
        }
        (void)expected.stream("crisis.emperor", 0).next_u32();
        auto actual = simulation.world().rng();
        CHECK(actual.stream("crisis.emperor", 0).state() == expected.stream("crisis.emperor", 0).state());
        const auto& now = simulation.world();
        CHECK(now.crisis().realm.agenda_date == start_of_month);
        CHECK(now.crisis().realm.war_fatigue_x100 == 140 * (month - 1));
        const auto war = agenda_status(now, ProjectKind::War);
        REQUIRE(war.has_value());
        CHECK(war->level == 2);
        CHECK(war->months == month - 2);
        REQUIRE(now.family_succession(kCrown) != nullptr);
        CHECK(now.family_succession(kCrown)->designated_heir == heir);
    }
    CHECK(std::ranges::count_if(simulation.command_log().entries(), [](const auto& entry) {
              return entry.accepted() && std::holds_alternative<cmd::SetHeir>(entry.command.payload);
          }) == 1);
    auto playback = agenda_simulation(world);
    CHECK(play_replay(playback, recorder.finish(simulation)).ok);
    CHECK(playback.world().compute_hash() == simulation.world().compute_hash());
    CHECK(playback.command_log() == simulation.command_log());
}
