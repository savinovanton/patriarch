#include "pat/sim/court/office_honor.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <memory>
#include <variant>

using namespace pat::sim;

namespace {
constexpr DynastyId kHouse(0);
constexpr DynastyId kOther(1);

struct Scene {
    World world{Date::from_ymd(1703, 5, 31), 389};
    std::shared_ptr<CourtRules> rules = std::make_shared<CourtRules>();
    CharacterId holder;
    court::OfficeId first = 0;

    Scene() {
        REQUIRE(world.enable_dynasty_mode());
        REQUIRE(world.create_dynasty(pat::core::StringId(1)) == kHouse);
        REQUIRE(world.create_dynasty(pat::core::StringId(2)) == kOther);
        holder = person(kHouse);
        REQUIRE(world.set_dynasty_head(kHouse, holder));
        REQUIRE(world.set_dynasty_head(kOther, person(kOther)));
        OfficeDef def;
        def.slot = 1;
        def.seats.slots = 4;
        def.honor_monthly = 3;
        def.honor_on_assign = 90;
        rules->offices.push_back(def);
        def.slot = 2;
        def.honor_monthly = 7;
        rules->offices.push_back(def);
        first = office(1, 0, holder);
    }

    CharacterId person(DynastyId house) {
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    court::OfficeId office(court::OfficeTypeId type, std::uint32_t locus, CharacterId person) {
        court::Office row;
        row.type = type;
        row.locus = locus;
        row.holder = person;
        row.since = world.today();
        const auto id = world.add_court_office(row);
        REQUIRE(id.has_value());
        return *id;
    }

    Simulation simulation() const {
        Simulation result(world);
        result.add_system(court::make_office_honor_system(rules));
        return result;
    }
};
}  // namespace

TEST_CASE("court office honor: monthly offices aggregate by house without assignment bonuses") {
    Scene s;
    s.office(2, 0, s.holder);
    s.office(1, 1, s.person(kHouse));
    s.office(1, 2, s.person(kOther));
    auto sim = s.simulation();
    sim.tick();
    REQUIRE(sim.pending_internal().size() == 2);
    const auto* change = std::get_if<cmd::AdjustHonorWithReason>(&sim.pending_internal()[0].payload);
    REQUIRE(change != nullptr);
    CHECK(change->dynasty == kHouse);
    CHECK(change->delta == 13);
    CHECK(change->reason == 303);
    sim.tick();
    CHECK(sim.world().dynasties().honor[kHouse.index()] == 13);
    CHECK(sim.world().dynasties().honor[kOther.index()] == 3);
    CHECK(sim.pending_internal().empty());
    sim.run_days(27);
    CHECK(sim.world().dynasties().honor[kHouse.index()] == 13);
    CHECK(sim.world().standing_changes(kHouse).size() == 1);
}

TEST_CASE("court office honor: removing a seat stops subsequent monthly awards") {
    Scene s;
    s.office(2, 0, s.holder);
    REQUIRE(s.world.remove_court_office(s.first));
    auto sim = s.simulation();
    sim.run_days(2);
    CHECK(sim.world().dynasties().honor[kHouse.index()] == 7);
    sim.run_days(30);
    CHECK(sim.world().dynasties().honor[kHouse.index()] == 14);
    CHECK(sim.world().standing_changes(kHouse).size() == 2);
}

TEST_CASE("court office honor: standing command clamps aggregated monthly honor") {
    Scene s;
    s.world.add_honor(kHouse, kMaxHonor - 1);
    auto sim = s.simulation();
    sim.run_days(2);
    CHECK(sim.world().dynasties().honor[kHouse.index()] == kMaxHonor);
    CHECK(sim.world().standing_changes(kHouse).back().reason == 303);
}

TEST_CASE("court office honor: closed and zero yield offices produce no award") {
    Scene s;
    SUBCASE("closed date window") {
        s.rules->offices[0].to_date = Date::from_ymd(1703, 5, 30);
    }
    SUBCASE("removed seat") {
        REQUIRE(s.world.remove_court_office(s.first));
    }
    SUBCASE("zero yield") {
        s.rules->offices[0].honor_monthly = 0;
    }
    auto sim = s.simulation();
    sim.run_days(2);
    CHECK(sim.pending_internal().empty());
    CHECK(sim.world().dynasties().honor[kHouse.index()] == 0);
}

TEST_CASE("court office honor: legacy worlds and missing rules do not award honor") {
    SUBCASE("legacy world") {
        Simulation sim(World{Date::from_ymd(1703, 5, 31), 389});
        sim.add_system(court::make_office_honor_system(std::make_shared<CourtRules>()));
        sim.run_days(2);
        CHECK(sim.pending_internal().empty());
    }
    SUBCASE("missing rules") {
        Scene s;
        Simulation sim(s.world);
        sim.add_system(court::make_office_honor_system(nullptr));
        sim.run_days(2);
        CHECK(sim.world().dynasties().honor[kHouse.index()] == 0);
    }
}
