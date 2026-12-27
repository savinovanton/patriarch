#include "pat/core/assert.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/crisis/coup.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/system.hpp"
#include "pat/sim/world.hpp"

#include <cstddef>
#include <utility>

#include "permille_bucket.hpp"

namespace pat::sim::crisis {

void explain_coup_power(const CoupEstimate& odds, economy::Breakdown& difference) {
    difference.begin(16400, economy::Unit::Hundredths, odds.diff_x100);
    for (std::size_t i = 0; i < odds.terms.size(); ++i) {
        const bool defense = i >= static_cast<std::size_t>(CoupTerm::LoyalGarrison);
        difference.add_term(economy::kRootNode,
                            static_cast<std::uint16_t>(16401 + i),
                            defense ? -odds.terms[i] : odds.terms[i]);
    }
}

CoupEstimate preview_coup(const World& world,
                          const Plot& plot,
                          const CommandContent& content,
                          economy::Breakdown* difference,
                          economy::Breakdown* chance) {
    if (!content.crisis || !world.crisis().realm.enabled) {
        if (difference)
            *difference = {};
        if (chance)
            *chance = {};
        return {};
    }
    const auto odds = estimate_coup(coup_inputs(world, plot, content), *content.crisis);
    if (difference)
        explain_coup_power(odds, *difference);
    if (chance) {
        chance->begin(16420, economy::Unit::Permille, odds.p_success);
        chance->add_term(economy::kRootNode, 16421, odds.sigmoid_pm);
        // Conditional rate on the remainder, not an additional chance of outright success.
        chance->add_term(economy::kRootNode, 16422, 0, odds.partial_share_pm);
        chance->add_step(economy::kRootNode, 16423, odds.sigmoid_pm, odds.p_success);
    }
    return odds;
}

namespace {

class CoupSystem final : public System {
public:
    explicit CoupSystem(std::shared_ptr<const CrisisRules> rules) : rules_(std::move(rules)) {}

    std::string_view name() const override { return "crisis.coup"; }
    Cadence cadence() const override { return Cadence::Daily; }

    void run(World& world, TickContext& context) override {
        if (!world.crisis().realm.enabled || !context.content || !context.content->crisis)
            return;
        for (const auto& plot : world.crisis().plots) {
            if (plot.state != PlotState::Executing)
                continue;
            const auto odds = preview_coup(world, plot, *context.content);
            const auto roll =
                static_cast<std::uint16_t>(permille_bucket(world.rng().stream("crisis.coup", 0).next_u32()));
            const auto draw = roll_coup(odds, *rules_, roll);
            context.emit({{},
                          cmd::ResolveCoup{plot.id,
                                           draw.outcome,
                                           draw.severity,
                                           roll,
                                           odds.p_success,
                                           odds.p_partial,
                                           odds.terms}});
        }
    }

private:
    std::shared_ptr<const CrisisRules> rules_;
};

}  // namespace

std::unique_ptr<System> make_coup_system(std::shared_ptr<const CrisisRules> rules) {
    PAT_VERIFY(rules != nullptr);
    return std::make_unique<CoupSystem>(std::move(rules));
}

}  // namespace pat::sim::crisis
