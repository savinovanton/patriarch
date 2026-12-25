#include "pat/sim/demo_scenario.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>

using namespace pat::sim;

TEST_CASE("demo growth: inactive month-end days create the RNG stream without drawing") {
    for (int day = 29; day <= 31; ++day) {
        CAPTURE(day);
        demo::Config config;
        config.dynasties = 0;
        config.provinces = 0;
        config.characters_per_dynasty = 0;
        Simulation simulation = demo::make_simulation(config);
        World world = simulation.world();
        const Date previous_day = Date::from_ymd(1703, 1, day - 1);
        while (world.today() < previous_day) {
            (void)world.advance_day();
        }

        pat::core::RngStreams expected_rng(config.seed);
        expected_rng.restore(world.rng().save());
        (void)expected_rng.stream("demo.growth");

        simulation.restore_state(world, {});
        const TickReport& report = simulation.tick();
        CHECK(report.date == Date::from_ymd(1703, 1, day));
        CHECK(simulation.world().rng().save() == expected_rng.save());
        const auto growth = std::find_if(report.systems.begin(),
                                         report.systems.end(),
                                         [](const SystemRun& run) { return run.name == "demo.growth"; });
        REQUIRE(growth != report.systems.end());
        CHECK(growth->ran);
        CHECK(growth->wu_used == 0);
    }
}

TEST_CASE("demo ageing: dense groups and tails detect a single death in every position") {
    using pat::core::Fixed32;
    constexpr auto decay = Fixed32::one_raw / 64;
    for (std::uint32_t count = 0; count <= 11; ++count) {
        auto simulation = demo::make_simulation({7, 1, 0, count});
        auto world = simulation.world();
        for (std::uint32_t due = 0; due <= count; ++due) {
            CAPTURE(count);
            CAPTURE(due);
            auto health = world.character_health_mut();
            std::fill(health.begin(), health.end(), Fixed32::from_raw(decay + 1));
            if (due < count)
                health[due] = Fixed32::from_raw(decay);
            simulation.restore_state(world, {});

            CHECK(simulation.tick().wu_used == count);
            const auto& after = simulation.world().characters().health;
            REQUIRE(after.size() == count);
            for (std::uint32_t i = 0; i < count; ++i)
                CHECK(after[i].raw() == (i == due ? 0 : 1));
            const auto pending = simulation.pending_internal();
            REQUIRE(pending.size() == (due < count ? 1u : 0u));
            if (due < count)
                CHECK((pending[0] == Command{{}, cmd::KillCharacter{CharacterId{due}}}));
        }
    }
}

TEST_CASE("demo ageing: daily health decay skips empty slots and queues deaths in ID order") {
    constexpr auto decay = pat::core::Fixed32::one_raw / 64;
    for (const bool sparse : {false, true}) {
        CAPTURE(sparse);
        auto simulation = demo::make_simulation({7, 1, 0, 4});
        auto world = simulation.world();
        if (sparse) {
            REQUIRE(world.destroy_character(CharacterId{1}));
        }
        auto health = world.character_health_mut();
        health[0] = pat::core::Fixed32::from_raw(2 * decay);
        health[2] = pat::core::Fixed32::from_raw(2 * decay - 1);
        health[3] = pat::core::Fixed32::from_raw(3 * decay);
        const auto initial_second_health = health[1].raw();
        simulation.restore_state(world, {});

        const auto expected_wu = sparse ? 3u : 4u;
        CHECK(simulation.tick().wu_used == expected_wu);
        CHECK(simulation.pending_internal().empty());
        const auto& after_first = simulation.world().characters().health;
        CHECK(after_first[0].raw() == decay);
        CHECK(after_first[1].raw() == initial_second_health - (sparse ? 0 : decay));
        CHECK(after_first[2].raw() == decay - 1);
        CHECK(after_first[3].raw() == 2 * decay);

        CHECK(simulation.tick().wu_used == expected_wu);
        const auto& after_second = simulation.world().characters().health;
        CHECK(after_second[0].raw() == 0);
        CHECK(after_second[1].raw() == initial_second_health - (sparse ? 0 : 2 * decay));
        CHECK(after_second[2].raw() == -1);
        CHECK(after_second[3].raw() == decay);
        const auto pending = simulation.pending_internal();
        REQUIRE(pending.size() == 2);
        CHECK((pending[0] == Command{{}, cmd::KillCharacter{CharacterId{0}}}));
        CHECK((pending[1] == Command{{}, cmd::KillCharacter{CharacterId{2}}}));
    }
}
