#include "ai_statistics.hpp"

#include "pat/core/json_reader.hpp"

#include <algorithm>
#include <format>
#include <optional>
#include <utility>

namespace pat::simcli {
namespace {

struct Field {
    std::string name;
    std::string value;
    bool quoted = false;
};
using Fields = std::vector<Field>;

template <class T>
Field number(std::string_view name, T value) {
    return {std::string(name), std::format("{}", value), false};
}

Field text(std::string_view name, std::string_view value) {
    return {std::string(name), std::string(value), true};
}

std::string object(const Fields& fields) {
    std::string result = "{";
    for (const auto& field : fields) {
        if (result.size() != 1)
            result += ',';
        result += core::json_quote(field.name) + ':';
        result += field.quoted ? core::json_quote(field.value) : field.value;
    }
    return result + '}';
}

std::string csv_quote(std::string_view value) {
    if (value.find_first_of(",\"\r\n") == std::string_view::npos)
        return std::string(value);
    std::string result = "\"";
    for (const char c : value) {
        if (c == '"')
            result += '"';
        result += c;
    }
    return result + '"';
}

void csv_fields(std::string& output,
                std::string_view record,
                std::string_view seed,
                std::string_view house,
                std::string_view metric,
                const Fields& fields) {
    for (const auto& field : fields) {
        output += std::format("{},{},{},{},{},{}\n",
                              record,
                              seed,
                              house,
                              metric,
                              csv_quote(field.name),
                              csv_quote(field.value));
    }
}

struct Ratio {
    std::uint64_t numerator = 0;
    std::uint64_t denominator = 1;
};

// Compare fractions exactly without overflowing cross products or introducing rounded rates.
int compare(Ratio a, Ratio b) {
    bool inverted = false;
    for (;;) {
        const auto whole_a = a.numerator / a.denominator;
        const auto whole_b = b.numerator / b.denominator;
        if (whole_a != whole_b) {
            const int result = whole_a < whole_b ? -1 : 1;
            return inverted ? -result : result;
        }
        const auto remainder_a = a.numerator % a.denominator;
        const auto remainder_b = b.numerator % b.denominator;
        if (remainder_a == 0 || remainder_b == 0) {
            const int result = remainder_a == remainder_b ? 0 : (remainder_a == 0 ? -1 : 1);
            return inverted ? -result : result;
        }
        a = {a.denominator, remainder_a};
        b = {b.denominator, remainder_b};
        inverted = !inverted;
    }
}

enum class Applicability { Always, Balance, Autopilot, FourHouses };

struct Threshold {
    std::string_view name;
    std::string_view scope;
    std::optional<Ratio> minimum;
    std::optional<Ratio> maximum;
    Applicability applicability = Applicability::Always;
};

// The proposed acceptance limits in ai-model.md section 16.2. No balance limits are inferred
// from a short smoke run, a different difficulty, or houses outside the opening calibration cohort.
constexpr std::array kThresholds{
    Threshold{
        "family_per_house_year", "calibration_houses", Ratio{1, 2}, Ratio{3, 1}, Applicability::Balance},
    Threshold{"court_per_house_year", "calibration_houses", Ratio{1, 1}, Ratio{8, 1}, Applicability::Balance},
    Threshold{
        "crisis_per_house_year", "calibration_houses", Ratio{0, 1}, Ratio{6, 1}, Applicability::Balance},
    Threshold{
        "economy_per_house_year", "calibration_houses", Ratio{2, 1}, Ratio{12, 1}, Applicability::Balance},
    Threshold{"army_per_house_year", "calibration_houses", Ratio{0, 1}, Ratio{6, 1}, Applicability::Balance},
    Threshold{"stalls", "all_managed_houses", std::nullopt, Ratio{0, 1}},
    Threshold{"emit_rejected", "all_worlds", std::nullopt, Ratio{0, 1}},
    Threshold{"race_rejected_ratio", "all_commands", std::nullopt, Ratio{2, 100}},
    Threshold{"over_budget_days", "all_worlds", std::nullopt, Ratio{0, 1}},
    Threshold{"partial_pass_ratio", "all_passes", std::nullopt, Ratio{10, 100}},
    Threshold{
        "extinct_house_ratio", "calibration_houses", std::nullopt, Ratio{15, 100}, Applicability::Balance},
    Threshold{"strongest_honor_share",
              "worst_four_calibration_house_world",
              std::nullopt,
              Ratio{50, 100},
              Applicability::FourHouses},
    Threshold{"bankrupt_house_year_ratio",
              "calibration_house_years",
              std::nullopt,
              Ratio{5, 100},
              Applicability::Balance},
    Threshold{"player_proposals_per_world_year",
              "all_worlds",
              Ratio{2, 10},
              Ratio{15, 10},
              Applicability::Autopilot},
    Threshold{"player_inbox_peak", "all_worlds", std::nullopt, Ratio{2, 1}, Applicability::Autopilot},
};

struct Metric {
    Fields fields;
    bool failed = false;
    std::string failure;
};

Fields house_fields(const HouseRecord& house) {
    Fields result{number("id", house.id),
                  text("key", house.key),
                  number("archetype", house.archetype),
                  number("tier", house.tier),
                  number("scored", house.scored),
                  number("balance_cohort", house.balance_cohort),
                  number("autopilot", house.autopilot),
                  number("commands", house.commands),
                  number("honor_start", house.honor_start),
                  number("honor_end", house.honor_end),
                  number("extinct_day", house.extinct_day),
                  number("stalled", house.stalled),
                  number("longest_idle_days", house.longest_idle_days),
                  number("bankrupt_years", house.bankrupt_years),
                  number("tax_start", house.tax_start),
                  number("tax_end", house.tax_end),
                  number("tax_raises", house.tax_raises),
                  number("tax_cuts", house.tax_cuts),
                  number("tax_days_above_start", house.tax_days_above_start),
                  number("estate_income_first_year_kop", house.estate_income_first_year_kop),
                  number("estate_income_last_year_kop", house.estate_income_last_year_kop),
                  number("estate_slots_first_year", house.estate_slots_first_year),
                  number("estate_slots_last_year", house.estate_slots_last_year),
                  number("debt_start_kop", house.debt_start_kop),
                  number("debt_peak_kop", house.debt_peak_kop),
                  number("debt_end_kop", house.debt_end_kop),
                  number("riots", house.riots),
                  number("riots_above_start_tax", house.riots_above_start_tax),
                  number("uprisings", house.uprisings),
                  number("proposals", house.proposals),
                  number("weddings", house.weddings)};
    std::size_t commanded_domains = 0;
    for (std::size_t i = 0; i < kDomains.size(); ++i) {
        result.push_back(number(kDomains[i], house.domains[i]));
        commanded_domains += house.domains[i] != 0 ? 1U : 0U;
    }
    result.push_back(number("commanded_domains", commanded_domains));
    return result;
}

Fields world_fields(const CampaignRecord& world) {
    return {number("seed", world.seed),
            text("rules_hash", std::format("{:016x}", world.rules_hash)),
            text("content_hash", std::format("{:016x}", world.content_hash)),
            text("command_hash", std::format("{:016x}", world.command_hash)),
            number("commands", world.commands),
            number("passes", world.passes),
            number("partial", world.partial),
            number("wu", world.wu),
            number("peak_wu", world.peak_wu),
            number("wu_available", world.wu_available),
            number("deadline_deferrals", world.deadline_deferrals),
            number("overdue_days", world.overdue_days),
            number("over_budget", world.over_budget),
            number("days", world.days),
            number("emit_rejected", world.emit_rejected),
            number("race_rejected", world.race_rejected),
            number("weddings", world.weddings),
            number("plots", world.plots),
            number("denouncements", world.denouncements),
            number("first_window_day", world.first_window_day),
            number("coups", world.coups),
            number("coups_won", world.coups_won),
            number("coups_partial", world.coups_partial),
            number("coups_failed", world.coups_failed),
            number("plots_exposed", world.plots_exposed),
            number("player_proposals", world.player_proposals),
            number("player_inbox_peak", world.player_inbox_peak),
            number("stability_zero_max_days", world.stability_zero_max_days),
            number("stability_full_max_days", world.stability_full_max_days)};
}

}  // namespace

AiOnlyReport render_ai_only(const AiOnlyOptions& options, const std::vector<CampaignRecord>& worlds) {
    AiOnlyReport result;
    std::vector<const CampaignRecord*> ordered;
    for (const auto& world : worlds)
        ordered.push_back(&world);
    std::stable_sort(
        ordered.begin(), ordered.end(), [](const auto* a, const auto* b) { return a->seed < b->seed; });

    DomainCounts domains{}, additional_domains{};
    std::uint64_t houses = 0, managed_houses = 0, scored_houses = 0;
    std::uint64_t additional_houses = 0, additional_commands = 0, additional_stalls = 0;
    int additional_longest_idle_days = 0;
    std::uint64_t extinct = 0, bankrupt_years = 0, stalls = 0;
    std::uint64_t commands = 0, passes = 0, partial = 0, emit_rejected = 0, race_rejected = 0;
    std::uint64_t over_budget = 0, proposals = 0, inbox_peak = 0, quota_excess_worlds = 0;
    Ratio strongest{};
    bool have_honor_sample = false;
    bool cohort_valid = !worlds.empty();
    bool unique_seeds = true;
    for (std::size_t i = 1; i < ordered.size(); ++i)
        unique_seeds = unique_seeds && ordered[i - 1]->seed != ordered[i]->seed;
    bool have_observations = !worlds.empty() && options.years > 0;
    std::vector<std::string> quota_failures;
    std::uint64_t worlds_with_crisis_window = 0;
    for (const auto* world : ordered) {
        have_observations = have_observations && world->days > 0;
        commands += world->commands;
        passes += world->passes;
        partial += world->partial;
        emit_rejected += world->emit_rejected;
        race_rejected += world->race_rejected;
        over_budget += static_cast<std::uint64_t>(std::max(0, world->over_budget));
        quota_excess_worlds += world->wu > world->wu_available ? 1U : 0U;
        worlds_with_crisis_window += world->first_window_day >= 0 ? 1U : 0U;
        if (world->wu > world->wu_available)
            quota_failures.push_back(std::format("seed {}: WU consumed above available quota", world->seed));
        proposals += world->player_proposals;
        inbox_peak = std::max(inbox_peak, static_cast<std::uint64_t>(std::max(0, world->player_inbox_peak)));
        std::uint64_t calibration = 0, greatest_honor = 0;
        std::int64_t honor = 0;
        for (const auto& house : world->houses) {
            ++managed_houses;
            scored_houses += house.scored ? 1U : 0U;
            stalls += static_cast<std::uint64_t>(std::max(0, house.stalled));
            if (!house.balance_cohort) {
                ++additional_houses;
                additional_commands += house.commands;
                additional_stalls += static_cast<std::uint64_t>(std::max(0, house.stalled));
                additional_longest_idle_days =
                    std::max(additional_longest_idle_days, house.longest_idle_days);
                for (std::size_t i = 0; i < additional_domains.size(); ++i)
                    additional_domains[i] += house.domains[i];
                continue;
            }
            ++calibration;
            ++houses;
            extinct += house.extinct_day >= 0 ? 1U : 0U;
            bankrupt_years += static_cast<std::uint64_t>(std::max(0, house.bankrupt_years));
            for (std::size_t i = 0; i < domains.size(); ++i)
                domains[i] += house.domains[i];
            const auto house_honor = static_cast<std::uint64_t>(std::max(0, house.honor_end));
            honor += house.honor_end;
            greatest_honor = std::max(greatest_honor, house_honor);
        }
        cohort_valid = cohort_valid && calibration >= 3 && calibration <= 4;
        if (calibration == 4 && honor > 0) {
            const Ratio share{greatest_honor, static_cast<std::uint64_t>(honor)};
            if (!have_honor_sample || compare(share, strongest) > 0)
                strongest = share;
            have_honor_sample = true;
        }
    }
    const auto years = static_cast<std::uint64_t>(std::max(0, options.years));
    const auto house_years = houses * years;
    const auto world_years = static_cast<std::uint64_t>(worlds.size()) * years;
    const bool balance_sample = have_observations && cohort_valid && unique_seeds &&
                                options.difficulty == 2 && options.years == 20 && options.seeds == 8 &&
                                worlds.size() == 8;
    const Fields settings{number("first_seed", options.first_seed),
                          number("seeds", options.seeds),
                          number("years", options.years),
                          number("difficulty", options.difficulty),
                          number("rotate", options.rotate),
                          number("house_autopilot", options.autopilot),
                          number("check_limits", options.check_limits),
                          text("balance_scope", "initially_landed_scored_houses"),
                          text("invariant_scope", "all_managed_houses"),
                          text("ratio_encoding", "exact_numerator_denominator"),
                          text("threshold_source", "docs/dev/ai-model.md section 16.2 [proposed]")};
    Fields aggregate{number("worlds", worlds.size()),
                     number("managed_houses", managed_houses),
                     number("scored_houses", scored_houses),
                     number("scored_house_years", scored_houses * years),
                     number("calibration_houses", houses),
                     number("calibration_house_years", house_years),
                     number("additional_houses", additional_houses),
                     number("additional_commands", additional_commands),
                     number("additional_stalls", additional_stalls),
                     number("additional_longest_idle_days", additional_longest_idle_days),
                     number("world_years", world_years),
                     number("commands", commands),
                     number("balance_sample_valid", balance_sample),
                     number("worlds_with_crisis_window", worlds_with_crisis_window),
                     number("quota_excess_worlds", quota_excess_worlds)};
    for (std::size_t i = 0; i < domains.size(); ++i) {
        aggregate.push_back(number(kDomains[i], domains[i]));
        aggregate.push_back(
            number(std::string("additional_") + std::string(kDomains[i]), additional_domains[i]));
    }

    const std::array values{Ratio{domains[0], house_years},
                            Ratio{domains[1], house_years},
                            Ratio{domains[2], house_years},
                            Ratio{domains[3], house_years},
                            Ratio{domains[4], house_years},
                            Ratio{stalls, 1},
                            Ratio{emit_rejected, 1},
                            Ratio{race_rejected, commands},
                            Ratio{over_budget, 1},
                            Ratio{partial, passes},
                            Ratio{extinct, houses},
                            strongest,
                            Ratio{bankrupt_years, house_years},
                            Ratio{proposals, world_years},
                            Ratio{inbox_peak, 1}};
    std::vector<Metric> metrics;
    for (std::size_t i = 0; i < kThresholds.size(); ++i) {
        const auto& threshold = kThresholds[i];
        const auto value = values[i];
        bool supported =
            value.denominator != 0 && (threshold.applicability == Applicability::Always || have_observations);
        std::string reason;
        if (!supported)
            reason = "no observations or zero denominator";
        if (threshold.applicability != Applicability::Always && !balance_sample) {
            supported = false;
            reason =
                "requires 8 seeds x 20 years, realistic difficulty, and 3-4 calibration houses per world";
        }
        if (threshold.applicability == Applicability::Autopilot && !options.autopilot) {
            supported = false;
            reason = "requires player house autopilot";
        }
        // The inbox cap is a strict invariant for autopilot even in a short smoke sample.
        if (threshold.name == "player_inbox_peak" && options.autopilot && have_observations) {
            supported = true;
            reason.clear();
        }
        if (threshold.applicability == Applicability::FourHouses && !have_honor_sample) {
            supported = false;
            reason = "requires four calibration houses with positive total honor";
        }
        const bool failed = supported && ((threshold.minimum && compare(value, *threshold.minimum) < 0) ||
                                          (threshold.maximum && compare(value, *threshold.maximum) > 0));
        Fields fields{text("metric", threshold.name),
                      text("scope", threshold.scope),
                      number("numerator", value.numerator),
                      number("denominator", value.denominator),
                      text("status", !supported ? "unsupported_sample" : (failed ? "fail" : "pass")),
                      text("reason", reason)};
        if (threshold.minimum) {
            fields.push_back(number("minimum_numerator", threshold.minimum->numerator));
            fields.push_back(number("minimum_denominator", threshold.minimum->denominator));
        }
        if (threshold.maximum) {
            fields.push_back(number("maximum_numerator", threshold.maximum->numerator));
            fields.push_back(number("maximum_denominator", threshold.maximum->denominator));
        }
        metrics.push_back({std::move(fields), failed, std::string(threshold.name) + " outside limit"});
    }
    for (const auto name :
         {"own_tax_policy_riots", "archetype_action_distinction", "difficulty_ap_monotonicity"}) {
        metrics.push_back({{text("metric", name),
                            text("status", "unavailable"),
                            text("reason", "not measured by campaign records")},
                           false,
                           {}});
    }
    if (options.check_limits) {
        if (!balance_sample)
            result.violations.emplace_back(
                "invalid statistical sample: expected 8 x 20 realistic with 3-4 calibration houses");
        if (!have_observations || commands == 0 || passes == 0)
            result.violations.emplace_back("invalid statistical sample: missing command/pass observations");
        result.violations.insert(result.violations.end(), quota_failures.begin(), quota_failures.end());
        for (std::size_t i = 0; i < metrics.size(); ++i) {
            const auto& metric = metrics[i];
            if (!metric.failed)
                continue;
            const auto& threshold = kThresholds[i];
            const auto exceeds = [&threshold](std::uint64_t value) {
                return threshold.maximum && compare({value, 1}, *threshold.maximum) > 0;
            };
            const auto name = threshold.name;
            if (name != "stalls" && name != "emit_rejected" && name != "over_budget_days" &&
                name != "player_inbox_peak") {
                result.violations.push_back(metric.failure);
                continue;
            }
            for (const auto* world : ordered) {
                if (name == "stalls") {
                    for (const auto& house : world->houses) {
                        if (exceeds(static_cast<std::uint64_t>(std::max(0, house.stalled))))
                            result.violations.push_back(
                                std::format("seed {} house {}: {}", world->seed, house.id, metric.failure));
                    }
                } else {
                    const auto value = name == "emit_rejected"
                                           ? world->emit_rejected
                                           : static_cast<std::uint64_t>(std::max(
                                                 0,
                                                 name == "over_budget_days" ? world->over_budget
                                                                            : world->player_inbox_peak));
                    if (exceeds(value))
                        result.violations.push_back(std::format("seed {}: {}", world->seed, metric.failure));
                }
            }
        }
        std::sort(result.violations.begin(), result.violations.end());
    }

    std::string csv = "record,seed,house,metric,field,value\n";
    csv_fields(csv, "settings", {}, {}, {}, settings);
    csv_fields(csv, "aggregate", {}, {}, {}, aggregate);
    std::string json =
        "{\"seeds\":" + std::format("{}", options.seeds) + ",\"years\":" + std::format("{}", options.years) +
        ",\"settings\":" + object(settings) + ",\"aggregate\":" + object(aggregate) + ",\"worlds\":[";
    bool first_world = true;
    for (const auto* world : ordered) {
        if (!first_world)
            json += ',';
        first_world = false;
        const auto seed = std::format("{}", world->seed);
        auto fields = world_fields(*world);
        csv_fields(csv, "world", seed, {}, {}, fields);
        std::vector<const HouseRecord*> ordered_houses;
        for (const auto& house : world->houses)
            ordered_houses.push_back(&house);
        std::stable_sort(ordered_houses.begin(), ordered_houses.end(), [](const auto* a, const auto* b) {
            return a->id < b->id;
        });
        std::string houses_json = "[";
        for (const auto* house : ordered_houses) {
            if (houses_json.size() != 1)
                houses_json += ',';
            const auto detail = house_fields(*house);
            houses_json += object(detail);
            csv_fields(csv, "house", seed, std::format("{}", house->id), {}, detail);
        }
        fields.push_back({"houses", houses_json + ']', false});
        json += object(fields);
    }
    json += "],\"metrics\":[";
    for (std::size_t i = 0; i < metrics.size(); ++i) {
        if (i != 0)
            json += ',';
        json += object(metrics[i].fields);
        csv_fields(csv, "metric", {}, {}, metrics[i].fields.front().value, metrics[i].fields);
    }
    json += "],\"violations\":[";
    for (std::size_t i = 0; i < result.violations.size(); ++i) {
        if (i != 0)
            json += ',';
        json += core::json_quote(result.violations[i]);
        csv_fields(csv, "violation", {}, {}, {}, {text("message", result.violations[i])});
    }
    json += "]}\n";
    result.text = options.csv ? std::move(csv) : std::move(json);
    return result;
}

}  // namespace pat::simcli
