#pragma once

#include "pat/sim/game/score.hpp"
#include "pat/sim/world.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace pat::game {

inline constexpr std::size_t kMaxFinalChronicleFacts = 30;
inline constexpr std::size_t kMaxFinalRivals = 3;

struct FinalHead {
    sim::CharacterId person;
    sim::Date accession = sim::kNoDate;  ///< Unknown if the accession is absent from the retained chronicle.
    std::optional<std::size_t> generation;  ///< Descent from the first known head (generation 1).

    [[nodiscard]] bool operator==(const FinalHead&) const = default;
};

enum class FinalFactKind : std::uint8_t { Other, Wedding, HeirBirth, HeadDeath, Succession, GameEnd };

struct FinalFact {
    sim::ChronicleEntry entry;
    FinalFactKind kind = FinalFactKind::Other;

    [[nodiscard]] bool operator==(const FinalFact&) const = default;
};

/// Widen signed snapshot fields before subtracting: a delta can exceed the range of either sample.
struct DecisionDelta {
    std::int64_t score = 0;
    std::int64_t treasury_rub = 0;
    std::int64_t honor = 0;
    std::int64_t prestige = 0;
    std::int32_t members = 0;
    std::int32_t offices = 0;
    std::optional<std::int32_t> favor_x100;  ///< Present when both samples contain favor.

    [[nodiscard]] bool operator==(const DecisionDelta&) const = default;
};

struct FinalDecision {
    sim::game::KeyDecision entry;
    std::optional<DecisionDelta> delta;  ///< Requires a recorded consequence due by the summary date.

    [[nodiscard]] bool operator==(const FinalDecision&) const = default;
};

struct FinalScoreSeries {
    sim::DynastyId dynasty;
    std::vector<sim::game::ScoreRow> snapshots;  ///< Only recorded years, ascending.

    [[nodiscard]] bool operator==(const FinalScoreSeries&) const = default;
};

struct FinalSummary {
    sim::game::GameStatus status = sim::game::GameStatus::None;
    sim::game::EndReason reason = sim::game::EndReason::None;
    sim::Date start_date = sim::kNoDate;
    sim::Date end_date = sim::kNoDate;
    int years_played = 0;
    sim::DynastyId player;
    core::StringId house_name;
    std::optional<sim::game::CustomTexts> custom_house;
    std::vector<FinalHead> heads;
    /// Calculated from the supplied world's current state. Annual totals cannot reconstruct a past breakdown.
    sim::economy::Breakdown score;
    /// Current day for a live ranking, or the latest eligible annual snapshot for a past ending.
    sim::Date ranking_date = sim::kNoDate;
    /// One-based in the ranking. Zero when no player score is available for that date.
    std::size_t rank = 0;
    std::size_t scored_houses = 0;
    /// Player and up to three ranked rivals, through the ending.
    std::vector<FinalScoreSeries> score_history;
    std::vector<sim::game::GoalRow> goals;  ///< In slot order.
    std::vector<FinalFact> chronicle;       ///< Selected by importance, presented in date order.
    std::vector<FinalDecision> decisions;   ///< Ascending (date, sequence).

    [[nodiscard]] bool operator==(const FinalSummary&) const = default;
};

/// Saved annual rows through the ending identify the tracked rivals when only a World is available.
[[nodiscard]] FinalSummary build_final_summary(const sim::World& world, const sim::game::GameRules& rules);

/// Use the scenario roster and succession rules. Past endings rank only houses in a dated annual snapshot.
[[nodiscard]] FinalSummary build_final_summary(const sim::World& world,
                                               const sim::game::GameRules& rules,
                                               std::span<const sim::DynastyId> scored,
                                               const sim::SuccessionRules& succession);

}  // namespace pat::game
