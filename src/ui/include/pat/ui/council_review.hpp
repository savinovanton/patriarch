#pragma once

#include "pat/ui/succession_snapshot.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace pat::ui {

enum class CouncilAction : std::uint8_t { Reform, Appoint, Disown };

struct CouncilChoice {
    CouncilAction action = CouncilAction::Reform;
    SuccessionLaw law = SuccessionLaw::Majorat;
    FamilyId member;
    [[nodiscard]] bool operator==(const CouncilChoice&) const = default;
};

struct CouncilLaw {
    SuccessionLaw id = SuccessionLaw::Majorat;
    std::string label;
    std::string note;
};

struct CouncilCandidate {
    FamilyId id;
    std::string name;
    std::string note;
};

/// The host supplies a new projection after each choice. All costs and denials are display-ready.
struct CouncilReview {
    CouncilChoice choice;
    std::vector<CouncilLaw> laws;
    std::vector<CouncilCandidate> members;
    std::string subject;  ///< The change of law or the selected person's name.
    std::string money;    ///< The actual treasury delta, including games without an economy.
    std::string honor;
    std::string unity;
    std::string reason;       ///< First blocking reason or the reason the action is allowed.
    std::string consequence;  ///< Affected people and other effects, shown before submission.
    bool available = false;
    bool pending = false;
};

}  // namespace pat::ui
