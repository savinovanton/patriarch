#include "pat/sim/army/advisor.hpp"
#include "pat/sim/calendar.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/simulation.hpp"

#include <memory>
#include <utility>

namespace pat::sim::army {
namespace {
class ArmyAiSystem final : public System {
public:
    std::string_view name() const override { return "army.ai"; }
    Cadence cadence() const override { return Cadence::Daily; }

    void run(World& world, TickContext& tick) override {
        if (!world.army_enabled() || !world.dynasty_mode() || !world.economy_present() || !tick.content ||
            !tick.content->army_routes)
            return;
        // The crown occupies slot zero. Dynasty zero has a separate slot even where the
        // crown's cash happens to share a dynasty ledger. The two sides never share commands.
        if (is_weekly_slot(0, tick.date))
            decide(world, tick, {OwnerKind::Crown, {}});
        for (std::uint32_t id = 0; id < world.dynasties().size(); ++id) {
            if (!is_weekly_slot(id + 1, tick.date))
                continue;
            const DynastyId house(id);
            const Owner owner{OwnerKind::Dynasty, house};
            if (world.dynasty_extinct(house) || game::is_player(world, house) ||
                house_ai_mode(world, house) == HouseAiMode::Player || is_ai_managed(world, house) ||
                !world.army_count(owner))
                continue;
            decide(world, tick, owner);
        }
    }

private:
    static void decide(const World& world, TickContext& tick, Owner owner) {
        const auto facts = army_snapshot(world, *tick.content, owner, tick.emitted);
        const auto& rules = rules_or_defaults(tick.content->army);
        for (auto& command : propose_army_commands(facts, rules))
            tick.emit(std::move(command));
    }
};
}  // namespace

void install_army_ai_system(Simulation& simulation) {
    simulation.add_system(std::make_unique<ArmyAiSystem>());
}
}  // namespace pat::sim::army
