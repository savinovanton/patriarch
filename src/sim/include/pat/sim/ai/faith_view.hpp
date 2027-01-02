#pragma once

#include "pat/sim/ai/utility.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/religion/ai_stance.hpp"

namespace pat::sim::ai {
struct FaithPosition {
    religion::StanceEvaluation evaluation;
    std::optional<cmd::SetFaithStance> order;
};
struct FaithChoice {
    GoalKind goal = GoalKind::ProtectSelf;
    CommandPayload order;
    Candidate assessment;
    LogEntry detail;
    economy::Kopecks payment = 0;
    std::int32_t favor_x100 = 0;
};
}  // namespace pat::sim::ai
