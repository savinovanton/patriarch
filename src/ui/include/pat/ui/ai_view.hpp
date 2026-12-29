#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pat::ui {

enum class AiEdit { SetTier, UseAgent, UseBackground };
struct AiRequest {
    AiEdit edit = AiEdit::SetTier;
    std::uint32_t house = 0;
    std::uint8_t tier = 0;
};

struct AiAgentRow {
    std::uint32_t house = 0;
    std::string name;
    std::string mode;
    std::string archetype;
    std::string attention;  // available / cap
    std::string due;
    std::string goals;
    std::uint8_t tier = 0;
    std::uint8_t base_tier = 0;
};

struct AiBudgetView {
    // Summaries of work recorded in the retained receipts, never wall-clock timings.
    std::string recorded_today;
    std::string recorded_peak;
    std::string carry;
    std::string partial;
};

struct DecisionLogView {
    std::uint32_t sequence = 0;
    std::string date;
    std::string decision;
    std::string reason;
    std::string cost;
    std::vector<std::string> terms;
};

struct AiAgentView {
    std::uint32_t house = 0;
    std::string commitment;
    std::string frame;
    std::vector<std::string> goals;
    std::vector<std::string> cooldowns;
    std::vector<DecisionLogView> log;  // most recent first
    bool can_use_agent = false;
    bool can_use_background = false;
    std::uint8_t tier_mask = 0;  // bit (tier - 1) set if the assignment is allowed
};

struct AiAgentListView {
    bool enabled = false;  // false when the campaign has no dynasty AI
    std::string date;
    AiBudgetView budget;
    std::vector<AiAgentRow> rows;
    std::optional<AiAgentView> selected;
};

}  // namespace pat::ui
