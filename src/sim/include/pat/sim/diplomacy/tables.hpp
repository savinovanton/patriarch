#pragma once

#include "pat/sim/date.hpp"
#include "pat/sim/entity_ids.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <tuple>
#include <utility>
#include <vector>

// World-owned state of the diplomacy between houses (E15-T02, docs/dev/diplomacy-model.md sections 3, 4 and
// 16, ADR-0014): the DiplomacyMeta singleton, the relations "house -> house" with their opinion modifiers,
// the treaties, the open offers, the favours owed and the ring of the diplomacy journal. Every table is
// declared here at once so that the logic of E15-T05 and later and the save of E15-T03 (sections 112...118,
// hash part 62) do not change the layout. A world whose diplomacy is not enabled (Meta::enabled == 0) has
// the default state and hashes as before. World owns every mutation and every bound and reference check;
// these types contain no rules. The numbers of the enumerations are stable: the save stores them.

namespace pat::sim::diplomacy {

// ---- bounds (section 4) ----------------------------------------------------------------------------------

/// Relation rows "a -> b" per house a (the hard ceiling; the balance may lower it).
inline constexpr std::size_t kMaxRelationsPerHouse = 40;
inline constexpr std::size_t kMaxRelationRows = 4096;
/// Opinion modifiers per relation (the hard ceiling).
inline constexpr std::size_t kMaxModsPerRelation = 6;
inline constexpr std::size_t kMaxTreaties = 512;
/// Active treaties of one house (the hard ceiling), of every kind together.
inline constexpr std::size_t kMaxTreatiesPerHouse = 8;
inline constexpr std::size_t kMaxOffers = 256;
/// Open offers between two houses, in either direction.
inline constexpr std::size_t kMaxOffersPerPair = 3;
/// Open offers of treaties that AI houses made to the house of the player (and from one house).
inline constexpr std::size_t kMaxPlayerInbox = 2;
inline constexpr std::size_t kMaxOffersPerAiHouse = 1;
inline constexpr std::size_t kMaxFavorRows = 512;
/// Favours one house owes another (the hard ceiling).
inline constexpr std::uint8_t kMaxFavorsOwed = 3;
/// Records of the diplomacy journal (one ring for the whole world).
inline constexpr std::size_t kLogRing = 64;
inline constexpr std::uint8_t kMaxMonths = 120;
inline constexpr std::int32_t kMaxOpinion = 100;
inline constexpr std::uint8_t kMaxTrust = 100;
inline constexpr std::uint8_t kDefaultTrust = 50;
/// The largest sum of a pledge or a favour in kopecks (10^10 roubles; the balance caps them far lower).
inline constexpr std::int64_t kMaxAmountKop = 1'000'000'000'000;

// ---- enumerations (numeric values are stable) ------------------------------------------------------------

/// 5...15 are reserved for M2 (trade, patronage, settlement, passage).
enum class TreatyKind : std::uint8_t {
    None = 0,
    Alliance = 1,
    Pledge = 2,
    MarriagePact = 3,
    ClaimSupport = 4
};
inline constexpr std::uint8_t kLastTreatyKind = 4;

/// 1...4 are the TreatyKind to conclude; 17 asks to end a treaty by agreement.
enum class OfferKind : std::uint8_t {
    None = 0,
    Alliance = 1,
    Pledge = 2,
    MarriagePact = 3,
    ClaimSupport = 4,
    Favor = 16,
    Dissolve = 17,
};

/// 2...7 are reserved for M2 (vote, endorse, support_suit).
enum class FavorKind : std::uint8_t { None = 0, Credit = 1 };
inline constexpr std::uint8_t kLastFavorKind = 7;

enum class Answer : std::uint8_t { None = 0, Accept = 1, Refuse = 2, Counter = 3 };

enum class TreatyEnd : std::uint8_t {
    None = 0,
    Expired = 1,
    Mutual = 2,
    TiesEnded = 3,
    ClaimGone = 4,
    HouseExtinct = 5,
    Breach = 6,
};

enum class BreachCause : std::uint8_t {
    None = 0,
    BreakTreaty = 1,
    Tonsure = 2,
    BreakBetrothal = 3,
    Denounce = 4,
    SupportWithdrawn = 5,
    SupportSwitched = 6,
    Event = 7,
};

/// The reasons of the opinion modifiers (their own space, not the OpinionReason of E7): 10...99 are
/// reserved for E15, 100...199 are for the events of E11 (the key lies in the data of the event).
enum class RelationReason : std::uint16_t {
    None = 0,
    Gift = 1,
    FavorGranted = 2,
    Ingratitude = 3,
    OfferRefused = 4,
    TreatyHonoured = 5,
    TreatyBroken = 6,
    Denounced = 7,
    FalseDenunciation = 8,
    Scenario = 9,
};
inline constexpr std::uint16_t kFirstRelationReason = 1;
inline constexpr std::uint16_t kLastRelationReason = 199;

/// What a record of the journal tells (section 4.7).
enum class LogKind : std::uint8_t {
    None = 0,
    OfferMade = 1,
    Accepted = 2,
    Refused = 3,
    Countered = 4,
    NoAnswer = 5,
    Withdrawn = 6,
    Void = 7,  ///< param: the OfferKind of an offer that went empty
    Signed = 8,
    Ended = 9,    ///< param: the TreatyEnd
    Broken = 10,  ///< param: the BreachCause
    Gift = 11,
    FavorGranted = 12,
    FeudOn = 13,
    FeudOff = 14,
    PactSkipped = 15,
    RelationSkipped = 16,
};
inline constexpr std::uint8_t kLastLogKind = 16;

/// Meta::flags.
inline constexpr std::uint8_t kAiMayOfferToPlayer = 1U << 0;
inline constexpr std::uint8_t kMetaFlagMask = kAiMayOfferToPlayer;

/// RelationRow::flags (bits 1...3 are reserved: the level of a feud and the revenge by inheritance, M2).
inline constexpr std::uint8_t kRelationFeud = 1U << 0;
inline constexpr std::uint8_t kRelationFlagMask = kRelationFeud;

/// TreatyRow::flags: bit 0 is always set in M1 (the secret treaties are M2, E14); bit 1 says the support of a
/// claim has been put out (claim_support).
inline constexpr std::uint8_t kTreatyPublic = 1U << 0;
inline constexpr std::uint8_t kTreatySupportPut = 1U << 1;
inline constexpr std::uint8_t kTreatyFlagMask = kTreatyPublic | kTreatySupportPut;

// ---- DiplomacyMeta (section 4.1) -------------------------------------------------------------------------

struct Meta {
    std::uint8_t enabled = 0;  ///< set by the scenario (World::enable_diplomacy)
    std::uint8_t flags = 0;
    std::uint32_t next_treaty_id = 1;
    std::uint32_t next_offer_id = 1;
    std::uint32_t log_seq = 0;  ///< the number of the last record of the journal (0: none yet)
    std::uint32_t signed_count = 0;
    std::uint32_t broken = 0;
    std::uint32_t refused = 0;
    std::uint32_t expired = 0;

    [[nodiscard]] bool operator==(const Meta&) const = default;
};

/// The counters of the telemetry of Meta (they only grow).
enum class Counter : std::uint8_t { Signed = 0, Broken = 1, Refused = 2, Expired = 3 };

// ---- RelationTable (section 4.2) -------------------------------------------------------------------------

/// "How house `a` regards house `b`". A row exists when there is a modifier, a trust other than the default,
/// a feud, a date in the future, a treaty, a favour owed or an open offer between the two.
struct RelationRow {
    DynastyId a;
    DynastyId b;
    std::uint8_t trust = kDefaultTrust;  ///< 0...100
    std::uint8_t flags = 0;
    Date gift_ready = kNoDate;     ///< `a` cannot give `b` a gift before this day
    Date propose_ready = kNoDate;  ///< `a` cannot send `b` an offer before this day
    Date created = kNoDate;

    [[nodiscard]] std::pair<DynastyId, DynastyId> key() const noexcept { return {a, b}; }
    [[nodiscard]] bool operator==(const RelationRow&) const = default;
};

// ---- RelationModTable (section 4.3) ----------------------------------------------------------------------

/// A decaying modifier of the opinion of `a` about `b`. The slots of a pair are 0...n-1 in the order of
/// adding; the value now is initial * months_left / months_total, truncated towards zero.
struct RelationMod {
    DynastyId a;
    DynastyId b;
    std::uint8_t slot = 0;
    std::uint16_t reason = 0;  ///< RelationReason
    std::int16_t initial = 0;  ///< -100...100
    std::uint8_t months_total = 1;
    std::uint8_t months_left = 1;
    Date since = kNoDate;

    [[nodiscard]] std::tuple<DynastyId, DynastyId, std::uint8_t> key() const noexcept { return {a, b, slot}; }
    [[nodiscard]] std::pair<DynastyId, DynastyId> pair() const noexcept { return {a, b}; }
    [[nodiscard]] bool operator==(const RelationMod&) const = default;
};

/// The value of a modifier now (section 4.3).
[[nodiscard]] constexpr std::int32_t mod_value(const RelationMod& mod) noexcept {
    return mod.months_total == 0
               ? 0
               : static_cast<std::int32_t>(mod.initial) * mod.months_left / mod.months_total;
}

// ---- TreatyTable (section 4.4) ---------------------------------------------------------------------------

struct TreatyRow {
    std::uint32_t id = 0;  ///< issued by the meta (World::add_treaty)
    TreatyKind kind = TreatyKind::Alliance;
    DynastyId a;  ///< the initiator (pledge: who pays; claim_support: the supporter)
    DynastyId b;
    Date start = kNoDate;
    Date end = kNoDate;           ///< kNoDate only for marriage_pact
    std::int64_t amount_kop = 0;  ///< the pledge held by the crown, otherwise 0
    CharacterId claimant;         ///< claim_support, otherwise empty
    CharacterId person_a;         ///< the first pair of the betrothal or marriage behind marriage_pact
    CharacterId person_b;
    std::uint8_t flags = kTreatyPublic;

    [[nodiscard]] bool operator==(const TreatyRow&) const = default;
};

// ---- OfferTable (section 4.5) ----------------------------------------------------------------------------

/// An open request: a treaty to conclude, a favour, the end of a treaty by agreement. A row that is
/// answered, withdrawn or gone empty is removed (the outcome stays in the journal).
struct OfferRow {
    std::uint32_t id = 0;  ///< issued by the meta (World::add_offer)
    OfferKind kind = OfferKind::Alliance;
    DynastyId from;
    DynastyId to;
    std::uint16_t months = 0;  ///< the term of the treaty; 0 for favour, dissolve and marriage_pact
    std::int64_t amount_kop = 0;
    std::uint8_t depositor = 0;  ///< pledge: 0 `from` pays, 1 `to` pays
    CharacterId claimant;
    std::uint32_t treaty = 0;  ///< dissolve: which treaty
    FavorKind favor_kind = FavorKind::None;
    Date created = kNoDate;
    Date answer_on = kNoDate;  ///< the day the answerer decides
    std::uint8_t round = 0;    ///< 0 the first offer, 1 the counter (no more rounds)

    [[nodiscard]] bool operator==(const OfferRow&) const = default;
};

// ---- FavorTable (section 4.6) ----------------------------------------------------------------------------

/// `debtor` owes `creditor` `count` favours (1...3); a row with none is removed.
struct FavorRow {
    DynastyId debtor;
    DynastyId creditor;
    std::uint8_t count = 1;
    Date since = kNoDate;  ///< the first debt that is still open

    [[nodiscard]] std::pair<DynastyId, DynastyId> key() const noexcept { return {debtor, creditor}; }
    [[nodiscard]] bool operator==(const FavorRow&) const = default;
};

// ---- DiplomacyLog (section 4.7) --------------------------------------------------------------------------

/// One record of the ring of kLogRing records. `seq` comes from Meta::log_seq. The source of the on-action
/// 140...145 (E11), of the feed of rumours (M2) and of the dev window.
struct LogEntry {
    std::uint32_t seq = 0;
    Date date = kNoDate;
    LogKind kind = LogKind::OfferMade;
    DynastyId a;
    DynastyId b;
    std::uint32_t ref = 0;               ///< the treaty or the offer (it may have gone since: it is history)
    std::uint16_t param = 0;             ///< the kind, the end or the breach, see LogKind
    std::array<std::uint16_t, 3> top{};  ///< codes of Breakdown of the three main factors

    [[nodiscard]] bool operator==(const LogEntry&) const = default;
};

// ---- the state -------------------------------------------------------------------------------------------

struct State {
    Meta meta;
    std::vector<RelationRow> relations;  ///< by (a, b)
    std::vector<RelationMod> mods;       ///< by (a, b, slot)
    std::vector<TreatyRow> treaties;     ///< by id
    std::vector<OfferRow> offers;        ///< by id
    std::vector<FavorRow> favors;        ///< by (debtor, creditor)
    std::vector<LogEntry> log;           ///< by seq, the ring

    [[nodiscard]] bool operator==(const State&) const = default;
};

}  // namespace pat::sim::diplomacy
