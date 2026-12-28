#pragma once

#include "pat/ui/family_id.hpp"

#include <string>
#include <vector>

namespace pat::ui {

struct FamilyPerson {
    FamilyId id;
    FamilyId father;
    FamilyId mother;
    FamilyId spouse;
    std::string name;
    std::string full_name;
    int birth_year = 0;
    int death_year = 0;
    int age = 0;
    bool archived = false;
    bool female = false;
    bool member = true;
    std::vector<FamilyId> former_spouses;
    bool envoy_sent = false;  ///< this person participates in a pending marriage negotiation
    [[nodiscard]] bool operator==(const FamilyPerson&) const = default;
};

enum class FamilyMatchState { Hidden, Available, Outgoing, Incoming };

struct FamilyHeirMatch {
    FamilyMatchState state = FamilyMatchState::Hidden;
    std::string other_house;
    [[nodiscard]] bool operator==(const FamilyHeirMatch&) const = default;
};

/// Living and archived relatives from the same world snapshot. External relatives keep their own names.
struct FamilyTreeSnapshot {
    std::string house;
    FamilyId head;
    FamilyId heir;
    FamilyId focus;
    std::vector<FamilyPerson> people;
    FamilyHeirMatch heir_match{};
    std::string standing;  ///< Localized prestige and influence; empty for an unknown house.
    [[nodiscard]] bool operator==(const FamilyTreeSnapshot&) const = default;
};

}  // namespace pat::ui
