#pragma once

#include "pat/sim/ai/utility.hpp"
#include "pat/sim/command.hpp"

namespace pat::sim::ai {
/// A private offer for the current tick. The issuer knows neither the unfiltered army list
/// nor a pointer into it. Only the object key and tag can go into a suspended plan.
struct ArmyChoice {
    GoalKind goal;
    CommandPayload order;
    Candidate assessment;
};
}  // namespace pat::sim::ai
