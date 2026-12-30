#pragma once

#include "pat/sim/army/command_types.hpp"

#include <span>
#include <vector>

namespace pat::sim::army::assault {

/// Participants are sorted by ascending id and include lead, with at most kMaxArmies rows.
/// Copies the lead's identity and commander, combines troops and manpower-weighted attributes
/// (truncated once). Each combined branch must fit u32 (guaranteed by the world army bounds).
/// Attributes must have their ordinary valid ranges. Empty forces retain the lead's attributes.
[[nodiscard]] Army combine(std::span<const Army> units, ArmyId lead);

/// MIL-A4 rebel defender: one quarter infantry, remaining irregulars; quality 20, experience 5,
/// morale 7000 and supply 10000. Synthetic id zero has no commander or noble owner.
[[nodiscard]] Army garrison(const Fortress&);

/// Splits each branch independently in proportion to its troops, using largest remainders and
/// smaller army ids for ties. Inputs are sorted by id; losses must not exceed the branch total.
/// Includes every input id, even with no losses, and preserves each requested branch total exactly.
[[nodiscard]] std::vector<cmd::SiegeLoss> split(std::span<const Army> units, const Composition& losses);

}  // namespace pat::sim::army::assault
