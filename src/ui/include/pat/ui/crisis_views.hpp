#pragma once

#include "pat/ui/crisis_actions.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pat::ui {

/// A recorded contribution is smoothed. The optional calculation is today's input before
/// the weight and inertia, not the value that was applied a month ago.
struct StabilityComponentView {
    std::string label;
    std::string reason;
    std::int32_t contribution_x100 = 0;
    std::int32_t weight_pm = 0;
    std::int32_t target_x100 = 0;
    std::optional<std::int32_t> input_x100;
    Explanation input;
};

struct CrisisCondition {
    std::string label;
    bool met = false;
    std::string value;
};

struct ProjectView {
    std::string name;
    std::string description;
    bool assigned = false;
    std::int32_t level = 0;
    std::int32_t months = 0;
    Explanation factors;
    std::int64_t upkeep_kop = 0;
    Explanation upkeep;
};

struct RealmWarning {
    std::string text;
    bool urgent = false;
};

struct SuspicionView {
    std::int32_t value_x100 = 0;
    std::uint8_t band = 0;
    std::string band_name;
    std::optional<std::int32_t> monthly_delta_x100;
    Explanation monthly;
};

struct RealmStateView {
    bool available = false;
    std::int32_t stability_x100 = 0;
    std::int32_t delta_month_x100 = 0;
    std::int32_t base_x100 = 0;
    std::int32_t legacy_x100 = 0;
    std::int32_t clamp_x100 = 0;
    std::uint8_t band = 0;
    std::string band_name;
    std::string band_hint;
    Explanation stability;
    std::array<StabilityComponentView, 8> components{};
    std::uint8_t phase = 0;
    std::uint8_t max_phase = 0;
    std::string phase_name;
    std::string phase_hint;
    std::int32_t days_in_phase = 0;
    std::string next_recalc;
    bool window_open = false;
    std::array<CrisisCondition, 5> conditions{};
    CrisisPerson emperor;
    std::int32_t authority_x100 = 0;
    std::string health;
    bool protected_now = false;
    std::string protected_until;
    std::array<ProjectView, 3> agenda{};
    std::vector<RealmWarning> warnings;
    std::optional<SuspicionView> my_suspicion;
    bool can_open_throne = false;
    bool can_open_plots = false;
    std::uint32_t ready_coup = 0;
};

struct CrisisNotice {
    std::string date;
    std::string text;
    bool critical = false;
};

/// The journal acknowledges a prefix. Expose every unread item in that prefix, including
/// those that did not stop the clock. The view is empty if nothing requires a pause.
struct CrisisBulletin {
    std::vector<CrisisNotice> rows;
    std::uint32_t through = 0;
};

struct StabilityMapView {
    bool available = false;
    std::string title;
    std::string legend;
    std::int32_t stability_x100 = 0;
    std::string band_name;
    std::vector<std::uint32_t> colours;
};

}  // namespace pat::ui
