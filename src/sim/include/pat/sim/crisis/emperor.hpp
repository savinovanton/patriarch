#pragma once

#include "pat/sim/court/commands.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/succession_rules.hpp"
#include "pat/sim/system.hpp"

#include <functional>
#include <memory>

namespace pat::sim::crisis {

/// The throne, rather than a regent acting for the crown house, determines the sovereign at court.
class RealmEmperorSource final : public EmperorSource {
public:
    [[nodiscard]] CharacterId current(const World& world) const override;

    /// The regent acts for the sovereign during the sovereign's E8 regency.
    [[nodiscard]] CharacterId actor(const World& world) const;
    /// The first candidate in the E8 succession order while the throne is occupied.
    [[nodiscard]] CharacterId heir(const World& world,
                                   const SuccessionRules& rules = SuccessionRules::defaults()) const;
};

/// The decisions about claims and interregnum belong to E12-T08. Its handler must queue the
/// succession at the next command boundary. It can also resume from the just-deceased realm row.
using EmperorDeathHandler = std::function<void(const World&, TickContext&, CharacterId)>;

/// Install before the monthly crisis system. The scenario supplies Realm::protect_until.
void install_emperor_system(Simulation& simulation,
                            std::shared_ptr<const CrisisRules> rules,
                            EmperorDeathHandler handoff);

[[nodiscard]] core::Result<void, CommandError> validate_illness(const World& world,
                                                                DynastyId actor,
                                                                const cmd::SetRealmState& command,
                                                                const CommandContent& content);
void apply_illness(World& world, const cmd::SetRealmState& command);

}  // namespace pat::sim::crisis
