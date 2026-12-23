#pragma once

#include "pat/sim/kinship.hpp"
#include "pat/sim/marriage_rules.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace pat::sim {

/// Stable reason codes (marriage-succession-model section 7.3). Only append new codes.
enum class MarriageDenial : std::uint16_t {
    NotAlive = 1,
    SamePerson = 2,
    SameSex = 3,
    SameHouse = 4,
    GroomTooYoung = 10,
    BrideTooYoung = 11,
    TooYoungToBetroth = 12,
    AlreadyMarried = 20,
    Betrothed = 21,
    InNegotiation = 22,
    Tonsured = 23,
    Disowned = 24,
    MarriageLimit = 25,
    PreviouslyMarried = 26,
    Mourning = 27,
    Pregnant = 28,
    BloodKinship = 30,
    BloodKinshipDispensable = 31,
    Affinity = 32,
    SpiritualKinship = 33,
    FaithMismatch = 40,
    ChurchConsentRequired = 41,  // Reserved for E31.
    NotYourMember = 60,
    HouseBusy = 61,
    InsufficientFunds = 62,
    DuplicateNegotiation = 63,
    RecentlyRefused = 64,
    NegotiationNotFound = 65,
    NotInitiator = 66,
    NoActingHead = 67,
    TableFull = 68,
    BetrothalNotFound = 70,
    NotBetrothalParty = 71,
    NotMarried = 80,
    CannotTonsureHead = 81,
    NotYourSpouse = 82,
    HouseChanged = 83,
    NoAnswer = 84,
    PlayerInboxClosed = 85,
    PlayerInboxFull = 86,
    FeudRefusal = 87,
};

/// Unique reasons in ascending numeric order. No reason is lost to a fixed-capacity buffer.
using MarriageDenials = std::vector<MarriageDenial>;

/// Read-only content adapter for E31. Missing/empty house faith entries mean "orthodox".
/// The caller owns the strings and the span for the lifetime of this policy. With E31 enabled,
/// ChurchFaithPolicy reads the current snapshot instead of the starting house strings.
class FaithPolicy {
public:
    explicit FaithPolicy(std::span<const std::string_view> faith_by_house = {})
        : faith_by_house_(faith_by_house) {}
    virtual ~FaithPolicy() = default;

    [[nodiscard]] virtual bool allows(const World& world, CharacterId a, CharacterId b) const;
    [[nodiscard]] virtual std::string_view faith_of(DynastyId house) const noexcept;

private:
    std::span<const std::string_view> faith_by_house_;
};

struct MarriageCheckOptions {
    bool as_betrothal = false;
    bool dispensation = false;
    /// Invalid = a system checking both houses. A house checks Disowned only for its own members.
    DynastyId actor;
    /// Rechecking a pending answer ignores only this negotiation, never another engagement.
    family::NegotiationId ignore_negotiation = 0;
    /// A wedding rechecks its own participants while retaining other engagement denials.
    family::BetrothalId ignore_betrothal = 0;
    /// A start scenario checks ages at the declared wedding date, using the family as assembled
    /// so far. Gameplay uses today.
    std::optional<Date> wedding_date = std::nullopt;
};

/// Reuses the fixed member's eligibility and bounded kinship facts across a read-only request.
/// check() uses the same denial rules as check_marriage(); the fixed member is the groom when male,
/// otherwise the bride. The World, rules and faith policy must remain unchanged while in use.
class MarriageCheckContext {
public:
    MarriageCheckContext(const World& world,
                         const MarriageRules& rules,
                         CharacterId member,
                         MarriageCheckOptions options = {},
                         const FaithPolicy* faith = nullptr);
    ~MarriageCheckContext();
    MarriageCheckContext(const MarriageCheckContext&) = delete;
    MarriageCheckContext& operator=(const MarriageCheckContext&) = delete;
    [[nodiscard]] MarriageDenials check(CharacterId other, KinResult* kinship = nullptr);
    /// Whole years in this snapshot, reused by check(); zero for unknown ids.
    [[nodiscard]] std::int32_t age_of(CharacterId person);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Adult eligibility for a bounded scan. It reuses the proposer's individual check and the most
/// recent candidate's check without indexing the full pedigree. The read-only inputs must stay fixed.
class AdultMarriageEligibility {
public:
    AdultMarriageEligibility(const World& world,
                             const MarriageRules& rules,
                             CharacterId member,
                             DynastyId actor,
                             const FaithPolicy* faith);

    [[nodiscard]] bool member_available() const noexcept { return member_available_; }
    [[nodiscard]] bool candidate_available(CharacterId other) const;
    [[nodiscard]] bool allows(CharacterId other) const;

private:
    const World& world_;
    const MarriageRules& rules_;
    CharacterId member_;
    DynastyId actor_;
    const FaithPolicy* faith_;
    bool member_available_;
    mutable std::optional<kin::AncestorDistances> member_line_;
    mutable CharacterId candidate_;
    mutable bool candidate_available_ = false;
};

/// Bounded family queries, including archived relatives. Zero degrees mean no detected relation.
[[nodiscard]] KinResult kinship_for_marriage(const World& world, CharacterId a, CharacterId b);

/// The first day on which mourning no longer bars marriage, or kNoDate without a widowhood date.
[[nodiscard]] Date mourning_until(const MarriageRules& rules, Sex sex, Date widowed_on) noexcept;

/// Individual eligibility before a house has chosen a partner. Disownment is checked for the acting
/// house (the person's own house by default). Pair and spending checks happen separately.
[[nodiscard]] bool
can_seek_marriage(const World& world, const MarriageRules& rules, CharacterId member, DynastyId actor = {});
[[nodiscard]] bool can_seek_betrothal(const World& world, const MarriageRules& rules, CharacterId member);

/// Pure, complete eligibility query. Known archived people still contribute their retained facts.
/// unknown ids contribute NotAlive and are never indexed. No random draws, payments or mutations.
/// Rules must pass validate(); M1 keeps the structural sex and house restrictions enabled.
/// With dispensation only BloodKinshipDispensable is removed; envoy_cost() prices it separately.
/// When supplied, kinship receives the same result used for the denials (zero for unknown people).
[[nodiscard]] MarriageDenials check_marriage(const World& world,
                                             const MarriageRules& rules,
                                             CharacterId groom,
                                             CharacterId bride,
                                             MarriageCheckOptions options = {},
                                             const FaithPolicy* faith = nullptr,
                                             KinResult* kinship = nullptr);

/// The unavailable-candidate label prioritizes engagement, marriage, mourning and tonsure, then
/// chooses the smallest remaining code. The complete set remains unchanged.
[[nodiscard]] std::optional<MarriageDenial> candidate_denial(const MarriageDenials& denials);

/// Stable localisation key; an unknown/unissued number has no key. Texts are provided by E8-T07.
[[nodiscard]] std::string_view marriage_denial_key(MarriageDenial reason) noexcept;

}  // namespace pat::sim
