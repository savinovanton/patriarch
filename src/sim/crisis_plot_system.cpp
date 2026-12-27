#include "pat/sim/calendar.hpp"
#include "pat/sim/crisis/plot.hpp"
#include "pat/sim/crisis/plot_math.hpp"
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
