#include "pat/game/court_context.hpp"

#include "pat/game/action_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/court/parties.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/world.hpp"
#include "pat/ui/character_snapshot.hpp"

#include <utility>

namespace pat::game {

bool court_available(const CourtContext& ctx) {
    if (!ctx.rules.court || !ctx.world.dynasty_mode() || !ctx.world.exists(ctx.viewer))
        return false;
    const auto player = sim::game::player_dynasty(ctx.world);
    return !player.valid() || ctx.viewer == player;
}

namespace {
BreakdownTooltip court_tooltip(const loc::Localizer& loc) {
    BreakdownTooltip options;
    options.label = [&](const sim::economy::BreakdownNode& node) {
        const auto key = sim::court_term_key(node.code);
        return loc.format(key.empty() ? std::string_view{"ui.explain.unknown_term"} : key);
    };
    return options;
}
}  // namespace

ui::Explanation court_explanation(const loc::Localizer& loc, const sim::economy::Breakdown& tree) {
    if (tree.empty())
        return {};
    return breakdown_explanation(loc, tree, court_tooltip(loc));
}

ui::Explanation court_decision_explanation(const loc::Localizer& loc, const sim::economy::Breakdown& tree) {
    if (tree.empty())
        return {};
    return decision_explanation(loc, tree, court_tooltip(loc));
}

std::string court_refusal(const loc::Localizer& loc, const sim::CommandError& error) {
    // All court commands share one code namespace and the same fallback for generic errors.
    return command_rejection_explanation(loc, sim::CommandType::PetitionForOffice, error).label;
}

std::vector<ui::CourtDenialView> court_denials(const CourtContext& ctx, const sim::OfficeDenials& source) {
    using Code = sim::CourtDenial;
    std::vector<ui::CourtDenialView> rows;
    for (const auto& denial : source) {
        const auto key = sim::court_denial_key(denial.code);
        auto a = denial.a;
        std::string text;
        if (denial.code == Code::PetitionLimit)
            a = ctx.rules.court->balance.max_petitions_per_dynasty;
        if (denial.code == Code::PartySupportCooldown)
            a = sim::court::party_support_days_left(ctx.world, *ctx.rules.court, ctx.viewer);
        if (denial.code == Code::GiftInvalid) {
            text = ctx.loc.format(
                key, {loc::Arg("a", format_money(ctx.loc, ctx.rules.court->balance.gift_max_kop))});
        } else if (denial.code == Code::SkillTooLow && a >= 0 &&
                   static_cast<std::size_t>(a) < ui::kSkillCount) {
            text = ctx.loc.format(
                "ui.court_view.skill_required",
                {loc::Arg("skill", ctx.loc.format(ui::kSkillKeys[static_cast<std::size_t>(a)])),
                 loc::Arg("level", denial.b)});
        } else if (denial.code == Code::DateWindowClosed && a == 0) {
            text = ctx.loc.format("ui.court_view.retired");
        } else if (denial.code == Code::None || key.empty()) {
            text = ctx.loc.format("ui.reason.unavailable");
        } else {
            text = ctx.loc.format(key, {loc::Arg("a", a), loc::Arg("b", denial.b)});
        }
        rows.push_back({static_cast<std::uint16_t>(denial.code), a, denial.b, std::move(text)});
    }
    return rows;
}

}  // namespace pat::game
