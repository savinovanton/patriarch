#pragma once

#include "pat/sim/runner.hpp"

#include <functional>
#include <memory>

namespace pat::spike {

/// Completion belongs to one command and its resulting world, including decisions made on pause.
using DecisionComplete = std::function<void(const sim::RunnerDecision&)>;
using SubmitDecision = std::function<bool(const sim::Command&, DecisionComplete)>;
using SubmitReviewedDecision =
    std::function<bool(const sim::Command&, DecisionComplete, const std::shared_ptr<const sim::World>&)>;

}  // namespace pat::spike
