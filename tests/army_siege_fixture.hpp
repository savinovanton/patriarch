#pragma once

#include "pat/sim/army/siege.hpp"
#include "pat/sim/army/upkeep.hpp"
#include "pat/sim/calendar.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/economy/unrest.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "army_battle_fixture.hpp"

namespace pat::test::army {
using namespace pat::sim;
using namespace pat::sim::army;
using pat::core::Fixed32;

constexpr ProvinceId kFort(0);

struct SiegeScene : MovementFixture {
    explicit SiegeScene(Date date = Date::from_ymd(1703, 5, 1)) : MovementFixture(date) {
        config.economy_rules =
            std::make_shared<const economy::EconomyRules>(economy::EconomyRules::defaults());
        auto unit = *world.find_army(id);
        unit.comp = {2400, 0, 0, 0};
        REQUIRE(world.update_army(unit));
        Fortress fort;
        fort.province = kFort;
        fort.level = 2;
        fort.holder = FortHolder::Rebels;
        fort.garrison = fort.garrison_max = 400;
        fort.stores_days = 90;
        REQUIRE(world.set_fortress(fort));
        (void)world.set_group_size(kFort, economy::Group::Townsfolk, 20'000);
        (void)economy::shift_province_control(world, kFort, Fixed32::from_int(-50));
        (void)economy::shift_province_unrest(
            world, economy::EconomyRules::defaults(), kFort, Fixed32::from_int(40));
    }

    Command order(ArmyId army = 0, DynastyId actor = DynastyId(0)) const {
        return {actor, cmd::OrderSiege{army == 0 ? id : army, kFort, 1}};
    }

    ArmyId join() {
        auto unit = *world.find_army(id);
        unit.comp = {1800, 0, 0, 0};
        const auto support = world.create_army(unit);
        REQUIRE(support);
        const auto command = order(*support);
        CommandLog log;
        REQUIRE(process_commands(world, {&command, 1}, CommandSource::External, log, content()).applied == 1);
        return *support;
    }

    void start() {
        const auto command = order();
        CommandLog log;
        const auto applied = process_commands(world, {&command, 1}, CommandSource::External, log, content());
        REQUIRE(applied.applied == 1);
        REQUIRE(applied.rejected == 0);
    }
};

inline void install_siege(Simulation& simulation) {
    pat::test::army::install_battle(simulation, true);
    install_army_siege_system(simulation);
}

inline bool has(const Denials& denials, ArmyDenial code) {
    return std::ranges::any_of(denials, [code](const Denial& denial) { return denial.code == code; });
}

inline const Command* pending_siege(const Simulation& simulation) {
    const auto commands = simulation.pending_internal();
    const auto found = std::ranges::find_if(commands, [](const Command& command) {
        return std::holds_alternative<cmd::AdvanceSiege>(command.payload);
    });
    return found == commands.end() ? nullptr : &*found;
}

inline void rejected_unchanged(World& world,
                               const Command& command,
                               CommandSource source,
                               const CommandContent& content) {
    const auto before = world.compute_hash();
    CommandLog log;
    const auto result = process_commands(world, {&command, 1}, source, log, content);
    CHECK(result.applied == 0);
    CHECK(result.rejected == 1);
    CHECK(world.compute_hash() == before);
}

}  // namespace pat::test::army
