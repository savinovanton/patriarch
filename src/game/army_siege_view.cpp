#include "pat/game/army_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/siege.hpp"
#include "pat/sim/army/text.hpp"
#include "pat/sim/world.hpp"

namespace pat::game {

std::optional<ui::SiegeView> build_siege_view(const ArmyContext& context, sim::army::SiegeId id) {
    using namespace sim;
    using namespace sim::army;
    if (!army_available(context))
        return std::nullopt;
    const auto* siege = context.world.find_siege(id);
    if (!siege)
        return std::nullopt;
    const bool own = siege->besieger_kind == OwnerKind::Dynasty && siege->besieger == context.viewer;
    if (!own && !visible_military_province(context, siege->province))
        return std::nullopt;
    const auto* fort = context.world.find_fortress(siege->province);
    if (!fort || fort->cooldown_only())
        return std::nullopt;

    ui::SiegeView view;
    view.id = siege->id;
    view.province = siege->province.value();
    view.place = army_province(context, siege->province);
    const auto phase = siege->stage == SiegeStage::Breached   ? "breached"
                       : siege->stage == SiegeStage::Starving ? "starving"
                                                              : "investing";
    view.stage = context.loc.format(siege_phase_key(phase));
    view.besieger = army_owner(context, siege->side());
    view.garrison = fort->garrison;
    view.level = fort->level;
    view.wall_pm = fort->wall_pm;
    view.progress_pm = siege->progress_pm;
    view.stores_days = fort->stores_days;
    view.besieger_losses = siege->losses_besieger;
    view.garrison_losses = siege->losses_garrison;
    if (!own) {
        view.denial = army_denial(context, {{ArmyDenial::NotOwner}});
        return view;
    }

    // Every investing regiment belongs to this house and is visible to its owner.
    // Foreign sieges expose only the public investment, never their pending orders or forecasts.
    const auto& rules = military_rules(context);
    view.ordered = siege->assault_ordered == Siege::kAssaultOrdered;
    const auto reasons =
        check_siege(context.world, context.viewer, {siege->lead_army, siege->province, 2}, &rules);
    view.can_assault = reasons.empty();
    view.denial = army_denial(context, reasons);
    if (reasons.size() == 1 && reasons.front().code == ArmyDenial::AssaultNotReady) {
        if (view.ordered)
            view.denial = context.loc.format("ui.army.view.assault_queued");
        else if (siege->assault_recovering(context.world.today()))
            view.denial =
                context.loc.format("ui.army.view.assault_retry",
                                   {loc::Arg("date", format_date(context.loc, siege->assault_retry_on()))});
    }
    economy::Breakdown progress;
    if (const auto forecast = siege_forecast(context.world, rules, id, &progress, &view.weeks_to_surrender)) {
        view.next_progress_pm = forecast->siege.progress_pm;
        view.progress = army_explanation(context, progress);
    }
    view.loss_multiplier_pm = assault_loss_multiplier(rules, fort->wall_pm);
    economy::Breakdown assault;
    if (const auto forecast =
            assault_forecast(context.world, rules, id, context.rules.army_routes, &assault)) {
        view.victory_pm = forecast->p_win_pm;
        view.assault = army_explanation(context, assault);
    }
    return view;
}

}  // namespace pat::game
