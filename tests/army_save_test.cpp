// E16-T03: save, migration and hash of the armies and the war (docs/dev/army-model.md section 14):
// sections 96..102, hash parts 50..56, schema 18, the schema-17 fixture and the schema-18 fixture with
// every table filled, damaged sections, every prefix and flipped byte, and loads in the middle of a march,
// a siege and a battle that continue like the original run.

#include "pat/core/bytes.hpp"
#include "pat/core/fixed.hpp"
#include "pat/sim/army/rules.hpp"
#include "pat/sim/army/tables.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

#include "state_sections_fixture.hpp"
#include "test_bytes.hpp"
#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;
using pat::core::Fixed32;
using pat::core::StringId;
using pat::test::edit_sections;
using pat::test::expect_rejected;
using pat::test::load_state;
using pat::test::section;
using pat::test::Sections;
using pat::test::sections_of;
using pat::test::state_bytes;

namespace {

constexpr std::uint16_t kMetaSection = 96;
constexpr std::uint16_t kArmiesSection = 97;
constexpr std::uint16_t kOrdersSection = 98;
constexpr std::uint16_t kFortressesSection = 99;
constexpr std::uint16_t kSiegesSection = 100;
constexpr std::uint16_t kFrontsSection = 101;
constexpr std::uint16_t kBattleLogSection = 102;
constexpr std::array<std::uint16_t, 7> kArmySections{kMetaSection,
                                                     kArmiesSection,
                                                     kOrdersSection,
                                                     kFortressesSection,
                                                     kSiegesSection,
                                                     kFrontsSection,
                                                     kBattleLogSection};
constexpr std::size_t kMetaPart = 50;
constexpr std::size_t kArmyPart = 51;
constexpr std::size_t kOrderPart = 52;
constexpr std::size_t kFortressPart = 53;
constexpr std::size_t kSiegePart = 54;
constexpr std::size_t kFrontPart = 55;
constexpr std::size_t kBattleLogPart = 56;

// Row widths of army-model.md section 14.1.
constexpr std::size_t kMetaBytes = 37;
constexpr std::size_t kArmyRow = 76;
constexpr std::size_t kFortressRow = 26;
constexpr std::size_t kSiegeRow = 37;
constexpr std::size_t kFrontRow = 27;
constexpr std::size_t kContributionRow = 18;
constexpr std::size_t kReportRow = 256;
constexpr std::size_t kSideRow = 114;

constexpr std::uint32_t kHouses = 4;

Date today() {
    return Date::from_ymd(1707, 10, 9);
}

Owner crown() {
    return {OwnerKind::Crown, DynastyId()};
}

Owner house(std::uint32_t dynasty) {
    return {OwnerKind::Dynasty, DynastyId(dynasty)};
}

Owner rebels() {
    return {OwnerKind::Rebels, DynastyId()};
}

CharacterId person(World& world, std::uint32_t dynasty) {
    CharacterInit init;
    init.dynasty = DynastyId(dynasty);
    init.sex = Sex::Male;
    init.birth_date = Date::from_ymd(1670, 1, 1);
    const CharacterId id = world.create_character(init);
    REQUIRE(id.valid());
    return id;
}

World make_plain_world() {
    World world(today(), 1707);
    REQUIRE(world.enable_dynasty_mode());
    for (std::uint32_t i = 0; i < kHouses; ++i) {
        REQUIRE(world.create_dynasty(StringId(100 + i)) == DynastyId(i));
        REQUIRE(world.create_province(StringId(200 + i), DynastyId(i), Fixed32::from_int(100)) ==
                ProvinceId(i));
    }
    return world;
}

Army regular(Owner owner, std::uint32_t province, Composition comp) {
    Army row;
    row.owner_kind = owner.kind;
    row.owner = owner.dynasty;
    row.tag = owner.kind == OwnerKind::Rebels ? ArmyTag::Insurgents : ArmyTag::Regular;
    row.pos_kind = PosKind::InProvince;
    row.province = ProvinceId(province);
    row.home = ProvinceId(province);
    row.comp = comp;
    row.quality = 40;
    row.experience = 10;
    row.morale_x100 = 8000;
    row.supply_x100 = 10000;
    row.raised_on = today();
    return row;
}

ArmyId add(World& world, const Army& row) {
    const std::optional<ArmyId> id = world.create_army(row);
    REQUIRE(id.has_value());
    return *id;
}

struct Fixture {
    World world = make_plain_world();
    ArmyId besieger = 0;  // the crown army of the siege of province 2
    ArmyId marching = 0;  // the army of house 1 on the edge 0 -> 1 with orders and a path
    ArmyId levy = 0;      // the levy of house 2 in training
    ArmyId loyal = 0;     // the crown army that meets the rebels in province 3
    ArmyId rebel = 0;
    ArmyId on_front = 0;
    CharacterId crown_commander;
    CharacterId house_commander;
};

/// Every table of the armies filled: an army on the edge with orders, a levy in training, a siege of a
/// rebel fortress, a contested province, an army on the front, a front with two contributions and three
/// reports of battle (one with a wounded commander).
Fixture make_army_world() {
    Fixture f;
    World& w = f.world;
    REQUIRE(w.enable_army(ProvinceId(0)));
    REQUIRE(w.add_manpower(crown(), 4200) == 4200);
    REQUIRE(w.set_army_monthly_dates(today() - 20, today() - 5));

    Front north;
    north.front = kNorthFront;
    north.state = FrontState::War;
    north.state_since = today();
    north.pressure_x100 = 5500;
    north.enemy_x100 = 6000;
    north.fatigue_x100 = 1200;
    north.band = -1;
    north.losses_month = 12;
    north.call_since = today();
    REQUIRE(w.set_front(north));
    FrontContribution contribution;
    contribution.front = kNorthFront;
    contribution.dynasty = DynastyId(1);
    contribution.points_x100 = 300;
    contribution.losses = 7;
    contribution.since = today();
    contribution.call_flags = kCallSuspicionCharged;
    REQUIRE(w.set_front_contribution(contribution));
    contribution.dynasty = DynastyId(2);
    contribution.points_x100 = 0;
    contribution.losses = 0;
    contribution.call_flags = 0;
    REQUIRE(w.set_front_contribution(contribution));

    Fortress fort;
    fort.province = ProvinceId(2);
    fort.level = 1;
    fort.holder = FortHolder::Rebels;
    fort.garrison = 300;
    fort.garrison_max = 800;
    fort.stores_days = 90;
    fort.wall_pm = 700;
    REQUIRE(w.set_fortress(fort));
    fort.province = ProvinceId(0);
    fort.level = 3;
    fort.holder = FortHolder::Owner;
    fort.garrison = 500;
    fort.garrison_max = 500;
    fort.stores_days = 120;
    fort.wall_pm = 1000;
    fort.rebel_cooldown_until = today() + 30;
    fort.levy_cooldown_until = today() + 60;
    REQUIRE(w.set_fortress(fort));

    f.crown_commander = person(w, 0);
    f.house_commander = person(w, 1);

    Army row = regular(crown(), 2, {1200, 200, 40, 0});
    row.commander = f.crown_commander;
    row.battles = 3;
    row.wins = 2;
    f.besieger = add(w, row);

    row = regular(house(1), 0, {900, 150, 0, 60});
    row.commander = f.house_commander;
    f.marching = add(w, row);
    REQUIRE(w.march_army(f.marching, ProvinceId(1), today() + 5));
    Orders orders;
    orders.army = f.marching;
    orders.count = 2;
    orders.items[0] = {OrderKind::Move, ProvinceId(1)};
    orders.items[1] = {OrderKind::Siege, ProvinceId(2)};
    orders.path_len = 3;
    orders.path_pos = 1;
    orders.path = {0, 1, 2};
    REQUIRE(w.set_army_orders(orders));

    row = regular(house(2), 1, {800, 0, 0, 0});
    row.tag = ArmyTag::Levy;
    row.flags = kArmyTraining;
    row.ready_on = today() + 10;
    row.levy_until = today() + 90;
    f.levy = add(w, row);

    row = regular(crown(), 3, {600, 0, 0, 0});
    f.loyal = add(w, row);
    row = regular(rebels(), 3, {500, 100, 0, 0});
    f.rebel = add(w, row);

    row = regular(crown(), 0, {1500, 0, 0, 0});
    row.pos_kind = PosKind::OnFront;
    row.front = kNorthFront;
    row.flags = kArmyUnreliable | kArmyResting;
    row.ready_on = today() + 20;
    row.pay_arrears_months = 2;
    f.on_front = add(w, row);

    Siege siege;
    siege.province = ProvinceId(2);
    siege.besieger_kind = OwnerKind::Crown;
    siege.lead_army = f.besieger;
    siege.started = today();
    const std::optional<SiegeId> id = w.add_siege(siege);
    REQUIRE(id.has_value());
    siege = *w.find_siege(*id);
    siege.last_week = today();
    siege.progress_pm = 400;
    siege.stage = SiegeStage::Breached;
    siege.assault_ordered = 1;
    siege.losses_besieger = 35;
    siege.losses_garrison = 80;
    REQUIRE(w.update_siege(siege));

    BattleReport report;
    report.date = today();
    report.province = ProvinceId(1);
    report.kind = BattleKind::Field;
    report.winner_side = 1;
    report.x = -37;
    report.p_win_pm = 640;
    report.roll = 731;
    report.retreat_to = ProvinceId(0);
    report.sides[0].army = f.besieger;
    report.sides[0].owner_kind = OwnerKind::Crown;
    report.sides[0].commander = f.crown_commander;
    report.sides[0].fate = CommanderFate::Wounded;
    report.sides[0].comp_before = {1000, 0, 0, 0};
    report.sides[0].losses = {120, 0, 0, 0};
    report.sides[0].base_power = 1'234'567'890'123LL;
    report.sides[0].counter_pm = {1000, 900, 1100, 1000};
    report.sides[0].mult_pm = {1100, 1000, 950, 1000, 1050, 1000, 1200};
    report.sides[0].power = -5;
    report.sides[0].morale_before = 8000;
    report.sides[0].morale_after = 6500;
    report.sides[1].owner_kind = OwnerKind::Rebels;
    report.sides[1].comp_before = {800, 100, 0, 0};
    report.sides[1].losses = {200, 20, 0, 0};
    report.sides[1].mult_pm = {900, 1000, 1000, 1000, 1000, 1000, 1000};
    report.sides[1].morale_before = 7000;
    report.sides[1].morale_after = 2000;
    REQUIRE(w.append_battle_report(report).has_value());
    report.kind = BattleKind::Assault;
    report.siege = *id;
    report.winner_side = 0;
    report.sides[0].fate = CommanderFate::Unharmed;
    REQUIRE(w.append_battle_report(report).has_value());
    report.kind = BattleKind::Relief;
    report.siege = 0;
    report.sides[0].commander = CharacterId();
    REQUIRE(w.append_battle_report(report).has_value());

    pat::test::require_valid(w);
    return f;
}

bool has_section(const std::vector<std::uint8_t>& bytes, std::uint16_t id) {
    const Sections sections = sections_of(bytes);
    return std::ranges::any_of(sections.rows, [id](const pat::test::Section& row) { return row.id == id; });
}

std::set<std::size_t> changed_parts(const WorldHash& before, const WorldHash& after) {
    std::set<std::size_t> parts;
    for (std::size_t i = 0; i < kExtPartCount; ++i) {
        if (before.ext[i] != after.ext[i]) {
            parts.insert(i);
        }
    }
    return parts;
}

std::filesystem::path fixture_path(const char* name) {
    return std::filesystem::path(PATRIARCH_TEST_DATA_DIR) / "saves" / name;
}

void check_resume(const World& original) {
    const std::vector<Command> none;
    Simulation continuous(original);
    continuous.restore_state(original, none);
    auto loaded = deserialize_save(serialize_save(original, none));
    REQUIRE(loaded.has_value());
    Simulation resumed(std::move(loaded.value().world));
    resumed.restore_state(resumed.world(), loaded.value().pending_internal);
    for (int day = 0; day < 3; ++day) {
        (void)continuous.tick();
        (void)resumed.tick();
        REQUIRE(continuous.world().compute_hash() == resumed.world().compute_hash());
    }
    CHECK(state_bytes(continuous.world()) == state_bytes(resumed.world()));
    CHECK(resumed.world().army() == continuous.world().army());
    CHECK(resumed.world().army_index() == continuous.world().army_index());
}

}  // namespace

TEST_CASE("army save: a world without armies writes nothing and hashes as before") {
    const World world = make_plain_world();
    const auto bytes = state_bytes(world);
    for (const std::uint16_t id : kArmySections) {
        CHECK_FALSE(has_section(bytes, id));
    }
    const WorldHash hash = world.compute_hash();
    for (std::size_t part = kMetaPart; part <= kBattleLogPart + 1; ++part) {
        CHECK(hash.ext[part] == 0);
    }
    // The file of the previous schema is the same bytes with the older schema word.
    auto older = bytes;
    pat::test::store_le<std::uint32_t>(older, 0, 17);
    auto loaded = load_state(older);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().compute_hash() == hash);
    CHECK(loaded.value().army() == State{});
    CHECK(loaded.value().army_index() == Indexes{});
    CHECK(state_bytes(loaded.value()) == bytes);
    CHECK(World::kStateSchema >= 18);
}

TEST_CASE("army save: installed rules bind the optional header without changing canonical state") {
    World world = make_plain_world();
    REQUIRE(world.enable_army(ProvinceId(1)));
    const auto state = state_bytes(world);
    const auto hash = world.compute_hash();
    const auto legacy_bytes = serialize_save(world);
    SimulationConfig config;
    config.army_rules = std::make_shared<const ArmyRules>(ArmyRules::defaults());
    const auto rules_hash = config.army_rules->hash();
    REQUIRE(rules_hash != 0);
    Simulation simulation(world, config);
    CHECK(simulation.world().army_rules_hash() == rules_hash);
    CHECK(simulation.world().compute_hash() == hash);
    CHECK(state_bytes(simulation.world()) == state);

    const auto bytes = serialize_save(simulation.world());
    const auto info = read_save_summary(bytes);
    REQUIRE(info.has_value());
    REQUIRE(info.value().summary.has_value());
    CHECK(info.value().summary->army_hash == rules_hash);
    auto loaded = deserialize_save(bytes);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().summary.army_hash == rules_hash);
    CHECK(loaded.value().world.compute_hash() == hash);
    simulation.restore_state(std::move(loaded.value().world), {});
    CHECK(simulation.world().army_rules_hash() == rules_hash);
    CHECK(serialize_save(simulation.world()) == bytes);

    // Older army saves omit key 24 and still load; the session supplies their rules metadata.
    auto legacy = deserialize_save(legacy_bytes);
    REQUIRE(legacy.has_value());
    CHECK(legacy.value().summary.army_hash == 0);
    simulation.restore_state(std::move(legacy.value().world), {});
    CHECK(simulation.world().army_rules_hash() == rules_hash);

    // A session without rules clears metadata copied from a previous session, including on restore.
    Simulation unbound(simulation.world());
    CHECK(unbound.world().army_rules_hash() == 0);
    unbound.restore_state(simulation.world(), {});
    CHECK(unbound.world().army_rules_hash() == 0);
    CHECK(serialize_save(unbound.world()) == legacy_bytes);
}

TEST_CASE("army save: disabled armies omit installed rules from the header") {
    World world = make_plain_world();
    const auto bytes = serialize_save(world);
    const auto hash = world.compute_hash();
    SimulationConfig config;
    config.army_rules = std::make_shared<const ArmyRules>(ArmyRules::defaults());
    Simulation simulation(world, config);
    CHECK(simulation.world().army_rules_hash() == 0);
    CHECK(summary_from_world(simulation.world()).army_hash == 0);
    CHECK(simulation.world().compute_hash() == hash);
    CHECK(serialize_save(simulation.world()) == bytes);
}

TEST_CASE("army save: enabled armies without any row save only the meta") {
    World world = make_plain_world();
    REQUIRE(world.enable_army(ProvinceId(1)));
    const auto bytes = state_bytes(world);
    for (const std::uint16_t id : kArmySections) {
        CAPTURE(id);
        CHECK(has_section(bytes, id) == (id == kMetaSection));
    }
    auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().army_enabled());
    CHECK(loaded.value().army().meta.capital == ProvinceId(1));
    CHECK(loaded.value().compute_hash() == world.compute_hash());
    CHECK(world.compute_hash().ext[kMetaPart] != 0);
    CHECK(state_bytes(loaded.value()) == bytes);
}

TEST_CASE("army save: every table round-trips with its hash, also through the container") {
    const Fixture f = make_army_world();
    const auto bytes = state_bytes(f.world);
    auto sections = sections_of(bytes);
    for (const std::uint16_t id : kArmySections) {
        CAPTURE(id);
        REQUIRE(has_section(bytes, id));
        CHECK(section(sections, id).version == (id == kBattleLogSection ? 2 : 1));
    }
    const State& state = f.world.army();
    CHECK(section(sections, kMetaSection).body.size() == kMetaBytes);
    CHECK(section(sections, kArmiesSection).body.size() == 4 + state.armies.size() * kArmyRow);
    // one order row: army, count, two items, path length and position, three steps
    CHECK(section(sections, kOrdersSection).body.size() == 4 + (4 + 1 + 2 * 5 + 2 + 3 * 2));
    CHECK(section(sections, kFortressesSection).body.size() == 4 + 2 * kFortressRow);
    CHECK(section(sections, kSiegesSection).body.size() == 4 + kSiegeRow);
    CHECK(section(sections, kFrontsSection).body.size() == 4 + kFrontRow + 4 + 2 * kContributionRow);
    CHECK(section(sections, kBattleLogSection).body.size() == 4 + 3 * kReportRow + 4 + 8);
    static_assert(kReportRow == 28 + 2 * kSideRow);

    const WorldHash hash = f.world.compute_hash();
    for (std::size_t part = kMetaPart; part <= kBattleLogPart; ++part) {
        CHECK(hash.ext[part] != 0);
    }
    CHECK(hash.ext[kBattleLogPart + 1] == 0);  // part 57 is reserved

    auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().army() == f.world.army());
    CHECK(loaded.value().compute_hash() == hash);
    CHECK(state_bytes(loaded.value()) == bytes);
    // The derived indexes are rebuilt, not saved: moving, standing and contested armies.
    CHECK(loaded.value().army_index() == f.world.army_index());
    CHECK(loaded.value().army_index().moving == std::vector<ArmyId>{f.marching});
    CHECK(loaded.value().army_index().contested == std::vector<ProvinceId>{ProvinceId(3)});
    CHECK(loaded.value().armies_in(ProvinceId(3)) == std::vector<ArmyId>{f.loyal, f.rebel});
    pat::test::require_valid(loaded.value());

    const auto file = serialize_save(f.world);
    auto from_file = deserialize_save(file);
    REQUIRE(from_file.has_value());
    CHECK(from_file.value().summary.state_schema == World::kStateSchema);
    CHECK(from_file.value().world.army() == f.world.army());
    CHECK(serialize_save(from_file.value().world) == file);
}

TEST_CASE("army save: battle-log v1 recovers active wounds and excludes the expiration day") {
    const auto f = make_army_world();
    const auto bytes = state_bytes(f.world);
    auto legacy = edit_sections(bytes, [](Sections& sections) {
        auto& log = section(sections, kBattleLogSection);
        log.version = 1;
        log.body.resize(4 + 3 * kReportRow);
    });
    pat::test::store_le<std::uint32_t>(legacy, 0, 18);
    auto recovered = load_state(legacy);
    REQUIRE(recovered.has_value());
    REQUIRE(recovered.value().army().wounds.size() == 1);
    CHECK(recovered.value().army().wounds.front().commander == f.crown_commander);
    CHECK(recovered.value().army().wounds.front().until == today() + 30);
    CHECK(recovered.value().army() == f.world.army());
    CHECK(recovered.value().compute_hash() == f.world.compute_hash());
    CHECK(state_bytes(recovered.value()) == bytes);

    // The exclusive deadline is already reached for a wound exactly 30 days old.
    auto expired = edit_sections(legacy, [](Sections& sections) {
        pat::test::store_le<std::int32_t>(
            section(sections, kBattleLogSection).body, 4 + 4, (today() - 30).days());
    });
    auto healed = load_state(expired);
    REQUIRE(healed.has_value());
    CHECK(healed.value().army().wounds.empty());
    auto healed_sections = sections_of(state_bytes(healed.value()));
    auto expired_sections = sections_of(expired);
    CHECK(section(healed_sections, kBattleLogSection).version == 1);
    CHECK(section(healed_sections, kBattleLogSection).body.size() == 4 + 3 * kReportRow);
    CHECK(section(healed_sections, kBattleLogSection).body ==
          section(expired_sections, kBattleLogSection).body);
}

TEST_CASE("army save: battle-log v2 preserves deadlines after their reports leave the ring") {
    auto f = make_army_world();
    const auto report = f.world.army().battle_log.back();
    for (std::size_t i = 0; i < kBattleLogRing; ++i)
        REQUIRE(f.world.append_battle_report(report).has_value());
    REQUIRE(f.world.army().wounds.size() == 1);
    CHECK(std::ranges::none_of(f.world.army().battle_log, [](const BattleReport& row) {
        return std::ranges::any_of(
            row.sides, [](const BattleSide& side) { return side.fate == CommanderFate::Wounded; });
    }));
    const auto bytes = state_bytes(f.world);
    auto sections = sections_of(bytes);
    CHECK(section(sections, kBattleLogSection).version == 2);
    CHECK(section(sections, kBattleLogSection).body.size() == 4 + kBattleLogRing * kReportRow + 4 + 8);
    auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().army() == f.world.army());
    CHECK(loaded.value().compute_hash() == f.world.compute_hash());
    CHECK(state_bytes(loaded.value()) == bytes);
    auto without_wounds = edit_sections(bytes, [](Sections& rows) {
        auto& log = section(rows, kBattleLogSection);
        log.version = 1;
        log.body.resize(4 + kBattleLogRing * kReportRow);
    });
    auto unwounded = load_state(without_wounds);
    REQUIRE(unwounded.has_value());
    CHECK(unwounded.value().army().wounds.empty());
    CHECK(unwounded.value().compute_hash().ext[kBattleLogPart] != f.world.compute_hash().ext[kBattleLogPart]);
    CHECK(unwounded.value().compute_hash().total != f.world.compute_hash().total);
    const auto file = serialize_save(f.world);
    auto from_file = deserialize_save(file);
    REQUIRE(from_file.has_value());
    CHECK(from_file.value().world.army() == f.world.army());
    CHECK(serialize_save(from_file.value().world) == file);
}

TEST_CASE("army save: battle-log v2 rejects malformed wound rows and older schemas") {
    auto f = make_army_world();
    auto report = f.world.army().battle_log.back();
    report.sides[0].commander = f.house_commander;
    report.sides[0].fate = CommanderFate::Wounded;
    REQUIRE(f.world.append_battle_report(report).has_value());
    const auto bytes = state_bytes(f.world);
    const std::size_t wounds_at = 4 + 4 * kReportRow;
    const std::size_t first_row = wounds_at + 4;
    REQUIRE(f.world.army().wounds.size() == 2);
    for (const std::uint32_t schema : {18U, 27U}) {
        CAPTURE(schema);
        auto old_schema = bytes;
        pat::test::store_le<std::uint32_t>(old_schema, 0, schema);
        expect_rejected(old_schema);
    }
    for (const auto count : {3U, std::numeric_limits<std::uint32_t>::max()}) {
        CAPTURE(count);
        expect_rejected(edit_sections(bytes, [&](Sections& sections) {
            pat::test::store_le<std::uint32_t>(section(sections, kBattleLogSection).body, wounds_at, count);
        }));
    }
    for (const auto length : {wounds_at, wounds_at + 3, first_row + 7, first_row + 15}) {
        CAPTURE(length);
        expect_rejected(edit_sections(
            bytes, [&](Sections& sections) { section(sections, kBattleLogSection).body.resize(length); }));
    }
    expect_rejected(edit_sections(bytes, [&](Sections& sections) {
        pat::test::store_le<std::uint32_t>(
            section(sections, kBattleLogSection).body, first_row, CharacterId().value());
    }));
    expect_rejected(edit_sections(bytes, [&](Sections& sections) {
        auto& body = section(sections, kBattleLogSection).body;
        pat::test::store_le<std::uint32_t>(body, first_row + 8, f.crown_commander.value());
    }));
    expect_rejected(edit_sections(bytes, [&](Sections& sections) {
        auto& body = section(sections, kBattleLogSection).body;
        std::swap_ranges(
            body.begin() + first_row, body.begin() + first_row + 8, body.begin() + first_row + 8);
    }));
    expect_rejected(edit_sections(bytes, [&](Sections& sections) {
        pat::test::store_le<std::int32_t>(
            section(sections, kBattleLogSection).body, first_row + 4, today().days());
    }));
    expect_rejected(edit_sections(bytes, [&](Sections& sections) {
        pat::test::store_le<std::int32_t>(
            section(sections, kBattleLogSection).body, first_row + 4, kNoDate.days());
    }));
}

TEST_CASE("army hash: every writer moves its own part and the total, nothing else") {
    const Fixture f = make_army_world();
    const auto moved = [&](const std::function<void(World&)>& change) {
        World world = f.world;
        change(world);
        pat::test::require_valid(world);
        const WorldHash after = world.compute_hash();
        const WorldHash before = f.world.compute_hash();
        CHECK(after.total != before.total);
        return changed_parts(before, after);
    };
    using Parts = std::set<std::size_t>;

    CHECK(moved([](World& w) { REQUIRE(w.add_manpower(crown(), 1) == 1); }) == Parts{kMetaPart});
    CHECK(moved([&](World& w) {
              Army row = *w.find_army(f.levy);
              row.morale_x100 -= 100;
              REQUIRE(w.update_army(row));
          }) == Parts{kArmyPart});
    CHECK(moved([&](World& w) {
              Orders row = *w.find_army_orders(f.marching);
              row.path_pos = 2;
              REQUIRE(w.set_army_orders(row));
          }) == Parts{kOrderPart});
    CHECK(moved([](World& w) {
              Fortress row = *w.find_fortress(ProvinceId(0));
              row.stores_days -= 1;
              REQUIRE(w.set_fortress(row));
          }) == Parts{kFortressPart});
    CHECK(moved([](World& w) {
              Siege row = *w.find_siege_at(ProvinceId(2));
              row.progress_pm += 1;
              REQUIRE(w.update_siege(row));
          }) == Parts{kSiegePart});
    CHECK(moved([](World& w) {
              Front row = *w.find_front(kNorthFront);
              row.pressure_x100 += 1;
              REQUIRE(w.set_front(row));
          }) == Parts{kFrontPart});
    CHECK(moved([](World& w) {
              FrontContribution row = *w.find_front_contribution(kNorthFront, DynastyId(2));
              row.points_x100 += 1;
              REQUIRE(w.set_front_contribution(row));
          }) == Parts{kFrontPart});
    // A new report moves the ring and the counter of the meta.
    CHECK(moved([](World& w) {
              BattleReport report = w.army().battle_log.back();
              REQUIRE(w.append_battle_report(report).has_value());
          }) == Parts{kMetaPart, kBattleLogPart});
    // Emptying a table returns its part to 0.
    World emptied = f.world;
    REQUIRE(emptied.clear_army_orders(f.marching));
    CHECK(emptied.compute_hash().ext[kOrderPart] == 0);
    CHECK_FALSE(has_section(state_bytes(emptied), kOrdersSection));
}

TEST_CASE("army save: the schema-17 fixture still loads with the same hash and no armies") {
    const auto file = read_file(fixture_path("17/m1_seed7_day365.psv"));
    REQUIRE(file.has_value());
    auto loaded = deserialize_save(file.value());
    REQUIRE(loaded.has_value());
    const World& world = loaded.value().world;
    CHECK(loaded.value().summary.state_schema == 17);
    const WorldHash hash = world.compute_hash();
    // main 51469ef, schema 17 (tests/data/saves/README.md): the golden hash of the M1 scenario after a year
    CHECK(hash.total == 0x78e46c0cfc066e9eULL);
    CHECK(hash.total == loaded.value().summary.world_hash);
    for (std::size_t part = kMetaPart; part <= kBattleLogPart + 1; ++part) {
        CHECK(hash.ext[part] == 0);
    }
    CHECK(world.army() == State{});
    CHECK_FALSE(world.army_enabled());
    pat::test::require_valid(world);
    // Saved again it is a file of the current schema with the same state; its round-trip is byte-stable.
    const auto saved = serialize_save(world);
    const auto again = deserialize_save(saved);
    REQUIRE(again.has_value());
    CHECK(again.value().summary.state_schema == World::kStateSchema);
    CHECK(again.value().world.compute_hash() == hash);
    CHECK(serialize_save(again.value().world) == saved);
}

// Deliberate regeneration of the schema-18 fixture (only when the layout changes on purpose, with a new
// schema): PAT_REGEN_SAVE_FIXTURES=1 patriarch_tests -tc="army save: regenerate*". Prints the hashes to
// paste into the next test. After the next schema bump the file is historical and is never regenerated.
TEST_CASE("army save: regenerate the schema-18 fixture (only with PAT_REGEN_SAVE_FIXTURES=1)") {
    if (std::getenv("PAT_REGEN_SAVE_FIXTURES") == nullptr) {
        return;
    }
    const Fixture f = make_army_world();
    REQUIRE(write_file_atomic(fixture_path("dynasty_v18_army.psv"), serialize_save(f.world)).has_value());
    const WorldHash hash = f.world.compute_hash();
    std::printf("total=%" PRIu64 "\n", hash.total);
    for (std::size_t part = kMetaPart; part <= kBattleLogPart; ++part) {
        std::printf("ext[%zu]=%" PRIu64 "\n", part, hash.ext[part]);
    }
}

TEST_CASE("army save: the schema-18 fixture keeps its state and hash") {
    const auto file = read_file(fixture_path("dynasty_v18_army.psv"));
    REQUIRE(file.has_value());
    auto loaded = deserialize_save(file.value());
    REQUIRE(loaded.has_value());
    const World& world = loaded.value().world;
    CHECK(loaded.value().summary.state_schema == 18);
    const Fixture f = make_army_world();
    CHECK(world.army() == f.world.army());
    CHECK(state_bytes(world) == state_bytes(f.world));
    const WorldHash hash = world.compute_hash();
    CHECK(hash == f.world.compute_hash());
    // E16-T03, schema 18; fixed forever for this fixture (parts 50..56).
    constexpr std::array<std::uint64_t, 7> kParts{
        11919118433018505022ULL,
        3784456640139439654ULL,
        6018467538135301633ULL,
        7039851553195334491ULL,
        6532310375076626286ULL,
        3170904482954010177ULL,
        17137073814877129678ULL,
    };
    CHECK(hash.total == 10903201501225101561ULL);
    for (std::size_t i = 0; i < kParts.size(); ++i) {
        CAPTURE(i);
        CHECK(hash.ext[kMetaPart + i] == kParts[i]);
    }
}

TEST_CASE("army save: a file of the previous schema cannot hold an army section") {
    const auto bytes = state_bytes(make_army_world().world);
    auto older = bytes;
    pat::test::store_le<std::uint32_t>(older, 0, 17);
    expect_rejected(older);
    auto newer = bytes;
    pat::test::store_le<std::uint32_t>(newer, 0, World::kStateSchema + 1);
    expect_rejected(newer);
    // Each section alone in a schema-17 file.
    for (const std::uint16_t id : kArmySections) {
        CAPTURE(id);
        auto one = edit_sections(bytes, [id](Sections& s) {
            std::erase_if(s.rows,
                          [id](const pat::test::Section& row) { return row.id >= 96 && row.id != id; });
        });
        pat::test::store_le<std::uint32_t>(one, 0, 17);
        expect_rejected(one);
    }
}

TEST_CASE("army save: army sections in a world without dynasty mode are refused") {
    World plain(today(), 3);
    for (std::uint32_t i = 0; i < kHouses; ++i) {
        REQUIRE(plain.create_dynasty(StringId(160 + i)) == DynastyId(i));
    }
    const auto army_bytes = state_bytes(make_army_world().world);
    auto army_sections = sections_of(army_bytes);
    const auto plain_bytes = state_bytes(plain);
    REQUIRE(load_state(plain_bytes).has_value());
    for (const std::uint16_t id : {kMetaSection, kFortressesSection}) {
        CAPTURE(id);
        const pat::test::Section copy = section(army_sections, id);
        expect_rejected(edit_sections(plain_bytes, [&](Sections& s) { s.rows.push_back(copy); }));
    }
}

TEST_CASE("army sections: version, length, counts, order and repeats are checked before use") {
    const auto bytes = state_bytes(make_army_world().world);
    for (const std::uint16_t id : kArmySections) {
        CAPTURE(id);
        expect_rejected(edit_sections(
            bytes, [id](Sections& s) { section(s, id).version = id == kBattleLogSection ? 3 : 2; }));
        for (int cut = 0; cut < 3; ++cut) {
            CAPTURE(cut);
            expect_rejected(edit_sections(bytes, [&](Sections& s) {
                auto& body = section(s, id).body;
                body.resize(cut == 0 ? 0 : cut == 1 ? body.size() / 2 : body.size() - 1);
            }));
        }
        expect_rejected(edit_sections(bytes, [id](Sections& s) { section(s, id).body.push_back(0); }));
        expect_rejected(edit_sections(bytes, [id](Sections& s) { s.rows.push_back(section(s, id)); }));
        if (id == kMetaSection) {
            continue;  // one bare row, no count
        }
        for (const std::uint32_t count :
             {std::uint32_t{70}, std::uint32_t{301}, std::numeric_limits<std::uint32_t>::max()}) {
            CAPTURE(count);
            expect_rejected(edit_sections(bytes, [&](Sections& s) {
                pat::test::store_le<std::uint32_t>(section(s, id).body, 0, count);
            }));
        }
    }
    // Rows out of order: two armies swapped, a fortress repeated, a contribution of an earlier house.
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kArmiesSection).body;
        std::swap_ranges(body.begin() + 4, body.begin() + 4 + kArmyRow, body.begin() + 4 + kArmyRow);
    }));
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kFortressesSection).body;
        const std::vector<std::uint8_t> first(body.begin() + 4, body.begin() + 4 + kFortressRow);
        body.insert(body.begin() + 4, first.begin(), first.end());
        pat::test::store_le<std::uint32_t>(body, 0, 3);
    }));
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kFrontsSection).body;
        const std::size_t table = 4 + kFrontRow + 4;
        std::swap_ranges(body.begin() + table,
                         body.begin() + table + kContributionRow,
                         body.begin() + table + kContributionRow);
    }));
}

TEST_CASE("army sections: unknown enumerations, references and counters a file may not carry are refused") {
    const Fixture f = make_army_world();
    const auto bytes = state_bytes(f.world);
    const auto u8_at = [](std::uint16_t id, std::size_t at, std::uint8_t value) {
        return [=](Sections& s) { section(s, id).body.at(at) = value; };
    };
    const auto u16_at = [](std::uint16_t id, std::size_t at, std::uint16_t value) {
        return [=](Sections& s) { pat::test::store_le<std::uint16_t>(section(s, id).body, at, value); };
    };
    const auto u32_at = [](std::uint16_t id, std::size_t at, std::uint32_t value) {
        return [=](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, id).body, at, value); };
    };
    const auto i32_at = [](std::uint16_t id, std::size_t at, std::int32_t value) {
        return [=](Sections& s) { pat::test::store_le<std::int32_t>(section(s, id).body, at, value); };
    };
    // Rows of the armies are in the order of their ids: besieger, marching, levy, loyal, rebel, on_front.
    const auto army_row = [](std::size_t index) { return 4 + index * kArmyRow; };
    const std::size_t contributions = 4 + kFrontRow + 4;
    const std::size_t side1 = 28 + kSideRow;
    const std::vector<std::function<void(Sections&)>> damage{
        // 96: enabled 2, an unknown capital, a counter of 0 or not above the largest id, a cursor ahead of
        // a journal that does not exist, a date in the future
        u8_at(kMetaSection, 0, 2),
        u32_at(kMetaSection, 1, 999),
        u32_at(kMetaSection, 9, 0),
        u32_at(kMetaSection, 9, f.on_front),
        u32_at(kMetaSection, 13, 0),
        u32_at(kMetaSection, 13, 1),
        u32_at(kMetaSection, 17, 0),
        u32_at(kMetaSection, 17, 3),
        u32_at(kMetaSection, 21, 1),
        u32_at(kMetaSection, 25, 1),
        i32_at(kMetaSection, 29, today().days() + 1),
        // 97: id 0, owner kind 0 / Bloc, an unknown owner house, a rebel owner with a house, tag 0 / 5 /
        // Insurgents on a crown army, position 0 / 4, an unknown province, an edge to itself, an empty
        // army, an army above the largest size, quality 101, morale above the limit, an unknown home, an
        // unknown flag, a stranger as commander, one commander for two armies, wins above battles
        u32_at(kArmiesSection, army_row(0), 0),
        u8_at(kArmiesSection, army_row(0) + 4, 0),
        u8_at(kArmiesSection, army_row(0) + 4, 4),
        u32_at(kArmiesSection, army_row(1) + 5, 999),
        u32_at(kArmiesSection, army_row(0) + 5, 1),
        u8_at(kArmiesSection, army_row(0) + 9, 0),
        u8_at(kArmiesSection, army_row(0) + 9, 5),
        u8_at(kArmiesSection, army_row(0) + 9, 4),
        u8_at(kArmiesSection, army_row(0) + 10, 0),
        u8_at(kArmiesSection, army_row(0) + 10, 4),
        u32_at(kArmiesSection, army_row(0) + 11, 999),
        u32_at(kArmiesSection, army_row(1) + 15, 0),
        u32_at(kArmiesSection, army_row(5) + 27, 0),
        u32_at(kArmiesSection, army_row(0) + 27, 40'001),
        u8_at(kArmiesSection, army_row(0) + 43, 101),
        i32_at(kArmiesSection, army_row(0) + 45, 10'001),
        i32_at(kArmiesSection, army_row(0) + 49, -1),
        u32_at(kArmiesSection, army_row(0) + 23, 999),
        u8_at(kArmiesSection, army_row(0) + 58, 0x80),
        u32_at(kArmiesSection, army_row(0) + 54, 999),
        u32_at(kArmiesSection, army_row(1) + 54, f.crown_commander.value()),
        u16_at(kArmiesSection, army_row(0) + 70, 9),
        u8_at(kArmiesSection, army_row(5) + 67, 0),
        u8_at(kArmiesSection, army_row(5) + 67, 3),
        // 98: orders of an unknown army, 0 or 4 queued orders, an order of kind 0 / 3, an unknown target,
        // a path of 25 steps, a position beyond the path, a repeated step, an unknown step
        u32_at(kOrdersSection, 4, 999),
        u8_at(kOrdersSection, 4 + 4, 0),
        u8_at(kOrdersSection, 4 + 4, 4),
        u8_at(kOrdersSection, 4 + 5, 0),
        u8_at(kOrdersSection, 4 + 5, 3),
        u32_at(kOrdersSection, 4 + 6, 999),
        u8_at(kOrdersSection, 4 + 15, 25),
        u8_at(kOrdersSection, 4 + 16, 4),
        u16_at(kOrdersSection, 4 + 17 + 2, 0),
        u16_at(kOrdersSection, 4 + 17 + 4, 999),
        // 99: an unknown province, level 6, holder 0 / 3, a garrison above its room, walls above 1000, a
        // far cooldown, the same province twice
        u32_at(kFortressesSection, 4, 999),
        u8_at(kFortressesSection, 4 + 4, 6),
        u8_at(kFortressesSection, 4 + 5, 0),
        u8_at(kFortressesSection, 4 + 5, 3),
        u32_at(kFortressesSection, 4 + 6, 900),
        u16_at(kFortressesSection, 4 + 16, 1001),
        u32_at(kFortressesSection, 4 + kFortressRow, 0),
        // 100: id 0, an unknown province, a province without a fortress, the besieger a rebel or a stranger,
        // a lead army of another side or place, started in the future, a stage 0 / 4, an invalid assault
        // state
        u32_at(kSiegesSection, 4, 0),
        u32_at(kSiegesSection, 4 + 4, 999),
        u32_at(kSiegesSection, 4 + 4, 3),
        u8_at(kSiegesSection, 4 + 8, 3),
        u8_at(kSiegesSection, 4 + 8, 0),
        u32_at(kSiegesSection, 4 + 13, f.loyal),
        u32_at(kSiegesSection, 4 + 13, 999),
        i32_at(kSiegesSection, 4 + 17, today().days() + 1),
        u8_at(kSiegesSection, 4 + 27, 0),
        u8_at(kSiegesSection, 4 + 27, 4),
        u8_at(kSiegesSection, 4 + 28, 3),
        // 101: front 0 / 5, state 0 / 5, a band of 2, pressure above 10000, a start in the future; a
        // contribution to an unknown front, of an unknown house, with negative points, with an unknown flag
        u8_at(kFrontsSection, 4, 0),
        u8_at(kFrontsSection, 4, 5),
        u8_at(kFrontsSection, 4 + 1, 0),
        u8_at(kFrontsSection, 4 + 1, 5),
        u8_at(kFrontsSection, 4 + 18, 2),
        i32_at(kFrontsSection, 4 + 6, 10'001),
        i32_at(kFrontsSection, 4 + 2, today().days() + 1),
        u8_at(kFrontsSection, contributions, 2),
        u32_at(kFrontsSection, contributions + 1, 999),
        i32_at(kFrontsSection, contributions + 5, -1),
        u8_at(kFrontsSection, contributions + 17, 0x80),
        // 102: seq 0, kind 0 / 4, a winner of 2, a roll of 1000, a win above 1000 permille, an unknown
        // province or retreat, a siege or an army never handed out, an unknown owner, a fate of 3, losses
        // above the strength, a commander fate without a commander
        u32_at(kBattleLogSection, 4, 0),
        u8_at(kBattleLogSection, 4 + 12, 0),
        u8_at(kBattleLogSection, 4 + 12, 4),
        u8_at(kBattleLogSection, 4 + 13, 2),
        u16_at(kBattleLogSection, 4 + 18, 1000),
        u16_at(kBattleLogSection, 4 + 16, 1001),
        u32_at(kBattleLogSection, 4 + 8, 999),
        u32_at(kBattleLogSection, 4 + 20, 999),
        u32_at(kBattleLogSection, 4 + 24, 99),
        u32_at(kBattleLogSection, 4 + 28, 99),
        u8_at(kBattleLogSection, 4 + 28 + 4, 0),
        u8_at(kBattleLogSection, 4 + 28 + 13, 3),
        u32_at(kBattleLogSection, 4 + 28 + 30, 9999),
        u8_at(kBattleLogSection, 4 + side1 + 13, 1),
        i32_at(kBattleLogSection, 4 + side1 + 106, 10'001),
    };
    for (std::size_t i = 0; i < damage.size(); ++i) {
        CAPTURE(i);
        expect_rejected(edit_sections(bytes, damage[i]));
    }
    // The controls: values at their boundaries are accepted.
    const std::vector<std::function<void(Sections&)>> fine{
        u32_at(kMetaSection, 9, f.on_front + 1),
        u32_at(kMetaSection, 5, 0xFFFFFFFFU),
        u8_at(kArmiesSection, army_row(0) + 43, 100),
        i32_at(kArmiesSection, army_row(0) + 45, 10'000),
        u32_at(kArmiesSection, army_row(0) + 27, 38'000),
        u16_at(kFortressesSection, 4 + 16, 1000),
        i32_at(kFrontsSection, 4 + 6, 10'000),
        u16_at(kBattleLogSection, 4 + 18, 999),
    };
    for (std::size_t i = 0; i < fine.size(); ++i) {
        CAPTURE(i);
        CHECK(load_state(edit_sections(bytes, fine[i])).has_value());
    }
}

TEST_CASE("army sections: no prefix and no flipped byte crashes the loader") {
    const auto bytes = state_bytes(make_army_world().world);
    for (std::size_t length = 0; length < bytes.size(); ++length) {
        CHECK_FALSE(load_state(std::span<const std::uint8_t>(bytes).first(length)).has_value());
    }
    std::size_t checked = 0;
    std::size_t total = 0;
    for (const std::uint16_t id : kArmySections) {
        CAPTURE(id);
        const std::size_t body_size = [&] {
            auto copy = sections_of(bytes);
            return section(copy, id).body.size();
        }();
        total += body_size;
        for (std::size_t at = 0; at < body_size; ++at) {
            for (const std::uint8_t mask : {std::uint8_t{0x01}, std::uint8_t{0x80}, std::uint8_t{0xFF}}) {
                const auto damaged =
                    edit_sections(bytes, [&](Sections& s) { section(s, id).body[at] ^= mask; });
                auto result = load_state(damaged);
                if (result.has_value()) {
                    CHECK(result.value().check_invariants().empty());  // accepted only if still a valid world
                }
                ++checked;
            }
        }
    }
    CHECK(checked == 3 * total);
}

TEST_CASE("army save: a load in the middle of a march, a siege and a battle continues like the original") {
    check_resume(make_army_world().world);
}

TEST_CASE(
    "army save: a load in the middle of a march of rebels against the crown continues like the original") {
    Fixture f = make_army_world();
    Army row = *f.world.find_army(f.rebel);
    row.pos_kind = PosKind::OnEdge;
    row.to = ProvinceId(2);
    row.arrive_on = today() + 4;
    REQUIRE(f.world.update_army(row));
    pat::test::require_valid(f.world);
    CHECK(f.world.army_index().contested.empty());
    CHECK(f.world.army_index().moving.size() == 2);
    check_resume(f.world);
}
