#include "pat/sim/army/upkeep_cost.hpp"
#include "pat/sim/economy/ledger.hpp"

#include <doctest/doctest.h>

#include <memory>

#include "../src/sim/army/advisor_muster.hpp"
#include "army_route_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;

namespace {
constexpr Owner crown{OwnerKind::Crown, {}};

struct CrownFixture : pat::test::army::MovementFixture {
    CrownFixture() {
        REQUIRE(world.set_province_owner_kind(ProvinceId(0), economy::OwnerKind::Crown));
        REQUIRE(world.add_manpower(crown, 1000) == 1000);
        REQUIRE(world.set_initial_treasury(economy::AccountRef::crown(), 10'000'000));
        for (std::uint32_t p = 0; p < world.provinces().size(); ++p)
            REQUIRE(world.set_group_size(ProvinceId(p), economy::Group::Townsfolk, 20'000) == 20'000);
    }

    std::optional<cmd::RaiseArmy> propose(ProvinceId target = ProvinceId(3)) const {
        const auto before = world.compute_hash();
        const auto proposal = advisor::crown_reinforcement(world, content(), target);
        CHECK(world.compute_hash() == before);
        return proposal;
    }

    std::optional<cmd::RaiseArmy> propose_front() const {
        const auto before = world.compute_hash();
        const auto proposal = advisor::crown_front_replacement(world, content());
        CHECK(world.compute_hash() == before);
        return proposal;
    }

    economy::Kopecks required_money(std::uint32_t size = 0) const {
        const auto& rules = *config.army_rules;
        cmd::RaiseArmy raise{
            OwnerKind::Crown,
            {},
            ProvinceId(0),
            ArmyTag::Regular,
            {size ? size : static_cast<std::uint32_t>(minimum_army_size(rules, ArmyTag::Regular)), 0, 0, 0},
            {}};
        Army trained;
        trained.owner_kind = OwnerKind::Crown;
        trained.tag = ArmyTag::Regular;
        trained.comp = raise.comp;
        trained.quality = static_cast<std::uint8_t>(rules.muster_quality_trained);
        return plan_raise(world, rules, raise).equipment_kop +
               2 * (account_upkeep(world, rules, economy::AccountRef::crown()) + army_upkeep(rules, trained));
    }
};
}  // namespace

TEST_SUITE("army advisor crown muster") {
    TEST_CASE("reserve threshold and minimum regular manpower are both required") {
        CrownFixture fixture;
        REQUIRE(fixture.world.spend_manpower(crown, 1) == 1);
        CHECK_FALSE(fixture.propose());
        REQUIRE(fixture.world.add_manpower(crown, 1) == 1);
        const auto proposal = fixture.propose();
        REQUIRE(proposal);
        CHECK(proposal->owner_kind == OwnerKind::Crown);
        CHECK(proposal->tag == ArmyTag::Regular);
        CHECK(proposal->comp == Composition{500, 0, 0, 0});
        CHECK(check_raise(fixture.world, *fixture.config.army_rules, nullptr, {}, *proposal).empty());

        auto rules = *fixture.config.army_rules;
        rules.limits_min_size = 1500;
        fixture.config.army_rules = std::make_shared<const ArmyRules>(rules);
        CHECK_FALSE(fixture.propose());
        REQUIRE(fixture.world.add_manpower(crown, 500) == 500);
        REQUIRE(fixture.propose());
        CHECK(fixture.propose()->comp == Composition{1500, 0, 0, 0});
    }

    TEST_CASE("equipment must leave two full months for trained recruit existing crown and fortress") {
        CrownFixture fixture;
        auto guard = *fixture.world.find_army(fixture.id);
        guard.owner_kind = OwnerKind::Crown;
        guard.owner = {};
        guard.tag = ArmyTag::Guard;
        REQUIRE(fixture.world.create_army(guard));
        Fortress fortress;
        fortress.province = ProvinceId(0);
        fortress.level = 1;
        fortress.holder = FortHolder::Owner;
        fortress.garrison = fortress.garrison_max = 400;
        fortress.stores_days = 90;
        REQUIRE(fixture.world.set_fortress(fortress));
        const auto needed = fixture.required_money();
        const auto adjustment = needed - 1 - fixture.world.treasury(economy::AccountRef::crown());
        REQUIRE(fixture.world.post_money(
                    economy::AccountRef::crown(), economy::LedgerCode::Adjustment, adjustment) == adjustment);
        CHECK_FALSE(fixture.propose());
        REQUIRE(fixture.world.post_money(economy::AccountRef::crown(), economy::LedgerCode::Adjustment, 1) ==
                1);
        REQUIRE(fixture.propose());
        CHECK(fixture.propose()->tag == ArmyTag::Regular);
    }

    TEST_CASE("a regular crown unit in training prevents duplicate recruiting") {
        CrownFixture fixture;
        auto unit = *fixture.world.find_army(fixture.id);
        unit.owner_kind = OwnerKind::Crown;
        unit.owner = {};
        unit.flags = kArmyTraining;
        unit.ready_on = fixture.world.today() + 10;
        const auto created = fixture.world.create_army(unit);
        REQUIRE(created);
        CHECK_FALSE(fixture.propose());
        CHECK_FALSE(fixture.propose_front());
        unit.id = *created;
        unit.flags = 0;
        unit.ready_on = kNoDate;
        REQUIRE(fixture.world.update_army(unit));
        CHECK(fixture.propose());
        CHECK(fixture.propose_front());
    }

    TEST_CASE("front replacement uses the larger of the regular and contingent minimums") {
        CrownFixture fixture;
        REQUIRE(fixture.world.spend_manpower(crown, 1) == 1);
        CHECK_FALSE(fixture.propose_front());
        REQUIRE(fixture.world.add_manpower(crown, 1) == 1);
        const auto proposal = fixture.propose_front();
        REQUIRE(proposal);
        CHECK(proposal->comp == Composition{1000, 0, 0, 0});
        CHECK(check_raise(fixture.world, *fixture.config.army_rules, nullptr, {}, *proposal).empty());
        // The uprising's minimum formation remains independent of the front call.
        REQUIRE(fixture.propose());
        CHECK(fixture.propose()->comp == Composition{500, 0, 0, 0});

        auto rules = *fixture.config.army_rules;
        rules.front_call_min_size = 1500;
        fixture.config.army_rules = std::make_shared<const ArmyRules>(rules);
        CHECK_FALSE(fixture.propose_front());
        REQUIRE(fixture.world.add_manpower(crown, 1000) == 1000);
        REQUIRE(fixture.propose_front());
        CHECK(fixture.propose_front()->comp == Composition{1500, 0, 0, 0});
        rules.limits_min_size = 2000;
        fixture.config.army_rules = std::make_shared<const ArmyRules>(rules);
        REQUIRE(fixture.propose_front());
        CHECK(fixture.propose_front()->comp == Composition{2000, 0, 0, 0});
    }

    TEST_CASE("front replacement preserves the equipment and two month upkeep boundary") {
        CrownFixture fixture;
        const auto needed = fixture.required_money(1000);
        const auto adjustment = needed - 1 - fixture.world.treasury(economy::AccountRef::crown());
        REQUIRE(fixture.world.post_money(
                    economy::AccountRef::crown(), economy::LedgerCode::Adjustment, adjustment) == adjustment);
        CHECK_FALSE(fixture.propose_front());
        REQUIRE(fixture.world.post_money(economy::AccountRef::crown(), economy::LedgerCode::Adjustment, 1) ==
                1);
        REQUIRE(fixture.propose_front());
    }

    TEST_CASE("an isolated treasury district can raise an abstract front contingent") {
        CrownFixture fixture;
        REQUIRE(fixture.world.set_province_owner_kind(ProvinceId(0), economy::OwnerKind::Church));
        REQUIRE(fixture.world.set_province_owner_kind(ProvinceId(4), economy::OwnerKind::Crown));
        CHECK_FALSE(fixture.propose());
        const auto proposal = fixture.propose_front();
        REQUIRE(proposal);
        CHECK(proposal->province == ProvinceId(4));
    }

    TEST_CASE("nearest reachable treasury district wins with province id breaking ETA ties") {
        CrownFixture fixture;
        REQUIRE(fixture.world.set_province_owner_kind(ProvinceId(2), economy::OwnerKind::Crown));
        REQUIRE(fixture.world.set_province_owner_kind(ProvinceId(4), economy::OwnerKind::Crown));
        const auto nearest = fixture.propose();
        REQUIRE(nearest);
        CHECK(nearest->province == ProvinceId(2));
        const auto tied = fixture.propose(ProvinceId(1));
        REQUIRE(tied);
        CHECK(tied->province == ProvinceId(0));
    }

    TEST_CASE("no legal reachable treasury district and missing content yield no proposal") {
        CrownFixture fixture;
        CHECK_FALSE(fixture.propose(ProvinceId(4)));
        REQUIRE(fixture.world.set_province_owner_kind(ProvinceId(0), economy::OwnerKind::Church));
        CHECK_FALSE(fixture.propose());
        CHECK_FALSE(advisor::crown_reinforcement(fixture.world, {}, ProvinceId(3)));
        CHECK_FALSE(fixture.propose(ProvinceId(99)));
        const World disabled(fixture.world.today(), 7);
        CHECK_FALSE(advisor::crown_reinforcement(disabled, fixture.content(), ProvinceId(3)));
    }
}

TEST_CASE("army advisor: front recruits must survive local supply through training and weekly dispatch") {
    CrownFixture fixture;
    const auto province = ProvinceId(0);
    // MovementFixture seeds 100,000 peasants. Only the townsfolk should supply these troops.
    REQUIRE(fixture.world.set_group_size(province, economy::Group::Peasants, 0) == 0);
    REQUIRE(fixture.world.set_group_size(province, economy::Group::Cossacks, 0) == 0);
    bool expected = false;
    SUBCASE("an empty district loses recruits before dispatch") {
        REQUIRE(fixture.world.set_group_size(province, economy::Group::Townsfolk, 0) == 0);
    }
    SUBCASE("existing troops share the prospective recruit's pool") {
        REQUIRE(fixture.world.set_group_size(province, economy::Group::Townsfolk, 4000) == 4000);
    }
    SUBCASE("a supplied district preserves the full front minimum") {
        expected = true;
    }
    SUBCASE("a safer treasury district wins before the lower province id") {
        REQUIRE(fixture.world.set_group_size(province, economy::Group::Townsfolk, 0) == 0);
        REQUIRE(fixture.world.set_province_owner_kind(ProvinceId(2), economy::OwnerKind::Crown));
        const auto proposal = fixture.propose_front();
        REQUIRE(proposal);
        CHECK(proposal->province == ProvinceId(2));
        return;
    }
    const auto proposal = fixture.propose_front();
    CHECK(proposal.has_value() == expected);
}

TEST_CASE("army advisor: front training supply includes a later seasonal shortage") {
    CrownFixture fixture;
    auto rules = *fixture.config.army_rules;
    for (auto& season : rules.seasons)
        season.supply_pm = 1000;
    // July is abundant today. September is crossed before the 90-day training ends.
    rules.seasons[8].supply_pm = 0;
    fixture.config.army_rules = std::make_shared<const ArmyRules>(rules);
    CHECK_FALSE(fixture.propose_front());
    rules.seasons[8].supply_pm = 1000;
    fixture.config.army_rules = std::make_shared<const ArmyRules>(rules);
    CHECK(fixture.propose_front());
}

TEST_CASE("army advisor: front supply covers the weekly wait after training readiness") {
    CrownFixture fixture;
    auto rules = *fixture.config.army_rules;
    for (auto& season : rules.seasons)
        season.supply_pm = 1000;
    // The July 2 recruit finishes 90 days on September 30. Supply must also
    // cover the Ready receipt and the next Monday, after October has begun.
    rules.supply_attrition_below_x100 = 10'000;
    rules.seasons[9].supply_pm = 0;
    fixture.config.army_rules = std::make_shared<const ArmyRules>(rules);
    CHECK_FALSE(fixture.propose_front());
}
