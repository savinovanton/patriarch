#include "pat/sim/army/crown_commanders.hpp"

#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/rules.hpp"
#include "pat/sim/court/office_effects.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <memory>
#include <vector>

namespace pat::sim::army {
namespace {
class CommanderSystem final : public System {
public:
    std::string_view name() const override { return "army.commanders"; }
    Cadence cadence() const override { return Cadence::Daily; }

    void run(World& world, TickContext& tick) override {
        if (!world.dynasty_mode() || !world.army_enabled() || !world.economy_present() || !tick.content)
            return;
        auto candidates = tick.content->court ? court::guard_commanders(world, *tick.content->court)
                                              : std::vector<CharacterId>{};
        std::ranges::sort(candidates);
        candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
        const auto& rules = rules_or_defaults(tick.content->army);
        std::vector<CharacterId> assigned;
        for (const bool guards : {true, false}) {
            for (const auto& army : world.army().armies) {
                if (army.owner_kind != OwnerKind::Crown || (army.tag == ArmyTag::Guard) != guards ||
                    (world.is_alive(army.commander) && !world.commander_recovering(army.commander)))
                    continue;
                CharacterId replacement;
                for (const auto person : candidates) {
                    if (std::ranges::find(assigned, person) != assigned.end() ||
                        !check_commander(world, rules, tick.content->court, army.side(), person, 0, army.tag)
                             .empty())
                        continue;
                    replacement = person;
                    assigned.push_back(person);
                    break;
                }
                if (replacement.valid() || army.commander.valid())
                    tick.emit({{}, cmd::AssignCommander{army.id, replacement}});
            }
        }
        for (const auto& army : world.army().armies) {
            if (army.owner_kind == OwnerKind::Dynasty && army.commander.valid() &&
                (!world.is_alive(army.commander) || world.commander_recovering(army.commander)))
                tick.emit({army.owner, cmd::AssignCommander{army.id, {}}});
        }
    }
};
}  // namespace

void install_army_commander_system(Simulation& simulation) {
    simulation.add_system(std::make_unique<CommanderSystem>());
}

}  // namespace pat::sim::army
