#include "pat/game/crisis_view.hpp"

#include "pat/game/event_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/crisis/agenda.hpp"
#include "pat/sim/crisis/phase.hpp"
#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/crisis/suspicion.hpp"
#include "pat/sim/crisis_text.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>

namespace pat::game {
namespace {
namespace crisis = sim::crisis;
using sim::economy::Breakdown;

constexpr std::array<std::string_view, 4> kBandHints{
    "ui.crisis.realm.order", "ui.crisis.realm.tense", "ui.crisis.realm.crisis", "ui.crisis.realm.collapse"};
constexpr std::array<std::string_view, 4> kSuspicionBands{"ui.crisis.realm.quiet",
                                                          "ui.crisis.realm.watched",
                                                          "ui.crisis.realm.suspect",
                                                          "ui.crisis.realm.investigation"};

void fill_agenda(const CrisisContext& ctx, ui::RealmStateView& view) {
    const auto& world = ctx.world;
    const auto& rules = *ctx.rules.crisis;
    const auto& loc = ctx.loc;
    std::array<Breakdown, crisis::kProjectCount> causes;
    // Show deterministic inputs at this instant. Neither the score nor its terms reproduce the
    // hidden magnitude of the last draw. The current level and duration come from the receipt.
    const auto baseline = crisis::calculate_agenda(world, rules, 0, &causes);
    const auto noise = world.crisis().realm.agenda_noise_pm;
    const auto sign = loc.format(noise < 0   ? "ui.crisis.realm.lowers"
                                 : noise > 0 ? "ui.crisis.realm.raises"
                                             : "ui.crisis.realm.unchanged");
    static_assert(std::tuple_size_v<decltype(view.agenda)> == crisis::kProjectCount);
    for (std::size_t i = 0; i < view.agenda.size(); ++i) {
        const auto kind = baseline.projects[i].project;
        const auto* def = rules.find_project(kind);
        if (!def)
            continue;
        auto& row = view.agenda[i];
        row.name = loc.format(def->name_key);
        row.description = loc.format(def->desc_key);
        if (const auto status = crisis::agenda_status(world, kind)) {
            row.assigned = true;
            row.level = status->level;
            row.months = status->months;
            Breakdown costs;
            row.upkeep_kop = crisis::project_upkeep(rules, kind, status->level, &costs);
            row.upkeep = crisis_explanation(loc, costs);
        }
        row.factors = crisis_explanation(loc, causes[i]);
        row.factors.note = loc.format("ui.crisis.realm.baseline");
        if (kind == crisis::ProjectKind::Purges) {
            // The numerical need and the sum would disclose the maximum suspicion of another house.
            row.factors.total_label.clear();
            row.factors.value.clear();
            if (auto* need = explanation_term(row.factors, causes[i], causes[i].find(16501))) {
                need->value.clear();
                need->note = loc.format("ui.crisis.realm.private_purge");
            }
        }
        if (auto* term = explanation_term(row.factors, causes[i], causes[i].find(16503))) {
            term->value.clear();
            term->note = sign;
        }
    }
}

void fill_player(const CrisisContext& ctx, ui::RealmStateView& view) {
    if (!crisis_player_active(ctx))
        return;
    view.can_open_plots = true;
    const auto& world = ctx.world;
    ui::SuspicionView suspicion;
    if (const auto* row = world.crisis_suspicion_row(ctx.viewer)) {
        suspicion.value_x100 = row->value_x100;
        suspicion.band = row->band;
    }
    if (suspicion.band < kSuspicionBands.size())
        suspicion.band_name = ctx.loc.format(kSuspicionBands[suspicion.band]);
    if (ctx.portfolios && ctx.rules.court) {
        Breakdown monthly;
        suspicion.monthly_delta_x100 = crisis::monthly_suspicion(
            world, ctx.viewer, *ctx.rules.crisis, ctx.rules.court, *ctx.portfolios, &monthly);
        suspicion.monthly = crisis_explanation(ctx.loc, monthly);
    }
    view.my_suspicion = std::move(suspicion);
    if (!view.window_open)
        return;
    for (const auto& plot : world.crisis().plots) {
        if (plot.organizer == ctx.viewer && plot.state == crisis::PlotState::Ready &&
            crisis_control(ctx, {.action = ui::CrisisAction::ExecuteCoup, .plot = plot.id}).enabled) {
            view.ready_coup = plot.id;
            break;
        }
    }
}

void fill_court(const CrisisContext& ctx, std::int32_t court_input, ui::RealmStateView& view) {
    const auto& loc = ctx.loc;
    const auto& world = ctx.world;
    const auto& realm = world.crisis().realm;
    const auto& b = ctx.rules.crisis->balance;
    const auto flags = crisis::window_conditions(realm, court_input, b);
    view.window_open = crisis::coup_window_open(realm);
    const auto condition = [&](std::string_view key, bool met, std::string value = {}) {
        if (value.empty())
            value = loc.format(met ? "ui.crisis.realm.yes" : "ui.crisis.realm.no");
        return ui::CrisisCondition{loc.format(key), met, std::move(value)};
    };
    const auto comparison = [&](std::int32_t current, std::int32_t threshold, std::string_view op) {
        return format_decimal(loc, current, 2) + std::string(op) + format_decimal(loc, threshold, 0);
    };
    view.conditions = {
        {condition("ui.crisis.realm.low",
                   flags.stability,
                   comparison(realm.stability_x100, b.phases_p3_enter, flags.stability ? " < " : " ≥ ")),
         condition("ui.crisis.realm.ill", flags.illness),
         condition("ui.crisis.realm.vacant", flags.vacancy),
         condition("ui.crisis.realm.away", flags.away),
         condition("ui.crisis.realm.split",
                   flags.division,
                   comparison(court_input, b.phases_p3_split_court, flags.division ? " ≤ " : " > "))}};
    view.authority_x100 = realm.authority_x100;
    if (flags.vacancy || !world.is_alive(realm.emperor)) {
        view.warnings.push_back({loc.format("ui.crisis.realm.vacant"), true});
    } else {
        view.emperor = crisis_person(ctx, realm.emperor);
        const bool healthy = realm.illness == crisis::Illness::Healthy;
        view.health = loc.format(healthy         ? "ui.crisis.realm.healthy"
                                 : flags.illness ? "ui.crisis.realm.ill"
                                                 : "ui.crisis.realm.unwell");
        if (!healthy)
            view.warnings.push_back({view.health, flags.illness});
        view.protected_now = world.mortality_shielded(realm.emperor, world.today());
        if (view.protected_now)
            view.protected_until = format_date(loc, realm.protect_until);
    }
    if (view.window_open)
        view.warnings.push_back({loc.format("ui.crisis.plots.window.open"), true});
}
}  // namespace

ui::RealmStateView build_realm_state_view(const CrisisContext& context) {
    ui::RealmStateView view;
    if (!crisis_available(context))
        return view;
    const auto& world = context.world;
    const auto& loc = context.loc;
    const auto& realm = world.crisis().realm;
    const auto& rules = *context.rules.crisis;
    const auto& b = rules.balance;
    view.available = true;
    view.can_open_throne = true;
    view.stability_x100 = realm.stability_x100;
    view.delta_month_x100 = realm.stability_delta_x100;
    view.base_x100 = b.stability_base * 100;
    view.legacy_x100 = realm.contrib_x100[crisis::kLegacySlot];
    Breakdown recorded;
    view.clamp_x100 = crisis::explain_stability(b, realm.stability_x100, realm.contrib_x100, recorded);
    view.stability = crisis_explanation(loc, recorded);
    view.band = realm.band;
    view.band_name = loc.format(crisis::band_key(realm.band));
    if (view.band < kBandHints.size())
        view.band_hint = loc.format(kBandHints[view.band]);
    view.phase = realm.phase;
    view.max_phase = realm.max_phase;
    view.phase_name = loc.format(crisis::phase_name_key(realm.phase));
    view.phase_hint = loc.format(crisis::phase_hint_key(realm.phase));
    if (realm.phase_since != sim::kNoDate)
        view.days_in_phase = std::max(0, world.today().days() - realm.phase_since.days());
    view.next_recalc = format_date(loc, world.today().first_of_next_month());

    crisis::RealmAggregates inputs;
    const bool detailed = context.rules.economy && context.rules.succession;
    if (detailed)
        inputs = crisis::collect_realm_aggregates(
            world, rules, *context.rules.economy, *context.rules.succession, nullptr, context.rules.court);
    else
        crisis::collect_court_inputs(world, rules, context.rules.court, inputs);
    std::array<Breakdown, crisis::kComponentCount> details;
    const auto calculation =
        crisis::calculate_stability(realm, rules, inputs, nullptr, detailed ? &details : nullptr);
    const auto weights = rules.component_weights();
    static_assert(std::tuple_size_v<decltype(view.components)> == crisis::kComponentCount);
    for (std::size_t i = 0; i < view.components.size(); ++i) {
        auto& item = view.components[i];
        item.label = loc.format(crisis::component_key(static_cast<crisis::Component>(i)));
        const auto reason =
            crisis::stability_reason_key(static_cast<crisis::StabilityReason>(realm.reason[i]));
        if (!reason.empty())
            item.reason = loc.format(reason);
        item.weight_pm = weights[i];
        item.target_x100 = realm.target_x100[i];
        item.contribution_x100 = realm.contrib_x100[i];
        if (detailed) {
            item.input_x100 = calculation.input_x100[i];
            item.input = crisis_explanation(loc, details[i]);
            item.input.note = loc.format("ui.crisis.realm.input");
        }
    }
    fill_court(context, calculation.input_x100[static_cast<std::size_t>(crisis::Component::Court)], view);
    fill_agenda(context, view);
    fill_player(context, view);
    return view;
}

ui::CrisisBulletin build_crisis_bulletin(const CrisisContext& context) {
    if (!crisis_player_active(context) || !context.names.events ||
        !sim::events::autopause_pending(context.world))
        return {};
    NotificationFilter filter;
    filter.unread_only = true;
    auto notices =
        build_notification_list(context.loc, context.world, *context.names.events, context.viewer, filter);
    if (!notices.unread_critical)
        return {};
    ui::CrisisBulletin result;
    result.rows.reserve(notices.rows.size());
    bool stops_time = false;
    for (auto& row : notices.rows) {
        const bool critical =
            row.urgency == sim::events::Urgency::Critical && row.kind != sim::events::JournalKind::Rumor;
        stops_time = stops_time || critical;
        result.through = std::max(result.through, row.seq);
        result.rows.push_back({std::move(row.date), std::move(row.text), critical});
    }
    if (!stops_time)
        return {};
    return result;
}

ui::StabilityMapView build_stability_map_view(const CrisisContext& context,
                                              std::size_t map_province_count,
                                              std::span<const sim::ProvinceId> map_to_world) {
    ui::StabilityMapView view;
    if (!crisis_available(context))
        return view;
    const auto& realm = context.world.crisis().realm;
    view.available = true;
    view.title = context.loc.format("ui.crisis.realm.map");
    view.legend = context.loc.format("ui.crisis.realm.legend");
    view.stability_x100 = realm.stability_x100;
    view.band_name = context.loc.format(crisis::band_key(realm.band));
    view.colours = unrest_palette(context.world, map_province_count, map_to_world);
    return view;
}

}  // namespace pat::game
