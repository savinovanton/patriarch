#include "pat/content/load_errors.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/core/bytes.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/economy/production.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include "court_fixture.hpp"
#include "scenario_source.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::sim::economy;

constexpr std::string_view kHousesPath = "scenarios/fixture/houses.pd";
constexpr std::string_view kStartPath = "scenarios/fixture/economy_start.pd";
constexpr Kopecks kCrownOpening = 12'345;
constexpr std::int64_t kMaxTreasuryRoubles = kMaxTreasuryKop / kKopecksPerRouble;

data::MemorySource economy_source(Kopecks crown, std::string_view treasuries, bool shared_crown = false) {
    auto source = scenario_fixture::opening_source(false, shared_crown);
    auto provinces = source.read_file("provinces/test.pd");
    REQUIRE(provinces.has_value());
    court_fixture::replace_once(provinces.value(),
                                "kind = province_kind:rural }",
                                "kind = province_kind:rural owner = dynasty:house }");
    provinces.value() += R"PD(province "mill" {
    name_key = "province.mill.name"
    kind = province_kind:rural
    owner = dynasty:outsider
}
)PD";
    source.add("provinces/test.pd", std::move(provinces).value());

    auto holdings = source.read_file("scenarios/fixture/holdings.pd");
    REQUIRE(holdings.has_value());
    holdings.value() += R"PD(holding "mill" {
    province = province:mill
    kind = province_kind:city
    owner_kind = dynasty
    owner = dynasty:house
    trade_node = trade_node:node
    development = 3
    slots_total = 2
    population = { peasants = 1200 townsfolk = 50 }
    capacity = { grain = 250 }
    mood = { peasants = 5 }
    control = 80
    grain_stock = 200
    buildings = [ building:mill ]
}
)PD";
    source.add("scenarios/fixture/holdings.pd", std::move(holdings).value());

    auto manifest = std::string(scenario_fixture::kManifest);
    court_fixture::replace_once(manifest, R"("holdings.pd" ])", R"("holdings.pd" "economy_start.pd" ])");
    source.add("scenarios/fixture/scenario.pd", std::move(manifest));
    source.add(std::string(kStartPath),
               std::format(R"PD(format_version = 1
economy_start "fixture" {{
    crown_treasury_kop = {}
    dynasty_treasuries = {{ {} }}
}}
)PD",
                           crown,
                           treasuries));
    return source;
}

void set_house_treasury(data::MemorySource& source, std::int64_t roubles) {
    auto houses = std::string(scenario_fixture::kHouses);
    court_fixture::replace_once(houses,
                                "dynasty = dynasty:house",
                                std::format("dynasty = dynasty:house\n    treasury_rub = {}", roubles));
    source.add(std::string(kHousesPath), std::move(houses));
}

content::ScenarioPeopleSetup build(const data::MemorySource& source) {
    const auto loaded = content::load_scenario(source, "fixture");
    INFO((loaded.has_value() ? std::string() : content::format_errors(loaded.error())));
    REQUIRE(loaded.has_value());
    auto setup = content::build_scenario_world(loaded.value(), 395);
    INFO((setup.has_value() ? std::string() : content::format_errors(setup.error())));
    REQUIRE(setup.has_value());
    const auto session = content::SessionContent::from_roster(loaded.value(), setup.value());
    CHECK(session.supports_economy_state());
    CHECK(session.economy_rules != nullptr);
    CHECK(session.save_error(setup.value().world).empty());
    return std::move(setup).value();
}

void check_opening_balance(const sim::World& world, AccountRef account, Kopecks amount) {
    const auto row = world.resolve_account(account);
    REQUIRE(row.has_value());
    const auto& accounts = world.economy().accounts;
    CHECK(world.treasury(account) == amount);
    CHECK(accounts.opening(*row) == amount);
    CHECK(std::ranges::all_of(accounts.open_lines(*row), [](Kopecks line) { return line == 0; }));
}

void check_rejected(const data::MemorySource& source,
                    data::ErrorCode code,
                    std::string_view path,
                    std::string_view message) {
    const auto loaded = content::load_scenario(source, "fixture");
    REQUIRE_FALSE(loaded.has_value());
    INFO(content::format_errors(loaded.error()));
    CHECK(scenario_fixture::has_error(loaded.error(), code, path, message));
    const data::ContentSource* roots[]{&source};
    const auto errors = content::lint_scenarios(roots, true);
    INFO(content::format_errors(errors));
    CHECK(scenario_fixture::has_error(errors, code, path, message));
}

}  // namespace

TEST_CASE("scenario opening economy: rules lint validates static treasury fields and holdings") {
    auto source = economy_source(kCrownOpening, "crown = 21");
    bool malformed = false;
    SUBCASE("valid opening balances and estate definitions") {}
    SUBCASE("treasury must be an integer") {
        malformed = true;
        auto opening = source.read_file(kStartPath);
        REQUIRE(opening.has_value());
        court_fixture::replace_once(
            opening.value(), "crown_treasury_kop = 12345", "crown_treasury_kop = \"invalid\"");
        source.add(std::string(kStartPath), std::move(opening).value());
    }
    const data::ContentSource* roots[]{&source};
    const auto errors = content::lint_scenarios(roots, true);
    INFO(content::format_errors(errors));
    if (malformed) {
        CHECK(std::ranges::any_of(errors, [](const data::LoadError& error) {
            return error.file == kStartPath && error.diagnostic.pos.line > 0 &&
                   error.diagnostic.pos.column > 0;
        }));
    } else {
        CHECK(errors.empty());
    }
}

TEST_CASE("scenario opening economy: holdings and separate accounts survive restoration") {
    auto source = economy_source(kCrownOpening, "crown = 21");
    set_house_treasury(source, kMaxTreasuryRoubles);
    const auto setup = build(source);
    const auto& world = setup.world;
    REQUIRE(world.economy_present());

    const auto house = setup.dynasties.at("house");
    const auto crown = setup.dynasties.at("crown");
    REQUIRE(setup.provinces.size() == 2);
    const auto estate = setup.provinces.at("estate").index();
    const auto mill = setup.provinces.at("mill").index();
    CHECK(estate < mill);
    const auto& economy = world.economy();
    const auto& provinces = economy.provinces;
    CHECK_FALSE(world.provinces().owner[estate].valid());
    CHECK(provinces.owner_kind[estate] == static_cast<std::uint8_t>(OwnerKind::Crown));
    CHECK(world.provinces().owner[mill] == house);
    CHECK(provinces.owner_kind[mill] == static_cast<std::uint8_t>(OwnerKind::Dynasty));
    CHECK(provinces.kind[mill] == static_cast<std::uint8_t>(ProvinceKind::City));
    CHECK(world.provinces().development[mill] == 3);
    CHECK(provinces.slots_total[mill] == 2);
    CHECK(provinces.trade_node[mill] == 1);
    CHECK(provinces.slot_building[mill * kMaxSlots] == 1);
    CHECK(provinces.capacity[mill * kMaxGoods + kGrainGood] == core::Fixed32::from_int(250));
    CHECK(provinces.control[mill] == core::Fixed32::from_int(80));
    CHECK(provinces.grain_stock[mill] == core::Fixed32::from_int(200));
    CHECK(provinces.labour_base[mill] == 1250);
    CHECK(economy.groups.size[group_row(mill, Group::Peasants)] == 1200);
    CHECK(economy.groups.mood[group_row(mill, Group::Peasants)] == core::Fixed32::from_int(5));

    CHECK_FALSE(economy.meta.crown_dynasty.valid());
    CHECK(economy.meta.closed_months == 0);
    check_opening_balance(world, AccountRef::crown(), kCrownOpening);
    check_opening_balance(world, AccountRef::of(crown), 21);
    check_opening_balance(world, AccountRef::of(house), kMaxTreasuryKop);
    test::require_valid(world);

    core::ByteWriter bytes;
    world.save_state(bytes);
    core::ByteReader reader(bytes.data());
    const auto restored = sim::World::load_state(reader);
    INFO((restored.has_value() ? std::string() : restored.error().message));
    REQUIRE(restored.has_value());
    CHECK(reader.at_end());
    CHECK(restored.value().compute_hash() == world.compute_hash());
    CHECK(restored.value().economy() == economy);
    test::require_valid(restored.value());
}

TEST_CASE("scenario opening economy: shared crown account accepts either initial balance source") {
    const auto check = [](const data::MemorySource& source) {
        const auto setup = build(source);
        const auto crown = setup.dynasties.at("crown");
        const auto& world = setup.world;
        REQUIRE(world.economy_present());
        CHECK(world.economy().meta.crown_dynasty == crown);
        CHECK(world.resolve_account(AccountRef::crown()) == world.resolve_account(AccountRef::of(crown)));
        CHECK(world.economy().accounts.treasury(0) == 0);
        CHECK(world.economy().accounts.opening(0) == 0);
        check_opening_balance(world, AccountRef::crown(), kCrownOpening);
        check_opening_balance(world, AccountRef::of(setup.dynasties.at("house")), 99);
        test::require_valid(world);
    };

    check(economy_source(kCrownOpening, "house = 99", true));
    check(economy_source(0, std::format("crown = {} house = 99", kCrownOpening), true));
}

TEST_CASE("scenario opening economy: reject invalid sources of opening balances") {
    using data::ErrorCode;

    SUBCASE("a dynasty key must exist") {
        check_rejected(economy_source(kCrownOpening, "missing = 1"),
                       ErrorCode::ContentRule,
                       kStartPath,
                       "unknown dynasty treasury 'missing'");
    }
    SUBCASE("a defined dynasty must also have a house in the scenario") {
        check_rejected(economy_source(kCrownOpening, "outsider = 1"),
                       ErrorCode::ScenarioOwnership,
                       kStartPath,
                       "treasury of dynasty 'outsider'");
    }
    SUBCASE("the house balance can only be declared once") {
        auto source = economy_source(kCrownOpening, "house = 1");
        set_house_treasury(source, 1);
        check_rejected(source,
                       ErrorCode::ScenarioReference,
                       kHousesPath,
                       "house treasury is already set in economy_start");
    }
    SUBCASE("the crown balance and the dynasty balance use a single account") {
        check_rejected(economy_source(kCrownOpening, "crown = 0", true),
                       ErrorCode::ScenarioOwnership,
                       kStartPath,
                       "seed the same account");
    }
    SUBCASE("the rouble amount must fit a kopeck account") {
        auto source = economy_source(kCrownOpening, "");
        set_house_treasury(source, kMaxTreasuryRoubles + 1);
        check_rejected(
            source, ErrorCode::ScenarioReference, kHousesPath, "house treasury exceeds the account limit");
    }
}
