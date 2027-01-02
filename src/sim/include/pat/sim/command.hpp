#pragma once

#include "pat/core/result.hpp"
#include "pat/sim/army/command_types.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/world.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

// Commands are the ONLY way UI, AI and scenarios change the simulation state (ADR-0001).
// A command is validated against the current world and then applied at a tick boundary; both the
// outcome and the command itself go to the command log, which makes replays possible.

namespace pat::sim {

struct TraitCatalog;
struct MarriageRules;
struct SuccessionRules;
struct CourtRules;
struct RelationsRules;
struct InfluenceRules;
class FaithPolicy;
class EmperorSource;
struct CommandChanges;
struct ServantNames;
namespace army {
class Routes;
}
namespace game {
struct FoundingRules;
struct GameRules;
struct KeyDecision;
}  // namespace game
namespace economy {
struct EconomyRules;
}
namespace diplomacy {
struct DiplomacyRules;
}
namespace events {
class EventSet;
struct EventSettings;
}  // namespace events

/// Stable numeric tags: these values are written to replay files and must never change. They are
/// NOT the position of the command in CommandPayload: the table in command.cpp maps each payload
/// type to its tag, so that epics can reserve blocks (ADR-0006 D5, docs/dev/save-format.md section 6):
///   1..5 E1   6..31 E7 (characters and dynasties)   32..63 E9   64..95 E8   96..127 E11
///   128.. E10, E12, E30 and later epics. Tags are `u16` in memory and a varint on the wire (E13-T03,
///   ADR-0011): 1..127 take one byte, 128..16383 two (kMaxCommandTag in command_log.hpp).
enum class CommandType : std::uint16_t {
    SetProvinceOwner = 1,
    CreateCharacter = 2,
    KillCharacter = 3,
    SetDynastyHead = 4,
    AdjustHonor = 5,
    Die = 6,                           // E7-T04
    Marry = 7,                         // E7-T03
    EndMarriage = 8,                   // E7-T03
    CreatePerson = 9,                  // E7-T02
    Birth = 10,                        // E7-T12
    Conceive = 11,                     // E7-T12
    SetEducation = 12,                 // E7-T13
    ComeOfAge = 13,                    // E7-T13
    GrantTrait = 14,                   // E7-T08
    RevokeTrait = 15,                  // E7-T08
    PlanDeath = 16,                    // E7-T10
    AdjustUnity = 17,                  // E7-T14
    RecordChronicle = 18,              // E7-T16
    AdjustOpinion = 19,                // E7-T17
    AdjustPrestige = 20,               // E7-T14
    AdjustHonorWithReason = 21,        // E7-T14
    SetFeudLevel = 22,                 // E7-T28
    MediateFeud = 23,                  // E7-T31
    GiftToMember = 24,                 // E7-T31
    AdjustInfluence = 28,              // E7-T41
    SetTaxPolicy = 32,                 // E9-T12
    SetRecruitPolicy = 33,             // E9-T12
    ConscriptRecruits = 34,            // E9-T13
    AssignProvinceAdministrator = 35,  // E9-T10
    StartConstruction = 36,            // E9-T16
    CancelConstruction = 37,           // E9-T16
    TakeLoan = 38,                     // E9-T15
    RepayLoan = 39,                    // E9-T15
    SetQuota = 40,                     // E9-T14
    SendMarriageEnvoy = 64,            // E8-T08
    WithdrawMarriageEnvoy = 65,        // E8-T08
    RespondMarriage = 66,              // E8-T09
    Betroth = 67,                      // E8-T10
    BreakBetrothal = 68,               // E8-T10
    Tonsure = 69,                      // E8-T12
    SetHeir = 70,                      // E8-T15
    ChangeSuccessionLaw = 71,          // E8-T15
    Disown = 72,                       // E8-T15
    AssignRegent = 73,                 // E8-T17
    DismissRegent = 74,                // E8-T17
    ResolveSuccessionDispute = 75,     // E8-T16
    GrantLand = 76,                    // E8-T18
    AssignGodparents = 77,             // E8-T13
    Wed = 78,                          // E8-T10
    OpenSuccessionDispute = 79,        // E8-T16
    Succeed = 80,                      // E8-T16
    SettleWidowhood = 81,              // E8-T10
    RegencyCheck = 82,                 // E8-T17
    PartitionEstate = 83,              // E8-T18
    ChooseEventOption = 96,            // E11-T12
    DeferEvent = 97,                   // E11-T12
    AcknowledgeJournal = 98,           // E11-T16
    SetEventSettings = 99,             // E11-T12
    FireEvent = 100,                   // E11-T17
    SetEventFlag = 101,                // E11-T17
    SetEventVariable = 102,            // E11-T17
    EventSetReloaded = 110,            // E11-T17, log/replay marker
    PostEventMoney = 103,              // E11-T10
    AdjustSkill = 104,                 // E11-T09
    AdjustHealth = 105,                // E11-T09
    AdjustStress = 106,                // E11-T09
    AdjustProvinceUnrest = 107,        // E11-T10
    AdjustProvinceControl = 108,       // E11-T10
    AdjustGroupMood = 109,             // E11-T10
    AssignOffice = 128,                // E10-T06
    ResignOffice = 129,                // E10-T06
    DismissOffice = 130,               // E10-T06
    PetitionForOffice = 131,           // E10-T08
    WithdrawPetition = 132,            // E10-T08
    DecideAppointment = 133,           // E10-T07
    HireServant = 134,                 // E10-T12
    FireServant = 135,                 // E10-T12
    GiftToEmperor = 136,               // E10-T14
    AdjustFavor = 137,                 // E10-T14
    AdjustServantLoyalty = 138,        // E10-T13
    OpenVacancy = 139,                 // E10-T07
    AssignParty = 140,                 // E10-T15
    EndDisgrace = 141,                 // E10-T11
    SetRealmState = 144,               // E12-T05 Monthly, T07 Illness, T16 scenario opening
    SetCrisisPhase = 145,              // E12-T06
    SetEmperorAgenda = 146,            // E12-T09
    AdjustSuspicion = 147,             // E12-T10
    Denounce = 148,
    PressClaim = 149,  // E12-T08
    WithdrawClaim = 150,
    SupportClaim = 151,
    StartPlot = 152,
    JoinPlot = 153,
    LeavePlot = 154,
    ContributeToPlot = 155,
    ExecuteCoup = 156,  // E12-T14
    ResolveCoup = 157,  // E12-T14
    TransferThrone = 158,
    SetGuardControl = 159,      // E12-T11
    SetRealmInput = 160,        // E12-T05
    AdvancePlot = 161,          // E12-T12
    ResolveDenunciation = 162,  // E12-T10
    SetStance = 163,            // E12-T13
    SetServantMarket = 142,     // E10-T12
    RaiseArmy = 176,
    DisbandArmy = 177,
    MergeArmies = 178,
    SplitArmy = 179,
    AssignCommander = 180,
    OrderMove = 181,
    OrderSiege = 182,
    AssignToFront = 183,
    RecallFromFront = 184,
    StepArmy = 185,
    ResolveBattle = 186,
    AdvanceSiege = 187,
    SpawnInsurgents = 188,
    SetFrontState = 189,
    ApplyArmyAttrition = 190,
    SetFortress = 191,
    ConfigureAgent = 192,
    AgentDeliberated = 193,
    AgentCommandRejected = 194,
    SetAgentTier = 195,
    FoundDynasty = 168,       // E30-T09
    SetPlayerDynasty = 169,   // E30-T09
    SetGoal = 170,            // E30-T11
    ChangeGoal = 171,         // E30-T11
    EndGame = 172,            // E30-T11
    ResolveGoal = 174,        // E30-T11
    RecordKeyDecision = 173,  // E30-T14
    SetAiOptions = 196,
    AdjustAgentGoal = 197,    // E17-T16
    AdjustRelation = 209,     // E15-T05
    SetFaithStance = 216,     // E31
    DonateToChurch = 217,     // E31
    SetChurchPolicy = 218,    // E31
    AdjustChurchState = 219,  // E31
    AdjustChurchFavor = 220,  // E31
    ApplyFaithStance = 221,   // E31
    AdjustFaithShare = 222,   // E31
    AdvanceChurchHead = 223,  // E31
};

static_assert(static_cast<std::uint16_t>(CommandType::AssignOffice) == 128);
static_assert(static_cast<std::uint16_t>(CommandType::ResignOffice) == 129);
static_assert(static_cast<std::uint16_t>(CommandType::DismissOffice) == 130);
static_assert(static_cast<std::uint16_t>(CommandType::PetitionForOffice) == 131);
static_assert(static_cast<std::uint16_t>(CommandType::WithdrawPetition) == 132);
static_assert(static_cast<std::uint16_t>(CommandType::DecideAppointment) == 133);
static_assert(static_cast<std::uint16_t>(CommandType::OpenVacancy) == 139);
static_assert(static_cast<std::uint16_t>(CommandType::EndDisgrace) == 141);

/// Why a marriage is ended by cmd::EndMarriage. Death is not a reason: Die ends the marriage itself.
enum class MarriageEnd : std::uint8_t { Annulment, Tonsure };
inline constexpr std::uint8_t kMarriageEndCount = 2;

namespace cmd {

struct SetFaithStance {
    DynastyId house;
    std::uint8_t target = 0;
    [[nodiscard]] bool operator==(const SetFaithStance&) const = default;
};

struct DonateToChurch {
    DynastyId house;
    std::int64_t amount_kop = 0;
    std::uint8_t purpose = 0;
    [[nodiscard]] bool operator==(const DonateToChurch&) const = default;
};

struct AdjustChurchFavor {
    DynastyId house;
    std::int32_t delta_x100 = 0;
    std::uint16_t reason = 0;
    [[nodiscard]] bool operator==(const AdjustChurchFavor&) const = default;
};

struct ApplyFaithStance {
    static constexpr std::uint8_t kTransition = 1, kEvent = 2;
    DynastyId house;
    std::uint8_t target = 0, faith = 0, source = 0;
    [[nodiscard]] bool operator==(const ApplyFaithStance&) const = default;
};

/// The system draws once before emitting Resolve. A zero outcome postpones a vacant throne.
struct AdvanceChurchHead {
    static constexpr std::uint8_t kConvene = 1, kResolve = 2, kSetHead = 3;
    std::uint8_t stage = 0, form = 0, outcome = 0;
    std::uint16_t p_pm = 0, roll = 0;
    [[nodiscard]] bool operator==(const AdvanceChurchHead&) const = default;
};

/// Monthly values are a single simultaneous step, while a scenario changes just one metric.
struct AdjustChurchState {
    static constexpr std::uint8_t kMonthly = 1;
    static constexpr std::uint8_t kDelta = 2;
    static constexpr std::uint8_t kAuthority = 1, kUnity = 2, kDependence = 3, kVetoHeat = 4,
                                  kCouncilSupport = 5;
    std::uint8_t kind = kMonthly;
    std::int32_t authority_x100 = 0, unity_x100 = 0, dependence_x100 = 0;
    std::uint8_t agenda = 0;
    std::int32_t veto_heat_x100 = 0;
    std::uint16_t ob_avg_pm = 0;
    std::uint8_t council_form = static_cast<std::uint8_t>(religion::HeadForm::Patriarch);
    std::int32_t council_pressure_x100 = 0;
    std::uint8_t field = 0;
    std::int32_t delta_x100 = 0;
    [[nodiscard]] bool operator==(const AdjustChurchState&) const = default;
};

/// System policy change. Scripted scenarios can replace an autonomous lock.
struct SetChurchPolicy {
    std::uint8_t level = 0;
    std::uint8_t lock_months = 0;
    std::uint16_t reason = static_cast<std::uint16_t>(religion::ReligionReason::Drift);
    [[nodiscard]] bool operator==(const SetChurchPolicy&) const = default;
};

/// System-only provincial adjustment, in per mille. Events can cross the community floor.
struct AdjustFaithShare {
    ProvinceId province;
    std::uint8_t faith = 0;
    std::int16_t delta_pm = 0;
    std::uint16_t reason = static_cast<std::uint16_t>(religion::ReligionReason::Scenario);
    [[nodiscard]] bool operator==(const AdjustFaithShare&) const = default;
};

inline constexpr std::uint8_t kResetAgent = 1U << 0;
inline constexpr std::uint8_t kRemoveAgent = 1U << 1;

struct ConfigureAgent {
    DynastyId dynasty;
    ai::AgentKind kind = ai::AgentKind::Dynasty;
    HouseAiMode mode = HouseAiMode::Agent;
    std::uint8_t base_tier = 1;
    ai::Archetype archetype = ai::Archetype::Ambitious;
    std::uint8_t flags = 0;
    bool operator==(const ConfigureAgent&) const = default;
};

enum class AgentPassOutcome : std::uint8_t { Complete = 1, Partial = 2 };

struct AgentDeliberated {
    DynastyId dynasty;
    AgentPassOutcome outcome = AgentPassOutcome::Complete;
    /// After the pass source date, and not before the following commit boundary.
    Date next_due = kNoDate;
    std::uint16_t ap = 0;
    Date ap_month = kNoDate;
    std::uint32_t wu = 0;
    std::uint8_t issued = 0;
    ai::Frame frame;
    std::vector<ai::Goal> goals;
    std::uint8_t commit_goal = 0;
    std::uint64_t commit_object = 0;
    Date commit_since = kNoDate;
    std::int32_t commit_utility = 0;
    std::vector<ai::LogEntry> log;
    std::vector<ai::Cooldown> cooldowns;
    bool operator==(const AgentDeliberated&) const = default;
};

struct AgentCommandRejected {
    DynastyId dynasty;
    std::uint16_t tag = 0;
    std::uint16_t denial = 0;
    std::uint64_t object = 0;
    std::uint8_t goal = 0;
    bool operator==(const AgentCommandRejected&) const = default;
};

/// Temporary bias supplied by an E11 event. It does not by itself select the goal.
struct AdjustAgentGoal {
    DynastyId dynasty;
    std::uint8_t goal = 0;
    std::int32_t bias_pm = 0;
    Date until = kNoDate;
    bool operator==(const AdjustAgentGoal&) const = default;
};

struct SetAgentTier {
    DynastyId dynasty;
    std::uint8_t tier = 1;
    Date until = kNoDate;
    std::uint16_t reason = 0;
    bool operator==(const SetAgentTier&) const = default;
};

struct FoundDynasty {
    game::CustomTexts custom;
    std::uint16_t founder_name = 0;
    std::uint16_t father_name = 0;
    std::uint8_t faith = 0;
    ProvinceId province;
    std::uint8_t family = 1;
    [[nodiscard]] bool operator==(const FoundDynasty&) const = default;
};

struct SetPlayerDynasty {
    DynastyId dynasty;
    [[nodiscard]] bool operator==(const SetPlayerDynasty&) const = default;
};

/// Internal receipt for an accepted player action. The pre-action snapshot belongs to that
/// tick's command journal and is reconstructed on replay, never provided by external input.
struct RecordKeyDecision {
    std::uint16_t tag = 0;
    std::uint32_t arg = 0;
    std::uint32_t event = 0;
    std::uint8_t option = 0;
    std::uint8_t weight = 0;
    [[nodiscard]] bool operator==(const RecordKeyDecision&) const = default;
};

struct SetGoal {
    std::uint8_t slot = 0;
    game::Goal goal = game::Goal::Survive;
    [[nodiscard]] bool operator==(const SetGoal&) const = default;
};

struct ChangeGoal {
    std::uint8_t slot = 0;
    game::Goal goal = game::Goal::Survive;
    [[nodiscard]] bool operator==(const ChangeGoal&) const = default;
};

struct EndGame {
    game::GameStatus status = game::GameStatus::None;
    game::EndReason reason = game::EndReason::None;
    [[nodiscard]] bool operator==(const EndGame&) const = default;
};

struct ResolveGoal {
    std::uint8_t slot = 0;
    game::GoalState state = game::GoalState::Active;
    [[nodiscard]] bool operator==(const ResolveGoal&) const = default;
};

struct SetAiOptions {
    std::uint8_t enabled = 1;
    ai::Difficulty difficulty = ai::Difficulty::Realistic;
    std::uint8_t flags = 0;
    bool operator==(const SetAiOptions&) const = default;
};

struct PressClaim {
    CharacterId claimant;
    crisis::ClaimBasis basis = crisis::ClaimBasis::Blood;
    std::uint8_t flags = 0;
    [[nodiscard]] bool operator==(const PressClaim&) const = default;
};

struct WithdrawClaim {
    CharacterId claimant;
    std::uint8_t reason = 1;
    [[nodiscard]] bool operator==(const WithdrawClaim&) const = default;
};

struct SupportClaim {
    CharacterId claimant;
    std::uint8_t support = 1;
    [[nodiscard]] bool operator==(const SupportClaim&) const = default;
};

struct StartPlot {
    crisis::PlotKind kind = crisis::PlotKind::ChangeSovereign;
    CharacterId candidate{};
    CharacterId target{};
    CharacterId organizer_char{};
    [[nodiscard]] bool operator==(const StartPlot&) const = default;
};

struct JoinPlot {
    static constexpr std::uint8_t kInvite = 1U << 0;
    crisis::PlotId plot = 0;
    DynastyId house{};
    CharacterId character{};
    std::uint8_t flags = 0;
    [[nodiscard]] bool operator==(const JoinPlot&) const = default;
};

struct LeavePlot {
    static constexpr std::uint8_t kVoluntary = 1;
    static constexpr std::uint8_t kDied = 2;
    static constexpr std::uint8_t kIneligible = 3;
    static constexpr std::uint8_t kClosed = 4;
    crisis::PlotId plot = 0;
    CharacterId character{};
    std::uint8_t reason = kVoluntary;
    [[nodiscard]] bool operator==(const LeavePlot&) const = default;
};

struct ContributeToPlot {
    crisis::PlotId plot = 0;
    CharacterId character{};
    crisis::Contribution kind = crisis::Contribution::Money;
    std::int16_t points = 0;
    std::int64_t money_kop = 0;
    [[nodiscard]] bool operator==(const ContributeToPlot&) const = default;
};

struct ExecuteCoup {
    crisis::PlotId plot = 0;
    [[nodiscard]] bool operator==(const ExecuteCoup&) const = default;
};

struct ResolveCoup {
    crisis::PlotId plot = 0;
    crisis::CoupOutcome outcome = crisis::CoupOutcome::Success;
    std::uint8_t severity = 0;
    std::uint16_t roll = 0;
    std::uint16_t p_success = 0;
    std::uint16_t p_partial = 0;
    std::array<std::int32_t, crisis::kCoupTerms> terms{};
    [[nodiscard]] bool operator==(const ResolveCoup&) const = default;
};

struct AdvancePlot {
    static constexpr std::uint8_t kWeekly = 1;
    static constexpr std::uint8_t kDiscovered = 2;
    static constexpr std::uint8_t kVoid = 3;
    static constexpr std::uint8_t kReady = 4;
    crisis::PlotId plot = 0;
    std::uint8_t step = kWeekly;
    std::int32_t readiness_x100 = 0;
    std::int32_t secrecy_x100 = 0;
    std::int32_t exposure_x100 = 0;
    std::uint8_t known = 0;
    [[nodiscard]] bool operator==(const AdvancePlot&) const = default;
};

struct TransferThrone {
    CharacterId to;
    std::uint8_t reason = 1;
    std::uint16_t interregnum_days = 0;
    crisis::InterregnumReason interregnum_reason = crisis::InterregnumReason::None;
    [[nodiscard]] bool operator==(const TransferThrone&) const = default;
};

/// Tag 144. Each kind has a distinct wire body. Only the scenario may issue Init at tick zero.
struct SetRealmState {
    static constexpr std::uint8_t kInit = 1;
    static constexpr std::uint8_t kMonthly = 2;
    static constexpr std::uint8_t kIllness = 3;
    std::uint8_t kind = kMonthly;
    std::int32_t stability_x100 = 0;
    std::int32_t delta_x100 = 0;
    std::array<std::int32_t, crisis::kStabilitySlots> contrib_x100{};
    std::array<std::int32_t, crisis::kStabilitySlots> target_x100{};
    std::array<std::uint16_t, crisis::kComponentCount> reason{};
    std::uint8_t band = 0;
    std::int8_t crossed = 0;
    std::int32_t authority_x100 = 0;
    std::int32_t war_fatigue_x100 = 0;
    std::int32_t church_conflict_x100 = 0;
    std::int32_t external_pressure_x100 = 0;
    std::int32_t purge_heat_x100 = 0;
    Date last_calc = kNoDate;
    std::uint32_t quota_cursor = 0;
    std::uint32_t incident_cursor = 0;
    CharacterId emperor{};
    crisis::Illness illness = crisis::Illness::Healthy;
    // Opening-only fields. Agenda entries start together at the scenario date, with zero progress.
    DynastyId throne_house{};
    DynastyId line_house{};
    Date reign_start = kNoDate;
    Date protect_until = kNoDate;
    std::uint8_t phase = 0;
    std::uint8_t flags = 0;
    std::array<std::uint8_t, crisis::kProjectCount> projects{};
    std::array<std::int8_t, crisis::kProjectCount> levels{};
    [[nodiscard]] bool operator==(const SetRealmState&) const = default;
};

/// E12-T06. A receipt can only be applied against its original phase.
struct SetCrisisPhase {
    std::uint8_t phase = 0;
    std::uint8_t previous = 0;
    std::uint16_t reason = 0;
    [[nodiscard]] bool operator==(const SetCrisisPhase&) const = default;
};

struct AdjustSuspicion {
    DynastyId dynasty;
    std::int32_t delta_x100 = 0;
    std::uint16_t reason = 0;
    std::int8_t crossed = 0;  ///< Set by the command processor, never by the sender.
    [[nodiscard]] bool operator==(const AdjustSuspicion&) const = default;
};

struct Denounce {
    crisis::PlotId plot = 0;
    DynastyId accused;
    [[nodiscard]] bool operator==(const Denounce&) const = default;
};

struct ResolveDenunciation {
    static constexpr std::uint8_t kConfirmed = 1;
    static constexpr std::uint8_t kFalse = 2;
    static constexpr std::uint8_t kInconclusive = 3;
    crisis::DenunciationId id = 0;
    std::uint8_t verdict = 0;
    std::uint16_t roll = 0;
    std::uint16_t p_confirm = 0;
    std::uint8_t truth = 0;
    [[nodiscard]] bool operator==(const ResolveDenunciation&) const = default;
};

struct AgendaSlot {
    crisis::ProjectKind project = crisis::ProjectKind::War;
    std::int8_t level = 0;
    std::int32_t progress_x100 = 0;
    [[nodiscard]] bool operator==(const AgendaSlot&) const = default;
};

struct SetEmperorAgenda {
    std::array<AgendaSlot, crisis::kProjectCount> slots{{
        {crisis::ProjectKind::War, 0, 0},
        {crisis::ProjectKind::Taxes, 0, 0},
        {crisis::ProjectKind::Purges, 0, 0},
    }};
    std::int16_t noise_pm = 0;
    DynastyId purge_target{};
    [[nodiscard]] bool operator==(const SetEmperorAgenda&) const = default;
};

/// The monthly pass and an explicit event both record the resulting snapshot.
struct SetGuardControl {
    static constexpr std::uint16_t kMonthly = 0;
    static constexpr std::uint16_t kShift = 1;
    static constexpr std::uint16_t kUnreliable = 20;
    static constexpr std::uint16_t kDestroyed = 21;
    std::int32_t value_x100 = 0;
    std::int32_t shift_x100 = 0;
    std::uint16_t reason = kMonthly;
    [[nodiscard]] bool operator==(const SetGuardControl&) const = default;
};

/// Tag 160: point values use hundredths; flag slots use kRealmFlagMask bits.
struct SetRealmInput {
    std::uint8_t slot = 1;  ///< war, church, external pressure, authority, set flags, clear flags
    std::uint8_t mode = 1;  ///< 1 set, 2 add (flag slots accept set only)
    std::int32_t value = 0;
    [[nodiscard]] bool operator==(const SetRealmInput&) const = default;
};

/// System assignment of a tracked dynasty's current stance and loyalty.
struct SetStance {
    DynastyId dynasty{};
    crisis::Stance stance = crisis::Stance::Opportunist;
    std::int32_t loyalty_x100 = 0;
    [[nodiscard]] bool operator==(const SetStance&) const = default;
};

struct AssignOffice {
    court::OfficeTypeId type = 0;
    std::uint32_t locus = 0;
    CharacterId character;
    std::uint8_t flags = 0;  ///< Only court::kOfficeExceptional is a wire flag.
    CharacterId patron;
    [[nodiscard]] bool operator==(const AssignOffice&) const = default;
};

enum class OfficeResignReason : std::uint8_t { Voluntary = 1, Died, Tonsured, Ineligible, SeatClosed };

struct ResignOffice {
    court::OfficeId office = 0;
    OfficeResignReason reason = OfficeResignReason::Voluntary;
    [[nodiscard]] bool operator==(const ResignOffice&) const = default;
};

enum class OfficeDismissReason : std::uint8_t { Sovereign = 1, Investigation, Purge, Event };

struct DismissOffice {
    court::OfficeId office = 0;
    OfficeDismissReason reason = OfficeDismissReason::Sovereign;
    std::uint16_t disgrace_days = 0;
    [[nodiscard]] bool operator==(const DismissOffice&) const = default;
};

struct PetitionForOffice {
    court::VacancyId vacancy = 0;
    CharacterId candidate{};
    economy::Kopecks gift_kop = 0;
    std::uint8_t flags = 0;
    std::uint16_t influence_x100 = 0;
    [[nodiscard]] bool operator==(const PetitionForOffice&) const = default;
};

struct WithdrawPetition {
    static constexpr std::uint8_t kVoluntary = 1;
    static constexpr std::uint8_t kCandidateLeft = 2;
    static constexpr std::uint8_t kVacancyClosed = 3;
    court::PetitionId petition = 0;
    std::uint8_t reason = kVoluntary;
    [[nodiscard]] bool operator==(const WithdrawPetition&) const = default;
};

/// The emperor's shortlist is immutable after validation. The first contender wins an appointment.
struct DecideAppointment {
    court::VacancyId vacancy = 0;
    court::DecisionResult result = court::DecisionResult::NoCandidate;
    bool exceptional = false;
    std::vector<court::Contender> contenders{};
    [[nodiscard]] bool operator==(const DecideAppointment&) const = default;
};

struct OpenVacancy {
    court::OfficeTypeId type = 0;
    std::uint32_t locus = 0;
    court::VacancyReason reason = court::VacancyReason::NewSeat;
    CharacterId previous_holder;
    [[nodiscard]] bool operator==(const OpenVacancy&) const = default;
};

/// The court holder pass removes an expired disgrace from a character.
struct EndDisgrace {
    CharacterId character;

    [[nodiscard]] bool operator==(const EndDisgrace&) const = default;
};

struct HireServant {
    court::ServantRole role = court::ServantRole::Steward;
    std::uint8_t index = 0;
    [[nodiscard]] bool operator==(const HireServant&) const = default;
};

enum class ServantFireReason : std::uint8_t { Dismissed = 1, Quit, DynastyExtinct, Betrayed, Retired };

struct FireServant {
    court::ServantId servant = 0;
    ServantFireReason reason = ServantFireReason::Dismissed;
    [[nodiscard]] bool operator==(const FireServant&) const = default;
};

struct SetServantMarket {
    std::int32_t month = 0;
    std::uint64_t seed = 0;
    [[nodiscard]] bool operator==(const SetServantMarket&) const = default;
};

struct GiftToEmperor {
    DynastyId dynasty;
    std::int64_t amount_kop;
    [[nodiscard]] bool operator==(const GiftToEmperor&) const = default;
};

struct AdjustFavor {
    DynastyId dynasty;
    std::int32_t delta_x100;
    std::int8_t service_delta = 0;
    std::uint16_t reason = 0;
    std::int8_t crossed = 0;  ///< -1 below the low threshold, +1 above the high threshold
    [[nodiscard]] bool operator==(const AdjustFavor&) const = default;
};

struct AdjustServantLoyalty {
    court::ServantId servant = 0;
    std::int16_t delta = 0;
    std::uint16_t reason = 0;
    [[nodiscard]] bool operator==(const AdjustServantLoyalty&) const = default;
};

struct AssignParty {
    DynastyId dynasty;
    court::Party party = court::Party::None;
    [[nodiscard]] bool operator==(const AssignParty&) const = default;
};

struct GrantTrait {
    CharacterId character;
    std::uint16_t trait = 0;
    [[nodiscard]] bool operator==(const GrantTrait&) const = default;
};

struct RevokeTrait {
    CharacterId character;
    std::uint16_t trait = 0;
    [[nodiscard]] bool operator==(const RevokeTrait&) const = default;
};

struct SetProvinceOwner {
    ProvinceId province;
    DynastyId new_owner;  // invalid = unowned (system only)
    [[nodiscard]] bool operator==(const SetProvinceOwner&) const = default;
};
struct CreateCharacter {
    DynastyId dynasty;
    Date birth_date;
    Sex sex = Sex::Male;
    CharacterId father;
    CharacterId mother;
    [[nodiscard]] bool operator==(const CreateCharacter&) const = default;
};
struct KillCharacter {
    CharacterId character;
    [[nodiscard]] bool operator==(const KillCharacter&) const = default;
};
struct SetDynastyHead {
    DynastyId dynasty;
    CharacterId head;
    [[nodiscard]] bool operator==(const SetDynastyHead&) const = default;
};
struct AdjustHonor {
    DynastyId dynasty;
    std::int32_t delta = 0;
    [[nodiscard]] bool operator==(const AdjustHonor&) const = default;
};

struct AdjustUnity {
    DynastyId dynasty;
    core::Fixed32 delta;
    StandingReason reason = kStandingReasonUnspecified;
    [[nodiscard]] bool operator==(const AdjustUnity&) const = default;
};

struct AdjustPrestige {
    DynastyId dynasty;
    core::Fixed32 delta;
    StandingReason reason = kStandingReasonUnspecified;
    [[nodiscard]] bool operator==(const AdjustPrestige&) const = default;
};

/// Dynasty-mode honor change with a reason. The legacy AdjustHonor tag keeps its original layout.
struct AdjustHonorWithReason {
    DynastyId dynasty;
    std::int32_t delta = 0;
    StandingReason reason = kStandingReasonUnspecified;
    [[nodiscard]] bool operator==(const AdjustHonorWithReason&) const = default;
};

/// System-only change in hundredths of an influence point; nonzero delta in [-30000, 30000].
struct AdjustInfluence {
    DynastyId dynasty;
    std::int32_t delta_x100 = 0;
    InfluenceReason reason = InfluenceReason::Scenario;
    [[nodiscard]] bool operator==(const AdjustInfluence&) const = default;
};

/// Full character creation (scenarios, births): every column of CharacterInit. Unlike
/// World::create_character, out-of-range values are rejected by validate() instead of clamped.
/// System only.
struct CreatePerson {
    CharacterInit init;
    [[nodiscard]] bool operator==(const CreatePerson&) const = default;
};

/// A character dies (E7-T04): the row moves to the archive, see World::die. System only (the player
/// "kills" through the commands of intrigue, execution and war, which end in Die issued by the
/// system), dynasty mode only. In E1 mode KillCharacter is the way, and it is rejected in dynasty mode.
///
/// Contract for the epics that keep references to people (E8 offices, E10 schemes, E14 armies, E17
/// regencies and treaties, E9 administrators): a Die that was applied is in the command journal of the
/// tick (`CommandLog`, outcome None). React to it there, from your own system, and drop or hand over
/// whatever refers to `character`; the archive record (`World::archived_person`) tells who died, when
/// and of what, and the member list and head slot of the dynasty are already clean.
struct Die {
    CharacterId character;
    CauseOfDeath cause = CauseOfDeath::OldAge;
    [[nodiscard]] bool operator==(const Die&) const = default;
};

/// Schedules a death or cancels it with kNoDate. System only, dynasty mode only.
struct PlanDeath {
    CharacterId character;
    Date date = kNoDate;
    [[nodiscard]] bool operator==(const PlanDeath&) const = default;
};

/// A pregnancy begins (E7-T12): the system decided at the monthly roll that `mother` conceives. System
/// only, dynasty mode only. The mother must be a living woman who carries no child, the father a
/// living man; `due` lies after `conceived` and within kMaxPregnancyDays. `end` says whether the
/// pregnancy will end at term or early in a miscarriage (decided at conception, so that `due` is the
/// date of the labour or of the loss either way).
struct Conceive {
    CharacterId mother;
    CharacterId father;
    Date conceived;
    Date due;
    PregnancyEnd end = PregnancyEnd::AtTerm;
    Legitimacy legitimacy = Legitimacy::Legitimate;
    [[nodiscard]] bool operator==(const Conceive&) const = default;
};

/// The labour of `mother` (E7-T12): ends her pregnancy and, for a living child, creates the newborn.
/// System only, dynasty mode only. EVERYTHING random was decided by the system that emitted the
/// command (the outcome, sex, name, skills, traits), so applying it is plain bookkeeping and replays and
/// saves reproduce it exactly. The death of the mother in childbirth is a separate Die{mother,
/// Childbirth} that the system queues right after Birth, so that the contract of Die (below) holds for
/// it like for any death.
///
/// The pregnancy must exist, be due (`due <= today`) and match the outcome: a pregnancy that was to
/// end in a miscarriage gives Miscarriage, one at term gives Live or Stillborn. `newborn` matters for
/// Live only: it is a full CharacterInit like that of CreatePerson (checked the same way), except that
/// the birth date is today and the parents and the legitimacy are those of the pregnancy, whatever the
/// payload says. A father who died in the meantime is still the father.
struct Birth {
    CharacterId mother;
    BirthOutcome outcome = BirthOutcome::Live;
    CharacterInit newborn;
    [[nodiscard]] bool operator==(const Birth&) const = default;
};

/// Chooses the education of a child (E7-T13, US-7.8): the focus (1...5 = skill index + 1, see
/// Education::focus) and an optional tutor (invalid = none). The actor is the dynasty of the child (its
/// head decides in the UI) or the system (the automatic choice for AI houses). Refused: no dynasty mode
/// (InvalidState), unknown or dead child (UnknownEntity), a child of another house (NotAuthorized), a
/// child who is already of age (InvalidState), a focus outside 1...5 (InvalidArgument), a tutor who does
/// not exist or is dead (UnknownEntity), is the child itself (InvalidArgument) or is not of age
/// (InvalidState). Changing the focus starts the education over (level 0); choosing the same focus again
/// keeps the progress, so that changing only the tutor loses nothing.
struct SetEducation {
    CharacterId child;
    std::uint8_t focus = 0;
    CharacterId tutor;
    [[nodiscard]] bool operator==(const SetEducation&) const = default;
};

/// A character comes of age on the 16th birthday (E7-T13). System only, dynasty mode only. Everything was
/// decided by the system at emission (the skill `bonus` for the focus skill of the education, the education
/// `trait` or 0 for none), so applying it is bookkeeping: the bonus is added to the focus skill, the trait
/// is granted (it must pass the checks of GrantTrait, so a catalogue is needed for a non-zero trait), the
/// tutor leaves, the chronicle of the house gets a note (kNoteComeOfAge). Refused for a dead character, one
/// younger than 16 (InvalidState) and a bonus outside 0...20 (InvalidArgument).
struct ComeOfAge {
    CharacterId character;
    std::uint16_t trait = 0;
    core::Fixed32 bonus;
    [[nodiscard]] bool operator==(const ComeOfAge&) const = default;
};

/// Adds an editorial note to a dynasty's chronicle. Factual entries come from world operations.
struct RecordChronicle {
    DynastyId dynasty;
    ChronicleKind kind = ChronicleKind::Note;
    CharacterId a;
    CharacterId b;
    std::int32_t param = 0;

    [[nodiscard]] bool operator==(const RecordChronicle&) const = default;
};

/// Adjusts one living character's opinion of another. System only.
struct AdjustOpinion {
    CharacterId from;
    CharacterId to;
    core::Fixed32 delta;
    OpinionReason reason = 0;

    [[nodiscard]] bool operator==(const AdjustOpinion&) const = default;
};

/// Sets the directed feud level of `holder` toward `target` (house-relations-model.md section 10). System
/// only; emitted by `dynasty.relations`.
struct SetFeudLevel {
    CharacterId holder;
    CharacterId target;
    FeudLevel level = FeudLevel::None;
    FeudChange reason = FeudChange::Escalated;

    [[nodiscard]] bool operator==(const SetFeudLevel&) const = default;
};

/// The head of the actor's house mediates between members `a` and `b` (section 7.2), paid in money or
/// influence. The shared preview and command rules are in relations_commands.hpp (E7-T31).
struct MediateFeud {
    CharacterId a;
    CharacterId b;
    FeudMediationMode mode = FeudMediationMode::Soften;
    FeudPayment pay = FeudPayment::Money;

    [[nodiscard]] bool operator==(const MediateFeud&) const = default;
};

/// A gift of the actor's house to a member (section 7.4): `amount` in kopecks (Money) or hundredths of a
/// point (Influence). Shared preview and command rules are in relations_commands.hpp (E7-T31).
struct GiftToMember {
    CharacterId recipient;
    FeudPayment pay = FeudPayment::Money;
    std::int64_t amount = 0;

    [[nodiscard]] bool operator==(const GiftToMember&) const = default;
};

/// Appoints a character as the administrator of a province, or dismisses the present one when
/// `administrator` is invalid (E9-T10, GDD 03 section 3.2). Needs an economy. A dynasty may appoint
/// a living member of its own house to a province it owns; the system (invalid actor) may appoint any
/// living character to any province ("appointed lawfully": the crown, an office, a grant). Control
/// and corruption do not jump: they move toward the targets of the new administrator over the next
/// months (economy.provinces, step 1).
struct AssignProvinceAdministrator {
    ProvinceId province;
    CharacterId administrator;  // invalid = no administrator
    [[nodiscard]] bool operator==(const AssignProvinceAdministrator&) const = default;
};

/// The tax policy of a dynasty for all its provinces (E9-T12, GDD 03 section 9): a level index, 0 = low
/// ... 3 = excessive in M1 (the number of levels comes from the rules, see
/// World::set_economy_policy_levels). Needs an economy. A dynasty sets its own policy (`actor ==
/// dynasty`), the system (invalid actor) may set any. Changes only the choice of the dynasty: the
/// level takes effect in the next monthly pass of each of its provinces (economy::effective_tax_level).
struct SetTaxPolicy {
    DynastyId dynasty;
    std::uint8_t level = 0;
    [[nodiscard]] bool operator==(const SetTaxPolicy&) const = default;
};

/// The recruit policy of a dynasty (E9-T12): 0 = voluntary ... 2 = intensified in M1. Same rules as
/// SetTaxPolicy.
struct SetRecruitPolicy {
    DynastyId dynasty;
    std::uint8_t level = 0;
    [[nodiscard]] bool operator==(const SetRecruitPolicy&) const = default;
};

/// Conscription (E9-T13, GDD 03 section 10): takes `count` people out of the recruit pool of a province
/// and out of its peasants, cossacks and townsfolk (proportionally to their sizes); the manpower reserve
/// of the owner dynasty grows by exactly `count` (the reserve is spent by E16). Needs an economy. The
/// province must be held by a dynasty: that dynasty (`actor`) or the system (invalid actor) may do it
/// (NotAuthorized for anyone else); `count` is 1 or more and not above the pool (and the people of
/// the recruit groups), so a conscription never takes more than the potential. The sizes fall at
/// once, so output and potential fall with them; the mood answers through the recruit policy (F8).
struct ConscriptRecruits {
    ProvinceId province;
    std::uint32_t count = 0;
    [[nodiscard]] bool operator==(const ConscriptRecruits&) const = default;
};

/// Starts building `building` (a type number of the rules, 1...255) in a province (E9-T16, GDD 03
/// section 8, economy-model sections 8.2 and 9 F15). The slot is not chosen: the lowest free one is
/// taken (World::begin_construction). Needs an economy AND the economy rules of the simulation
/// (install_economy_systems; without them: InvalidState). Who may build where is the decision of open
/// question Q4 (#139): the actor must own the province (NotAuthorized otherwise), the system may build in
/// any province a dynasty holds; the rule `build_foreign_allowed` lifts the demand. Refused when the type
/// is unknown (InvalidArgument), the province is unknown (UnknownEntity), the type does not fit the
/// province (kind, development, number: InvalidState), there is no free slot (InvalidState) or the payer
/// cannot afford the cost (InvalidState). The cost is charged at once in ONE posting.
struct StartConstruction {
    ProvinceId province;
    std::uint8_t building = 0;
    [[nodiscard]] bool operator==(const StartConstruction&) const = default;
};

/// Cancels the construction in `slot` of a province (E9-T16): the entry leaves the queue, the slot is
/// free again and the payer gets `refund_permille` of the rules of the paid cost back. The actor must
/// be the payer of the entry (NotAuthorized), the system may cancel any; nothing in the slot is
/// UnknownEntity. A finished building cannot be cancelled.
struct CancelConstruction {
    ProvinceId province;
    std::uint8_t slot = 0;
    [[nodiscard]] bool operator==(const CancelConstruction&) const = default;
};

/// Borrows from the crown on behalf of the actor dynasty (E9-T15). The actor must be valid because
/// the payload has no borrower. Needs the configured economy rules. The positive amount must fit
/// the remaining honor-based limit and the account bounds; bankrupt dynasties cannot borrow.
struct TakeLoan {
    economy::Kopecks amount_kop = 0;
    [[nodiscard]] bool operator==(const TakeLoan&) const = default;
};

/// Repays a positive amount of the loan's remaining principal from the borrower's treasury (E9-T15).
/// The actor must be the borrower, or the system. Overpayment and an unaffordable payment are refused.
struct RepayLoan {
    std::uint32_t loan_id = 0;
    economy::Kopecks amount_kop = 0;
    [[nodiscard]] bool operator==(const RepayLoan&) const = default;
};

/// A quota imposed on a dynasty by the system (E9-T14).
struct SetQuota {
    DynastyId dynasty;
    economy::QuotaKind kind = economy::QuotaKind::Money;
    std::int64_t amount = 0;
    Date period_start;
    Date deadline;
    [[nodiscard]] bool operator==(const SetQuota&) const = default;
};

/// Marries two living, unmarried characters (E7-T03). System only, dynasty mode only: the rules of
/// marriage (consent, age, blood relationship, the Church) are checked by E8 before it emits this.
struct Marry {
    CharacterId a;
    CharacterId b;
    [[nodiscard]] bool operator==(const Marry&) const = default;
};
/// Ends the marriage of `a` (annulment, tonsure; widowhood is part of Die). System only.
struct EndMarriage {
    CharacterId a;
    MarriageEnd reason = MarriageEnd::Annulment;
    [[nodiscard]] bool operator==(const EndMarriage&) const = default;
};

/// Sends an envoy for this pair on behalf of Command::actor. Costs and dowry come from content.
struct SendMarriageEnvoy {
    CharacterId groom;
    CharacterId bride;
    std::uint8_t dispensation = 0;
    [[nodiscard]] bool operator==(const SendMarriageEnvoy&) const = default;
};

/// Withdraws a pending negotiation on behalf of its initiator.
struct WithdrawMarriageEnvoy {
    std::uint32_t negotiation = 0;
    [[nodiscard]] bool operator==(const WithdrawMarriageEnvoy&) const = default;
};

/// The answer command excludes withdrawal, which has its own command and wire representation.
[[nodiscard]] constexpr bool is_marriage_response_result(family::NegotiationResult result) noexcept {
    return result == family::NegotiationResult::Accepted || result == family::NegotiationResult::Refused ||
           result == family::NegotiationResult::Void;
}

/// Resolves a pending negotiation. The responding player supplies only Accepted or Refused.
/// The system supplies NPC answers, invalidations and unanswered player refusals.
struct RespondMarriage {
    family::NegotiationId negotiation = 0;
    family::NegotiationResult result = family::NegotiationResult::Accepted;
    std::uint16_t reason = 0;
    std::int32_t score = 0;
    std::int32_t threshold = 0;
    std::array<std::int32_t, family::kNegotiationScoreTerms> terms{};
    [[nodiscard]] bool operator==(const RespondMarriage&) const = default;
};

/// Contracts a betrothal supplied by a scenario, event or treaty. System only.
struct Betroth {
    CharacterId groom;
    CharacterId bride;
    std::int64_t dowry_kop = 0;
    DynastyId dowry_source;
    bool dispensation = false;
    [[nodiscard]] bool operator==(const Betroth&) const = default;
};

struct BreakBetrothal {
    family::BetrothalId betrothal = 0;
    family::BetrothalBreakReason reason = family::BetrothalBreakReason::Voluntary;
    [[nodiscard]] bool operator==(const BreakBetrothal&) const = default;
};

/// Irreversibly withdraws a living family member or spouse from secular life.
struct Tonsure {
    CharacterId character;
    [[nodiscard]] bool operator==(const Tonsure&) const = default;
};

struct SetHeir {
    CharacterId heir;
    CharacterId guardian;  // Invalid preserves the existing testamentary guardian.
    [[nodiscard]] bool operator==(const SetHeir&) const = default;
};

struct ChangeSuccessionLaw {
    SuccessionLaw law = SuccessionLaw::Majorat;
    CharacterId heir;  // Required for Appointment, ignored for other laws.
    [[nodiscard]] bool operator==(const ChangeSuccessionLaw&) const = default;
};

struct Disown {
    CharacterId character;
    [[nodiscard]] bool operator==(const Disown&) const = default;
};

struct GrantLand {
    ProvinceId province;
    CharacterId holder;
    [[nodiscard]] bool operator==(const GrantLand&) const = default;
};

/// Internal follow-up to a successful accession under the partition law.
struct PartitionEstate {
    DynastyId dynasty;
    CharacterId predecessor;
    std::vector<GrantLand> assignments;
    [[nodiscard]] bool operator==(const PartitionEstate&) const = default;
};

/// Internal succession steps. Scores and order are frozen when a dispute opens.
struct OpenSuccessionDispute {
    DynastyId dynasty;
    CharacterId predecessor;
    family::DisputeReason reason = family::DisputeReason::CloseScores;
    std::vector<family::DisputeClaimant> claimants;
    [[nodiscard]] bool operator==(const OpenSuccessionDispute&) const = default;
};
struct Succeed {
    DynastyId dynasty;
    CharacterId successor;
    HeirReason reason = HeirReason::Kin;
    [[nodiscard]] bool operator==(const Succeed&) const = default;
};
struct ResolveSuccessionDispute {
    DynastyId dynasty;
    CharacterId winner;  // Invalid only when every saved claimant has died or become ineligible.
    std::uint8_t intervention = 0;
    [[nodiscard]] bool operator==(const ResolveSuccessionDispute&) const = default;
};
struct AssignRegent {
    DynastyId dynasty;
    CharacterId ward;
    CharacterId regent;
    family::RegencyKind kind = family::RegencyKind::Imperial;
    CharacterId excluded{};
    [[nodiscard]] bool operator==(const AssignRegent&) const = default;
};

enum class RegencyEndReason : std::uint8_t {
    Majority = 1,
    Dismissed = 2,
    RegentDied = 3,
    WardChanged = 4,
    WardDied = 5,
    DisputeResolved = 6,
    Usurped = 7,
};

struct DismissRegent {
    DynastyId dynasty;
    RegencyEndReason reason = RegencyEndReason::Dismissed;
    // The processor records the actual ward on an accepted command for replay and on-actions.
    CharacterId ward{};
    [[nodiscard]] bool operator==(const DismissRegent&) const = default;
};

struct RegencyCheck {
    DynastyId dynasty;
    std::uint16_t risk_permille = 0;
    std::uint8_t usurp = 0;
    CharacterId regent;
    CharacterId ward;
    std::uint8_t foreign = 0;
    std::uint8_t checks_done = 0;
    [[nodiscard]] bool operator==(const RegencyCheck&) const = default;
};

/// Applies a due wedding and its accounting. System only.
struct Wed {
    family::BetrothalId betrothal = 0;
    [[nodiscard]] bool operator==(const Wed&) const = default;
};

/// Settles recorded marriages of an archived spouse. System only.
struct SettleWidowhood {
    CharacterId deceased;
    [[nodiscard]] bool operator==(const SettleWidowhood&) const = default;
};

/// System only. An empty pair acknowledges scanning through child (including old/dead rows)
/// without changing its existing godparents. A nonempty pair assigns an unprocessed newborn.
struct AssignGodparents {
    CharacterId child;
    std::array<CharacterId, kGodparentSlots> godparents{};
    [[nodiscard]] bool operator==(const AssignGodparents&) const = default;
};

/// The largest change of a skill, the health or the stress (E11-T09), of the unrest, the control or the
/// mood of a group (E11-T10) one command may make (docs/dev/event-engine.md section 8.4): a larger |delta|
/// is refused (InvalidArgument).
inline constexpr core::Fixed32 kMaxVitalDelta = core::Fixed32::from_int(100);

/// Changes one skill of a living character by `delta` (the effect `change_skill`, E11-T09); the result
/// is clamped to 0...20 like World::set_character_skill. System only, dynasty mode only; refused for an
/// unknown or dead character (UnknownEntity), a skill outside 0...4 or |delta| > kMaxVitalDelta
/// (InvalidArgument).
struct AdjustSkill {
    CharacterId character;
    std::uint8_t skill = 0;  // Skill
    core::Fixed32 delta;
    [[nodiscard]] bool operator==(const AdjustSkill&) const = default;
};

/// Changes the stored health of a living character by `delta` (`change_health`), clamped to 0...100.
/// Same rules as AdjustSkill.
struct AdjustHealth {
    CharacterId character;
    core::Fixed32 delta;
    [[nodiscard]] bool operator==(const AdjustHealth&) const = default;
};

/// Changes the stored stress of a living character by `delta` (`change_stress`), clamped to 0...100.
/// Same rules as AdjustSkill.
struct AdjustStress {
    CharacterId character;
    core::Fixed32 delta;
    [[nodiscard]] bool operator==(const AdjustStress&) const = default;
};

/// A payment of an event (the effects `pay` and `receive`, E11-T10, docs/dev/event-engine.md section 8.4):
/// `amount_kop` (1...economy::kMaxPostingKop) moves between the house and the crown as ONE transfer of the
/// pair EventExpense -> EventIncome (economy::kLedgerPairs), so no money is made or lost. `ledger` says the
/// direction: EventExpense - the house pays the crown, EventIncome - the crown pays the house. System only
/// (NotAuthorized), economy only (InvalidState); refused for an unknown house (UnknownEntity), another
/// ledger code or an amount out of range (InvalidArgument), and for a payment of a house that holds less
/// than the amount (InvalidState: a balance in debt affords nothing that costs, like StartConstruction).
/// The crown pays what an event gives even into debt. In the "one treasury" mode the crown's house pays
/// itself: both lines of the pair are written, the balance does not change.
struct PostEventMoney {
    DynastyId dynasty;
    economy::Kopecks amount_kop = 0;
    economy::LedgerCode ledger = economy::LedgerCode::EventExpense;
    [[nodiscard]] bool operator==(const PostEventMoney&) const = default;
};

/// A one-off change of the unrest of a province by an event (`change_unrest`, E11-T10): the column moves
/// by `delta`, clamped to 0...100, and then tends to the target of F9 as usual (economy-model section 9).
/// A change of the state of unrest is written to the incident log like the month does (UnrestStateChanged,
/// Uprising on entering it), so E11 and E16 see it. System only, economy and its rules only (the thresholds
/// of the states: InvalidState without them); UnknownEntity for an unknown province, InvalidArgument for
/// |delta| > kMaxVitalDelta.
struct AdjustProvinceUnrest {
    ProvinceId province;
    core::Fixed32 delta;
    [[nodiscard]] bool operator==(const AdjustProvinceUnrest&) const = default;
};

/// A one-off change of the control of a province (`change_control`), clamped to 0...100; then control
/// tends to the target of its administrator (F7). Same rules as AdjustProvinceUnrest (no rules needed).
struct AdjustProvinceControl {
    ProvinceId province;
    core::Fixed32 delta;
    [[nodiscard]] bool operator==(const AdjustProvinceControl&) const = default;
};

/// A one-off change of the mood of a population group of a province (`change_group_mood`), clamped to
/// -100...100; then the mood tends to its target (F8). Same rules as AdjustProvinceControl; a group
/// outside 0...5 is InvalidArgument.
struct AdjustGroupMood {
    ProvinceId province;
    std::uint8_t group = 0;  // economy::Group
    core::Fixed32 delta;
    [[nodiscard]] bool operator==(const AdjustGroupMood&) const = default;
};

/// The answer to an event waiting in the queue of the player (E11-T12, docs/dev/event-engine.md sections
/// 8.4, 10.1): the instance becomes Chosen and the system events.dispatch applies the option exactly once on
/// this tick, after checking its conditions again. The actor is the recipient of the instance or the system
/// (NotAuthorized otherwise); refused for an instance that is gone (UnknownEntity: already resolved, a stale
/// window), one that does not wait for a choice (InvalidState: chosen or deferred) and an option outside
/// its mask of available options (InvalidArgument).
struct ChooseEventOption {
    events::InstanceId instance = 0;
    std::uint8_t option = 0;  // index of the option in the event (EventDef::options)
    [[nodiscard]] bool operator==(const ChooseEventOption&) const = default;
};

/// "Later" in the window of an event (section 10.2): the instance waits `defer_days` and comes back,
/// at most `defer_max` times (EventSettings; the defaults without them). Same actor and instance rules as
/// ChooseEventOption; InvalidState when the deferrals are used up.
struct DeferEvent {
    events::InstanceId instance = 0;
    [[nodiscard]] bool operator==(const DeferEvent&) const = default;
};

/// Marks all retained notifications of the actor's house through `up_to_seq` as read.
/// A retry is harmless even if older rows have since left the ring.
struct AcknowledgeJournal {
    std::uint32_t up_to_seq = 0;
    [[nodiscard]] bool operator==(const AcknowledgeJournal&) const = default;
};

/// The settings of the event engine in the meta record (section 9.1): frequency and historical anchors.
/// The system or the house of the player (GameSetup) sets them; another house is NotAuthorized. Refused: a
/// frequency outside 1...events::kMaxFrequencyPermille or not among EventSettings::frequency_choices (when
/// the simulation has them), anchors other than 0/1 and, since E30-T03, any player in the list
/// (InvalidArgument, code game::GameDenial::PlayerListMoved): GameSetup names the player. The list stays in
/// the body so that the bytes of the command do not change.
struct SetEventSettings {
    std::uint16_t frequency_permille = events::kDefaultFrequencyPermille;
    std::uint8_t anchors_enabled = 1;
    std::uint8_t player_count = 0;
    std::array<DynastyId, events::kMaxPlayers> players{};
    [[nodiscard]] bool operator==(const SetEventSettings&) const = default;
};

/// Requests a launch through the event dispatcher on this tick's command boundary.
struct FireEvent {
    events::EventKey key;
    events::Scope scope;
    bool force = false;
    [[nodiscard]] bool operator==(const FireEvent&) const = default;
};

struct SetEventFlag {
    events::Scope scope;
    events::EventKey key;
    std::int32_t days;  // 0 removes the flag, a negative value means permanent
    [[nodiscard]] bool operator==(const SetEventFlag&) const = default;
};

struct SetEventVariable {
    events::Scope scope;
    events::EventKey key;
    core::Fixed64 value;
    [[nodiscard]] bool operator==(const SetEventVariable&) const = default;
};

/// Written by Simulation after a successful reload. It cannot be submitted or played back.
struct EventSetReloaded {
    std::uint64_t events_hash;
    [[nodiscard]] bool operator==(const EventSetReloaded&) const = default;
};

/// Internal adjustment to the directed diplomacy relation a -> b. A zero reason omits the modifier.
struct AdjustRelation {
    DynastyId a;
    DynastyId b;
    std::uint16_t reason = 0;
    std::int16_t value = 0;
    std::uint8_t months = 0;
    std::int16_t trust_delta = 0;
    std::int8_t favor_delta = 0;  ///< A positive number adds to the favours a owes b.
    [[nodiscard]] bool operator==(const AdjustRelation&) const = default;
};

}  // namespace cmd

using CommandPayload = std::variant<cmd::SetProvinceOwner,
                                    cmd::CreateCharacter,
                                    cmd::KillCharacter,
                                    cmd::SetDynastyHead,
                                    cmd::AdjustHonor,
                                    cmd::CreatePerson,
                                    cmd::Conceive,
                                    cmd::Birth,
                                    cmd::SetEducation,
                                    cmd::ComeOfAge,
                                    cmd::Die,
                                    cmd::Marry,
                                    cmd::EndMarriage,
                                    cmd::PlanDeath,
                                    cmd::RecordChronicle,
                                    cmd::AdjustOpinion,
                                    cmd::SetFeudLevel,
                                    cmd::MediateFeud,
                                    cmd::GiftToMember,
                                    cmd::AdjustUnity,
                                    cmd::AdjustPrestige,
                                    cmd::AdjustHonorWithReason,
                                    cmd::AdjustInfluence,
                                    cmd::AssignProvinceAdministrator,
                                    cmd::SetTaxPolicy,
                                    cmd::SetRecruitPolicy,
                                    cmd::GrantTrait,
                                    cmd::RevokeTrait,
                                    cmd::ConscriptRecruits,
                                    cmd::StartConstruction,
                                    cmd::CancelConstruction,
                                    cmd::TakeLoan,
                                    cmd::RepayLoan,
                                    cmd::SetQuota,
                                    cmd::SendMarriageEnvoy,
                                    cmd::WithdrawMarriageEnvoy,
                                    cmd::RespondMarriage,
                                    cmd::Betroth,
                                    cmd::BreakBetrothal,
                                    cmd::Tonsure,
                                    cmd::Wed,
                                    cmd::SettleWidowhood,
                                    cmd::AssignGodparents,
                                    cmd::SetHeir,
                                    cmd::ChangeSuccessionLaw,
                                    cmd::Disown,
                                    cmd::GrantLand,
                                    cmd::PartitionEstate,
                                    cmd::OpenSuccessionDispute,
                                    cmd::Succeed,
                                    cmd::ResolveSuccessionDispute,
                                    cmd::AssignRegent,
                                    cmd::DismissRegent,
                                    cmd::RegencyCheck,
                                    cmd::AdjustSkill,
                                    cmd::AdjustHealth,
                                    cmd::AdjustStress,
                                    cmd::PostEventMoney,
                                    cmd::AdjustProvinceUnrest,
                                    cmd::AdjustProvinceControl,
                                    cmd::AdjustGroupMood,
                                    cmd::ChooseEventOption,
                                    cmd::DeferEvent,
                                    cmd::AcknowledgeJournal,
                                    cmd::SetEventSettings,
                                    cmd::AssignOffice,
                                    cmd::ResignOffice,
                                    cmd::DismissOffice,
                                    cmd::PetitionForOffice,
                                    cmd::WithdrawPetition,
                                    cmd::DecideAppointment,
                                    cmd::HireServant,
                                    cmd::FireServant,
                                    cmd::GiftToEmperor,
                                    cmd::AdjustFavor,
                                    cmd::AdjustServantLoyalty,
                                    cmd::OpenVacancy,
                                    cmd::AssignParty,
                                    cmd::EndDisgrace,
                                    cmd::SetServantMarket,
                                    cmd::PressClaim,
                                    cmd::WithdrawClaim,
                                    cmd::SupportClaim,
                                    cmd::TransferThrone,
                                    cmd::SetRealmState,
                                    cmd::SetGuardControl,
                                    cmd::SetRealmInput,
                                    cmd::FireEvent,
                                    cmd::SetEventFlag,
                                    cmd::SetEventVariable,
                                    cmd::EventSetReloaded,
                                    cmd::AdjustRelation,
                                    cmd::SetFaithStance,
                                    cmd::DonateToChurch,
                                    cmd::AdjustChurchFavor,
                                    cmd::ApplyFaithStance,
                                    cmd::AdvanceChurchHead,
                                    cmd::AdjustChurchState,
                                    cmd::SetChurchPolicy,
                                    cmd::AdjustFaithShare,
                                    cmd::RaiseArmy,
                                    cmd::DisbandArmy,
                                    cmd::MergeArmies,
                                    cmd::SplitArmy,
                                    cmd::AssignCommander,
                                    cmd::OrderMove,
                                    cmd::OrderSiege,
                                    cmd::AssignToFront,
                                    cmd::RecallFromFront,
                                    cmd::StepArmy,
                                    cmd::ResolveBattle,
                                    cmd::AdvanceSiege,
                                    cmd::SpawnInsurgents,
                                    cmd::SetFrontState,
                                    cmd::ApplyArmyAttrition,
                                    cmd::SetFortress,
                                    cmd::ConfigureAgent,
                                    cmd::AgentDeliberated,
                                    cmd::AgentCommandRejected,
                                    cmd::SetAgentTier,
                                    cmd::FoundDynasty,
                                    cmd::SetPlayerDynasty,
                                    cmd::SetGoal,
                                    cmd::ChangeGoal,
                                    cmd::EndGame,
                                    cmd::ResolveGoal,
                                    cmd::RecordKeyDecision,
                                    cmd::SetAiOptions,
                                    cmd::AdjustAgentGoal,
                                    cmd::SetStance,
                                    cmd::StartPlot,
                                    cmd::JoinPlot,
                                    cmd::LeavePlot,
                                    cmd::ContributeToPlot,
                                    cmd::AdvancePlot,
                                    cmd::ExecuteCoup,
                                    cmd::ResolveCoup,
                                    cmd::SetEmperorAgenda,
                                    cmd::AdjustSuspicion,
                                    cmd::Denounce,
                                    cmd::ResolveDenunciation,
                                    cmd::SetCrisisPhase>;

/// Reserved actor above the world entity limit, distinct from both a house and the system.
inline constexpr DynastyId kDeveloperActor{DynastyId::kInvalid - 1};

/// A command with its issuer. `actor` is the dynasty on whose behalf the command is issued; an
/// invalid actor means "the system" (scenario setup, game rules), which may do anything valid.
struct Command {
    DynastyId actor;
    CommandPayload payload;

    [[nodiscard]] bool operator==(const Command&) const = default;
};

/// Where a command came from. Only External commands are recorded for replay input; Internal ones
/// (emitted by systems/AI) regenerate themselves when the simulation is replayed.
enum class CommandSource : std::uint8_t { External = 0, Internal = 1 };

enum class Rejection : std::uint8_t {
    None = 0,
    UnknownEntity,    // a referenced entity does not exist (or is dead)
    NotAuthorized,    // the actor may not do this
    InvalidArgument,  // the arguments are inconsistent (e.g. birth date in the future)
    InvalidState,     // the current state forbids it
};

struct CommandError {
    Rejection reason = Rejection::None;
    std::uint16_t code = 0;   // optional domain-specific reason; not serialized
    Date retry_on = kNoDate;  // earliest eligible date for a time-limited refusal, not serialized
    const char* detail = "";  // static string describing the first violated rule

    constexpr CommandError() noexcept = default;
    constexpr CommandError(Rejection reason_value,
                           const char* detail_value = "",
                           std::uint16_t code_value = 0,
                           Date retry_date = kNoDate) noexcept
        : reason(reason_value), code(code_value), retry_on(retry_date), detail(detail_value) {}
};

// Validation returns this for every command: keep the code and date before the pointer.
static_assert(sizeof(CommandError) <= 2 * sizeof(void*), "CommandError must stay compact");

[[nodiscard]] CommandType type_of(const Command& command) noexcept;
[[nodiscard]] std::string_view to_string(CommandType type) noexcept;
[[nodiscard]] std::string_view to_string(Rejection reason) noexcept;

/// Borrowed immutable content; all referenced objects must outlive the call. Null marriage rules
/// and succession rules use their defaults(). FaithPolicy may borrow house-faith strings and views.
struct CommandContent {
    const TraitCatalog* traits = nullptr;
    const economy::EconomyRules* economy = nullptr;
    const MarriageRules* marriage = nullptr;
    const SuccessionRules* succession = nullptr;
    const FaithPolicy* faith = nullptr;
    /// Installed event settings. Null uses defaults for queue commands and leaves legacy Marry unchanged.
    const events::EventSettings* events = nullptr;
    const CourtRules* court = nullptr;
    const EmperorSource* emperor = nullptr;
    const ServantNames* servant_names = nullptr;
    const events::EventSet* event_set = nullptr;
    bool developer_mode = false;
    /// Enables command hooks for house relations. Null keeps the legacy command behavior.
    const RelationsRules* relations = nullptr;
    /// Null uses the default diplomacy balance.
    const diplomacy::DiplomacyRules* diplomacy = nullptr;
    const army::ArmyRules* army = nullptr;
    const army::Routes* army_routes = nullptr;
    const crisis::CrisisRules* crisis = nullptr;
    const ai::AiRules* ai = nullptr;
    /// Prices of influence payments; null uses InfluenceRules::defaults().
    const InfluenceRules* influence = nullptr;
    const game::FoundingRules* founding = nullptr;
    const religion::ReligionRules* religion = nullptr;
    /// The simulation advances its calendar before consuming the tick-zero queue.
    bool start_boundary = false;
    const game::GameRules* game_rules = nullptr;
    /// Valid only while applying an internal decision at the end of its originating tick.
    const game::KeyDecision* key_decision = nullptr;
    bool goals_enabled = false;
    /// True only for decisions applied by game.goals or game.end on the same boundary.
    bool goal_boundary = false;
};

[[nodiscard]] core::Result<void, CommandError> validate(const World& world,
                                                        const Command& command,
                                                        const CommandContent& content,
                                                        CommandSource source = CommandSource::External);
void apply(World& world, const Command& command, const CommandContent& content);

/// Checks the command against the world without changing it.
/// `traits` and `economy` are the content the command needs besides the world (the trait catalogue of
/// E7; the economy rules of E9, for construction and loans); null where the command needs none.
[[nodiscard]] core::Result<void, CommandError> validate(const World& world,
                                                        const Command& command,
                                                        const TraitCatalog* traits = nullptr,
                                                        const economy::EconomyRules* economy = nullptr);

/// Applies a command that passed validate() against the same world state.
void apply(World& world,
           const Command& command,
           const TraitCatalog* traits = nullptr,
           const economy::EconomyRules* economy = nullptr);

struct ApplyStats {
    std::size_t applied = 0;
    std::size_t rejected = 0;
};

class CommandLog;

struct DepartedHead {
    DynastyId dynasty;
    CharacterId predecessor;
    std::vector<ProvinceId> partition_estate;
};

/// Validates and applies the commands in order, recording every command with its outcome.
/// If supplied, departed_heads receives the last incumbent killed by an accepted Die per dynasty,
/// sorted by dynasty id.
ApplyStats process_commands(World& world,
                            std::span<const Command> commands,
                            CommandSource source,
                            CommandLog& log,
                            std::vector<DepartedHead>* departed_heads = nullptr,
                            const TraitCatalog* traits = nullptr,
                            const economy::EconomyRules* economy = nullptr);

ApplyStats process_commands(World& world,
                            std::span<const Command> commands,
                            CommandSource source,
                            CommandLog& log,
                            const CommandContent& content,
                            std::vector<DepartedHead>* departed_heads = nullptr,
                            ApplyStats* internal_followups = nullptr,
                            CommandChanges* command_changes = nullptr);

}  // namespace pat::sim
