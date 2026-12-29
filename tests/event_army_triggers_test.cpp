#include "pat/sim/events/army_triggers.hpp"
#include "pat/sim/events/world_host.hpp"

#include <doctest/doctest.h>

#include <array>
#include <format>
#include <limits>
#include <string>
#include <vector>

#include "army_route_fixture.hpp"
#include "event_compile_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::army;
using namespace pat::sim::events;
using pat::test::army::MovementFixture;

Scope province(std::uint32_t id = 0) {
    return Scope::make(ScopeKind::Province, id);
}
Scope house(std::uint32_t id = 0) {
    return Scope::make(ScopeKind::Dynasty, id);
}
Scope realm() {
    return Scope::make(ScopeKind::Realm, 0);
}
Scope person(CharacterId id) {
    return Scope::make(ScopeKind::Character, id.value());
}

TriggerEnv environment(const MovementFixture& f) {
    TriggerEnv env;
    env.world = &f.world;
    env.army_routes = f.config.army_routes.get();
    return env;
}

Word read(const TriggerEnv& env, Scope scope, std::uint16_t code, std::span<const Word> args = {}) {
    const auto result = eval_army(env, scope, code, args);
    REQUIRE(result.has_value());
    REQUIRE(result->has_data);
    return result->value;
}

ArmyId add(MovementFixture& f,
           OwnerKind owner,
           ArmyTag tag,
           std::uint32_t size,
           std::int32_t morale = 8000,
           ProvinceId location = ProvinceId(0)) {
    auto unit = *f.world.find_army(f.id);
    unit.owner_kind = owner;
    unit.owner = owner == OwnerKind::Dynasty ? DynastyId(1) : DynastyId();
    unit.tag = tag;
    unit.comp = {size, 0, 0, 0};
    unit.morale_x100 = morale;
    unit.province = unit.home = location;
    unit.commander = {};
    const auto id = f.world.create_army(unit);
    REQUIRE(id);
    return *id;
}

Word points(std::int32_t x100) {
    return word_from_fixed(pat::core::Fixed64::from_ratio(x100, 100));
}
}  // namespace

TEST_CASE("event army: catalog covers every reader with compilable examples and stable owner indices") {
    const auto catalog = Catalog::standard();
    std::array<bool, 25> found{};
    for (const auto& entry : catalog.entries()) {
        if (entry.code < 1320 || entry.code > 1344)
            continue;
        REQUIRE((entry.space == NameSpace::Value || entry.space == NameSpace::Predicate));
        CHECK_FALSE(found[entry.code - 1320]);
        found[entry.code - 1320] = true;
        CHECK(entry.stub.empty());
        const auto scope = entry.from == scope_bit(ScopeKind::Province)    ? "province"
                           : entry.from == scope_bit(ScopeKind::Dynasty)   ? "dynasty"
                           : entry.from == scope_bit(ScopeKind::Character) ? "character"
                                                                           : "realm";
        const auto on = entry.from == scope_bit(ScopeKind::Province)    ? "on_riot"
                        : entry.from == scope_bit(ScopeKind::Dynasty)   ? "on_bankruptcy"
                        : entry.from == scope_bit(ScopeKind::Character) ? "on_birth"
                                                                        : "on_game_start";
        const auto text =
            std::format("event \"t.army\" {{ scope = {} type = hidden category = general on = {} "
                        "trigger {{ {} }} }}",
                        scope,
                        on,
                        entry.example);
        const auto compiled =
            pat::event_fixture::compile_event_files({{"events/army_example.pd", text}}, {}, catalog);
        INFO(compiled.all_errors());
        CHECK(compiled.ok());
    }
    for (const auto present : found)
        CHECK(present);
    const auto* troops = catalog.find_code(NameSpace::Value, kValTroopsInProvince);
    REQUIRE(troops);
    REQUIRE(troops->args.size() == 1);
    CHECK(troops->args[0].enum_values == std::vector<std::string>{"crown", "dynasty", "rebels", "any"});
    for (std::uint16_t code = 1345; code <= 1349; ++code) {
        CHECK_FALSE(catalog.find_code(NameSpace::Value, code));
        CHECK_FALSE(catalog.find_code(NameSpace::Predicate, code));
    }
}

TEST_CASE("event army: province counts use standing armies and distinguish owners, fortresses and battles") {
    MovementFixture f;
    const auto env = environment(f);
    add(f, OwnerKind::Crown, ArmyTag::Regular, 300);
    add(f, OwnerKind::Dynasty, ArmyTag::Regular, 400);
    add(f, OwnerKind::Rebels, ArmyTag::Insurgents, 500);
    const auto departing = add(f, OwnerKind::Crown, ArmyTag::Regular, 600);
    REQUIRE(f.world.march_army(departing, ProvinceId(1), f.world.today() + 2));
    CHECK(read(env, province(), kValArmiesInProvince) == word_from_int(4));
    constexpr std::array expected{300, 2400, 500, 3200};
    for (std::int32_t owner = 0; owner < 4; ++owner)
        CHECK(read(env, province(), kValTroopsInProvince, std::array{word_from_int(owner)}) ==
              word_from_int(expected[owner]));
    CHECK(read(env, province(), kTrigHasRebels) == 1);
    CHECK(read(env, province(), kValRebelStrength) == word_from_int(500));
    CHECK(read(env, province(1), kTrigHasRebels) == 0);
    CHECK(read(env, province(), kValFortressLevel) == word_from_int(-1));
    CHECK(read(env, province(), kTrigFortressHeldByRebels) == 0);
    CHECK(read(env, province(), kTrigUnderSiege) == 0);
    Fortress fort;
    fort.province = ProvinceId(0);
    fort.rebel_cooldown_until = f.world.today() + 180;
    REQUIRE(f.world.set_fortress(fort));
    CHECK(read(env, province(), kValFortressLevel) == word_from_int(-1));
    fort.garrison_max = 200;
    REQUIRE(f.world.set_fortress(fort));
    CHECK(read(env, province(), kValFortressLevel) == word_from_int(0));
    fort.level = 3;
    fort.holder = FortHolder::Rebels;
    fort.garrison = fort.garrison_max = 100;
    REQUIRE(f.world.set_fortress(fort));
    CHECK(read(env, province(), kValFortressLevel) == word_from_int(3));
    CHECK(read(env, province(), kTrigFortressHeldByRebels) == 1);
    Siege siege;
    siege.province = ProvinceId(0);
    siege.besieger_kind = OwnerKind::Dynasty;
    siege.besieger = DynastyId(0);
    siege.lead_army = f.id;
    siege.started = f.world.today();
    REQUIRE(f.world.add_siege(siege));
    CHECK(read(env, province(), kTrigUnderSiege) == 1);
    CHECK(read(env, province(), kValTerrain) == word_from_int(static_cast<int>(Terrain::Plain)));
    CHECK(read(env, province(), kValDaysSinceBattle) == word_from_int(9999));
    BattleReport report;
    report.date = f.world.today() - 3;
    report.province = ProvinceId(0);
    report.sides[0].owner_kind = OwnerKind::Dynasty;
    report.sides[0].owner = DynastyId(0);
    report.sides[0].comp_before = {100, 0, 0, 0};
    report.sides[1].owner_kind = OwnerKind::Rebels;
    report.sides[1].comp_before = {100, 0, 0, 0};
    REQUIRE(f.world.append_battle_report(report));
    CHECK(read(env, province(), kValDaysSinceBattle) == word_from_int(3));
    CHECK(read(env, province(1), kValDaysSinceBattle) == word_from_int(9999));
}

TEST_CASE("event army: dynasty, commander and realm readers use authoritative stored aggregates") {
    MovementFixture f;
    const auto env = environment(f);
    CharacterInit init;
    init.dynasty = DynastyId(0);
    init.sex = Sex::Male;
    init.birth_date = Date::from_ymd(1670, 1, 1);
    const auto commander = f.world.create_character(init);
    REQUIRE(commander.valid());
    REQUIRE(f.world.assign_army_commander(f.id, commander));
    auto first = *f.world.find_army(f.id);
    first.morale_x100 = 7345;
    first.pay_arrears_months = 2;
    first.battles = 4;
    first.wins = 3;
    REQUIRE(f.world.update_army(first));
    Front front;
    front.front = kNorthFront;
    front.state = FrontState::War;
    front.state_since = f.world.today();
    front.pressure_x100 = 8123;
    front.fatigue_x100 = 1234;
    front.enemy_x100 = 5678;
    REQUIRE(f.world.set_front(front));
    auto second = first;
    second.commander = {};
    second.pos_kind = PosKind::OnFront;
    second.front = kNorthFront;
    second.comp = {600, 0, 0, 0};
    second.morale_x100 = 6543;
    second.pay_arrears_months = 4;
    REQUIRE(f.world.create_army(second));
    REQUIRE(f.world.add_manpower({OwnerKind::Dynasty, DynastyId(0)}, 1234) == 1234);
    REQUIRE(f.world.add_manpower({OwnerKind::Crown, {}}, 2345) == 2345);
    CHECK(read(env, house(), kValDynastyTroops) == word_from_int(2600));
    CHECK(read(env, house(), kValDynastyArmies) == word_from_int(2));
    CHECK(read(env, house(), kValArmyMoraleMin) == points(6543));
    CHECK(read(env, house(), kValArmyArrears) == word_from_int(4));
    CHECK(read(env, house(), kValFrontContingent) == word_from_int(600));
    CHECK(read(env, house(), kValManpowerReserve) == word_from_int(1234));
    CHECK(read(env, house(1), kValArmyMoraleMin) == 0);
    CHECK(read(env, person(commander), kTrigCommandsArmy) == 1);
    CHECK(read(env, person(commander), kValCommanderArmySize) == word_from_int(2000));
    CHECK(read(env, person(commander), kValCommanderVictories) == word_from_int(3));
    CHECK(read(env, realm(), kValFrontState) == word_from_int(3));
    CHECK(read(env, realm(), kValFrontPressure) == points(8123));
    CHECK(read(env, realm(), kValFrontFatigue) == points(1234));
    CHECK(read(env, realm(), kValFrontEnemy) == points(5678));
    CHECK(read(env, realm(), kValCrownManpower) == word_from_int(2345));
    CHECK(read(env, realm(), kValGuardSize) == 0);
    CHECK(read(env, realm(), kValGuardMorale) == 0);
    add(f, OwnerKind::Crown, ArmyTag::Guard, 100, 6000);
    add(f, OwnerKind::Crown, ArmyTag::Guard, 300, 8000);
    add(f, OwnerKind::Crown, ArmyTag::Guard, 900, 1000, ProvinceId(1));
    CHECK(read(env, realm(), kValGuardSize) == word_from_int(400));
    CHECK(read(env, realm(), kValGuardMorale) == word_from_int(75));
    REQUIRE(f.world.assign_army_commander(f.id, {}));
    CHECK(read(env, person(commander), kTrigCommandsArmy) == 0);
    CHECK(read(env, person(commander), kValCommanderArmySize) == 0);
    CHECK(read(env, person(commander), kValCommanderVictories) == 0);
}

TEST_CASE("event army: malformed arguments, unavailable sources and disabled worlds expose no data") {
    MovementFixture f;
    auto env = environment(f);
    for (const auto bad : {word_from_int(-1), word_from_int(4), Word{1}, std::numeric_limits<Word>::max()}) {
        const auto value = eval_army(env, province(), kValTroopsInProvince, std::array{bad});
        REQUIRE(value);
        CHECK_FALSE(value->has_data);
        CHECK(value->value == 0);
    }
    CHECK_FALSE(eval_army(env, province(), kValTroopsInProvince, {})->has_data);
    CHECK_FALSE(eval_army(env, province(), kValTroopsInProvince, std::array{Word{0}, Word{0}})->has_data);
    CHECK_FALSE(eval_army(env, realm(), kValFrontState, {})->has_data);
    env.army_routes = nullptr;
    CHECK_FALSE(eval_army(env, province(), kValTerrain, {})->has_data);
    for (std::uint16_t code = 1320; code <= 1344; ++code) {
        const auto wrong = eval_army(env, Scope{}, code, {});
        REQUIRE(wrong);
        CHECK_FALSE(wrong->has_data);
        CHECK_FALSE(eval_army(env, province(), code, std::array{Word{1}})->has_data);
        CHECK_FALSE(eval_army({}, province(), code, {})->has_data);
    }
    CHECK_FALSE(eval_army(env, province(999), kValArmiesInProvince, {})->has_data);
    CHECK_FALSE(eval_army(env, house(999), kValDynastyTroops, {})->has_data);
    CHECK_FALSE(eval_army(env, Scope::make(ScopeKind::Character, 999), kTrigCommandsArmy, {})->has_data);
    CHECK_FALSE(eval_army(env, Scope::make(ScopeKind::Army, f.id), kValCommanderArmySize, {})->has_data);
    World disabled(f.world.today(), 7);
    env.world = &disabled;
    for (std::uint16_t code = 1320; code <= 1344; ++code) {
        const auto value = eval_army(env, province(), code, {});
        REQUIRE(value);
        CHECK_FALSE(value->has_data);
        CHECK(value->value == 0);
    }
    CHECK_FALSE(eval_army(env, province(), 1319, {}));
    CHECK_FALSE(eval_army(env, province(), 1345, {}));
    REQUIRE(disabled.enable_dynasty_mode());
    REQUIRE(disabled.create_dynasty(pat::core::StringId(1)) == DynastyId(0));
    REQUIRE(disabled.enable_army({}));
    CHECK_FALSE(eval_army(env, house(), kValManpowerReserve, {})->has_data);
}

TEST_CASE("event army: compiled province reads reach the world VM host without changing state") {
    MovementFixture f;
    const auto catalog = Catalog::standard();
    const auto compiled = pat::event_fixture::compile_event_files({{"events/army.pd", R"(event "t.army" {
            scope = province type = hidden category = general on = on_riot
            trigger {
                armies_in_province = 1
                troops_in_province = { owner = dynasty value = 2000 }
                has_rebels = no fortress_level = -1
                under_siege = no terrain = 1 days_since_battle = 9999
            }
        })"}},
                                                                  {},
                                                                  catalog);
    INFO(compiled.all_errors());
    REQUIRE(compiled.ok());
    const auto* definition = compiled.set->find("t.army");
    REQUIRE(definition);
    REQUIRE(definition->trigger);
    const auto before = f.world.army();
    WorldVmHost host(f.world, catalog, environment(f));
    Vm vm;
    RunOptions options;
    options.root = province();
    options.kind = Kind::Trigger;
    CHECK(vm.run(*definition->trigger, host, options).truthy());
    CHECK(f.world.army() == before);
}
