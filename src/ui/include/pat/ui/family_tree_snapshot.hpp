#pragma once

#include "pat/core/ids.hpp"

#include <string>
#include <vector>

namespace pat::ui {

/// Opaque character key. Zero is a valid id. Never index the people vector by this value.
using FamilyId = core::StrongId<struct FamilyIdTag>;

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
    [[nodiscard]] bool operator==(const FamilyPerson&) const = default;
};

/// Living and archived relatives from the same world snapshot. External relatives keep their own names.
struct FamilyTreeSnapshot {
    std::string house;
    FamilyId head;
    FamilyId heir;
    FamilyId focus;
    std::vector<FamilyPerson> people;
    [[nodiscard]] bool operator==(const FamilyTreeSnapshot&) const = default;
};

}  // namespace pat::ui
