#pragma once

#include "pat/sim/entity_ids.hpp"

#include <cstdint>

namespace pat::sim {

class World;

namespace economy {
class Breakdown;
}

namespace diplomacy {

struct DiplomacyRules;

/// Codes of the opinion and fear explanations (diplomacy model section 12).
namespace opinion_term {
inline constexpr std::uint16_t kOpinion = 20000;
inline constexpr std::uint16_t kKin = 20001;
inline constexpr std::uint16_t kHead = 20002;
inline constexpr std::uint16_t kFaith = 20003;
inline constexpr std::uint16_t kModifiers = 20004;
inline constexpr std::uint16_t kTreaties = 20005;
inline constexpr std::uint16_t kOpinionClamp = 20006;
inline constexpr std::uint16_t kFirstModifier = 20010;
inline constexpr std::uint16_t kFirstTreaty = 20021;
inline constexpr std::uint16_t kFear = 20100;
inline constexpr std::uint16_t kHonor = 20101;
inline constexpr std::uint16_t kFavor = 20102;
inline constexpr std::uint16_t kFearClamp = 20103;
}  // namespace opinion_term

/// Directed opinion in [-100, 100]. Explanations use Points (Q16.16).
[[nodiscard]] std::int32_t relation_opinion(const World& world,
                                            const DiplomacyRules& rules,
                                            DynastyId a,
                                            DynastyId b,
                                            economy::Breakdown* out = nullptr);

/// Stored feud flag where there is a row, otherwise the live opinion threshold.
[[nodiscard]] bool in_feud(const World& world, const DiplomacyRules& rules, DynastyId a, DynastyId b);

/// The strength of proposer relative to respondent, in [-20, 20].
[[nodiscard]] std::int32_t
fear(const World& world, DynastyId respondent, DynastyId proposer, economy::Breakdown* out = nullptr);

/// Symmetric. A treaty counts from its start up to, but excluding, its end date.
[[nodiscard]] bool has_active_treaty(const World& world, DynastyId a, DynastyId b);

}  // namespace diplomacy
}  // namespace pat::sim
