#include <memory>
#include <string>
#include <vector>

#include "army_calibration_metrics.hpp"
#include "army_route_fixture.hpp"

namespace {
using namespace pat;
using namespace pat::sim;
using namespace pat::sim::army;
using pat::test::army::Calibration;
using pat::test::army::MovementFixture;

std::int64_t number(const std::string& line, const std::string& key) {
    const auto token = " " + key + "=";
    const auto position = line.find(token);
    REQUIRE_MESSAGE(position != std::string::npos, key);
    return std::stoll(line.substr(position + token.size()));
}

LoggedCommand receipt(Date date, CommandPayload payload, Rejection outcome = Rejection::None) {
    return {date, CommandSource::Internal, outcome, {{}, std::move(payload)}};
}

Army rebel(Date date, ProvinceId home = ProvinceId(1)) {
    Army unit;
    unit.owner_kind = OwnerKind::Rebels;
    unit.tag = ArmyTag::Insurgents;
    unit.pos_kind = PosKind::InProvince;
    unit.home = unit.province = home;
    unit.comp = {1000, 0, 0, 0};
    unit.morale_x100 = 7000;
    unit.supply_x100 = 6000;
    unit.raised_on = date;
    return unit;
}
}  // namespace

TEST_CASE("army calibration keeps peaceful and empty denominators") {
    MovementFixture scene;
    Calibration observer(*scene.config.army_rules, scene.config.army_routes.get());
    observer.initial(scene.world);
    scene.world.advance_day();
    observer.day(scene.world, {});
    const auto line = observer.line(11);
    CHECK(number(line, "seed") == 11);
    CHECK(number(line, "days") == 1);
    CHECK(number(line, "spawned") == 0);
    CHECK(number(line, "suppressed") == 0);
    CHECK(number(line, "active_rebels") == 0);
    CHECK(number(line, "war_months") == 0);
    CHECK(number(line, "war_month_pressure_x100_samples") == 0);
    CHECK(number(line, "crown_expenses_kop") == 0);
    CHECK(number(line, "structural_initial_errors") == 0);
    CHECK(number(line, "structural_final_errors") == 0);
}

TEST_CASE("army calibration links natural incidents at home and counts active ages") {
    MovementFixture scene;
    Calibration observer(*scene.config.army_rules, scene.config.army_routes.get());
    observer.initial(scene.world);
    scene.world.advance_day();
    const auto home = ProvinceId(1);
    const auto incident = scene.world.log_incident(economy::IncidentKind::Uprising, home, {}, 82);
    REQUIRE(incident);
    const auto id = scene.world.create_army(rebel(scene.world.today(), home));
    REQUIRE(id);
    const std::vector entries{
        receipt(scene.world.today(),
                cmd::SpawnInsurgents{home, *incident, {1000, 0, 0, 0}},
                Rejection::InvalidState),
        receipt(scene.world.today(), cmd::SpawnInsurgents{home, *incident, {1000, 0, 0, 0}})};
    observer.day(scene.world, entries);
    scene.world.advance_day();
    observer.day(scene.world, {});
    auto line = observer.line(1);
    CHECK(number(line, "uprising_incidents") == 1);
    CHECK(number(line, "uprising_homes") == 1);
    CHECK(number(line, "spawned") == 1);
    CHECK(number(line, "spawn_uprising_linked") == 1);
    CHECK(number(line, "active_rebels") == 1);
    CHECK(number(line, "active_rebel_days_max") == 1);
    scene.world.advance_day();
    REQUIRE(scene.world.remove_army(*id));
    const std::vector ending{
        receipt(scene.world.today(), cmd::DisbandArmy{*id, cmd::ArmyDisbandReason::Defeated})};
    observer.day(scene.world, ending);
    line = observer.line(1);
    CHECK(number(line, "suppressed") == 1);
    CHECK(number(line, "dissolved") == 0);
    CHECK(number(line, "suppression_days_sum") == 2);
    CHECK(number(line, "active_rebels") == 0);
}

TEST_CASE("army calibration does not turn a battle survivor's later attrition into suppression") {
    MovementFixture scene;
    const auto id = scene.world.create_army(rebel(scene.world.today()));
    REQUIRE(id);
    Calibration observer(*scene.config.army_rules, scene.config.army_routes.get());
    observer.initial(scene.world);
    scene.world.advance_day();
    auto report = std::make_shared<BattleReport>();
    report->date = scene.world.today();
    report->winner_side = 1;
    report->sides[0].army = *id;
    report->sides[0].owner_kind = OwnerKind::Rebels;
    report->sides[0].comp_before = {1000, 0, 0, 0};
    report->sides[0].losses = {100, 0, 0, 0};
    report->sides[1].army = scene.id;
    report->sides[1].owner_kind = OwnerKind::Dynasty;
    report->sides[1].comp_before = {2000, 0, 0, 0};
    report->sides[1].losses = {50, 0, 0, 0};
    cmd::ApplyArmyAttrition shortage;
    shortage.province = ProvinceId(1);
    shortage.entries.push_back({*id, {800, 0, 0, 0}});
    REQUIRE(scene.world.remove_army(*id));
    const std::vector entries{receipt(scene.world.today(), cmd::ResolveBattle{report}),
                              receipt(scene.world.today(), shortage)};
    observer.day(scene.world, entries);
    const auto line = observer.line(1);
    CHECK(number(line, "suppressed") == 0);
    CHECK(number(line, "dissolved") == 1);
    CHECK(number(line, "battle_rebel_losses") == 100);
    CHECK(number(line, "battle_house_losses") == 50);
    CHECK(number(line, "attrition_rebel_losses") == 800);
}

TEST_CASE("army calibration sees same day spawned defeats and preserves unknown removals") {
    MovementFixture scene;
    const auto unknown = scene.world.create_army(rebel(scene.world.today(), ProvinceId(2)));
    REQUIRE(unknown);
    const auto newborn = scene.world.army().meta.next_army_id;
    Calibration observer(*scene.config.army_rules, scene.config.army_routes.get());
    observer.initial(scene.world);
    scene.world.advance_day();
    const auto incident = scene.world.log_incident(economy::IncidentKind::Uprising, ProvinceId(1), {}, 82);
    REQUIRE(incident);
    REQUIRE(scene.world.create_army(rebel(scene.world.today())) == newborn);
    auto report = std::make_shared<BattleReport>();
    report->winner_side = 1;
    report->sides[0].army = newborn;
    report->sides[0].owner_kind = OwnerKind::Rebels;
    report->sides[0].comp_before = {1000, 0, 0, 0};
    report->sides[0].losses = {850, 0, 0, 0};
    REQUIRE(scene.world.remove_army(newborn));
    REQUIRE(scene.world.remove_army(*unknown));
    const std::vector entries{
        receipt(scene.world.today(), cmd::SpawnInsurgents{ProvinceId(1), *incident, {1000, 0, 0, 0}}),
        receipt(scene.world.today(), cmd::ResolveBattle{report})};
    observer.day(scene.world, entries);
    const auto line = observer.line(1);
    CHECK(number(line, "spawned") == 1);
    CHECK(number(line, "suppressed") == 1);
    CHECK(number(line, "rebel_end_unknown") == 1);
    CHECK(number(line, "suppression_days_sum") == 0);
}

TEST_CASE("army calibration counts settled Crown budget months once and ignores financing") {
    MovementFixture scene;
    Calibration observer(*scene.config.army_rules, scene.config.army_routes.get());
    observer.initial(scene.world);
    const auto crown = economy::AccountRef::crown();
    REQUIRE(scene.world.post_money(crown, economy::LedgerCode::Adjustment, 1000) == 1000);
    REQUIRE(scene.world.post_money(crown, economy::LedgerCode::ArmyUpkeep, -200) == -200);
    REQUIRE(scene.world.post_money(crown, economy::LedgerCode::CourtUpkeep, -300) == -300);
    while (scene.world.today().month() == 7)
        scene.world.advance_day();
    REQUIRE(scene.world.close_ledger_month(scene.world.today()));
    observer.day(scene.world, {});
    // The open month's payments are excluded until this same month is settled.
    REQUIRE(scene.world.post_money(crown, economy::LedgerCode::ArmyUpkeep, -100) == -100);
    scene.world.advance_day();
    observer.day(scene.world, {});
    const auto line = observer.line(1);
    CHECK(number(line, "ledger_months") == 1);
    CHECK(number(line, "crown_army105_kop") == 200);
    CHECK(number(line, "crown_expenses_kop") == 500);
}

TEST_CASE("army calibration counts siege receipts once beside assault reports") {
    MovementFixture scene;
    Calibration observer(*scene.config.army_rules, scene.config.army_routes.get());
    observer.initial(scene.world);
    scene.world.advance_day();
    auto report = std::make_shared<BattleReport>();
    report->kind = BattleKind::Assault;
    report->sides[0].losses = {50, 0, 0, 0};
    report->sides[1].losses = {100, 0, 0, 0};
    cmd::AdvanceSiege siege;
    siege.garrison_loss = 100;
    siege.losses.push_back({scene.id, {50, 0, 0, 0}});
    const std::vector entries{receipt(scene.world.today(), cmd::ResolveBattle{report}),
                              receipt(scene.world.today(), siege)};
    observer.day(scene.world, entries);
    const auto line = observer.line(1);
    CHECK(number(line, "assaults") == 1);
    CHECK(number(line, "battles") == 0);
    CHECK(number(line, "battle_house_losses") == 0);
    CHECK(number(line, "siege_besieger_losses") == 50);
    CHECK(number(line, "siege_garrison_losses") == 100);
}

TEST_CASE("army calibration accepts moving and front armies and measures boundary streaks") {
    MovementFixture scene;
    Front front;
    front.front = kNorthFront;
    front.state = FrontState::War;
    front.state_since = front.call_since = scene.world.today();
    front.pressure_x100 = 5000;
    REQUIRE(scene.world.set_front(front));
    REQUIRE(scene.world.march_army(scene.id, ProvinceId(1), scene.world.today() + 10));
    Army assigned = *scene.world.find_army(scene.id);
    assigned.id = 0;
    assigned.pos_kind = PosKind::OnFront;
    assigned.to = {};
    assigned.arrive_on = kNoDate;
    assigned.front = kNorthFront;
    REQUIRE(scene.world.create_army(assigned));
    Calibration observer(*scene.config.army_rules, scene.config.army_routes.get());
    observer.initial(scene.world);
    for (const int pressure : {0, 10000, 5000}) {
        scene.world.advance_day();
        front.pressure_x100 = pressure;
        REQUIRE(scene.world.set_front(front));
        cmd::SetFrontState month;
        month.kind = cmd::FrontStep::Monthly;
        month.state = FrontState::War;
        month.pressure = pressure;
        const std::vector entries{receipt(scene.world.today(), month)};
        observer.day(scene.world, entries);
    }
    const auto line = observer.line(1);
    CHECK(number(line, "peak_armies") == 2);
    CHECK(number(line, "lost_army_days") == 0);
    CHECK(number(line, "route_error_days") == 0);
    CHECK(number(line, "structural_final_errors") == 0);
    CHECK(number(line, "pressure_changes") == 3);
    CHECK(number(line, "war_zero_longest_months") == 1);
    CHECK(number(line, "war_full_longest_months") == 1);
    CHECK(number(line, "war_zero_longest_days") == 1);
    CHECK(number(line, "war_full_longest_days") == 1);
}
