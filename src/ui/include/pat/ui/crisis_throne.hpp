#pragma once

#include "pat/ui/crisis_actions.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace pat::ui {

struct ThroneReigning {
    CrisisPerson emperor;
    std::string city;
    std::string since;
    std::int32_t health_x100 = 0;
    std::int32_t authority_x100 = 0;
};

struct ThroneVacant {
    std::string since;
    std::string until;
    std::int32_t days_elapsed = 0;
    std::int32_t days_left = 0;
    std::string reason;
    std::string note;
};

struct ThroneHeir {
    CrisisPerson character;
    std::string reason;
    bool designated = false;
};

struct ThroneClaimGroup {
    std::string label;
    std::int32_t contribution_x100 = 0;
    std::string value;
};

struct ThroneSupporter {
    CrisisHouseId house{};
    std::string name;
};

struct ThroneClaimant {
    CrisisPerson character;
    std::string basis_key;
    std::int32_t strength_x100 = 0;
    std::string strength;
    /// Basis, recognition, support, and faith and legality. Their sum is exactly strength_x100.
    std::array<ThroneClaimGroup, 4> groups;
    Explanation explanation;
    std::vector<ThroneSupporter> supporters;
    bool is_my_support = false;
    bool is_designated = false;
    std::string support_note;
    std::optional<CrisisControl> support;
    std::optional<CrisisControl> remove_support;
    std::optional<CrisisControl> withdraw;
};

struct ThroneClaimOption {
    std::string basis_key;
    CrisisControl control;
};

struct ThronePressClaim {
    CrisisPerson character;
    std::array<ThroneClaimOption, 3> options;
};

struct ThroneStaleSupport {
    CrisisPerson character;
    CrisisControl remove;
};

struct ThroneView {
    bool available = false;
    std::variant<std::monostate, ThroneReigning, ThroneVacant> state;
    std::optional<ThroneHeir> heir;
    std::string law;
    std::vector<ThroneClaimant> claimants;
    std::vector<ThronePressClaim> press_claims;
    std::optional<ThroneStaleSupport> stale_support;
    std::string detail_hint;
    std::string press_label;
    std::string withdraw_label;
    std::string support_label;
    std::string remove_support_label;
};

}  // namespace pat::ui
