#include "pat/core/string_interner.hpp"
#include "pat/game/regency_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/succession_commands.hpp"
#include "pat/sim/succession_regency.hpp"

#include <doctest/doctest.h>

#include "marriage_test_fixture.hpp"
#include "ui_loc_fixture.hpp"

using namespace pat;
using namespace pat::sim;
namespace bridge = pat::game;

namespace {

using core::Fixed32;
using test::marriage::Scene;

family::Regency appoint_regent(Scene& scene, Date birth, family::RegencyKind kind) {
    const auto ward = scene.person(scene.groom_house, Sex::Male, birth);
    REQUIRE(scene.world.set_dynasty_head(scene.groom_house, ward));
    const auto regent = kind == family::RegencyKind::Imperial ? CharacterId{} : scene.groom;
    const cmd::AssignRegent command{scene.groom_house, ward, regent, kind, {}};
    const auto rules = SuccessionRules::defaults();
    REQUIRE(validate_regency_command(scene.world, rules, {}, command).has_value());
    apply_regency_command(scene.world, rules, command);
    return *scene.world.family_regency(scene.groom_house);
}

void check_refusal(const ui::RegencyView& view, const loc::Localizer& strings, SuccessionDenial denial) {
    CHECK_FALSE(view.can_dismiss);
    REQUIRE(view.dismiss_denials.size() == 1);
    CHECK(view.dismiss_denials.front().code == static_cast<std::uint16_t>(denial));
    CHECK(view.dismiss_denials.front().text == strings.format(succession_denial_key(denial)));
}

}  // namespace

TEST_CASE("regency view: calendar, loyalty and exact risk and dismissal support come from the snapshot") {
    Scene scene;
    auto& world = scene.world;
    const auto& strings = test::ui_localizer();
    auto rules = SuccessionRules::defaults();
    rules.regency_base_permille = 235;
    rules.regency_unity_weight = 0;
    auto row = appoint_regent(scene, Date::from_ymd(1696, 2, 29), family::RegencyKind::Council);
    row.started = Date::from_ymd(1702, 4, 19);
    row.checks_done = 1;
    row.last_risk_permille = 40;
    REQUIRE(world.set_family_regency(row));
    world.set_character_ambition(row.regent, Fixed32{});
    world.set_character_loyalty_head(row.regent, Fixed32::from_int(25));
    const auto voter = scene.person(scene.groom_house, Sex::Female);
    world.set_character_loyalty_head(voter, Fixed32::from_int(-15));
    REQUIRE(world.add_opinion(voter, row.regent, Fixed32::from_ratio(-21, 2), kOtherOpinionReason));

    core::StringInterner names;
    world.set_character_name(row.regent, names.intern("Алексей"));
    const auto before = world.compute_hash();
    const auto view = bridge::regency_view(strings, world, rules, row.dynasty, nullptr, &names);
    CHECK(view.active);
    CHECK(view.kind == ui::RegencyKind::Council);
    CHECK(view.kind_label == "Регент по выбору семейного совета");
    CHECK(view.ward.id == bridge::family_id(world, row.ward));
    CHECK(view.ward.name == bridge::character_display_name(world, row.ward));
    CHECK(view.ward.age == 7);
    CHECK(view.regent.id == bridge::family_id(world, row.regent));
    CHECK(view.regent.name == "Алексей");
    CHECK(view.started == bridge::format_date(strings, row.started));
    CHECK(view.ends == bridge::format_date(strings, Date::from_ymd(1712, 2, 29)));
    CHECK(view.years_left == 8);
    CHECK(view.loyalty == Fixed32::from_int(25));

    economy::Breakdown risk;
    CHECK(regent_risk(world, rules, row, nullptr, &risk) == 235);
    CHECK(view.risk_permille == risk.total());
    CHECK(view.last_risk_permille == 40);
    CHECK(view.checks_done == 1);
    CHECK(view.risk.label == strings.format(succession_term_key(succession_term::kRegencyRisk)));
    CHECK(view.risk.value ==
          bridge::format_breakdown_value(strings, economy::Unit::Permille, risk.total(), false));

    economy::Breakdown support;
    const auto dismissal = regent_dismissal_support(world, rules, row, &support);
    CHECK(dismissal.points == Fixed32::from_ratio(25, 4).raw());
    CHECK(view.support_points_raw == support.total());
    CHECK(view.support.label == strings.format(succession_term_key(succession_term::kDismissalSupport)));
    CHECK(view.support.value ==
          bridge::format_breakdown_value(strings, economy::Unit::Points, support.total(), true));
    CHECK(view.dismiss_support_threshold == rules.dismiss_support_threshold);
    CHECK(view.dismiss_risk_threshold_permille == rules.dismiss_risk_threshold);
    CHECK_FALSE(view.meets_risk_threshold);
    check_refusal(view, strings, SuccessionDenial::NoSupport);
    CHECK(world.compute_hash() == before);

    rules.dismiss_support_threshold = 6;
    const auto supported = bridge::regency_view(strings, world, rules, row.dynasty);
    CHECK(supported.can_dismiss);
    CHECK(supported.dismiss_denials.empty());
    CHECK_FALSE(supported.meets_risk_threshold);
    CHECK(world.compute_hash() == before);
}

TEST_CASE("regency view: imperial regency has a ward and no regent character") {
    const data::DirectorySource base(PATRIARCH_DATA_DIR);
    const data::DirectorySource teaser(PATRIARCH_SOURCE_DIR "/apps/spike/teaser-data");
    const data::ContentSource* roots[] = {&base, &teaser};
    loc::LoadOptions options;
    options.chain = {"en", "ru"};
    auto loaded = loc::load_localization(roots, options);
    REQUIRE(loaded.ok());
    const auto& strings = loaded.localizer;
    Scene scene;
    const auto row = appoint_regent(scene, Date::from_ymd(1700, 1, 1), family::RegencyKind::Imperial);
    const auto rules = SuccessionRules::defaults();
    const auto before = scene.world.compute_hash();
    const auto view = bridge::regency_view(strings, scene.world, rules, row.dynasty);
    CHECK(view.active);
    CHECK(view.kind == ui::RegencyKind::Imperial);
    CHECK(view.kind_label == "Imperial regency");
    CHECK(view.ward.id == bridge::family_id(scene.world, row.ward));
    CHECK_FALSE(view.regent.id.valid());
    CHECK(view.regent.name.empty());
    CHECK_FALSE(view.loyalty.has_value());
    CHECK(view.risk_permille == 0);
    CHECK(view.last_risk_permille == 0);
    CHECK(view.support_points_raw == 0);
    CHECK_FALSE(view.meets_risk_threshold);
    check_refusal(view, strings, SuccessionDenial::NoSupport);
    CHECK(scene.world.compute_hash() == before);

    const auto inactive = bridge::regency_view(strings, scene.world, rules, scene.bride_house);
    CHECK_FALSE(inactive.active);
    CHECK(inactive.kind == ui::RegencyKind::None);
    CHECK_FALSE(inactive.ward.id.valid());
    CHECK(inactive.started.empty());
    CHECK(inactive.ends.empty());
    CHECK(inactive.risk.label.empty());
    CHECK(inactive.support.label.empty());
    check_refusal(inactive, strings, SuccessionDenial::NoRegency);
}

TEST_CASE("regency view: a high last risk permits dismissal only before the ward's majority") {
    Scene scene(Date::from_ymd(1703, 5, 20));
    auto& world = scene.world;
    const auto& strings = test::ui_localizer();
    const auto rules = SuccessionRules::defaults();
    auto row = appoint_regent(scene, Date::from_ymd(1687, 5, 21), family::RegencyKind::Council);
    row.last_risk_permille = rules.dismiss_risk_threshold;
    REQUIRE(world.set_family_regency(row));
    const auto before = bridge::regency_view(strings, world, rules, row.dynasty);
    CHECK(before.can_dismiss);
    CHECK(before.meets_risk_threshold);
    CHECK(before.dismiss_denials.empty());

    (void)world.advance_day();
    const auto on_majority = bridge::regency_view(strings, world, rules, row.dynasty);
    CHECK(on_majority.active);
    CHECK(on_majority.years_left == 0);
    CHECK(on_majority.meets_risk_threshold);
    check_refusal(on_majority, strings, SuccessionDenial::NoSupport);
}
