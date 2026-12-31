#include "pat/data/content_source.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/events/religion_effects.hpp"
#include "pat/sim/events/religion_triggers.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

#include "court_fixture.hpp"
#include "religion_ai_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::events;
namespace rel = pat::sim::religion;
using pat::test::religion_ai::Scene;

Scope house(const Scene& scene) {
    return Scope::make(ScopeKind::Dynasty, scene.houses[1].value());
}
Scope province(const Scene& scene) {
    return Scope::make(ScopeKind::Province, scene.provinces[1].value());
}
Scope realm() {
    return Scope::make(ScopeKind::Realm, 0);
}
EffectEnv environment(const World& world, const rel::ReligionRules& rules) {
    EffectEnv env;
    env.triggers.world = &world;
    env.triggers.religion = &rules;
    return env;
}
EffectEnv environment(const Scene& scene) {
    return environment(scene.world, scene.religion);
}
void prepare_council(Scene& scene) {
    auto church = scene.world.religion().church;
    church.council_ready = scene.world.today();
    church.council_pressure_x100 = scene.religion.council_threshold * 100;
    church.council_form = rel::HeadForm::Patriarch;
    REQUIRE(scene.world.set_church_state(church));
}
void apply_religion_commands(Scene& scene, std::span<const Command> commands) {
    REQUIRE_FALSE(commands.empty());
    for (const auto& command : commands) {
        CHECK_FALSE(command.actor.valid());
        CHECK_FALSE(validate(scene.world, command, scene.content(), CommandSource::External));
    }
    CommandLog log;
    const auto stats = process_commands(scene.world, commands, CommandSource::Internal, log, scene.content());
    CHECK(stats.rejected == 0);
    CHECK(stats.applied == commands.size());
}

// A deterministic producer recreates the event-to-command boundary during actual PRP1 playback.
class ReligionEventSystem final : public System {
public:
    std::string_view name() const override { return "test.religion_events"; }
    Cadence cadence() const override { return Cadence::Daily; }
    void run(World& world, TickContext& context) override {
        const auto env = environment(world, *context.content->religion);
        const auto target_house = Scope::make(ScopeKind::Dynasty, 1);
        const auto target_province = Scope::make(ScopeKind::Province, 1);
        const auto emit = [&](std::uint16_t code, Scope target, auto args) {
            REQUIRE(effect_commands(env, code, target, args, context.emitted) == EffectStatus::Issued);
        };
        if (context.tick_index == 1) {
            emit(kEffSetFaithStance, target_house, std::array{word_from_int(1)});
            emit(kEffAddChurchFavor, target_house, std::array{word_from_int(5)});
            emit(kEffAdjustChurchState, realm(), std::array{word_from_int(0), word_from_int(3)});
            emit(kEffSetChurchPolicy,
                 realm(),
                 std::array{word_from_int(0), word_from_int(context.content->religion->policy_lock_months)});
            emit(kEffAddFaithShare, target_province, std::array{word_from_int(1), word_from_int(50)});
            emit(kEffOpenChurchCouncil, realm(), std::array{word_from_int(1)});
        } else if (context.tick_index == 2) {
            emit(kEffAddCouncilSupport, realm(), std::array{word_from_int(5)});
        } else if (context.tick_index == 3) {
            emit(kEffSetChurchHead, realm(), std::array{word_from_int(2)});
        }
    }
};
}  // namespace

TEST_CASE("event religion effects: eight live catalog entries have correct scopes and localized arguments") {
    const auto catalog = Catalog::standard();
    pat::data::MemorySource source("event religion effects");
    const char* file = "loc/ru/events/tooltip_religion.pd";
    source.add(file, pat::court_fixture::shipped_text(file));
    const auto loaded = pat::loc::load_localization(source);
    REQUIRE(loaded.ok());
    std::array<bool, 8> found{};
    for (const auto& entry : catalog.entries()) {
        if (entry.space != NameSpace::Effect || entry.code < 2490 || entry.code > 2497)
            continue;
        CAPTURE(entry.name);
        CHECK_FALSE(found[entry.code - 2490]);
        found[entry.code - 2490] = true;
        CHECK(entry.stub.empty());
        CHECK_FALSE(entry.example.empty());
        const auto kind = entry.code <= 2491   ? ScopeKind::Dynasty
                          : entry.code == 2494 ? ScopeKind::Province
                                               : ScopeKind::Realm;
        CHECK(entry.from == scope_bit(kind));
        const auto key = tooltip_key(entry);
        REQUIRE(loaded.localizer.contains("ru", key));
        for (const auto& param : loaded.localizer.parameters("ru", key))
            CHECK(std::ranges::any_of(entry.args, [&](const auto& arg) { return arg.name == param; }));
    }
    CHECK(std::ranges::count(found, true) == 8);
}

TEST_CASE(
    "event religion effects: stance, favor, metrics, policy and shares use validated internal commands") {
    Scene scene;
    const auto env = environment(scene);
    const auto before = scene.world.compute_hash();
    const auto favor = scene.world.dynasty_faith(scene.houses[1]).favor_x100;
    const auto authority = scene.world.religion().church.authority_x100;
    const auto honor = scene.world.dynasties().honor[scene.houses[1].index()];
    const auto treasury = scene.world.treasury(economy::AccountRef::of(scene.houses[1]));
    std::vector<Command> commands;
    REQUIRE(effect_commands(env, kEffSetFaithStance, house(scene), std::array{word_from_int(1)}, commands) ==
            EffectStatus::Issued);
    const auto& stance = std::get<cmd::ApplyFaithStance>(commands.front().payload);
    CHECK(stance.target == static_cast<std::uint8_t>(rel::FaithStance::Schism));
    CHECK(stance.faith == scene.religion.stance_costs[0].faith);
    CHECK(stance.source == cmd::ApplyFaithStance::kEvent);
    REQUIRE(effect_commands(env, kEffAddChurchFavor, house(scene), std::array{word_from_int(5)}, commands) ==
            EffectStatus::Issued);
    REQUIRE(effect_commands(
                env,
                kEffAdjustChurchState,
                realm(),
                std::array{word_from_int(0), word_from_fixed(pat::core::Fixed64::from_ratio(325, 100))},
                commands) == EffectStatus::Issued);
    CHECK(std::get<cmd::AdjustChurchState>(commands.back().payload).delta_x100 == 325);
    REQUIRE(effect_commands(env,
                            kEffSetChurchPolicy,
                            realm(),
                            std::array{word_from_int(0), word_from_int(scene.religion.policy_lock_months)},
                            commands) == EffectStatus::Issued);
    REQUIRE(effect_commands(env,
                            kEffAddFaithShare,
                            province(scene),
                            std::array{word_from_int(1), word_from_int(50)},
                            commands) == EffectStatus::Issued);
    CHECK(std::get<cmd::AdjustFaithShare>(commands.back().payload).faith == 2);
    CHECK(scene.world.compute_hash() == before);
    auto saved = deserialize_save(serialize_save(scene.world, commands), &scene.religion);
    REQUIRE(saved);
    CHECK(saved.value().pending_internal == commands);
    auto restored = std::move(saved.value().world);
    CommandLog restored_log;
    CHECK(
        process_commands(
            restored, saved.value().pending_internal, CommandSource::Internal, restored_log, scene.content())
            .rejected == 0);
    apply_religion_commands(scene, commands);
    CHECK(restored.compute_hash() == scene.world.compute_hash());
    const auto after = scene.world.dynasty_faith(scene.houses[1]);
    CHECK(after.stance == rel::FaithStance::Schism);
    CHECK(after.pending_target == 0);
    CHECK(after.favor_x100 == favor + 500);
    CHECK(scene.world.dynasties().honor[scene.houses[1].index()] == honor);
    CHECK(scene.world.treasury(economy::AccountRef::of(scene.houses[1])) == treasury);
    CHECK(scene.world.religion().church.authority_x100 == authority + 325);
    CHECK(scene.world.religion().church.policy == rel::ChurchPolicy::Tolerance);
    CHECK(scene.world.religion().church.policy_locked_until ==
          date_plus_months(scene.world.today(), scene.religion.policy_lock_months));
    const auto shares = scene.world.province_faith(scene.provinces[1]);
    CHECK(shares.share_pm[0] == 550);
    CHECK(shares.share_pm[1] == 450);
    commands.clear();
    REQUIRE(
        effect_commands(
            environment(scene), kEffSetFaithStance, house(scene), std::array{word_from_int(0)}, commands) ==
        EffectStatus::Issued);
    apply_religion_commands(scene, commands);
    CHECK(scene.world.dynasty_faith(scene.houses[1]).stance == rel::FaithStance::Support);
}

TEST_CASE("event religion effects: council lifecycle and support use ordinary state validation") {
    Scene scene;
    auto env = environment(scene);
    std::vector<Command> commands;
    CHECK(effect_commands(env, kEffOpenChurchCouncil, realm(), std::array{word_from_int(1)}, commands) ==
          EffectStatus::BadArgument);
    CHECK(effect_commands(env, kEffAddCouncilSupport, realm(), std::array{word_from_int(5)}, commands) ==
          EffectStatus::BadArgument);
    CHECK(commands.empty());
    prepare_council(scene);
    REQUIRE(effect_commands(env, kEffOpenChurchCouncil, realm(), std::array{word_from_int(1)}, commands) ==
            EffectStatus::Issued);
    CHECK(std::get<cmd::AdvanceChurchHead>(commands.front().payload).stage ==
          cmd::AdvanceChurchHead::kConvene);
    apply_religion_commands(scene, commands);
    CHECK(scene.world.religion().church.council_stage == rel::CouncilStage::Convened);
    commands.clear();
    REQUIRE(effect_commands(env, kEffAddCouncilSupport, realm(), std::array{word_from_int(5)}, commands) ==
            EffectStatus::Issued);
    const auto& support = std::get<cmd::AdjustChurchState>(commands.front().payload);
    CHECK(support.kind == cmd::AdjustChurchState::kDelta);
    CHECK(support.field == cmd::AdjustChurchState::kCouncilSupport);
    CHECK(support.delta_x100 == 500);
    apply_religion_commands(scene, commands);
    CHECK(scene.world.religion().church.council_support_x100 == 500);
    commands.clear();
    CHECK(effect_commands(env, kEffAddCouncilSupport, realm(), std::array{word_from_int(-6)}, commands) ==
          EffectStatus::BadArgument);
    REQUIRE(effect_commands(env, kEffSetChurchHead, realm(), std::array{word_from_int(2)}, commands) ==
            EffectStatus::Issued);
    const auto& head = std::get<cmd::AdvanceChurchHead>(commands.front().payload);
    CHECK(head.stage == cmd::AdvanceChurchHead::kSetHead);
    CHECK(head.outcome == static_cast<std::uint8_t>(rel::CouncilOutcome::EventSet));
    apply_religion_commands(scene, commands);
    CHECK(scene.world.religion().church.head_form == rel::HeadForm::Synod);
    CHECK(scene.world.religion().church.council_stage == rel::CouncilStage::None);
    CHECK(scene.world.religion().church.council_support_x100 == 0);
}

TEST_CASE("event religion effects: malformed arguments, disabled worlds and wrong scopes leave no commands") {
    Scene scene;
    const auto env = environment(scene);
    const auto before = scene.world.compute_hash();
    std::vector<Command> commands;
    for (std::uint16_t code = 2490; code <= 2497; ++code) {
        CHECK(effect_commands(env, code, {}, {}, commands) == EffectStatus::BadScope);
        CHECK(effect_commands({}, code, realm(), {}, commands) == EffectStatus::BadScope);
        World disabled(scene.world.today(), 7);
        CHECK(effect_commands(environment(disabled, scene.religion), code, realm(), {}, commands) ==
              EffectStatus::BadScope);
    }
    CHECK_FALSE(religion_effect_commands(env, 2498, realm(), {}, commands).has_value());
    CHECK(effect_commands(env,
                          kEffSetChurchHead,
                          Scope::make(ScopeKind::Realm, 1),
                          std::array{word_from_int(0)},
                          commands) == EffectStatus::BadScope);
    CHECK(effect_commands(env,
                          kEffAddChurchFavor,
                          Scope::make(ScopeKind::Dynasty, 999),
                          std::array{word_from_int(1)},
                          commands) == EffectStatus::BadScope);
    for (const auto bad : {word_from_int(-1), word_from_int(2), Word{1}})
        CHECK(effect_commands(env, kEffSetFaithStance, house(scene), std::array{bad}, commands) ==
              EffectStatus::BadArgument);
    for (const auto bad : {word_from_int(-1), word_from_int(3), Word{1}})
        CHECK(effect_commands(env, kEffSetChurchHead, realm(), std::array{bad}, commands) ==
              EffectStatus::BadArgument);
    CHECK(effect_commands(env, kEffSetFaithStance, house(scene), std::array{word_from_int(0)}, commands) ==
          EffectStatus::BadArgument);
    CHECK(effect_commands(env, kEffAddChurchFavor, house(scene), {}, commands) == EffectStatus::BadArgument);
    CHECK(effect_commands(env, kEffAddChurchFavor, house(scene), std::array{word_from_int(101)}, commands) ==
          EffectStatus::BadArgument);
    CHECK(
        effect_commands(
            env, kEffAdjustChurchState, realm(), std::array{word_from_int(4), word_from_int(1)}, commands) ==
        EffectStatus::BadArgument);
    CHECK(effect_commands(
              env, kEffSetChurchPolicy, realm(), std::array{word_from_int(0), word_from_int(1)}, commands) ==
          EffectStatus::BadArgument);
    CHECK(effect_commands(env,
                          kEffSetChurchPolicy,
                          realm(),
                          std::array{word_from_int(3), word_from_int(scene.religion.policy_lock_months)},
                          commands) == EffectStatus::BadArgument);
    for (const auto bad : {word_from_int(-1001), word_from_int(1001), Word{1}})
        CHECK(effect_commands(
                  env, kEffAddFaithShare, province(scene), std::array{word_from_int(1), bad}, commands) ==
              EffectStatus::BadArgument);
    CHECK(effect_commands(env,
                          kEffAddFaithShare,
                          province(scene),
                          std::array{word_from_int(2), word_from_int(1)},
                          commands) == EffectStatus::BadArgument);
    CHECK(effect_commands(env, kEffOpenChurchCouncil, realm(), std::array{word_from_int(0)}, commands) ==
          EffectStatus::BadArgument);
    CHECK(effect_commands(env, kEffAddCouncilSupport, realm(), std::array{Word{1}}, commands) ==
          EffectStatus::BadArgument);
    CHECK(effect_commands(env,
                          kEffAddCouncilSupport,
                          realm(),
                          std::array{word_from_int(std::numeric_limits<std::int32_t>::max())},
                          commands) == EffectStatus::BadArgument);
    CHECK(commands.empty());
    CHECK(scene.world.compute_hash() == before);
}

TEST_CASE("event religion effects: real replay regenerates all eight internal commands") {
    Scene scene;
    prepare_council(scene);
    const auto make_simulation = [&] {
        SimulationConfig config;
        config.religion_rules = std::make_shared<const rel::ReligionRules>(scene.religion);
        Simulation sim(scene.world, config);
        sim.add_system(std::make_unique<ReligionEventSystem>());
        return sim;
    };
    auto sim = make_simulation();
    ReplayRecorder recorder(7, 735, scene.world.today(), 1);
    for (int tick = 0; tick < 4; ++tick) {
        const auto& report = sim.tick();
        CHECK(report.internal_commands.rejected == 0);
        recorder.after_tick(sim);
    }
    REQUIRE(sim.command_log().size() == 8);
    for (const auto& logged : sim.command_log().entries()) {
        CHECK(logged.source == CommandSource::Internal);
        CHECK(logged.accepted());
    }
    CHECK(sim.world().religion().church.head_form == rel::HeadForm::Synod);
    CHECK(sim.world().religion().meta.councils == 1);
    const auto serialized = serialize_replay(recorder.finish(sim));
    const auto replay = deserialize_replay(serialized);
    REQUIRE(replay);
    CHECK(replay.value().commands.empty());
    auto replayed = make_simulation();
    const auto result = play_replay(replayed, replay.value());
    INFO(result.error);
    REQUIRE(result.ok);
    CHECK(replayed.world().compute_hash() == sim.world().compute_hash());
    CHECK(replayed.command_log() == sim.command_log());
}
