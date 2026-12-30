#include "religion.hpp"

#include "pat/core/fixed.hpp"
#include "pat/sim/religion/tables.hpp"

#include <doctest/doctest.h>

#include "../save_corruption_fixture.hpp"
#include "../world_fixture.hpp"

namespace pat::test::religion_fixture {

using namespace sim;
namespace rel = sim::religion;
using core::Fixed32;
using core::StringId;

World plain_world(std::uint32_t houses, std::uint32_t provinces) {
    World world(kToday, 1703);
    REQUIRE(world.enable_dynasty_mode());
    for (std::uint32_t i = 0; i < houses; ++i) {
        const auto house = world.create_dynasty(StringId(10 + i));
        REQUIRE(house == DynastyId(i));
        CharacterInit init;
        init.dynasty = house;
        init.sex = Sex::Male;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        REQUIRE(world.create_character(init).valid());
    }
    for (std::uint32_t i = 0; i < provinces; ++i) {
        REQUIRE(world.create_province(StringId(1000 + i), DynastyId(i % houses), Fixed32::from_int(100)) ==
                ProvinceId(i));
    }
    return world;
}

World populated_world(std::uint32_t houses, std::uint32_t provinces) {
    auto world = plain_world(houses, provinces);
    REQUIRE(world.enable_religion(rel::ReligionRules::defaults()));

    auto meta = world.religion().meta;
    meta.stance_changes = 3;
    meta.councils = 2;
    meta.vetoes = 1;
    meta.ob_avg_pm = 311;
    REQUIRE(world.set_religion_meta(meta));

    auto church = world.religion().church;
    church.head_key = 19;
    church.head_since = kToday - 90;
    church.authority_x100 = 4200;
    church.unity_x100 = 5600;
    church.dependence_x100 = 2500;
    church.wealth_kop = 5'001'200'123;
    church.agenda = rel::ChurchAgenda::ResistControl;
    church.agenda_since = kToday - 5;
    church.policy = rel::ChurchPolicy::Tolerance;
    church.policy_locked_until = kToday + 10;
    church.veto_heat_x100 = 2700;
    church.conflict_sent_x100 = 1300;
    church.council_stage = rel::CouncilStage::Convened;
    church.council_form = rel::HeadForm::Synod;
    church.council_opened = kToday - 20;
    church.council_due = church.council_opened + 90;
    church.council_ready = kToday - 21;
    church.council_pressure_x100 = 1200;
    church.council_support_x100 = 3400;
    REQUIRE(world.set_church_state(church));

    // Insert highest ids first so ties in the due-date index have to sort by house id.
    for (std::uint32_t i = houses; i > 0; --i) {
        const auto id = DynastyId(i - 1);
        auto row = world.dynasty_faith(id);
        row.favor_x100 = 4250;
        row.month_gain_x100 = 130;
        row.since = kToday - 180;
        row.donate_ready = kToday + 14;
        row.council_donated = 1;
        if (id == DynastyId(0) || id == DynastyId(1)) {
            row.pending_target = static_cast<std::uint8_t>(rel::FaithStance::Schism);
            row.pending_since = kTransitionStart;
            row.pending_due = kTransitionDue;
        } else if (id == DynastyId(2)) {
            row.pending_target = static_cast<std::uint8_t>(rel::FaithStance::Schism);
            row.pending_since = Date::from_ymd(1702, 12, 1);
            row.pending_due = kEarlierDue;
        } else {
            row.cooldown_until = Date::from_ymd(1707, 10, 3);
            row.stance = rel::FaithStance::Schism;
            row.faith = 2;
            row.favor_x100 = 2500;
        }
        REQUIRE(world.set_dynasty_faith(row));
    }
    for (std::uint32_t i = 0; i < provinces; ++i) {
        auto row = world.province_faith(ProvinceId(i));
        row.faith[1] = 2;
        row.share_pm = {689, 311, 0, 0};
        row.carry = {71, -71, 0, 0};
        REQUIRE(world.set_province_faith(row));
    }

    // Fill and wrap the history ring so the first retained sequence is greater than one.
    constexpr std::uint32_t log_entries = rel::kMaxLogEntries + 3;
    for (std::uint32_t i = 0; i < log_entries; ++i) {
        rel::LogEntry entry;
        entry.date = kToday - 1;
        entry.kind = rel::LogKind::Donation;
        entry.subject = i % houses;
        entry.a = 1200 + static_cast<std::int32_t>(i);
        entry.b = -700;
        REQUIRE(world.append_religion_log(entry) == i + 1);
    }
    pat::test::require_valid(world);
    return world;
}

}  // namespace pat::test::religion_fixture

pat::sim::World pat::test::religion_save_world() {
    return religion_fixture::populated_world();
}
