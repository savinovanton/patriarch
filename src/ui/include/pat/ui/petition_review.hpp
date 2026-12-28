#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pat::ui {

struct PetitionStepView {
    std::int32_t influence_x100 = 0;
    std::int32_t weight_bonus = 0;        ///< Utility points supplied by the petition preview.
    std::int32_t balance_after_x100 = 0;  ///< Balance after this option is filed, when available.
    std::int32_t shortfall_x100 = 0;
    bool available = true;
    std::string denial;  ///< Optional localized refusal supplied by the host.
};

/// Authoritative payment options for one immutable petition preview. Influence is always in hundredths.
struct PetitionReview {
    std::int32_t per_weight_x100 = 0;
    std::int32_t max_spend_x100 = 0;
    std::vector<PetitionStepView> steps;
    std::size_t selected = 0;  ///< The draft's current option index.
};

}  // namespace pat::ui
