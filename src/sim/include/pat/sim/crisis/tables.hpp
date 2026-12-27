#pragma once

#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/date.hpp"
#include "pat/sim/entity_ids.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

// World-owned state of the throne crisis (E12-T02, docs/dev/throne-crisis-model.md section 4, ADR-0010):
// the one Realm row, the emperor's suspicion of dynasties, claims and their support, plots and their
// members, denunciations, the stances of AI houses and the ring of coup outcomes. The tables are sparse
// (empty and the Realm default in a world without a crisis), sorted by key and bounded. World owns every
// mutation, bound and reference check; these types contain no rules. Persistence and hashing are E12-T03;
// the commands and systems are E12-T05 and later.
//
// Units (section 3): points of state are hundredths of a point (`_x100`, 0...10,000 = 0...100 points),
// probabilities are per-mille. No floating point.

namespace pat::sim::crisis {

using PlotId = std::uint32_t;
using DenunciationId = std::uint32_t;
using CoupLogSeq = std::uint32_t;

// ---- bounds (section 4) --------------------------------------------------------------------------------

inline constexpr std::size_t kMaxSuspicionRows = 128;
inline constexpr std::size_t kMaxClaims = 16;
inline constexpr std::size_t kMaxClaimSupport = 64;
inline constexpr std::size_t kMaxPlots = 20;
/// Structural ceiling of members per plot; the balance (`plot.max_members`) may bound it more tightly.
inline constexpr std::size_t kMaxMembersPerPlot = 12;
inline constexpr std::size_t kMaxPlotMembers = 240;
inline constexpr std::size_t kMaxDenunciations = 16;
inline constexpr std::size_t kMaxStances = 16;
inline constexpr std::size_t kCoupLogRing = 32;

/// Stability slots: the eight components (crisis::Component) and the ninth, the "legacy of the troubles".
inline constexpr std::size_t kStabilitySlots = kComponentCount + 1;
inline constexpr std::size_t kLegacySlot = kComponentCount;
inline constexpr std::size_t kContributionKinds = 5;
inline constexpr std::size_t kCoupTerms = 9;

/// Bounds of a point value in hundredths (0...100 points; contributions and targets are signed).
inline constexpr std::int32_t kMaxPointsX100 = 10000;
/// Per-mille ceiling of a probability or a roll.
inline constexpr std::uint16_t kPermille = 1000;

// ---- enumerations (numeric values are stable: the E12-T03 save stores them) ----------------------------

enum class InterregnumReason : std::uint8_t {
    None = 0,
    NoHeir = 1,        ///< no lawful heir
    LowStability = 2,  ///< stability below 30
    Contested = 3,     ///< a stronger claim contests the heir
    HouseDispute = 4,  ///< a succession dispute of the house (E8)
};
inline constexpr std::uint8_t kLastInterregnumReason = 4;

inline constexpr std::uint8_t kVacancy = 5;

/// Chronicle 4101 vacancy, 4102 lawful succession, 4103 interregnum, 4104 coup, 4105 scenario.
[[nodiscard]] constexpr std::int32_t throne_note(std::uint8_t reason) {
    return reason == kVacancy ? 4101 : 4101 + reason;
}

/// Stability band (for the threshold event): order, tension, crisis, collapse.
inline constexpr std::uint8_t kMaxStabilityBand = 3;
/// Phases 0...3 exist in M1; 4 and 5 are reserved for E18 (rejected until then).
inline constexpr std::uint8_t kMaxPhase = 3;
/// The phase of a vacant throne (the coup window, section 8.2).
inline constexpr std::uint8_t kCoupWindowPhase = 3;

enum class Illness : std::uint8_t { Healthy = 0, Unwell = 1, Grave = 2 };
inline constexpr std::uint8_t kLastIllness = 2;

/// Realm::flags.
inline constexpr std::uint8_t kRealmSovereignAway = 1U << 0;
inline constexpr std::uint8_t kRealmAtWar = 1U << 1;
inline constexpr std::uint8_t kRealmFlagMask = kRealmSovereignAway | kRealmAtWar;

/// Agenda levels across the projects (war 0...3, taxes -2...3, purges 0...3); the rules bound each.
inline constexpr std::int8_t kMinAgendaLevel = -2;
inline constexpr std::int8_t kMaxAgendaLevel = 3;
/// Bound of the agenda noise (per-mille).
inline constexpr std::int16_t kMaxAgendaNoisePm = 1000;

/// Suspicion band: calm (< 30), wary (30...59), suspects (60...79), investigation (>= 80).
inline constexpr std::uint8_t kMaxSuspicionBand = 3;

enum class ClaimBasis : std::uint8_t { Blood = 1, Appointed = 2, Marriage = 3, Force = 4 };
inline constexpr std::uint8_t kLastClaimBasis = 4;  ///< 5 Elective and 6 Regency are reserved (E34)

/// Claim::flags: the claim was pressed by the system (automatic claimants of an interregnum).
inline constexpr std::uint8_t kClaimBySystem = 1U << 0;
inline constexpr std::uint8_t kClaimFlagMask = kClaimBySystem;

/// Only "change the sovereign" exists in M1; 2 heir, 3 favorite, 4 reform are reserved (M2, E14).
enum class PlotKind : std::uint8_t { ChangeSovereign = 1 };
inline constexpr std::uint8_t kLastPlotKind = 1;

enum class PlotState : std::uint8_t { Forming = 1, Ready = 2, Executing = 3 };
inline constexpr std::uint8_t kLastPlotState = 3;

/// Plot::known: the sovereign knows of the plot (exposed, not yet suppressed).
inline constexpr std::uint8_t kPlotKnown = 1U << 0;
inline constexpr std::uint8_t kPlotKnownMask = kPlotKnown;

enum class PlotRole : std::uint8_t { Organizer = 1, Member = 2 };
inline constexpr std::uint8_t kLastPlotRole = 2;

/// Kinds of a contribution, the index into PlotMember::contrib.
enum class Contribution : std::uint8_t { Money = 0, Forces = 1, Influence = 2, Access = 3, Information = 4 };

/// Rebel (4) is not assigned in M1 (reserved for E18).
enum class Stance : std::uint8_t { Loyalist = 1, Opportunist = 2, Plotter = 3, Rebel = 4 };
inline constexpr std::uint8_t kLastStance = 3;

[[nodiscard]] inline constexpr bool is_assignable_stance(Stance stance) noexcept {
    const auto code = static_cast<std::uint8_t>(stance);
    return code >= 1 && code <= kLastStance;
}

enum class CoupOutcome : std::uint8_t { Success = 1, Partial = 2, Failed = 3, PlotExposed = 4 };
inline constexpr std::uint8_t kLastCoupOutcome = 4;

/// The severity of a failed coup: 1 exposed, 2 hard ("the forces survived"); 0 for other outcomes.
inline constexpr std::uint8_t kMaxCoupSeverity = 2;

/// Terms of the coup in CoupLogEntry::terms (section 8.9): four of the plot, five of the resistance.
enum class CoupTerm : std::uint8_t {
    GuardPull = 0,
    Strength = 1,
    Claim = 2,
    Surprise = 3,
    LoyalGarrison = 4,
    Authority = 5,
    LoyalFactions = 6,
    Alert = 7,
    RivalClaim = 8,
};

// ---- rows ----------------------------------------------------------------------------------------------

/// One item of the emperor's agenda (section 4.1): project 1 war, 2 taxes, 3 purges; 0 is an empty slot.
struct AgendaItem {
    std::uint8_t project = 0;
    std::int8_t level = 0;
    Date since = kNoDate;
    std::int32_t progress_x100 = 0;

    [[nodiscard]] bool operator==(const AgendaItem&) const = default;
};

/// The one row of the realm (section 4.1). The default (everything 0, kNoDate, counters 1) is the world
/// without a crisis; the scenario enables it. Counters start at 1 and are never reused.
struct Realm {
    std::uint8_t enabled = 0;
    DynastyId throne_house;
    DynastyId line_house;
    CharacterId emperor;  ///< invalid: the throne is vacant (interregnum)
    Date reign_start = kNoDate;
    Date interregnum_since = kNoDate;
    Date interregnum_until = kNoDate;
    InterregnumReason interregnum_reason = InterregnumReason::None;
    std::int32_t stability_x100 = 0;
    std::int32_t stability_delta_x100 = 0;
    /// Contributions of the components (crisis::Component) and the legacy slot; base + sum = stability.
    std::array<std::int32_t, kStabilitySlots> contrib_x100{};
    std::array<std::int32_t, kStabilitySlots> target_x100{};
    /// The code of the dominating term of each component (key `crisis.reason.<code>`).
    std::array<std::uint16_t, kComponentCount> reason{};
    Date last_calc = kNoDate;
    std::uint8_t band = 0;
    std::uint8_t phase = 0;
    std::uint8_t max_phase = 0;
    Date phase_since = kNoDate;
    std::int32_t war_fatigue_x100 = 0;
    std::int32_t church_conflict_x100 = 0;
    std::int32_t external_pressure_x100 = 0;
    std::int32_t purge_heat_x100 = 0;
    std::uint8_t flags = 0;
    std::int32_t authority_x100 = 0;
    Illness illness = Illness::Healthy;
    Date illness_since = kNoDate;
    Date protect_until = kNoDate;
    std::array<AgendaItem, kProjectCount> agenda{};
    Date agenda_date = kNoDate;
    std::int16_t agenda_noise_pm = 0;
    DynastyId purge_target;
    std::int32_t guard_control_x100 = 0;
    std::int32_t guard_shift_x100 = 0;
    std::uint32_t quota_cursor = 0;
    std::uint32_t incident_cursor = 0;
    PlotId next_plot_id = 1;
    DenunciationId next_denunciation_id = 1;
    CoupLogSeq next_log_seq = 1;

    [[nodiscard]] bool operator==(const Realm&) const = default;
};

/// The emperor's suspicion of a dynasty (section 4.2); a row exists while value > 0 or band > 0.
struct Suspicion {
    DynastyId dynasty;
    std::int32_t value_x100 = 0;
    std::uint8_t band = 0;
    Date since = kNoDate;

    [[nodiscard]] bool operator==(const Suspicion&) const = default;
};

/// A claim to the throne (section 4.3); keyed by the claimant.
struct Claim {
    CharacterId claimant;
    DynastyId house;  ///< the claimant's house when pressed
    ClaimBasis basis = ClaimBasis::Blood;
    Date pressed = kNoDate;
    std::uint8_t flags = 0;

    [[nodiscard]] bool operator==(const Claim&) const = default;
};

/// The support of a house for a claimant (section 4.3); at most one per house. The claimant may have
/// withdrawn: the row stays until the next command of the house and then counts for nothing.
struct ClaimSupport {
    DynastyId house;
    CharacterId claimant;
    Date since = kNoDate;

    [[nodiscard]] bool operator==(const ClaimSupport&) const = default;
};

/// A living plot (section 4.4); finished plots leave only the ring of coup outcomes and the chronicle.
struct Plot {
    PlotId id = 0;
    PlotKind kind = PlotKind::ChangeSovereign;
    PlotState state = PlotState::Forming;
    DynastyId organizer;
    CharacterId organizer_char;  ///< the only one who decides the coup
    CharacterId candidate;       ///< whom to put on the throne
    CharacterId target;          ///< the sovereign when created; invalid for a vacant throne
    Date created = kNoDate;
    Date decision = kNoDate;  ///< the coup decision; kNoDate until Executing
    std::int32_t readiness_x100 = 0;
    std::int32_t secrecy_x100 = 0;
    std::int32_t exposure_x100 = 0;
    std::uint8_t known = 0;

    [[nodiscard]] bool operator==(const Plot&) const = default;
};

/// A member of a plot (section 4.4); keyed by (plot, character). Contributions are points of strength
/// by Contribution kind; the strength of the plot is min(100, their sum).
struct PlotMember {
    PlotId plot = 0;
    CharacterId character;
    DynastyId dynasty;
    PlotRole role = PlotRole::Member;
    Date joined = kNoDate;
    std::array<std::int16_t, kContributionKinds> contrib{};

    [[nodiscard]] bool operator==(const PlotMember&) const = default;
};

/// A denunciation under investigation (section 4.5); one unresolved per (denouncer, accused).
struct Denunciation {
    DenunciationId id = 0;
    DynastyId denouncer;
    DynastyId accused;
    PlotId plot = 0;  ///< the plot named (0: none); may have ended since
    Date filed = kNoDate;
    Date resolve_on = kNoDate;

    [[nodiscard]] bool operator==(const Denunciation&) const = default;
};

/// The stance of an AI house of the scenario (section 4.6).
struct StanceRow {
    DynastyId dynasty;
    Stance stance = Stance::Loyalist;
    std::int32_t loyalty_x100 = 0;  ///< -10,000...10,000
    Date since = kNoDate;
    Date last_review = kNoDate;

    [[nodiscard]] bool operator==(const StanceRow&) const = default;
};

/// An outcome of a coup or an exposure (section 4.7); the ring keeps the last kCoupLogRing.
struct CoupLogEntry {
    CoupLogSeq seq = 0;
    PlotId plot = 0;
    Date date = kNoDate;
    DynastyId organizer;
    CharacterId candidate;
    CharacterId target;
    CoupOutcome outcome = CoupOutcome::Success;
    std::uint8_t severity = 0;
    std::uint16_t roll = 0;  ///< per-mille, 0 for PlotExposed
    std::uint16_t p_success = 0;
    std::uint16_t p_partial = 0;
    /// Terms in CoupTerm order, hundredths of a point.
    std::array<std::int32_t, kCoupTerms> terms{};

    [[nodiscard]] bool operator==(const CoupLogEntry&) const = default;
};

/// Primary crisis state; the indexes are derived by World (crisis::Indexes).
struct State {
    Realm realm;
    std::vector<Suspicion> suspicion;         ///< by dynasty
    std::vector<Claim> claims;                ///< by claimant
    std::vector<ClaimSupport> support;        ///< by house
    std::vector<Plot> plots;                  ///< by id
    std::vector<PlotMember> members;          ///< by (plot, character)
    std::vector<Denunciation> denunciations;  ///< by id
    std::vector<StanceRow> stances;           ///< by dynasty
    std::vector<CoupLogEntry> coup_log;       ///< ring, ascending seq

    [[nodiscard]] bool operator==(const State&) const = default;
};

/// Derived indexes over State (section 4.8). Never saved, hashed or compared; World rebuilds them after
/// a load (World::rebuild_crisis_indexes) and keeps them in step with every mutation.
struct Indexes {
    std::vector<std::pair<CharacterId, PlotId>> plot_by_member;     ///< sorted
    std::vector<std::pair<DynastyId, CharacterId>> claim_by_house;  ///< sorted

    [[nodiscard]] bool operator==(const Indexes&) const = default;
};

}  // namespace pat::sim::crisis
