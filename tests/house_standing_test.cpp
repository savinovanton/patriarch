#include "pat/game/house_standing.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/court/office_honor.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/marriage_rules.hpp"
#include "pat/sim/marriage_weddings.hpp"
#include "pat/sim/succession_regency.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <cstddef>

#include "ui_loc_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::sim;
namespace bridge = pat::game;

struct House {
    World world{Date::from_ymd(1703, 1, 1), 7};
    DynastyId dynasty;

    House() {
        REQUIRE(world.enable_dynasty_mode());
        dynasty = world.create_dynasty({});
        REQUIRE(dynasty.valid());
    }
};

}  // namespace

TEST_CASE("house standing view separates honor and unity and preserves applied dates, causes and deltas") {
    House house;
    const auto& loc = test::ui_localizer();
    const auto id = house.dynasty;
    const auto start = house.world.today();
    const auto gain = core::Fixed32::from_ratio(3, 2);
    constexpr StandingReason unknown = 61'234;
    house.world.add_honor(id, 95, court::kOfficeMonthlyHonorReason);
    house.world.add_unity(id, gain, kStandingReasonReconciliation);
    house.world.add_prestige(id, gain, kStandingReasonUnspecified);
    (void)house.world.advance_day();
    house.world.add_honor(id, 5, kStandingReasonWeddingRank);
    house.world.add_honor(id, 2, events::kStandingReasonEvent);
    house.world.add_unity(id, -gain, unknown);
    const auto hash = house.world.compute_hash();

    const auto view = bridge::house_standing(loc, house.world, id);
    CHECK(view.honor == 102);
    CHECK(view.unity == kDefaultUnity);
    CHECK(view.honor_rank == "Знатный");
    REQUIRE(view.honor_changes.size() == 3);
    REQUIRE(view.unity_changes.size() == 2);
    CHECK(view.honor_changes[0].reason == "Событие");
    CHECK(view.honor_changes[0].date == bridge::format_date(loc, start + 1));
    CHECK(view.honor_changes[0].code == events::kStandingReasonEvent);
    CHECK(view.honor_changes[0].delta == core::Fixed32::from_int(2));
    CHECK(view.honor_changes[1].reason == "Ранг рода при заключении брака");
    CHECK(view.honor_changes[2].reason == "Служба на должности");
    CHECK(view.honor_changes[2].date == bridge::format_date(loc, start));
    CHECK(view.unity_changes[0].date == bridge::format_date(loc, start + 1));
    CHECK(view.unity_changes[0].delta == -gain);
    CHECK(view.unity_changes[0].code == unknown);
    CHECK(view.unity_changes[0].reason == "Изменение положения рода");
    CHECK(view.unity_changes[1].delta == gain);
    CHECK(view.unity_changes[1].reason == "Примирение");
    CHECK(house.world.compute_hash() == hash);
}

TEST_CASE("house standing view reads ranks from content and localizes the English teaser labels") {
    const data::DirectorySource base(PATRIARCH_DATA_DIR);
    const data::DirectorySource teaser(PATRIARCH_SOURCE_DIR "/apps/spike/teaser-data");
    const data::ContentSource* roots[] = {&base, &teaser};
    loc::LoadOptions options;
    options.chain = {"en", "ru"};
    const auto loaded = loc::load_localization(roots, options);
    REQUIRE(loaded.ok());

    House house;
    house.world.add_honor(house.dynasty, 50, court::kOfficeAssignedHonorReason);
    house.world.add_unity(house.dynasty, core::Fixed32::from_int(-5), kStandingReasonRegentDismissed);
    auto rules = MarriageRules::defaults();
    rules.ranks.min_honor = {-1000, 0, 30, 40, 1000};
    const auto defaults = bridge::house_standing(loaded.localizer, house.world, house.dynasty);
    const auto custom = bridge::house_standing(loaded.localizer, house.world, house.dynasty, &rules);
    CHECK(defaults.honor_rank == "Service nobility");
    CHECK(custom.honor_rank == "Great");
    CHECK(bridge::honor_rank_key(rules, custom.honor) == "honor_rank.great.name");
    REQUIRE(custom.honor_changes.size() == 1);
    REQUIRE(custom.unity_changes.size() == 1);
    CHECK(custom.honor_changes[0].reason == "Appointment to office");
    CHECK(custom.unity_changes[0].reason == "Dismissal of the regent");
}

TEST_CASE("house standing view handles no house, no history and a full standing ring") {
    House house;
    const auto& loc = test::ui_localizer();
    const auto missing = bridge::house_standing(loc, house.world, DynastyId{});
    CHECK(missing.honor_rank.empty());
    CHECK(missing.honor_changes.empty());
    CHECK(missing.unity_changes.empty());

    const auto empty = bridge::house_standing(loc, house.world, house.dynasty);
    CHECK(empty.honor == 0);
    CHECK(empty.unity == kDefaultUnity);
    CHECK(empty.honor_rank == "Служилый");
    CHECK(empty.honor_changes.empty());
    CHECK(empty.unity_changes.empty());

    const auto start = house.world.today();
    for (std::size_t i = 0; i < kMaxStandingChanges + 1; ++i) {
        house.world.add_honor(house.dynasty, 1);
        (void)house.world.advance_day();
    }
    const auto full = bridge::house_standing(loc, house.world, house.dynasty);
    REQUIRE(full.honor_changes.size() == kMaxStandingChanges);
    CHECK(full.honor_changes.front().date == bridge::format_date(loc, house.world.today() - 1));
    CHECK(full.honor_changes.back().date == bridge::format_date(loc, start + 1));
    CHECK(full.unity_changes.empty());
}
