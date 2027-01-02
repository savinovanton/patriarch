#include "pat/sim/events/religion_triggers.hpp"
#include "pat/sim/events/world_host.hpp"
#include "pat/sim/religion/church.hpp"
#include "pat/sim/religion/council.hpp"
#include "pat/sim/religion/economy.hpp"
#include "pat/sim/religion/favor.hpp"
#include "pat/sim/religion/shares.hpp"

#include <doctest/doctest.h>

#include <array>
#include <format>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "event_compile_fixture.hpp"
#include "religion_ai_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::events;
namespace rel = pat::sim::religion;
using pat::test::religion_ai::Scene;

Scope house(DynastyId id) {
    return Scope::make(ScopeKind::Dynasty, id.value());
}
Scope person(CharacterId id) {
    return Scope::make(ScopeKind::Character, id.value());
}
Scope province(ProvinceId id) {
    return Scope::make(ScopeKind::Province, id.value());
}
Scope realm() {
    return Scope::make(ScopeKind::Realm, 0);
}
TriggerEnv environment(const Scene& scene) {
    TriggerEnv env;
    env.world = &scene.world;
    env.religion = &scene.religion;
    return env;
}
Word read(const TriggerEnv& env, Scope scope, std::uint16_t code, std::span<const Word> args = {}) {
    const auto value = eval_religion(env, scope, code, args);
    REQUIRE(value);
    REQUIRE(value->has_data);
    return value->value;
}
Word points(std::int32_t hundredths) {
    return word_from_fixed(pat::core::Fixed64::from_ratio(hundredths, 100));
}
}  // namespace

TEST_CASE("event religion: catalog covers 1400 through 1419 with compilable scoped examples") {
    const auto catalog = Catalog::standard();
    std::array<bool, 20> found{};
    for (const auto& entry : catalog.entries()) {
        if (entry.code < 1400 || entry.code > 1419)
            continue;
        REQUIRE((entry.space == NameSpace::Value || entry.space == NameSpace::Predicate));
        CHECK_FALSE(found[entry.code - 1400]);
        found[entry.code - 1400] = true;
        CHECK(entry.stub.empty());
        const auto kind = scope_allowed(entry.from, ScopeKind::Dynasty)     ? ScopeKind::Dynasty
                          : scope_allowed(entry.from, ScopeKind::Character) ? ScopeKind::Character
                          : scope_allowed(entry.from, ScopeKind::Province)  ? ScopeKind::Province
                                                                            : ScopeKind::Realm;
        const auto on = kind == ScopeKind::Dynasty     ? "on_bankruptcy"
                        : kind == ScopeKind::Character ? "on_birth"
                        : kind == ScopeKind::Province  ? "on_riot"
                                                       : "on_game_start";
        const auto text = std::format(
            "event \"t.religion\" {{ scope = {} type = hidden category = general on = {} trigger {{ {} }} }}",
            scope_kind_name(kind),
            on,
            entry.example);
        const auto compiled =
            pat::event_fixture::compile_event_files({{"events/religion_example.pd", text}}, {}, catalog);
        INFO(compiled.all_errors());
        CHECK(compiled.ok());
    }
    for (const auto present : found)
        CHECK(present);
    for (std::uint16_t code = 1420; code <= 1429; ++code) {
        CHECK_FALSE(catalog.find_code(NameSpace::Value, code));
        CHECK_FALSE(catalog.find_code(NameSpace::Predicate, code));
    }
    CHECK(event_faith_argument().enum_values == std::vector<std::string>{"orthodox", "old_believers"});
    CHECK(event_church_form_argument().enum_values ==
          std::vector<std::string>{"locum", "patriarch", "synod"});
    for (const auto condition : {"church_favor >= 1",
                                 "has_faith = unknown_faith",
                                 "religious_conflict = { group = unknown_group value >= 1 }"}) {
        const auto text = std::format("event \"t.bad_religion\" {{ scope = province type = hidden category = "
                                      "general on = on_riot trigger {{ {} }} }}",
                                      condition);
        CHECK_FALSE(
            pat::event_fixture::compile_event_files({{"events/bad_religion.pd", text}}, {}, catalog).ok());
    }
}

TEST_CASE("event religion: house and character values use current public house faith") {
    Scene scene;
    auto env = environment(scene);
    auto row = scene.world.dynasty_faith(scene.houses[1]);
    row.favor_x100 = 2375;
    row.cooldown_until = date_plus_months(scene.world.today(), 12) + 1;
    row.pending_target = static_cast<std::uint8_t>(rel::FaithStance::Schism);
    row.pending_since = scene.world.today();
    row.pending_due = date_plus_months(scene.world.today(), 6);
    REQUIRE(scene.world.set_dynasty_faith(row));
    CHECK(read(env, house(scene.houses[1]), kValFaithStance) == word_from_int(1));
    CHECK(read(env, house(scene.houses[1]), kValChurchFavor) == points(2375));
    CHECK(read(env, house(scene.houses[1]), kTrigInFaithTransition) == 1);
    CHECK(read(env, house(scene.houses[1]), kValFaithCooldownMonths) == word_from_int(13));
    for (const auto scope : {house(scene.houses[1]), person(scene.heads[1])}) {
        CHECK(read(env, scope, kTrigHasFaith, std::array{word_from_int(0)}) == 1);
        CHECK(read(env, scope, kTrigHasFaith, std::array{word_from_int(1)}) == 0);
        CHECK(read(env, scope, kTrigIsOldBeliever) == 0);
    }
    CHECK(read(env, person(scene.heads[1]), kValChurchBlessing) ==
          word_from_int(rel::church_blessing(scene.world, scene.religion, scene.houses[1])));
    rel::clear_pending_stance(row);
    row.faith = 2;
    row.stance = rel::FaithStance::Schism;
    row.cooldown_until = scene.world.today();
    REQUIRE(scene.world.set_dynasty_faith(row));
    CHECK(read(env, house(scene.houses[1]), kValFaithCooldownMonths) == 0);
    CHECK(read(env, house(scene.houses[1]), kTrigInFaithTransition) == 0);
    CHECK(read(env, person(scene.heads[1]), kTrigIsOldBeliever) == 1);
    CHECK(read(env, person(scene.heads[1]), kValChurchBlessing) == 0);
    CHECK(read(env, house(scene.houses[1]), kValFaithStance) == word_from_int(2));
}

TEST_CASE("event religion: province shares, dominance and group conflict use authoritative helpers") {
    Scene scene;
    const auto env = environment(scene);
    const auto scope = province(scene.provinces[0]);
    CHECK(read(env, scope, kValFaithShare, std::array{word_from_int(0)}) == word_from_int(600));
    CHECK(read(env, scope, kValFaithShare, std::array{word_from_int(1)}) == word_from_int(400));
    CHECK(read(env, scope, kValPersecutedShare) == word_from_int(400));
    CHECK(read(env, scope, kTrigDominantFaith, std::array{word_from_int(0)}) == 1);
    CHECK(read(env, scope, kTrigDominantFaith, std::array{word_from_int(1)}) == 0);
    for (std::int32_t group = 0; group < static_cast<std::int32_t>(economy::kGroupCount); ++group)
        CHECK(read(env, scope, kValReligiousConflict, std::array{word_from_int(group)}) ==
              word_from_fixed32(
                  rel::religion_effects(
                      scene.world, scene.religion, scene.provinces[0], static_cast<economy::Group>(group))
                      .conflict));
    auto shares = scene.world.province_faith(scene.provinces[0]);
    shares.share_pm = {500, 500, 0, 0};
    REQUIRE(scene.world.set_province_faith(shares));
    CHECK(read(env, scope, kTrigDominantFaith, std::array{word_from_int(0)}) == 0);
    CHECK(read(env, scope, kTrigDominantFaith, std::array{word_from_int(1)}) == 0);
    shares.share_pm = {400, 600, 0, 0};
    REQUIRE(scene.world.set_province_faith(shares));
    CHECK(read(env, scope, kTrigDominantFaith, std::array{word_from_int(1)}) == 1);
    shares.share_pm = {1000, 0, 0, 0};
    REQUIRE(scene.world.set_province_faith(shares));
    CHECK(read(env, scope, kValFaithShare, std::array{word_from_int(1)}) == 0);
}

TEST_CASE("event religion: realm metrics preserve fractions and share canonical conflict and consent") {
    Scene scene;
    const auto env = environment(scene);
    auto church = scene.world.religion().church;
    church.authority_x100 = 6175;
    church.unity_x100 = 4825;
    church.dependence_x100 = 7325;
    church.veto_heat_x100 = 100;
    REQUIRE(scene.world.set_church_state(church));
    CHECK(read(env, realm(), kValChurchAuthority) == points(6175));
    CHECK(read(env, realm(), kValChurchUnity) == points(4825));
    CHECK(read(env, realm(), kValChurchDependence) == points(7325));
    CHECK(read(env, realm(), kValChurchPolicy) == word_from_int(static_cast<std::int32_t>(church.policy)));
    CHECK(read(env, realm(), kValChurchAgenda) == word_from_int(static_cast<std::int32_t>(church.agenda)));
    CHECK(read(env, realm(), kValChurchHeadForm) ==
          word_from_int(static_cast<std::int32_t>(church.head_form)));
    CHECK(read(env, realm(), kValChurchCouncilStage) ==
          word_from_int(static_cast<std::int32_t>(church.council_stage)));
    CHECK(read(env, realm(), kValChurchConflict) ==
          points(rel::church_conflict_x100(church, scene.religion, scene.world.religion().meta.ob_avg_pm)));
    for (std::int32_t form = 0; form < 3; ++form)
        CHECK(read(env, realm(), kValEmperorChurchConsent, std::array{word_from_int(form)}) ==
              word_from_int(rel::emperor_church_consent_pm(
                  scene.world, static_cast<rel::HeadForm>(form + 1), scene.religion)));
}

TEST_CASE("event religion: invalid arguments, wrong scopes, missing rules and disabled worlds have no data") {
    Scene scene;
    // A stored metric remains readable without rules, including a nonzero fraction.
    auto church = scene.world.religion().church;
    church.authority_x100 = 1234;
    REQUIRE(scene.world.set_church_state(church));
    auto env = environment(scene);
    const auto catalog = Catalog::standard();
    for (const auto& entry : catalog.entries()) {
        if (entry.code < 1400 || entry.code > 1419)
            continue;
        const std::vector<Word> args(entry.args.size(), 0);
        for (const auto scope :
             {house(scene.houses[0]), person(scene.heads[0]), province(scene.provinces[0]), realm()})
            if (!scope_allowed(entry.from, scope.kind))
                CHECK_FALSE(eval_religion(env, scope, entry.code, args)->has_data);
        if (!entry.args.empty()) {
            CHECK_FALSE(eval_religion(env, realm(), entry.code, {})->has_data);
            for (const auto bad : {Word{1}, word_from_int(-1), std::numeric_limits<Word>::max()}) {
                const auto kind = scope_allowed(entry.from, ScopeKind::Dynasty) ? house(scene.houses[0])
                                  : scope_allowed(entry.from, ScopeKind::Province)
                                      ? province(scene.provinces[0])
                                      : realm();
                CHECK_FALSE(eval_religion(env, kind, entry.code, std::array{bad})->has_data);
            }
        }
        CHECK_FALSE(eval_religion(env, Scope{}, entry.code, args)->has_data);
        CHECK_FALSE(eval_religion({}, realm(), entry.code, args)->has_data);
        const std::array<Word, 2> extra{0, 0};
        CHECK_FALSE(eval_religion(env, realm(), entry.code, extra)->has_data);
    }
    for (const auto bad : {word_from_int(-1), word_from_int(2), Word{1}, std::numeric_limits<Word>::max()})
        CHECK_FALSE(eval_religion(env, house(scene.houses[0]), kTrigHasFaith, std::array{bad})->has_data);
    CHECK_FALSE(
        eval_religion(env, realm(), kValEmperorChurchConsent, std::array{word_from_int(3)})->has_data);
    CHECK_FALSE(
        eval_religion(env, province(scene.provinces[0]), kValReligiousConflict, std::array{word_from_int(6)})
            ->has_data);
    CHECK_FALSE(eval_religion(env, house(DynastyId(999)), kValChurchFavor, {})->has_data);
    CHECK_FALSE(eval_religion(env, person(CharacterId(999)), kTrigIsOldBeliever, {})->has_data);
    CHECK_FALSE(eval_religion(env, province(ProvinceId(999)), kValPersecutedShare, {})->has_data);
    CHECK_FALSE(eval_religion(env, Scope::make(ScopeKind::Realm, 1), kValChurchUnity, {})->has_data);
    env.religion = nullptr;
    CHECK_FALSE(eval_religion(env, realm(), kValChurchConflict, {})->has_data);
    CHECK_FALSE(
        eval_religion(env, realm(), kValEmperorChurchConsent, std::array{word_from_int(1)})->has_data);
    CHECK_FALSE(eval_religion(env, person(scene.heads[0]), kValChurchBlessing, {})->has_data);
    CHECK_FALSE(
        eval_religion(env, province(scene.provinces[0]), kTrigDominantFaith, std::array{Word{0}})->has_data);
    CHECK_FALSE(eval_religion(env, province(scene.provinces[0]), kValReligiousConflict, std::array{Word{0}})
                    ->has_data);
    CHECK(read(env, realm(), kValChurchAuthority) ==
          word_from_fixed(pat::core::Fixed64::from_ratio(church.authority_x100, 100)));
    World disabled(scene.world.today(), 7);
    env.world = &disabled;
    for (std::uint16_t code = 1400; code <= 1419; ++code) {
        const auto value = eval_religion(env, realm(), code, {});
        REQUIRE(value);
        CHECK_FALSE(value->has_data);
        CHECK(value->value == 0);
    }
    CHECK_FALSE(eval_religion(env, realm(), 1399, {}));
    CHECK_FALSE(eval_religion(env, realm(), 1420, {}));
}

TEST_CASE("event religion: M1 faith keys resolve installed IDs and fail closed for absent keys") {
    auto rules = rel::ReligionRules::defaults();
    std::swap(rules.faiths[0].key, rules.faiths[1].key);
    World world(Date::from_ymd(1704, 1, 1), 7);
    REQUIRE(world.enable_dynasty_mode());
    REQUIRE(world.enable_religion(rules));
    CHECK(event_faith_id(world, word_from_int(0)) == 2);
    CHECK(event_faith_id(world, word_from_int(1)) == 1);
    rules.faiths[1].key = "other_faith";
    World missing(Date::from_ymd(1704, 1, 1), 7);
    REQUIRE(missing.enable_dynasty_mode());
    REQUIRE(missing.enable_religion(rules));
    CHECK_FALSE(event_faith_id(missing, word_from_int(0)));
}

TEST_CASE("event religion: compiled province conditions reach the VM host without changing world state") {
    Scene scene;
    const auto catalog = Catalog::standard();
    const auto compiled =
        pat::event_fixture::compile_event_files({{"events/religion.pd", R"(event "t.religion" {
        scope = province type = hidden category = general on = on_riot
        trigger {
            faith_share = { faith = orthodox value = 600 }
            dominant_faith = orthodox persecuted_share = 400
            religious_conflict = { group = peasants value >= -10 }
        }
    })"}},
                                                {},
                                                catalog);
    INFO(compiled.all_errors());
    REQUIRE(compiled.ok());
    const auto* definition = compiled.set->find("t.religion");
    REQUIRE(definition);
    REQUIRE(definition->trigger);
    const auto before = scene.world.compute_hash();
    WorldVmHost host(scene.world, catalog, environment(scene));
    Vm vm;
    RunOptions options;
    options.root = province(scene.provinces[0]);
    options.kind = Kind::Trigger;
    CHECK(vm.run(*definition->trigger, host, options).truthy());
    CHECK(scene.world.compute_hash() == before);
}
