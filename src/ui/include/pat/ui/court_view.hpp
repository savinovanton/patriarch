#pragma once

#include "pat/ui/court_denial.hpp"
#include "pat/ui/court_favor_view.hpp"
#include "pat/ui/explanation.hpp"
#include "pat/ui/family_id.hpp"
#include "pat/ui/petition_review.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pat::ui {

enum class CourtSeatState { Held, Vacant, PetitionPending, Unavailable };

struct CourtPerson {
    FamilyId id{};
    std::string name;
    std::string house;
    std::string portrait{};  ///< Approved art filename; empty uses the ordinary initials fallback.
};

struct SeatHolderView {
    CourtPerson person;
    std::uint32_t locus = 0;
    std::string since;
    bool exceptional = false;
    bool mine = false;
};

struct VacancyView {
    std::uint32_t id = 0;
    std::uint32_t locus = 0;
    std::string decide_by;
    int days_left = 0;
    std::uint32_t my_petition = 0;
};

struct OfficeRowView {
    std::uint8_t type = 0;
    std::string name;
    std::string description;
    std::string group;
    CourtSeatState state = CourtSeatState::Unavailable;
    std::string state_label;
    std::size_t seats_total = 0;
    std::size_t seats_filled = 0;
    std::vector<SeatHolderView> holders;
    std::vector<VacancyView> vacancies;
    std::string available_from;
    std::uint32_t my_petition = 0;
};

struct FavouriteView {
    CourtSeatState state = CourtSeatState::Unavailable;
    std::optional<SeatHolderView> holder;
};

struct PetitionStateView {
    std::uint32_t id = 0;
    std::uint8_t office = 0;
    std::string office_name;
    std::uint32_t vacancy = 0;
    CourtPerson candidate;
    std::string submitted;
    std::string decide_by;
    int days_left = 0;
    std::int64_t gift_kop = 0;
    std::uint8_t flags = 0;
    std::uint8_t paid_weight = 0;
    bool can_withdraw = false;
    std::string refusal;
};

struct CourtScoreView {
    CourtPerson candidate;
    std::int32_t points = 0;
    Explanation breakdown;
};

struct PetitionOutcomeView {
    std::uint32_t sequence = 0;
    std::uint32_t vacancy = 0;
    std::uint32_t petition = 0;
    std::uint8_t office = 0;
    std::string office_name;
    std::string decided;
    std::string result;
    CourtScoreView mine;
    std::optional<CourtScoreView> winner;
    /// The viewer's saved contender score, summarized independently of today's court situation.
    Explanation explanation;
};

/// The viewer and the displayed prices are rechecked against the current snapshot before submission.
struct CourtSelection {
    std::uint8_t office = 0;
    std::uint32_t vacancy = 0;
    FamilyId candidate{};
    std::int64_t gift_kop = 0;
    std::uint16_t influence_x100 = 0;
    bool party = false;
};

struct CourtSkillView {
    std::string name;
    int level = 0;
    int minimum = 0;
};

struct CourtCandidateView {
    CourtPerson character;
    int age = 0;
    std::vector<CourtSkillView> skills;
    std::vector<CourtDenialView> denials;
    bool eligible = false;
    bool selected = false;
};

struct CourtBackingView {
    std::int64_t gift_kop = 0;
    std::int64_t max_gift_kop = 0;
    std::int64_t gift_unit_kop = 0;
    std::int64_t treasury_kop = 0;
    std::int64_t shortage_kop = 0;
    bool party_available = false;
    int cooldown_days = 0;
    std::string party_refusal;
    std::int32_t influence_balance_x100 = 0;
    std::int32_t influence_missing_x100 = 0;
    PetitionReview spending;
};

struct CourtGapView {
    std::string label;
    std::int32_t gap = 0;
};

struct CourtCandidateListView {
    CourtSelection selection;
    std::vector<CourtCandidateView> rows;
    bool can_submit = false;
    std::vector<CourtDenialView> submit_denials;
    std::string refusal;
    CourtBackingView backing;
    Explanation weight;
    std::size_t rank = 0;
    std::vector<CourtScoreView> rank_among;
    std::int32_t points_needed = 0;
    std::optional<std::int64_t> additional_gift_kop;
    std::vector<CourtGapView> shortfall;
};

struct OfficeView {
    OfficeRowView row;
    std::vector<std::string> requirements;
    std::string state_note;
    CourtCandidateListView candidates;
    bool can_petition = false;
    std::vector<CourtDenialView> denials;
};

struct CourtView {
    bool available = false;
    std::string date;
    std::string dynasty;
    std::vector<OfficeRowView> offices;
    FavouriteView favourite;
    FavorView favor;
    std::vector<PetitionStateView> my_petitions;
    std::vector<PetitionOutcomeView> last_outcomes;
    std::optional<OfficeView> selected;
    std::string servants_link;
};

}  // namespace pat::ui
