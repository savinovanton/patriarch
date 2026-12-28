#pragma once

#include "pat/ui/crisis_actions.hpp"

#include <array>
#include <optional>
#include <vector>

namespace pat::ui {

enum class PlotAccess { Rumour, Known, Member, Organizer };
enum class PlotStage { Forming, Ready, Executing };
enum class CoupOutcome { Success, Partial, Failed, Exposed };

struct PlotWindowView {
    bool open = false;
    std::string note;
};

struct PlotCreationOption {
    CrisisPerson candidate;
    CrisisControl create;
    std::optional<std::int32_t> strength_x100{};
};

struct JoinPlotPreview {
    CrisisPerson character;
    std::optional<std::int32_t> score_x100;
    Explanation explanation;
    CrisisControl invite;
    Explanation decision{};  ///< Compact public forecast, separate from the complete public explanation.
};

struct PlotContributionOption {
    std::string label;
    /// The initial one-point quote. Use a fresh quote if the selected amount changes.
    CrisisControl quote;
};

struct PlotContributionView {
    std::array<std::int16_t, 5> points{};
    std::int32_t total = 0;
};

struct PlotMemberView {
    CrisisPerson character;
    std::string role;
    std::optional<PlotContributionView> contributions;
    std::optional<CrisisControl> leave;
    std::vector<PlotContributionOption> contribute;
};

struct PlotDetectionRisk {
    std::int32_t chance_pm = 0;
    Explanation explanation;
};

struct DenunciationPending {
    std::uint32_t id = 0;
    std::string note;
    std::int32_t days_left = 0;
};

struct DenounceView {
    std::uint32_t plot = 0;
    CrisisHouseId accused{};
    std::string accused_name;
    std::string confirmed;
    std::string false_report;
    std::string participation_warning;
    std::optional<DenunciationPending> pending;
    std::optional<CrisisControl> send;
};

struct PlotView {
    std::uint32_t id = 0;
    PlotAccess access = PlotAccess::Rumour;
    std::string kind;
    PlotStage state = PlotStage::Forming;
    std::string state_label;
    CrisisPerson candidate;
    CrisisPerson organizer;
    PlotWindowView window;
    std::optional<std::int32_t> strength;
    std::optional<std::int32_t> secrecy_x100;
    std::optional<std::int32_t> readiness_x100;
    std::vector<PlotMemberView> members;
    std::optional<PlotDetectionRisk> detection;
    std::vector<std::pair<CrisisPerson, CrisisControl>> join;
    std::vector<JoinPlotPreview> invitations;
    std::optional<CrisisControl> execute;
    std::optional<DenounceView> denounce;
};

struct CoupRecordedRoll {
    std::uint8_t severity = 0;
    std::uint16_t roll = 0;
    std::uint16_t success_pm = 0;
    std::uint16_t partial_pm = 0;
    std::array<std::int32_t, 9> terms_x100{};
    Explanation power{};
    std::int32_t coup_power_x100 = 0;
    std::int32_t resist_power_x100 = 0;
};

struct CoupResultView {
    std::uint32_t plot = 0;
    std::uint32_t sequence = 0;
    CoupOutcome outcome = CoupOutcome::Success;
    std::string title;
    std::string date;
    CrisisPerson candidate;
    CrisisHouseId organizer{};
    std::optional<CoupRecordedRoll> recorded_roll;
};

/// Historical verdict for the reporting player. The chronicle retains the accused
/// head as of the verdict, not a pointer to a later head of the same house.
struct PlotReportResult {
    std::string date;
    std::string accused;
    std::string title;
    std::string description;
};

struct PlotListView {
    bool available = false;
    std::vector<PlotView> plots;
    bool can_create = false;
    std::vector<PlotCreationOption> create;
    std::string create_reason;
    std::string empty_title;
    std::string empty_note;
    std::vector<DenounceView> pending_reports;
    std::vector<CoupResultView> outcomes;
    std::string creation_warning{};
    std::string coup_warning{};  ///< consequences of a failed coup, shown before founding the plot
    std::vector<PlotReportResult> verdicts{};
};

struct CoupOutcomePreview {
    CoupOutcome outcome = CoupOutcome::Success;
    std::uint16_t chance_pm = 0;
    std::string title;
    std::string consequences;
};

struct CoupOddsView {
    std::int32_t coup_power_x100 = 0;
    std::int32_t resist_power_x100 = 0;
    std::int32_t guard_control_x100 = 0;
    Explanation power;
    Explanation chance;
    Explanation guard_control;
    std::array<CoupOutcomePreview, 3> outcomes;
};

struct CoupView {
    bool available = false;
    std::uint32_t plot = 0;
    CrisisPerson candidate;
    std::string capital;
    PlotWindowView window;
    std::optional<CoupOddsView> odds;
    std::string odds_note;
    std::string warning;
    std::optional<CrisisControl> execute;
    bool pending = false;
    std::string pending_note;
    std::optional<CoupResultView> result;
};

}  // namespace pat::ui
