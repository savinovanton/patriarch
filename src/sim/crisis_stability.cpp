#include "pat/core/assert.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/economy/policy.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <numeric>

namespace pat::sim::crisis {
namespace {

constexpr std::int64_t kFixedScale = core::Fixed32::one_raw;

std::int64_t points_raw(std::int32_t hundredths) {
    return core::Fixed32::from_ratio(hundredths, 100).raw();
}

std::int32_t bounded(std::int64_t value) {
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(value, -kMaxPointsX100, kMaxPointsX100));
}

std::uint8_t stability_band(std::int32_t stability, std::uint8_t current, const CrisisBalance& b) {
    const std::array<std::int32_t, 3> thresholds{
        b.bands_order_min * 100, b.bands_tension_min * 100, b.bands_crisis_min * 100};
    while (current < kMaxStabilityBand && stability < thresholds[current]) {
        ++current;
    }
    while (current > 0 && stability >= thresholds[current - 1] + b.stability_band_up_margin * 100) {
        --current;
    }
    return current;
}

std::array<std::int32_t, kStabilitySlots> glide(const std::array<std::int32_t, kStabilitySlots>& previous,
                                                const std::array<std::int32_t, kStabilitySlots>& target,
                                                std::int32_t cap) {
    std::array<std::int64_t, kStabilitySlots> difference{};
    std::int64_t total = 0;
    for (std::size_t i = 0; i < difference.size(); ++i) {
        difference[i] = static_cast<std::int64_t>(target[i]) - previous[i];
        total += difference[i];
    }
    if (std::abs(total) <= cap) {
        return target;
    }
    auto result = previous;
    std::int32_t applied = 0;
    for (std::size_t i = 0; i < result.size(); ++i) {
        const auto step = static_cast<std::int32_t>(difference[i] * cap / std::abs(total));
        result[i] += step;
        applied += step;
    }
    // At most eight hundredths were lost by truncation. Deterministic largest-difference order;
    // negative rounding residuals need the opposite direction even when the total is positive.
    auto remainder = static_cast<std::int32_t>(total > 0 ? cap : -cap) - applied;
    std::array<std::size_t, kStabilitySlots> order{};
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::ranges::sort(order, [&](std::size_t a, std::size_t b) {
        return std::abs(difference[a]) != std::abs(difference[b])
                   ? std::abs(difference[a]) > std::abs(difference[b])
                   : a < b;
    });
    while (remainder != 0) {
        for (const auto i : order) {
            if (remainder == 0) {
                break;
            }
            if ((difference[i] > 0) == (total > 0) && difference[i] != 0) {
                const auto unit = remainder > 0 ? 1 : -1;
                result[i] += unit;
                remainder -= unit;
            }
        }
    }
    PAT_ASSERT(remainder == 0, "stability glide must preserve the exact capped sum");
    return result;
}

cmd::SetRealmState
monthly_command(const World& world, const CrisisRules& rules, const RealmAggregates& aggregates) {
    const auto& realm = world.crisis().realm;
    const auto result = calculate_stability(realm, rules, aggregates);
    cmd::SetRealmState command;
    command.stability_x100 = result.stability_x100;
    command.delta_x100 = result.delta_x100;
    command.contrib_x100 = result.contrib_x100;
    command.target_x100 = result.target_x100;
    command.reason = result.reason;
    command.band = result.band;
    command.crossed = result.crossed;
    command.authority_x100 = realm.authority_x100;
    command.war_fatigue_x100 = realm.war_fatigue_x100;
    command.church_conflict_x100 = realm.church_conflict_x100;
    command.external_pressure_x100 = realm.external_pressure_x100;
    command.purge_heat_x100 = realm.purge_heat_x100;
    command.last_calc = world.today();
    command.quota_cursor = aggregates.quota_cursor;
    command.incident_cursor = realm.incident_cursor;  // T07 owns riot/authority consumption.
    return command;
}

class MonthlySystem final : public System {
public:
    MonthlySystem(std::shared_ptr<const CrisisRules> rules,
                  std::shared_ptr<const economy::EconomyRules> economy,
                  std::shared_ptr<const SuccessionRules> succession,
                  std::shared_ptr<const PoliticalSource> politics)
        : rules_(std::move(rules)), economy_(std::move(economy)), succession_(std::move(succession)),
          politics_(std::move(politics)) {}
    std::string_view name() const override { return "crisis.monthly"; }
    Cadence cadence() const override { return Cadence::Monthly; }
    void run(World& world, TickContext& context) override {
        const auto& realm = world.crisis().realm;
        if (!realm.enabled || (realm.last_calc != kNoDate && realm.last_calc.year() == context.date.year() &&
                               realm.last_calc.month() == context.date.month())) {
            return;
        }
        const auto aggregates =
            collect_realm_aggregates(world, *rules_, *economy_, *succession_, politics_.get());
        context.emit(Command{{}, monthly_command(world, *rules_, aggregates)});
    }

private:
    std::shared_ptr<const CrisisRules> rules_;
    std::shared_ptr<const economy::EconomyRules> economy_;
    std::shared_ptr<const SuccessionRules> succession_;
    std::shared_ptr<const PoliticalSource> politics_;
};

core::Result<void, CommandError> deny(Rejection reason, const char* text) {
    return core::Result<void, CommandError>::err({reason, text});
}

}  // namespace

RealmAggregates collect_realm_aggregates(const World& world,
                                         const CrisisRules& rules,
                                         const economy::EconomyRules& economy_rules,
                                         const SuccessionRules& succession,
                                         const PoliticalSource* politics) {
    RealmAggregates result;
    const auto& realm = world.crisis().realm;
    const auto& b = rules.balance;
    result.quota_cursor = realm.quota_cursor;
    if (world.economy_present()) {
        const auto& state = world.economy();
        const std::array<std::int32_t, economy::kGroupCount> estate_weights{b.components_estate_nobles,
                                                                            b.components_estate_clergy,
                                                                            b.components_estate_townsfolk,
                                                                            b.components_estate_peasants,
                                                                            b.components_estate_cossacks,
                                                                            0};
        std::int64_t people = 0, taxes = 0, recruits = 0, mood = 0, mood_weight = 0;
        for (std::size_t p = 0; p < world.provinces().size(); ++p) {
            const auto province = ProvinceId(static_cast<std::uint32_t>(p));
            const auto population = static_cast<std::int64_t>(world.population_persons(province));
            people += population;
            taxes += population * (economy::effective_tax_level(world, economy_rules, province) -
                                   economy_rules.tax.default_level);
            recruits += population * (economy::effective_recruit_level(world, economy_rules, province) -
                                      economy_rules.recruit.default_level);
            for (std::size_t g = 0; g < economy::kGroupCount; ++g) {
                const auto row = p * economy::kGroupCount + g;
                const auto weight = static_cast<std::int64_t>(state.groups.size[row]) * estate_weights[g];
                mood +=
                    weight * (static_cast<std::int64_t>(state.groups.mood[row].raw()) * 100 / kFixedScale);
                mood_weight += weight;
            }
        }
        if (people > 0) {
            result.tax_above_default_x100 = static_cast<std::int32_t>(taxes * 100 / people);
            result.recruit_above_default_x100 = static_cast<std::int32_t>(recruits * 100 / people);
        }
        if (mood_weight > 0) {
            result.mood_x100 = static_cast<std::int32_t>(mood / mood_weight);
        }
        const auto bankrupt = std::count(state.dynasties.bankrupt.begin(), state.dynasties.bankrupt.end(), 1);
        if (state.dynasties.size() > 0) {
            result.bankrupt_share_pm = static_cast<std::int32_t>(bankrupt * 1000 / state.dynasties.size());
        }
        const auto month = world.today().year() * 12 + world.today().month() - 1;
        std::int32_t recruit_quotas = 0, short_recruits = 0;
        for (std::size_t i = 0; i < state.outcomes.size(); ++i) {
            result.quota_cursor = std::max(result.quota_cursor, state.outcomes.seq[i]);
            const auto date = state.outcomes.settled_on[i];
            const auto age = month - (date.year() * 12 + date.month() - 1);
            if (age < 0 || age > 2 || date > world.today()) {
                continue;
            }
            const bool shortfall = (state.outcomes.flags[i] & economy::kQuotaOutcomeShort) != 0;
            if (state.outcomes.kind[i] == static_cast<std::uint8_t>(economy::QuotaKind::Money)) {
                result.short_money_quotas += shortfall;
            } else {
                ++recruit_quotas;
                short_recruits += shortfall;
            }
        }
        if (recruit_quotas > 0) {
            result.short_recruit_share_pm = short_recruits * 1000 / recruit_quotas;
        }
        result.crown_deficit = world.treasury(economy::AccountRef::crown()) < 0;
    }
    for (const auto& plot : world.crisis().plots) {
        result.known_plots += plot.known != 0;
    }
    CharacterId heir;
    if (!realm.emperor.valid()) {
        result.clarity_x100 = b.components_clarity_vacant * 100;
        result.clarity_reason = StabilityReason::ThroneVacant;
    } else if (world.family_dispute(realm.throne_house) != nullptr) {
        result.clarity_x100 = b.components_clarity_dispute * 100;
        result.clarity_reason = StabilityReason::ThroneDisputed;
    } else {
        const auto resolved = resolve_successor(world, succession, realm.throne_house, realm.emperor);
        heir = resolved.winner;
        if (resolved.dispute) {
            result.clarity_x100 = b.components_clarity_dispute * 100;
            result.clarity_reason = StabilityReason::ThroneDisputed;
        } else if (!heir.valid()) {
            result.clarity_x100 = b.components_clarity_none * 100;
            result.clarity_reason = StabilityReason::NoHeirs;
        } else if (resolved.minor) {
            result.clarity_x100 = b.components_clarity_minor * 100;
            result.clarity_reason = StabilityReason::HeirMinor;
        } else {
            const auto law = world.dynasties().succession_law[realm.throne_house.index()];
            const bool appointed = law == SuccessionLaw::Appointment;
            const bool lineage = law == SuccessionLaw::Majorat || law == SuccessionLaw::Minorat ||
                                 law == SuccessionLaw::Partition;
            result.clarity_x100 = (appointed ? b.components_clarity_appointed
                                   : lineage ? b.components_clarity_lawful_adult
                                             : 0) *
                                  100;
            result.clarity_reason = appointed ? StabilityReason::HeirAppointed
                                    : lineage ? StabilityReason::HeirLawful
                                              : StabilityReason::None;
        }
    }
    if (politics != nullptr) {
        result.politics = politics->collect(world, heir);
    }
    return result;
}

StabilityCalculation calculate_stability(const Realm& realm,
                                         const CrisisRules& rules,
                                         const RealmAggregates& a,
                                         economy::Breakdown* stability,
                                         std::array<economy::Breakdown, kComponentCount>* components) {
    StabilityCalculation result;
    const auto& b = rules.balance;
    // Each row holds the additive terms of one component input; unused slots stay zero.
    std::array<std::array<std::int32_t, 6>, kComponentCount> terms{};
    std::array<std::array<StabilityReason, 6>, kComponentCount> reasons{};
    terms[0] = {-b.components_fiscal_tax_per_level * a.tax_above_default_x100,
                -b.components_fiscal_arrears_share_k * std::clamp(a.bankrupt_share_pm, 0, 1000) / 10 -
                    std::min(b.components_fiscal_short_quota_cap,
                             b.components_fiscal_short_quota_k * a.short_money_quotas) *
                        100,
                a.crown_deficit ? -b.components_fiscal_deficit * 100 : 0,
                0,
                0,
                0};
    reasons[0] = {StabilityReason::TaxesHeavy,
                  StabilityReason::Arrears,
                  StabilityReason::Deficit,
                  StabilityReason::None,
                  StabilityReason::None,
                  StabilityReason::None};
    terms[1][0] = -realm.war_fatigue_x100;
    reasons[1][0] = StabilityReason::WarFatigue;
    terms[2] = {-b.components_recruit_level_k * a.recruit_above_default_x100,
                -b.components_recruit_short_share_k * std::clamp(a.short_recruit_share_pm, 0, 1000) / 10,
                0,
                0,
                0,
                0};
    reasons[2][0] = StabilityReason::RecruitHeavy;
    reasons[2][1] = StabilityReason::RecruitShort;
    terms[3][0] =
        static_cast<std::int32_t>(static_cast<std::int64_t>(b.components_mood_gain_pm) * a.mood_x100 / 1000);
    reasons[3][0] = StabilityReason::EstatesUnhappy;
    terms[4] = {b.components_court_base * 100,
                -b.components_court_opposition_k * std::clamp(a.politics.opposition_share_pm, 0, 1000) / 10,
                -b.components_court_known_plot_k *
                    std::min(b.components_court_known_plot_cap, a.known_plots) * 100,
                -b.components_court_purge_heat_k_pm * realm.purge_heat_x100 / 1000,
                0,
                0};
    reasons[4][1] = StabilityReason::CourtOpposition;
    reasons[4][2] = StabilityReason::KnownPlots;
    reasons[4][3] = StabilityReason::PurgeHeat;
    terms[5][0] = -realm.church_conflict_x100;
    reasons[5][0] = StabilityReason::ChurchConflict;
    terms[6] = {a.clarity_x100,
                -b.components_clarity_rival_k *
                    std::clamp(a.politics.rival_claims, 0, b.components_clarity_rival_cap) * 100,
                0,
                0,
                0,
                0};
    reasons[6][0] = a.clarity_reason;
    reasons[6][1] = StabilityReason::RivalClaims;
    terms[7][0] = b.components_authority_k * (realm.authority_x100 - 5000);
    reasons[7][0] = StabilityReason::EmperorAuthority;
    constexpr std::array<std::size_t, kComponentCount> term_counts{3, 1, 2, 1, 4, 1, 2, 1};
    const auto weights = rules.component_weights();
    for (std::size_t i = 0; i < kComponentCount; ++i) {
        const auto sum = std::accumulate(terms[i].begin(), terms[i].end(), std::int64_t{0});
        result.input_x100[i] = bounded(sum);
        result.target_x100[i] = result.input_x100[i] * weights[i] / 1000;
        std::int32_t dominant = 0;
        for (std::size_t k = 0; k < term_counts[i]; ++k) {
            if (reasons[i][k] != StabilityReason::None && std::abs(terms[i][k]) > dominant) {
                dominant = std::abs(terms[i][k]);
                result.reason[i] = static_cast<std::uint16_t>(reasons[i][k]);
            }
        }
        if (components != nullptr) {
            auto& explanation = (*components)[i];
            const auto code = static_cast<std::uint16_t>(17000 + 10 * i);
            explanation.begin(code, economy::Unit::Points, points_raw(result.input_x100[i]));
            for (std::size_t k = 0; k < term_counts[i]; ++k) {
                explanation.add_term(
                    economy::kRootNode, static_cast<std::uint16_t>(code + k + 1), points_raw(terms[i][k]));
            }
            explanation.add_remainder(economy::kRootNode, static_cast<std::uint16_t>(code + 9));
        }
    }
    auto legacy = std::min(0, realm.target_x100[kLegacySlot]);
    legacy = static_cast<std::int32_t>(static_cast<std::int64_t>(legacy) *
                                       (1000 - b.stability_legacy_decay_pm) / 1000);
    result.target_x100[kLegacySlot] = std::abs(legacy) < b.stability_legacy_snap_x100 ? 0 : legacy;
    result.contrib_x100 = glide(realm.contrib_x100, result.target_x100, b.stability_step_cap_x100);
    const auto sum =
        b.stability_base * 100 + std::accumulate(result.contrib_x100.begin(), result.contrib_x100.end(), 0);
    result.stability_x100 = std::clamp(sum, 0, kMaxPointsX100);
    result.delta_x100 = result.stability_x100 - realm.stability_x100;
    result.band = stability_band(result.stability_x100, realm.band, b);
    result.crossed = result.band == realm.band ? 0 : result.band > realm.band ? -1 : 1;
    if (stability != nullptr) {
        stability->begin(16100, economy::Unit::Points, points_raw(result.stability_x100));
        stability->add_term(economy::kRootNode, 16101, points_raw(b.stability_base * 100));
        for (std::size_t i = 0; i < kStabilitySlots; ++i) {
            stability->add_term(economy::kRootNode,
                                static_cast<std::uint16_t>(16102 + i),
                                points_raw(result.contrib_x100[i]));
        }
        // Includes sub-raw conversion rounding so the displayed additive tree is exact.
        stability->add_remainder(economy::kRootNode, 16111);
    }
    return result;
}

void install_monthly_system(Simulation& simulation,
                            std::shared_ptr<const CrisisRules> rules,
                            std::shared_ptr<const economy::EconomyRules> economy,
                            std::shared_ptr<const SuccessionRules> succession,
                            std::shared_ptr<const PoliticalSource> politics) {
    PAT_VERIFY(rules != nullptr && economy != nullptr && succession != nullptr);
    PAT_VERIFY(validate(*rules).has_value());
    simulation.set_crisis_content(rules);
    simulation.add_system(std::make_unique<MonthlySystem>(
        std::move(rules), std::move(economy), std::move(succession), std::move(politics)));
}

core::Result<void, CommandError> validate_realm_command(const World& world,
                                                        DynastyId actor,
                                                        const cmd::SetRealmState& c,
                                                        const CrisisRules* rules) {
    if (actor.valid()) {
        return deny(Rejection::NotAuthorized, "realm recalculation is system only");
    }
    const auto& realm = world.crisis().realm;
    if (rules == nullptr || !realm.enabled) {
        return deny(Rejection::InvalidState, "crisis rules or realm disabled");
    }
    if (c.kind != 2 || !is_sane_date(c.last_calc) || c.last_calc.day() != 1 || c.last_calc > world.today() ||
        (realm.last_calc != kNoDate &&
         (c.last_calc <= realm.last_calc || (c.last_calc.year() == realm.last_calc.year() &&
                                             c.last_calc.month() == realm.last_calc.month())))) {
        return deny(Rejection::InvalidArgument, "invalid or duplicate monthly recalculation");
    }
    const auto signed_points = [](auto x) { return x >= -kMaxPointsX100 && x <= kMaxPointsX100; };
    const auto points = [](auto x) { return x >= 0 && x <= kMaxPointsX100; };
    const auto sum = rules->balance.stability_base * 100 +
                     std::accumulate(c.contrib_x100.begin(), c.contrib_x100.end(), std::int64_t{0});
    const auto expected_band = stability_band(c.stability_x100, realm.band, rules->balance);
    const auto crossed = expected_band == realm.band ? 0 : expected_band > realm.band ? -1 : 1;
    if (!std::ranges::all_of(c.contrib_x100, signed_points) ||
        !std::ranges::all_of(c.target_x100, signed_points) || c.target_x100[kLegacySlot] > 0 ||
        c.stability_x100 != std::clamp<std::int64_t>(sum, 0, kMaxPointsX100) ||
        c.delta_x100 != c.stability_x100 - realm.stability_x100 ||
        std::abs(static_cast<std::int64_t>(c.delta_x100)) > rules->balance.stability_step_cap_x100 ||
        c.band != expected_band || c.crossed != crossed || !points(c.authority_x100) ||
        !points(c.war_fatigue_x100) || !points(c.church_conflict_x100) || !points(c.external_pressure_x100) ||
        !points(c.purge_heat_x100) ||
        !std::ranges::all_of(c.reason, [](auto r) { return r <= kStabilityReasonCount; }) ||
        c.quota_cursor < realm.quota_cursor) {
        return deny(Rejection::InvalidArgument, "inconsistent stability recalculation");
    }
    return core::Result<void, CommandError>::ok();
}

core::Result<void, CommandError>
validate_realm_command(const World& world, DynastyId actor, const cmd::SetRealmInput& c) {
    if (actor.valid()) {
        return deny(Rejection::NotAuthorized, "realm inputs are system only");
    }
    if (!world.crisis().realm.enabled) {
        return deny(Rejection::InvalidState, "realm disabled");
    }
    if (c.slot < 1 || c.slot > 6 || c.mode < 1 || c.mode > 2 ||
        (c.slot <= 4 &&
         (c.value < -kMaxPointsX100 || c.value > kMaxPointsX100 || (c.mode == 1 && c.value < 0))) ||
        (c.slot >= 5 && (c.mode != 1 || c.value < 0 || (c.value & ~kRealmFlagMask) != 0))) {
        return deny(Rejection::InvalidArgument, "unknown realm input, mode or range");
    }
    return core::Result<void, CommandError>::ok();
}

void apply_realm_command(World& world, const cmd::SetRealmState& c) {
    auto realm = world.crisis().realm;
    realm.stability_x100 = c.stability_x100;
    realm.stability_delta_x100 = c.delta_x100;
    realm.contrib_x100 = c.contrib_x100;
    realm.target_x100 = c.target_x100;
    realm.reason = c.reason;
    realm.band = c.band;
    // T05 computes stability from the sampled inputs. It leaves newer event/army inputs and the
    // incident cursor intact when their commands apply earlier on the same boundary.
    realm.last_calc = c.last_calc;
    realm.quota_cursor = c.quota_cursor;
    PAT_VERIFY(world.set_crisis_realm(realm));
}

void apply_realm_command(World& world, const cmd::SetRealmInput& c) {
    auto realm = world.crisis().realm;
    if (c.slot <= 4) {
        const std::array<std::int32_t*, 4> inputs{&realm.war_fatigue_x100,
                                                  &realm.church_conflict_x100,
                                                  &realm.external_pressure_x100,
                                                  &realm.authority_x100};
        auto& value = *inputs[c.slot - 1];
        value = std::clamp((c.mode == 1 ? 0 : value) + c.value, 0, kMaxPointsX100);
    } else if (c.slot == 5) {
        realm.flags = static_cast<std::uint8_t>(realm.flags | c.value);
    } else {
        realm.flags = static_cast<std::uint8_t>(realm.flags & ~c.value);
    }
    PAT_VERIFY(world.set_crisis_realm(realm));
}

}  // namespace pat::sim::crisis
