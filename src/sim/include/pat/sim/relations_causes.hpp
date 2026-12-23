#pragma once

#include "pat/sim/relations_rules.hpp"
#include "pat/sim/world.hpp"

#include <span>
#include <string_view>

namespace pat::sim {
struct CommandContent;
namespace cmd {
struct AssignOffice;
}
}  // namespace pat::sim

namespace pat::sim::relations {

inline constexpr OpinionReason kHeirPassedOver = 41;
inline constexpr OpinionReason kOfficePassedOver = 43;
inline constexpr OpinionReason kFavouritism = 44;
inline constexpr OpinionReason kUnwantedMatch = 45;
inline constexpr OpinionReason kDefiedHead = 46;
inline constexpr OpinionReason kShamedHouse = 47;
inline constexpr OpinionReason kCompensated = 53;

/// Localisation key for a household cause in an opinion breakdown.
[[nodiscard]] std::string_view reason_key(OpinionReason reason) noexcept;

enum class CauseKind { OneOff, Pressure };

/// Deterministic target shared by compensating weddings and gifts.
[[nodiscard]] CharacterId strongest_enemy(const World& world, CharacterId member);

/// Remaining signed contribution admitted by a reason cap and the opinion bounds.
[[nodiscard]] core::Fixed32 cause_delta(const World& world,
                                        CharacterId holder,
                                        CharacterId target,
                                        OpinionReason reason,
                                        core::Fixed32 step,
                                        core::Fixed32 cap);

/// Adds a signed opinion contribution, limited by the absolute cap for its source.
/// One-off causes mark changed same-house pairs for daily assessment. Monthly pressure
/// is assessed in the same holder slot and is suppressed by truces when negative.
void apply_cause(World& world,
                 CharacterId holder,
                 CharacterId target,
                 OpinionReason reason,
                 core::Fixed32 step,
                 core::Fixed32 cap,
                 CauseKind kind = CauseKind::OneOff);

/// Applies cause 44 to the recipient's peers. The caller supplies prior recipients
/// of the same kind of favour.
void apply_favouritism(World& world,
                       const RelationsRules& rules,
                       CharacterId head,
                       CharacterId recipient,
                       std::span<const CharacterId> prior_recipients,
                       std::int32_t factor_permille = 1000);

/// Evaluate causes 43 and 44 before the grant changes the seat, traits, honour or petitions.
void apply_office_causes(World& world,
                         const CommandContent& content,
                         const cmd::AssignOffice& grant,
                         CharacterId emperor);

/// Evaluates a wedding from one participant's pre-wedding house and rank.
void apply_wedding_causes(World& world,
                          const RelationsRules& rules,
                          CharacterId member,
                          CharacterId spouse,
                          CharacterId head,
                          int spouse_rank_delta);

/// Applies an explicit act of defiance to the acting head's opinion of the member.
/// Use the configured weight for a wedding, or supply an event effect's delta.
void apply_defied_head(
    World& world, const RelationsRules& rules, CharacterId head, CharacterId member, core::Fixed32 delta);

/// Applies cause 47 for an attributable honor penalty from the member's act.
void apply_shamed_house(
    World& world, const RelationsRules& rules, CharacterId head, CharacterId member, int honor_delta);

}  // namespace pat::sim::relations
