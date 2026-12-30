#include "pat/game/army_notices.hpp"
#include "pat/game/army_reports.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/army/battle.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <string_view>

#include "army_battle_fixture.hpp"
#include "army_view_fixture.hpp"

namespace {
using namespace pat;
using namespace sim;
using namespace sim::army;
using Kind = pat::game::ArmyNoticeKind;
using Action = ui::ArmyRosterAction;
using test::army::MovementFixture;

BattleReport
report(MovementFixture& f, ArmyId attacker, ArmyId defender, BattleKind kind = BattleKind::Field) {
    auto saved = resolve_battle(*f.config.army_rules,
                                *f.world.find_army(attacker),
                                *f.world.find_army(defender),
                                BattleContext{},
                                200,
                                {});
    saved.date = f.world.today();
    saved.province = f.world.find_army(attacker)->province;
    saved.kind = kind;
    const auto seq = f.world.append_battle_report(saved);
    REQUIRE(seq);
    saved.seq = *seq;
    return saved;
}

void debt(MovementFixture& f, ArmyId id, std::uint8_t months) {
    auto unit = *f.world.find_army(id);
    unit.pay_arrears_months = months;
    REQUIRE(f.world.update_army(unit));
}

ArmyId foreign(MovementFixture& f, ProvinceId province) {
    auto unit = *f.world.find_army(f.id);
    unit.id = 0;
    unit.owner = DynastyId(1);
    unit.home = unit.province = province;
    const auto id = f.world.create_army(unit);
    REQUIRE(id);
    return *id;
}
}  // namespace

TEST_CASE("Army notices report only new visible battle and assault results without changing the world") {
    MovementFixture f;
    const auto rebels = test::army::add_rebels(f, ProvinceId(0));
    const auto old = report(f, f.id, rebels);
    const auto previous = f.world;
    const auto next = report(f, f.id, rebels);
    const auto assault = report(f, f.id, rebels, BattleKind::Assault);
    const auto ctx = test::army::view_context(f);
    const auto hash = f.world.compute_hash();
    const auto rng = f.world.rng().save();
    const auto notices = pat::game::army_notices(previous, ctx);
    REQUIRE(notices.size() == 2);
    CHECK(notices[0].kind == Kind::Battle);
    CHECK(notices[0].follow == ui::ArmyRosterRequest{Action::Report, next.seq});
    CHECK(notices[1].follow == ui::ArmyRosterRequest{Action::Report, assault.seq});
    CHECK(notices[0].follow.target != old.seq);
    CHECK(notices[1].province == assault.province);
    CHECK(notices[1].bulletin.date == pat::game::format_date(ctx.loc, assault.date));
    CHECK(notices[1].bulletin.title ==
          ctx.loc.format("ui.army.notice.assault_title",
                         {loc::Arg("place", pat::game::army_province(ctx, assault.province))}));
    const auto projected = pat::game::build_battle_report_view(ctx, next.seq);
    REQUIRE(projected);
    CHECK(notices[0].bulletin.summary.find(projected->sides[0].losses) != std::string::npos);
    CHECK(f.world.compute_hash() == hash);
    CHECK(f.world.rng().save() == rng);
    CHECK(pat::game::army_notices(f.world, ctx).empty());

    REQUIRE(f.world.remove_army(f.id));
    CHECK(pat::game::army_notice_follow(test::army::view_context(f), notices[0]) == notices[0].follow);
}

TEST_CASE("Army notices mark only a newly raised visible uprising in the viewer's land") {
    MovementFixture f;
    f.world.set_province_owner(ProvinceId(4), DynastyId(1));
    (void)test::army::add_rebels(f, ProvinceId(0));
    const auto previous = f.world;
    const auto own = test::army::add_rebels(f, ProvinceId(1), 1200);
    (void)test::army::add_rebels(f, ProvinceId(4), 900);
    const auto ctx = test::army::view_context(f);
    const auto notices = pat::game::army_notices(previous, ctx);
    REQUIRE(notices.size() == 1);
    const auto& notice = notices.front();
    CHECK(notice.kind == Kind::Uprising);
    CHECK(notice.bulletin.target == own);
    CHECK(notice.province == ProvinceId(1));
    CHECK(notice.follow == ui::ArmyRosterRequest{Action::Map, 0});
    CHECK(pat::game::army_notice_follow(ctx, notice) == notice.follow);
    CHECK(notice.bulletin.summary.find(pat::game::army_province(ctx, ProvinceId(1))) != std::string::npos);
    CHECK(pat::game::army_notices(f.world, ctx).empty());

    // The host must not navigate a queued map notice after the location becomes hidden.
    for (std::uint32_t p = 0; p < 5; ++p)
        f.world.set_province_owner(ProvinceId(p), DynastyId(1));
    CHECK(pat::game::army_notice_follow(test::army::view_context(f), notice) ==
          ui::ArmyRosterRequest{Action::List, 0});
}

TEST_CASE("Army notices detect rising own pay arrears and recheck a destroyed regiment before navigation") {
    MovementFixture f;
    const auto other = foreign(f, ProvinceId(0));
    const auto initial = f.world;
    debt(f, f.id, 1);
    const auto started = pat::game::army_notices(initial, test::army::view_context(f));
    REQUIRE(started.size() == 1);
    CHECK(started.front().kind == Kind::Arrears);
    const auto previous = f.world;
    CHECK(pat::game::army_notices(previous, test::army::view_context(f)).empty());
    debt(f, f.id, 2);
    debt(f, other, 3);
    auto current = *f.world.find_army(f.id);
    current.flags |= kArmyUnreliable;
    REQUIRE(f.world.update_army(current));
    const auto ctx = test::army::view_context(f);
    const auto notices = pat::game::army_notices(previous, ctx);
    REQUIRE(notices.size() == 1);
    const auto& notice = notices.front();
    CHECK(notice.kind == Kind::Arrears);
    CHECK(notice.follow == ui::ArmyRosterRequest{Action::Inspect, f.id});
    CHECK(notice.bulletin.summary.find(ctx.loc.format("ui.army.order.regiment", {loc::Arg("id", f.id)})) !=
          std::string::npos);
    CHECK(notice.bulletin.consequence == ctx.loc.format("army.denial.unreliable"));
    CHECK(notice.bulletin.date == pat::game::format_date(ctx.loc, f.world.today()));
    CHECK(pat::game::army_notice_follow(ctx, notice) == notice.follow);
    const auto paid_baseline = f.world;
    debt(f, f.id, 1);
    CHECK(pat::game::army_notices(paid_baseline, test::army::view_context(f)).empty());
    REQUIRE(f.world.remove_army(f.id));
    CHECK(pat::game::army_notice_follow(test::army::view_context(f), notice) ==
          ui::ArmyRosterRequest{Action::List, 0});
}

TEST_CASE("Army notices hide distant foreign reports and avoid replaying a loaded baseline") {
    MovementFixture f;
    f.world.set_province_owner(ProvinceId(4), DynastyId(1));
    const auto other = foreign(f, ProvinceId(4));
    const auto rebels = test::army::add_rebels(f, ProvinceId(4));
    const auto previous = f.world;
    const auto hidden = report(f, other, rebels);
    debt(f, other, 2);
    const auto ctx = test::army::view_context(f);
    CHECK_FALSE(pat::game::visible_battle(ctx, hidden));
    CHECK(pat::game::army_notices(previous, ctx).empty());
    CHECK(pat::game::army_notices(f.world, ctx).empty());
    pat::game::ArmyNotice stale;
    stale.follow = {Action::Report, hidden.seq};
    CHECK(pat::game::army_notice_follow(ctx, stale) == ui::ArmyRosterRequest{Action::List, 0});
}

TEST_CASE("Army notices start from an available baseline and localize English without sim changes") {
    MovementFixture f;
    World unavailable(f.world.today(), 7);
    debt(f, f.id, 2);
    CHECK(pat::game::army_notices(unavailable, test::army::view_context(f)).empty());
    const auto previous = f.world;
    debt(f, f.id, 3);
    auto strings = test::load_alpha_localizer();
    constexpr std::string_view languages[] = {"en", "ru"};
    REQUIRE(strings.set_chain(languages) == 2);
    const auto notices = pat::game::army_notices(previous, test::army::view_context(f, strings));
    REQUIRE(notices.size() == 1);
    CHECK(notices.front().bulletin.title == "Regiment pay delayed");
    CHECK(notices.front().bulletin.summary.find("Pay arrears") != std::string::npos);
    CHECK(notices.front().bulletin.follow_label == "Open regiment");
}
