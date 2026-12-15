#include "pat/sim/influence_systems.hpp"

#include "pat/sim/influence_rules.hpp"
#include "pat/sim/simulation.hpp"

#include <memory>

namespace pat::sim {

namespace {

class InfluenceSystem final : public System {
public:
    InfluenceSystem(const InfluenceRules& rules, const MarriageRules& marriage_rules)
        : rules_(rules), marriage_rules_(marriage_rules) {}

    [[nodiscard]] std::string_view name() const override { return "dynasty.influence"; }
    [[nodiscard]] Cadence cadence() const override { return Cadence::Monthly; }

    void run(World& world, TickContext& context) override {
        if (!world.dynasty_mode()) {
            return;
        }
        const auto incomes = influence_income_all(world, rules_, marriage_rules_);
        context.budget.spend(incomes.size() + world.court().offices.size() + world.living().size());
        for (std::size_t i = 0; i < incomes.size(); ++i) {
            if (const auto delta = incomes[i].delta_x100; delta != 0) {
                const DynastyId dynasty(static_cast<std::uint32_t>(i));
                context.emit({{}, cmd::AdjustInfluence{dynasty, delta, InfluenceReason::Monthly}});
            }
        }
    }

private:
    const InfluenceRules rules_;
    const MarriageRules marriage_rules_;
};

}  // namespace

void install_influence_systems(Simulation& simulation,
                               const InfluenceRules& rules,
                               const MarriageRules& marriage_rules) {
    simulation.add_system(std::make_unique<InfluenceSystem>(rules, marriage_rules));
}

}  // namespace pat::sim
