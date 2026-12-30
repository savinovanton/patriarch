#pragma once

#include "pat/sim/economy/rules.hpp"
#include "pat/sim/entity_ids.hpp"

#include <cstdint>

// Policies of the dynasties (E9-T12, docs/dev/economy-model.md sections 8 and 17.7, GDD 03 section 9).
//
// A dynasty chooses a tax policy (4 levels in M1) and a recruit policy (3 levels) for ALL its
// provinces; the commands SetTaxPolicy and SetRecruitPolicy change the choice of the dynasty and
// nothing else (World::set_dynasty_tax_policy). The systems read the level a province is processed at
// through the functions below, at the moment the province is handled, so a command takes effect in the
// next monthly pass of each province (the stagger of section 7.2), never in the middle of a month.
//
// The level of a province, in this order:
//   1. a decree of the province itself (ProvinceEconomy::tax_policy / recruit_policy, when it is not
//      kPolicyDefault): reserved for scenarios, no command writes it;
//   2. the choice of the owner dynasty, when the province is held by a dynasty and it has chosen;
//   3. the `default_level` of the rules ("usual"): a dynasty that never chose, a province of the
//      crown, the Church, nobody or free people (imperial policies are the business of E12).
// So a province that changes hands follows its new owner at once, with no command and no bookkeeping.

namespace pat::sim {
class World;
}

namespace pat::sim::economy {

struct ProvinceReligionEffects;

/// Tells the world how many levels the policies of `rules` have, which is the range the commands
/// SetTaxPolicy and SetRecruitPolicy accept (World::set_economy_policy_levels). The system
/// `economy.provinces` does it every day, so a running game always follows its rules; call it
/// yourself to have the range right before the first tick (scenario builders, tests). A change to a
/// number that is already set is a no-op. Without economy: nothing.
void bind_policy_levels(World& world, const EconomyRules& rules) noexcept;

/// Initial house estates follow their dynasty until a local decree replaces either column.
/// Crown and other owner kinds keep their local policies. Unknown provinces are ignored.
void inherit_province_policies(World& world, ProvinceId province) noexcept;

/// A dynasty's chosen level, or the configured default when no choice exists.
[[nodiscard]] std::uint8_t
dynasty_tax_level(const World& world, const EconomyRules& rules, DynastyId dynasty) noexcept;
[[nodiscard]] std::uint8_t
dynasty_recruit_level(const World& world, const EconomyRules& rules, DynastyId dynasty) noexcept;

/// The tax policy level the province is processed at; unknown province or no economy: the default.
[[nodiscard]] std::uint8_t
effective_tax_level(const World& world, const EconomyRules& rules, ProvinceId province) noexcept;
/// The recruit policy level the province is processed at; same rules.
[[nodiscard]] std::uint8_t
effective_recruit_level(const World& world, const EconomyRules& rules, ProvinceId province) noexcept;

/// A read-only policy comparison on the current province snapshot. Taxes exclude production and
/// account saturation; unrest follows one mood step and one unrest step, with current control,
/// population and wealth. It does not advance administration, production, riots or time.
struct PolicyForecast {
    std::uint8_t tax = 0;
    std::uint8_t recruit = 0;
    Kopecks owner_tax_kop = 0;
    core::Fixed32 unrest{};
    core::Fixed32 target{};
    bool applies = false;
};

/// Proposed dynasty levels, resolved through the same province decrees and crisis rules as a slot.
/// An absent economy, unknown province, non-dynasty owner or invalid level returns an empty result.
[[nodiscard]] PolicyForecast forecast_policy(const World& world,
                                             const EconomyRules& rules,
                                             ProvinceId province,
                                             std::uint8_t tax,
                                             std::uint8_t recruit,
                                             const ProvinceReligionEffects* faith = nullptr);

}  // namespace pat::sim::economy
