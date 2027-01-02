#include "pat/game/event_option_view.hpp"
#include "pat/sim/events/dispatch.hpp"

#include <doctest/doctest.h>

#include <string_view>
#include <utility>

#include "event_compile_fixture.hpp"
#include "religion_ai_fixture.hpp"
#include "ui_loc_fixture.hpp"

namespace {
using namespace pat::sim;
namespace ev = pat::sim::events;
namespace rel = pat::sim::religion;
using pat::test::religion_ai::Scene;

constexpr auto kOptions = R"(
    event "t.religion_option_dynasty" {
        scope = dynasty type = personal category = general on = on_faith_changed single_option = yes
        option "change" { effect { set_faith_stance = schism add_church_favor = 5 } }
    }
    event "t.religion_option_province" {
        scope = province type = personal category = general on = on_faith_share_threshold single_option = yes
        option "share" { effect { add_faith_share = { faith = old_believers delta_pm = 50 } } }
    }
    event "t.religion_option_realm" {
        scope = realm type = personal category = general on = on_game_start
        option "head" { effect { set_church_head = patriarch } }
        option "policy" { effect {
            set_church_policy = { level = tolerance lock_months = 24 }
            adjust_church_state = { field = authority delta = 3 }
        } }
        option "council" { effect { open_church_council = patriarch } }
    }
    event "t.religion_option_support" {
        scope = realm type = personal category = general on = on_church_council single_option = yes
        option "support" { effect { add_council_support = 5 } }
    }
    event "t.religion_option_character" {
        scope = character type = personal category = general on = monthly_pulse single_option = yes
        option "faith" { trigger { has_faith = old_believers } neutral = yes }
    }
)";

ev::EventSet compile(const ev::Catalog& catalog) {
    auto built =
        pat::event_fixture::compile_event_files({{"events/religion_options.pd", kOptions}}, {}, catalog);
    INFO(built.all_errors());
    REQUIRE(built.ok());
    return std::move(*built.set);
}
ev::Instance instance(const char* id, ev::ScopeKind kind, std::uint32_t scope_id = 0) {
    ev::Instance row;
    row.event_key = ev::event_key(id);
    row.recipient = DynastyId(1);
    row.scope = ev::Scope::make(kind, scope_id);
    return row;
}
ev::TriggerEnv environment(const Scene& scene) {
    ev::TriggerEnv env;
    env.world = &scene.world;
    env.religion = &scene.religion;
    return env;
}
void translated(std::string_view text, std::string_view label, std::string_view raw) {
    CHECK(text.find(label) != std::string_view::npos);
    CHECK(text.find(raw) == std::string_view::npos);
    CHECK(text.find("[[") == std::string_view::npos);
}
}  // namespace

TEST_CASE("event religion tooltip: actual consequences translate stance, faith, policy and church form") {
    Scene scene;
    auto church = scene.world.religion().church;
    church.council_ready = scene.world.today();
    church.council_pressure_x100 = scene.religion.council_threshold * 100;
    REQUIRE(scene.world.set_church_state(church));
    const auto catalog = ev::Catalog::standard();
    const auto set = compile(catalog);
    const auto env = environment(scene);
    const auto& loc = pat::test::ui_localizer();
    const auto before = scene.world.compute_hash();
    const auto dynasty = pat::game::explain_option(
        loc,
        env,
        catalog,
        set,
        instance("t.religion_option_dynasty", ev::ScopeKind::Dynasty, scene.houses[1].value()),
        0);
    const auto province = pat::game::explain_option(
        loc,
        env,
        catalog,
        set,
        instance("t.religion_option_province", ev::ScopeKind::Province, scene.provinces[1].value()),
        0);
    const auto realm = instance("t.religion_option_realm", ev::ScopeKind::Realm);
    const auto head = pat::game::explain_option(loc, env, catalog, set, realm, 0);
    const auto policy = pat::game::explain_option(loc, env, catalog, set, realm, 1);
    const auto council = pat::game::explain_option(loc, env, catalog, set, realm, 2);
    REQUIRE(dynasty);
    REQUIRE(province);
    REQUIRE(head);
    REQUIRE(policy);
    REQUIRE(council);
    REQUIRE(dynasty->consequences.terms.size() == 2);
    REQUIRE(province->consequences.terms.size() == 1);
    REQUIRE(head->consequences.terms.size() == 1);
    REQUIRE(policy->consequences.terms.size() == 2);
    REQUIRE(council->consequences.terms.size() == 1);
    translated(dynasty->consequences.terms[0].label, loc.format("rel.stance.schism"), "schism");
    translated(province->consequences.terms[0].label, loc.format("rel.faith.old_believers"), "old_believers");
    translated(head->consequences.terms[0].label, loc.format("rel.head.patriarch"), "patriarch");
    translated(policy->consequences.terms[0].label, loc.format("rel.policy.tolerance"), "tolerance");
    translated(policy->consequences.terms[1].label, "авторитет", "authority");
    CHECK(policy->consequences.terms[1].label.find("государя") == std::string::npos);
    translated(council->consequences.terms[0].label, loc.format("rel.head.patriarch"), "patriarch");
    CHECK(scene.world.compute_hash() == before);
}

TEST_CASE("event religion tooltip: council support and failed character faith requirements are localized") {
    Scene scene;
    auto church = scene.world.religion().church;
    church.council_stage = rel::CouncilStage::Convened;
    church.council_form = rel::HeadForm::Patriarch;
    church.council_opened = scene.world.today();
    church.council_due = scene.world.today() + scene.religion.council_duration_days;
    REQUIRE(scene.world.set_church_state(church));
    const auto catalog = ev::Catalog::standard();
    const auto set = compile(catalog);
    const auto env = environment(scene);
    const auto& loc = pat::test::ui_localizer();
    const auto support = pat::game::explain_option(
        loc, env, catalog, set, instance("t.religion_option_support", ev::ScopeKind::Realm), 0);
    REQUIRE(support);
    REQUIRE(support->consequences.terms.size() == 1);
    CHECK(support->consequences.terms[0].label == "Поддержка Собора изменится на 5");
    const auto character = pat::game::explain_option(
        loc,
        env,
        catalog,
        set,
        instance("t.religion_option_character", ev::ScopeKind::Character, scene.heads[2].value()),
        0);
    REQUIRE(character);
    CHECK_FALSE(character->available);
    translated(character->unavailable_reason, loc.format("rel.faith.old_believers"), "old_believers");
}
