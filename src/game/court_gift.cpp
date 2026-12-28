#include "pat/game/court_gift.hpp"

#include "pat/game/court_favor_view.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/economy/money.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace pat::game {
namespace {
constexpr std::array<std::int64_t, 4> kRubles{100, 500, 1000, 1500};
}

ui::GiftSnapshot court_gift_snapshot(const CourtContext& ctx, std::size_t selected) {
    ui::GiftSnapshot result;
    result.selected = std::min(selected, kRubles.size() - 1);
    for (const auto rubles : kRubles) {
        // All four constants fit in int64_t after conversion to kopecks.
        const auto favor = build_favor_view(ctx, rubles * 100);
        ui::GiftStepView step;
        step.rubles = rubles;
        step.favor_x100 = favor.gift_change_x100;
        step.affordable = favor.available && favor.can_gift;
        if (favor.available) {
            step.treasury_kop = favor.treasury_kop;
            step.treasury_after_kop = favor.remaining_kop;
            step.treasury_after_rubles = favor.remaining_kop / 100;
            step.shortfall_kop =
                std::max<std::int64_t>(0, sim::economy::saturating_sub(rubles * 100, favor.treasury_kop));
        }
        if (!step.affordable)
            step.denial =
                favor.gift_refusal.empty() ? ctx.loc.format("ui.court.gift.unavailable") : favor.gift_refusal;
        result.steps.push_back(std::move(step));
    }
    return result;
}

std::optional<sim::Command> court_gift_order(const CourtContext& ctx, std::int64_t rubles) {
    if (std::find(kRubles.begin(), kRubles.end(), rubles) == kRubles.end() || !court_available(ctx))
        return std::nullopt;
    const sim::Command command{ctx.viewer, sim::cmd::GiftToEmperor{ctx.viewer, rubles * 100}};
    if (!sim::validate(ctx.world, command, ctx.rules))
        return std::nullopt;
    return command;
}
}  // namespace pat::game
