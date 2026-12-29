#include "pat/game/army_muster_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/army/text.hpp"
#include "pat/ui/text.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <string_view>
#include <variant>

#include "army_view_fixture.hpp"

namespace {
using namespace pat;
using namespace sim;
using namespace sim::army;
using Mode = ui::ArmyMusterMode;

struct Scene : test::army::MovementFixture {
    Scene() {
        REQUIRE(world.add_manpower({OwnerKind::Dynasty, DynastyId(0)}, 10'000) == 10'000);
        REQUIRE(world.set_initial_treasury(economy::AccountRef::of(DynastyId(0)), 10'000'000));
        REQUIRE(world.set_group_size(ProvinceId(0), economy::Group::Nobility, 120) == 120);
        REQUIRE(world.set_group_size(ProvinceId(1), economy::Group::Nobility, 250) == 250);
    }
    pat::game::ArmyContext context() const { return test::army::view_context(*this); }
    ui::ArmyMusterRequest regular() const {
        ui::ArmyMusterRequest r;
        r.province = 0;
        r.composition = {1500, 300, 100, 0};
        return r;
    }
    CharacterId person(DynastyId house = DynastyId(0), int skill = 10) {
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        init.skills[static_cast<std::size_t>(Skill::Martial)] = core::Fixed32::from_int(skill);
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }
};
}  // namespace

TEST_CASE("Army muster bridge shares the authoritative plan and emits the exact checked regular command") {
    Scene s;
    const auto request = s.regular();
    const auto ctx = s.context();
    const auto hash = s.world.compute_hash();
    const auto rng = s.world.rng().save();
    const auto view = pat::game::build_army_muster_view(ctx, request, 19);
    REQUIRE(view);
    CHECK(view->denial.empty());
    CHECK(view->request == request);
    CHECK(view->revision == 19);
    const cmd::RaiseArmy expected{
        OwnerKind::Dynasty, ctx.viewer, ProvinceId(0), ArmyTag::Regular, request.composition, {}, 0};
    const auto plan = plan_raise(s.world, pat::game::military_rules(ctx), expected);
    CHECK(view->price == ui::format_hundredths(ctx.loc, plan.equipment_kop, ui::HundredthsStyle::Roubles));
    CHECK(view->strength == ui::format_number(ctx.loc, army_size(plan.comp)));
    CHECK(view->training.find(pat::game::format_date(ctx.loc, s.world.today() + plan.training_days)) !=
          std::string::npos);
    const auto command = pat::game::army_muster_command(ctx, *view);
    REQUIRE(command);
    CHECK(*command == Command{ctx.viewer, expected});
    CHECK(s.world.compute_hash() == hash);
    CHECK(s.world.rng().save() == rng);

    auto tampered = *view;
    tampered.price.clear();
    CHECK_FALSE(pat::game::army_muster_command(ctx, tampered));
    REQUIRE(s.world.spend_manpower({OwnerKind::Dynasty, ctx.viewer}, 1) == 1);
    CHECK_FALSE(pat::game::army_muster_command(ctx, *view));
}

TEST_CASE("Army muster bridge preserves missing selection, ownership denials and all branch counts") {
    Scene s;
    auto request = s.regular();
    request.province = ui::kArmyMusterNoSelection;
    const auto missing = pat::game::build_army_muster_view(s.context(), request);
    REQUIRE(missing);
    CHECK(missing->request.province == ui::kArmyMusterNoSelection);
    CHECK_FALSE(missing->denial.empty());
    CHECK_FALSE(pat::game::army_muster_command(s.context(), *missing));

    s.world.set_province_owner(ProvinceId(1), DynastyId(1));
    request.province = 1;
    const auto foreign = pat::game::build_army_muster_view(s.context(), request);
    REQUIRE(foreign);
    CHECK(std::ranges::none_of(foreign->provinces, [](const auto& option) { return option.id == 1; }));
    CHECK_FALSE(foreign->denial.empty());
    CHECK_FALSE(pat::game::army_muster_command(s.context(), *foreign));
    request.province = 0;
    request.composition = {1000, 200, 80, 120};
    const auto all = pat::game::build_army_muster_view(s.context(), request);
    REQUIRE(all);
    const auto command = pat::game::army_muster_command(s.context(), *all);
    REQUIRE(command);
    CHECK(*command == Command{DynastyId(0),
                              cmd::RaiseArmy{OwnerKind::Dynasty,
                                             DynastyId(0),
                                             ProvinceId(0),
                                             ArmyTag::Regular,
                                             request.composition,
                                             {},
                                             0}});
}

TEST_CASE("Army levy preview uses automatic sources and expires under the shared rules") {
    Scene s;
    auto request = s.regular();
    request.mode = Mode::Levy;
    request.province = 4;  // The levy planner determines its location independently.
    const auto ctx = s.context();
    const auto view = pat::game::build_army_muster_view(ctx, request);
    REQUIRE(view);
    const cmd::RaiseArmy expected{
        OwnerKind::Dynasty, ctx.viewer, ProvinceId(4), ArmyTag::Levy, request.composition, {}, 0};
    const auto plan = plan_raise(s.world, pat::game::military_rules(ctx), expected);
    CHECK(view->location == pat::game::army_province(ctx, plan.province));
    CHECK(view->price == ui::format_hundredths(ctx.loc, 0, ui::HundredthsStyle::Roubles));
    CHECK(view->training.find(pat::game::format_date(
              ctx.loc, s.world.today() + pat::game::military_rules(ctx).levy_days)) != std::string::npos);
    CHECK(pat::game::army_muster_command(ctx, *view) == std::optional{Command{ctx.viewer, expected}});
    for (const auto province : plan.levy_sources) {
        Fortress fortress;
        fortress.province = province;
        fortress.levy_cooldown_until = s.world.today() + 180;
        REQUIRE(s.world.set_fortress(fortress));
    }
    CHECK_FALSE(pat::game::army_muster_command(s.context(), *view));
    const auto unavailable = pat::game::build_army_muster_view(s.context(), request);
    REQUIRE(unavailable);
    CHECK_FALSE(unavailable->denial.empty());
}

TEST_CASE("Army commander picker shows the actual occupant and requires explicit assignment or detach") {
    Scene s;
    const auto current = s.person();
    const auto replacement = s.person();
    const auto ineligible = s.person(DynastyId(0), 0);
    const auto foreign = s.person(DynastyId(1));
    REQUIRE(s.world.assign_army_commander(s.id, current));
    ui::ArmyMusterRequest request;
    request.mode = Mode::Commander;
    request.army = s.id;
    const auto first = pat::game::build_army_muster_view(s.context(), request);
    REQUIRE(first);
    CHECK(first->current_commander == pat::game::army_person(s.context(), current));
    CHECK_FALSE(first->denial.empty());
    CHECK_FALSE(pat::game::army_muster_command(s.context(), *first));
    CHECK(
        std::ranges::none_of(first->commanders, [&](const auto& row) { return row.id == foreign.value(); }));
    const auto bad = std::ranges::find(first->commanders, ineligible.value(), &ui::ArmyMusterOption::id);
    REQUIRE(bad != first->commanders.end());
    CHECK_FALSE(bad->denial.empty());

    request.commander_selected = true;
    request.commander = replacement.value();
    const auto assign = pat::game::build_army_muster_view(s.context(), request);
    REQUIRE(assign);
    CHECK(assign->denial.empty());
    CHECK(pat::game::army_muster_command(s.context(), *assign) ==
          std::optional{Command{DynastyId(0), cmd::AssignCommander{s.id, replacement}}});
    REQUIRE(s.world.assign_army_commander(s.id, replacement));
    CHECK_FALSE(pat::game::army_muster_command(s.context(), *assign));
    request.commander = ui::kArmyMusterNoSelection;
    const auto detach = pat::game::build_army_muster_view(s.context(), request);
    REQUIRE(detach);
    CHECK(pat::game::army_muster_command(s.context(), *detach) ==
          std::optional{Command{DynastyId(0), cmd::AssignCommander{s.id, {}}}});
    request.army = 987654;
    CHECK_FALSE(pat::game::build_army_muster_view(s.context(), request));
}

TEST_CASE("Army muster bridge localizes the playable English form") {
    Scene s;
    auto strings = test::load_alpha_localizer();
    constexpr std::string_view languages[] = {"en", "ru"};
    REQUIRE(strings.set_chain(languages) == 2);
    auto ctx = s.context();
    pat::game::ArmyContext english{strings, ctx.world, ctx.viewer, ctx.rules};
    const auto view = pat::game::build_army_muster_view(english, s.regular());
    REQUIRE(view);
    CHECK(view->title == "Raise an army");
    CHECK(view->training.find("Training") != std::string::npos);
}
