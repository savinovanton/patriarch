#pragma once

#include "pat/ui/explanation.hpp"
#include "pat/ui/family_id.hpp"
#include "pat/ui/family_reason.hpp"
#include "pat/ui/house_standing.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pat::ui {

enum class SuccessionLaw : std::uint8_t { Majorat, Minorat, Partition, FamilyCouncil, Appointment };

struct HeirView {
    std::size_t rank = 0;  ///< One-based rank in the resolver's order. An appointment can override rank 1.
    FamilyId character;
    std::string name;
    bool minor = false;
    std::uint8_t reason_code = 0;
    std::string reason;
    std::int32_t score = 0;
    Explanation council;
};

struct SetHeirView {
    FamilyId heir;
    FamilyId guardian;
    bool available = false;
    std::vector<FamilyReason> denials;
};

struct ReformLoserView {
    FamilyId character;
    std::string name;
    std::int32_t opinion_delta = 0;
};

struct ReformPreviewView {
    SuccessionLaw from = SuccessionLaw::Majorat;
    SuccessionLaw to = SuccessionLaw::Majorat;
    std::string label;
    FamilyId heir;
    FamilyId winner;
    bool available = false;  ///< The exact command can be submitted as it stands.
    bool needs_heir = false;
    std::vector<FamilyReason> denials;
    std::int32_t honor_delta = 0;
    std::int32_t unity_delta = 0;
    std::int64_t cost_kop = 0;
    Explanation points;
    Explanation money;
    std::vector<ReformLoserView> losers;
};

struct ReformView {
    bool available = false;  ///< Can open the chooser, including a reform awaiting an heir.
    std::vector<FamilyReason> denials;
    std::vector<ReformPreviewView> options;
};

struct DisputeClaimantView {
    FamilyId character;
    std::string name;
    std::int32_t score = 0;
    bool alive = false;
    bool frozen_total_only = false;
    Explanation explanation;
};

struct DisputeView {
    bool open = false;
    bool projected = false;  ///< A possible dispute is not a pending decision.
    std::uint8_t reason_code = 0;
    std::string reason;
    std::string opened;
    std::string resolve_by;
    std::int32_t unity_per_month = 0;
    std::uint16_t intervention_permille = 0;
    std::vector<DisputeClaimantView> claimants;
};

struct SuccessionView {
    bool extinct = false;
    std::optional<SuccessionLaw> law;
    std::string law_label;
    std::string law_note;
    FamilyId predecessor;
    FamilyId winner;
    FamilyId lawful_heir;
    FamilyId designated_heir;
    FamilyId guardian;
    std::vector<HeirView> order;
    SetHeirView set_heir;
    ReformView reform;
    DisputeView dispute;
    HouseStanding standing;
};

}  // namespace pat::ui
