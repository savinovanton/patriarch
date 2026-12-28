#include "pat/game/servants_view.hpp"

#include "pat/core/string_interner.hpp"
#include "pat/game/campaign_views.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/court/payroll.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/court/servants.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>

namespace pat::game {
namespace {
sim::Command hire(const CourtContext& ctx, std::uint8_t role, std::uint8_t index) {
    return {ctx.viewer, sim::cmd::HireServant{static_cast<sim::court::ServantRole>(role), index}};
}
sim::Command dismiss(const CourtContext& ctx, std::uint32_t id) {
    return {ctx.viewer, sim::cmd::FireServant{id}};
}
std::string name(const CourtContext& ctx, core::StringId id) {
    if (ctx.names.names && id.valid() && id.value() < ctx.names.names->size())
        return std::string(ctx.names.names->view(id));
    return ctx.loc.format("ui.servants_view.unknown_name");
}
ui::ServantCardView card(const CourtContext& ctx, const sim::court::Servant& servant) {
    ui::ServantCardView out;
    out.id = servant.id;
    out.name = name(ctx, servant.name);
    out.age = ctx.world.today().year() - servant.birth_year;
    out.skill = servant.skill;
    out.loyalty = servant.loyalty;
    out.loyalty_band = sim::court::unreliable_servant(*ctx.rules.court, servant)
                           ? ui::ServantLoyaltyBand::Unreliable
                           : ui::ServantLoyaltyBand::Reliable;
    out.wage_kop = servant.wage_kop;
    out.arrears = servant.arrears;
    out.loyalty_breakdown =
        court_explanation(ctx.loc, sim::court::servant_loyalty_change(*ctx.rules.court, servant, false));
    out.loyalty_if_late =
        court_explanation(ctx.loc, sim::court::servant_loyalty_change(*ctx.rules.court, servant, true));
    out.since = format_date(ctx.loc,
                            sim::Date::from_ymd(sim::kCourtMonthEpochYear + servant.hired_month / 12,
                                                servant.hired_month % 12 + 1,
                                                1));
    return out;
}
std::int64_t wages(const CourtContext& ctx) {
    return sim::court::court_monthly_forecast(ctx.world, *ctx.rules.court, ctx.viewer).servant_wages_kop;
}
}  // namespace

ui::HireView build_hire_view(const CourtContext& ctx, std::uint8_t role, std::uint8_t selected) {
    ui::HireView out;
    if (!court_available(ctx))
        return out;
    out.available = true;
    out.dynasty = ctx.viewer.value();
    out.market_month = ctx.world.court().meta.market_month;
    out.role = role;
    out.selected = selected;
    out.treasury_kop = ctx.world.treasury(sim::economy::AccountRef::of(ctx.viewer));
    out.remaining_kop = out.treasury_kop;
    const auto* definition = ctx.rules.court->find_servant_role(role);
    if (definition) {
        out.effect_key = definition->effect_key;
        out.effect = ctx.loc.format(out.effect_key);
    }
    // The monthly replacement is an internal order. Do not review a slot
    // which will name a different candidate before the next external order.
    if (out.market_month != sim::court_month(ctx.world.today())) {
        out.refusal = ctx.loc.format("ui.servants_view.refresh");
        return out;
    }
    for (std::uint8_t i = 0; i < sim::kServantMarketCandidates; ++i) {
        const auto check = sim::check_hire(ctx.world,
                                           *ctx.rules.court,
                                           ctx.rules.servant_names,
                                           ctx.viewer,
                                           static_cast<sim::court::ServantRole>(role),
                                           i);
        if (!check.candidate)
            continue;
        const auto& candidate = *check.candidate;
        ui::ServantCandidateView row;
        row.index = i;
        row.name = name(ctx, candidate.name);
        row.age = ctx.world.today().year() - candidate.birth_year;
        row.skill = candidate.skill;
        row.loyalty = candidate.loyalty;
        row.wage_kop = candidate.wage_kop;
        row.fee_kop = candidate.fee_kop;
        row.can_hire = sim::validate(ctx.world, hire(ctx, role, i), ctx.rules).has_value();
        row.denials = court_denials(ctx, check.denials);
        out.candidates.push_back(std::move(row));
    }
    const auto check = sim::check_hire(ctx.world,
                                       *ctx.rules.court,
                                       ctx.rules.servant_names,
                                       ctx.viewer,
                                       static_cast<sim::court::ServantRole>(role),
                                       selected);
    out.denials = court_denials(ctx, check.denials);
    const auto verdict = sim::validate(ctx.world, hire(ctx, role, selected), ctx.rules);
    out.can_hire = verdict.has_value();
    if (!verdict)
        out.refusal = court_refusal(ctx.loc, verdict.error());
    if (check.candidate) {
        out.wage_kop = check.candidate->wage_kop;
        out.fee_kop = check.candidate->fee_kop;
        out.remaining_kop = out.treasury_kop - out.fee_kop;
        out.breakdown = court_explanation(ctx.loc, sim::hire_cost(*check.candidate));
        if (std::ranges::any_of(check.denials,
                                [](const auto& d) { return d.code == sim::CourtDenial::CannotAfford; })) {
            const std::array<CostPart, 1> parts{{{ctx.loc.format("ui.servants_view.hire_fee"), out.fee_kop}}};
            out.shortage = shortage_explanation(ctx.loc, parts, out.treasury_kop);
        }
    }
    return out;
}

ui::ServantsView build_servants_view(const CourtContext& ctx) {
    ui::ServantsView out;
    if (!court_available(ctx))
        return out;
    out.available = true;
    out.dynasty = ctx.viewer.value();
    out.dynasty_name = campaign_house_display_name(ctx.loc, ctx.world, ctx.viewer, ctx.names);
    out.monthly_wage_kop = wages(ctx);
    out.loyalty_note_key = "ui.servants_view.loyalty_note";
    out.loyalty_note = ctx.loc.format(out.loyalty_note_key);
    for (const auto& definition : ctx.rules.court->servants) {
        ui::ServantRoleView row;
        row.role = definition.slot;
        row.name_key = definition.name_key;
        row.effect_key = definition.effect_key;
        row.name = ctx.loc.format(row.name_key);
        row.effect = ctx.loc.format(row.effect_key);
        if (const auto servant = sim::court::servant_in_role(
                ctx.world, ctx.viewer, static_cast<sim::court::ServantRole>(row.role))) {
            row.state = ui::ServantRoleState::Hired;
            row.servant = card(ctx, *servant);
            row.can_fire = sim::validate(ctx.world, dismiss(ctx, servant->id), ctx.rules).has_value();
            ++out.filled;
        }
        const auto hire = build_hire_view(ctx, row.role);
        row.can_hire = std::ranges::any_of(hire.candidates, [](const auto& c) { return c.can_hire; });
        row.hire_denials = hire.denials;
        row.hire_refusal = hire.refusal;
        out.roles.push_back(std::move(row));
    }
    out.total = out.roles.size();
    return out;
}

ui::FireView build_fire_view(const CourtContext& ctx, std::uint32_t id) {
    ui::FireView out;
    if (!court_available(ctx))
        return out;
    const auto command = dismiss(ctx, id);
    const auto verdict = sim::validate(ctx.world, command, ctx.rules);
    if (!verdict) {
        out.refusal = court_refusal(ctx.loc, verdict.error());
        return out;
    }
    const auto servant = ctx.world.find_court_servant(id);
    if (!servant || servant->dynasty != ctx.viewer)
        return out;
    out.available = true;
    out.dynasty = ctx.viewer.value();
    out.can_fire = true;
    out.role = static_cast<std::uint8_t>(servant->role);
    out.servant = card(ctx, *servant);
    out.wage_now_kop = wages(ctx);
    out.wage_after_kop = out.wage_now_kop - servant->wage_kop;
    const auto* definition = ctx.rules.court->find_servant_role(out.role);
    if (definition) {
        out.consequence_key = "ui.servants_view.fire." + definition->id;
        out.consequence = ctx.loc.format(out.consequence_key);
    }
    return out;
}

std::optional<sim::Command> servant_hire_order(const CourtContext& ctx, const ui::HireView& reviewed) {
    if (!reviewed.can_hire || !reviewed.same_offer(build_hire_view(ctx, reviewed.role, reviewed.selected)))
        return {};
    return hire(ctx, reviewed.role, reviewed.selected);
}

std::optional<sim::Command> servant_fire_order(const CourtContext& ctx, const ui::FireView& reviewed) {
    if (!reviewed.can_fire || !reviewed.servant ||
        !reviewed.same_terms(build_fire_view(ctx, reviewed.servant->id)))
        return {};
    return dismiss(ctx, reviewed.servant->id);
}
}  // namespace pat::game
