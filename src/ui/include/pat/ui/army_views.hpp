#pragma once

#include "pat/ui/army_window.hpp"
#include "pat/ui/explanation.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pat::ui {

using CommanderView = ArmyCommander;

struct RegimentRow {
    std::uint32_t id = 0;
    std::string title;
    std::string owner;
    std::string location;
    std::string commander;
    std::string orders;
    std::array<std::uint32_t, 4> composition{};
    std::uint64_t strength = 0;
    std::int32_t morale_x100 = 0;
    std::int32_t supply_x100 = 0;
    unsigned arrears_months = 0;
    std::vector<std::string> warnings;
};

struct ArmyListView {
    bool available = false;
    std::vector<RegimentRow> units;
    std::uint64_t troops = 0;
    std::int64_t upkeep_kop = 0;
};

struct ArmySupplyView {
    std::int64_t limit = 0;
    std::int64_t need = 0;
    std::int32_t shortage_pm = 0;
    std::int32_t tomorrow_x100 = 0;
    std::int32_t days_to_losses = -1;
    Explanation capacity;
    Explanation attrition;
};

struct ArmyMoveView {
    std::uint32_t target = 0;
    std::string destination;
    std::string denial;
    std::optional<std::int32_t> days;
    std::string arrival;
    std::int32_t end_supply_x100 = 0;
    std::optional<ArmySupplyView> supply;
    std::int32_t first_leg_days = 0;
    std::string limiting_branch;
    std::string speed;
    Explanation first_leg;
    /// Known engagements have a single exact M1 estimate. Absence means no visible opponent.
    std::optional<std::uint16_t> victory_pm;
    Explanation probability;
};

struct SiegeView {
    std::uint32_t id = 0;
    std::uint32_t province = 0;
    std::string place;
    std::string stage;
    std::string besieger;
    std::uint32_t garrison = 0;
    unsigned level = 0;
    unsigned wall_pm = 0;
    unsigned progress_pm = 0;
    unsigned stores_days = 0;
    std::uint32_t besieger_losses = 0;
    std::uint32_t garrison_losses = 0;
    std::optional<unsigned> weeks_to_surrender;
    unsigned next_progress_pm = 0;
    Explanation progress;
    bool ordered = false;
    bool can_assault = false;
    std::string denial;
    std::optional<std::uint16_t> victory_pm;
    std::optional<std::int32_t> loss_multiplier_pm;
    Explanation assault;
};

struct ArmyView {
    RegimentRow row;
    ArmySnapshot panel;
    unsigned quality = 0;
    unsigned experience = 0;
    std::int64_t upkeep_kop = 0;
    Explanation upkeep;
    std::optional<ArmySupplyView> supply;
    std::optional<SiegeView> siege;
    std::vector<ArmyMoveView> destinations;
    std::string front_denial;
    bool on_front = false;
};

}  // namespace pat::ui
