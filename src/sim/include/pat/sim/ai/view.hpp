#pragma once

#include "pat/core/string_interner.hpp"
#include "pat/sim/ai/tables.hpp"
#include "pat/sim/army/tables.hpp"
#include "pat/sim/court/tables.hpp"
#include "pat/sim/crisis/tables.hpp"
#include "pat/sim/diplomacy/tables.hpp"
#include "pat/sim/economy/ledger.hpp"
#include "pat/sim/events/state.hpp"
#include "pat/sim/family/tables.hpp"
#include "pat/sim/visibility.hpp"

#include <array>
#include <optional>
#include <span>
#include <vector>

namespace pat::sim {
struct MarriageRules;
class WorkBudget;
struct Command;
struct CommandContent;
namespace cmd {
struct SetEducation;
struct SetHeir;
struct DonateToChurch;
}  // namespace cmd
}  // namespace pat::sim
namespace pat::sim::cmd {
struct AssignProvinceAdministrator;
}
namespace pat::sim::court {
struct PetitionPlan;
}
namespace pat::sim::ai {
struct GoalFacts;
struct PoliticalChoice;
struct EstateChoice;
struct ArmyChoice;
struct FaithChoice;
struct FaithPosition;

struct MatchProspect {
    CharacterId partner;
    CharacterId groom;
    CharacterId bride;
    std::int32_t value = 0;
    bool same_faith = false;
    bool player = false;
    economy::Kopecks cost = 0;
};

struct MatchPage {
    std::vector<MatchProspect> rows;
    CharacterId cursor;
    std::int32_t examined = 0;
    bool complete = true;
};

struct StaffOrder {
    court::ServantRole role = court::ServantRole::Steward;
    std::uint8_t index = 0;
    court::ServantId servant = 0;  ///< zero hires; otherwise dismiss this own unreliable servant
    economy::Kopecks fee = 0;      ///< paid by the hire, never by the preceding dismissal
    economy::Kopecks reserve = 0;  ///< payroll and, for dismissal, the prospective replacement fee
};

struct LoanView {
    std::uint32_t id = 0;
    std::int64_t principal = 0;
    std::int32_t rate_ppm_year = 0;
    Date due;
    bool overdue = false;
};
struct FinanceView {
    std::int64_t treasury = 0;
    std::int64_t opening = 0;
    std::vector<std::int64_t> open_lines;
    std::array<std::vector<std::int64_t>, 12> closed_lines;
    std::array<std::int64_t, 12> closed_opening{};
    std::array<Date, 12> closed_on{};
    std::uint8_t closed_months = 0;
    std::vector<LoanView> loans;
};

struct HouseView {
    DynastyId id;
    CharacterId head;
    std::int32_t honor = 0;
    core::Fixed32 prestige;
    core::StringId name;
    std::int32_t rank = 0;
    CharacterId designated_heir;
    std::optional<std::int64_t> treasury;
    Band wealth = 0;
    std::optional<std::int32_t> favor;
    Band favor_band = 0;
    std::optional<std::int32_t> suspicion;
    std::optional<std::int32_t> loyalty;
    std::optional<std::uint8_t> stance;
};
struct PersonView {
    CharacterId id;
    DynastyId dynasty;
    Date born;
    bool alive = false;
    std::uint8_t sex = 0;
    CharacterId spouse;
    CharacterId father;
    CharacterId mother;
    core::StringId name;
    std::uint8_t marriage_count = 0;
    CharacterId betrothed_to;
    CharacterId negotiating_with;
    bool tonsured = false;
    bool disowned = false;
    bool designated_heir = false;
    std::optional<std::array<core::Fixed32, 5>> skills;
    std::array<Band, 5> skill_bands{};
    std::vector<std::uint16_t> traits;
    std::optional<core::Fixed32> loyalty_head;
    std::optional<core::Fixed32> loyalty_emperor;
    std::optional<core::Fixed32> health;
    std::optional<core::Fixed32> fertility;
    std::optional<core::Fixed32> stress;
    std::optional<core::Fixed32> piety;
    std::optional<core::Fixed32> ambition;
    std::optional<std::uint8_t> education_focus;
    std::optional<CharacterId> education_tutor;
    std::optional<std::uint8_t> education_level;
};

struct ProvinceView {
    ProvinceId id;
    DynastyId owner;
    core::StringId name;
    Band unrest_band = 0;
    std::optional<core::Fixed32> unrest;
    std::optional<core::Fixed32> control;
    std::optional<std::array<core::Fixed32, 6>> mood;
};
struct OfficeView {
    court::OfficeId id = 0;
    court::OfficeTypeId type = 0;
    std::uint32_t locus = 0;
    CharacterId holder;
    Date since = kNoDate;
    std::optional<court::Office> own_details;
};
struct PetitionView {
    court::PetitionId id = 0;
    court::VacancyId vacancy = 0;
    DynastyId petitioner;
    CharacterId candidate;
    Date submitted = kNoDate;
    std::optional<court::Petition> own_details;
};
struct RealmView {
    DynastyId throne_house;
    DynastyId line_house;
    CharacterId emperor;
    std::uint8_t phase = 0;
    std::int32_t stability_x100 = 0;
    std::int32_t authority_x100 = 0;
    crisis::Illness illness = crisis::Illness::Healthy;
};
struct PlotView {
    std::uint32_t id = 0;
    DynastyId organizer;
    CharacterId candidate;
    std::vector<CharacterId> members;
    std::int32_t strength = 0;
    std::optional<std::int32_t> secrecy;
    std::optional<std::vector<std::array<std::int16_t, 5>>> contributions;
};

/// No World accessor, raw table reference or caller-supplied callback: hidden state cannot escape.
/// Borrows an immutable tick snapshot and immutable rules; both must outlive the view.
class AiView {
public:
    AiView(const World& world,
           DynastyId viewer,
           const AiRules& rules,
           const MarriageRules* marriage = nullptr,
           const army::ProvinceGraph* graph = nullptr,
           const CommandContent* content = nullptr,
           std::span<const family::Negotiation> reserved_envoys = {},
           const std::vector<Command>* pending = nullptr)
        : world_(world), viewer_(viewer), rules_(rules), marriage_(marriage), graph_(graph),
          content_(content), reserved_envoys_(reserved_envoys), pending_(pending) {}
    [[nodiscard]] DynastyId viewer() const noexcept { return viewer_; }
    [[nodiscard]] Date today() const noexcept;
    [[nodiscard]] std::optional<HouseView> house(DynastyId id) const;
    [[nodiscard]] std::optional<PersonView> person(CharacterId id) const;
    [[nodiscard]] std::optional<PlotView> plot(std::uint32_t id) const;
    [[nodiscard]] std::optional<core::Fixed32> opinion(CharacterId from, CharacterId to) const;
    [[nodiscard]] std::vector<DynastyId> houses() const;
    [[nodiscard]] std::vector<CharacterId> people() const;
    [[nodiscard]] std::optional<cmd::SetHeir> heir_order() const;
    [[nodiscard]] std::optional<cmd::SetEducation> education_order(CharacterId child) const;
    /// Each completed household query advances the last inspected person, even across a saved pass.
    [[nodiscard]] bool next_pupil(WorkBudget& budget, CharacterId& cursor, CharacterId& pupil) const;
    [[nodiscard]] std::optional<ai::Agent> agent() const;
    [[nodiscard]] Difficulty difficulty() const noexcept;
    [[nodiscard]] GoalFacts goal_facts() const;
    [[nodiscard]] MatchPage
    matches(WorkBudget& budget, CharacterId cursor, std::int32_t examined, bool reduced) const;
    [[nodiscard]] std::optional<MatchProspect> match(CharacterId partner) const;
    [[nodiscard]] std::optional<Date> proposal_refused(CharacterId partner) const;
    [[nodiscard]] std::optional<std::int32_t> pending_match_value(CharacterId partner) const;
    [[nodiscard]] const AiRules& ai_rules() const noexcept { return rules_; }
    [[nodiscard]] std::optional<Goal> prior_goal(GoalKind kind) const;
    [[nodiscard]] bool cooling_down(GoalKind goal, std::uint64_t object) const;
    [[nodiscard]] bool commitment_active(std::uint64_t object) const;
    [[nodiscard]] std::optional<FinanceView> finances(DynastyId id) const;
    [[nodiscard]] std::vector<ProvinceView> provinces() const;
    [[nodiscard]] std::optional<cmd::AssignProvinceAdministrator> administrator_order() const;
    [[nodiscard]] std::uint64_t estate_work() const;
    [[nodiscard]] std::vector<EstateChoice> survey_estates(GoalFacts& facts) const;
    [[nodiscard]] std::vector<EstateChoice> estate_choices(const GoalFacts& facts) const;
    [[nodiscard]] std::vector<OfficeView> offices() const;
    [[nodiscard]] economy::Kopecks emperor_gift() const;
    [[nodiscard]] std::optional<court::PetitionPlan> office_bid(court::VacancyId vacancy) const;
    [[nodiscard]] std::uint64_t office_work() const;
    [[nodiscard]] std::uint64_t staff_work() const;
    /// Own vacancies before replacements, each in role-definition order, sharing E10's checks.
    [[nodiscard]] std::vector<StaffOrder> staff_orders() const;
    [[nodiscard]] std::vector<court::Vacancy> vacancies() const;
    [[nodiscard]] std::vector<PetitionView> petitions() const;
    [[nodiscard]] std::optional<RealmView> realm() const;
    void political_opportunities(GoalFacts& facts) const;
    [[nodiscard]] std::uint64_t political_work(GoalKind goal) const;
    [[nodiscard]] std::vector<PoliticalChoice> political_actions(GoalKind goal) const;
    [[nodiscard]] std::optional<FaithPosition> faith_stance(std::int32_t faith_bias_pm = 1000) const;
    [[nodiscard]] std::optional<cmd::DonateToChurch> faith_council_donation() const;
    [[nodiscard]] std::vector<FaithChoice> faith_choices(std::array<LogEntry, 2>* notes = nullptr) const;
    [[nodiscard]] std::uint64_t faith_work() const;
    [[nodiscard]] std::vector<crisis::Claim> claims() const;
    [[nodiscard]] std::vector<crisis::ClaimSupport> claim_support() const;
    [[nodiscard]] std::vector<diplomacy::TreatyRow> treaties() const;
    [[nodiscard]] std::vector<events::Instance> event_queue() const;
    /// With the borrowed content graph, foreign armies in adjacent territory are visible. Without it,
    /// only own armies and rebels in own provinces are disclosed.
    [[nodiscard]] std::vector<army::Army> armies() const;
    [[nodiscard]] std::uint64_t army_work() const;
    [[nodiscard]] std::vector<ArmyChoice> army_choices() const;

private:
    const World& world_;
    DynastyId viewer_;
    const AiRules& rules_;
    const MarriageRules* marriage_;
    const army::ProvinceGraph* graph_;
    const CommandContent* content_;
    std::span<const family::Negotiation> reserved_envoys_;
    const std::vector<Command>* pending_;
    [[nodiscard]] CharacterId proposer() const;
    [[nodiscard]] std::int32_t gift_share() const;
    void append_estate_policies(std::vector<EstateChoice>& out, const GoalFacts& facts) const;
};
}  // namespace pat::sim::ai
