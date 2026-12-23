#include "pat/sim/command_log.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/events/vm.hpp"
#include "pat/sim/events/world_host.hpp"
#include "pat/sim/relations_commands.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "event_compile_fixture.hpp"
#include "marriage_test_fixture.hpp"

namespace {

using namespace pat::sim;
using namespace pat::sim::events;
using pat::core::Fixed32;

Scope character(CharacterId id) {
    return Scope::make(ScopeKind::Character, id.value());
}

struct House : pat::test::marriage::Scene {
    CharacterId a = person(groom_house, Sex::Male);
    CharacterId b = person(groom_house, Sex::Male);

    House() {
        REQUIRE(world.set_dynasty_head(groom_house, groom));
        REQUIRE(world.enable_economy(groom_house));
    }

    Scope scope() const { return Scope::make(ScopeKind::Dynasty, groom_house.value()); }

    EffectEnv env() const {
        EffectEnv result{};
        result.triggers.world = &world;
        return result;
    }

    void fund() {
        REQUIRE(world.set_initial_treasury(economy::AccountRef::of(groom_house), 100'000));
        REQUIRE(world.add_influence(groom_house, 20'000, InfluenceReason::Start) == 20'000);
    }

    void rivalry() {
        for (const auto& pair : {std::pair{a, b}, std::pair{b, a}}) {
            REQUIRE(world.add_opinion(pair.first, pair.second, Fixed32::from_int(-40), 203));
            REQUIRE(world.set_feud_level(pair.first, pair.second, FeudLevel::Rivalry, world.today()));
        }
    }
};

}  // namespace

TEST_CASE("feud event effects: compiled dynasty targets issue exact commands and use the selected payment") {
    House scene;
    scene.fund();
    scene.rivalry();
    auto mode = FeudMediationMode::Soften;
    auto mediation_pay = FeudPayment::Money;
    auto gift_pay = FeudPayment::Influence;
    std::string effect = "mediate_feud = { a = root b = scope:other mode = soften pay = money } "
                         "gift_to_member = { recipient = scope:other pay = influence amount = 1000 }";
    SUBCASE("soften with money and gift influence") {}
    SUBCASE("reconcile with influence and gift money") {
        mode = FeudMediationMode::Reconcile;
        mediation_pay = FeudPayment::Influence;
        gift_pay = FeudPayment::Money;
        effect = "mediate_feud = { a = root b = scope:other mode = reconcile pay = influence } "
                 "gift_to_member = { recipient = scope:other pay = money amount = 1000 }";
    }

    const Catalog catalog = Catalog::standard();
    const auto source = pat::event_fixture::character_event(
        "immediate { save_scope_as = other }", "option \"ok\" { effect { dynasty = { " + effect + " } } }");
    const auto compiled = pat::event_fixture::compile_event_files({{"events/house.pd", source}}, {}, catalog);
    INFO(compiled.all_errors());
    REQUIRE(compiled.ok());
    REQUIRE(compiled.set->events.size() == 1);
    const auto& option = compiled.set->events.front().options.front();
    REQUIRE(option.effect.has_value());

    const auto env = scene.env();
    WorldVmHost host(scene.world, catalog, env.triggers);
    Vm vm;
    RunOptions options;
    options.kind = Kind::Effect;
    options.root = character(scene.a);
    options.saved[0] = character(scene.b);
    const auto hash = scene.world.compute_hash();
    const auto rng = scene.world.rng().save();
    const auto run = vm.run(*option.effect, host, options);
    REQUIRE(run.ok);
    std::vector<EffectIssue> issues;
    std::vector<Command> commands;
    CHECK(effects_to_commands(env, run.commands, commands, &issues) == 2);
    CHECK(issues.empty());
    const cmd::MediateFeud mediation{scene.a, scene.b, mode, mediation_pay};
    CHECK(commands == std::vector<Command>{{scene.groom_house, mediation},
                                           {scene.groom_house, cmd::GiftToMember{scene.b, gift_pay, 1000}}});
    CHECK(scene.world.compute_hash() == hash);
    CHECK(scene.world.rng().save() == rng);

    const auto preview = preview_mediation(scene.world, scene.groom_house, mediation);
    REQUIRE(preview.allowed);
    const auto account = economy::AccountRef::of(scene.groom_house);
    const auto money_before = scene.world.treasury(account);
    const auto influence_before = scene.world.influence_x100(scene.groom_house);
    CommandLog log;
    const auto stats = process_commands(scene.world, commands, CommandSource::Internal, log);
    CHECK(stats.applied == 2);
    CHECK(stats.rejected == 0);
    CHECK(scene.world.treasury(account) ==
          money_before - (mediation_pay == FeudPayment::Money ? preview.cost_kop : 1000));
    CHECK(scene.world.influence_x100(scene.groom_house) ==
          influence_before - (mediation_pay == FeudPayment::Influence ? preview.cost_influence_x100 : 1000));
}

TEST_CASE("feud event effects: rejected commands still go through eligibility and funding rules") {
    House scene;
    scene.rivalry();
    const auto env = scene.env();
    const auto scope = scene.scope();
    std::vector<Command> commands;

    const std::array foreign{
        character(scene.a).word(), character(scene.bride).word(), word_from_int(0), word_from_int(0)};
    CHECK(effect_commands(env, kEffMediateFeud, scope, foreign, commands) == EffectStatus::Issued);
    const std::array without_funds{character(scene.b).word(), word_from_int(0), word_from_int(1000)};
    CHECK(effect_commands(env, kEffGiftToMember, scope, without_funds, commands) == EffectStatus::Issued);
    REQUIRE(commands.size() == 2);
    const auto first = validate(scene.world, commands[0]);
    REQUIRE_FALSE(first.has_value());
    CHECK(first.error().code == static_cast<std::uint16_t>(FeudDenial::NotMember));
    const auto second = validate(scene.world, commands[1]);
    REQUIRE_FALSE(second.has_value());
    CHECK(second.error().code == static_cast<std::uint16_t>(FeudDenial::NotEnoughMoney));
    const auto hash = scene.world.compute_hash();
    CommandLog log;
    const auto stats = process_commands(scene.world, commands, CommandSource::Internal, log);
    CHECK(stats.applied == 0);
    CHECK(stats.rejected == 2);
    CHECK(scene.world.compute_hash() == hash);
}

TEST_CASE("feud event effects: malformed scopes, enum indices and amounts issue nothing") {
    House scene;
    const auto env = scene.env();
    const auto scope = scene.scope();
    const auto a = character(scene.a).word();
    const auto b = character(scene.b).word();
    std::vector<Command> commands;
    CHECK(effect_commands(env,
                          kEffMediateFeud,
                          character(scene.groom),
                          std::array{a, b, word_from_int(0), word_from_int(0)},
                          commands) == EffectStatus::BadScope);
    CHECK(effect_commands(env,
                          kEffGiftToMember,
                          Scope::make(ScopeKind::Dynasty, 999),
                          std::array{a, word_from_int(0), word_from_int(1000)},
                          commands) == EffectStatus::BadScope);
    CHECK(effect_commands(env,
                          kEffMediateFeud,
                          scope,
                          std::array{a, scope.word(), word_from_int(0), word_from_int(0)},
                          commands) == EffectStatus::BadArgument);
    CHECK(effect_commands(
              env, kEffMediateFeud, scope, std::array{a, b, word_from_int(2), word_from_int(0)}, commands) ==
          EffectStatus::BadArgument);
    CHECK(effect_commands(env, kEffMediateFeud, scope, std::array{a, b, word_from_int(0)}, commands) ==
          EffectStatus::BadArgument);
    CHECK(effect_commands(
              env, kEffGiftToMember, scope, std::array{a, word_from_int(2), word_from_int(1000)}, commands) ==
          EffectStatus::BadArgument);
    for (const auto bad :
         {word_from_int(0), word_from_int(-1000), word_from_int(1000) + word_from_int(1) / 2}) {
        CHECK(effect_commands(env, kEffGiftToMember, scope, std::array{a, word_from_int(0), bad}, commands) ==
              EffectStatus::BadArgument);
    }
    CHECK(commands.empty());
}
