#pragma once

#include "pat/ui/explanation.hpp"
#include "pat/ui/family_id.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pat::ui {

enum class GoalStatus { Active, Done, Failed, Withdrawn };

struct GoalCardView {
    std::string id;  ///< Stable goal key.
    std::string title;
    GoalStatus status = GoalStatus::Active;
    std::string status_label;
    std::uint32_t progress_ppm = 0;
    std::string progress_label;
    std::string chosen;
    std::string deadline;
    std::string hold_since;
    std::string resolved;
    int streak = 0;
    Explanation breakdown;
};

struct GoalChoiceView {
    std::string id;
    std::string title;
    bool enabled = false;
    std::string denial;
};

struct GoalView {
    std::string title;
    std::string change_terms;
    std::optional<GoalCardView> primary;
    std::optional<GoalCardView> secondary;
    std::vector<GoalChoiceView> primary_choices;
    std::vector<GoalChoiceView> secondary_choices;
};

enum class FinalOutcome { None, Victory, Defeat, TimeLimit, Sandbox };

struct FinalScorePoint {
    int year = 0;
    std::int32_t score = 0;
};

struct FinalScoreLine {
    std::string house;
    std::uint32_t color = 0;
    bool player = false;
    std::vector<FinalScorePoint> points;
};

struct FinalHeadView {
    FamilyId person;
    std::string name;
    std::string accession;
    std::string generation;
};

struct FinalChronicleView {
    std::string date;
    std::string text;
};

struct FinalDecisionMetric {
    std::string label;
    std::string before;
    std::string after;
    std::string delta;
};

struct FinalDecisionView {
    std::uint32_t sequence = 0;
    std::string date;
    std::string title;
    std::string choice;
    std::string consequences_due;
    std::vector<FinalDecisionMetric> metrics;
};

struct FinalScreenView {
    FinalOutcome outcome = FinalOutcome::None;
    std::string title;
    std::string reason;
    std::string house;
    std::string start_date;
    std::string end_date;
    std::string years_played;
    bool can_continue = false;
    Explanation score;
    std::string ranking_date;
    std::size_t rank = 0;
    std::size_t scored_houses = 0;
    std::vector<FinalScoreLine> graph;
    std::vector<GoalCardView> goals;
    std::vector<FinalHeadView> heads;
    std::vector<FinalChronicleView> chronicle;
    std::vector<FinalDecisionView> decisions;
};

}  // namespace pat::ui
