#pragma once

#include "pat/sim/ai/utility.hpp"
#include "pat/sim/command.hpp"

namespace pat::sim::ai {
/// A legal action and its public assessment, without the other houses' hidden stances or payments.
struct PoliticalChoice {
    CommandPayload order;
    Candidate assessment;
    bool starts_commitment = false;
};
}  // namespace pat::sim::ai
