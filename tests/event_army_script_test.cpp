#include "pat/sim/army/rebels.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/events/army_triggers.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/world_host.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <variant>

#include "army_route_fixture.hpp"
#include "event_compile_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::army;
using namespace pat::sim::events;
using pat::test::army::MovementFixture;

DispatchConfig configuration(const MovementFixture& f) {
    DispatchConfig config;
    config.army = f.config.army_rules;
    config.army_routes = f.config.army_routes;
    return config;
}

std::shared_ptr<const EventSet> compile(std::string text, const Catalog& catalog) {
    auto built =
        pat::event_fixture::compile_event_files({{"events/army_story.pd", std::move(text)}}, {}, catalog);
    INFO(built.all_errors());
    REQUIRE(built.ok());
    return std::make_shared<const EventSet>(std::move(*built.set));
}
}  // namespace

TEST_CASE("event army script: a historical province uprising passes predicates and queues real rebels") {
    MovementFixture f;
    const auto catalog = Catalog::standard();
    const auto set = compile(R"(
        event "t.scripted_uprising" {
            scope = province type = hidden category = general
            on = on_province_owner_changed
            window = { from = 1703.01.01 to = 1703.12.31 anchor = yes }
            once = global
            trigger {
                armies_in_province = 1
                troops_in_province = { owner = dynasty value = 2000 }
                has_rebels = no rebel_strength = 0
                fortress_level = -1 fortress_held_by_rebels = no under_siege = no
                terrain = 1 days_since_battle = 9999
            }
            immediate { spawn_insurgents = { size = 800 capture_fortress = no } }
        }
    )",
                             catalog);
    Dispatcher dispatcher(set, catalog, configuration(f));
    dispatcher.rebaseline(f.world);
    const Command change{{}, cmd::SetProvinceOwner{ProvinceId(0), DynastyId(1)}};
    CommandLog ownership;
    REQUIRE(
        process_commands(f.world, {&change, 1}, CommandSource::Internal, ownership, f.content()).applied ==
        1);
    dispatcher.run(f.world, ownership.entries());
    REQUIRE(dispatcher.launches().size() == 1);
    REQUIRE(dispatcher.commands().size() == 1);
    const auto& pending = dispatcher.commands();
    CHECK_FALSE(pending.front().actor.valid());
    const auto& spawn = std::get<cmd::SpawnInsurgents>(pending.front().payload);
    CHECK(spawn.province == ProvinceId(0));
    CHECK(spawn.incident_seq == kHistoricalUprising);
    CHECK(spawn.capture_fortress == 0);
    CHECK(army_size(spawn.comp) == 800);
    CHECK(f.world.army().armies.size() == 1);
    CHECK_FALSE(f.world.find_fortress(ProvinceId(0)));
    (void)f.world.advance_day();
    CommandLog effects;
    const auto result = process_commands(f.world, pending, CommandSource::Internal, effects, f.content());
    REQUIRE(result.rejected == 0);
    REQUIRE(result.applied == 1);
    REQUIRE(f.world.army().armies.size() == 2);
    const auto& rebels = f.world.army().armies.back();
    CHECK(rebels.owner_kind == OwnerKind::Rebels);
    CHECK(rebels.tag == ArmyTag::Insurgents);
    CHECK(rebels.size() == 800);
    CHECK_FALSE(f.world.find_fortress(ProvinceId(0)));
    WorldVmHost host(f.world, catalog, configuration(f).trigger_env(f.world));
    const auto province = Scope::make(ScopeKind::Province, 0);
    CHECK(host.predicate(province, kTrigHasRebels, {}));
    CHECK(host.load(province, kValRebelStrength, {}) == word_from_int(800));
}

TEST_CASE("event army script: effect syntax covers military scopes and historical front orders compose") {
    MovementFixture f;
    Front front;
    front.front = kNorthFront;
    front.state_since = f.world.today();
    front.pressure_x100 = 4000;
    front.enemy_x100 = 6000;
    REQUIRE(f.world.set_front(front));
    const auto catalog = Catalog::standard();
    const auto set = compile(R"(
        event "t.province_army_orders" {
            scope = province type = hidden category = general on = on_province_owner_changed
            immediate {
                owner {
                    raise_troops = { province = root branch = infantry count = 1000 tag = regular }
                    adjust_army_morale = 5
                    adjust_army_supply = -10
                    kill_troops = 50
                }
                disband_troops = rebels
                set_fortress = { level = 2 holder = owner garrison = 500 stores = 60 }
            }
        }
        event "t.historical_front_orders" {
            scope = realm type = hidden category = general on = on_game_start
            window = { from = 1703.01.01 to = 1703.12.31 anchor = yes }
            once = global
            trigger { front_state = 1 front_pressure = 40 front_enemy = 60 }
            immediate {
                set_front_state = war
                adjust_front_pressure = 4
                adjust_front_enemy = -3
            }
        }
    )",
                             catalog);
    Dispatcher dispatcher(set, catalog, configuration(f));
    dispatcher.rebaseline(f.world);
    dispatcher.run(f.world, {});
    REQUIRE(dispatcher.launches().size() == 1);
    REQUIRE(dispatcher.commands().size() == 3);
    CHECK(f.world.find_front(kNorthFront)->state == FrontState::Peace);
    (void)f.world.advance_day();
    CommandLog effects;
    const auto result =
        process_commands(f.world, dispatcher.commands(), CommandSource::Internal, effects, f.content());
    REQUIRE(result.rejected == 0);
    REQUIRE(result.applied == 3);
    const auto* changed = f.world.find_front(kNorthFront);
    REQUIRE(changed);
    CHECK(changed->state == FrontState::War);
    CHECK(changed->pressure_x100 == 4400);
    CHECK(changed->enemy_x100 == 5700);
}
