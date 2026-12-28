#include "pat/game/court_favor_view.hpp"

#include "pat/game/tooltip_view.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/favor.hpp"
#include "pat/sim/court/parties.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <utility>

namespace pat::game {
ui::FavorView build_favor_view(const CourtContext& ctx, std::int64_t gift_kop) {
    ui::FavorView out;
    if (!court_available(ctx))
        return out;
    const auto& balance = ctx.rules.court->balance;
    out.available = true;
    out.dynasty = ctx.viewer.value();
    out.value_x100 = ctx.world.court_favor_x100(ctx.viewer);
    out.max_x100 = sim::court::kMaxFavorX100;
    out.value = format_decimal(ctx.loc, out.value_x100, 2);
    out.max = format_decimal(ctx.loc, out.max_x100, 2);
    out.low_x100 = balance.favor_low_x100;
    out.high_x100 = balance.favor_high_x100;
    out.band = out.value_x100 < out.low_x100    ? ui::FavorBand::Low
               : out.value_x100 > out.high_x100 ? ui::FavorBand::High
                                                : ui::FavorBand::Normal;
    out.band_label = ctx.loc.format(out.band == ui::FavorBand::Low    ? "ui.court_favor_view.low"
                                    : out.band == ui::FavorBand::High ? "ui.court_favor_view.high"
                                                                      : "ui.court_favor_view.normal");
    const auto monthly =
        sim::court::monthly_favor(ctx.world, *ctx.rules.court, ctx.viewer, ctx.rules.emperor);
    out.projected_change_x100 = static_cast<std::int32_t>(monthly.total());
    out.projection_label = ctx.loc.format("ui.court_favor_view.projection");
    out.breakdown = court_explanation(ctx.loc, monthly);
    out.gift_month_cap_x100 = balance.gift_month_cap_x100;
    if (const auto* row = ctx.world.court_favor_row(ctx.viewer)) {
        out.services = row->services;
        if (row->gift_month == sim::court_month(ctx.world.today()))
            out.gift_month_used_x100 = row->gift_points_x100;
    }
    out.gift_month_remaining_x100 = std::max(0, out.gift_month_cap_x100 - out.gift_month_used_x100);
    out.gift_kop = gift_kop;
    out.treasury_kop = ctx.world.treasury(sim::economy::AccountRef::of(ctx.viewer));
    const sim::Command command{ctx.viewer, sim::cmd::GiftToEmperor{ctx.viewer, gift_kop}};
    const auto verdict = sim::validate(ctx.world, command, ctx.rules);
    out.can_gift = verdict.has_value();
    out.remaining_kop = out.treasury_kop;
    if (!verdict)
        out.gift_refusal = court_refusal(ctx.loc, verdict.error());
    else
        out.remaining_kop = out.treasury_kop - gift_kop;
    const auto gift = sim::court::gift_preview(ctx.world, *ctx.rules.court, ctx.viewer, gift_kop);
    out.gift_change_x100 = static_cast<std::int32_t>(gift.total());
    out.gift_preview = court_explanation(ctx.loc, gift);
    const auto standing = sim::court::party_standing(
        ctx.world, *ctx.rules.court, sim::court_emperor(ctx.world, ctx.rules.emperor));
    const auto membership = sim::court::party_of(ctx.world, ctx.viewer);
    for (const auto& definition : ctx.rules.court->parties) {
        const auto party = static_cast<sim::court::Party>(definition.slot);
        const auto* current = standing.find(party);
        if (!current)
            continue;
        ui::PartyView row;
        row.party = definition.slot;
        row.name_key = definition.name_key;
        row.agenda_key = definition.agenda_key;
        row.name = ctx.loc.format(row.name_key);
        row.agenda = ctx.loc.format(row.agenda_key);
        row.share_percent = current->share_percent;
        row.my_membership = party == membership;
        row.cohesion_pm = current->cohesion_pm;
        row.strength = current->strength;
        row.houses = current->houses;
        row.breakdown = court_explanation(ctx.loc, sim::court::party_standing_breakdown(*current));
        out.parties.push_back(std::move(row));
    }
    return out;
}
}  // namespace pat::game
