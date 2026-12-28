#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "ai_only.hpp"

namespace pat::simcli {
enum class Domain : std::size_t { Family, Court, Crisis, Economy, Army, Other, Count };
inline constexpr std::array<std::string_view, static_cast<std::size_t>(Domain::Count)> kDomains{
    "family", "court", "crisis", "economy", "army", "other"};
using DomainCounts = std::array<std::uint64_t, kDomains.size()>;

/// One of the actual managed houses. Game scoring and the calibration cohort are independent.
/// Calibration uses initially landed scored houses; every managed house retains invariant checks.
struct HouseRecord {
    std::uint32_t id = 0;
    std::string key;
    int archetype = 0;
    int tier = 0;
    bool scored = false;
    bool balance_cohort = false;
    bool autopilot = false;
    DomainCounts domains{};
    std::uint64_t commands = 0;
    int honor_start = 0;
    int honor_end = 0;
    int extinct_day = -1;
    int stalled = 0;
    int longest_idle_days = 0;
    int bankrupt_years = 0;
    // Realized provincial income only. Slot counts distinguish wider territory from higher yield.
    int tax_start = 0;
    int tax_end = 0;
    int tax_raises = 0;
    int tax_cuts = 0;
    int tax_days_above_start = 0;
    std::int64_t estate_income_first_year_kop = 0;
    std::int64_t estate_income_last_year_kop = 0;
    std::uint64_t estate_slots_first_year = 0;
    std::uint64_t estate_slots_last_year = 0;
    std::int64_t debt_start_kop = 0;
    std::int64_t debt_peak_kop = 0;
    std::int64_t debt_end_kop = 0;
    std::uint64_t riots = 0;
    std::uint64_t riots_above_start_tax = 0;
    std::uint64_t uprisings = 0;
    int proposals = 0;
    int weddings = 0;

    // The final boundary applies the last day's orders but adds no further days in the window.
    void observe_finances(int tax, std::int64_t debt_kop, bool counted_day) {
        tax_raises += tax > tax_end ? 1 : 0;
        tax_cuts += tax < tax_end ? 1 : 0;
        tax_days_above_start += counted_day && tax > tax_start ? 1 : 0;
        tax_end = tax;
        debt_end_kop = debt_kop;
        debt_peak_kop = std::max(debt_peak_kop, debt_end_kop);
    }
};
struct CampaignRecord {
    std::uint64_t seed = 0;
    std::uint64_t rules_hash = 0;
    std::uint64_t content_hash = 0;
    std::uint64_t command_hash = 0;
    std::uint64_t commands = 0;
    std::uint64_t passes = 0;
    std::uint64_t partial = 0;
    std::uint64_t wu = 0;
    std::uint64_t peak_wu = 0;
    std::uint64_t wu_available = 0;
    std::uint64_t deadline_deferrals = 0;
    int overdue_days = 0;
    int over_budget = 0;
    int days = 0;
    std::uint32_t emit_rejected = 0;
    std::uint64_t race_rejected = 0;
    std::uint32_t weddings = 0;
    std::uint32_t plots = 0;
    std::uint32_t denouncements = 0;
    int first_window_day = -1;
    std::uint64_t coups = 0;
    std::uint32_t coups_won = 0;
    std::uint32_t coups_partial = 0;
    std::uint32_t coups_failed = 0;
    std::uint32_t plots_exposed = 0;
    std::uint64_t player_proposals = 0;
    int player_inbox_peak = 0;
    int stability_zero_max_days = 0;
    int stability_full_max_days = 0;
    std::vector<HouseRecord> houses;
};

struct AiOnlyReport {
    std::string text;
    std::vector<std::string> violations;
};

[[nodiscard]] AiOnlyReport render_ai_only(const AiOnlyOptions& options,
                                          const std::vector<CampaignRecord>& worlds);
}  // namespace pat::simcli
