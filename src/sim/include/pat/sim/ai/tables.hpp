#pragma once

#include "pat/sim/ai/rules.hpp"
#include "pat/sim/date.hpp"
#include "pat/sim/entity_ids.hpp"
#include "pat/sim/house_ai_mode.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <tuple>
#include <utility>
#include <vector>

// World-owned state of the dynasty AI (E17-T02, docs/dev/ai-model.md sections 3, 4 and 14, ADR-0013): the
// AiMeta singleton, the agents, their goals, the frames of interrupted passes, the cooldowns and the rings
// of the decision log. Every table is declared here at once so that the logic of E17-T04 and later and the
// save of E17-T03 (sections 104...109, hash parts 58...61) do not change the layout. A world whose AI is not
// enabled (Meta::enabled == 0) has the default state and hashes as before. World owns every mutation and
// every bound and reference check; these types contain no rules. The enumerations GoalKind, Archetype and
// Difficulty come from ai/rules.hpp (E17-T06), HouseAiMode from house_ai_mode.hpp.

namespace pat::sim::ai {

// ---- bounds (section 4) ----------------------------------------------------------------------------------

inline constexpr std::size_t kMaxAgents = 128;
inline constexpr std::size_t kMaxCooldownsPerAgent = 32;
/// Records of the decision log per agent.
inline constexpr std::size_t kLogRing = 64;
inline constexpr std::uint8_t kMaxTier = 3;
/// Goals a pass works on (tier 1 two, the others one).
inline constexpr std::size_t kFrameGoals = 2;
/// Largest stock of attention points the engine holds; the real cap is the balance (check_ai_invariants).
inline constexpr std::uint16_t kMaxAp = 1000;
/// |utility| and |score| (section 3: the total lies in -10 000...10 000).
inline constexpr std::int32_t kMaxUtility = 10'000;
/// |bias_pm| of an event (command 197: +-500 permille).
inline constexpr std::int32_t kMaxBiasPm = 500;

// ---- enumerations (numeric values are stable: the E17-T03 save stores them) ------------------------------

/// 2...5 are forbidden in M1 (the commands refuse them); AgentKind::Army is reserved (finding F7).
enum class AgentKind : std::uint8_t { None = 0, Dynasty = 1, Army = 2, Emperor = 3, Church = 4, Bloc = 5 };
inline constexpr std::uint8_t kLastAgentKind = 5;
inline constexpr std::uint8_t kLastAgentKindM1 = 1;

/// 9...15 are reserved.
enum class PlannerId : std::uint8_t {
    None = 0,
    Dynasty = 1,
    Court = 2,
    Political = 3,
    Economy = 4,
    Army = 5,
    Faith = 6,
    Diplomacy = 7,
    Scheme = 8,
};
inline constexpr std::uint8_t kLastPlannerId = 8;

enum class ObjKind : std::uint8_t {
    None = 0,
    Person = 1,
    Vacancy = 2,
    Province = 3,
    Army = 4,
    Plot = 5,
    Dynasty = 6,
    Claim = 7,
    Building = 8,
    Offer = 9,
};
inline constexpr std::uint8_t kLastObjKind = 9;

/// What a pass did with a goal (DecisionLog::outcome).
enum class Outcome : std::uint8_t {
    None = 0,
    Issued = 1,
    Skipped = 2,
    Deferred = 3,  ///< the pass went into a frame
    Rejected = 4,  ///< lost a race
    GoalChanged = 5,
    Held = 6,      ///< the hysteresis kept the goal
    Declined = 7,  ///< the utility is below the threshold
};
inline constexpr std::uint8_t kLastOutcome = 7;

inline constexpr std::uint8_t kLastGoalKind = 7;   ///< GoalKind 1...7 in M1
inline constexpr std::uint8_t kLastArchetype = 8;  ///< Archetype 1...8
inline constexpr std::uint8_t kLastDifficulty = 3;

/// Meta::flags.
inline constexpr std::uint8_t kAllowPlayerAutopilot = 1U << 0;  ///< AI-only / dev
inline constexpr std::uint8_t kExplainFull = 1U << 1;           ///< dev: the full log in the tooltips
inline constexpr std::uint8_t kMetaFlagMask = kAllowPlayerAutopilot | kExplainFull;

/// Goal::flags.
inline constexpr std::uint8_t kGoalCurrent = 1U << 0;    ///< chosen in the last pass
inline constexpr std::uint8_t kGoalCommitted = 1U << 1;  ///< a commitment (the hysteresis section 8.4)
inline constexpr std::uint8_t kGoalFlagMask = kGoalCurrent | kGoalCommitted;

// ---- object keys (section 3) -----------------------------------------------------------------------------

/// `kind << 56 | id`: the key of an object a goal aims at (a person, a vacancy, a province, ...). The id
/// is the 32-bit id of the table the kind names; the bits between are zero.
[[nodiscard]] constexpr std::uint64_t object_key(ObjKind kind, std::uint32_t id) noexcept {
    return (static_cast<std::uint64_t>(kind) << 56) | id;
}
[[nodiscard]] constexpr ObjKind object_kind(std::uint64_t key) noexcept {
    return static_cast<ObjKind>(key >> 56);
}
[[nodiscard]] constexpr std::uint32_t object_id(std::uint64_t key) noexcept {
    return static_cast<std::uint32_t>(key & 0xFFFF'FFFFU);
}
/// A key of a known kind with nothing between the kind and the id.
[[nodiscard]] constexpr bool object_key_well_formed(std::uint64_t key) noexcept {
    const auto kind = static_cast<std::uint8_t>(key >> 56);
    return kind >= 1 && kind <= kLastObjKind && (key & 0x00FF'FFFF'0000'0000ULL) == 0;
}

// ---- AiMeta (section 4.1) --------------------------------------------------------------------------------

struct Meta {
    std::uint8_t enabled = 0;  ///< set by the scenario (World::enable_ai)
    Difficulty difficulty = Difficulty::Realistic;
    std::uint8_t flags = 0;
    std::uint32_t wu_carry = 0;  ///< the unspent share of the quota carried over
    std::uint32_t next_log_seq = 1;
    std::uint32_t emit_rejected = 0;
    std::uint32_t race_rejected = 0;
    std::uint32_t passes = 0;
    std::uint32_t partial_passes = 0;
    Date started_on = kNoDate;

    [[nodiscard]] bool operator==(const Meta&) const = default;
};

// ---- AgentTable (section 4.2) ----------------------------------------------------------------------------

struct Agent {
    DynastyId dynasty;
    AgentKind kind = AgentKind::Dynasty;
    HouseAiMode mode = HouseAiMode::Agent;
    std::uint8_t base_tier = kMaxTier;  ///< by significance, 1 (often) ... 3 (rarely)
    std::uint8_t tier = kMaxTier;       ///< the current one (a promotion lowers the number)
    Date tier_until = kNoDate;          ///< back to base_tier; kNoDate: no promotion
    Archetype archetype = Archetype::Ambitious;
    std::uint16_t ap = 0;     ///< attention points at the start of ap_month
    Date ap_month = kNoDate;  ///< first day of the month of the last refill
    Date due = kNoDate;       ///< the next pass
    Date last_pass = kNoDate;
    Date last_command = kNoDate;
    std::uint8_t commit_goal = 0;     ///< GoalKind of the commitment; 0: none
    std::uint64_t commit_object = 0;  ///< object key of the commitment; 0: none
    Date commit_since = kNoDate;
    std::int32_t commit_utility = 0;  ///< the utility when the commitment began (the threshold to go on)

    [[nodiscard]] bool operator==(const Agent&) const = default;
};

// ---- GoalTable (section 4.3) -----------------------------------------------------------------------------

/// A row exists when the goal was chosen at least once or has a bias.
struct Goal {
    DynastyId dynasty;
    GoalKind goal = GoalKind::GainOffice;
    std::int32_t utility = 0;  ///< the last estimate (hysteresis and the dev window)
    std::uint8_t flags = 0;
    Date held_since = kNoDate;  ///< since when the goal is the current one
    std::int32_t bias_pm = 0;   ///< the bias of an event (add_ai_goal_bias)
    Date bias_until = kNoDate;

    [[nodiscard]] std::pair<DynastyId, std::uint8_t> key() const noexcept {
        return {dynasty, static_cast<std::uint8_t>(goal)};
    }
    [[nodiscard]] bool operator==(const Goal&) const = default;
};

// ---- FrameTable (section 4.4) ----------------------------------------------------------------------------

/// At most one per agent; a row exists only for an interrupted pass.
struct Frame {
    DynastyId dynasty;
    Date started = kNoDate;  ///< the day the pass began (the age of the frame)
    std::uint64_t pass_seed = 0;
    std::uint8_t goal_index = 0;  ///< which of the chosen goals is being worked on (0, 1)
    std::array<std::uint8_t, kFrameGoals> goals{};
    PlannerId planner = PlannerId::None;
    std::uint16_t step = 0;
    std::uint64_t cursor = 0;  ///< key of the last candidate seen (not an index: rows may come and go)
    std::uint64_t best_key = 0;
    std::int32_t best_score = 0;
    std::uint16_t best_tag = 0;
    std::uint32_t wu_spent = 0;
    std::uint16_t ap_reserved = 0;  ///< points promised to the commands emitted in this pass

    [[nodiscard]] bool operator==(const Frame&) const = default;
};

// ---- CooldownTable (section 4.5) -------------------------------------------------------------------------

struct Cooldown {
    DynastyId dynasty;
    GoalKind goal = GoalKind::GainOffice;
    std::uint64_t object = 0;
    Date until = kNoDate;  ///< until this day the object is not considered for the goal

    [[nodiscard]] std::tuple<DynastyId, std::uint8_t, std::uint64_t> key() const noexcept {
        return {dynasty, static_cast<std::uint8_t>(goal), object};
    }
    [[nodiscard]] bool operator==(const Cooldown&) const = default;
};

// ---- DecisionLog (section 4.6) ---------------------------------------------------------------------------

struct TopTerm {
    std::uint16_t code = 0;
    std::int32_t value = 0;

    [[nodiscard]] bool operator==(const TopTerm&) const = default;
};

/// One record of a ring of kLogRing records per agent. `seq` comes from Meta::next_log_seq.
struct LogEntry {
    DynastyId dynasty;
    std::uint32_t seq = 0;
    Date date = kNoDate;
    std::uint8_t goal = 0;  ///< GoalKind; 0: a record that is not about one goal
    Outcome outcome = Outcome::Issued;
    std::uint16_t reason = 0;  ///< AiReason (section 11.2)
    std::uint16_t tag = 0;     ///< tag of the command issued or rejected; 0: none
    std::uint64_t object = 0;  ///< object key; 0: none (it may have gone since: it is history)
    std::int32_t utility = 0;
    std::array<TopTerm, 3> top{};
    std::uint16_t wu = 0;
    std::uint8_t ap = 0;

    [[nodiscard]] std::pair<DynastyId, std::uint32_t> key() const noexcept { return {dynasty, seq}; }
    [[nodiscard]] bool operator==(const LogEntry&) const = default;
};

// ---- the state -------------------------------------------------------------------------------------------

struct State {
    Meta meta;
    std::vector<Agent> agents;        ///< by dynasty
    std::vector<Goal> goals;          ///< by (dynasty, goal)
    std::vector<Frame> frames;        ///< by dynasty
    std::vector<Cooldown> cooldowns;  ///< by (dynasty, goal, object)
    std::vector<LogEntry> log;        ///< by (dynasty, seq): the rings of every agent one after another

    [[nodiscard]] bool operator==(const State&) const = default;
};

}  // namespace pat::sim::ai
