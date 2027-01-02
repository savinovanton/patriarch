#pragma once

#include "pat/ui/economy_snapshot.hpp"
#include "pat/ui/family_tree_snapshot.hpp"

#include <string>

namespace pat::ui {

/// Presentation of a selected holding. All world queries and economic formatting live in game.
struct ProvinceSnapshot {
    ProvinceEconomySnapshot economy;
    std::string subtitle;
    EconomyNumber income_change;  ///< Current-rate income minus the last recorded monthly income.
    std::string order;
    int order_percent = 0;  ///< Clamped display width of the control track, 0...100.
    std::string garrison;
    Explanation garrison_explanation;
    std::string state;
    std::string state_detail;
    Explanation state_explanation;
    std::string owner_name;
    std::string owner_detail;
    FamilyId owner_character;  ///< Living dynasty head, or an invalid id for institutions and vacant houses.
    bool owner_portrait = false;      ///< Legacy fictional scene artwork for a living head.
    std::string owner_portrait_file;  ///< Trusted art-relative filename for the real owner.
    bool manage_available = false;
    Explanation manage_explanation;
};

}  // namespace pat::ui
