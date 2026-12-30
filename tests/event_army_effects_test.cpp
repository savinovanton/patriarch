#include "pat/sim/command_log.hpp"
#include "pat/sim/events/army_effects.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <array>
#include <variant>
#include <vector>

#include "army_route_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::army;
using namespace pat::sim::events;
using pat::test::army::MovementFixture;

Scope province(std::uint32_t id = 0) {
    return Scope::make(ScopeKind::Province, id);
}
Scope house() {
    return Scope::make(ScopeKind::Dynasty, 0);
}
Scope realm() {
    return Scope::make(ScopeKind::Realm, 0);
}

EffectEnv environment(const MovementFixture& f) {
    EffectEnv env;
    env.triggers.world = &f.world;
    env.triggers.army = f.config.army_rules.get();
    env.triggers.army_routes = f.config.army_routes.get();
    return env;
}

void apply_orders(MovementFixture& f, std::span<const Command> commands) {
    REQUIRE_FALSE(commands.empty());
    for (const auto& command : commands) {
        CHECK_FALSE(command.actor.valid());
        if (std::holds_alternative<cmd::ApplyArmyAttrition>(command.payload) ||
            std::holds_alternative<cmd::SetFrontState>(command.payload) ||
            std::holds_alternative<cmd::SetFortress>(command.payload))
            CHECK_FALSE(validate(f.world, command, f.content(), CommandSource::External));
    }
    CommandLog log;
    const auto stats = process_commands(f.world, commands, CommandSource::Internal, log, f.content());
    CHECK(stats.rejected == 0);
    CHECK(stats.applied == commands.size());
}
}  // namespace

TEST_CASE("event army effects: free musters translate typed scopes and survive pending save") {
    MovementFixture f;
    const auto env = environment(f);
    const auto before = f.world.compute_hash();
    const auto reserve = f.world.manpower({OwnerKind::Dynasty, DynastyId(0)});
    std::vector<Command> commands;
    REQUIRE(effect_commands(
                env,
                kEffRaiseTroops,
                house(),
                std::array{province().word(), word_from_int(1), word_from_int(1000), word_from_int(0)},
                commands) == EffectStatus::Issued);
    REQUIRE(commands.size() == 1);
    const auto& raise = std::get<cmd::RaiseArmy>(commands[0].payload);
    CHECK(raise.owner_kind == OwnerKind::Dynasty);
    CHECK(raise.dynasty == DynastyId(0));
    CHECK(raise.province == ProvinceId(0));
    CHECK(raise.tag == ArmyTag::Regular);
    CHECK(raise.comp == Composition{0, 1000, 0, 0});
    CHECK(raise.flags == cmd::kRaiseArmyFree);
    CHECK(f.world.compute_hash() == before);
    auto saved = deserialize_save(serialize_save(f.world, commands));
    REQUIRE(saved);
    CHECK(saved.value().pending_internal == commands);
    auto restored = std::move(saved.value().world);
    CommandLog restored_log;
    REQUIRE(process_commands(
                restored, saved.value().pending_internal, CommandSource::Internal, restored_log, f.content())
                .rejected == 0);
    apply_orders(f, commands);
    CHECK(f.world.compute_hash() == restored.compute_hash());
    CHECK(f.world.manpower({OwnerKind::Dynasty, DynastyId(0)}) == reserve);
    REQUIRE(f.world.army().armies.size() == 2);
    CHECK(f.world.army().armies.back().size() == 1000);
    commands.clear();
    REQUIRE(f.world.set_province_owner_kind(ProvinceId(0), economy::OwnerKind::Crown));
    REQUIRE(effect_commands(
                env,
                kEffRaiseTroops,
                realm(),
                std::array{province().word(), word_from_int(0), word_from_int(2000), word_from_int(2)},
                commands) == EffectStatus::Issued);
    CHECK(std::get<cmd::RaiseArmy>(commands[0].payload).owner_kind == OwnerKind::Crown);
    CHECK(std::get<cmd::RaiseArmy>(commands[0].payload).tag == ArmyTag::Guard);
    apply_orders(f, commands);
}

TEST_CASE("event army effects: morale, supply, casualties and disbanding reach internal commands") {
    MovementFixture f;
    auto unit = *f.world.find_army(f.id);
    unit.comp = {1200, 800, 0, 0};
    unit.pay_arrears_months = 2;
    unit.flags = kArmyUnreliable;
    REQUIRE(f.world.update_army(unit));
    const auto env = environment(f);
    std::vector<Command> commands;
    REQUIRE(effect_commands(env, kEffAdjustArmyMorale, house(), std::array{word_from_int(-5)}, commands) ==
            EffectStatus::Issued);
    REQUIRE(
        effect_commands(env, kEffAdjustArmySupply, province(), std::array{word_from_int(-10)}, commands) ==
        EffectStatus::Issued);
    REQUIRE(effect_commands(env, kEffKillTroops, province(), std::array{word_from_int(250)}, commands) ==
            EffectStatus::Issued);
    CHECK(f.world.find_army(f.id)->morale_x100 == 8000);
    CHECK(f.world.find_army(f.id)->supply_x100 == 9000);
    CHECK(f.world.find_army(f.id)->size() == 2000);
    apply_orders(f, commands);
    const auto* after = f.world.find_army(f.id);
    REQUIRE(after);
    // The usual branch vulnerability weights are 1200 * 1000 and 800 * 1100.
    // 500 men lost, and the larger remainder goes to cavalry.
    CHECK(after->comp == Composition{912, 588, 0, 0});
    CHECK(after->morale_x100 == 7500);
    CHECK(after->supply_x100 == 8000);
    CHECK(after->flags == kArmyUnreliable);
    CHECK(after->pay_arrears_months == 2);
    commands.clear();
    REQUIRE(effect_commands(env, kEffDisbandTroops, province(), std::array{word_from_int(0)}, commands) ==
            EffectStatus::Issued);
    CHECK(commands.empty());
    REQUIRE(f.world.find_army(f.id));
    REQUIRE(effect_commands(env, kEffDisbandTroops, province(), std::array{word_from_int(1)}, commands) ==
            EffectStatus::Issued);
    REQUIRE(commands.size() == 1);
    CHECK(std::get<cmd::DisbandArmy>(commands[0].payload).army == f.id);
    apply_orders(f, commands);
    CHECK_FALSE(f.world.find_army(f.id));
}

TEST_CASE("event army effects: historical front changes and fortress edits use ordinary validation") {
    MovementFixture f;
    auto env = environment(f);
    Front front;
    front.front = kNorthFront;
    front.state_since = f.world.today();
    front.pressure_x100 = 4000;
    front.enemy_x100 = 6000;
    REQUIRE(f.world.set_front(front));
    std::vector<Command> commands;
    const auto war = std::array{word_from_int(2)};
    CHECK(effect_commands(env, kEffSetFrontState, realm(), war, commands) == EffectStatus::BadArgument);
    env.historical_anchor = true;
    auto meta = f.world.event_state().meta;
    meta.anchors_enabled = 0;
    REQUIRE(f.world.set_event_meta(meta));
    CHECK(effect_commands(env, kEffSetFrontState, realm(), war, commands) == EffectStatus::BadArgument);
    CHECK(commands.empty());
    meta.anchors_enabled = 1;
    REQUIRE(f.world.set_event_meta(meta));
    REQUIRE(effect_commands(env, kEffSetFrontState, realm(), war, commands) == EffectStatus::Issued);
    REQUIRE(effect_commands(env, kEffAdjustFrontPressure, realm(), std::array{word_from_int(5)}, commands) ==
            EffectStatus::Issued);
    REQUIRE(effect_commands(env, kEffAdjustFrontEnemy, realm(), std::array{word_from_int(-10)}, commands) ==
            EffectStatus::Issued);
    apply_orders(f, commands);
    CHECK(f.world.find_front(kNorthFront)->state == FrontState::War);
    CHECK(f.world.find_front(kNorthFront)->pressure_x100 == 4500);
    CHECK(f.world.find_front(kNorthFront)->enemy_x100 == 5000);
    commands.clear();
    REQUIRE(
        effect_commands(env,
                        kEffSetFortress,
                        province(),
                        std::array{word_from_int(3), word_from_int(1), word_from_int(500), word_from_int(90)},
                        commands) == EffectStatus::Issued);
    apply_orders(f, commands);
    const auto* fort = f.world.find_fortress(ProvinceId(0));
    REQUIRE(fort);
    CHECK(fort->level == 3);
    CHECK(fort->holder == FortHolder::Rebels);
    CHECK(fort->garrison == 500);
    CHECK(fort->stores_days == 90);
}

TEST_CASE("event army effects: wrong scopes and malformed typed arguments issue no commands") {
    MovementFixture f;
    const auto env = environment(f);
    const auto before = f.world.compute_hash();
    std::vector<Command> commands;
    for (const auto code : {kEffSpawnInsurgents,
                            kEffRaiseTroops,
                            kEffDisbandTroops,
                            kEffAdjustArmyMorale,
                            kEffAdjustArmySupply,
                            kEffKillTroops,
                            kEffSetFrontState,
                            kEffAdjustFrontPressure,
                            kEffAdjustFrontEnemy,
                            kEffSetFortress}) {
        CHECK(effect_commands(env, code, Scope{}, {}, commands) == EffectStatus::BadScope);
    }
    for (const auto bad : {word_from_int(-1), word_from_int(4), Word{1}}) {
        CHECK(effect_commands(env, kEffDisbandTroops, province(), std::array{bad}, commands) ==
              EffectStatus::BadArgument);
        CHECK(effect_commands(env,
                              kEffRaiseTroops,
                              house(),
                              std::array{province().word(), bad, word_from_int(1000), word_from_int(0)},
                              commands) == EffectStatus::BadArgument);
    }
    CHECK(effect_commands(env,
                          kEffRaiseTroops,
                          house(),
                          std::array{house().word(), word_from_int(0), word_from_int(1000), word_from_int(0)},
                          commands) == EffectStatus::BadArgument);
    for (const auto bad : {word_from_int(-1), word_from_int(1001), Word{1}})
        CHECK(effect_commands(env, kEffKillTroops, province(), std::array{bad}, commands) ==
              EffectStatus::BadArgument);
    CHECK(
        effect_commands(env,
                        kEffSetFortress,
                        province(),
                        std::array{word_from_int(6), word_from_int(0), word_from_int(100), word_from_int(30)},
                        commands) == EffectStatus::BadArgument);
    CHECK(effect_commands(env, kEffAdjustArmyMorale, house(), {}, commands) == EffectStatus::BadArgument);
    CHECK(effect_commands(
              env, kEffSpawnInsurgents, province(), std::array{word_from_int(1000), Word{0}}, commands) ==
          EffectStatus::BadArgument);
    CHECK(commands.empty());
    CHECK(f.world.compute_hash() == before);
}
