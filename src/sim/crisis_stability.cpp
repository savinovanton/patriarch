#include "pat/core/assert.hpp"
#include "pat/sim/court/parties.hpp"
#include "pat/sim/crisis/coup.hpp"
#include "pat/sim/crisis/emperor.hpp"
#include "pat/sim/crisis/guard.hpp"
#include "pat/sim/crisis/plot.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/crisis/stance.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/economy/policy.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <numeric>

#include "crisis_points.hpp"

namespace pat::sim::crisis {
namespace {

constexpr std::int64_t kFixedScale = core::Fixed32::one_raw;

std::int32_t bounded(std::int64_t value) {
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(value, -kMaxPointsX100, kMaxPointsX100));
}

// Incident IDs start at zero. Store the next unread ID so an empty log and
// a single sampled riot have distinct cursors. The end of the range is exclusive.
std::uint32_t incident_end(const World& world) {
    return std::max(world.crisis().realm.incident_cursor, world.economy().meta.next_incident_seq);
}

std::int32_t calculate_authority_through(const World& world,
                                         const Realm& realm,
                                         const CrisisBalance& balance,
                                         std::uint32_t incident_cursor,
                                         std::int64_t event_delta_x100 = 0,
                                         economy::Breakdown* explanation = nullptr) {
    const auto& incidents = world.economy().incidents;
    const auto current = realm.authority_x100;
    const auto pull =
        (balance.emperor_authority_base * 100 - current) * balance.emperor_authority_pull_pm / 1000;
    const std::array<std::int32_t, 3> health_penalties{
        0, balance.emperor_authority_ill_x100, balance.emperor_authority_heavy_x100};
    const auto health = health_penalties[static_cast<std::size_t>(realm.illness)];
    std::int32_t riot_count = 0;
    for (std::size_t i = 0; i < incidents.size() && incidents.seq[i] < incident_cursor; ++i) {
        riot_count += incidents.seq[i] >= realm.incident_cursor &&
                      incidents.kind[i] == static_cast<std::uint8_t>(economy::IncidentKind::Riot);
    }
    const auto riots =
        std::max(balance.emperor_authority_riot_cap_x100, balance.emperor_authority_riot_x100 * riot_count);
    const auto updated = static_cast<std::int32_t>(
        std::clamp<std::int64_t>(current + pull + health + riots + event_delta_x100, 0, kMaxPointsX100));
    if (explanation != nullptr) {
        explanation->begin(16120, economy::Unit::Points, points_raw(updated - current));
        explanation->add_term(economy::kRootNode, 16121, points_raw(pull));
        explanation->add_term(economy::kRootNode, 16122, points_raw(health));
        explanation->add_term(economy::kRootNode, 16123, points_raw(riots));
        explanation->add_term(
            economy::kRootNode, 16124, points_raw(static_cast<std::int32_t>(event_delta_x100)));
        explanation->add_remainder(economy::kRootNode, 16125);
    }
    return updated;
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

void advance_stability(const Realm& realm, const CrisisBalance& b, auto& result) {
    result.contrib_x100 = glide(realm.contrib_x100, result.target_x100, b.stability_step_cap_x100);
    result.stability_x100 = stability_total(b, result.contrib_x100);
    result.delta_x100 = result.stability_x100 - realm.stability_x100;
    result.band = stability_band(result.stability_x100, realm.band, b);
    result.crossed = result.band == realm.band ? 0 : result.band > realm.band ? -1 : 1;
}

std::int32_t adjust_points(std::int32_t current, const cmd::SetRealmInput& input) {
    return std::clamp((input.mode == 1 ? 0 : current) + input.value, 0, kMaxPointsX100);
}

cmd::SetRealmState monthly_command(const World& world,
                                   const CrisisRules& rules,
                                   const RealmAggregates& aggregates,
                                   const TickContext& context) {
    auto realm = world.crisis().realm;
    AuthorityBatch batch{realm.authority_x100};
    // Holders and event effects can precede this monthly result in the very same batch.
    // Preview the stage and the net event adjustment against the unmodified monthly base.
    for (const auto& pending : context.emitted) {
        if (const auto* stage = std::get_if<cmd::SetRealmState>(&pending.payload);
            stage && stage->kind == cmd::SetRealmState::kIllness &&
            validate_illness(world, pending.actor, *stage, *context.content)) {
            realm.illness = stage->illness;
        } else if (const auto* input = std::get_if<cmd::SetRealmInput>(&pending.payload);
                   input && (input->slot == 4 || (input->slot == 2 && world.religion_enabled())) &&
                   validate_realm_command(world, pending.actor, *input)) {
            if (input->slot == 4) {
                batch.record(*input);
            } else {
                realm.church_conflict_x100 = adjust_points(realm.church_conflict_x100, *input);
            }
        }
    }
    const auto cursor = incident_end(world);
    realm.authority_x100 = calculate_authority_through(world, realm, rules.balance, cursor, batch.delta_x100);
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
    command.incident_cursor = cursor;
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
        auto aggregates = collect_realm_aggregates(world,
                                                   *rules_,
                                                   *economy_,
                                                   *succession_,
                                                   politics_.get(),
                                                   context.content ? context.content->court : nullptr);
        context.emit(Command{{}, monthly_command(world, *rules_, aggregates, context)});
        if (context.content && context.content->court) {
            if (const auto guard = monthly_guard_control(
                    world, *context.content->court, *rules_, context.emitted, context.content->army)) {
                context.emit(Command{{}, *guard});
            }
        }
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

namespace {
std::int64_t contribution_sum(const CrisisBalance& balance,
                              const std::array<std::int32_t, kStabilitySlots>& contributions) {
    return std::accumulate(
        contributions.begin(), contributions.end(), std::int64_t{balance.stability_base} * 100);
}
}  // namespace

std::int32_t stability_total(const CrisisBalance& balance,
                             const std::array<std::int32_t, kStabilitySlots>& contributions) {
    return static_cast<std::int32_t>(
        std::clamp<std::int64_t>(contribution_sum(balance, contributions), 0, kMaxPointsX100));
}

std::int32_t explain_stability(const CrisisBalance& b,
                               std::int32_t value_x100,
                               const std::array<std::int32_t, kStabilitySlots>& contributions,
                               economy::Breakdown& tree) {
    tree.begin(16100, economy::Unit::Points, points_raw(value_x100));
    tree.add_term(economy::kRootNode, 16101, points_raw(b.stability_base * 100));
    for (std::size_t i = 0; i < kStabilitySlots; ++i) {
        tree.add_term(
            economy::kRootNode, static_cast<std::uint16_t>(16102 + i), points_raw(contributions[i]));
    }
    // Includes sub-raw conversion rounding so the displayed additive tree is exact.
    tree.add_remainder(economy::kRootNode, 16111);
    return static_cast<std::int32_t>(value_x100 - contribution_sum(b, contributions));
}

cmd::SetRealmState opening_realm_command(const Realm& realm) {
    cmd::SetRealmState c;
    c.kind = cmd::SetRealmState::kInit;
    c.throne_house = realm.throne_house;
    c.line_house = realm.line_house;
    c.emperor = realm.emperor;
    c.reign_start = realm.reign_start;
    c.protect_until = realm.protect_until;
    c.stability_x100 = realm.stability_x100;
    c.contrib_x100 = realm.contrib_x100;
    c.target_x100 = realm.target_x100;
    c.authority_x100 = realm.authority_x100;
    c.band = realm.band;
    c.phase = realm.phase;
    c.flags = realm.flags;
    c.war_fatigue_x100 = realm.war_fatigue_x100;
    c.church_conflict_x100 = realm.church_conflict_x100;
    c.external_pressure_x100 = realm.external_pressure_x100;
    for (std::size_t i = 0; i < realm.agenda.size(); ++i) {
        c.projects[i] = realm.agenda[i].project;
        c.levels[i] = realm.agenda[i].level;
    }
    return c;
}

namespace {

Realm initial_realm(const cmd::SetRealmState& c) {
    Realm realm;
    realm.enabled = 1;
    realm.throne_house = c.throne_house;
    realm.line_house = c.line_house;
    realm.emperor = c.emperor;
    realm.reign_start = realm.phase_since = c.reign_start;
    realm.protect_until = c.protect_until;
    realm.stability_x100 = c.stability_x100;
    realm.contrib_x100 = c.contrib_x100;
    realm.target_x100 = c.target_x100;
    realm.authority_x100 = c.authority_x100;
    realm.band = c.band;
    realm.phase = realm.max_phase = c.phase;
    realm.flags = c.flags;
    realm.war_fatigue_x100 = c.war_fatigue_x100;
    realm.church_conflict_x100 = c.church_conflict_x100;
    realm.external_pressure_x100 = c.external_pressure_x100;
    for (std::size_t i = 0; i < realm.agenda.size(); ++i)
        realm.agenda[i] = {c.projects[i], c.levels[i], c.reign_start, 0};
    return realm;
}

core::Result<void, CommandError>
validate_opening(const World& world, const cmd::SetRealmState& c, const CrisisRules* rules) {
    if (!rules || world.crisis().realm.enabled || world.calendar().tick_count() != 0)
        return deny(Rejection::InvalidState, "the realm may only be initialized once at scenario start");
    if (c.reign_start != world.today() || !world.is_alive(c.emperor) ||
        (c.protect_until != kNoDate && c.protect_until < c.reign_start) ||
        !world.can_set_crisis_realm(initial_realm(c)) || c.target_x100[kLegacySlot] > 0 ||
        c.stability_x100 != stability_total(rules->balance, c.contrib_x100) ||
        c.band != stability_band(c.stability_x100, 0, rules->balance))
        return deny(Rejection::InvalidArgument, "inconsistent opening realm");
    for (std::size_t i = 0; i < c.projects.size(); ++i) {
        const auto* project = rules->find_project(static_cast<ProjectKind>(c.projects[i]));
        if (!project || c.projects[i] != i + 1 || c.levels[i] < project->level_min ||
            c.levels[i] > project->level_max)
            return deny(Rejection::InvalidArgument, "invalid opening agenda");
    }
    return core::Result<void, CommandError>::ok();
}

}  // namespace

AuthorityCalculation calculate_authority(const World& world,
                                         const CrisisRules& rules,
                                         std::int32_t event_delta_x100,
                                         economy::Breakdown* explanation) {
    const auto cursor = incident_end(world);
    return {calculate_authority_through(
                world, world.crisis().realm, rules.balance, cursor, event_delta_x100, explanation),
            cursor};
}

void collect_court_inputs(const World& world,
                          const CrisisRules& rules,
                          const CourtRules* court,
                          RealmAggregates& result) {
    result.known_plots = static_cast<std::int32_t>(
        std::ranges::count_if(world.crisis().plots, [](const Plot& plot) { return plot.known != 0; }));
    result.politics.opposition_share_pm = 0;
    if (court && !world.court().favor.empty()) {
        const auto parties = court::party_standing(world, *court, world.crisis().realm.emperor);
        result.politics.opposition_share_pm = parties.opposition_share_pm(rules.balance);
    }
}

RealmAggregates collect_realm_aggregates(const World& world,
                                         const CrisisRules& rules,
                                         const economy::EconomyRules& economy_rules,
                                         const SuccessionRules& succession,
                                         const PoliticalSource* politics,
                                         const CourtRules* court) {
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
    collect_court_inputs(world, rules, politics ? nullptr : court, result);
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
    } else if (heir.valid() && !world.crisis().claims.empty()) {
        CommandContent content;
        content.succession = &succession;
        content.crisis = &rules;
        result.politics.rival_claims = rival_count(world, heir, content, b.components_clarity_rival_margin);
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
    advance_stability(realm, b, result);
    if (stability != nullptr)
        (void)explain_stability(b, result.stability_x100, result.contrib_x100, *stability);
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
        rules, std::move(economy), std::move(succession), std::move(politics)));
    simulation.add_system(make_plot_system(rules));
    simulation.add_system(make_coup_system(rules));
    simulation.add_system(make_stance_system(std::move(rules)));
}

core::Result<void, CommandError> validate_realm_command(const World& world,
                                                        DynastyId actor,
                                                        const cmd::SetRealmState& c,
                                                        const CrisisRules* rules) {
    if (actor.valid()) {
        return deny(Rejection::NotAuthorized, "realm recalculation is system only");
    }
    if (c.kind == cmd::SetRealmState::kInit)
        return validate_opening(world, c, rules);
    const auto& realm = world.crisis().realm;
    if (rules == nullptr || !realm.enabled) {
        return deny(Rejection::InvalidState, "crisis rules or realm disabled");
    }
    if (c.kind != cmd::SetRealmState::kMonthly || !is_sane_date(c.last_calc) || c.last_calc.day() != 1 ||
        c.last_calc > world.today() ||
        (realm.last_calc != kNoDate &&
         (c.last_calc <= realm.last_calc || (c.last_calc.year() == realm.last_calc.year() &&
                                             c.last_calc.month() == realm.last_calc.month())))) {
        return deny(Rejection::InvalidArgument, "invalid or duplicate monthly recalculation");
    }
    const auto signed_points = [](auto x) { return x >= -kMaxPointsX100 && x <= kMaxPointsX100; };
    const auto points = [](auto x) { return x >= 0 && x <= kMaxPointsX100; };
    const auto expected_band = stability_band(c.stability_x100, realm.band, rules->balance);
    const auto crossed = expected_band == realm.band ? 0 : expected_band > realm.band ? -1 : 1;
    if (!std::ranges::all_of(c.contrib_x100, signed_points) ||
        !std::ranges::all_of(c.target_x100, signed_points) || c.target_x100[kLegacySlot] > 0 ||
        c.stability_x100 != stability_total(rules->balance, c.contrib_x100) ||
        c.delta_x100 != c.stability_x100 - realm.stability_x100 ||
        std::abs(static_cast<std::int64_t>(c.delta_x100)) > rules->balance.stability_step_cap_x100 ||
        c.band != expected_band || c.crossed != crossed || !points(c.authority_x100) ||
        !points(c.war_fatigue_x100) || !points(c.church_conflict_x100) || !points(c.external_pressure_x100) ||
        !points(c.purge_heat_x100) ||
        !std::ranges::all_of(c.reason, [](auto r) { return r <= kStabilityReasonCount; }) ||
        c.quota_cursor < realm.quota_cursor || c.incident_cursor < realm.incident_cursor ||
        c.incident_cursor > incident_end(world)) {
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

void AuthorityBatch::record(const cmd::SetRealmInput& input) {
    if (input.slot == 4)
        delta_x100 = input.mode == 1 ? input.value - initial_x100 : delta_x100 + input.value;
}

void settle_monthly(const World& world,
                    const CrisisRules& rules,
                    const AuthorityBatch& batch,
                    cmd::SetRealmState& command) {
    auto realm = world.crisis().realm;
    realm.authority_x100 = batch.initial_x100;
    // Do not charge a new sovereign the previous holder's illness or pre-accession riots.
    const auto value = batch.transferred
                           ? world.crisis().realm.authority_x100
                           : calculate_authority_through(
                                 world, realm, rules.balance, command.incident_cursor, batch.delta_x100);
    const bool authority_changed = batch.transferred || command.authority_x100 != value;
    const bool conflict_changed =
        world.religion_enabled() && command.church_conflict_x100 != realm.church_conflict_x100;
    if (!authority_changed && !conflict_changed && !batch.legacy_changed)
        return;

    // An earlier command may have invalidated the projected illness or changed event inputs.
    // Keep the other sampled targets and apply the same glide to the corrected command and log.
    command.authority_x100 = realm.authority_x100 = value;
    const auto corrected = calculate_stability(realm, rules, {});
    const auto update = [&](Component component) {
        const auto slot = static_cast<std::size_t>(component);
        command.target_x100[slot] = corrected.target_x100[slot];
        command.reason[slot] = corrected.reason[slot];
    };
    if (authority_changed)
        update(Component::Authority);
    if (conflict_changed) {
        command.church_conflict_x100 = realm.church_conflict_x100;
        update(Component::Church);
    }
    if (batch.transferred || batch.legacy_changed)
        command.target_x100[kLegacySlot] = realm.target_x100[kLegacySlot];
    advance_stability(realm, rules.balance, command);
}

void apply_realm_command(World& world, const cmd::SetRealmState& c) {
    if (c.kind == cmd::SetRealmState::kInit) {
        PAT_VERIFY(world.set_crisis_realm(initial_realm(c)));
        return;
    }
    auto realm = world.crisis().realm;
    realm.stability_x100 = c.stability_x100;
    realm.stability_delta_x100 = c.delta_x100;
    realm.contrib_x100 = c.contrib_x100;
    realm.target_x100 = c.target_x100;
    realm.reason = c.reason;
    realm.band = c.band;
    realm.authority_x100 = c.authority_x100;
    realm.incident_cursor = c.incident_cursor;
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
        value = adjust_points(value, c);
    } else if (c.slot == 5) {
        realm.flags = static_cast<std::uint8_t>(realm.flags | c.value);
    } else {
        realm.flags = static_cast<std::uint8_t>(realm.flags & ~c.value);
    }
    PAT_VERIFY(world.set_crisis_realm(realm));
    if (c.slot == 2 && c.mode == 1 && world.religion_enabled()) {
        auto church = world.religion().church;
        if (church.conflict_sent_x100 != realm.church_conflict_x100) {
            church.conflict_sent_x100 = realm.church_conflict_x100;
            PAT_VERIFY(world.set_church_state(church));
        }
    }
}

}  // namespace pat::sim::crisis
