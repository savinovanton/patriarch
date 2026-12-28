#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/crisis_text.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <memory>

namespace pat::sim {
class Simulation;
namespace crisis {

/// The same clamped sum is used for authored contributions, the monthly projection and its receipt.
[[nodiscard]] std::int32_t stability_total(const CrisisBalance& balance,
                                           const std::array<std::int32_t, kStabilitySlots>& contributions);

/// Explain the recorded contributions without advancing the simulation or applying a second month.
/// Returns the adjustment required to reach the displayed total, in hundredths of a point.
[[nodiscard]] std::int32_t explain_stability(const CrisisBalance& balance,
                                             std::int32_t value_x100,
                                             const std::array<std::int32_t, kStabilitySlots>& contributions,
                                             economy::Breakdown& tree);

/// Packs the scenario's opening snapshot, excluding monthly cursors and simulation-owned counters.
[[nodiscard]] cmd::SetRealmState opening_realm_command(const Realm& opening);

/// Pure inputs supplied by E10-T15 (party_standing) and E12-T08 (claim_strength).
/// A producer must derive these from World, never retain evolving simulation state outside it.
struct PoliticalInputs {
    std::int32_t opposition_share_pm = 0;
    std::int32_t rival_claims = 0;
};

class PoliticalSource {
public:
    virtual ~PoliticalSource() = default;
    [[nodiscard]] virtual PoliticalInputs collect(const World& world, CharacterId heir) const = 0;
};

/// One collection pass over economy provinces/groups and dynasties. Values are hundredths unless
/// their suffix says otherwise. Missing economy is neutral; no placeholder economy is installed.
struct RealmAggregates {
    std::int32_t tax_above_default_x100 = 0;
    std::int32_t bankrupt_share_pm = 0;
    std::int32_t short_money_quotas = 0;
    std::int32_t recruit_above_default_x100 = 0;
    std::int32_t short_recruit_share_pm = 0;
    std::int32_t mood_x100 = 0;
    std::int32_t known_plots = 0;
    std::int32_t clarity_x100 = 0;
    StabilityReason clarity_reason = StabilityReason::None;
    PoliticalInputs politics;
    bool crown_deficit = false;
    std::uint32_t quota_cursor = 0;
};

/// Reuses one definition of known plots and opposition for stability and the unweighted phase check.
void collect_court_inputs(const World& world,
                          const CrisisRules& rules,
                          const CourtRules* court,
                          RealmAggregates& result);

[[nodiscard]] RealmAggregates collect_realm_aggregates(const World& world,
                                                       const CrisisRules& rules,
                                                       const economy::EconomyRules& economy,
                                                       const SuccessionRules& succession,
                                                       const PoliticalSource* politics = nullptr,
                                                       const CourtRules* court = nullptr);

struct AuthorityCalculation {
    std::int32_t authority_x100 = 0;
    std::uint32_t incident_cursor = 0;
};

/// Preview monthly authority through the newest incident. Event changes already applied by
/// SetRealmInput are part of the current authority; pass only additional events in event_delta_x100.
[[nodiscard]] AuthorityCalculation calculate_authority(const World& world,
                                                       const CrisisRules& rules,
                                                       std::int32_t event_delta_x100 = 0,
                                                       economy::Breakdown* explanation = nullptr);

struct StabilityCalculation {
    std::array<std::int32_t, kComponentCount> input_x100{};
    std::array<std::uint16_t, kComponentCount> reason{};
    std::array<std::int32_t, kStabilitySlots> target_x100{};
    std::array<std::int32_t, kStabilitySlots> contrib_x100{};
    std::int32_t stability_x100 = 0;
    std::int32_t delta_x100 = 0;
    std::uint8_t band = 0;
    std::int8_t crossed = 0;  ///< -1: down, +1: up, 0: unchanged
    [[nodiscard]] bool operator==(const StabilityCalculation&) const = default;
};

/// The authoritative calculation. Explanation pointers never affect the result. Component trees
/// explain clamped input r_i; the stability tree explains the smoothed displayed value.
[[nodiscard]] StabilityCalculation
calculate_stability(const Realm& realm,
                    const CrisisRules& rules,
                    const RealmAggregates& aggregates,
                    economy::Breakdown* stability = nullptr,
                    std::array<economy::Breakdown, kComponentCount>* components = nullptr);

/// Register after economy.settlement and court.favor, before event dispatch. The monthly pass
/// reads current party standings when the court is installed. Explicit PoliticalSource overrides win.
void install_monthly_system(Simulation& simulation,
                            std::shared_ptr<const CrisisRules> rules,
                            std::shared_ptr<const economy::EconomyRules> economy,
                            std::shared_ptr<const SuccessionRules> succession,
                            std::shared_ptr<const PoliticalSource> politics = {});

[[nodiscard]] core::Result<void, CommandError> validate_realm_command(const World& world,
                                                                      DynastyId actor,
                                                                      const cmd::SetRealmState& command,
                                                                      const CrisisRules* rules);
[[nodiscard]] core::Result<void, CommandError>
validate_realm_command(const World& world, DynastyId actor, const cmd::SetRealmInput& command);
/// Slot 4 inputs share a single clamp with the monthly penalties. An absolute
/// input replaces earlier events, but not the starting value used for the pull.
struct AuthorityBatch {
    std::int32_t initial_x100;
    std::int64_t delta_x100 = 0;
    bool transferred = false;
    bool legacy_changed = false;
    void record(const cmd::SetRealmInput& input);
};

void settle_monthly(const World& world,
                    const CrisisRules& rules,
                    const AuthorityBatch& batch,
                    cmd::SetRealmState& command);
void apply_realm_command(World& world, const cmd::SetRealmState& command);
void apply_realm_command(World& world, const cmd::SetRealmInput& command);

}  // namespace crisis
}  // namespace pat::sim
