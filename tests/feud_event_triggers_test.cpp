#include "pat/sim/events/character_triggers.hpp"
#include "pat/sim/events/vm.hpp"
#include "pat/sim/events/world_host.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstdint>

#include "event_compile_fixture.hpp"

namespace {

using namespace pat::sim;
using namespace pat::sim::events;

Scope character(CharacterId id) {
    return Scope::make(ScopeKind::Character, id.value());
}

Scope dynasty(DynastyId id) {
    return Scope::make(ScopeKind::Dynasty, id.value());
}

struct House {
    World world{Date::from_ymd(1703, 5, 20), 762};
    DynastyId main;
    DynastyId other;
    CharacterId father;
    CharacterId son;
    CharacterId peer;
    CharacterId outsider;

    House() {
        REQUIRE(world.enable_dynasty_mode());
        main = world.create_dynasty({});
        other = world.create_dynasty({});
        father = person(main);
        son = person(main, father);
        peer = person(main);
        outsider = person(other);
    }

    CharacterId person(DynastyId house, CharacterId parent = {}) {
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = Date::from_ymd(parent.valid() ? 1680 : 1650, 1, 1);
        init.father = parent;
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    TriggerEnv env() const {
        TriggerEnv result;
        result.world = &world;
        return result;
    }

    std::int32_t value(std::uint16_t code, Scope from, Scope target = {}) const {
        const auto result = eval_character_value(env(), from, code, std::array{target.word()});
        REQUIRE(result.has_value());
        CHECK(result->has_data);
        return int_from_word(result->value);
    }

    bool truce(Scope from, Scope target = {}) const {
        const auto result = eval_character_predicate(env(), from, kTrigInTruce, std::array{target.word()});
        REQUIRE(result.has_value());
        CHECK(result->has_data);
        return result->value != 0;
    }
};

}  // namespace

TEST_CASE("feud triggers: direction, pair counts and active truces") {
    House f;
    const auto father = character(f.father);
    const auto son = character(f.son);
    CHECK(f.value(kValHouseConflicts, dynasty(f.main)) == 0);
    CHECK_FALSE(f.truce(father, son));

    REQUIRE(f.world.set_feud_level(f.son, f.father, FeudLevel::Feud, f.world.today()));
    CHECK(f.value(kValFeudLevel, son, father) == 3);
    CHECK(f.value(kValFeudLevel, father, son) == 0);
    CHECK(f.value(kValFeudEffectiveLevel, son, father) == 3);
    CHECK(f.value(kValFeudEffectiveLevel, father, son) == 3);
    CHECK(f.value(kValHouseConflicts, dynasty(f.main)) == 1);

    REQUIRE(f.world.set_feud_level(f.father, f.son, FeudLevel::Rivalry, f.world.today()));
    REQUIRE(f.world.set_feud_level(f.peer, f.son, FeudLevel::Cooling, f.world.today()));
    CHECK(f.value(kValFeudLevel, father, son) == 2);
    CHECK(f.value(kValHouseConflicts, dynasty(f.main)) == 1);
    REQUIRE(f.world.set_feud_level(f.peer, f.son, FeudLevel::Rivalry, f.world.today()));
    CHECK(f.value(kValHouseConflicts, dynasty(f.main)) == 2);
    CHECK(f.value(kValHouseConflicts, dynasty(f.other)) == 0);

    REQUIRE(f.world.begin_truce(f.father, f.son, f.world.today() + 1));
    CHECK(f.truce(father, son));
    CHECK(f.truce(son, father));
    CHECK(f.value(kValFeudEffectiveLevel, son, father) == 3);
    CHECK(f.value(kValHouseConflicts, dynasty(f.main)) == 2);
    (void)f.world.advance_day();
    CHECK_FALSE(f.truce(father, son));
    CHECK_FALSE(f.truce(son, father));
}

TEST_CASE("feud triggers: invalid scopes and missing people use zero and false") {
    House f;
    const auto father = character(f.father);
    const auto son = character(f.son);
    const auto house = dynasty(f.main);
    REQUIRE(f.world.set_feud_level(f.son, f.father, FeudLevel::Feud, f.world.today()));
    REQUIRE(f.world.begin_truce(f.father, f.son, f.world.today() + 5));

    const auto never_existed = character(CharacterId(1000));
    for (const auto invalid_target : {Scope{}, house, never_existed, father, character(f.outsider)}) {
        CHECK(f.value(kValFeudLevel, father, invalid_target) == 0);
        CHECK(f.value(kValFeudEffectiveLevel, father, invalid_target) == 0);
        CHECK_FALSE(f.truce(father, invalid_target));
    }
    for (const auto invalid_from : {Scope{}, house, never_existed}) {
        CHECK(f.value(kValFeudLevel, invalid_from, son) == 0);
        CHECK(f.value(kValFeudEffectiveLevel, invalid_from, son) == 0);
        CHECK_FALSE(f.truce(invalid_from, son));
    }
    CHECK(f.value(kValHouseConflicts, father) == 0);
    CHECK(f.value(kValHouseConflicts, dynasty(DynastyId(1000))) == 0);
    REQUIRE(f.world.die(f.son, CauseOfDeath::OldAge));
    CHECK(f.value(kValFeudLevel, son, father) == 0);
    CHECK(f.value(kValFeudEffectiveLevel, father, son) == 0);
    CHECK_FALSE(f.truce(father, son));
}

TEST_CASE("feud triggers: the standard event catalog compiles and evaluates all four names") {
    House f;
    REQUIRE(f.world.set_feud_level(f.son, f.father, FeudLevel::Rivalry, f.world.today()));
    REQUIRE(f.world.set_feud_level(f.father, f.son, FeudLevel::Feud, f.world.today()));
    REQUIRE(f.world.begin_truce(f.father, f.son, f.world.today() + 2));
    const auto catalog = Catalog::standard();
    const auto* count = catalog.find_code(NameSpace::Value, 1252);
    REQUIRE(count != nullptr);
    CHECK(count->from == scope_bit(ScopeKind::Dynasty));
    CHECK(count->args.empty());

    const std::array pair_entries{catalog.find_code(NameSpace::Value, 1250),
                                  catalog.find_code(NameSpace::Value, 1251),
                                  catalog.find_code(NameSpace::Predicate, 1253)};
    for (const auto* entry : pair_entries) {
        REQUIRE(entry != nullptr);
        CHECK(entry->from == scope_bit(ScopeKind::Character));
        REQUIRE(entry->args.size() == 1);
        CHECK(entry->args.front().name == "target");
        CHECK(entry->args.front().kind == ArgKind::Scope);
        CHECK(entry->args.front().scope_kind == ScopeKind::Character);
        CHECK(entry->args.front().required);
    }
    const auto compiled = pat::event_fixture::compile_event_files(
        {{"events/feud_triggers.pd", pat::event_fixture::character_event(R"(trigger {
            feud_level = { target = father  value = 2 }
            feud_effective_level = { target = father  value = 3 }
            dynasty = { house_conflicts = 1 }
            in_truce = father
        })")}},
        {},
        catalog);
    INFO(compiled.all_errors());
    REQUIRE(compiled.ok());
    REQUIRE(compiled.set->events.size() == 1);
    const auto& trigger = compiled.set->events.front().trigger;
    REQUIRE(trigger.has_value());
    WorldVmHost host(f.world, catalog, f.env());
    Vm vm;
    RunOptions options;
    options.kind = Kind::Trigger;
    options.root = character(f.son);
    const auto result = vm.run(*trigger, host, options);
    REQUIRE(result.ok);
    CHECK(result.truthy());
}
