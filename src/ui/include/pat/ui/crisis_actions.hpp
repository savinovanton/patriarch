#pragma once

#include "pat/ui/explanation.hpp"
#include "pat/ui/family_id.hpp"

#include <cstdint>
#include <string>

namespace pat::ui {

using CrisisHouseId = core::StrongId<struct CrisisHouseTag>;

enum class CrisisAction {
    None,
    PressClaim,
    WithdrawClaim,
    SupportClaim,
    RemoveSupport,
    StartPlot,
    JoinPlot,
    Invite,
    LeavePlot,
    Contribute,
    Denounce,
    ExecuteCoup,
    Acknowledge
};

/// UI keys only. Neither simulation pointers nor an actor supplied by the UI cross this boundary.
struct CrisisRequest {
    CrisisAction action = CrisisAction::None;
    FamilyId person{};
    CrisisHouseId house{};
    std::uint32_t plot = 0;
    std::uint8_t kind = 0;  ///< Basis of a claim or type of contribution.
    std::int16_t points = 0;
    std::int64_t cost = 0;  ///< Accepted quote in kopecks, validated again on submission.
    std::uint32_t sequence = 0;
    FamilyId expected_sovereign{};
    FamilyId organizer{};  ///< Acting head when the player opened the proposal.
};

struct CrisisControl {
    CrisisRequest request;
    bool enabled = false;
    std::string reason;
    std::uint16_t reason_code = 0;
    std::string retry_on;
};

struct CrisisPerson {
    FamilyId id{};
    CrisisHouseId house{};
    std::string name;
    std::string house_name;
};

}  // namespace pat::ui
