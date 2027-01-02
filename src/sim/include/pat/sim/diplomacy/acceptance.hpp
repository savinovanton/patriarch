#pragma once

#include "pat/sim/diplomacy/tables.hpp"

#include <array>
#include <optional>
#include <span>

namespace pat::sim {
class World;
struct CommandContent;
namespace economy {
class Breakdown;
}
namespace diplomacy {
struct DiplomacyRules;

namespace accept_term {
inline constexpr std::uint16_t kScore = 20200;
inline constexpr std::uint16_t kOpinion = 20201;
inline constexpr std::uint16_t kTrust = 20202;
inline constexpr std::uint16_t kValue = 20203;
inline constexpr std::uint16_t kPower = 20204;
inline constexpr std::uint16_t kGoals = 20205;
inline constexpr std::uint16_t kEmperor = 20206;
inline constexpr std::uint16_t kRisk = 20207;
inline constexpr std::uint16_t kThreshold = 20250;
inline constexpr std::uint16_t kForecast = 20300;
}  // namespace accept_term

/// Value terms only; the depositor is relative to the original proposer/responder.
/// A claim supporter is the party outside the claimant's house.
struct TreatyTerms {
    std::uint16_t months = 0;
    std::int64_t amount_kop = 0;
    std::uint8_t depositor = 0;
    CharacterId claimant{};
    std::uint32_t treaty = 0;
    FavorKind favor_kind = FavorKind::None;
    bool operator==(const TreatyTerms&) const = default;
};

/// Borrowed, nonpersistent inputs. Content resolves E7 trait IDs and E12 claim strength.
/// Installed AI content supplies a live responder AiView for E17 goal affinity.
/// Without it an existing agent contributes zero; a house without an agent uses the fallback.
/// Forecasts disclose only the supplied public trait IDs, never the head's private set.
struct TreatyQuery {
    TreatyTerms terms{};
    const CommandContent* content = nullptr;
    std::span<const std::uint16_t> public_traits{};
};

enum class TreatyDenial : std::uint8_t {
    None,
    Disabled,
    NoHouse,
    BadTerms,
    KindDisabled,
    SystemOnly,
    Feud,
    Limit,
    NoEconomy,
    NoMoney,
    NoClaim,
    TreatyGone,
    NotBreakable,
};

struct TreatyFactor {
    std::uint16_t code = 0;
    std::int32_t value = 0;
    bool operator==(const TreatyFactor&) const = default;
};

struct TreatyDecision {
    Answer answer = Answer::Refuse;
    TreatyDenial denial = TreatyDenial::None;
    bool scored = false;  ///< A hard refusal has no score or top factors.
    std::int32_t score = 0;
    std::int32_t threshold = 0;
    std::array<TreatyFactor, 3> top{};
    /// Terms remain relative to the original parties. When creating the reversed
    /// round-1 offer, flip pledge.depositor so that the same house pays.
    std::optional<TreatyTerms> counter{};
};

/// Shared legality for original terms and counter candidates; never mutates the World.
[[nodiscard]] TreatyDenial validate_treaty_terms(const World& world,
                                                 const DiplomacyRules& rules,
                                                 DynastyId responder,
                                                 DynastyId proposer,
                                                 OfferKind kind,
                                                 const TreatyTerms& terms);

/// Integer arithmetic for valid terms, shared by authoritative decisions and forecasts.
/// The explanation has exactly seven additive first-level factors, in numeric-code order.
[[nodiscard]] std::int32_t treaty_accept_score(const World& world,
                                               const DiplomacyRules& rules,
                                               DynastyId responder,
                                               DynastyId proposer,
                                               OfferKind kind,
                                               const TreatyQuery& query,
                                               economy::Breakdown* out = nullptr);
[[nodiscard]] std::int32_t treaty_accept_threshold(const World& world,
                                                   const DiplomacyRules& rules,
                                                   DynastyId responder,
                                                   DynastyId proposer,
                                                   OfferKind kind,
                                                   const TreatyQuery& query,
                                                   economy::Breakdown* out = nullptr);

/// One deterministic decision; only round zero may produce one counteroffer.
[[nodiscard]] TreatyDecision evaluate_treaty(const World& world,
                                             const DiplomacyRules& rules,
                                             DynastyId responder,
                                             DynastyId proposer,
                                             OfferKind kind,
                                             const TreatyQuery& query,
                                             std::uint8_t round = 0,
                                             economy::Breakdown* out = nullptr);

enum class TreatyLikelihood : std::uint8_t { Unlikely, Uncertain, Likely };
struct TreatyForecast {
    std::int32_t score = 0;
    std::int32_t threshold = 0;
    TreatyLikelihood likelihood = TreatyLikelihood::Uncertain;
};

/// Shared player/AI-initiator preview (§7.5): excludes goals and archetype threshold.
/// Claim strength is evaluated with proposer visibility; no authoritative hidden inputs.
[[nodiscard]] TreatyForecast treaty_forecast(const World& world,
                                             const DiplomacyRules& rules,
                                             DynastyId proposer,
                                             DynastyId responder,
                                             OfferKind kind,
                                             const TreatyQuery& query,
                                             economy::Breakdown* out = nullptr);
}  // namespace diplomacy
}  // namespace pat::sim
