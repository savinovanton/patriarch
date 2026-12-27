#include "pat/sim/game/goal_progress.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/game/score.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <limits>
#include <ranges>
#include <utility>

namespace pat::sim::game {
namespace {

using economy::kRootNode;

[[nodiscard]] std::uint32_t
fraction_ppm(std::int64_t part, std::int64_t whole, std::uint32_t scale = kMaxGoalProgressPpm) {
    if (whole <= 0) {
        return scale;
    }
    return static_cast<std::uint32_t>(std::clamp(part, std::int64_t{0}, whole) * scale / whole);
}

void resolve(GoalRow& row, GoalState state, Date today) {
    row.state = state;
    row.resolved = today;
}

economy::NodeIndex add_progress(GoalProgress& progress, std::uint16_t term, std::uint32_t ppm) {
    progress.row.progress_ppm += ppm;
    return progress.breakdown.add_term(kRootNode, term, ppm);
}

void evaluate_survive(const World& world, const GoalRules& rules, GoalProgress& progress) {
    const auto& realm = world.crisis().realm;
    const bool present = realm.enabled != 0;
    const bool phase = present && realm.phase <= rules.max_phase;
    const bool stability = present && realm.stability_x100 >= std::int64_t{rules.min_stability} * 100;
    const bool lawful =
        present &&
        (!rules.lawful_line || (world.is_alive(realm.emperor) && realm.throne_house == realm.line_house));
    const Date today = world.today();
    const auto duration =
        std::max(std::int64_t{1}, std::int64_t{rules.survive_deadline.days()} - progress.row.chosen.days());
    const auto elapsed = today >= rules.survive_deadline ? duration : today - progress.row.chosen;
    const std::array conditions{std::pair{goal_term::kPhase, phase},
                                std::pair{goal_term::kStability, stability},
                                std::pair{goal_term::kLawfulLine, lawful}};
    const auto count = static_cast<std::int64_t>(conditions.size());
    add_progress(progress, goal_term::kSurviveTime, fraction_ppm(elapsed, duration));
    auto satisfied = count;
    for (const auto& [code, passed] : conditions) {
        satisfied -= static_cast<int>(!passed);
        const auto total = fraction_ppm(elapsed * satisfied, duration * count);
        progress.breakdown.add_step(kRootNode, code, progress.row.progress_ppm, total);
        progress.row.progress_ppm = total;
    }
    if (today >= rules.survive_deadline) {
        resolve(progress.row, phase && stability && lawful ? GoalState::Done : GoalState::Failed, today);
    }
}

[[nodiscard]] Date office_since(const World& world, const GoalRules& rules, Date chosen) {
    Date earliest = kNoDate;
    for (const auto& office : world.court().offices) {
        if (!world.is_alive(office.holder) ||
            !is_player(world, world.characters().dynasty[office.holder.index()]) ||
            std::ranges::find(rules.offices, office.type) == rules.offices.end()) {
            continue;
        }
        // Each appointment has its own start. Only an appointment still held can supply any tenure.
        const Date since = std::max(chosen, office.since);
        if (earliest == kNoDate || since < earliest) {
            earliest = since;
        }
    }
    return earliest;
}

[[nodiscard]] Date throne_since(const World& world, Date chosen) {
    const auto& realm = world.crisis().realm;
    if (realm.enabled == 0 || !is_player(world, realm.throne_house) || !world.is_alive(realm.emperor) ||
        realm.reign_start == kNoDate || realm.reign_start > world.today()) {
        return kNoDate;
    }
    return std::max(chosen, realm.reign_start);
}

std::uint32_t evaluate_holding(GoalRow& row, Date today, Date since, std::uint16_t months_required) {
    row.hold_since = since;
    if (since == kNoDate) {
        return 0;
    }
    const auto start = since.ymd();
    const auto now = today.ymd();
    const int month_distance = (now.year - start.year) * 12 + now.month - start.month;
    const int elapsed = month_distance - static_cast<int>(today < date_plus_months(since, month_distance));
    if (elapsed >= months_required) {
        resolve(row, GoalState::Done, today);
    }
    return fraction_ppm(elapsed, months_required);
}

void evaluate_score(const World& world, const GoalRules& rules, GoalProgress& progress) {
    const DynastyId player = player_dynasty(world);
    const auto chosen = progress.row.chosen.ymd();
    const int first_year = chosen.year + static_cast<int>(chosen.month != 1 || chosen.day != 1);
    int expected_year = world.today().year();
    const auto& scores = world.game().scores;
    const auto latest = std::ranges::upper_bound(scores, expected_year, {}, &ScoreRow::year);
    std::uint32_t comparison = 0;
    // Break the streak on a missing year, missing player row, or insufficient rank. The most recent
    // snapshot since selection also provides a comparison before years start qualifying for a streak.
    for (auto last = latest; last != scores.begin();) {
        const auto year = std::prev(last)->year;
        if (year < first_year) {
            break;
        }
        const auto first =
            std::ranges::lower_bound(std::ranges::subrange(scores.begin(), last), year, {}, &ScoreRow::year);
        const auto* snapshot = world.find_score_snapshot(year, player);
        if (snapshot == nullptr) {
            break;
        }
        if (last == latest) {
            const auto leader =
                std::ranges::max_element(std::ranges::subrange(first, last), {}, &ScoreRow::score);
            if (leader->score > 0) {
                comparison = fraction_ppm(snapshot->score, leader->score, kMaxGoalProgressPpm / 2);
            }
        }
        if (year != expected_year || year < rules.score_not_before) {
            break;
        }
        const auto ahead = std::ranges::count_if(
            first, last, [&](const ScoreRow& other) { return score_precedes(other, *snapshot); });
        if (ahead >= rules.score_rank) {
            break;
        }
        ++progress.row.streak;
        if (progress.row.streak == std::numeric_limits<std::uint8_t>::max()) {
            break;
        }
        --expected_year;
        last = first;
    }
    if (progress.row.streak == 0) {
        add_progress(progress, goal_term::kScoreComparison, comparison);
    } else {
        const auto ppm = fraction_ppm(progress.row.streak, rules.score_snapshots);
        const auto rank = add_progress(progress, goal_term::kScoreRank, ppm);
        progress.breakdown.add_term(rank, goal_term::kScoreStreak, ppm);
        if (progress.row.streak >= rules.score_snapshots) {
            resolve(progress.row, GoalState::Done, world.today());
        }
    }
}

}  // namespace

GoalProgress evaluate_goal(const World& world, const GoalRules& rules, const GoalRow& row) {
    constexpr std::array roots{goal_term::kSandbox,
                               goal_term::kSurvive,
                               goal_term::kOffice,
                               goal_term::kScore,
                               goal_term::kThrone,
                               goal_term::kSandbox};
    const auto kind = static_cast<std::size_t>(row.goal);
    const auto root = kind < roots.size() ? roots[kind] : goal_term::kSandbox;
    GoalProgress progress{row, {}};
    progress.breakdown.begin(root, economy::Unit::Ppm, row.progress_ppm);
    if (row.state != GoalState::Active) {
        progress.breakdown.add_term(
            kRootNode, static_cast<std::uint16_t>(root + goal_term::kRecordedOffset), row.progress_ppm);
        return progress;
    }

    progress.row.hold_since = kNoDate;
    progress.row.streak = 0;
    progress.row.progress_ppm = 0;
    if (row.chosen != kNoDate && row.chosen <= world.today()) {
        switch (row.goal) {
            case Goal::Survive:
                evaluate_survive(world, rules, progress);
                break;
            case Goal::Office: {
                const auto ppm = evaluate_holding(
                    progress.row, world.today(), office_since(world, rules, row.chosen), rules.office_months);
                const auto holder = add_progress(progress, goal_term::kOfficeHolder, ppm);
                progress.breakdown.add_term(holder, goal_term::kOfficeMonths, ppm);
                break;
            }
            case Goal::Score:
                evaluate_score(world, rules, progress);
                break;
            case Goal::Throne: {
                const auto ppm = evaluate_holding(
                    progress.row, world.today(), throne_since(world, row.chosen), rules.throne_months);
                add_progress(progress, goal_term::kThroneMonths, ppm);
                break;
            }
            case Goal::Sandbox:
                break;
        }
    }
    progress.breakdown.set_total(progress.row.progress_ppm);
    return progress;
}

}  // namespace pat::sim::game
