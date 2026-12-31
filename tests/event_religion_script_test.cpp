#include "pat/sim/calendar.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/religion_effects.hpp"
#include "pat/sim/events/world_host.hpp"

#include <doctest/doctest.h>

#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "event_compile_fixture.hpp"
#include "lint.hpp"
#include "religion_ai_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::events;
using pat::test::religion_ai::Scene;
namespace rel = pat::sim::religion;

constexpr auto kReligionStory = R"(
    event "t.religion_realm" {
        scope = realm type = hidden category = general review = reviewed on = on_game_start
        trigger {
            church_authority >= 0 church_unity >= 0 church_dependence <= 100
            church_policy = 1 church_agenda = 1 church_head_form = 1 church_council_stage = 0
            church_conflict >= 0
            emperor_church_consent = { form = patriarch value >= 0 }
        }
        immediate {
            adjust_church_state = { field = authority delta = 3 }
            set_church_policy = { level = tolerance lock_months = 24 }
            open_church_council = patriarch
        }
    }
    event "t.religion_dynasty" {
        scope = dynasty type = hidden category = general review = reviewed on = on_faith_changed
        trigger {
            faith_stance = 1 has_faith = orthodox church_favor >= 0
            in_faith_transition = no faith_cooldown_months = 0 is_old_believer = no
        }
        immediate { set_faith_stance = schism add_church_favor = 5 }
    }
    event "t.religion_province" {
        scope = province type = hidden category = general review = reviewed on = on_faith_share_threshold
        trigger {
            faith_share = { faith = orthodox value >= 500 }
            dominant_faith = orthodox persecuted_share >= 0
            religious_conflict = { group = peasants value >= -100 }
        }
        immediate { add_faith_share = { faith = old_believers delta_pm = 50 } }
    }
    event "t.religion_character" {
        scope = character type = hidden category = general review = reviewed on = monthly_pulse
        trigger { has_faith = orthodox is_old_believer = no church_blessing >= 0 }
        immediate { dynasty { add_church_favor = 5 } }
    }
    event "t.religion_support" {
        scope = realm type = hidden category = general review = reviewed on = on_church_council
        trigger { church_council_stage = 1 }
        immediate { add_council_support = 5 }
    }
    event "t.religion_head" {
        scope = realm type = hidden category = general review = reviewed on = on_church_state_changed
        immediate { set_church_head = synod }
    }
)";

DispatchConfig configuration(const Scene& scene) {
    DispatchConfig config;
    config.religion = std::make_shared<const rel::ReligionRules>(scene.religion);
    return config;
}
std::shared_ptr<const EventSet> compile(const Catalog& catalog) {
    auto built =
        pat::event_fixture::compile_event_files({{"events/religion_story.pd", kReligionStory}}, {}, catalog);
    INFO(built.all_errors());
    REQUIRE(built.ok());
    return std::make_shared<const EventSet>(std::move(*built.set));
}
void apply_script_commands(Scene& scene, std::span<const Command> commands) {
    CommandLog log;
    const auto stats = process_commands(scene.world, commands, CommandSource::Internal, log, scene.content());
    REQUIRE(stats.rejected == 0);
    REQUIRE(stats.applied == commands.size());
}
void execute(Scene& scene, const Catalog& catalog, const EventSet& set, const char* id, Scope scope) {
    const auto* def = set.find(event_key(id));
    REQUIRE(def != nullptr);
    const auto config = configuration(scene);
    WorldVmHost host(scene.world, catalog, config.trigger_env(scene.world));
    Vm vm;
    RunOptions options;
    options.root = scope;
    if (def->trigger)
        REQUIRE(vm.run(*def->trigger, host, options).truthy());
    REQUIRE(def->immediate.has_value());
    options.kind = Kind::Effect;
    const auto result = vm.run(*def->immediate, host, options);
    REQUIRE(result.ok);
    EffectEnv env;
    env.triggers = config.trigger_env(scene.world);
    std::vector<Command> commands;
    std::vector<EffectIssue> issues;
    REQUIRE(effects_to_commands(env, result.commands, commands, &issues) > 0);
    REQUIRE(issues.empty());
    apply_script_commands(scene, commands);
}
}  // namespace

TEST_CASE("event religion script: real scripts on all four scopes pass contentlint") {
    auto source = pat::court_fixture::shipped_source(false);
    source.add("events/religion_story.pd", std::string("format_version = 1\n") + kReligionStory);
    for (const char* path :
         {"loc/ru/events/tooltip_religion.pd", "loc/ru/religion.pd", "loc/ru/events/tooltip_option.pd"})
        source.add(path, pat::court_fixture::shipped_text(path));
    const pat::data::ContentSource* roots[]{&source};
    pat::contentlint::Options options;
    options.run_rules = false;
    options.check_unused = false;
    options.strict = true;
    const auto report = pat::contentlint::lint(roots, {}, options);
    for (const auto& finding : report.findings)
        INFO(finding.format_text());
    CHECK(report.exit_code() == 0);
    const auto set = compile(Catalog::standard());
    CHECK(set->events.size() == 6);
}

TEST_CASE("event religion script: realm dispatch queues church policy, metrics and a real council") {
    Scene scene;
    // Jan 1 also pulses the first character's separate test story. Keep this
    // realm-only case on a day without any of the fixture heads' monthly slots.
    scene.advance_to(pat::test::religion_ai::kStart + 3);
    for (const auto head : scene.heads)
        REQUIRE_FALSE(is_monthly_slot(head.value(), scene.world.today()));
    auto church = scene.world.religion().church;
    church.council_ready = scene.world.today();
    church.council_pressure_x100 = scene.religion.council_threshold * 100;
    REQUIRE(scene.world.set_church_state(church));
    const auto authority = church.authority_x100;
    const auto catalog = Catalog::standard();
    const auto set = compile(catalog);
    Dispatcher dispatcher(set, catalog, configuration(scene));
    dispatcher.rebaseline(scene.world);
    dispatcher.run(scene.world, {});
    REQUIRE(dispatcher.launches().size() == 1);
    REQUIRE(dispatcher.commands().size() == 3);
    CHECK(scene.world.religion().church.council_stage == rel::CouncilStage::None);
    CHECK(std::holds_alternative<cmd::AdjustChurchState>(dispatcher.commands()[0].payload));
    CHECK(std::holds_alternative<cmd::SetChurchPolicy>(dispatcher.commands()[1].payload));
    CHECK(std::get<cmd::AdvanceChurchHead>(dispatcher.commands()[2].payload).stage ==
          cmd::AdvanceChurchHead::kConvene);
    (void)scene.world.advance_day();
    apply_script_commands(scene, dispatcher.commands());
    CHECK(scene.world.religion().church.authority_x100 == authority + 300);
    CHECK(scene.world.religion().church.policy == rel::ChurchPolicy::Tolerance);
    CHECK(scene.world.religion().church.council_stage == rel::CouncilStage::Convened);
    execute(scene, catalog, *set, "t.religion_support", Scope::make(ScopeKind::Realm, 0));
    CHECK(scene.world.religion().church.council_support_x100 == 500);
    execute(scene, catalog, *set, "t.religion_head", Scope::make(ScopeKind::Realm, 0));
    CHECK(scene.world.religion().church.head_form == rel::HeadForm::Synod);
    CHECK(scene.world.religion().church.council_stage == rel::CouncilStage::None);
}

TEST_CASE("event religion script: dynasty, province and character programs apply real religious changes") {
    Scene scene;
    const auto catalog = Catalog::standard();
    const auto set = compile(catalog);
    execute(
        scene, catalog, *set, "t.religion_dynasty", Scope::make(ScopeKind::Dynasty, scene.houses[1].value()));
    CHECK(scene.world.dynasty_faith(scene.houses[1]).stance == rel::FaithStance::Schism);
    CHECK(scene.world.dynasty_faith(scene.houses[1]).favor_x100 == 2500);
    execute(scene,
            catalog,
            *set,
            "t.religion_province",
            Scope::make(ScopeKind::Province, scene.provinces[1].value()));
    const auto shares = scene.world.province_faith(scene.provinces[1]);
    CHECK(shares.share_pm[0] == 550);
    CHECK(shares.share_pm[1] == 450);
    execute(scene,
            catalog,
            *set,
            "t.religion_character",
            Scope::make(ScopeKind::Character, scene.heads[2].value()));
    CHECK(scene.world.dynasty_faith(scene.houses[2]).favor_x100 == 5500);
}
