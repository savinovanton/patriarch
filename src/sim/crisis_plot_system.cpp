#include "pat/sim/army/rules.hpp"
#include "pat/sim/calendar.hpp"
#include "pat/sim/command_changes.hpp"
#include "pat/sim/crisis/coup.hpp"
#include "pat/sim/crisis/guard.hpp"
#include "pat/sim/crisis/plot.hpp"
#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/system.hpp"
#include "pat/sim/world.hpp"

#include <utility>

#include "permille_bucket.hpp"

namespace pat::sim::crisis {
namespace {

class PlotSystem final : public System {
public:
    explicit PlotSystem(std::shared_ptr<const CrisisRules> rules) : rules_(std::move(rules)) {}

    std::string_view name() const override { return "crisis.plots"; }
    Cadence cadence() const override { return Cadence::Daily; }

    void run(World& world, TickContext& context) override {
        // The monthly calculation runs first. Compose shocks with its pending shift rather
        // than replacing it, including when another command already moved the same gauge.
        if (!context.guard_changes.empty() && context.content && context.content->court &&
            world.crisis().realm.enabled) {
            const auto& military = army::rules_or_defaults(context.content->army);
            for (const auto& change : context.guard_changes) {
                const bool lost = change.kind == GuardChange::Kind::Defeated;
                const auto shift = lost ? military.guard_shift_destroyed : military.guard_shift_unreliable;
                auto control = adjust_guard_control(
                    world, *context.content->court, *rules_, shift * 100, context.emitted, &military);
                control.reason = lost ? cmd::SetGuardControl::kDestroyed : cmd::SetGuardControl::kUnreliable;
                context.emit({{}, control});
            }
        }
        using Advance = cmd::AdvancePlot;
        for (const auto& plot : world.crisis().plots) {
            if (plot.state == PlotState::Executing || !is_weekly_slot(plot.id, context.date))
                continue;
            const auto week = calculate_plot_week(world, plot, *rules_);
            // The stream advances exactly once per due plot, including idle and zero-risk weeks.
            const auto roll = permille_bucket(world.rng().stream("crisis.plot", 0).next_u32());
            Advance next{plot.id,
                         Advance::kWeekly,
                         week.readiness_x100,
                         week.secrecy_x100,
                         week.exposure_x100,
                         plot.known};
            if (week.idle) {
                next.step = Advance::kVoid;
            } else if (roll < static_cast<std::uint32_t>(week.detect_pm)) {
                next.step = Advance::kDiscovered;
                next.known = kPlotKnown;
                next.exposure_x100 = plot.exposure_x100;
            } else if (week.readiness_x100 == kMaxPointsX100 && plot.state == PlotState::Forming) {
                next.step = Advance::kReady;
            }
            context.emit(Command{{}, next});
            // Discovery and closure take priority. Never commit on behalf of the player.
            if (next.step != Advance::kWeekly || plot.state != PlotState::Ready ||
                game::is_player(world, plot.organizer) || !context.content)
                continue;
            const cmd::ExecuteCoup order{plot.id};
            if (validate_plot_command(world, plot.organizer, order, *context.content) &&
                preview_coup(world, plot, *context.content).p_success >=
                    rules_->balance.coup_ai_coup_min_pm) {
                context.emit({plot.organizer, order});
            }
        }
    }

private:
    std::shared_ptr<const CrisisRules> rules_;
};

}  // namespace

std::unique_ptr<System> make_plot_system(std::shared_ptr<const CrisisRules> rules) {
    return std::make_unique<PlotSystem>(std::move(rules));
}

}  // namespace pat::sim::crisis
