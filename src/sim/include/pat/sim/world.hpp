#pragma once

#include "pat/core/bytes.hpp"
#include "pat/core/fixed.hpp"
#include "pat/core/ids.hpp"
#include "pat/core/result.hpp"
#include "pat/core/rng.hpp"
#include "pat/core/sparse_set.hpp"
#include "pat/core/string_interner.hpp"
#include "pat/sim/ai/tables.hpp"
#include "pat/sim/army/tables.hpp"
#include "pat/sim/calendar.hpp"
#include "pat/sim/court/portfolio.hpp"
#include "pat/sim/court/tables.hpp"
#include "pat/sim/crisis/tables.hpp"
#include "pat/sim/date.hpp"
#include "pat/sim/diplomacy/tables.hpp"
#include "pat/sim/economy/hooks.hpp"
#include "pat/sim/economy/ledger.hpp"
#include "pat/sim/economy/modifiers.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/economy/tables.hpp"
#include "pat/sim/entity_ids.hpp"
#include "pat/sim/entity_table.hpp"
#include "pat/sim/events/state.hpp"
#include "pat/sim/family/tables.hpp"
#include "pat/sim/feud.hpp"
#include "pat/sim/game/tables.hpp"
#include "pat/sim/influence.hpp"
#include "pat/sim/relations_rules.hpp"
#include "pat/sim/religion/tables.hpp"
#include "pat/sim/scheduled_queue.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pat::sim {

namespace economy {
struct LoanRules;
struct LoanSettlementReport;
}  // namespace economy

enum class Sex : std::uint8_t { Male, Female };

/// How a person came into the world (GDD 01 section 2.1). Stored as one byte.
enum class Legitimacy : std::uint8_t { Legitimate, Illegitimate, Legitimized };
inline constexpr std::uint8_t kLegitimacyCount = 3;

/// Inheritance law of a dynasty (GDD 01 section 6). Majorat is the default.
enum class SuccessionLaw : std::uint8_t { Majorat, Minorat, Partition, FamilyCouncil, Appointment };
inline constexpr std::uint8_t kSuccessionLawCount = 5;

/// The five skills of GDD 01 section 2.1, in column order.
enum class Skill : std::uint8_t { Stewardship, Diplomacy, Martial, Intrigue, Learning };
inline constexpr std::size_t kSkillCount = 5;
inline constexpr std::size_t kTraitSlots = 8;

// ---- kinship limits (GDD 01 section 7.3, ADR-0006 D2) ---------------------------------------------
/// A person may enter at most three marriages (the fourth is forbidden); the same number bounds the
/// list of former spouses, so no marriage is ever forgotten.
inline constexpr std::uint8_t kMaxMarriages = 3;
inline constexpr std::size_t kMaxExSpouses = kMaxMarriages;
/// Godparent slots written by E8-T13. Player selection remains reserved for M2 (issue 135).
inline constexpr std::size_t kGodparentSlots = 2;

inline constexpr std::int32_t kMinHonor = -1000;
inline constexpr std::int32_t kMaxHonor = 10000;

// ---- bounds of the character and dynasty columns (GDD 01 section 2.1) -----------------------------
inline constexpr core::Fixed32 kSkillMax = core::Fixed32::from_int(20);  // skills: 0..20
[[nodiscard]] core::Fixed32 clamp_skill(core::Fixed32 value) noexcept;
inline constexpr core::Fixed32 kScaleMax =
    core::Fixed32::from_int(100);  // fertility, stress, piety, unity: 0..100
inline constexpr core::Fixed32 kSignedScaleMax =
    core::Fixed32::from_int(100);  // ambition, loyalties: -100..100
inline constexpr core::Fixed32 kDefaultUnity =
    core::Fixed32::from_int(50);                                       // [predl.] a freshly created dynasty
inline constexpr auto kDefaultPrestige = core::Fixed32::from_int(50);  // [predl.] neutral prestige
inline constexpr std::uint8_t kEducationFocusCount = 5;  // focus 0 = none, 1..5 = skill index + 1
inline constexpr std::uint8_t kMaxEducationLevel = 100;  // [predl.]
/// Age of majority (GDD 01 sections 3.1 and 6.3): on the 16th birthday a character comes of age (E7-T13).
inline constexpr int kComingOfAgeYears = 16;

/// Hard limit of character ids ever allocated (ADR-0006 D1): ids are never reused in dynasty mode.
inline constexpr std::uint32_t kMaxCharacterIds = 1'048'576;
/// A planned death lies within this many days after the birth (200 years).
inline constexpr std::int32_t kMaxLifeSpanDays = 200 * 366;
/// Dates read from a file or set through the API stay within +-1,000,000 days (about 2,700 years)
/// of the epoch; keeps all calendar arithmetic far from integer overflow.
inline constexpr std::int32_t kSaneDateLimit = 1'000'000;

[[nodiscard]] constexpr bool is_sane_date(Date d) noexcept {
    return d.days() >= -kSaneDateLimit && d.days() <= kSaneDateLimit;
}

/// An optional date of a table row: absent (kNoDate) or sane.
[[nodiscard]] constexpr bool is_sane_date_or_none(Date d) noexcept {
    return d == kNoDate || is_sane_date(d);
}

/// A planned death is either absent or lies between the birth and kMaxLifeSpanDays after it.
[[nodiscard]] constexpr bool planned_death_is_valid(Date birth, Date planned) noexcept {
    if (planned == kNoDate) {
        return true;
    }
    return is_sane_date(birth) && is_sane_date(planned) && planned >= birth &&
           planned - birth <= kMaxLifeSpanDays;
}

/// Traits in canonical form: non-zero entries ascending without repeats, zeros at the end. Extra
/// entries beyond kTraitSlots are dropped.
[[nodiscard]] inline std::array<std::uint16_t, kTraitSlots>
sanitize_traits(const std::array<std::uint16_t, kTraitSlots>& traits) noexcept {
    std::array<std::uint16_t, kTraitSlots> sorted = traits;
    std::sort(sorted.begin(), sorted.end());
    std::array<std::uint16_t, kTraitSlots> out{};
    std::size_t n = 0;
    for (const std::uint16_t t : sorted) {
        if (t != 0 && (n == 0 || out[n - 1] != t)) {
            out[n++] = t;
        }
    }
    return out;
}

[[nodiscard]] inline bool
traits_are_canonical(const std::array<std::uint16_t, kTraitSlots>& traits) noexcept {
    return sanitize_traits(traits) == traits;
}

/// Why a character died (GDD 01 section 3, ADR-0006 D3). Stored as one byte in `cause_of_death`;
/// 0 means "alive". The numbers are part of the save format: only append.
enum class CauseOfDeath : std::uint8_t {
    None = 0,
    OldAge,
    Illness,
    Childbirth,
    War,
    Execution,
    Murder,
    Accident,
    Wounds,
    Grief,
};
inline constexpr std::uint8_t kCauseOfDeathCount = 10;  // values 0..9; Die accepts 1..9

/// Stable tags in the chronicle section and RecordChronicle payload.
enum class ChronicleKind : std::uint8_t { Birth = 1, Death = 2, HeadChanged = 3, Extinction = 4, Note = 5 };
inline constexpr std::size_t kMaxChronicleEntries = 256;

struct ChronicleEntry {
    Date date;
    ChronicleKind kind = ChronicleKind::Note;
    CharacterId a;
    CharacterId b;
    std::int32_t param = 0;

    [[nodiscard]] bool operator==(const ChronicleEntry&) const = default;
};

/// Code of the chronicle note (kind Note, `param`) that a character has come of age (E7-T13); the codes of
/// the health system are 101 and 102 (pat/sim/health.hpp).
inline constexpr std::int32_t kNoteComeOfAge = 103;
inline constexpr std::int32_t kNoteFeudBegan = 110;
inline constexpr std::int32_t kNoteReconciled = 111;
inline constexpr std::int32_t kNoteFeudEnded = 112;

using OpinionReason = std::uint16_t;
inline constexpr OpinionReason kOtherOpinionReason = 0;
inline constexpr OpinionReason kOpinionReasonHeirRivalry = 42;
inline constexpr OpinionReason kOpinionReasonTraitClash = 48;
inline constexpr OpinionReason kOpinionReasonKindred = 49;
inline constexpr std::size_t kMaxOpinions = 30;
inline constexpr std::size_t kMaxOpinionSources = 3;
inline constexpr auto kOpinionLimit = core::Fixed32::from_int(100);

struct OpinionSource {
    OpinionReason reason = kOtherOpinionReason;
    core::Fixed32 value;

    [[nodiscard]] bool operator==(const OpinionSource&) const = default;
};

struct OpinionEntry {
    CharacterId target;
    std::array<OpinionSource, kMaxOpinionSources> sources{};

    [[nodiscard]] core::Fixed32 total() const noexcept;
    [[nodiscard]] bool operator==(const OpinionEntry&) const = default;
};

/// A planned change used by pure projections of a holder's sparse opinion list.
struct OpinionChange {
    CharacterId target;
    core::Fixed32 delta;
    OpinionReason reason;
};

enum class StandingMetric : std::uint8_t { Honor = 1, Unity = 2, Prestige = 3 };
using StandingReason = std::uint16_t;
inline constexpr StandingReason kStandingReasonUnspecified = 0;
inline constexpr StandingReason kStandingReasonMonthlyDrift = 1;
inline constexpr StandingReason kStandingReasonLoanOverdue = 2;
inline constexpr StandingReason kStandingReasonBankruptcy = 3;
inline constexpr StandingReason kStandingReasonQuotaShort = 4;
inline constexpr StandingReason kStandingReasonHouseConflict = 10;
inline constexpr StandingReason kStandingReasonReconciliation = 11;
inline constexpr std::size_t kMaxStandingChanges = 32;

struct StandingChange {
    Date date;
    StandingMetric metric = StandingMetric::Honor;
    StandingReason reason = kStandingReasonUnspecified;
    core::Fixed32 delta;

    [[nodiscard]] bool operator==(const StandingChange&) const = default;
};

/// Bits of `World::world_flags()`.
inline constexpr std::uint32_t kWorldFlagDynastyMode = 1U << 0;

// ---- tables (structure of arrays) -------------------------------------------------------------
// Columns are public for fast read access in systems; anything that touches an indexed column
// (character dynasty, planned death, province owner, dynasty head) must go through World so indexes
// stay correct. World hands out const references only; the setters below clamp to the bounds.

struct DynastyTable {
    std::vector<core::StringId> name;
    std::vector<CharacterId> head;
    std::vector<std::int32_t> honor;
    std::vector<core::Fixed32> unity;     // 0..100, default kDefaultUnity
    std::vector<core::Fixed32> prestige;  // 0..100, default kDefaultPrestige
    std::vector<SuccessionLaw> succession_law;

    [[nodiscard]] std::size_t size() const noexcept { return name.size(); }
    [[nodiscard]] bool operator==(const DynastyTable&) const = default;
};

/// Branches (sub-houses) of dynasties. Like dynasties they are never destroyed.
struct BranchTable {
    std::vector<core::StringId> name;
    std::vector<DynastyId> dynasty;

    [[nodiscard]] std::size_t size() const noexcept { return name.size(); }
    [[nodiscard]] bool operator==(const BranchTable&) const = default;
};

struct ProvinceTable {
    std::vector<core::StringId> name;
    std::vector<DynastyId> owner;
    std::vector<core::Fixed32> population;  // thousands of people
    std::vector<std::uint8_t> development;

    [[nodiscard]] std::size_t size() const noexcept { return name.size(); }
    [[nodiscard]] bool operator==(const ProvinceTable&) const = default;
};

/// One row per character id. Group K columns (identity and facts) survive the character's death;
/// group S columns (state of the living) are reset to their defaults when a character dies.
struct CharacterTable {
    EntityTable<CharacterId> ids;
    // E1 columns
    std::vector<DynastyId> dynasty;
    std::vector<Date> birth_date;
    std::vector<Sex> sex;
    std::vector<core::Fixed32> health;  // 0..100 (S)
    std::vector<CharacterId> father;
    std::vector<CharacterId> mother;
    // identity and facts (K)
    std::vector<core::StringId> name;     // invalid = unnamed
    std::vector<BranchId> branch;         // invalid = none; must belong to the character's dynasty
    std::vector<std::uint16_t> portrait;  // portrait pool id
    std::vector<Legitimacy> legitimacy;
    std::vector<std::uint8_t> cause_of_death;  // CauseOfDeath, 0 while alive
    std::vector<Date> death_date;              // kNoDate while alive
    // kinship (K, E7-T03). Father and mother are the E1 columns above. A marriage always sits on
    // both partners; ending it (for any reason, death included) clears `spouse` on both sides and
    // appends the partner to `ex_spouses` of the other. Mutate through World::marry/end_marriage.
    std::vector<CharacterId> spouse;      // current spouse, invalid = unmarried
    std::vector<std::uint8_t> marriages;  // marriages entered so far, the current one included
    std::vector<std::array<CharacterId, kMaxExSpouses>>
        ex_spouses;  // in order of ending, packed at the front, invalid = empty slot
    std::vector<std::array<CharacterId, kGodparentSlots>> godparent;
    // Derived child lists (not saved, not hashed; dynasty mode only, empty in E1 mode). A person
    // heads one list: the children whose father is it (male) or whose mother is it (female), eldest
    // first by (birth_date, id). A child sits in the list of each of its parents and has one link per
    // parent. Read through the queries in pat/sim/kinship.hpp.
    std::vector<CharacterId> first_child;
    std::vector<CharacterId> next_by_father;  // next in the list of this child's father
    std::vector<CharacterId> next_by_mother;  // next in the list of this child's mother
    // state of the living (S)
    std::vector<std::array<core::Fixed32, kSkillCount>> skills;  // 0..20 each
    std::vector<core::Fixed32> fertility;                        // 0..100
    std::vector<core::Fixed32> stress;                           // 0..100
    std::vector<core::Fixed32> piety;                            // 0..100
    std::vector<core::Fixed32> ambition;                         // -100..100
    std::vector<core::Fixed32> loyalty_head;                     // -100..100
    std::vector<core::Fixed32> loyalty_emperor;                  // -100..100
    std::vector<std::array<std::uint16_t, kTraitSlots>>
        traits;                                 // sorted ascending, 0 = empty slot (at the end)
    std::vector<std::uint8_t> education_focus;  // 0 = none, 1..5 = skill + 1
    std::vector<CharacterId> education_tutor;   // invalid = none
    std::vector<std::uint8_t> education_level;  // 0..kMaxEducationLevel
    std::vector<Date> planned_death;            // kNoDate = none (indexed: use World)

    [[nodiscard]] bool operator==(const CharacterTable&) const = default;
};

struct Education {
    std::uint8_t focus = 0;  // 0 = none, 1..5 = skill + 1
    CharacterId tutor;
    std::uint8_t level = 0;

    [[nodiscard]] bool operator==(const Education&) const = default;
};

/// Everything needed to create a character. All new fields default to "nothing special"; the
/// defaults are exactly what a schema-1 save is migrated to.
struct CharacterInit {
    DynastyId dynasty;
    Date birth_date;
    Sex sex = Sex::Male;
    core::Fixed32 health = core::Fixed32::from_int(100);
    CharacterId father;
    CharacterId mother;
    core::StringId name;
    BranchId branch;
    std::uint16_t portrait = 0;
    Legitimacy legitimacy = Legitimacy::Legitimate;
    std::array<core::Fixed32, kSkillCount> skills{};
    core::Fixed32 fertility;
    core::Fixed32 stress;
    core::Fixed32 piety;
    core::Fixed32 ambition;
    core::Fixed32 loyalty_head;
    core::Fixed32 loyalty_emperor;
    std::array<std::uint16_t, kTraitSlots> traits{};
    Education education;
    Date planned_death = kNoDate;

    [[nodiscard]] bool operator==(const CharacterInit&) const = default;
};

/// A dead person as the archive hands it out: a copy of the group K fields (ADR-0006 D3). Nothing
/// here refers into the world's storage, so the archive can later be packed without changing callers.
struct ArchivedPerson {
    CharacterId id;
    DynastyId dynasty;  // the house the person belonged to (the dead are not in its member list)
    BranchId branch;
    core::StringId name;
    std::uint16_t portrait = 0;
    Sex sex = Sex::Male;
    Legitimacy legitimacy = Legitimacy::Legitimate;
    Date birth_date;
    Date death_date = kNoDate;
    CauseOfDeath cause = CauseOfDeath::None;
    CharacterId father;
    CharacterId mother;
    std::uint8_t marriages = 0;
    /// Everybody the person was married to, in order of ending; the widow(er) is the last one. There
    /// is no current spouse: death ended the marriage.
    std::array<CharacterId, kMaxExSpouses> ex_spouses{};
    std::array<CharacterId, kGodparentSlots> godparent{};
    std::vector<CharacterId> children;  // eldest first, the dead among them

    [[nodiscard]] bool operator==(const ArchivedPerson&) const = default;
};

/// Reasons for entries of the life-event queue (ADR-0006 D4); the numeric value is also the
/// priority inside a day. Labour is not here: births have a queue of their own (see
/// World::take_due_labours), so that the system that handles the birthdays never sees them.
enum class LifeEventKind : std::uint8_t { Birthday = 1, PlannedDeath = 2 };

struct LifeEvent {
    LifeEventKind kind = LifeEventKind::Birthday;
    CharacterId character;

    [[nodiscard]] bool operator==(const LifeEvent&) const = default;
};

struct DueLifeEvent {
    Date due;
    LifeEvent item;
    [[nodiscard]] bool operator==(const DueLifeEvent&) const = default;
};

// ---- pregnancy (E7-T12, GDD 01 section 3.3) ---------------------------------------------------------
/// How a pregnancy is going to end, decided when it starts: at term (the labour then yields a living
/// child or a stillbirth) or early, by a miscarriage. Stored as one byte; the numbers are part of the
/// save format.
enum class PregnancyEnd : std::uint8_t { AtTerm, Miscarriage };
inline constexpr std::uint8_t kPregnancyEndCount = 2;

/// What a labour brought: a living child, a stillbirth, or (for a pregnancy that ended early) a
/// miscarriage. A command payload, not stored in the world.
enum class BirthOutcome : std::uint8_t { Live, Stillborn, Miscarriage };
inline constexpr std::uint8_t kBirthOutcomeCount = 3;

/// A pregnancy takes at most this many days (24 months of 31 days is the corridor of the rules).
inline constexpr std::int32_t kMaxPregnancyDays = 24 * 31;

/// One woman carries at most one child at a time. The row lives from the Conceive command until the
/// Birth command (or the mother's death), and it is the whole state: the labour queue is derived from
/// `due`. The father is the man the child belongs to; he may die before the birth.
struct Pregnancy {
    CharacterId mother;
    CharacterId father;
    Date conceived;
    Date due;  // when the labour (or the miscarriage) takes place
    PregnancyEnd end = PregnancyEnd::AtTerm;
    Legitimacy legitimacy = Legitimacy::Legitimate;

    [[nodiscard]] bool operator==(const Pregnancy&) const = default;
};

/// A labour that has come due (World::take_due_labours).
struct DueLabour {
    Date due;
    CharacterId mother;
    [[nodiscard]] bool operator==(const DueLabour&) const = default;
};

/// A character who has come of age (World::take_due_adulthoods).
struct DueAdulthood {
    Date due;  // the 16th birthday (or, for an entry taken late, the day it was due)
    CharacterId character;
    [[nodiscard]] bool operator==(const DueAdulthood&) const = default;
};

/// The 16th birthday of somebody born on `birth` (29 February counts as 28 February in common years).
[[nodiscard]] constexpr Date adulthood_date(Date birth) noexcept {
    return anniversary_in_year(birth, birth.year() + kComingOfAgeYears);
}

/// Stable numbers of the extended hash parts (ADR-0006 D7). Part `n` lives in `WorldHash::ext[n]`.
/// A part that has no content is 0 and is not mixed into `total`, so a world that does not use a
/// feature has the same `total` as before the feature existed.
enum class ExtPart : std::uint8_t {
    Mode = 0,          // world flags
    CharacterExt = 1,  // new character columns (living rows that differ from the defaults)
    Archive = 2,       // E7-T04: the dead (sum of the hashes of their rows, and their number)
    DynastyExt = 3,    // unity, succession law, branches
    Pregnancy = 4,     // E7-T12
    Chronicle = 5,     // E7-T16
    Opinion = 6,       // E7-T17
    Kinship = 7,       // E7-T03: spouses, marriage counters, former spouses, godparents
    Negotiation = 8,   // E8-T03: counters, negotiations and their outcome ring
    Betrothal = 9,     // E8-T03
    MarriageRecord = 10,
    PersonStatus = 11,
    Succession = 12,  // E8-T03: choices, grants and godparent cursor
    Regency = 13,
    Dispute = 14,
    MarriageRefusals = 15,  // E8, section 25: refusals evicted from the outcome ring
    Economy = 16,           // E9-T03 (numbers 16..23 are E9's): hash of the nine economy sub-hashes
    EventFlagsVars = 24,    // E11-T03 (numbers 24..31 are E11's): sections 49, 50
    EventTimersCooldowns = 25,
    EventChainsModifiers = 26,
    EventQueue = 27,
    EventHistoryJournal = 28,
    EventMeta = 29,       // the meta record without `events_hash`
    CourtMeta = 32,       // E10-T03 (numbers 32..39 are E10's, 38 is E7-T25's Feud): section 64
    CourtOffice = 33,     // section 65: offices and disgraces
    CourtVacancy = 34,    // section 66: vacancies and the decision ring
    CourtPetition = 35,   // section 67
    CourtServant = 36,    // section 68
    CourtFavor = 37,      // section 69
    Feud = 38,            // E7-T26 for house-relations-model.md (block 38..39 of E7): section 8
    CourtPortfolio = 39,  // sections 70 and 71: portfolios and the ring of orders
    Influence = 40,       // E10-T03 for influence-model.md (block 40..41): section 10
    Realm = 42,           // E12-T03 (numbers 42..49 are E12's, 49 reserved): section 72
    Suspicion = 43,       // section 73
    Throne = 44,          // section 74: claims and their support
    Plots = 45,           // section 75: plots and their members
    Denunciation = 46,    // section 76
    Stance = 47,          // section 77
    CoupLog = 48,         // section 78
    ArmyMeta = 50,        // E16-T03 (numbers 50..57 are E16's, 57 reserved): section 96
    Army = 51,            // section 97
    ArmyOrder = 52,       // section 98
    Fortress = 53,        // section 99
    Siege = 54,           // section 100
    Front = 55,           // section 101: the fronts and the contributions of the houses
    BattleLog = 56,       // section 102
    AiAgents = 58,        // E17-T03 (numbers 58..61 are E17's, 62 and 63 reserved): sections 104 and 105
    AiGoals = 59,         // sections 106 and 108: goals and cooldowns
    AiFrames = 60,        // section 107
    AiLog = 61,           // section 109
    Diplomacy = 62,       // E15-T03, combined hash of sections 112..118
    Religion = 63,        // E31-T03, combined hash of sections 120..123
    Game = 64,            // E30-T03 (64 is E30's, 65 reserved): hash of the sub-hashes of sections 84..87
    MarriageSearch = 66,  // E8, section 26: marriage search continuation by dynasty
};
/// The size of WorldHash::ext in memory only (no file stores the parts): raising it changes no format.
inline constexpr std::size_t kExtPartCount = 128;

/// Name of an extended part for diagnostics ("ext[7]" for numbers without a name).
[[nodiscard]] std::string ext_part_name(std::size_t number);

/// Hash of the whole state plus the parts it is built from (helps to locate a divergence).
struct WorldHash {
    std::uint64_t total = 0;
    std::uint64_t calendar = 0;
    std::uint64_t rng = 0;
    std::uint64_t dynasties = 0;
    std::uint64_t provinces = 0;
    std::uint64_t characters = 0;
    std::array<std::uint64_t, kExtPartCount> ext{};

    [[nodiscard]] bool operator==(const WorldHash&) const = default;
    /// Compares only `total` and the five fixed parts, i.e. the fields a replay checkpoint records.
    [[nodiscard]] bool same_recorded_parts(const WorldHash& other) const noexcept {
        return total == other.total && calendar == other.calendar && rng == other.rng &&
               dynasties == other.dynasties && provinces == other.provinces && characters == other.characters;
    }
};

/// The complete simulation state. Plain data, copyable: a copy IS a snapshot.
class World {
public:
    World(Date start, std::uint64_t seed);

    // ---- time and randomness ----
    [[nodiscard]] Date today() const noexcept { return calendar_.today(); }
    [[nodiscard]] const TickCalendar& calendar() const noexcept { return calendar_; }
    /// Starts the next simulation tick (called by the simulation loop only).
    TickEvents advance_day(bool process_start_date = false) noexcept {
        const auto events = calendar_.advance(process_start_date);
        if (!army_.wounds.empty())
            expire_commander_wounds();
        return events;
    }
    [[nodiscard]] core::RngStreams& rng() noexcept { return rng_; }
    [[nodiscard]] const core::RngStreams& rng() const noexcept { return rng_; }

    // ---- mode ----
    /// Switches to "dynasty mode" (ADR-0006 D1): character ids are never reused, the old destroy
    /// operation is forbidden and every living character has an entry in the life-event queue.
    /// Fails (false) only when the free list of character ids is not empty. Idempotent.
    bool enable_dynasty_mode();
    [[nodiscard]] bool dynasty_mode() const noexcept { return (flags_ & kWorldFlagDynastyMode) != 0; }
    [[nodiscard]] std::uint32_t world_flags() const noexcept { return flags_; }

    // ---- dynasties (never destroyed: an extinct dynasty keeps its record) ----
    DynastyId create_dynasty(core::StringId name);
    [[nodiscard]] bool exists(DynastyId id) const noexcept {
        return id.valid() && id.index() < dynasties_.size();
    }
    [[nodiscard]] const DynastyTable& dynasties() const noexcept { return dynasties_; }
    /// Head must be alive and a member of the dynasty (or invalid). Returns false otherwise.
    bool set_dynasty_head(DynastyId dynasty,
                          CharacterId head,
                          std::uint16_t param = 0,
                          CharacterId predecessor = {});
    /// Adds `delta` to honor, clamped to [kMinHonor, kMaxHonor].
    void add_honor(DynastyId dynasty, std::int32_t delta, StandingReason reason = kStandingReasonUnspecified);
    /// Sets the unity, clamped to 0..100.
    void set_dynasty_unity(DynastyId dynasty,
                           core::Fixed32 unity,
                           StandingReason reason = kStandingReasonUnspecified);
    void add_unity(DynastyId dynasty, core::Fixed32 delta, StandingReason reason);
    void add_prestige(DynastyId dynasty, core::Fixed32 delta, StandingReason reason);
    /// The last applied nonzero changes, oldest first, in dynasty mode.
    [[nodiscard]] std::span<const StandingChange> standing_changes(DynastyId dynasty) const;
    void set_dynasty_succession_law(DynastyId dynasty, SuccessionLaw law);

    // ---- branches (never destroyed) ----
    /// Creates a branch of an existing dynasty.
    BranchId create_branch(DynastyId dynasty, core::StringId name);
    [[nodiscard]] bool exists(BranchId id) const noexcept {
        return id.valid() && id.index() < branches_.size();
    }
    [[nodiscard]] const BranchTable& branches() const noexcept { return branches_; }

    // ---- provinces (never destroyed) ----
    /// With the economy on, `population` (thousands) is converted to persons (truncated) and put into
    /// the group of peasants; the cache is then refreshed from the groups (see enable_economy).
    ProvinceId create_province(core::StringId name, DynastyId owner, core::Fixed32 population);
    [[nodiscard]] bool exists(ProvinceId id) const noexcept {
        return id.valid() && id.index() < provinces_.size();
    }
    [[nodiscard]] const ProvinceTable& provinces() const noexcept { return provinces_; }
    /// `owner` may be invalid (unowned).
    void set_province_owner(ProvinceId province, DynastyId owner);
    [[nodiscard]] std::span<core::Fixed32> province_population_mut() noexcept {
        return provinces_.population;
    }

    // ---- characters ----
    /// Out-of-range values in `init` are clamped (skills, scales), unknown references are cleared
    /// (dynasty, branch, tutor) and traits are sorted; use cmd::CreatePerson to have them rejected
    /// instead. In dynasty mode a parent is kept only when it exists, has the matching sex and was
    /// born before the child; otherwise the reference is cleared. Returns an invalid id when the table
    /// is full (kMaxCharacterIds).
    CharacterId create_character(const CharacterInit& init);
    /// Reserves room for `extra` more character slots in every column, so that the next births do
    /// not reallocate each of the ~30 columns (a copied or loaded world has no spare capacity).
    /// Capacity only: no state, hash or save changes.
    void reserve_character_headroom(std::size_t extra);
    /// Removes the character from all indexes (and from the head slot of its dynasty). Only
    /// available outside dynasty mode: there the dead stay in the table (see die()).
    bool destroy_character(CharacterId id);
    /// Kills a living character and moves its row to the archive (E7-T04, ADR-0006 D3), in one step:
    ///   * the death date (today) and the cause are recorded;
    ///   * a marriage ends (end_marriage): the spouse is a widow(er), the dead one keeps the partner
    ///     in `ex_spouses`;
    ///   * the person leaves the member list of the dynasty and the list of the living and stops
    ///     being head of the dynasty (the successor is chosen by E7-T15, not here);
    ///   * the group S columns (health, skills, scales, traits, education, planned death) are reset
    ///     and the entries of the life-event queue are dropped;
    ///   * the slot becomes archived; the id is never handed out again.
    /// Identity, parents, children and marriages stay: they are facts of the family tree. Dynasty
    /// mode only. False (nothing changed) when the character is not alive, the cause is None or
    /// unknown, or the person is not born yet.
    bool die(CharacterId id, CauseOfDeath cause, bool track_unrecorded_widow = false);
    [[nodiscard]] bool is_alive(CharacterId id) const noexcept { return characters_.ids.is_alive(id); }
    /// True when the character is dead and its row sits in the archive (dynasty mode).
    [[nodiscard]] bool is_archived(CharacterId id) const noexcept {
        return id.valid() && id.index() < characters_.ids.capacity() &&
               characters_.ids.alive_flags()[id.index()] == 2;
    }
    /// True when the row of the character exists: it is alive or archived. In dynasty mode an id
    /// that exists never refers to anybody else later.
    [[nodiscard]] bool exists(CharacterId id) const noexcept {
        return id.valid() && id.index() < characters_.ids.capacity() &&
               characters_.ids.alive_flags()[id.index()] != 0;
    }
    /// The archived record of a dead character, copied by value; nullopt for anybody who is not in
    /// the archive (alive, unknown, or E1 mode).
    [[nodiscard]] std::optional<ArchivedPerson> archived_person(CharacterId id) const;

    /// Retained facts and notes, oldest first and in insertion order within a day.
    [[nodiscard]] std::span<const ChronicleEntry> chronicle(DynastyId dynasty) const;
    [[nodiscard]] std::vector<ChronicleEntry> query_chronicle(
        DynastyId dynasty, Date from, Date through, std::optional<ChronicleKind> kind = std::nullopt) const;
    bool record_chronicle_note(DynastyId dynasty, CharacterId a, CharacterId b, std::int32_t param);

    /// A directed change for two living dynasty-mode characters. Returns false for invalid endpoints.
    bool add_opinion(CharacterId from, CharacterId to, core::Fixed32 delta, OpinionReason reason);
    /// Actual delta admitted by the opinion bounds and sparse-table eviction, without mutation.
    [[nodiscard]] core::Fixed32
    preview_opinion_delta(CharacterId from, CharacterId to, core::Fixed32 delta) const;
    [[nodiscard]] std::vector<OpinionEntry>
    preview_opinion_changes(CharacterId holder, std::span<const OpinionChange> changes) const;
    [[nodiscard]] core::Fixed32 get_opinion(CharacterId from, CharacterId to) const;
    [[nodiscard]] std::span<const OpinionSource> opinion_sources(CharacterId from, CharacterId to) const;
    /// Stored rows, sorted by target. A dead target can remain here until this holder's monthly slot.
    [[nodiscard]] std::span<const OpinionEntry> opinions_from(CharacterId holder) const;
    /// Process this day's monthly slot and return the number of relations visited for WU accounting.
    std::size_t decay_opinions(Date date);

    // ---- feuds inside a house (E7-T26, house-relations-model.md section 3.2) ----
    // A pair is two different living members of the same house (dynasty mode). The writers below are the
    // only way to change the table; they keep R-1...R-5 and drop a row that became empty (FeudRow::empty).
    // die() and a change of house erase the rows of the person (R-8). The rules that call them are
    // E7-T28...E7-T31; the levels are derived from the opinions there.
    /// Read-only views and batched checks use the same session balance as commands. The simulation
    /// reinstalls it on load, so snapshots can carry it without extending the save format.
    [[nodiscard]] const CooperationRules& cooperation_rules() const noexcept { return cooperation_rules_; }
    void set_cooperation_rules(CooperationRules rules) noexcept { cooperation_rules_ = rules; }

    /// Two different living members of one house, dynasty mode.
    [[nodiscard]] bool feud_pair_ok(CharacterId a, CharacterId b) const;
    /// Every pair, ascending (lo, hi).
    [[nodiscard]] std::span<const FeudRow> feud_rows() const noexcept { return feuds_; }
    /// The row of the pair, given in either order; nullptr when the pair has none.
    [[nodiscard]] const FeudRow* feud_pair(CharacterId a, CharacterId b) const;
    /// Directed level of `holder` toward `target`; None without a row.
    [[nodiscard]] FeudLevel feud_level(CharacterId holder, CharacterId target) const;
    /// The larger of the two directed levels of the pair.
    [[nodiscard]] FeudLevel feud_effective_level(CharacterId a, CharacterId b) const;
    /// Sets the directed level (SetFeudLevel.apply, E7-T28), creating or dropping the row. When the effective
    /// level rises, `since` becomes `today`; `peak` keeps the highest effective level of the episode. A full
    /// table evicts its weakest row (lowest effective level, tie: the smallest pair) unless the new row
    /// would be the weakest itself. False (nothing changed) for an invalid pair or level, or such a refusal.
    bool set_feud_level(CharacterId holder, CharacterId target, FeudLevel level, Date today);
    /// Sets the end of the truce of the pair (kNoDate clears it). The date lies within 1700-01-01 and
    /// today + 5 years (R-5). False (nothing changed) for an invalid pair or date, or a full table.
    bool begin_truce(CharacterId a, CharacterId b, Date until);
    /// Sets the first day of the next mediation of the pair (kNoDate: allowed now). Same rules as
    /// begin_truce.
    bool set_mediation_ready(CharacterId a, CharacterId b, Date ready);
    /// Resets the episode peak after formal reconciliation. Both directed levels must be below Feud.
    bool reconcile_feud(CharacterId a, CharacterId b);
    /// Marks the pair for recomputation tomorrow (pass A, section 5.2), creating the row when needed.
    bool mark_feud_dirty(CharacterId a, CharacterId b);
    /// Clears the mark of mark_feud_dirty; the row goes when nothing else keeps it.
    bool clear_feud_dirty(CharacterId a, CharacterId b);
    /// Number of rows in the archive.
    [[nodiscard]] std::size_t archived_count() const noexcept { return characters_.ids.retired_count(); }
    /// True when another character can be created now.
    [[nodiscard]] bool can_create_character() const noexcept {
        return characters_.ids.capacity() < kMaxCharacterIds || !characters_.ids.free_list().empty();
    }
    [[nodiscard]] const CharacterTable& characters() const noexcept { return characters_; }
    void set_character_dynasty(CharacterId id, DynastyId dynasty);
    [[nodiscard]] std::span<core::Fixed32> character_health_mut() noexcept { return characters_.health; }

    // Setters of the columns of the living (E7-T02). Values are clamped to their bounds; a
    // character that is not alive is ignored.
    void set_character_name(CharacterId id, core::StringId name);
    void set_character_portrait(CharacterId id, std::uint16_t portrait);
    void set_character_legitimacy(CharacterId id, Legitimacy legitimacy);
    /// False when the branch does not exist or belongs to another dynasty than the character.
    bool set_character_branch(CharacterId id, BranchId branch);
    void set_character_skill(CharacterId id, Skill skill, core::Fixed32 value);
    void set_character_fertility(CharacterId id, core::Fixed32 value);
    void set_character_health(CharacterId id, core::Fixed32 value);
    void set_character_stress(CharacterId id, core::Fixed32 value);
    void set_character_piety(CharacterId id, core::Fixed32 value);
    void set_character_ambition(CharacterId id, core::Fixed32 value);
    void set_character_loyalty_head(CharacterId id, core::Fixed32 value);
    void set_character_loyalty_emperor(CharacterId id, core::Fixed32 value);
    /// Stores the traits sorted without gaps. False (nothing changed) when there are more than
    /// kTraitSlots non-zero entries or a trait appears twice.
    bool set_character_traits(CharacterId id, std::span<const std::uint16_t> traits);
    /// False (nothing changed) when the focus or level is out of range or the tutor is unknown.
    bool set_character_education(CharacterId id, const Education& education);
    /// `kNoDate` clears it. False (nothing changed) when the date lies outside
    /// [birth_date, birth_date + kMaxLifeSpanDays]. In dynasty mode this also schedules the event.
    bool set_character_planned_death(CharacterId id, Date date);

    // ---- kinship primitives (E7-T03; the rules of marriage belong to E8) ----
    // Dynasty mode only: outside it the ids of the dead are reused and a stored spouse would
    // silently point to a stranger. Both return false and change nothing when a precondition fails.
    /// Marries two living, unmarried characters. Fails when `a == b`, one of them is dead, already
    /// married or has used kMaxMarriages marriages, or they have been married to each other before.
    /// Sex, age, blood relationship and the Church's consent are rules for E8, not checked here.
    [[nodiscard]] bool can_marry(CharacterId a, CharacterId b) const;
    bool marry(CharacterId a, CharacterId b);
    /// Ends the marriage of a living, married character with a living spouse, for any reason
    /// (annulment, tonsure, widowhood: Die calls this for the deceased before it is archived). Both
    /// partners lose `spouse` and gain each other in `ex_spouses`.
    [[nodiscard]] bool can_end_marriage(CharacterId a) const;
    bool end_marriage(CharacterId a);
    /// Stores godparents. Both must exist, differ from the character and from each
    /// other, or be invalid. False (nothing changed) otherwise.
    bool set_character_godparents(CharacterId id, const std::array<CharacterId, kGodparentSlots>& godparents);

    // ---- economy (E9-T02, docs/dev/economy-model.md) ----
    // The economy tables are absent by default: a world that never calls enable_economy() behaves
    // exactly as before and check_invariants() requires every economy table to be empty. Once on,
    // they are part of the hash (ExtPart::Economy, 0 and outside `total` while the economy is off),
    // of the save file (sections 32..39, written only when the economy is on) and of a copy of the
    // World (snapshot).

    /// Switches the economy on: builds a default row for every dynasty and province that exists and
    /// from now on for every new one. Each province keeps its population: the persons go into the
    /// group of peasants (see create_province). With a valid `crown_dynasty` the crown's money is held
    /// on the account of that dynasty ("one treasury" mode of open question Q7); without it the crown
    /// has its own account (row 0). Idempotent for the same argument; false (nothing changed) when
    /// `crown_dynasty` does not exist, or when the economy is on already with another one.
    bool enable_economy(DynastyId crown_dynasty = DynastyId());
    [[nodiscard]] bool economy_present() const noexcept { return economy_.meta.present != 0; }
    [[nodiscard]] const economy::EconomyState& economy() const noexcept { return economy_; }
    [[nodiscard]] const economy::EconomyHooks& economy_hooks() const noexcept { return economy_hooks_; }
    void set_economy_hooks(economy::EconomyHooks hooks) noexcept { economy_hooks_ = std::move(hooks); }
    /// Writable views of the plain numeric columns for systems; empty spans without economy. Values
    /// are not clamped here, see economy::EconomyColumnsMut.
    [[nodiscard]] economy::EconomyColumnsMut economy_columns_mut() noexcept;
    /// The cache of the province modifiers (E9-T17, economy/modifiers.hpp): DERIVED data, not part of the
    /// save, the hash or any copy-comparison; empty (everything dirty) in a new or a loaded world. The
    /// mutators below mark it where its inputs change; the functions of modifiers.hpp read and refill it.
    [[nodiscard]] const economy::ModifierCache& modifier_cache() const noexcept { return modifier_cache_; }
    [[nodiscard]] economy::ModifierCache& modifier_cache_mut() noexcept { return modifier_cache_; }
    /// Marks the modifiers of one province / of every province dirty. For writers the World cannot see:
    /// the `tax_policy` / `recruit_policy` columns of a PROVINCE written through economy_columns_mut(), a
    /// change of the rules. No effect on the state or the hash.
    void invalidate_province_modifiers(ProvinceId province) noexcept;
    void invalidate_all_province_modifiers() noexcept;
    /// Hash of the rules the world was built with. Saved with the economy, but not hashed.
    void set_economy_rules_hash(std::uint64_t rules_hash) noexcept;
    /// The number of levels of the tax and of the recruit policy in the rules of this world (E9-T12):
    /// the range of SetTaxPolicy and SetRecruitPolicy. Call it where the rules are known (scenario
    /// builders; the invariant E-R1 checks it against the rules). Without it only the structural limit
    /// economy::kMaxPolicyLevels holds. False (nothing changed) without economy or for more levels
    /// than the limit.
    bool set_economy_policy_levels(std::uint8_t tax_levels, std::uint8_t recruit_levels) noexcept;
    /// The policy of a dynasty for all its provinces (E9-T12, the effect of SetTaxPolicy /
    /// SetRecruitPolicy). The level must be below the number of levels set by set_economy_policy_levels.
    /// False (nothing changed) for an unknown dynasty, a level out of range or without economy.
    bool set_dynasty_tax_policy(DynastyId dynasty, std::uint8_t level);
    bool set_dynasty_recruit_policy(DynastyId dynasty, std::uint8_t level);
    /// Removes up to `count` peasants, townsfolk and cossacks using economy::split_conscription.
    /// Returns the number removed; 0 without economy or for an unknown province. Does not require
    /// an owner or a manpower reserve, consume the recruit pool, or award manpower.
    std::uint32_t take_population(ProvinceId province, std::uint32_t count);
    /// Conscription (E9-T13, the effect of ConscriptRecruits): takes `count` people out of the recruit
    /// pool of a province, out of the peasants, cossacks and townsfolk (economy::split_conscription),
    /// and adds the same number to the manpower reserve of the owner dynasty (or the explicitly
    /// enabled E16 crown for a state province). Returns the number really
    /// conscripted: `count`, or less when the pool, the people of the recruit groups or the room in the
    /// reserve are fewer; 0 without economy, for an unknown province or one that no dynasty owns.
    std::uint32_t conscript_recruits(ProvinceId province, std::uint32_t count);
    /// Takes up to `count` people from the dynasty reserve and returns the number actually taken.
    std::uint32_t spend_manpower(DynastyId dynasty, std::uint32_t count) noexcept;
    /// Adds an imperial quota and returns its stable id, or no id if the terms cannot be recorded.
    [[nodiscard]] std::optional<std::uint32_t> set_quota(
        DynastyId dynasty, economy::QuotaKind kind, std::int64_t amount, Date period_start, Date deadline);
    /// Settles due quotas before the books rotate. Returns the payable kopecks refused by the ledger.
    economy::Kopecks settle_quotas(std::int32_t penalty_honor, Date month_start, bool track_court = false);
    /// The sub-hashes of the economy (economy::EconomyHashPart order); all 0 without economy. A
    /// diagnostic: `compute_hash().ext[ExtPart::Economy]` is the hash of these nine numbers.
    [[nodiscard]] std::array<std::uint64_t, economy::kEconomyHashPartCount> economy_hash_parts() const;

    /// Development of a province, clamped to 1..economy::kMaxDevelopment (GDD 03 section 8.3).
    void set_province_development(ProvinceId province, std::uint8_t development);
    /// Gives a province to the crown, the Church or nobody (any kind except Dynasty, which is set by
    /// set_province_owner together with the owner). The dynasty owner, if any, is dropped. Needs the
    /// economy; false (nothing changed) otherwise or for an unknown province or the kind Dynasty.
    bool set_province_owner_kind(ProvinceId province, economy::OwnerKind kind);
    /// Sets the number of people of a group and refreshes the population cache of the province. The
    /// total of the six groups is capped at economy::kMaxProvincePersons; returns the stored value
    /// (0 for an unknown province or group or without economy).
    std::uint32_t set_group_size(ProvinceId province, economy::Group group, std::uint32_t persons);
    /// People in the six groups of a province (0 without economy).
    [[nodiscard]] std::uint64_t population_persons(ProvinceId province) const noexcept;
    /// `ProvinceTable::population` := total persons / 1000 (the cache of section 3.1 of the spec).
    void refresh_population_cache(ProvinceId province) noexcept;
    /// The administrator must be alive or invalid. False (nothing changed) otherwise, for an
    /// unknown province or without economy. A character who dies or is destroyed is removed from
    /// every province (invariant E-P4). A province that changes hands (set_province_owner,
    /// set_province_owner_kind) loses its administrator unless he is of the house of the new dynasty owner.
    bool set_province_administrator(ProvinceId province, CharacterId administrator);
    /// Puts a building (0 = empty) into a slot of a province; false when the slot is not below
    /// `slots_total` or the province is unknown.
    bool set_slot_building(ProvinceId province, std::size_t slot, std::uint8_t building);
    /// Construction (E9-T16, economy-model sections 4.6 and 9 F15; the effects of StartConstruction,
    /// CancelConstruction and of the system `economy.construction`). The rules of WHO may build WHAT
    /// WHERE live in economy/construction.hpp; these three only keep the tables consistent.
    ///
    /// Starts building `building` (a type number, not 0) in the lowest slot below `slots_total` that
    /// holds no building and no other construction: puts an entry into the queue (kept in the order
    /// `(finish_date, seq)`, `finish_date = today + build_days`, `seq` from `next_construction_seq`),
    /// and posts `-cost_kop` to the account of `payer` as ONE posting of the code Construction. Returns
    /// the slot. nullopt (nothing changed) without economy, for an unknown province or payer, a zero
    /// `building`, `build_days < 1` or a cost outside 0...kMaxPostingKop, when no slot is free, or when
    /// the payer holds less than `cost_kop` (a balance in debt affords nothing that costs).
    std::optional<std::uint8_t> begin_construction(ProvinceId province,
                                                   std::uint8_t building,
                                                   DynastyId payer,
                                                   economy::Kopecks cost_kop,
                                                   std::int32_t build_days);
    /// Cancels the construction that occupies `slot` of a province: removes the entry, frees the slot
    /// and posts `refund_permille` of the paid cost (kopecks truncated toward zero) back to the payer
    /// as a positive posting of the code Construction. Returns the refund; nullopt (nothing changed)
    /// when there is no such entry, the permille is outside 0...1000 or without economy.
    std::optional<economy::Kopecks>
    abort_construction(ProvinceId province, std::uint8_t slot, std::int32_t refund_permille);
    /// Finishes every construction whose `finish_date` is not after today (they stand at the head of
    /// the queue): the building goes into its slot, the entry leaves the queue, and the incident log
    /// gets BuildingCompleted (province, payer, `param` = the type). Returns how many were finished;
    /// O(1) when the queue is empty or nothing is due.
    std::size_t finish_due_constructions();

    /// Issues a crown loan after checking the rules and the room on both ledger sides. The amount
    /// moves in full or nothing changes. Terms are fixed at issue; ids increase and are never reused.
    std::optional<std::uint32_t>
    take_loan(DynastyId borrower, economy::Kopecks amount_kop, const economy::LoanRules& rules);
    /// Repays principal from the borrower's treasury. Rejects a non-positive amount, overpayment,
    /// insufficient funds or an unrepresentable transfer. Full repayment removes the row stably.
    std::optional<economy::Kopecks>
    repay_loan(std::uint32_t loan_id, economy::Kopecks amount_kop, const economy::LoanRules& rules);
    /// Called by monthly settlement before rotating the ledger: posts one month's interest for
    /// loans issued before `month_start`, marks first overdue dates and refreshes bankruptcy flags.
    /// The caller must rotate the ledger afterwards; calling twice before rotation charges twice.
    economy::LoanSettlementReport settle_loans(const economy::LoanRules& rules, Date month_start);

    /// Row of an account in the account table: the crown is row 0 (or the row of the crown dynasty
    /// in the "one treasury" mode), dynasty `d` is row `1 + d`. nullopt without economy or for an
    /// unknown dynasty.
    [[nodiscard]] std::optional<std::size_t> resolve_account(economy::AccountRef account) const noexcept;
    /// Balance of an account in kopecks (0 for an account that does not exist).
    [[nodiscard]] economy::Kopecks treasury(economy::AccountRef account) const noexcept;
    /// Scenario bootstrap: sets both the opening balance and treasury of a fresh account without
    /// recording income. False (nothing changed) without economy, for an unknown account, after
    /// the first tick or month closure, for a nonzero account or any open posting, or when the
    /// amount is outside +-kMaxTreasuryKop. A newly founded player house can open its fresh
    /// account on the first external boundary. Existing money goes through post_money/transfer.
    bool set_initial_treasury(economy::AccountRef account, economy::Kopecks amount_kop);
    /// THE way to change money (economy-model section 5): adds `amount_kop` to the balance of the
    /// account and to its line `code` of the open month, both by the same applied amount, so that
    /// `treasury == opening + sum(lines)` holds (E-M1). Income is positive. A posting beyond
    /// +-kMaxPostingKop, or one that would take the balance beyond +-kMaxTreasuryKop or a line
    /// beyond +-kMaxLedgerLineKop, saturates; returns the amount really applied. Zero (nothing
    /// changes) for an unissued code, a code of a transfer pair (those go through transfer()), a
    /// missing account or without economy.
    economy::Kopecks
    post_money(economy::AccountRef account, economy::LedgerCode code, economy::Kopecks amount_kop);
    /// Pure equivalent of post_money's applied amount, including account and ledger saturation.
    /// With chunks enabled, previews a sequence of same-direction postings on that line.
    [[nodiscard]] economy::Kopecks preview_money_posting(economy::AccountRef account,
                                                         economy::LedgerCode code,
                                                         economy::Kopecks amount_kop,
                                                         bool chunks = false) const noexcept;
    /// THE way to move money between two accounts: `amount_kop` (> 0) leaves `from` under `out_code`
    /// and enters `to` under `in_code`; the pair must be one of economy::kLedgerPairs. If either side
    /// would saturate, the smaller amount moves on both sides, so the pair sums to zero (E-M3).
    /// Returns the amount moved; 0 for a non-positive amount, an unknown pair or account.
    economy::Kopecks transfer(economy::AccountRef from,
                              economy::AccountRef to,
                              economy::LedgerCode out_code,
                              economy::LedgerCode in_code,
                              economy::Kopecks amount_kop);
    /// Moves an amount larger than a single posting, stopping if either side saturates.
    economy::Kopecks transfer_in_chunks(economy::AccountRef from,
                                        economy::AccountRef to,
                                        economy::LedgerCode out_code,
                                        economy::LedgerCode in_code,
                                        economy::Kopecks amount_kop);
    /// Closes the open month of every account (economy-model section 6.3, step 3): the open lines
    /// move to the front of the 12-month ring (the oldest month drops out), `opening := treasury`,
    /// the open lines restart at zero and `open_month_start := new_month_start`. The new start must
    /// be the first day of a month after the current one. False (nothing changed) otherwise.
    bool close_ledger_month(Date new_month_start);
    /// Appends to the incident log (a ring of economy::kIncidentLogSize entries) and returns the
    /// sequence number. `province` and `dynasty` are cleared when they do not exist. nullopt without
    /// economy, for a kind outside 1..economy::kMaxIncidentKind or if the sequence is exhausted.
    std::optional<std::uint32_t>
    log_incident(economy::IncidentKind kind, ProvinceId province, DynastyId dynasty, std::int32_t param);

    // ---- indexes (maintained incrementally, deterministic order) ----
    [[nodiscard]] std::span<const CharacterId> members_of(DynastyId dynasty) const noexcept;
    /// True for an existing dynasty in dynasty mode with no living members.
    [[nodiscard]] bool dynasty_extinct(DynastyId dynasty) const noexcept;
    [[nodiscard]] std::span<const ProvinceId> provinces_of(DynastyId dynasty) const noexcept;
    /// Ids of all living characters in strictly ascending order.
    [[nodiscard]] std::span<const CharacterId> living() const noexcept { return living_; }
    /// The life-event queue (ADR-0006 D4): a derived index over birth and planned-death dates,
    /// empty outside dynasty mode. Not saved and not hashed; rebuilt on load.
    [[nodiscard]] const ScheduledQueue<LifeEvent>& life_queue() const noexcept { return life_queue_; }

    // ---- family tables (E8-T02; rules, systems and persistence follow in E8) ----
    [[nodiscard]] const family::State& family() const noexcept { return family_; }
    /// Pure storage availability, including monotone-id exhaustion (the outcome ring evicts).
    [[nodiscard]] bool has_family_negotiation_capacity(std::size_t reserved = 0) const;
    [[nodiscard]] bool has_family_betrothal_capacity() const;
    [[nodiscard]] bool has_family_marriage_capacity() const;
    [[nodiscard]] bool has_family_outcome_capacity() const;
    /// The latest refusals may be in the history ring or in the separate cooldown tables.
    [[nodiscard]] bool
    family_recently_refused(DynastyId initiator, DynastyId responder, std::int32_t cooldown_days) const;
    [[nodiscard]] bool
    family_recently_refused(CharacterId a, CharacterId b, std::int32_t cooldown_days) const;
    /// The same structural predicate used by creation, without writing a row or allocating an id.
    [[nodiscard]] bool can_create_family_negotiation(const family::Negotiation& row) const;
    /// A response may replace only its own negotiation; all other engagements still block it.
    [[nodiscard]] bool can_create_family_betrothal(const family::Betrothal& row,
                                                   family::NegotiationId replacing_negotiation = 0) const;
    /// Creation assigns the next monotone id; the supplied id must be zero. Rejected mutations
    /// leave every family row and counter unchanged. These operations apply structural checks only.
    [[nodiscard]] std::optional<family::NegotiationId> create_family_negotiation(family::Negotiation row);
    bool update_family_negotiation(family::NegotiationId id, const family::Negotiation& row);
    bool close_family_negotiation(family::NegotiationId id);
    [[nodiscard]] std::optional<family::BetrothalId> create_family_betrothal(family::Betrothal row);
    /// Atomically changes the active engagement from the named negotiation into a betrothal.
    [[nodiscard]] std::optional<family::BetrothalId>
    accept_family_negotiation(family::NegotiationId negotiation, family::Betrothal row);
    bool update_family_betrothal(family::BetrothalId id, const family::Betrothal& row);
    bool close_family_betrothal(family::BetrothalId id);
    /// Removes an engagement and writes the shared break note to both original houses.
    bool break_family_betrothal(family::BetrothalId id, family::BetrothalBreakReason reason);
    /// An Active record describes an existing World::marry pair; this does not marry the people.
    [[nodiscard]] std::optional<family::MarriageId> create_family_marriage(family::Marriage row);
    bool update_family_marriage(family::MarriageId id, const family::Marriage& row);
    [[nodiscard]] std::optional<family::OutcomeSequence>
    append_family_outcome(family::NegotiationOutcome row);
    bool set_family_status(const family::PersonStatus& row);
    bool clear_family_status(CharacterId character);
    [[nodiscard]] bool is_tonsured(CharacterId character) const;
    /// Cancels pending proposals and betrothals after a permanent eligibility change.
    void cancel_family_engagements(CharacterId character, std::uint16_t reason);
    bool set_family_succession(const family::SuccessionState& row);
    bool clear_family_succession(DynastyId dynasty);
    [[nodiscard]] bool can_set_family_regency(const family::Regency& row) const;
    bool set_family_regency(const family::Regency& row);
    bool clear_family_regency(DynastyId dynasty);
    [[nodiscard]] bool can_open_family_dispute(const family::Dispute& row) const;
    bool set_family_dispute(const family::Dispute& row);
    bool clear_family_dispute(DynastyId dynasty);
    /// With economy enabled, the holder must already be the province administrator.
    bool set_family_land_grant(const family::LandGrant& row);
    bool clear_family_land_grant(ProvinceId province);
    void revoke_family_land_grants(CharacterId holder);
    bool set_family_godparent_cursor(std::uint32_t cursor);
    /// The last checked position, independent of the current membership and eligibility of either person.
    [[nodiscard]] const family::MarriageSearchCursor*
    marriage_search_cursor(DynastyId dynasty) const noexcept;
    bool set_marriage_search_cursor(DynastyId dynasty, family::MarriageSearchCursor cursor);
    bool clear_marriage_search_cursor(DynastyId dynasty);
    [[nodiscard]] const family::Negotiation* find_family_negotiation(family::NegotiationId id) const;
    [[nodiscard]] const family::Betrothal* find_family_betrothal(family::BetrothalId id) const;
    [[nodiscard]] const family::Marriage* find_family_marriage(family::MarriageId id) const;
    [[nodiscard]] const family::NegotiationOutcome* find_family_outcome(family::OutcomeSequence seq) const;
    [[nodiscard]] const family::PersonStatus* family_status(CharacterId character) const;
    [[nodiscard]] const family::SuccessionState* family_succession(DynastyId dynasty) const;
    [[nodiscard]] const family::Regency* family_regency(DynastyId dynasty) const;
    [[nodiscard]] const family::Dispute* family_dispute(DynastyId dynasty) const;
    [[nodiscard]] const family::LandGrant* family_land_grant(ProvinceId province) const;
    [[nodiscard]] const family::Negotiation* family_negotiation_of(CharacterId character) const;
    [[nodiscard]] const family::Betrothal* family_betrothal_of(CharacterId character) const;
    [[nodiscard]] const family::Marriage* family_marriage_of(CharacterId character) const;
    /// Computed indexes: 0 none, 1 negotiation, 2 betrothal. No mutable derived family state.
    [[nodiscard]] std::uint8_t engagement_of(CharacterId character) const;
    /// The first living adult in the saved order, otherwise the first living minor (#491).
    /// No final title is assigned.
    [[nodiscard]] CharacterId family_caretaker(DynastyId dynasty) const;

    // ---- event engine tables (E11-T02; the dispatcher, the queue rules and persistence follow in E11) ----
    // Storage only. Every writer checks structure (known scope, nonzero key, bounds, sane dates), returns
    // false or nullopt and changes nothing when it refuses; a full table refuses a new row (the caller
    // records HistoryOutcome::StateFull). Reads are the interface the event machine host uses over the
    // tables.
    [[nodiscard]] const events::State& event_state() const noexcept { return events_; }
    /// A scope the tables may name: a living character, an existing dynasty or province, or the realm
    /// (id 0). Other kinds are reserved (event-engine.md section 5).
    [[nodiscard]] bool event_scope_valid(events::Scope scope) const noexcept;
    /// Replaces the meta record. Counters never decrease, players are distinct existing dynasties.
    bool set_event_meta(const events::Meta& meta);
    // Flags and modifiers: present through their last day `expires` (kNoDate: unlimited).
    bool set_event_flag(events::Scope scope, events::EventKey key, Date expires = kNoDate);
    bool clear_event_flag(events::Scope scope, events::EventKey key);
    [[nodiscard]] const events::Flag* find_event_flag(events::Scope scope, events::EventKey key) const;
    [[nodiscard]] bool has_event_flag(events::Scope scope, events::EventKey key) const;
    bool set_event_modifier(const events::Modifier& row);
    bool clear_event_modifier(events::Scope scope, events::EventKey key);
    [[nodiscard]] const events::Modifier* find_event_modifier(events::Scope scope,
                                                              events::EventKey key) const;
    [[nodiscard]] bool has_event_modifier(events::Scope scope, events::EventKey key) const;
    // Variables: an absent variable reads as 0.
    bool set_event_var(events::Scope scope, events::EventKey key, core::Fixed64 value);
    bool clear_event_var(events::Scope scope, events::EventKey key);
    [[nodiscard]] const events::Var* find_event_var(events::Scope scope, events::EventKey key) const;
    [[nodiscard]] core::Fixed64 event_var(events::Scope scope, events::EventKey key) const;
    // Cooldowns: `until` is the first free day (events::kForever: once).
    bool set_event_cooldown(const events::Cooldown& row);
    bool clear_event_cooldown(events::Scope scope, events::EventKey key);
    [[nodiscard]] const events::Cooldown* find_event_cooldown(events::Scope scope,
                                                              events::EventKey key) const;
    [[nodiscard]] bool event_on_cooldown(events::Scope scope, events::EventKey key) const;
    // Chains.
    bool set_event_chain(const events::Chain& row);
    bool clear_event_chain(events::Scope scope, events::EventKey key);
    [[nodiscard]] const events::Chain* find_event_chain(events::Scope scope, events::EventKey key) const;
    // Timers: `seq` is assigned here; the table stays ordered by (due, seq).
    [[nodiscard]] std::optional<std::uint32_t> add_event_timer(events::Timer row);
    bool cancel_event_timer(std::uint32_t seq);
    [[nodiscard]] const events::Timer* find_event_timer(std::uint32_t seq) const;
    // The queue of the player: `instance` is assigned here. The root scope of a row may be a dead
    // character (the on_death event), the saved scopes may be dead (archive references).
    [[nodiscard]] std::optional<events::InstanceId> enqueue_event_instance(events::Instance row);
    bool update_event_instance(const events::Instance& row);
    bool remove_event_instance(events::InstanceId instance);
    [[nodiscard]] const events::Instance* find_event_instance(events::InstanceId instance) const;
    // Rings: `seq` is assigned here; a full ring drops its oldest entry.
    [[nodiscard]] std::optional<std::uint32_t> append_event_history(events::HistoryEntry entry);
    /// Accepts a notification and assigns a sequence even if the full ring holds higher priorities.
    [[nodiscard]] std::optional<std::uint32_t> append_event_journal(events::JournalEntry entry);
    /// Replaces the journal entry with the same seq and recipient (the grouping of notifications, E11-T12).
    bool update_event_journal(const events::JournalEntry& entry);
    /// Marks this recipient's retained notifications through the given sequence as read.
    void acknowledge_event_journal(DynastyId recipient, std::uint32_t up_to_seq);
    /// Removes every row that names `scope` (flags, variables, cooldowns, chains, modifiers, timers);
    /// with `cancel_instances` also the Pending and Deferred queue rows rooted there, each leaving a
    /// HistoryOutcome::Cancelled entry. A Chosen row is never removed (it is applied first). Returns
    /// the number of rows removed. Used by the clean-up at the end of a tick after a death or an
    /// extinction (section 9.5); a destroyed character (outside dynasty mode) is cleaned by World itself.
    std::size_t clear_event_scope(events::Scope scope, bool cancel_instances = true);
    /// How many table rows name `scope` (derived index; the queue counts by its root scope).
    [[nodiscard]] std::uint32_t event_rows_of(events::Scope scope) const noexcept {
        return event_scope_rows_.count(scope);
    }
    /// Rebuilds the derived per-scope counters from the tables (used after a load).
    void rebuild_event_indexes();

    // ---- court tables (E10-T02, docs/dev/court-model.md sections 4 and 20.4; persistence: E10-T03) ----
    // Storage only, dynasty mode only. Every writer checks structure (bounds, known enumerations, sane
    // dates, existing references, unique keys) and returns false or nullopt with nothing changed when it
    // refuses; ids come from the counters of court::Meta and are never reused. Rules (eligibility, seats,
    // limits of the data) are checked by the commands of E10-T05 and later and by check_court_invariants.
    // A death or an extinction changes nothing here: the court systems react to the state (D10).
    [[nodiscard]] const court::State& court() const noexcept { return court_; }
    /// Adds a held seat; `row.id` is ignored. The holder must be alive and a member of a dynasty, the
    /// seat free (no office and no vacancy), the holder below court::kMaxOfficesPerHolder seats; with
    /// kOfficeProvinceSeat the locus must be an existing province.
    [[nodiscard]] std::optional<court::OfficeId> add_court_office(court::Office row);
    bool remove_court_office(court::OfficeId id);
    [[nodiscard]] const court::Office* find_court_office(court::OfficeId id) const;
    [[nodiscard]] const court::Office* court_office_at(court::OfficeTypeId type, std::uint32_t locus) const;
    /// Ordered view of the occupied seats of one type. Invalidated by the next office mutation.
    [[nodiscard]] std::span<const court::IndexedSeat> court_seats_of_type(court::OfficeTypeId type) const;
    /// The seats a character holds, ascending id.
    [[nodiscard]] std::vector<court::OfficeId> court_offices_of(CharacterId holder) const;
    /// The seats of regional types located in a province, ascending id.
    [[nodiscard]] std::vector<court::OfficeId> court_offices_in(ProvinceId province) const;
    /// Puts a character in disgrace (replaces his row): alive, `until` after today, a known reason.
    bool set_court_disgrace(const court::Disgrace& row);
    bool clear_court_disgrace(CharacterId character);
    [[nodiscard]] const court::Disgrace* court_disgrace(CharacterId character) const;
    /// Opens a vacancy; `row.id` is ignored. The seat must have no office and no vacancy.
    [[nodiscard]] std::optional<court::VacancyId> add_court_vacancy(court::Vacancy row);
    /// Replaces an existing vacancy of the same id and seat (a postponement moves `decide_by`).
    bool update_court_vacancy(const court::Vacancy& row);
    /// Refuses while a petition names the vacancy (petitions are resolved first).
    bool remove_court_vacancy(court::VacancyId id);
    [[nodiscard]] const court::Vacancy* find_court_vacancy(court::VacancyId id) const;
    [[nodiscard]] const court::Vacancy* court_vacancy_at(court::OfficeTypeId type, std::uint32_t locus) const;
    /// Appends an outcome to the ring of decisions; `row.seq` is assigned. `n` <= 4, unused contenders
    /// default, the terms of every contender sum to its score.
    [[nodiscard]] std::optional<court::DecisionSeq> append_court_decision(court::Decision row);
    /// Adds a petition; `row.id` is ignored. The vacancy exists, the candidate is a living member of the
    /// petitioner, no second petition of the dynasty for the vacancy and no second petition for the
    /// candidate there, at most court::kMaxPetitionsPerDynasty per dynasty.
    [[nodiscard]] std::optional<court::PetitionId> add_court_petition(court::Petition row);
    bool remove_court_petition(court::PetitionId id);
    [[nodiscard]] const court::Petition* find_court_petition(court::PetitionId id) const;
    /// Hires a servant; `row.id` is ignored. The dynasty exists, role 1...4, skill <= 20, loyalty <= 100.
    [[nodiscard]] std::optional<court::ServantId> add_court_servant(court::Servant row);
    /// Replaces the columns of an existing servant (same id) under the same checks.
    bool update_court_servant(const court::Servant& row);
    bool remove_court_servant(court::ServantId id);
    [[nodiscard]] std::optional<court::Servant> find_court_servant(court::ServantId id) const;
    /// Servants of a dynasty in a role, ascending id.
    [[nodiscard]] std::vector<court::ServantId> court_servants_of(DynastyId dynasty,
                                                                  court::ServantRole role) const;
    [[nodiscard]] std::size_t court_servant_count(DynastyId dynasty) const;
    /// Writes the favor row of a dynasty; a row equal to the defaults is removed. Favor 0...10,000,
    /// party 0...3, pressure band 0...3, `gift_month` >= -1, `gift_points_x100` >= 0.
    bool set_court_favor(const court::Favor& row);
    /// The stored row, nullptr when the dynasty has the defaults.
    [[nodiscard]] const court::Favor* court_favor_row(DynastyId dynasty) const;
    /// A writable copy, including the house id even when there is no stored row yet.
    [[nodiscard]] court::Favor court_favor_or_default(DynastyId dynasty) const;
    /// Favor of a dynasty: 10,000 for the crown dynasty of the economy, the row, or kDefaultFavorX100.
    [[nodiscard]] std::int32_t court_favor_x100(DynastyId dynasty) const;
    /// The seed of the servant market for `month` (>= -1).
    bool set_court_market(std::int32_t month, std::uint64_t seed);
    /// Writes the portfolio of a seat (inserts or replaces).
    bool set_court_portfolio(const court::Portfolio& row);
    bool remove_court_portfolio(court::OfficeTypeId type, std::uint32_t locus);
    [[nodiscard]] const court::Portfolio* find_court_portfolio(court::OfficeTypeId type,
                                                               std::uint32_t locus) const;
    /// Appends an issued order to the ring; `row.seq` is assigned from court::Meta::next_order_seq.
    [[nodiscard]] std::optional<std::uint32_t> append_court_order(court::PortfolioOrder row);
    /// Rebuilds the derived court indexes from the tables (used after a load).
    void rebuild_court_indexes();

    // ---- influence (declared by E10-T02, docs/dev/influence-model.md section 4) ----
    [[nodiscard]] const InfluenceState& influence_state() const noexcept { return influence_; }
    /// Balance of a dynasty in hundredths of a point; 0 without a row.
    [[nodiscard]] std::int32_t influence_x100(DynastyId dynasty) const;
    /// Changes the balance by `delta_x100` clamped to 0...kMaxInfluenceX100 and returns the applied
    /// change; every reason but Monthly leaves a log entry when the change is not zero. nullopt (nothing
    /// changed) outside dynasty mode, for an unknown dynasty or reason.
    std::optional<std::int32_t>
    add_influence(DynastyId dynasty, std::int32_t delta_x100, InfluenceReason reason);

    // ---- throne crisis tables (E12-T02, docs/dev/throne-crisis-model.md section 4; saved by E12-T03) ----
    // Storage only, dynasty mode only, and the tables only while Realm::enabled. Every writer checks
    // structure (bounds, known enumerations, sane dates, existing references, unique keys) and returns
    // false or nullopt with nothing changed when it refuses; ids come from the counters of the Realm and
    // are never reused. Rules (bounds of the balance, the stability formula) are checked by the commands
    // of E12-T05 and later and by check_crisis_invariants. A death or an extinction changes nothing here:
    // the system crisis.holders reacts to the state (section 6.3); a dead reference is allowed for a day.
    [[nodiscard]] const crisis::State& crisis() const noexcept { return crisis_; }
    /// Session metadata for save headers, like the economy hooks. Never a state or replay hash part.
    void set_crisis_rules_hash(std::uint64_t value) noexcept { crisis_rules_hash_ = value; }
    [[nodiscard]] std::uint64_t crisis_rules_hash() const noexcept {
        return crisis_.realm.enabled ? crisis_rules_hash_ : 0;
    }
    /// Writes the Realm row except its id counters, which World keeps. Enabling needs an existing throne
    /// and line house and either a living emperor of the throne house or an interregnum in phase 3.
    /// Disabling (enabled = 0) needs every other field default and every table empty, and resets the
    /// counters: the world is then the world without a crisis.
    [[nodiscard]] bool can_set_crisis_realm(const crisis::Realm& row) const;
    bool set_crisis_realm(const crisis::Realm& row);
    /// Whether the living emperor is protected from annual mortality rolls on this date.
    [[nodiscard]] bool mortality_shielded(CharacterId id, Date date) const noexcept;
    /// Writes the suspicion of a dynasty; a row with value 0 and band 0 is removed.
    bool set_crisis_suspicion(const crisis::Suspicion& row);
    [[nodiscard]] const crisis::Suspicion* crisis_suspicion_row(DynastyId dynasty) const;
    /// Suspicion of a dynasty in hundredths of a point; 0 without a row.
    [[nodiscard]] std::int32_t crisis_suspicion_x100(DynastyId dynasty) const;
    /// Inserts or replaces the claim of a living claimant (keyed by the claimant).
    bool set_crisis_claim(const crisis::Claim& row);
    bool remove_crisis_claim(CharacterId claimant);
    [[nodiscard]] const crisis::Claim* find_crisis_claim(CharacterId claimant) const;
    /// Claimants of a house, ascending id.
    [[nodiscard]] std::vector<CharacterId> crisis_claims_of(DynastyId house) const;
    /// Inserts or replaces the one support row of a house.
    /// A living nominee may receive support before pressing a claim by force.
    bool set_crisis_claim_support(const crisis::ClaimSupport& row, bool allow_nominee = false);
    bool remove_crisis_claim_support(DynastyId house);
    [[nodiscard]] const crisis::ClaimSupport* find_crisis_claim_support(DynastyId house) const;
    /// Starts a plot; `row.id` is ignored. The organizer is a living member of `row.organizer` outside any
    /// plot, the house organizes no other plot; the plot starts Forming without a decision. The organizer
    /// becomes the first member (role Organizer, joined on `row.created`, no contributions).
    [[nodiscard]] std::optional<crisis::PlotId> add_crisis_plot(crisis::Plot row);
    /// Replaces a plot of the same id; kind, organizer, organizer_char and created do not change.
    bool update_crisis_plot(const crisis::Plot& row);
    /// Ends a plot: the row and all its members leave the tables.
    bool remove_crisis_plot(crisis::PlotId id);
    [[nodiscard]] const crisis::Plot* find_crisis_plot(crisis::PlotId id) const;
    /// Adds a member (role Member): a living member of `row.dynasty` outside any plot, below the bounds.
    bool add_crisis_plot_member(const crisis::PlotMember& row);
    /// Replaces the contributions of an existing member (the other fields do not change).
    bool update_crisis_plot_member(const crisis::PlotMember& row);
    /// Removes a member; the organizer leaves only with the plot (remove_crisis_plot).
    bool remove_crisis_plot_member(crisis::PlotId plot, CharacterId character);
    [[nodiscard]] const crisis::PlotMember* find_crisis_plot_member(crisis::PlotId plot,
                                                                    CharacterId character) const;
    /// Members of a plot, ascending character id.
    [[nodiscard]] std::span<const crisis::PlotMember> crisis_plot_members(crisis::PlotId plot) const;
    /// The plot a character belongs to; 0 when none.
    [[nodiscard]] crisis::PlotId crisis_plot_of(CharacterId character) const;
    /// Files a denunciation; `row.id` is ignored. Two distinct existing houses, no unresolved one of the
    /// same pair, `resolve_on >= filed`, the plot 0 or an id handed out before.
    [[nodiscard]] bool can_add_crisis_denunciation(const crisis::Denunciation& row) const;
    [[nodiscard]] std::optional<crisis::DenunciationId> add_crisis_denunciation(crisis::Denunciation row);
    bool remove_crisis_denunciation(crisis::DenunciationId id);
    [[nodiscard]] const crisis::Denunciation* find_crisis_denunciation(crisis::DenunciationId id) const;
    /// Inserts or replaces the stance of a house (Loyalist, Opportunist or Plotter in M1).
    bool set_crisis_stance(const crisis::StanceRow& row);
    bool remove_crisis_stance(DynastyId dynasty);
    [[nodiscard]] const crisis::StanceRow* find_crisis_stance(DynastyId dynasty) const;
    /// Appends an outcome to the ring; `row.seq` is assigned. At most one entry per plot.
    [[nodiscard]] std::optional<crisis::CoupLogSeq> append_crisis_coup_log(crisis::CoupLogEntry row);
    /// Rebuilds the derived crisis indexes from the tables (used after a load).
    void rebuild_crisis_indexes();

    // ---- game start and goals (E30-T02, docs/dev/game-start-model.md section 6; saved by E30-T03) -------
    // Storage only, dynasty mode only. A world without a game (present == 0) is the observer: the state is
    // the default one and nothing is saved or hashed. Every writer checks structure (bounds, known
    // enumerations, sane dates, existing references, unique keys, the allowed transitions of the status)
    // and returns false (nothing changed) when it refuses; the rules of the goals, the score and the end
    // of the game belong to the commands and systems of E30-T09 and later. A game exists for good: no
    // writer removes it, and a Lost game (the dynasty died out) takes no more changes but the summary flag.
    [[nodiscard]] const game::State& game() const noexcept { return game_; }
    /// Starts the game: the one GameSetup (`row.present` 1, status Running, the player an existing living
    /// dynasty, no end, the lock of the goal change counting from the start, next_decision_seq 1) and the
    /// primary goal (state Active, chosen on the start date, no progress). Refused when a game exists.
    bool create_game(const game::Setup& row, game::Goal primary);
    /// Ends the game: Won (reason GoalReached, from Running), TimeUp (reason TimeUp, from Running or Won) or
    /// Lost (reason Extinction, from any status, the dynasty of the player has died out). `date` is not
    /// after today and not before the start or the previous end. Won sets kGameWasWon and won_date.
    bool end_game(game::GameStatus status, game::EndReason reason, Date date);
    /// Running, Won or TimeUp -> Sandbox; the primary goal must be the Active sandbox goal. The end and the
    /// win stay as they were. Sandbox only ends with Lost.
    bool enter_sandbox();
    /// Sets or clears kGameSummaryShown.
    bool set_game_summary_shown(bool shown);
    /// Inserts or replaces the goal of `row.slot`. Not after Lost; the sandbox goal only in the primary
    /// slot (and the primary slot of a Sandbox game holds only it); the other slot may not hold the same
    /// Active goal; hold_since and streak only for the goals that use them.
    bool set_goal(const game::GoalRow& row);
    [[nodiscard]] const game::GoalRow* find_goal(std::uint8_t slot) const noexcept;
    /// Records a change of the goal: the lock counts from `when` (not before the previous one, not after
    /// today); `paid` adds one to goal_changes (the multiplier of the score).
    bool note_goal_change(Date when, bool paid);
    /// Appends a key decision; `row.seq` is ignored (next_decision_seq is used and only then raised). A full
    /// ring gives its place to the lightest decision, the oldest among equals; a row lighter than all of
    /// them is dropped (section 12.1). Rows come in the order of time; "after" is filled later.
    [[nodiscard]] game::DecisionAppend append_key_decision(game::KeyDecision row);
    /// A receipt for an already accepted order can arrive after the day's extinction via E11.
    /// This does not reopen the journal for a new direct append or a later date.
    [[nodiscard]] bool accepts_decision_receipt(Date date) const noexcept;
    [[nodiscard]] game::DecisionAppend commit_decision_receipt(game::KeyDecision row);
    /// Fills the "after" snapshot of a decision once (not before its after_due).
    bool complete_key_decision(std::uint32_t seq, const game::DecisionSnapshot& after);
    [[nodiscard]] const game::KeyDecision* find_key_decision(std::uint32_t seq) const noexcept;
    /// Inserts or replaces the score of a dynasty on 1 January of a year (from the start year to the
    /// current one); a new row is refused when kMaxScoreRows are stored.
    bool set_score_snapshot(const game::ScoreRow& row);
    [[nodiscard]] const game::ScoreRow* find_score_snapshot(std::int16_t year,
                                                            DynastyId dynasty) const noexcept;

    // ---- armies and war (E16-T02, docs/dev/army-model.md sections 4 and 13; saved by E16-T03)
    // ---------- Storage only, dynasty mode only, after enable_army. A world whose armies are not enabled has
    // the default state and nothing is saved or hashed. Every writer checks structure (bounds, known
    // enumerations, sane dates, existing references, unique keys, one army per commander, the army that
    // leads a siege stays in its province) and returns false or nullopt (nothing changed) when it refuses;
    // the balance (sizes, per-owner limits, money, who may order) belongs to the commands of E16-T06 and
    // later and to check_army_invariants(world, rules). Rows are kept in ascending key order: every walk
    // over them is deterministic.
    [[nodiscard]] const army::State& army() const noexcept { return army_; }
    [[nodiscard]] const army::Indexes& army_index() const noexcept { return army_index_; }
    /// Enables the armies (the scenario, once): `capital` is invalid or an existing province.
    bool enable_army(ProvinceId capital);
    [[nodiscard]] bool army_enabled() const noexcept { return army_.meta.enabled != 0; }
    /// Session metadata for save headers; never saved in the state or included in replay hashes.
    void set_army_rules_hash(std::uint64_t value) noexcept { army_rules_hash_ = value; }
    [[nodiscard]] std::uint64_t army_rules_hash() const noexcept {
        return army_enabled() ? army_rules_hash_ : 0;
    }
    /// Adds an army; `row.id` is ignored (next_army_id is used and only then raised). Refused when
    /// army::kMaxArmies stand, for an empty or oversized composition, a commander who leads another army
    /// or a bad shape (army_problem).
    [[nodiscard]] std::optional<army::ArmyId> create_army(army::Army row);
    /// Replaces an army of the same id; owner, tag, home and raised_on do not change. An army that leads a
    /// siege stays in the province of the siege.
    bool update_army(const army::Army& row);
    /// Removes an army and its orders. Refused while it leads a siege (end or hand over the siege first).
    bool remove_army(army::ArmyId id);
    [[nodiscard]] const army::Army* find_army(army::ArmyId id) const;
    /// Puts an army into `province` (arrival, the scenario): InProvince, no edge, no front.
    bool move_army(army::ArmyId id, ProvinceId province);
    /// Sends an army that stands in a province onto the edge towards `to`, arriving on `arrive_on`.
    bool march_army(army::ArmyId id, ProvinceId to, Date arrive_on);
    /// Merges `from` into `into`: the same side and tag, both standing in the same province. Compositions
    /// add up (not above army::kMaxArmySize); quality, experience, morale and supply become the averages
    /// weighted by size (truncated); arrears, ready_on and levy_until the later; flags and counters add
    /// up; `into` keeps its commander or takes the one of `from`. `from` and its orders leave; a siege it
    /// led is led by `into`.
    bool merge_armies(army::ArmyId into, army::ArmyId from);
    /// Sets or clears (invalid) the commander: a living character who leads no other army and, for an
    /// army of a house, a member of that house. Office, age and skill are rules (E16-T06, T13).
    bool assign_army_commander(army::ArmyId id, CharacterId commander);
    /// Armies of a side (O(armies)).
    [[nodiscard]] std::size_t army_count(const army::Owner& owner) const;
    /// Armies standing in a province, ascending id (derived index).
    [[nodiscard]] std::vector<army::ArmyId> armies_in(ProvinceId province) const;

    /// Manpower reserve of a side (section 6.2): the crown has ArmyMeta.crown_manpower (F1), a house its
    /// economy reserve; the rebels have none (0).
    [[nodiscard]] std::uint32_t manpower(const army::Owner& owner) const;
    /// Takes up to `count` people from the reserve of the side; returns the number taken.
    std::uint32_t spend_manpower(const army::Owner& owner, std::uint32_t count);
    /// Adds up to `count` people to the reserve of the side (not above the u32 range); returns the number
    /// added. The crown needs enabled armies, a house the economy.
    std::uint32_t add_manpower(const army::Owner& owner, std::uint32_t count);
    /// Moves the cursors of the economy journals forward (never back, never past the journals).
    bool set_army_cursors(std::uint32_t incident_cursor, std::uint32_t quota_cursor);
    /// Transfers unconsumed E9 delivered recruit outcomes to the enabled crown reserve.
    /// Returns false if the next whole outcome cannot fit; never consumes it partially.
    bool receive_army_recruit_quotas();
    /// Records the monthly passes (never back, not after today; kNoDate keeps the value).
    bool set_army_monthly_dates(Date last_upkeep, Date last_front);

    /// Inserts or replaces the orders of an existing army (1...3 queued orders to existing provinces, a
    /// path of existing provinces with path_pos <= path_len, unused slots default).
    bool set_army_orders(const army::Orders& row);
    bool clear_army_orders(army::ArmyId id);
    [[nodiscard]] const army::Orders* find_army_orders(army::ArmyId id) const;

    /// Active rebels need a cooldown slot at home even if there is no fort. Count each
    /// province once and leave room for earlier, distinct uprisings in the pending batch.
    [[nodiscard]] bool can_reserve_fortresses(std::span<const ProvinceId> provinces,
                                              std::size_t pending = 0) const;
    /// Inserts or replaces the fortress of a province; a new row is refused when army::kMaxFortresses
    /// are stored. A besieged fortress keeps its holder.
    bool set_fortress(const army::Fortress& row);
    /// Removes a fortress row; refused while the province is besieged.
    bool remove_fortress(ProvinceId province);
    [[nodiscard]] const army::Fortress* find_fortress(ProvinceId province) const;

    /// Starts a siege; `row.id` is ignored. The fortress is held by the rebels (M1), the province is not
    /// besieged yet, the lead army stands there and belongs to the besieging side (crown or a house).
    [[nodiscard]] std::optional<army::SiegeId> add_siege(army::Siege row);
    /// Replaces a siege of the same id; province, side and start do not change.
    bool update_siege(const army::Siege& row);
    bool remove_siege(army::SiegeId id);
    [[nodiscard]] const army::Siege* find_siege(army::SiegeId id) const;
    [[nodiscard]] const army::Siege* find_siege_at(ProvinceId province) const;

    /// Inserts or replaces a front slot (1...army::kFrontCount).
    bool set_front(const army::Front& row);
    [[nodiscard]] const army::Front* find_front(std::uint8_t front) const;
    /// Inserts or replaces the contribution of a house to an existing front (army::kMaxFrontContributions).
    bool set_front_contribution(const army::FrontContribution& row);
    bool remove_front_contribution(std::uint8_t front, DynastyId dynasty);
    [[nodiscard]] const army::FrontContribution* find_front_contribution(std::uint8_t front,
                                                                         DynastyId dynasty) const;

    /// Validate the shape and the historical references before committing either army's casualties.
    [[nodiscard]] const char* battle_report_problem(const army::BattleReport& row) const;
    /// Appends a battle report to the ring (the oldest leaves a full ring); `row.seq` is assigned.
    [[nodiscard]] std::optional<army::ReportSeq> append_battle_report(army::BattleReport row);
    [[nodiscard]] bool commander_recovering(CharacterId person) const;
    /// Rebuilds the derived army indexes from the tables (used after a load).
    void rebuild_army_indexes();

    // ---- dynasty AI (E17-T02, docs/dev/ai-model.md sections 4 and 14; saved by E17-T03) ----
    // Storage only, dynasty mode only, after enable_ai. A world whose AI is not enabled has the default
    // state and nothing is saved or hashed. Every writer checks structure (bounds, known enumerations, sane
    // dates, existing references, the keys of the objects aims at, one agent per house, no row without an
    // agent) and returns false or nullopt (nothing changed) when it refuses; the balance (the cap of the
    // attention points, the age of a frame, the length of a commitment) belongs to the systems of E17-T05
    // and later and to ai::check_ai_invariants(world, rules). Rows are kept in ascending key order: every
    // walk over them is deterministic. A death removes the references to the dead person (commitment, best
    // candidate of a frame, cooldowns); an extinction removes the agent of the house with all its rows. The
    // objects of kinds that other tables own (vacancy, army, plot, claim, building, offer) are checked for
    // their form only: their lifetimes belong to those tables, and the planners drop what went away.
    [[nodiscard]] const ai::State& ai() const noexcept { return ai_; }
    [[nodiscard]] bool ai_enabled() const noexcept { return ai_.meta.enabled != 0; }
    /// Enables the AI (the scenario, once): dynasty mode, a known difficulty, known flags.
    bool enable_ai(ai::Difficulty difficulty, std::uint8_t flags);
    /// A key of an object a goal aims at: of a known form, and alive if World owns its lifetime.
    [[nodiscard]] bool ai_object_ok(std::uint64_t key) const;
    /// Disables AI and clears its state, restoring the opt-in hash behavior.
    void disable_ai();
    /// Validates staged AI tables against this immutable world, using the storage invariants.
    [[nodiscard]] std::vector<std::string> validate_ai_state(const ai::State& state) const;
    /// Atomic replacement after validation; no other world table is copied or changed.
    bool replace_ai_state(ai::State state);
    /// Changes the difficulty and the flags of an enabled AI. Clearing kAllowPlayerAutopilot needs no
    /// agent in the Autopilot mode.
    bool set_ai_options(ai::Difficulty difficulty, std::uint8_t flags);
    /// Sets the carried-over quota (a stock, not a counter: any value).
    bool set_ai_wu_carry(std::uint32_t wu_carry);
    /// Moves the counters of the telemetry forward (never back).
    bool set_ai_counters(std::uint32_t emit_rejected,
                         std::uint32_t race_rejected,
                         std::uint32_t passes,
                         std::uint32_t partial_passes);

    /// Inserts or replaces the agent of a house (a new row is refused at ai::kMaxAgents). The house exists
    /// and has not died out; kind and mode are the ones of M1 for it (the player's house is Player or
    /// Autopilot, never Agent or Background; Autopilot needs ai::kAllowPlayerAutopilot).
    bool set_ai_agent(const ai::Agent& row);
    /// Removes the agent of a house with its goals, frame, cooldowns and log.
    bool remove_ai_agent(DynastyId house);
    [[nodiscard]] const ai::Agent* find_ai_agent(DynastyId house) const;

    /// Inserts or replaces a goal row of an agent.
    bool set_ai_goal(const ai::Goal& row);
    bool remove_ai_goal(DynastyId house, ai::GoalKind goal);
    [[nodiscard]] const ai::Goal* find_ai_goal(DynastyId house, ai::GoalKind goal) const;
    /// The goal rows of an agent, ascending goal.
    [[nodiscard]] std::span<const ai::Goal> ai_goals_of(DynastyId house) const;

    /// Inserts or replaces the frame of an agent (at most one).
    bool set_ai_frame(const ai::Frame& row);
    bool clear_ai_frame(DynastyId house);
    [[nodiscard]] const ai::Frame* find_ai_frame(DynastyId house) const;

    /// Inserts or replaces a cooldown (`until` is not in the past). A new row for an agent that holds
    /// ai::kMaxCooldownsPerAgent drives out the one nearest to its end (the first in key order on a tie);
    /// when the new one ends earlier than every old one it is not stored (false).
    bool set_ai_cooldown(const ai::Cooldown& row);
    bool remove_ai_cooldown(DynastyId house, ai::GoalKind goal, std::uint64_t object);
    /// Removes the cooldowns that ended before today; returns their number.
    std::size_t drop_expired_ai_cooldowns();
    [[nodiscard]] const ai::Cooldown*
    find_ai_cooldown(DynastyId house, ai::GoalKind goal, std::uint64_t object) const;
    /// The cooldowns of an agent, ascending (goal, object).
    [[nodiscard]] std::span<const ai::Cooldown> ai_cooldowns_of(DynastyId house) const;

    /// Appends a record to the ring of the agent `row.dynasty` (the oldest leaves a full ring);
    /// `row.seq` is assigned from the counter of the meta.
    [[nodiscard]] std::optional<std::uint32_t> append_ai_log(ai::LogEntry row);
    /// The ring of an agent, ascending seq.
    [[nodiscard]] std::span<const ai::LogEntry> ai_log_of(DynastyId house) const;

    // ---- religion (E31-T02 and T03). Opt-in, with a derived transition index. ----
    [[nodiscard]] std::uint64_t religion_rules_hash() const noexcept { return religion_context_.rules_hash; }
    /// Content-derived registry, rebuilt alongside the state after loading a save.
    [[nodiscard]] const religion::ValidationContext& religion_context() const noexcept {
        return religion_context_;
    }
    [[nodiscard]] std::span<const std::pair<Date, DynastyId>> religion_transitions() const noexcept {
        return religion_transitions_;
    }
    [[nodiscard]] const religion::State& religion() const noexcept { return religion_; }
    [[nodiscard]] bool religion_enabled() const noexcept { return religion_.meta.enabled == 1; }
    /// Enables once in dynasty mode. default_faith 0 selects the unique official faith of the rules.
    bool enable_religion(const religion::ReligionRules& rules, std::uint8_t default_faith = 0);
    /// Counters may only grow; enabled, official_faith, default_faith and log_seq cannot be changed here.
    bool set_religion_meta(const religion::ReligionMeta& meta);
    bool set_church_state(const religion::ChurchState& row);
    bool set_dynasty_faith(const religion::DynastyFaithRow& row);
    bool erase_dynasty_faith(DynastyId dynasty);
    [[nodiscard]] const religion::DynastyFaithRow* find_dynasty_faith(DynastyId dynasty) const;
    /// Missing row means official faith, Support, baseline favour, no pending dates.
    [[nodiscard]] religion::DynastyFaithRow dynasty_faith(DynastyId dynasty) const;
    /// A pure default-faith row is canonicalized away (only when all carries are zero).
    bool set_province_faith(const religion::ProvinceFaithRow& row);
    bool erase_province_faith(ProvinceId province);
    [[nodiscard]] const religion::ProvinceFaithRow* find_province_faith(ProvinceId province) const;
    [[nodiscard]] religion::ProvinceFaithRow province_faith(ProvinceId province) const;
    /// Date defaults to today; seq is assigned by World. Rejects before changing the bounded ring.
    [[nodiscard]] std::optional<std::uint32_t> append_religion_log(religion::LogEntry row);

    // ---- diplomacy between houses (E15-T02, docs/dev/diplomacy-model.md sections 4 and 16; persistence:
    // E15-T03) ---- Storage only, dynasty mode only, after enable_diplomacy. A world whose diplomacy is not
    // enabled has the default state and nothing is saved or hashed. Every writer checks structure (bounds,
    // known enumerations, sane dates, existing references, living persons, one row per key, the rows a
    // treaty, an offer and a favour need) and returns false or nullopt (nothing changed) when it refuses; the
    // rules (the balance limits, the cooldowns, the answers, the money) belong to the systems and commands of
    // E15-T05 and later. Rows are kept in ascending key order: every walk over them is deterministic. A
    // relation row that a treaty, an offer or a favour needs (pinned) is never driven out. A death removes
    // the references to the dead person (the person of a marriage pact, a claim_support of a dead claimant,
    // an offer of one); an extinction removes the offers and favours of the house and its unpinned relations,
    // but leaves its treaties: their end (HouseExtinct, with the money of a pledge) is the work of the system
    // of E15-T07/T08, which sees dynasty_extinct.
    [[nodiscard]] const diplomacy::State& diplomacy() const noexcept { return diplomacy_; }
    [[nodiscard]] bool diplomacy_enabled() const noexcept { return diplomacy_.meta.enabled != 0; }
    /// Enables the diplomacy (the scenario, once): dynasty mode, known flags.
    bool enable_diplomacy(std::uint8_t flags);
    /// Changes the flags of an enabled diplomacy (command 211).
    bool set_diplomacy_flags(std::uint8_t flags);
    /// Counts an event of the telemetry; false when the diplomacy is off or the counter is full.
    bool bump_diplomacy_counter(diplomacy::Counter counter);

    /// Inserts or replaces a relation row (both houses alive). When a house is at its limit, a new row
    /// drives out the unpinned row of the least significance
    /// (|sum of the modifiers| + |trust - 50|, the greater `b` on a tie); with none to drive out it is
    /// refused.
    bool set_relation(const diplomacy::RelationRow& row,
                      std::size_t per_house_limit = diplomacy::kMaxRelationsPerHouse);
    /// Whether a relation can be written, including capacity and possible eviction.
    [[nodiscard]] bool can_set_relation(const diplomacy::RelationRow& row,
                                        std::size_t per_house_limit = diplomacy::kMaxRelationsPerHouse) const;
    /// Creates a default row when there is none (the room as in set_relation); true when the row exists
    /// after.
    bool ensure_relation(DynastyId a, DynastyId b);
    /// Removes a row with its modifiers; false when it is pinned or absent.
    bool remove_relation(DynastyId a, DynastyId b);
    /// Removes the rows that hold nothing (default trust, no feud, no date ahead, no modifier) and are not
    /// pinned; returns their number. With monthly_slot, only the holders in that day's slot are processed.
    std::size_t drop_idle_relations(std::optional<Date> monthly_slot = std::nullopt,
                                    std::uint8_t default_trust = diplomacy::kDefaultTrust);
    [[nodiscard]] const diplomacy::RelationRow* find_relation(DynastyId a, DynastyId b) const;
    /// The rows of a house, ascending `b`.
    [[nodiscard]] std::span<const diplomacy::RelationRow> relations_of(DynastyId a) const;
    /// True when a treaty, an offer from a to b or a favour a owes b needs the row.
    [[nodiscard]] bool relation_pinned(DynastyId a, DynastyId b) const;

    /// Adds a modifier to a pair of houses (the row is created if need be): a modifier of the same reason
    /// is replaced in its slot; otherwise it takes the next slot, and at the limit the one with the
    /// least |value now| leaves (the lower slot on a tie) and the slots
    /// close up. `row.slot` is ignored.
    bool set_relation_mod(const diplomacy::RelationMod& row,
                          std::size_t per_relation_limit = diplomacy::kMaxModsPerRelation);
    bool remove_relation_mod(DynastyId a, DynastyId b, std::uint16_t reason);
    [[nodiscard]] const diplomacy::RelationMod*
    find_relation_mod(DynastyId a, DynastyId b, std::uint16_t reason) const;
    /// The modifiers of a pair, ascending slot.
    [[nodiscard]] std::span<const diplomacy::RelationMod> relation_mods(DynastyId a, DynastyId b) const;

    /// Adds a treaty; the id is issued by the meta (`row.id` is ignored) and the rows a->b and b->a are
    /// created if need be. Refused over the limits of the table, of a house (8, of every kind together), of a
    /// kind on a pair (one), of a supporter (one claim_support) or when a relation row has no room.
    [[nodiscard]] std::optional<std::uint32_t> add_treaty(diplomacy::TreatyRow row);
    /// Replaces a treaty of the same id, kind and parties (the end, the amount, the flags, the persons).
    bool replace_treaty(const diplomacy::TreatyRow& row);
    bool remove_treaty(std::uint32_t id);
    [[nodiscard]] const diplomacy::TreatyRow* find_treaty(std::uint32_t id) const;
    /// The treaties of a kind between two houses, in either order (nullptr when none).
    [[nodiscard]] const diplomacy::TreatyRow*
    find_treaty_between(DynastyId x, DynastyId y, diplomacy::TreatyKind kind) const;
    [[nodiscard]] std::size_t treaty_count_of(DynastyId house) const;

    /// Adds an open offer; the id is issued by the meta (`row.id` is ignored) and the row from->to is created
    /// if need be. Refused over the limits of the table, of a pair (3) and of the inbox of the player.
    [[nodiscard]] std::optional<std::uint32_t> add_offer(diplomacy::OfferRow row);
    bool remove_offer(std::uint32_t id);
    [[nodiscard]] const diplomacy::OfferRow* find_offer(std::uint32_t id) const;
    [[nodiscard]] std::size_t offer_count_between(DynastyId x, DynastyId y) const;

    /// Inserts or replaces the favours a house owes another (the row debtor->creditor is created if need be).
    bool set_favor(const diplomacy::FavorRow& row);
    bool remove_favor(DynastyId debtor, DynastyId creditor);
    [[nodiscard]] const diplomacy::FavorRow* find_favor(DynastyId debtor, DynastyId creditor) const;

    /// Appends a record to the ring of the journal (the oldest leaves a full ring); `row.seq` is issued from
    /// the counter of the meta.
    [[nodiscard]] std::optional<std::uint32_t> append_diplomacy_log(diplomacy::LogEntry row);

    // ---- pregnancies (E7-T12) ----
    /// Pregnancies by ascending mother id. Dynasty mode only (empty otherwise).
    [[nodiscard]] std::span<const Pregnancy> pregnancies() const noexcept { return pregnancies_; }
    [[nodiscard]] std::optional<Pregnancy> pregnancy_of(CharacterId mother) const;
    [[nodiscard]] bool is_pregnant(CharacterId mother) const noexcept;
    /// Starts a pregnancy and queues its labour. False (nothing changed) outside dynasty mode, when
    /// the mother is not a living woman, already carries a child, the father is not a living man (the
    /// father must exist at conception), or the dates are not sane: `conceived` not after today, `due`
    /// after `conceived` and at most kMaxPregnancyDays later.
    bool begin_pregnancy(const Pregnancy& pregnancy);
    /// Ends the pregnancy of `mother` (the Birth command, or the mother's death) and hands the row out.
    std::optional<Pregnancy> end_pregnancy(CharacterId mother);
    /// Takes the labours with `due <= today` out of the queue, oldest first and by mother id inside a
    /// day, dropping stale entries (the pregnancy ended or has another due date). A labour that was
    /// taken is not offered again: the caller issues the Birth command, and until it is applied the row
    /// stays. After loading a saved world the queue is rebuilt from the rows.
    [[nodiscard]] std::vector<DueLabour> take_due_labours(Date today);

    // ---- coming of age (E7-T13) ----
    /// Takes the characters whose 16th birthday has come (`due <= today`) out of the queue, by (due, id),
    /// dropping the dead. Each living character is offered exactly once: the caller issues the ComeOfAge
    /// command. The queue is derived (not saved, not hashed): it holds the living characters younger than
    /// 16 and is rebuilt on load for a state at a tick boundary (everything up to today is processed).
    [[nodiscard]] std::vector<DueAdulthood> take_due_adulthoods(Date today);

    /// Drain due events in (date, kind, character) order, discarding stale entries. Reschedule
    /// birthdays and keep active death plans indexed until the next boundary applies Die.
    [[nodiscard]] std::vector<DueLifeEvent> take_due_life_events(Date today);
    /// Rebuilds every derived index (living list, child lists, life-event queue) from the columns. The queue
    /// is rebuilt for a state at a tick boundary: all events up to today are considered processed.
    void rebuild_derived_indexes();

    // ---- verification ----
    [[nodiscard]] WorldHash compute_hash() const;
    /// Empty when all invariants hold; otherwise human-readable descriptions of the violations.
    [[nodiscard]] std::vector<std::string> check_invariants() const;

    /// Immutable copy of the current state, safe to hand to other threads.
    [[nodiscard]] std::shared_ptr<const World> snapshot() const {
        return std::make_shared<const World>(*this);
    }

    // ---- persistence (world_io.cpp) ----
    /// Version of the byte layout written by save_state(); load_state() reads every schema from 1 to
    /// this one. Bump when the layout changes and add the migration step to load_state (the table
    /// of steps is in ADR-0006 D6).
    ///   1  the E1 layout (clock, random streams, dynasties, provinces, characters)
    ///   2  + extension block: world flags and id-versioned sections (E7-T02: sections 1 and 2)
    ///   3  + section 3 "kin": spouses, marriage counters, former spouses, godparents (E7-T03)
    ///   4  the slot table may hold archived rows (slot state 2), dynasty mode only (E7-T04)
    ///   5  + the economy: sections 32..39 of the extension block (E9-T03); older files have none
    ///   6  + section 5 "chronicle" (E7-T16); older files start with empty chronicles
    ///   7  + section 6 "opinion" (E7-T17); older files start without stored opinions
    ///   8  + section 7 "dynasty_standing" (E7-T14); older files start with default prestige
    ///   9  + section 40 "economy policy" (E9-T12): policies of the dynasties; older files: all default
    ///  10  loan interest carries use denominator 12,000,000; older carries are multiplied by 12
    ///  11  + section 4 "pregnancy" (E7-T12); older files start without pregnancies
    ///  12  + sections 16..23 (E8 family), coded ledger additions 16 and 112
    ///  13  + sections 48..57 (E11 event tables); older files start without event state
    ///  14  + sections 64..71 (E10 court) and 10 (influence); older files start without court and influence
    ///  15  + section 8 "feud_pairs" (E7-T26); older files start without feuds
    ///  16  + sections 72..78 (E12 throne crisis); older files start without a crisis
    ///  17  + sections 84..87 (E30 game); the E11 player list of section 48 becomes the GameSetup
    ///  18  + sections 96..102 (E16 armies and war); older files start without armies
    ///  19  + sections 104..109 (E17 dynasty AI); older files start without the AI (disabled)
    ///  20  + sections 112..118 (E15 diplomacy) and the ledger codes 206..209 (the pledge of peace); older
    ///      files start without diplomacy (disabled) and with zero lines for the new codes
    ///  21  + monthly court favour quotas
    ///  22  + sections 120..123 (E31 religion), disabled for older saves
    ///  23  + section 25 (E8 refusal cooldowns); older saves start with only the recorded outcome ring
    ///  24  + section 26 (E8 marriage search cursors); older saves start without continuation
    ///  25  + version 2 of section 86 (key decision favor and event details)
    ///  26  + version 2 of section 84 (the founder and the given name of the founder's father)
    ///  27  + version 2 of section 67 (petition weight already paid with influence)
    static constexpr std::uint32_t kStateSchema = 28;
    /// Writes the complete state, including the order of the index lists, so that a loaded world
    /// has the same hash and behaves identically in the future.
    void save_state(core::ByteWriter& out) const;
    /// Reads a state written by save_state() of any supported schema and migrates it to the current
    /// one. Never throws and never trusts counts or ids: bad input produces an error, not a crash.
    /// The result satisfies check_invariants().
    [[nodiscard]] static core::Result<World, core::Error> load_state(core::ByteReader& in);
    /// The same; `scenario` (the key of the save summary) names the scenario of the GameSetup that the
    /// migration 16 -> 17 creates from the E11 player list (game-start-model.md section 6.5).
    [[nodiscard]] static core::Result<World, core::Error> load_state(
        core::ByteReader& in, std::string_view scenario, const religion::ReligionRules* rules = nullptr);

private:
    struct StandingHistory {
        DynastyId dynasty;
        std::vector<StandingChange> changes;
    };
    void append_standing_change(DynastyId dynasty,
                                StandingMetric metric,
                                StandingReason reason,
                                core::Fixed32 delta);
    [[nodiscard]] std::uint64_t standing_hash() const;
    void check_standing_invariants(std::vector<std::string>& errors) const;
    struct OpinionRow {
        CharacterId holder;
        std::vector<OpinionEntry> entries;
    };
    void erase_opinion_holder(CharacterId holder);
    [[nodiscard]] std::uint64_t opinion_hash() const;
    void check_opinion_invariants(std::vector<std::string>& errors) const;
    void append_chronicle(DynastyId dynasty, ChronicleEntry entry);
    // Defaults of the columns added in E7-T02 and helpers that keep them in sync.
    void grow_character_columns();
    void reset_character_extension(std::size_t index);
    [[nodiscard]] bool character_extension_is_default(std::size_t index) const;
    /// Queues the birthday (due `birthday_due`) and, when set, the planned death of a character.
    void push_life_events(CharacterId id, Date birthday_due);
    void insert_living(CharacterId id);
    // Member lists (one vector per dynasty, swap-remove) and the position of every member in its list.
    static constexpr std::uint32_t kNoMember = 0xFFFFFFFFU;
    void member_add(DynastyId dynasty, CharacterId id);
    bool member_remove(DynastyId dynasty, CharacterId id);
    [[nodiscard]] bool member_contains(DynastyId dynasty, CharacterId id) const noexcept;
    // Archive (E7-T04): the group S columns of a dead row are at their defaults; the hash of the
    // archive is the sum of the hashes of its rows, kept in `archive_sum_` (derived, rebuilt on load).
    void reset_living_state(std::size_t index);
    [[nodiscard]] bool living_state_is_default(std::size_t index) const;
    [[nodiscard]] std::uint64_t archive_row_hash(std::size_t index) const;
    [[nodiscard]] std::uint64_t compute_archive_sum() const;
    void check_archive_invariants(std::vector<std::string>& bad) const;
    // Kinship helpers (world.cpp). The child lists are derived from the father/mother columns.
    [[nodiscard]] bool kin_is_default(std::size_t index) const;
    void reset_kinship(std::size_t index);
    [[nodiscard]] bool parent_link_is_valid(CharacterId child, CharacterId parent, Sex role) const noexcept;
    void link_child(CharacterId child);
    void rebuild_child_lists();
    void check_kinship_invariants(std::vector<std::string>& bad) const;
    void check_pregnancy_invariants(std::vector<std::string>& bad) const;
    [[nodiscard]] std::uint64_t pregnancy_hash() const;
    void family_on_death(CharacterId character, CharacterId unrecorded_widow);
    void cancel_family_negotiations(CharacterId character, std::uint16_t reason);
    void family_on_marriage(CharacterId a, CharacterId b);
    void check_family_invariants(std::vector<std::string>& bad) const;
    void check_event_invariants(std::vector<std::string>& bad) const;
    /// Resolves a scope for a table row: a living character (or, with `allow_dead`, any existing one).
    [[nodiscard]] bool event_scope_ok(events::Scope scope, bool allow_dead) const noexcept;
    void erase_event_timer_at(std::size_t index);
    /// Shape of a queue row and its references (the root and the saved scopes may be dead characters).
    [[nodiscard]] bool event_instance_ok(const events::Instance& row) const noexcept;
    void check_court_tables(std::vector<std::string>& bad) const;
    void check_influence_invariants(std::vector<std::string>& bad) const;
    void check_crisis_tables(std::vector<std::string>& bad) const;
    void check_game_tables(std::vector<std::string>& bad) const;
    void check_army_tables(std::vector<std::string>& bad) const;
    void check_ai_tables(std::vector<std::string>& bad, const ai::State* state = nullptr) const;
    [[nodiscard]] bool init_religion_context(const religion::ReligionRules& rules,
                                             std::uint8_t default_faith);
    void rebuild_religion_transitions();
    void check_religion_tables(std::vector<std::string>& bad) const;
    [[nodiscard]] const char* religion_church_problem(const religion::ChurchState& row) const;
    [[nodiscard]] const char* religion_dynasty_problem(const religion::DynastyFaithRow& row) const;
    [[nodiscard]] const char* religion_province_problem(const religion::ProvinceFaithRow& row) const;
    [[nodiscard]] bool religion_default_province(const religion::ProvinceFaithRow& row) const;
    [[nodiscard]] bool religion_faith_exists(std::uint8_t faith) const;
    [[nodiscard]] const char* religion_log_problem(const religion::LogEntry& row) const;
    void check_diplomacy_tables(std::vector<std::string>& bad) const;
    /// Shape and references of the rows of the diplomacy (world_diplomacy.cpp), shared by the writers and the
    /// invariants. `writing`: both houses must be alive (an extinct house may stay in a pinned row).
    [[nodiscard]] const char* dipl_relation_problem(const diplomacy::RelationRow& row, bool writing) const;
    [[nodiscard]] const char* dipl_mod_problem(const diplomacy::RelationMod& row) const;
    [[nodiscard]] const char* dipl_treaty_problem(const diplomacy::TreatyRow& row, bool writing) const;
    [[nodiscard]] const char* dipl_offer_problem(const diplomacy::OfferRow& row, bool writing) const;
    [[nodiscard]] const char* dipl_favor_problem(const diplomacy::FavorRow& row, bool writing) const;
    [[nodiscard]] const char* dipl_log_problem(const diplomacy::LogEntry& row) const;
    [[nodiscard]] bool dipl_writable() const noexcept;
    /// True when every pair of rows can exist after creating the missing ones (a free place or a row to drive
    /// out).
    [[nodiscard]] bool dipl_room_for(std::span<const std::pair<DynastyId, DynastyId>> pairs,
                                     std::size_t per_house_limit = diplomacy::kMaxRelationsPerHouse) const;
    /// Creates a default row after dipl_room_for said yes.
    void dipl_create_relation(DynastyId a,
                              DynastyId b,
                              std::size_t per_house_limit = diplomacy::kMaxRelationsPerHouse);
    /// Drops the references to a person who died (die): treaties and offers that aim at them.
    void diplomacy_on_death(CharacterId person);
    /// Drops what an extinct house leaves behind (offers, favours, unpinned rows).
    void diplomacy_on_extinction(DynastyId house);
    /// Shape and references of the rows of the AI (world_ai.cpp), shared by the writers and the invariants.
    [[nodiscard]] const char* ai_agent_problem(const ai::Agent& row, const ai::State* state = nullptr) const;
    [[nodiscard]] const char* ai_goal_problem(const ai::Goal& row, const ai::State* state = nullptr) const;
    [[nodiscard]] const char* ai_frame_problem(const ai::Frame& row, const ai::State* state = nullptr) const;
    [[nodiscard]] const char* ai_cooldown_problem(const ai::Cooldown& row,
                                                  const ai::State* state = nullptr) const;
    [[nodiscard]] const char* ai_log_problem(const ai::LogEntry& row, const ai::State* state = nullptr) const;
    [[nodiscard]] bool ai_tables_writable() const noexcept;
    /// Drops the references to a person who died (die): commitment, best candidate, cooldowns.
    void ai_on_death(CharacterId person);
    /// Drops every row of a house (its agent is gone).
    void ai_drop_house(DynastyId house);
    /// Shape and references of army rows (world_army.cpp), shared by the writers and the invariants.
    [[nodiscard]] const char* army_problem(const army::Army& row) const;
    [[nodiscard]] const char* army_orders_problem(const army::Orders& row) const;
    [[nodiscard]] const char* fortress_problem(const army::Fortress& row) const;
    [[nodiscard]] const char* siege_problem(const army::Siege& row) const;
    [[nodiscard]] const char* front_problem(const army::Front& row) const;
    [[nodiscard]] const char* front_contribution_problem(const army::FrontContribution& row) const;
    void record_commander_wounds(const army::BattleReport&);
    void expire_commander_wounds() noexcept;
    [[nodiscard]] bool wounds_require_hash() const;
    [[nodiscard]] bool army_tables_writable() const noexcept;
    /// Writes an army row that passed the checks and refreshes the indexes if its place or side changed.
    void store_army(const army::Army& row);
    /// Shape and references of a goal row (world_game.cpp), shared by set_goal and the invariants.
    [[nodiscard]] const char* game_goal_problem(const game::GoalRow& row) const;
    [[nodiscard]] const char* game_decision_problem(const game::KeyDecision& row) const;
    [[nodiscard]] game::DecisionAppend store_key_decision(game::KeyDecision row);
    [[nodiscard]] const char* game_setup_problem(const game::Setup& row) const;
    /// A character a table row refers to as a living person: alive, or dead not more than a day ago (the
    /// daily systems react to a death on the next day; court D10, crisis section 6.3).
    [[nodiscard]] bool living_or_just_dead(CharacterId id) const noexcept;
    /// Shape and references of crisis rows (world_crisis.cpp), shared by the writers and the invariants.
    [[nodiscard]] const char* crisis_realm_problem(const crisis::Realm& row) const;
    [[nodiscard]] bool crisis_plot_ok(const crisis::Plot& row) const;
    [[nodiscard]] bool crisis_member_ok(const crisis::PlotMember& row) const;
    [[nodiscard]] bool crisis_tables_writable() const noexcept;
    /// Shape and references of a row a court writer is given (world_court.cpp).
    [[nodiscard]] bool court_vacancy_ok(const court::Vacancy& row) const;
    [[nodiscard]] bool court_servant_ok(const court::Servant& row) const;
    [[nodiscard]] std::optional<std::size_t> court_servant_index(court::ServantId id) const;
    void court_index_office(const court::Office& row);
    void court_unindex_office(const court::Office& row);
    // One section of the extension block of the save file (world_io.cpp, world_economy_io.cpp).
    struct StateSection {
        std::uint16_t id = 0;
        std::uint16_t version = 1;
        core::ByteWriter body;
    };
    [[nodiscard]] bool family_section_present(std::uint16_t id) const;
    /// Appends nondefault family sections 16..23, 25 and 26 in ascending order.
    void family_write_sections(std::vector<StateSection>& sections) const;
    /// Reads raw rows; the caller checks cross-table invariants after every section is loaded.
    [[nodiscard]] const char* family_read_section(std::uint16_t id, core::ByteReader& in);
    /// Parts 8..15 in order; default content yields zero and contributes nothing to the total.
    [[nodiscard]] std::array<std::uint64_t, 8> family_hash_parts() const;
    [[nodiscard]] std::uint64_t marriage_search_hash_part() const;
    [[nodiscard]] bool events_section_present(std::uint16_t id) const;
    /// Appends the non-empty event sections 48..57 in ascending order (world_events_io.cpp).
    void events_write_sections(std::vector<StateSection>& sections) const;
    /// Reads raw rows of one event section; the caller checks the invariants after the whole load.
    [[nodiscard]] const char* events_read_section(std::uint16_t id, core::ByteReader& in);
    /// Parts 24..29 in order; empty content yields zero and contributes nothing to the total.
    [[nodiscard]] std::array<std::uint64_t, 6> events_hash_parts() const;
    [[nodiscard]] bool court_section_present(std::uint16_t id) const;
    /// Appends the non-empty court sections 64..71 in ascending order (world_court_io.cpp).
    void court_write_sections(std::vector<StateSection>& sections) const;
    /// Reads raw rows of one court section; the caller checks the invariants after the whole load.
    [[nodiscard]] const char*
    court_read_section(std::uint16_t id, std::uint16_t version, core::ByteReader& in);
    void record_court_quota(DynastyId dynasty, Date settled_on, bool shortfall);
    /// Parts 32..39 in order (38 is always 0 here); empty content yields zero, outside the total.
    [[nodiscard]] std::array<std::uint64_t, 8> court_hash_parts() const;
    /// Appends section 10 when the influence has a balance or a log entry (world_court_io.cpp).
    void influence_write_section(std::vector<StateSection>& sections) const;
    [[nodiscard]] const char* influence_read_section(core::ByteReader& in);
    /// Part 40; 0 without balances and log.
    [[nodiscard]] std::uint64_t influence_hash_part() const;
    // Feuds (world_feud.cpp, world_feud_io.cpp).
    /// The row of a valid pair, inserted (with the effective level `level` it is about to get) when absent;
    /// nullptr when a full table refuses it.
    [[nodiscard]] FeudRow* feud_row_for_write(CharacterId a, CharacterId b, FeudLevel level);
    /// Drops the row at `row` when it became empty.
    void drop_feud_row_if_empty(const FeudRow* row);
    /// Removes every pair of the character (death, change of house).
    void erase_feud_pairs_of(CharacterId character);
    void check_feud_invariants(std::vector<std::string>& bad) const;
    /// Appends section 8 when the table has rows.
    void feud_write_section(std::vector<StateSection>& sections) const;
    [[nodiscard]] const char* feud_read_section(core::ByteReader& in);
    /// Part 38; 0 without rows.
    [[nodiscard]] std::uint64_t feud_hash_part() const;
    // Throne crisis sections 72..78 (world_crisis_io.cpp).
    [[nodiscard]] bool crisis_section_present(std::uint16_t id) const;
    /// Appends the non-default crisis sections 72..78 in ascending order.
    void crisis_write_sections(std::vector<StateSection>& sections) const;
    /// Reads raw rows of one crisis section; the caller checks the invariants after the whole load.
    [[nodiscard]] const char* crisis_read_section(std::uint16_t id, core::ByteReader& in);
    /// Parts 42..48 in order; default content yields zero, outside the total.
    [[nodiscard]] std::array<std::uint64_t, 7> crisis_hash_parts() const;
    // The game sections 84..87 (world_game_io.cpp, E30-T03).
    [[nodiscard]] bool game_section_present(std::uint16_t id) const;
    /// Appends the game sections 84..87 in ascending order: nothing without a game, no empty table.
    void game_write_sections(std::vector<StateSection>& sections) const;
    /// Reads raw rows of one game section; the caller checks the invariants after the whole load.
    [[nodiscard]] const char*
    game_read_section(std::uint16_t id, std::uint16_t version, core::ByteReader& in);
    /// Part 64: FNV of the sub-hashes of the sections 84..87; 0 without a game (outside the total).
    [[nodiscard]] std::uint64_t game_hash_part() const;
    // Army sections 96..102 (world_army_io.cpp).
    [[nodiscard]] bool army_section_present(std::uint16_t id) const;
    /// Appends the non-default army sections 96..102 in ascending order.
    void army_write_sections(std::vector<StateSection>& sections) const;
    /// Reads raw rows of one army section; the caller checks the invariants after the whole load.
    [[nodiscard]] const char*
    army_read_section(std::uint16_t id, core::ByteReader& in, std::uint16_t version);
    /// Parts 50..56 in order; default content yields zero, outside the total.
    [[nodiscard]] std::array<std::uint64_t, 7> army_hash_parts() const;
    // AI sections 104..109 (world_ai_io.cpp).
    [[nodiscard]] bool ai_section_present(std::uint16_t id) const;
    /// Appends the non-default AI sections 104..109 in ascending order.
    void ai_write_sections(std::vector<StateSection>& sections) const;
    /// Reads raw rows of one AI section; the caller checks the invariants after the whole load.
    [[nodiscard]] const char* ai_read_section(std::uint16_t id, core::ByteReader& in);
    /// Parts 58..61 in order (a part may cover two sections); default content yields zero, outside the total.
    [[nodiscard]] std::array<std::uint64_t, 4> ai_hash_parts() const;
    // Diplomacy sections 112..118 (world_diplomacy_io.cpp).
    [[nodiscard]] bool dipl_section_present(std::uint16_t id) const;
    /// Appends the non-default diplomacy sections 112..118 in ascending order.
    void dipl_write_sections(std::vector<StateSection>& sections) const;
    /// Reads raw rows of one diplomacy section; the caller checks the invariants after the whole load.
    [[nodiscard]] const char* dipl_read_section(std::uint16_t id, core::ByteReader& in);
    /// Part 62: the FNV hash of the sub-hashes of the sections 112..118; 0 (outside the total) when the
    /// diplomacy is off.
    [[nodiscard]] std::uint64_t dipl_hash_part() const;
    // Religion sections 120..123 (world_religion_io.cpp).
    [[nodiscard]] bool religion_section_present(std::uint16_t id) const;
    void religion_write_sections(std::vector<StateSection>& sections) const;
    [[nodiscard]] const char* religion_read_section(std::uint16_t id, core::ByteReader& in);
    [[nodiscard]] std::uint64_t religion_hash_part() const;
    /// 16 -> 17: the E11 player list of section 48 becomes the GameSetup and is emptied.
    void game_migrate_player_list(std::string_view scenario);
    /// Appends the sections of the economy (nothing when it is off), ascending by id.
    void economy_write_sections(std::vector<StateSection>& sections) const;
    /// Reads one economy section into the tables. `closed_months` etc. come from the section 32 read
    /// before (ids ascend). Returns nullptr on success, otherwise a description of the damage; the
    /// invariants are checked by the caller once everything has been read.
    [[nodiscard]] const char* economy_read_section(std::uint16_t id, core::ByteReader& in);
    /// Migration 8 -> 9 (E9-T12): gives every dynasty the policy "default"; nothing without economy.
    void economy_migrate_policies();
    // Economy helpers (world_economy.cpp).
    void economy_add_dynasty_rows();
    /// Appends the economy rows of province `index`, which exists in ProvinceTable already: the
    /// people come from its population cache, the owner kind from its owner.
    void economy_add_province_rows(std::size_t index);
    void economy_remove_administrator(CharacterId id) noexcept;
    /// A skill or a trait of a character changed: the provinces he administers get their modifiers marked
    /// dirty (E9-T17; his profile may have changed).
    void economy_note_character_change(CharacterId id) noexcept;
    /// After the owner (or the kind of ownership) of a province changed: drops the administrator unless he
    /// belongs to the house of the new dynasty owner (E9 #242; the rule of AssignProvinceAdministrator).
    void economy_release_foreign_administrator(ProvinceId province) noexcept;
    /// What a posting of `amount` would really change on line `line` of `account` (see post_money).
    [[nodiscard]] economy::Kopecks preview_posting(std::size_t account,
                                                   std::size_t line,
                                                   economy::Kopecks amount,
                                                   bool chunks = false) const noexcept;
    /// Applies a posting to line `line` of account row `row` (what post_money and transfer end in).
    economy::Kopecks post_line(std::size_t row, std::size_t line, economy::Kopecks amount_kop);
    void check_economy_invariants(std::vector<std::string>& bad) const;

    TickCalendar calendar_;
    core::RngStreams rng_;
    std::uint32_t flags_ = 0;
    DynastyTable dynasties_;
    BranchTable branches_;
    ProvinceTable provinces_;
    CharacterTable characters_;
    std::vector<std::vector<CharacterId>> members_;             // per dynasty
    std::vector<std::uint32_t> member_pos_;                     // per character id, derived from members_
    std::vector<core::SparseSet<ProvinceId>> owned_provinces_;  // per dynasty
    std::vector<CharacterId> living_;                           // derived, ascending
    ScheduledQueue<LifeEvent> life_queue_;                      // derived
    std::vector<Pregnancy> pregnancies_;                        // by ascending mother id
    ScheduledQueue<CharacterId> labour_queue_;                  // derived: (due, mother) of the rows above
    ScheduledQueue<CharacterId> adult_queue_;                   // derived: 16th birthdays of the living
    std::uint64_t archive_sum_ = 0;                             // derived: sum of the hashes of archived rows
    std::map<DynastyId, std::vector<ChronicleEntry>> chronicles_;
    std::vector<OpinionRow> opinions_;               // nonempty holders, ascending id
    std::vector<StandingHistory> standing_history_;  // nonempty histories, ascending dynasty id
    family::State family_;                           // E8-T03: sparse family tables and counters
    events::State events_;                           // E11-T02: sparse event tables, empty without events
    events::ScopeRows event_scope_rows_;             // E11-T02: derived, never saved, hashed or compared
    court::State court_;                             // E10-T02: sparse court tables, empty without a court
    court::Indexes court_index_;                     // E10-T02: derived, never saved, hashed or compared
    InfluenceState influence_;                       // E10-T02: influence balances and log (influence-model)
    std::uint64_t crisis_rules_hash_ = 0;
    crisis::State crisis_;          // E12-T02: Realm and sparse crisis tables
    crisis::Indexes crisis_index_;  // E12-T02: derived, never saved, hashed or compared
    game::State game_;              // E30-T02: GameSetup, goals, key decisions, score snapshots
    std::uint64_t army_rules_hash_ = 0;
    army::State army_;          // E16-T02: ArmyMeta and the sparse army tables
    army::Indexes army_index_;  // E16-T02: derived, never saved, hashed or compared
    ai::State ai_;              // E17-T02: AiMeta and the sparse tables of the agents
    religion::State religion_;
    religion::ValidationContext religion_context_;
    std::vector<std::pair<Date, DynastyId>> religion_transitions_;  // Derived from pending rows.
    diplomacy::State diplomacy_;             // E15-T02: DiplomacyMeta and the sparse tables of the relations
    CooperationRules cooperation_rules_;     // Derived session balance, never saved or hashed.
    std::vector<FeudRow> feuds_;             // E7-T26: pairs of members, ascending (lo, hi)
    economy::EconomyState economy_;          // E9-T02: empty unless enable_economy() was called
    economy::EconomyHooks economy_hooks_;    // Session rules shared by snapshots, never saved or hashed.
    economy::ModifierCache modifier_cache_;  // E9-T17: derived, never saved, hashed or compared
};

}  // namespace pat::sim
