#include "pat/game/army_view.hpp"
#include "pat/sim/army/front.hpp"
#include "pat/sim/army/siege.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <limits>
#include <string>
#include <variant>

#include "army_battle_fixture.hpp"
#include "army_view_fixture.hpp"

namespace {
using namespace pat;
using namespace sim;
using namespace sim::army;
using test::army::MovementFixture;
using Kind = ui::ArmyOrderKind;

const ui::ArmyOrderPreview& choice(const ui::ArmyView& view, Kind kind, std::string target = {}) {
    const auto found = std::ranges::find_if(view.panel.previews, [&](const auto& item) {
        return item.kind == kind && (target.empty() || item.target == target);
    });
    REQUIRE(found != view.panel.previews.end());
    return *found;
}

ui::ArmyOrderRequest request(const ui::ArmyView& view, const ui::ArmyOrderPreview& item) {
    return {view.panel.regiment, view.panel.revision, item.kind, item.target, item.infantry, 1};
}

ArmyId partner(MovementFixture& f, DynastyId owner = DynastyId(0), ProvinceId province = ProvinceId(0)) {
    auto row = *f.world.find_army(f.id);
    row.id = 0;
    row.owner = owner;
    row.province = row.home = province;
    const auto id = f.world.create_army(row);
    REQUIRE(id);
    return *id;
}

void fortress(MovementFixture& f) {
    Fortress row;
    row.province = ProvinceId(0);
    row.level = 1;
    row.holder = FortHolder::Rebels;
    row.garrison = row.garrison_max = 300;
    row.stores_days = 90;
    REQUIRE(f.world.set_fortress(row));
}
}  // namespace

TEST_CASE("Army orders produce the exact live move siege merge split and owner disband commands") {
    MovementFixture f;
    const auto other = partner(f);
    fortress(f);
    const std::array targets{ProvinceId(1)};
    const std::array<std::uint32_t, 1> amounts{500};
    const pat::game::ArmySelection selection{targets, amounts, 7};
    const auto hash = f.world.compute_hash();
    const auto rng = f.world.rng().save();
    const auto ctx = test::army::view_context(f);
    const auto view = pat::game::build_army_view(ctx, f.id, selection);
    REQUIRE(view);
    CHECK(view->panel.regiment == std::to_string(f.id));
    CHECK(view->panel.revision == selection.revision);
    REQUIRE(view->destinations.size() == 1);
    const auto forecast = pat::game::build_army_move_view(ctx, f.id, ProvinceId(1));
    REQUIRE(forecast);
    CHECK(view->destinations.front().days == forecast->days);
    CHECK(view->destinations.front().arrival == forecast->arrival);
    CHECK(view->front_denial ==
          pat::game::army_denial(
              ctx, check_front_assignment(f.world, *f.config.army_rules, DynastyId(0), {f.id, kNorthFront})));

    const std::array<Command, 5> expected{
        {{DynastyId(0), cmd::OrderMove{f.id, ProvinceId(1), 0}},
         {DynastyId(0), cmd::OrderSiege{f.id, ProvinceId(0), 1}},
         {DynastyId(0), cmd::MergeArmies{f.id, other}},
         {DynastyId(0), cmd::SplitArmy{f.id, {500, 0, 0, 0}, {}}},
         {DynastyId(0), cmd::DisbandArmy{f.id, cmd::ArmyDisbandReason::Owner}}}};
    const std::array kinds{Kind::Move, Kind::Siege, Kind::Merge, Kind::Split, Kind::Dismiss};
    for (std::size_t i = 0; i < kinds.size(); ++i) {
        CAPTURE(i);
        const auto& item = choice(*view, kinds[i]);
        CHECK(item.denial.empty());
        CHECK_FALSE(item.explanation.empty());
        CHECK_FALSE(item.primary.empty());
        const auto command = pat::game::army_order(ctx, f.id, selection, request(*view, item));
        REQUIRE(command);
        CHECK(*command == expected[i]);
        CHECK(sim::validate(f.world, *command, f.content()));
    }
    CHECK(f.world.compute_hash() == hash);
    CHECK(f.world.rng().save() == rng);
}

TEST_CASE("Army orders never invent destinations amounts or merge partners") {
    MovementFixture f;
    const auto foreign = partner(f, DynastyId(1));
    const auto remote = partner(f, DynastyId(0), ProvinceId(2));
    const auto ctx = test::army::view_context(f);
    const pat::game::ArmySelection selection{{}, {}, 4};
    const auto view = pat::game::build_army_view(ctx, f.id, selection);
    REQUIRE(view);
    CHECK(view->destinations.empty());
    for (const auto kind : {Kind::Move, Kind::Split, Kind::Merge}) {
        const auto& item = choice(*view, kind);
        CHECK_FALSE(item.denial.empty());
        CHECK(item.target.empty());
        CHECK(item.infantry == 0);
        CHECK_FALSE(pat::game::army_order(ctx, f.id, selection, request(*view, item)));
    }
    CHECK_FALSE(pat::game::army_order(
        ctx, f.id, selection, {std::to_string(f.id), 4, Kind::Merge, std::to_string(foreign), 0, 1}));
    CHECK_FALSE(pat::game::army_order(
        ctx, f.id, selection, {std::to_string(f.id), 4, Kind::Merge, std::to_string(remote), 0, 1}));
    CHECK_FALSE(pat::game::army_order(
        ctx, foreign, selection, {std::to_string(foreign), 4, Kind::Dismiss, std::to_string(foreign), 0, 1}));
    CHECK_FALSE(pat::game::army_order(ctx, 999, selection, {"999", 4, Kind::Dismiss, "999", 0, 1}));
    auto disabled = ctx;
    disabled.viewer = {};
    CHECK_FALSE(pat::game::army_order(
        disabled, f.id, selection, {std::to_string(f.id), 4, Kind::Dismiss, std::to_string(f.id), 0, 1}));
}

TEST_CASE("Army orders keep shared denials for invalid movement siege and selected split amounts") {
    MovementFixture f;
    const std::array targets{ProvinceId(4)};
    const std::array<std::uint32_t, 3> amounts{100, 3000, std::numeric_limits<std::uint32_t>::max()};
    const pat::game::ArmySelection selection{targets, amounts, 2};
    const auto ctx = test::army::view_context(f);
    const auto view = pat::game::build_army_view(ctx, f.id, selection);
    REQUIRE(view);
    const auto& move = choice(*view, Kind::Move);
    CHECK(move.denial == pat::game::army_denial(ctx,
                                                check_move(f.world,
                                                           *f.config.army_rules,
                                                           f.config.army_routes.get(),
                                                           DynastyId(0),
                                                           {f.id, ProvinceId(4), 0})));
    const auto& siege = choice(*view, Kind::Siege);
    CHECK(siege.denial ==
          pat::game::army_denial(
              ctx, check_siege(f.world, DynastyId(0), {f.id, ProvinceId(0), 1}, f.config.army_rules.get())));
    unsigned splits = 0;
    for (const auto& item : view->panel.previews) {
        if (item.kind == Kind::Split) {
            ++splits;
            CHECK(item.infantry > 0);
            CHECK(item.denial ==
                  pat::game::army_denial(
                      ctx,
                      check_split(f.world,
                                  *f.config.army_rules,
                                  nullptr,
                                  DynastyId(0),
                                  {f.id, {static_cast<std::uint32_t>(item.infantry), 0, 0, 0}, {}})));
        }
        if (item.kind != Kind::Dismiss) {
            CHECK_FALSE(item.denial.empty());
            CHECK_FALSE(pat::game::army_order(ctx, f.id, selection, request(*view, item)));
        }
    }
    CHECK(splits == 2);
}

TEST_CASE("Army orders reject stale revisions changed selections and altered request terms") {
    MovementFixture f;
    const std::array targets{ProvinceId(1)};
    const std::array<std::uint32_t, 1> amounts{500};
    const pat::game::ArmySelection selection{targets, amounts, 9};
    const auto ctx = test::army::view_context(f);
    const auto view = pat::game::build_army_view(ctx, f.id, selection);
    REQUIRE(view);
    const auto original = request(*view, choice(*view, Kind::Move));
    REQUIRE(pat::game::army_order(ctx, f.id, selection, original));
    auto altered = original;
    --altered.revision;
    CHECK_FALSE(pat::game::army_order(ctx, f.id, selection, altered));
    altered = original;
    altered.regiment = "0" + original.regiment;
    CHECK_FALSE(pat::game::army_order(ctx, f.id, selection, altered));
    altered = original;
    altered.target = "0" + original.target;
    CHECK_FALSE(pat::game::army_order(ctx, f.id, selection, altered));
    altered = original;
    altered.infantry = 500;
    CHECK_FALSE(pat::game::army_order(ctx, f.id, selection, altered));
    altered = original;
    altered.kind = static_cast<Kind>(99);
    CHECK_FALSE(pat::game::army_order(ctx, f.id, selection, altered));
    CHECK_FALSE(pat::game::army_order(ctx, f.id, {{}, amounts, 9}, original));
    const auto split = request(*view, choice(*view, Kind::Split));
    CHECK_FALSE(pat::game::army_order(ctx, f.id, {targets, {}, 9}, split));
}

TEST_CASE("Army orders recheck live unit composition partner position and ownership before submission") {
    MovementFixture f;
    const auto other = partner(f);
    const std::array targets{ProvinceId(1)};
    const std::array<std::uint32_t, 1> amounts{1000};
    const pat::game::ArmySelection selection{targets, amounts, 6};
    const auto view = pat::game::build_army_view(test::army::view_context(f), f.id, selection);
    REQUIRE(view);
    const auto split = request(*view, choice(*view, Kind::Split));
    const auto merge = request(*view, choice(*view, Kind::Merge));
    const auto move = request(*view, choice(*view, Kind::Move));
    const auto dismiss = request(*view, choice(*view, Kind::Dismiss));
    auto unit = *f.world.find_army(f.id);
    unit.comp = {500, 1500, 0, 0};
    REQUIRE(f.world.update_army(unit));
    CHECK_FALSE(pat::game::army_order(test::army::view_context(f), f.id, selection, split));
    auto moved = *f.world.find_army(other);
    moved.province = ProvinceId(2);
    REQUIRE(f.world.update_army(moved));
    CHECK_FALSE(pat::game::army_order(test::army::view_context(f), f.id, selection, merge));
    unit.flags |= kArmyUnreliable;
    REQUIRE(f.world.update_army(unit));
    CHECK_FALSE(pat::game::army_order(test::army::view_context(f), f.id, selection, move));
    REQUIRE(pat::game::army_order(test::army::view_context(f), f.id, selection, dismiss));
    auto foreign_viewer = test::army::view_context(f);
    foreign_viewer.viewer = DynastyId(1);
    CHECK_FALSE(pat::game::army_order(foreign_viewer, f.id, selection, dismiss));
}

TEST_CASE("Army order destination previews preserve hidden military information") {
    MovementFixture f;
    for (std::uint32_t p = 1; p < 5; ++p) {
        f.world.set_province_owner(ProvinceId(p), DynastyId(1));
        REQUIRE(f.world.set_province_owner_kind(ProvinceId(p), economy::OwnerKind::Crown));
    }
    const auto hidden = test::army::add_rebels(f, ProvinceId(3), 1000);
    const std::array targets{ProvinceId(3)};
    const pat::game::ArmySelection selection{targets, {}, 1};
    const auto view = pat::game::build_army_view(test::army::view_context(f), f.id, selection);
    REQUIRE(view);
    REQUIRE(view->destinations.size() == 1);
    CHECK_FALSE(view->destinations.front().supply);
    CHECK_FALSE(view->destinations.front().victory_pm);
    const auto& move = choice(*view, Kind::Move);
    CHECK(move.denial.empty());
    auto changed = *f.world.find_army(hidden);
    changed.comp = {30000, 0, 0, 0};
    REQUIRE(f.world.update_army(changed));
    REQUIRE(f.world.set_group_size(ProvinceId(3), economy::Group::Townsfolk, 20000) == 20000);
    const auto after = pat::game::build_army_view(test::army::view_context(f), f.id, selection);
    REQUIRE(after);
    const auto& unchanged = choice(*after, Kind::Move);
    CHECK(unchanged.warning == move.warning);
    CHECK(unchanged.explanation == move.explanation);
    CHECK_FALSE(after->destinations.front().supply);
    CHECK_FALSE(after->destinations.front().victory_pm);
    CHECK(pat::game::army_order(test::army::view_context(f), f.id, selection, request(*view, move)));
}

TEST_CASE("Army orders show shared front recall eligibility for a deployed regiment") {
    MovementFixture f;
    Front front;
    front.front = kNorthFront;
    front.state = FrontState::War;
    front.state_since = f.world.today();
    REQUIRE(f.world.set_front(front));
    auto unit = *f.world.find_army(f.id);
    unit.pos_kind = PosKind::OnFront;
    unit.front = kNorthFront;
    REQUIRE(f.world.update_army(unit));
    const auto ctx = test::army::view_context(f);
    const auto view = pat::game::build_army_view(ctx, f.id);
    REQUIRE(view);
    CHECK(view->front_denial == pat::game::army_denial(ctx,
                                                       check_front_recall(f.world,
                                                                          *f.config.army_rules,
                                                                          DynastyId(0),
                                                                          {f.id, cmd::FrontRecall::Owner})));
    CHECK(view->front_denial.empty());
}
