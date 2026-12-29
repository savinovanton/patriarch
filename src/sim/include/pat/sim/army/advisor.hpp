#pragma once

#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/march_forecast.hpp"
#include "pat/sim/army/siege_math.hpp"
#include "pat/sim/army/supply.hpp"

#include <optional>
#include <span>
#include <vector>

namespace pat::sim::army {

/// One decision can only use troops and objectives known to this side. No pointer here
/// can fetch additional information from the world or consume random numbers.
struct ArmySnapshot {
    struct Assault {
        ArmyId lead_army = 0;
        std::uint16_t win_pm = 0;
    };
    struct Unit {
        Army row;
        int martial = 0;
        bool can_deploy = false;
        bool can_disband = false;
    };
    struct Threat {
        ProvinceId province;
        Terrain terrain = Terrain::Plain;
        std::optional<Army> rebels;
        int martial = 0;
        std::optional<Fortress> fort;
        bool relevant = false;
        bool covered = false;
        /// Checked local assault using the complete investing force, captured without world access.
        std::optional<Assault> assault;
    };
    struct Approach {
        ArmyId army = 0;
        ProvinceId province;
        MarchForecast march;
        SupplyForecast supply;
    };
    Owner owner;
    Date departure = kNoDate;
    std::vector<Unit> units;
    std::vector<Threat> threats;
    std::vector<Approach> approaches;
    std::optional<cmd::RaiseArmy> muster;
    bool answer_call = false;
    bool protect_house = false;
};

/// The only world-facing part of the advisor. Its inputs also cover orders already queued today.
[[nodiscard]] ArmySnapshot
army_snapshot(const World&, const CommandContent&, Owner, std::span<const Command> pending = {});

class ArmyAdvisor {
public:
    ArmyAdvisor(const ArmySnapshot& facts, const ArmyRules& rules) : facts_(facts), rules_(rules) {}

    [[nodiscard]] bool threat(ProvinceId province) const;
    [[nodiscard]] std::optional<std::int32_t> eta_days(ArmyId army, ProvinceId target) const;
    [[nodiscard]] std::optional<SupplyForecast> supply_forecast(ArmyId army, ProvinceId target) const;
    [[nodiscard]] std::optional<BattleReport>
    estimate_battle(ArmyId attacker, ArmyId rebel, economy::Breakdown* probability = nullptr) const;
    [[nodiscard]] std::optional<SiegeWeek>
    estimate_siege(ArmyId army, ProvinceId province, economy::Breakdown* progress = nullptr) const;

private:
    const ArmySnapshot& facts_;
    const ArmyRules& rules_;
};

/// Shared by the background crown/house system and the E17 planner. No mutations or orders
/// for anyone else's troops. A house may apply further goal and action-budget constraints.
struct ArmyProposal {
    Command command;
    /// Present on a march against field forces or an assault of an invested fortress.
    std::optional<std::uint16_t> win_pm{};
};
[[nodiscard]] std::vector<ArmyProposal> propose_army_orders(const ArmySnapshot&, const ArmyRules&);
[[nodiscard]] std::vector<Command> propose_army_commands(const ArmySnapshot&, const ArmyRules&);

/// Explicitly installed in scenarios with military play. No effect on the existing alpha.
void install_army_ai_system(Simulation&);

}  // namespace pat::sim::army
