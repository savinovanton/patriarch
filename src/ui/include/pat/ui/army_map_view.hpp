#pragma once

#include "pat/ui/explanation.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pat::ui {

enum class MilitaryMapSide : std::uint8_t { House, Crown, Rebels };

struct ArmyMapStackView {
    std::uint32_t map_province = 0;
    MilitaryMapSide side = MilitaryMapSide::House;
    std::uint32_t owner_id = 0;
    std::string owner;
    bool own = false;
    bool marching = false;
    std::vector<std::uint32_t> armies;
    std::array<std::uint64_t, 4> composition{};
    std::uint64_t people = 0;
    [[nodiscard]] bool operator==(const ArmyMapStackView&) const = default;
};

struct ArmyMapRouteView {
    std::uint32_t army = 0;
    /// Ordered map ids, including the origin. Foreign orders never enter this view.
    std::vector<std::uint32_t> map_provinces;
    bool marching = false;
    std::string arrival;
    [[nodiscard]] bool operator==(const ArmyMapRouteView&) const = default;
};

struct ArmyMapSupplyView {
    std::int64_t limit = 0;
    std::int64_t visible_need = 0;
    std::int32_t cover_pm = 1000;
    /// Omitted if a contributing regiment is hidden; otherwise this is the applied allocation.
    std::string scope;
    Explanation breakdown;
    [[nodiscard]] bool operator==(const ArmyMapSupplyView&) const = default;
};

struct ArmyMapFortressView {
    std::uint8_t level = 0;
    std::uint16_t wall_pm = 0;
    std::uint32_t garrison = 0;
    bool rebel_held = false;
    [[nodiscard]] bool operator==(const ArmyMapFortressView&) const = default;
};

struct ArmyMapSiegeView {
    std::uint32_t siege = 0;
    std::uint16_t progress_pm = 0;
    bool breached = false;
    bool starving = false;
    std::string besieger;
    [[nodiscard]] bool operator==(const ArmyMapSiegeView&) const = default;
};

struct MilitaryMapProvinceView {
    std::uint32_t map_province = 0;
    std::string name;
    std::optional<ArmyMapSupplyView> supply;
    std::optional<ArmyMapFortressView> fortress;
    std::optional<ArmyMapSiegeView> siege;
    std::optional<std::int32_t> unrest_x100;
    [[nodiscard]] bool operator==(const MilitaryMapProvinceView&) const = default;
};

struct MapMarkersView {
    bool available = false;
    std::string title;
    std::string supply_label;
    std::string fortification_label;
    std::string unrest_label;
    std::vector<ArmyMapStackView> stacks;
    std::vector<ArmyMapRouteView> routes;
    /// Only visible provinces, in ascending map-id order. Map id zero is never emitted.
    std::vector<MilitaryMapProvinceView> provinces;
    [[nodiscard]] bool operator==(const MapMarkersView&) const = default;
};

}  // namespace pat::ui
