#pragma once

#include <cstdint>
#include <string>

namespace pat::ui {

/// A localized denial. Its stable code is scoped to the action that produced it.
struct FamilyReason {
    std::uint16_t code = 0;
    std::string text;
    [[nodiscard]] bool operator==(const FamilyReason&) const = default;
};

}  // namespace pat::ui
