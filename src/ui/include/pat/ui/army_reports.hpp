#pragma once

#include "pat/ui/explanation.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace pat::ui {

struct BattleBranchView {
    std::string label;
    std::uint32_t before = 0, lost = 0;
    std::string strength, losses;
    bool operator==(const BattleBranchView&) const = default;
};

struct BattleSideReportView {
    std::uint32_t army = 0;
    std::string owner, commander, fate;
    std::string morale_before, morale_after;
    bool winner = false;
    std::int64_t power = 0;
    std::uint64_t people = 0, lost = 0;
    std::string strength, losses;
    std::array<BattleBranchView, 4> branches;
    Explanation power_explanation, losses_explanation;
    bool operator==(const BattleSideReportView&) const = default;
};

struct BattleDecidingFactorView {
    std::uint16_t code = 0;
    std::int64_t contribution = 0;
    std::string label, value;
    bool operator==(const BattleDecidingFactorView&) const = default;
};

/// Historical values remain valid after the participating armies disappear.
struct BattleReportView {
    std::uint32_t report = 0;
    std::string date, province, kind, retreat_to;
    std::uint8_t winner_side = 0;
    std::uint16_t p_win_pm = 0;
    std::string probability;
    Explanation probability_explanation;
    std::array<BattleSideReportView, 2> sides;
    std::vector<BattleDecidingFactorView> deciding_factors;
    bool operator==(const BattleReportView&) const = default;
};

struct FrontContributionView {
    std::int32_t points_x100 = 0;
    std::uint32_t lost = 0;
    std::string points, losses, since;
    bool refusal_charged = false;
    bool operator==(const FrontContributionView&) const = default;
};

/// Public force totals and the viewer's service only; contains no foreign unit identities.
struct FrontView {
    std::uint8_t front = 0, state_code = 0;
    std::string state, state_since;
    std::int32_t pressure_x100 = 0, enemy_x100 = 0, fatigue_x100 = 0;
    std::string pressure, enemy, fatigue;
    std::uint64_t people = 0, own_people = 0;
    std::int64_t power = 0, defence = 0;
    std::string strength, own_strength, power_value, defence_value;
    FrontContributionView contribution;
    bool summoned = false, summons_satisfied = false, summons_overdue = false;
    std::string call_since, call_deadline, summons;
    bool operator==(const FrontView&) const = default;
};

}  // namespace pat::ui
