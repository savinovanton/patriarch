#pragma once

#include "pat/sim/ai/commands.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

namespace pat::test::dynasty_ai {
using namespace pat::sim;
using pat::core::Fixed32;
using pat::core::StringId;

struct Fixture {
    ai::AiRules rules = ai::AiRules::defaults();
    World world{Date::from_ymd(1703, 1, 1), 123};
    Fixture() {
        REQUIRE(world.enable_dynasty_mode());
        for (std::uint32_t i = 0; i < 3; ++i) {
            const auto house = world.create_dynasty(StringId(i));
            CharacterInit person;
            person.dynasty = house;
            person.birth_date = Date::from_ymd(1670, 1, 1);
            const auto id = world.create_character(person);
            REQUIRE(world.set_dynasty_head(house, id));
            REQUIRE(world.create_province(StringId(100 + i), house, Fixed32::from_int(100)).valid());
        }
        for (std::uint32_t i = 0; i < 3; ++i) {
            CharacterInit child;
            child.dynasty = DynastyId(i);
            child.birth_date = Date::from_ymd(1695, 1, 1);
            REQUIRE(world.create_character(child).valid());
        }
        REQUIRE(world.enable_economy(DynastyId(0)));
        crisis::Realm realm;
        realm.enabled = 1;
        realm.throne_house = DynastyId(0);
        realm.line_house = DynastyId(0);
        realm.emperor = CharacterId(0);
        realm.reign_start = world.today();
        REQUIRE(world.set_crisis_realm(realm));
    }
    CommandContent content() const { return {.ai = &rules}; }
    void execute(Command command) {
        const auto result = validate(world, command, content());
        if (!result) {
            INFO(result.error().detail);
            INFO(result.error().code);
        }
        REQUIRE(result.has_value());
        apply(world, command, content());
    }
    void enable() {
        execute({{}, cmd::SetAiOptions{}});
        for (std::uint32_t i = 0; i < 2; ++i) {
            execute({{}, cmd::ConfigureAgent{DynastyId(i)}});
        }
    }
};
}  // namespace pat::test::dynasty_ai
