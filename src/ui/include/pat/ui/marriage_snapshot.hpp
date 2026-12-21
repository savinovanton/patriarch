#pragma once

#include "pat/ui/explanation.hpp"
#include "pat/ui/family_id.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pat::ui {

struct MarriageReason {
    std::uint16_t code = 0;
    std::string text;
    [[nodiscard]] bool operator==(const MarriageReason&) const = default;
};

/// The identities are stable across sorting and language changes. No borrowed text.
struct MarriageMemberView {
    FamilyId id;
    std::string name;
    std::string house;
    std::string initials;
    int age = 0;
    bool female = false;
};

enum class MatchAvailability {
    Free,
    Betrothed,
    InNegotiation,
    Married,
    Related,
    TooYoung,
    Tonsured,
    Mourning,
    Other
};

struct CandidateRowView {
    MarriageMemberView person;
    std::string faith_key;
    MatchAvailability availability = MatchAvailability::Other;
    std::string availability_label;
    std::vector<MarriageReason> denials;
    bool dispensable = false;
    bool kinship_clear = false;
    int relation = 0;
    std::string relation_label;
    int match_value = 0;
    Explanation match;
    std::int64_t dowry_kop = 0;
    std::string dowry;
    std::string forecast;
};

struct CandidateListView {
    MarriageMemberView member;
    std::string search;
    std::string faith;
    std::string availability_filter;
    std::string sort_by;
    bool ascending = false;
    std::vector<CandidateRowView> rows;
    std::size_t total = 0;  ///< Before the availability filter.
    std::size_t available_count = 0;
    std::string count_label;
};

/// The proposal is never a payment receipt. Kopecks are retained alongside localized values.
struct MarriageProposalView {
    MarriageMemberView groom;
    MarriageMemberView bride;
    bool free_to_marry = false;
    bool kinship_clear = false;
    std::string availability_check;
    std::string kinship_check;
    bool dispensation = false;
    bool can_send = false;
    std::vector<MarriageReason> denials;
    std::int64_t cost_kop = 0;
    std::int64_t treasury_kop = 0;
    std::int64_t remaining_kop = 0;
    std::int64_t dowry_expected_kop = 0;
    Explanation cost;
    std::optional<Explanation> shortage;
    std::string treasury;
    std::string remaining;
    std::string dowry;
    std::string dowry_note;
};

}  // namespace pat::ui
