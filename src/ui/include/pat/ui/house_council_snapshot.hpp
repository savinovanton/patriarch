#pragma once

#include "pat/ui/explanation.hpp"
#include "pat/ui/family_id.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pat::ui {

enum class RecordKind : std::uint8_t { Birth, Death, Head, Extinction, Marriage, Note };

struct CouncilMember {
    FamilyId id;
    std::string name;
    std::string branch;
    int age = 0;
    int loyalty = 0;
    int ambition = 0;
    std::optional<std::uint32_t> branch_id;
};

struct HouseRecord {
    std::string date;
    std::string text;
    RecordKind kind = RecordKind::Note;
    int days_ago = 0;
};

struct HouseCouncilSnapshot {
    std::string house;
    bool extinct = false;
    FamilyId head;
    FamilyId heir;
    std::string law;
    std::string law_note;
    std::string first_heir;
    std::string next_heir;
    std::string status;
    std::string succession_title;  ///< A regency, dispute, or explicitly appointed heir.
    std::string succession_detail;
    std::string orders_blocked;
    Explanation succession_tip;
    std::string honor_value;
    std::string honor_rank;
    std::string unity_value;
    int unity_percent = 0;
    Explanation honor_tip;
    Explanation unity_tip;
    std::vector<CouncilMember> members;
    std::vector<HouseRecord> records;
};

}  // namespace pat::ui
