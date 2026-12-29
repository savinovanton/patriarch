#include "pat/sim/ai/view.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/economy/administrator.hpp"
#include "pat/sim/traits.hpp"

#include <doctest/doctest.h>

#include "ai_fixture.hpp"
#include "world_fixture.hpp"

namespace {
using namespace pat;
using namespace pat::sim;
using core::Fixed32;
constexpr DynastyId kHouse(1);
constexpr ProvinceId kProvince(1);

struct Scene : test::dynasty_ai::Fixture {
    CharacterId candidate(int stewardship = 16,
                          int piety = 75,
                          DynastyId house = kHouse,
                          Date birth = Date::from_ymd(1670, 1, 1)) {
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = birth;
        init.skills[static_cast<std::size_t>(Skill::Stewardship)] = Fixed32::from_int(stewardship);
        init.piety = Fixed32::from_int(piety);
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }
    void control(ProvinceId province, int points) {
        economy::Administration state;
        state.control = Fixed32::from_int(points);
        state.corruption = world.economy().provinces.corruption[province.index()];
        economy::apply_province_administration(world, province, state);
    }
    auto order() const { return ai::AiView(world, kHouse, rules).administrator_order(); }
};

TEST_CASE("ai estate administration: one legal pure choice prioritizes control and stable ids") {
    Scene s;
    const auto first = s.candidate();
    (void)s.candidate();         // Equal quality: the lower character id wins.
    (void)s.candidate(15, 100);  // Equal combined quality: control skill breaks the tie.
    const auto busy = s.candidate(20, 100);
    REQUIRE(s.world.set_province_administrator(ProvinceId(2), busy));
    const auto lower = s.world.create_province({}, kHouse, Fixed32::from_int(100));
    const auto equal = s.world.create_province({}, kHouse, Fixed32::from_int(100));
    s.control(kProvince, 60);
    s.control(lower, 20);
    s.control(equal, 20);
    s.control(ProvinceId(0), 0);  // A foreign vacancy is irrelevant.
    const auto before = s.world.compute_hash();
    const auto order = s.order();
    REQUIRE(order);
    CHECK(order->province == lower);
    CHECK(order->administrator == first);
    CHECK(s.order() == order);
    CHECK(s.world.compute_hash() == before);
    REQUIRE(validate(s.world, Command{kHouse, *order}));
    apply(s.world, Command{kHouse, *order});
    CHECK(s.world.economy().provinces.administrator[lower.index()] == first);
    CHECK(s.world.economy().provinces.administrator[2] == busy);
    test::require_valid(s.world);
}

TEST_CASE("ai estate administration: unsuitable candidates never replace the neutral profile") {
    Scene s;
    SUBCASE("neutral profile") {
        (void)s.candidate(10, 50);
    }
    SUBCASE("integrity below neutral despite excellent stewardship") {
        (void)s.candidate(20, 0);
    }
    SUBCASE("stewardship below neutral despite excellent integrity") {
        (void)s.candidate(9, 100);
    }
    SUBCASE("foreign house") {
        (void)s.candidate(20, 100, DynastyId(2));
    }
    SUBCASE("minor") {
        (void)s.candidate(20, 100, kHouse, Date::from_ymd(1695, 1, 1));
    }
    SUBCASE("dead") {
        const auto dead = s.candidate(20, 100);
        REQUIRE(s.world.die(dead, CauseOfDeath::Illness));
    }
    SUBCASE("tonsured") {
        const auto monk = s.candidate(20, 100);
        REQUIRE(s.world.set_family_status({monk, family::kPersonTonsured, s.world.today()}));
        REQUIRE_FALSE(validate(s.world, Command{kHouse, cmd::AssignProvinceAdministrator{kProvince, monk}}));
    }
    SUBCASE("already assigned in another province") {
        const auto busy = s.candidate(20, 100);
        REQUIRE(s.world.set_province_administrator(ProvinceId(2), busy));
    }
    const auto before = s.world.compute_hash();
    CHECK_FALSE(s.order());
    CHECK(s.world.compute_hash() == before);
}

TEST_CASE("ai estate administration: E7 effective skills and E10 profile modifiers decide quality") {
    Scene s;
    (void)s.candidate(12, 50);
    const auto modified = s.candidate(10, 50);
    TraitCatalog traits;
    TraitDef trait;
    trait.id = 42;
    trait.key = "steward";
    trait.skill_modifiers[static_cast<std::size_t>(Skill::Stewardship)] = Fixed32::from_int(2);
    trait.attribute_modifiers[static_cast<std::size_t>(CharacterAttribute::Piety)] = Fixed32::from_int(20);
    traits.definitions.push_back(trait);
    REQUIRE(s.world.set_character_traits(modified, std::array<std::uint16_t, 1>{42}));
    auto court = CourtRules::defaults();
    court.administrator_traits = {{42, 3, 10}};
    const CommandContent content{.traits = &traits, .court = &court};
    const auto before = s.world.compute_hash();
    const auto order = ai::AiView(s.world, kHouse, s.rules, nullptr, nullptr, &content).administrator_order();
    REQUIRE(order);
    CHECK(order->administrator == modified);
    CHECK(s.world.compute_hash() == before);
    CHECK(validate(s.world, Command{kHouse, *order}, content));
}

TEST_CASE("ai estate administration: an invalid best profile does not hide a legal adult candidate") {
    Scene s;
    const auto legal = s.candidate(16, 75, kHouse, Date::from_ymd(1687, 1, 1));
    const auto monk = s.candidate(20, 100);
    REQUIRE(s.world.set_family_status({monk, family::kPersonTonsured, s.world.today()}));
    const auto order = s.order();
    REQUIRE(order);
    CHECK(order->administrator == legal);
    CHECK(validate(s.world, Command{kHouse, *order}));
}

TEST_CASE("ai estate administration: existing assignments and invalid starting states emit nothing") {
    Scene s;
    const auto person = s.candidate(20, 100);
    SUBCASE("occupied own province") {
        REQUIRE(s.world.set_province_administrator(kProvince, person));
    }
    SUBCASE("no own dynasty province") {
        REQUIRE(s.world.set_province_owner_kind(kProvince, economy::OwnerKind::Crown));
    }
    SUBCASE("invalid viewer") {
        CHECK_FALSE(ai::AiView(s.world, DynastyId{}, s.rules).administrator_order());
        CHECK_FALSE(ai::AiView(s.world, DynastyId(999), s.rules).administrator_order());
        return;
    }
    SUBCASE("world without economy") {
        World world{Date::from_ymd(1703, 1, 1), 123};
        const auto house = world.create_dynasty({});
        REQUIRE(world.create_province({}, house, Fixed32::from_int(100)).valid());
        CHECK_FALSE(ai::AiView(world, house, s.rules).administrator_order());
        return;
    }
    const auto before = s.world.compute_hash();
    CHECK_FALSE(s.order());
    CHECK(s.world.compute_hash() == before);
}
}  // namespace
