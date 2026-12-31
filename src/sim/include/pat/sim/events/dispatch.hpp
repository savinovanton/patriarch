#pragma once

#include "pat/core/rng.hpp"
#include "pat/sim/ai/tables.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/sim/events/catalog.hpp"
#include "pat/sim/events/character_triggers.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/events/program.hpp"
#include "pat/sim/events/state.hpp"
#include "pat/sim/events/state_effects.hpp"
#include "pat/sim/events/vm.hpp"
#include "pat/sim/religion/tables.hpp"
#include "pat/sim/traits.hpp"
#include "pat/sim/work_budget.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

// The dispatcher of the event engine (E11-T05, docs/dev/event-engine.md section 12): which events may start
// today, on which scope. It owns no persistent state: the cursors, the cooldowns, the history and the
// random streams live in the World (rule 3 of AGENTS.md); what it keeps (the index of the events, the copy
// of the owners of the provinces, scratch vectors) is derived and rebuilt from the set of events and the
// world.
//
// One pass (Dispatcher::run) is, in this order:
//   0. the timers that are due (section 11.1);
//   1. the occurrences of the on-actions of the day (the sources of section 12.2, in a fixed order);
//   2. the candidates (event, scope): the events subscribed to those actions, then the pulses of the day
//      (the monthly slot is `id % 28`, section 12.3); a candidate appears once per tick;
//   3. the gates, cheapest first: scope, cooldown / once, window, mean_time_to_happen / chance roll, trigger;
//   4. pools and the cap of pulse events per scope;
//   5. the launches: `immediate` (its state operations are committed at once, its commands wait in
//      Dispatcher::commands() for the system to emit), history, cooldown, the list Dispatcher::launches();
//      an immediate `trigger_event` starts its event in the same pass, at most `max_chain_depth` deep
//      (E11-T11);
//   6. the clean-up: the rows of the dead, and on the monthly slot of each scope the expired flags,
//   modifiers,
//      cooldowns and the rows of extinct houses (sections 9.5, 11.3).
// What a launch does next (E11-T12, sections 10.1...10.3): an event without options resolves at once; a
// hidden or silent one, or one whose recipient is not a player, gets an option chosen by `ai_chance`
// (stream `events.ai`, one draw per decision) and resolves at once; a notification of a player resolves its
// default option and writes the journal; a modal event of a player waits for the end of the pass, where the
// queue takes it in the order (urgency, priority descending, launch) under the monthly limit of windows
// (the excess is demoted to an AI choice, or deferred to the next month). To resolve is to run the effects
// of the option and then `after`, committing each run like `immediate` (apply_state_ops and the commands),
// and to record `Fired` with the option. Before all that, a pass first resolves the Chosen instances (the
// answers of ChooseEventOption: the conditions of the option are checked again) and brings the deferred
// ones back (the stage `events.resolve` of section 12.3).
//
// The index is a pure optimisation: Mode::FullScan walks every event and every action and produces exactly
// the same candidates in the same order (the proof of "index = full scan", tests/event_dispatch_test.cpp).

namespace pat::sim {
class World;
struct OfficeChange;
struct ServantChange;
struct FavorChange;
struct FeudEventChange;
struct PlotChange;
struct InvestigationChange;
struct AiChange;
struct SiegeEndChange;
struct RebelEndChange;
struct FrontStateChange;
struct ArmyChange;
}  // namespace pat::sim

namespace pat::sim::events {

inline constexpr std::size_t kActionCodes = 256;
inline constexpr std::size_t kScopeKinds = 5;  // None, Character, Dynasty, Province, Realm

/// Codes of the on-actions the dispatcher produces (section 8.1).
namespace action {
inline constexpr std::uint16_t kGameStart = 1;
inline constexpr std::uint16_t kBirth = 6;
inline constexpr std::uint16_t kPregnancyLost = 7;
inline constexpr std::uint16_t kDeath = 8;
inline constexpr std::uint16_t kMarriage = 9;
inline constexpr std::uint16_t kMarriageEnded = 10;
inline constexpr std::uint16_t kComingOfAge = 11;
inline constexpr std::uint16_t kConception = 12;
inline constexpr std::uint16_t kHeadChanged = 13;
inline constexpr std::uint16_t kTraitGained = 14;
inline constexpr std::uint16_t kTraitLost = 15;
inline constexpr std::uint16_t kStressThreshold = 16;
inline constexpr std::uint16_t kProvinceOwnerChanged = 17;
inline constexpr std::uint16_t kUnrestThreshold = 18;
inline constexpr std::uint16_t kRiot = 19;
inline constexpr std::uint16_t kUprising = 20;
inline constexpr std::uint16_t kAnarchy = 21;
inline constexpr std::uint16_t kBankruptcy = 22;
inline constexpr std::uint16_t kLoanOverdue = 23;
inline constexpr std::uint16_t kQuotaShort = 24;
inline constexpr std::uint16_t kBuildingCompleted = 25;
inline constexpr std::uint16_t kFeudLevelChanged = 26;
inline constexpr std::uint16_t kReconciled = 27;
inline constexpr std::uint16_t kHouseConflictThreshold = 28;
inline constexpr std::uint16_t kSuccession = 55;
inline constexpr std::uint16_t kSuccessionDispute = 56;
inline constexpr std::uint16_t kRegentUsurpation = 57;
inline constexpr std::uint16_t kRegencyStarted = 58;
inline constexpr std::uint16_t kRegencyEnded = 59;
inline constexpr std::uint16_t kOfficeAssigned = 100;
inline constexpr std::uint16_t kOfficeRemoved = 101;
inline constexpr std::uint16_t kFavorThreshold = 103;
inline constexpr std::uint16_t kServantHired = 104;
inline constexpr std::uint16_t kServantLeft = 105;
inline constexpr std::uint16_t kCrisisPhaseChanged = 110;
inline constexpr std::uint16_t kStabilityThreshold = 111;
inline constexpr std::uint16_t kEmperorHealth = 112;
inline constexpr std::uint16_t kThroneChanged = 113;
inline constexpr std::uint16_t kPlotChanged = 114;
inline constexpr std::uint16_t kPlotDiscovered = 115;
inline constexpr std::uint16_t kCoupResolved = 116;
inline constexpr std::uint16_t kDenunciationResolved = 117;
inline constexpr std::uint16_t kClaimChanged = 118;
inline constexpr std::uint16_t kSuspicionThreshold = 119;
inline constexpr std::uint16_t kBattleResolved = 130;
inline constexpr std::uint16_t kSiegeEnd = 131;
inline constexpr std::uint16_t kFrontStateChanged = 132;
inline constexpr std::uint16_t kFrontThreshold = 133;
inline constexpr std::uint16_t kArmyRaised = 134;
inline constexpr std::uint16_t kArmyDisbanded = 135;
inline constexpr std::uint16_t kArmyUnreliable = 136;
inline constexpr std::uint16_t kCommanderFate = 137;
inline constexpr std::uint16_t kRebelsDefeated = 138;
inline constexpr std::uint16_t kAiGoalChanged = 146;
inline constexpr std::uint16_t kAiTierChanged = 147;
inline constexpr std::uint16_t kAiArchetypeChanged = 148;
inline constexpr std::uint16_t kFaithChanged = 150;
inline constexpr std::uint16_t kFaithShareThreshold = 151;
inline constexpr std::uint16_t kChurchStateChanged = 152;
inline constexpr std::uint16_t kChurchFavorThreshold = 153;
inline constexpr std::uint16_t kChurchAgendaChanged = 154;
inline constexpr std::uint16_t kChurchCouncil = 155;
inline constexpr std::uint16_t kGoalResolved = 160;
inline constexpr std::uint16_t kGoalChanged = 161;
inline constexpr std::uint16_t kGameEnd = 162;
inline constexpr std::uint16_t kGoalProgress = 164;
inline constexpr std::uint16_t kGoalCompleted = 165;
}  // namespace action

/// on_regent_usurpation keeps the risk and foreign flag in the existing signed action parameter.
[[nodiscard]] constexpr std::int32_t regent_usurpation_param(std::uint16_t risk, bool foreign) noexcept {
    return risk | (foreign ? (1 << 16) : 0);
}

[[nodiscard]] constexpr std::uint16_t regent_usurpation_risk(std::int32_t param) noexcept {
    return static_cast<std::uint16_t>(param & 0xffff);
}

[[nodiscard]] constexpr bool regent_usurpation_foreign(std::int32_t param) noexcept {
    return (param & (1 << 16)) != 0;
}

/// The house an event on this scope is addressed to: the house of a person (alive or archived: the house
/// of the deceased answers its on_death), the house itself, the owner of a province; none for the realm
/// or an unknown row.
[[nodiscard]] DynastyId recipient_of(const World& world, Scope scope);

/// A subscription in the index: the event (index in EventSet::events) and the role of the action it runs on.
struct Subscriber {
    std::uint32_t event = 0;
    std::uint8_t role = 0;

    [[nodiscard]] friend constexpr bool operator==(const Subscriber&, const Subscriber&) noexcept = default;
};

/// The index of section 12.1: by event scope and action, by event scope and pulse, every list in the order
/// (priority descending, EventKey ascending). Built once for a set of events and a catalog.
class DispatchIndex {
public:
    DispatchIndex() = default;
    DispatchIndex(const EventSet& set, const Catalog& catalog);

    [[nodiscard]] std::span<const Subscriber> subscribers(ScopeKind kind,
                                                          std::uint16_t action) const noexcept;
    [[nodiscard]] std::span<const std::uint32_t> pulse(ScopeKind kind, PulseKind pulse) const noexcept;
    /// Every event, in the order (priority descending, EventKey ascending).
    [[nodiscard]] std::span<const std::uint32_t> ranked() const noexcept { return ranked_; }
    [[nodiscard]] std::uint32_t rank_of(std::uint32_t event) const noexcept { return rank_[event]; }
    /// The number of (event, action) and (event, pulse) subscriptions in the index.
    [[nodiscard]] std::size_t subscriptions() const noexcept { return subscriptions_; }

private:
    std::vector<std::uint32_t> ranked_;
    std::vector<std::uint32_t> rank_;
    std::array<std::array<std::vector<Subscriber>, kActionCodes>, kScopeKinds> by_action_;
    std::array<std::array<std::vector<std::uint32_t>, 5>, kScopeKinds> pulses_;
    std::size_t subscriptions_ = 0;
};

/// One happening of an on-action: the roots events may run on (in the order of OnActionEntry::roles), the
/// scopes the action provides to `scope:name` (OnActionEntry::provides) and the parameter.
struct Occurrence {
    static constexpr std::size_t kMaxRoots = 4;
    static constexpr std::size_t kMaxProvided = 4;

    std::uint16_t action = 0;
    std::uint8_t root_count = 0;
    std::array<Scope, kMaxRoots> roots{};
    std::array<Scope, kMaxProvided> provided{};
    std::int32_t param = 0;
    std::uint32_t param2 = 0;  ///< Optional source ID on this tick, e.g. the plot of on_plot_changed.

    [[nodiscard]] friend constexpr bool operator==(const Occurrence&, const Occurrence&) noexcept = default;
};

/// An event that may start on a scope today, before the gates.
struct Candidate {
    std::uint32_t event = 0;
    Scope scope;
    PulseKind pulse = PulseKind::None;  // the pulse it came from; None: an action
    std::int32_t occurrence = -1;       // index in Dispatcher::occurrences(); -1 for a pulse
    bool rolled = false;                // the roll of mean_time_to_happen was won at generation

    [[nodiscard]] friend constexpr bool operator==(const Candidate&, const Candidate&) noexcept = default;
};

/// An event that started: what the next stages (E11-T09..T12) work with.
struct Launch {
    EventKey key = 0;
    std::uint32_t event = 0;
    Scope scope;
    std::array<Scope, limits::kMaxSavedScopes> saved{};
    std::uint8_t depth = 0;       // the chain depth (timers and immediate starts add one; saved in timers)
    std::uint8_t tick_depth = 0;  // immediate starts in this pass (cut above max_chain_depth)
    bool from_timer = false;
    bool chained = false;  // started by an immediate `trigger_event`
    std::int32_t param = 0;
    std::uint32_t param2 = 0;  ///< Optional source ID on this tick, e.g. the plot of on_plot_changed.

    [[nodiscard]] friend constexpr bool operator==(const Launch&, const Launch&) noexcept = default;
};

/// Counters of one pass (the stages of the benchmark, the report of sim-events).
struct DispatchStats {
    std::uint32_t occurrences = 0;
    std::uint32_t action_candidates = 0;
    std::uint32_t pulse_candidates = 0;  // after the roll at generation (pulse_slots before it)
    std::uint32_t pulse_slots = 0;
    std::uint32_t duplicates = 0;
    std::uint32_t scope_rejected = 0;
    std::uint32_t cooldown_rejected = 0;
    std::uint32_t window_rejected = 0;
    std::uint32_t rolls = 0;
    std::uint32_t roll_rejected = 0;
    std::uint32_t vm_runs = 0;
    std::uint32_t vm_aborts = 0;
    std::uint32_t trigger_rejected = 0;
    std::uint32_t survivors = 0;
    std::uint32_t pool_losers = 0;
    std::uint32_t capped = 0;
    std::uint32_t timers_due = 0;
    std::uint32_t chained = 0;    // launches of an immediate `trigger_event`
    std::uint32_t chain_cut = 0;  // immediate starts cut at max_chain_depth
    std::uint32_t launches = 0;
    std::uint32_t resolved = 0;    // options applied (with `after`), Chosen instances included
    std::uint32_t ai_choices = 0;  // decisions of the chooser
    std::uint32_t queued = 0;      // instances put into the queue of a player (Pending or Deferred)
    std::uint32_t demoted = 0;     // modal events over the limit or the size of the queue
    std::uint32_t cancelled = 0;   // no option available
    std::uint64_t wu = 0;

    [[nodiscard]] friend constexpr bool operator==(const DispatchStats&,
                                                   const DispatchStats&) noexcept = default;
};

/// The most options an event has (the compiler refuses more, EV109).
inline constexpr std::size_t kMaxEventOptions = 4;

/// One decision over the options of an event (section 10.3): which may be chosen and their weights.
struct OptionChoice {
    std::uint8_t count = 0;       // options of the event
    std::uint8_t avail_mask = 0;  // bit i: option i is shown (show_if) and available (trigger)
    /// max(0, ai_chance) in 1/256 of a unit (the default weight 10 when the option has none); 0 for an
    /// option that is not available.
    std::array<std::uint32_t, kMaxEventOptions> weight{};

    [[nodiscard]] friend constexpr bool operator==(const OptionChoice&,
                                                   const OptionChoice&) noexcept = default;
};

/// The weighted choice of section 10.3: exactly one draw `rng.bounded(sum)` per decision (a draw of
/// `bounded(1)` when every weight is 0, and then the first available option wins). Returns kNoOption when
/// no option is available (no draw then).
[[nodiscard]] std::uint8_t choose_by_ai_chance(const OptionChoice& choice, core::Pcg32& rng);

/// E11 validates the chosen index before persisting a receipt. Simpler choosers may return just an index.
struct OptionSelection {
    std::uint8_t option = kNoOption;
    std::optional<ai::LogEntry> log{};
    OptionSelection() = default;
    OptionSelection(std::uint8_t picked, std::optional<ai::LogEntry> receipt = {})
        : option(picked), log(receipt) {}
};

/// The point where the utility AI of E17 replaces the choice: it returns an available option of `choice`
/// (anything else falls back to choose_by_ai_chance). It must be deterministic and draw only from `rng`
/// (the stream `events.ai` of the event).
using EventChooser = std::function<OptionSelection(const World& world,
                                                   const EventDef& event,
                                                   Scope scope,
                                                   DynastyId recipient,
                                                   const OptionChoice& choice,
                                                   core::Pcg32& rng)>;

/// The Pending instances of a house in the order of the queue (section 10.2): urgency (critical first),
/// priority descending, instance ascending. The window shows the first.
[[nodiscard]] std::vector<InstanceId> player_queue(const World& world, DynastyId recipient);
struct JournalFilter {
    std::optional<JournalKind> kind = std::nullopt;
    std::optional<Urgency> urgency = std::nullopt;
    bool unread_only = false;
};

/// Notifications addressed to this player, in ascending sequence order.
[[nodiscard]] std::vector<JournalEntry>
player_journal(const World& world, DynastyId recipient, const JournalFilter& filter = {});

/// A Pending instance with autopause or an unread Critical notification waits for a player.
[[nodiscard]] bool autopause_pending(const World& world) noexcept;

enum class DispatchMode : std::uint8_t {
    Indexed,   // the index of section 12.1 (the game)
    FullScan,  // every event against every action and every entity (the reference of the tests)
};

struct DispatchConfig {
    /// The content that turns stored skills into effective ones and trait ids into slots (E7-T05, E11-T07);
    /// empty: the stored columns are used.
    std::shared_ptr<const TraitCatalog> traits;
    std::vector<std::uint16_t> trait_slots;
    /// Building registry index -> BuildingDef::slot (`has_building`, E11-T08); empty: the index is the slot.
    std::vector<std::uint8_t> building_slots;
    /// The economy rules (`unrest_state` needs the thresholds); empty: `unrest_state` has no data.
    std::shared_ptr<const economy::EconomyRules> economy;
    /// The choice of the AI (E17); empty: choose_by_ai_chance.
    EventChooser chooser;
    /// Installed command/succession rules, shared with the event predicate.
    std::shared_ptr<const SuccessionRules> succession;
    std::shared_ptr<const InfluenceRules> influence;
    std::shared_ptr<const MarriageRules> marriage;
    std::shared_ptr<const CourtRules> court;
    std::shared_ptr<const crisis::CrisisRules> crisis;
    std::shared_ptr<const religion::ReligionRules> religion;
    std::shared_ptr<const army::ArmyRules> army = {};
    std::shared_ptr<const army::Routes> army_routes = {};

    /// What the evaluators of the catalog read (character_triggers.hpp).
    [[nodiscard]] TriggerEnv trigger_env(const World& world) const {
        TriggerEnv env;
        env.world = &world;
        env.traits = traits.get();
        env.trait_slots = trait_slots;
        env.building_slots = building_slots;
        env.economy = economy.get();
        env.succession = succession.get();
        env.influence = influence.get();
        env.marriage = marriage.get();
        env.court = court.get();
        env.crisis = crisis.get();
        env.religion = religion.get();
        env.army = army.get();
        env.army_routes = army_routes.get();
        return env;
    }
};

struct DecisionMarker {
    InstanceId instance = 0;
    EventKey event = 0;
    std::uint8_t option = kNoOption;
    std::uint8_t weight = 0;
    CharacterId subject;
    CharacterId second;
    std::int32_t chronicle_param = 0;
};

class Dispatcher {
public:
    Dispatcher(std::shared_ptr<const EventSet> set, Catalog catalog, DispatchConfig config = {});
    Dispatcher(const Dispatcher&) = delete;
    Dispatcher& operator=(const Dispatcher&) = delete;
    Dispatcher(Dispatcher&&) = delete;
    Dispatcher& operator=(Dispatcher&&) = delete;
    ~Dispatcher() = default;

    void set_mode(DispatchMode mode) noexcept { mode_ = mode; }
    /// An observer for the benchmark: with a clock (nanoseconds), the time spent in the machine during the
    /// gates is summed into vm_ns(). It never influences the pass (no decision reads it).
    using Clock = std::uint64_t (*)() noexcept;
    void set_clock(Clock clock) noexcept { clock_ = clock; }
    [[nodiscard]] std::uint64_t vm_ns() const noexcept { return vm_ns_; }
    [[nodiscard]] DispatchMode mode() const noexcept { return mode_; }

    /// Restore the previous provinces, house conflict counts and throne for comparison. Call after the
    /// world was loaded or replaced (the commands of the next tick are not applied yet).
    void rebaseline(const World& world);

    /// Rebuilds the content indices between ticks. The caller reconciles World state with the new set.
    void replace_set(std::shared_ptr<const EventSet> set);
    /// The caller's explicit chooser takes precedence, including after a rules or content reload.
    void set_ai_rules(std::shared_ptr<const ai::AiRules> rules);

    /// One whole pass over the tick that has just finished its commands: `applied` are the commands the tick
    /// processed (CommandLog entries of this tick).
    void run(World& world,
             std::span<const LoggedCommand> applied,
             WorkBudget* budget = nullptr,
             std::span<const OfficeChange> office_changes = {},
             std::span<const ServantChange> servant_changes = {},
             std::span<const FavorChange> favor_changes = {},
             std::span<const FeudEventChange> feud_changes = {},
             std::span<const PlotChange> plot_changes = {},
             std::span<const InvestigationChange> investigation_changes = {},
             std::span<const AiChange> ai_changes = {},
             std::span<const SiegeEndChange> siege_ends = {},
             std::span<const RebelEndChange> rebel_ends = {},
             std::span<const FrontStateChange> front_state_changes = {},
             std::span<const ArmyChange> army_changes = {},
             std::span<const religion::LogEntry> religion_changes = {});

    // The stages of run(), public for the benchmark and the tests (call in this order).
    void begin(World& world);        // resets the pass
    void fire_timers(World& world);  // stage 0
    void collect_occurrences(World& world,
                             std::span<const LoggedCommand> applied,
                             std::span<const OfficeChange> office_changes = {},
                             std::span<const ServantChange> servant_changes = {},
                             std::span<const FavorChange> favor_changes = {},
                             std::span<const FeudEventChange> feud_changes = {},
                             std::span<const PlotChange> plot_changes = {},
                             std::span<const InvestigationChange> investigation_changes = {},
                             std::span<const AiChange> ai_changes = {},
                             std::span<const SiegeEndChange> siege_ends = {},
                             std::span<const RebelEndChange> rebel_ends = {},
                             std::span<const FrontStateChange> front_state_changes = {},
                             std::span<const ArmyChange> army_changes = {},
                             std::span<const religion::LogEntry> religion_changes = {});  // stage 1
    void collect_candidates(World& world);                                                // stage 2 (rolls)
    void gate(World& world);                                                              // stage 3
    void fire(World& world);                                                              // stages 4 and 5
    void finish(World& world);                                                            // cursors, owners
    /// Stage -1 (`events.resolve`, before stage 0): the Chosen instances are resolved, in instance order,
    /// after their option is checked again (a refused one waits again with a new mask); the deferred ones
    /// whose day came are back in the queue (under the monthly limit when they were deferred by it).
    void resolve_chosen(World& world);

    [[nodiscard]] const DispatchIndex& index() const noexcept { return index_; }
    [[nodiscard]] const EventSet& set() const noexcept { return *set_; }
    [[nodiscard]] const std::vector<Occurrence>& occurrences() const noexcept { return occurrences_; }
    [[nodiscard]] const std::vector<Candidate>& candidates() const noexcept { return candidates_; }
    [[nodiscard]] const std::vector<Candidate>& survivors() const noexcept { return survivors_; }
    [[nodiscard]] const std::vector<Launch>& launches() const noexcept { return launches_; }
    /// The commands of the `immediate` blocks of this pass, in launch order: the system emits them (they are
    /// validated and applied at the next tick boundary, section 7.6).
    [[nodiscard]] const std::vector<Command>& commands() const noexcept { return commands_; }
    /// Marked options successfully resolved from the player's queue in this pass.
    [[nodiscard]] const std::vector<DecisionMarker>& key_decisions() const noexcept { return key_decisions_; }
    [[nodiscard]] const DispatchStats& stats() const noexcept { return stats_; }

private:
    /// A sort key of the dedup, the pools and the cap: (a, b, position in the vector).
    struct SortKey {
        std::uint64_t a = 0;
        Word b = 0;
        std::uint32_t position = 0;
        [[nodiscard]] bool operator<(const SortKey& o) const noexcept {
            if (a != o.a) {
                return a < o.a;
            }
            if (b != o.b) {
                return b < o.b;
            }
            return position < o.position;
        }
    };

    /// An immediate `trigger_event` waiting for its turn in this pass.
    struct PendingChain {
        ChainStart start;
        std::uint8_t depth = 0;
        std::uint8_t tick_depth = 0;
        std::uint8_t saved_count = 0;
        SavedScopes saved{};
    };

    /// A modal event of a player waiting for the queue at the end of the pass (section 10.2).
    struct Presentation {
        Launch launch;
        DynastyId recipient;
        std::uint32_t order = 0;  // launch order in the pass
    };

    /// Where one resolution starts (section 10.1).
    struct Resolution {
        Scope scope;
        SavedSlots saved{};
        std::uint8_t depth = 0;
        std::uint8_t tick_depth = 0;
        std::uint8_t option = kNoOption;
        std::optional<InstanceId> player_choice;         // A new game issues instance 0 first.
        HistoryOutcome outcome = HistoryOutcome::Fired;  // Demoted for a window over the limit
    };

    /// launch_now() and then the immediate starts it caused, breadth first.
    void launch_with_chains(World& world, const EventDef& def, const Launch& launch);
    /// Accepted FireEvent commands of this tick, through the ordinary launch and presentation paths.
    void fire_requested(World& world, std::span<const LoggedCommand> applied);
    void launch_now(World& world, const EventDef& def, Launch launch);
    void start_chain(World& world, const PendingChain& pending);
    void drain_chains(World& world);

    // ---- E11-T12 (player_queue.cpp) ----
    /// Runs an effect program (`immediate`, an option, `after`) in Run mode.
    [[nodiscard]] RunResult run_effect(
        World& world, const EventDef& def, const Program& program, Scope scope, const SavedSlots& saved);
    /// Commits a successful effect run: its state operations, its commands, its immediate starts.
    void commit(World& world,
                const EventDef& def,
                const RunResult& r,
                std::uint8_t depth,
                std::uint8_t tick_depth,
                bool player_choice = false);
    /// A rolled-back run: the history row and the rest of the event on the scope (section 11.2).
    void
    record_abort(World& world, const EventDef& def, Scope scope, std::uint16_t reason, std::uint8_t option);
    /// After `immediate`: the AI, a notification, or the queue (section 10.1).
    void route(World& world, const EventDef& def, const Launch& launch);
    /// The options shown and available on the scope; with `weights`, their `ai_chance` too.
    [[nodiscard]] OptionChoice
    evaluate_options(World& world, const EventDef& def, Scope scope, const SavedSlots& saved, bool weights);
    /// The chooser over `choice`; kNoOption when nothing is available.
    [[nodiscard]] std::uint8_t ai_choose(
        World& world, const EventDef& def, Scope scope, DynastyId recipient, const OptionChoice& choice);
    /// AI choice and resolution; Cancelled without an available option. Returns the option (or kNoOption).
    std::uint8_t ai_resolve(
        World& world, const EventDef& def, const Launch& launch, DynastyId recipient, HistoryOutcome outcome);
    /// The effects of the option, then `after`; the history row.
    void resolve(World& world, const EventDef& def, const Resolution& resolution);
    void journal(World& world,
                 const EventDef& def,
                 Scope scope,
                 DynastyId recipient,
                 JournalKind kind,
                 std::uint8_t option);
    /// The queue: the presentations of the pass in order, under the monthly limit.
    void present(World& world);
    /// The deferred instance comes back: Pending, or deferred again by the limit, or cancelled.
    void bring_back(World& world, Instance row);
    void cancel(World& world, const EventDef& def, Scope scope);
    [[nodiscard]] bool
    trigger_passes(World& world, const EventDef& def, Scope scope, const SavedSlots& saved);
    void prune(World& world);

    std::shared_ptr<const EventSet> set_;
    Catalog catalog_;
    DispatchConfig config_;
    std::shared_ptr<const ai::AiRules> ai_rules_;
    EventChooser dynasty_chooser_;
    DispatchIndex index_;
    DispatchMode mode_ = DispatchMode::Indexed;
    std::array<const OnActionEntry*, kActionCodes> actions_{};
    Vm vm_;
    std::vector<DynastyId> prev_owner_;
    std::vector<std::int32_t> prev_house_conflicts_;
    std::vector<std::int32_t> house_conflicts_;
    CharacterId prev_emperor_;
    CharacterId vacancy_predecessor_;
    std::uint8_t prev_crisis_phase_ = 0;
    std::array<std::optional<game::GoalRow>, game::kGoalSlots> prev_goals_{};
    DynastyId prev_goal_player_;
    void remember_goals(const World& world);
    bool baselined_ = false;
    std::vector<std::uint8_t> multi_;  // per event: more than one subscription (can repeat a candidate)

    std::vector<Occurrence> occurrences_;
    std::vector<Candidate> candidates_;
    std::vector<Candidate> survivors_;
    std::vector<Launch> launches_;
    std::vector<Command> commands_;
    std::vector<DecisionMarker> key_decisions_;
    std::vector<PendingChain> chain_queue_;
    std::vector<Presentation> presentations_;
    std::uint32_t presentation_seq_ = 0;
    DispatchStats stats_;
    bool state_full_ = false;
    Clock clock_ = nullptr;
    std::uint64_t vm_ns_ = 0;

    // scratch, reused between passes
    std::vector<std::uint32_t> slot_ids_;
    std::vector<SortKey> keys_;
    std::vector<std::uint8_t> drop_;
    std::vector<std::uint32_t> weights_;
};

}  // namespace pat::sim::events
