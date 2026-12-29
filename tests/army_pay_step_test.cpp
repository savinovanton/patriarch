#include "pat/sim/army/upkeep.hpp"

#include <doctest/doctest.h>

#include "../src/sim/army/attrition_internal.hpp"

using namespace pat::sim;
using namespace pat::sim::army;

namespace {

Army regiment() {
    Army unit;
    unit.id = 7;
    unit.owner_kind = OwnerKind::Dynasty;
    unit.owner = DynastyId(0);
    unit.tag = ArmyTag::Regular;
    unit.pos_kind = PosKind::InProvince;
    unit.province = unit.home = ProvinceId(0);
    unit.comp = {1800, 200, 0, 0};
    unit.quality = 55;
    unit.morale_x100 = 8000;
    unit.supply_x100 = 9000;
    return unit;
}

}  // namespace

TEST_CASE("army pay MIL-A5: three unpaid months preserve the documented morale and desertion sequence") {
    const auto rules = ArmyRules::defaults();
    auto unit = regiment();
    const auto first = pay_step(rules, unit, true);
    CHECK(first.army == unit.id);
    CHECK(first.supply_x100 == unit.supply_x100);
    CHECK(first.arrears == 1);
    CHECK(first.morale_delta == -1000);
    CHECK(first.loss == Composition{});
    unit = attrition::aftermath(rules, unit, first);
    CHECK(unit.morale_x100 == 7000);
    CHECK(unit.size() == 2000);

    const auto second = pay_step(rules, unit, true);
    CHECK(second.arrears == 2);
    CHECK(second.morale_delta == -1500);
    CHECK(army_size(second.loss) == 60);
    unit = attrition::aftermath(rules, unit, second);
    CHECK(unit.morale_x100 == 5500);
    CHECK(unit.size() == 1940);

    const auto third = pay_step(rules, unit, true);
    CHECK(third.arrears == 3);
    CHECK(first.flags_set == 0);
    CHECK(second.flags_set == 0);
    CHECK(third.flags_set == kArmyUnreliable);
    CHECK(third.morale_delta == -2000);
    CHECK(army_size(third.loss) == 155);
    unit = attrition::aftermath(rules, unit, third);
    CHECK(unit.morale_x100 == 3500);
    CHECK(unit.size() == 1785);
    CHECK((unit.flags & kArmyUnreliable) != 0);
    CHECK(pay_step(rules, unit, true).flags_set == 0);
}

TEST_CASE("army pay: repayment resets arrears and clears existing unreliability only after morale recovers") {
    const auto rules = ArmyRules::defaults();
    auto unit = regiment();
    unit.pay_arrears_months = 3;
    unit.flags = kArmyUnreliable | kArmyTraining;
    unit.morale_x100 = 3500;

    unit.supply_x100 = 6999;
    const auto hungry = pay_step(rules, unit, false);
    CHECK(hungry.arrears == 0);
    CHECK(hungry.morale_delta == 0);
    CHECK(hungry.flags_clear == 0);
    CHECK(hungry.loss == Composition{});

    unit.supply_x100 = 7000;
    const auto supplied = pay_step(rules, unit, false);
    CHECK(supplied.arrears == 0);
    CHECK(supplied.morale_delta == 500);
    CHECK(supplied.flags_clear == kArmyUnreliable);
    CHECK(supplied.loss == Composition{});
    const auto recovered = attrition::aftermath(rules, unit, supplied);
    CHECK(recovered.morale_x100 == 4000);
    CHECK(recovered.flags == kArmyTraining);

    unit.morale_x100 = 3499;
    const auto just_below = pay_step(rules, unit, false);
    CHECK(just_below.morale_delta == 500);
    CHECK(just_below.flags_clear == 0);

    unit.morale_x100 = 4000;
    unit.supply_x100 = 0;
    CHECK(pay_step(rules, unit, false).flags_clear == kArmyUnreliable);
    unit.morale_x100 = 10000;
    CHECK(pay_step(rules, unit, true).flags_clear == 0);
}

TEST_CASE("army pay: the consecutive unpaid counter saturates at 255 and repayment resets it") {
    const auto rules = ArmyRules::defaults();
    auto unit = regiment();
    unit.pay_arrears_months = 254;
    unit.morale_x100 = 10000;
    const auto first = pay_step(rules, unit, true);
    CHECK(first.arrears == 255);
    CHECK(first.morale_delta == -2000);
    CHECK(army_size(first.loss) == 160);
    unit = attrition::aftermath(rules, unit, first);
    const auto second = pay_step(rules, unit, true);
    CHECK(second.arrears == 255);
    CHECK(second.morale_delta == -2000);
    CHECK(army_size(second.loss) == 147);
    unit = attrition::aftermath(rules, unit, second);
    CHECK(pay_step(rules, unit, false).arrears == 0);
}

TEST_CASE("army pay: extra low morale desertion uses morale after the monthly adjustment") {
    const auto rules = ArmyRules::defaults();
    auto unit = regiment();
    unit.morale_x100 = 4000;
    CHECK(pay_step(rules, unit, true).loss == Composition{});  // Reaches exactly 30 points.
    unit.morale_x100 = 3500;
    CHECK(army_size(pay_step(rules, unit, true).loss) == 20);  // Reaches 25 points.
    unit.morale_x100 = 3000;
    unit.pay_arrears_months = 1;
    CHECK(army_size(pay_step(rules, unit, true).loss) == 120);  // Month two plus low morale.
    unit.morale_x100 = 2500;
    unit.pay_arrears_months = 2;
    CHECK(army_size(pay_step(rules, unit, true).loss) == 260);  // Month three plus low morale.

    unit.morale_x100 = 2000;
    unit.supply_x100 = 7000;
    const auto paid = pay_step(rules, unit, false);
    CHECK(paid.arrears == 0);
    CHECK(paid.morale_delta == 500);
    CHECK(army_size(paid.loss) == 20);
    unit.supply_x100 = 6999;
    CHECK(army_size(pay_step(rules, unit, false).loss) == 40);
}

TEST_CASE("army pay: morale and combined desertion clamp at their maximum and minimum") {
    auto rules = ArmyRules::defaults();
    auto unit = regiment();
    unit.morale_x100 = 9900;
    CHECK(pay_step(rules, unit, false).morale_delta == 100);
    unit.morale_x100 = 10000;
    CHECK(pay_step(rules, unit, false).morale_delta == 0);
    unit.morale_x100 = 500;
    unit.pay_arrears_months = 2;
    const auto bottom = pay_step(rules, unit, true);
    CHECK(bottom.morale_delta == -500);
    CHECK(army_size(bottom.loss) == 280);

    rules.arrears[3].morale = -10000;
    rules.arrears[3].desert = 1000;
    rules.upkeep_desert_morale_factor = 100;
    const auto all = pay_step(rules, unit, true);
    CHECK(all.morale_delta == -500);
    CHECK(all.loss == unit.comp);
    rules.upkeep_paid_regen_x100 = 10000;
    unit.morale_x100 = 100;
    CHECK(pay_step(rules, unit, false).morale_delta == 9900);
}

TEST_CASE("army pay: levies and rebels are exempt from arrears morale losses and flag changes") {
    const auto rules = ArmyRules::defaults();
    for (const bool rebels : {false, true}) {
        auto unit = regiment();
        unit.tag = rebels ? ArmyTag::Insurgents : ArmyTag::Levy;
        if (rebels) {
            unit.owner_kind = OwnerKind::Rebels;
            unit.owner = {};
        }
        unit.pay_arrears_months = 2;
        unit.morale_x100 = 100;
        unit.flags = kArmyUnreliable;
        for (const bool unpaid : {false, true}) {
            const auto entry = pay_step(rules, unit, unpaid);
            CHECK(entry.army == unit.id);
            CHECK(entry.supply_x100 == unit.supply_x100);
            CHECK(entry.arrears == 2);
            CHECK(entry.morale_delta == 0);
            CHECK(entry.loss == Composition{});
            CHECK(entry.flags_set == 0);
            CHECK(entry.flags_clear == 0);
        }
    }
}

TEST_CASE("army pay: equal loss remainders choose earlier branches deterministically") {
    auto rules = ArmyRules::defaults();
    for (auto& branch : rules.branches)
        branch.vuln = 1000;
    auto unit = regiment();
    unit.pay_arrears_months = 1;
    unit.comp = {10, 10, 10, 10};
    const auto one = pay_step(rules, unit, true);
    CHECK(one.loss == Composition{1, 0, 0, 0});
    CHECK(one == pay_step(rules, unit, true));
    unit.comp = {25, 25, 25, 25};
    CHECK(pay_step(rules, unit, true).loss == Composition{1, 1, 1, 0});
}
