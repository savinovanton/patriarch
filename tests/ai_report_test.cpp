#include "pat/sim/ai/tables.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

#include "ai_fixture.hpp"
#include "ai_report.hpp"

namespace {
using namespace pat::sim;
using pat::simcli::ai_report;
using pat::simcli::AiReportFilter;

constexpr std::string_view kCsvHeader =
    "date,house,seq,goal,goal_key,outcome,outcome_name,reason,reason_key,command,"
    "command_name,object,utility,top1_code,top1_value,top2_code,top2_value,top3_code,"
    "top3_value,ap,wu\n";

struct ReportFixture : pat::test::dynasty_ai::Fixture {
    ReportFixture() {
        enable();
        REQUIRE(world.ai().log.empty());

        ai::LogEntry rejected;
        rejected.dynasty = DynastyId(1);
        rejected.date = world.today();
        rejected.goal = static_cast<std::uint8_t>(ai::GoalKind::GrowWealth);
        rejected.outcome = ai::Outcome::Rejected;
        rejected.reason = 8;
        rejected.tag = static_cast<std::uint16_t>(CommandType::AdjustHonor);
        // History retains the raw key even after the referenced person has gone.
        rejected.object = ai::object_key(ai::ObjKind::Person, std::numeric_limits<std::uint32_t>::max());
        rejected.utility = -25;
        rejected.top = {ai::TopTerm{19001, 100}, ai::TopTerm{19005, -125}, ai::TopTerm{}};
        rejected.ap = 2;
        rejected.wu = 17;
        REQUIRE(world.append_ai_log(rejected) == 1);

        ai::LogEntry old;
        old.dynasty = DynastyId(0);
        old.date = Date::from_ymd(1702, 1, 1);
        old.outcome = ai::Outcome::Held;
        old.reason = 60000;  // Unknown metadata does not hide an otherwise valid saved record.
        old.tag = 65535;
        old.utility = 7;
        REQUIRE(world.append_ai_log(old) == 2);

        ai::LogEntry deferred;
        deferred.dynasty = DynastyId(0);
        deferred.date = world.today();
        deferred.outcome = ai::Outcome::Deferred;
        deferred.reason = 5;
        deferred.wu = 9;
        REQUIRE(world.append_ai_log(deferred) == 3);

        ai::LogEntry issued;
        issued.dynasty = DynastyId(0);
        issued.date = world.today();
        issued.goal = static_cast<std::uint8_t>(ai::GoalKind::GainOffice);
        issued.outcome = ai::Outcome::Issued;
        issued.reason = 1;
        issued.tag = static_cast<std::uint16_t>(CommandType::AdjustHonor);
        issued.utility = 30;
        issued.top = {ai::TopTerm{19001, 50}, ai::TopTerm{19005, -20}, ai::TopTerm{}};
        issued.ap = 1;
        issued.wu = 4;
        REQUIRE(world.append_ai_log(issued) == 4);
    }
};

TEST_CASE("ai report: saved text is golden, chronological and stable within each house") {
    ReportFixture f;
    REQUIRE(f.world.set_ai_counters(2, 1, 101, 34));
    REQUIRE(f.world.set_ai_wu_carry(43));
    const auto before = f.world.ai();
    const auto report = ai_report(f.world, {}, false);
    CHECK(report == "global passes=101 partial_passes=34 emit_rejected=2 race_rejected=1 wu_carry=43\n"
                    "1702-01-01 house=0 seq=2 goal=0(-) outcome=6(Held) reason=60000(-) command=65535(?) "
                    "object=0 utility=7 top=[0:0,0:0,0:0] AP=0 WU=0\n"
                    "1703-01-01 house=0 seq=3 goal=0(-) outcome=3(Deferred) reason=5(ai.reason.code_5) "
                    "command=0(None) object=0 utility=0 top=[0:0,0:0,0:0] AP=0 WU=9\n"
                    "1703-01-01 house=0 seq=4 goal=1(ai.goal.gain_office) outcome=1(Issued) "
                    "reason=1(ai.reason.code_1) command=5(AdjustHonor) object=0 utility=30 "
                    "top=[19001:50,19005:-20,0:0] AP=1 WU=4\n"
                    "1703-01-01 house=1 seq=1 goal=3(ai.goal.grow_wealth) outcome=4(Rejected) "
                    "reason=8(ai.reason.code_8) command=5(AdjustHonor) object=72057598332895231 utility=-25 "
                    "top=[19001:100,19005:-125,0:0] AP=2 WU=17\n");
    CHECK(f.world.ai() == before);
    CHECK(ai_report(f.world, {}, false) == report);
}

TEST_CASE("ai report: CSV has a stable header and preserves every saved field") {
    ReportFixture f;
    CHECK(ai_report(f.world, {}, true) ==
          std::string(kCsvHeader) +
              "1702-01-01,0,2,0,,6,Held,60000,,65535,?,0,7,0,0,0,0,0,0,0,0\n"
              "1703-01-01,0,3,0,,3,Deferred,5,ai.reason.code_5,0,None,0,0,0,0,0,0,0,0,0,9\n"
              "1703-01-01,0,4,1,ai.goal.gain_office,1,Issued,1,ai.reason.code_1,5,AdjustHonor,"
              "0,30,19001,50,19005,-20,0,0,1,4\n"
              "1703-01-01,1,1,3,ai.goal.grow_wealth,4,Rejected,8,ai.reason.code_8,5,AdjustHonor,"
              "72057598332895231,-25,19001,100,19005,-125,0,0,2,17\n");
}

TEST_CASE("ai report: house and inclusive date filters apply together and independently") {
    ReportFixture f;
    const auto today = f.world.today();
    AiReportFilter filter;
    filter.house = DynastyId(0);
    filter.from = today;
    filter.to = today;
    const auto exact = ai_report(f.world, filter, false);
    CHECK(std::count(exact.begin(), exact.end(), '\n') == 2);
    CHECK(exact.find("seq=3") < exact.find("seq=4"));
    CHECK(exact.find("house=1") == std::string::npos);
    CHECK(exact.find("1702-01-01") == std::string::npos);

    filter.house.reset();
    const auto both_houses = ai_report(f.world, filter, false);
    CHECK(std::count(both_houses.begin(), both_houses.end(), '\n') == 3);

    filter.from.reset();
    filter.to = Date::from_ymd(1702, 1, 1);
    CHECK(ai_report(f.world, filter, true) ==
          std::string(kCsvHeader) + "1702-01-01,0,2,0,,6,Held,60000,,65535,?,0,7,0,0,0,0,0,0,0,0\n");

    filter.to.reset();
    filter.from = today + 1;
    CHECK(ai_report(f.world, filter, false).empty());
    CHECK(ai_report(f.world, filter, true) == kCsvHeader);

    filter.from = today;
    filter.to = today - 1;
    CHECK(ai_report(f.world, filter, false).empty());

    filter = {};
    filter.house = DynastyId(2);
    CHECK(ai_report(f.world, filter, false).empty());
}

TEST_CASE("ai report: a world without AI has empty text and a CSV header") {
    pat::test::dynasty_ai::Fixture f;
    CHECK_FALSE(f.world.ai_enabled());
    CHECK(ai_report(f.world, {}, false).empty());
    CHECK(ai_report(f.world, {}, true) == kCsvHeader);
}

}  // namespace
