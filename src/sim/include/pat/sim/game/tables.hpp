#pragma once

#include "pat/core/string_interner.hpp"
#include "pat/sim/date.hpp"
#include "pat/sim/entity_ids.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// World-owned state of the game start and the goals (E30-T02, docs/dev/game-start-model.md section 6,
// ADR-0016): the GameSetup singleton (who plays, scenario, status of the game), the goal slots, the ring
// of key decisions and the yearly snapshots of the dynasty score. The tables are sparse: a world without
// a game ("observer") has the default state and hashes as before. World owns every mutation and every
// bound and reference check; these types contain no rules. Sections 84..87 and the hash part 64 are
// world_game_io.cpp (E30-T03); the commands and systems (SetPlayerDynasty, SetGoal, game.goals, game.end
// ...) are E30-T09 and later.

namespace pat::sim::game {

// ---- bounds (sections 6.1...6.4) ------------------------------------------------------------------------

/// Goal slots: 0 primary, 1 secondary.
inline constexpr std::uint8_t kPrimarySlot = 0;
inline constexpr std::uint8_t kSecondarySlot = 1;
inline constexpr std::size_t kGoalSlots = 2;
/// The ring of key decisions (section 12.1).
inline constexpr std::size_t kMaxKeyDecisions = 64;
/// Ordinary decisions and event options use weights 1 through 9. A coup attempt can reach 10.
inline constexpr std::uint8_t kMinKeyWeight = 1;
inline constexpr std::uint8_t kMaxKeyWeight = 9;
inline constexpr std::uint8_t kMaxCoupWeight = 10;
/// 78 years (1703...1780) times at most 12 scored houses.
inline constexpr std::size_t kMaxScoreRows = 936;
/// Progress of a goal in millionths (0...1,000,000).
inline constexpr std::uint32_t kMaxGoalProgressPpm = 1'000'000;
/// Paid changes of the goal (u8 in the save); a counter that reached it takes no more.
inline constexpr std::uint8_t kMaxGoalChanges = std::numeric_limits<std::uint8_t>::max();
/// The last value of the monotone counter of key decisions.
inline constexpr std::uint32_t kMaxDecisionSeq = std::numeric_limits<std::uint32_t>::max();

/// Bytes of the UTF-8 fields.
inline constexpr std::size_t kMaxScenarioKeyBytes = 32;
inline constexpr std::size_t kMaxSurnameBytes = 48;
inline constexpr std::size_t kMaxHouseGenitiveBytes = 64;
inline constexpr std::size_t kMaxMottoBytes = 160;

// ---- enumerations (numeric values are stable: the E30-T03 save stores them) ------------------------------

/// Status of the game (section 11.1). None: no game (the observer world); Lost is final.
enum class GameStatus : std::uint8_t { None = 0, Running = 1, Won = 2, Lost = 3, TimeUp = 4, Sandbox = 5 };
inline constexpr std::uint8_t kLastGameStatus = 5;

/// Why the game ended; None while it runs (a sandbox that followed a win or the end of time keeps it).
enum class EndReason : std::uint8_t { None = 0, Extinction = 1, GoalReached = 2, TimeUp = 3 };
inline constexpr std::uint8_t kLastEndReason = 3;

/// GameSetup::flags.
inline constexpr std::uint8_t kGameFounded = 1U << 0;       ///< the house was founded by the player
inline constexpr std::uint8_t kGameSummaryShown = 1U << 1;  ///< the 1780 summary was shown
inline constexpr std::uint8_t kGameWasWon = 1U << 2;        ///< the main goal was reached (kept later)
inline constexpr std::uint8_t kGameFlagMask = kGameFounded | kGameSummaryShown | kGameWasWon;

/// Numbers of the goals of M1 (section 8.1): the five types implemented in code. The number is the stable
/// `slot` of goals.pd; World accepts exactly these.
enum class Goal : std::uint8_t { Survive = 1, Office = 2, Score = 3, Throne = 4, Sandbox = 5 };
inline constexpr std::uint8_t kLastGoal = 5;

/// State of a goal slot.
enum class GoalState : std::uint8_t { Active = 0, Done = 1, Failed = 2, Withdrawn = 3 };
inline constexpr std::uint8_t kLastGoalState = 3;

/// Reasons a game command refuses (section 13.3; CommandError::code, stable, keys game.denial.<name>).
enum class GameDenial : std::uint16_t {
    None = 0,
    NoGame = 1,
    AlreadyStarted = 2,
    NotPlayable = 3,
    BadText = 4,
    BadName = 5,
    ProvinceNotFoundable = 6,
    UnknownGoal = 7,
    GoalNotOffered = 8,
    SlotTaken = 9,
    SameGoal = 10,
    GoalLocked = 11,
    SandboxSecondary = 12,
    GameOver = 13,
    NotPlayer = 14,
    InternalOnly = 15,
    PlayerListMoved = 16,  ///< SetEventSettings with players: GameSetup names the player (section 6.5)
};

/// A scenario key: 1...32 bytes of [a-z0-9_.-] starting with a letter or a digit.
[[nodiscard]] bool scenario_key_ok(std::string_view key) noexcept;

// ---- GameSetup (section 6.1) ------------------------------------------------------------------------------

/// Texts of a house founded by the player (only with kGameFounded).
struct CustomTexts {
    std::string surname;         ///< 1...48 bytes UTF-8
    std::string house_genitive;  ///< 1...64 bytes
    std::string motto;           ///< 0...160 bytes
    std::uint8_t coat = 0;
    std::uint8_t look = 0;

    [[nodiscard]] bool operator==(const CustomTexts&) const = default;
};

/// Validate the player's new house texts and check both names against existing names.
[[nodiscard]] bool founding_texts_ok(const CustomTexts& custom, std::span<const std::string> reserved_names);

/// The singleton. `present == 0` is the observer world and every other field is the default.
struct Setup {
    std::uint8_t present = 0;
    std::string scenario_key;  ///< 1...32 bytes of [a-z0-9_.-], e.g. "m1"
    Date start_date = kNoDate;
    DynastyId player;  ///< the one source of "who plays" (section 6.5)
    GameStatus status = GameStatus::None;
    EndReason end_reason = EndReason::None;
    Date end_date = kNoDate;  ///< when the game ended (kept in a sandbox that followed)
    Date won_date = kNoDate;  ///< when the main goal was reached (with kGameWasWon)
    std::uint8_t flags = 0;
    std::uint8_t goal_changes = 0;        ///< paid changes of the goal (the multiplier of the score)
    Date last_goal_change = kNoDate;      ///< the lock of a change counts from here (from the start at first)
    std::uint32_t next_decision_seq = 0;  ///< >= 1 with a game
    CustomTexts custom;
    // The founder can leave office or die. A patronymic belongs to that person, never to the next head.
    CharacterId founder{};
    core::StringId founder_father_name{};  ///< Both ids are absent in games created before schema 26.

    [[nodiscard]] bool operator==(const Setup&) const = default;
};

// ---- goals (section 6.2) ----------------------------------------------------------------------------------

/// One goal slot. The system game.goals recomputes the progress, hold_since and streak; World stores them.
struct GoalRow {
    std::uint8_t slot = kPrimarySlot;
    Goal goal = Goal::Survive;
    GoalState state = GoalState::Active;
    Date chosen = kNoDate;
    Date hold_since = kNoDate;  ///< office and throne goals: the holding since (kNoDate: not held)
    std::uint8_t streak = 0;    ///< score goal: snapshots in a row on the first place
    std::uint32_t progress_ppm = 0;
    Date resolved = kNoDate;  ///< when the state left Active

    [[nodiscard]] bool operator==(const GoalRow&) const = default;
};

// ---- key decisions (section 6.3) -------------------------------------------------------------------------

/// Section 86 v1 did not store court favor. A measured zero must remain distinguishable.
inline constexpr std::uint16_t kUnknownDecisionFavor = std::numeric_limits<std::uint16_t>::max();

/// The state of the house at a decision ("before") and a year later ("after").
struct DecisionSnapshot {
    std::int32_t score = 0;  ///< >= 0
    std::int32_t treasury_rub = 0;
    std::int32_t honor = 0;
    std::int32_t prestige = 0;
    std::uint16_t members = 0;
    std::uint8_t offices = 0;
    std::uint16_t favor_x100 = kUnknownDecisionFavor;

    [[nodiscard]] bool operator==(const DecisionSnapshot&) const = default;
};

/// KeyDecision::flags: the "after" snapshot is filled.
inline constexpr std::uint8_t kDecisionAfterFilled = 1U << 0;

struct KeyDecision {
    std::uint32_t seq = 0;  ///< assigned by World (>= 1, never reused)
    Date date = kNoDate;
    std::uint16_t tag = 0;    ///< the command tag (or the tag of the choice of an event option); not 0
    std::uint32_t arg = 0;    ///< the target of the command: dynasty, character, province
    std::uint64_t event = 0;  ///< full key of the event of E11, or 0
    std::uint8_t option = 0;
    std::uint8_t weight = kMinKeyWeight;  ///< 1...10
    DecisionSnapshot before;
    DecisionSnapshot after;  ///< default until kDecisionAfterFilled
    Date after_due = kNoDate;
    std::uint8_t flags = 0;
    /// The note actually emitted by the chosen E11 option. Its first character is arg.
    std::int32_t chronicle_param = 0;
    CharacterId chronicle_second{};

    [[nodiscard]] bool operator==(const KeyDecision&) const = default;
};

/// What append_key_decision did with the row.
enum class DecisionOutcome : std::uint8_t {
    Refused = 0,  ///< a bad row, no game or an exhausted counter: nothing changed
    Dropped = 1,  ///< the ring is full of weightier decisions: nothing changed, no seq consumed
    Stored = 2,
    Evicted = 3,  ///< stored and the lightest, oldest decision left the full ring
};

struct DecisionAppend {
    DecisionOutcome outcome = DecisionOutcome::Refused;
    std::uint32_t seq = 0;      ///< of the new row (Stored, Evicted)
    std::uint32_t evicted = 0;  ///< seq of the row that left (Evicted)
};

// ---- score snapshots (section 6.4) -----------------------------------------------------------------------

/// The score of a house on 1 January of a year.
struct ScoreRow {
    std::int16_t year = 0;
    DynastyId dynasty;
    std::int32_t score = 0;  ///< >= 0

    [[nodiscard]] bool operator==(const ScoreRow&) const = default;
};

// ---- the state -------------------------------------------------------------------------------------------

struct State {
    Setup setup;
    std::vector<GoalRow> goals;          ///< by slot
    std::vector<KeyDecision> decisions;  ///< ring, ascending seq
    std::vector<ScoreRow> scores;        ///< by (year, dynasty)

    [[nodiscard]] bool operator==(const State&) const = default;
};

}  // namespace pat::sim::game
