#include "pat/sim/religion/systems.hpp"

#include "pat/sim/religion/church.hpp"
#include "pat/sim/religion/council.hpp"
#include "pat/sim/religion/favor.hpp"
#include "pat/sim/religion/shares.hpp"
#include "pat/sim/religion/stance.hpp"
#include "pat/sim/simulation.hpp"

#include <utility>

namespace pat::sim {
namespace {
// Monthly policy and daily passes share the same immutable rule set.
class ChurchSystem final : public System {
public:
    enum class Pass { Monthly, Transitions, Favor };

    ChurchSystem(std::shared_ptr<const religion::ReligionRules> rules, Pass pass)
        : rules_(std::move(rules)), hash_(rules_->hash()), pass_(pass) {}

    std::string_view name() const override {
        if (pass_ == Pass::Monthly)
            return "church.monthly";
        return pass_ == Pass::Transitions ? "religion.transitions" : "religion.favor";
    }
    Cadence cadence() const override { return pass_ == Pass::Monthly ? Cadence::Monthly : Cadence::Daily; }
    void run(World& world, TickContext& context) override {
        if (!world.religion_enabled() || world.religion_rules_hash() != hash_)
            return;
        switch (pass_) {
            case Pass::Monthly:
                religion::church_monthly(world, context, *rules_);
                break;
            case Pass::Transitions:
                religion::stance_transitions(world, context, *rules_);
                religion::council_transitions(world, context, *rules_);
                break;
            case Pass::Favor:
                religion::tick_favor(world, *rules_);
                break;
        }
    }

private:
    std::shared_ptr<const religion::ReligionRules> rules_;
    std::uint64_t hash_;
    Pass pass_;
};

class ShareSystem final : public System {
public:
    ShareSystem(std::shared_ptr<const religion::ReligionRules> rules,
                std::shared_ptr<const army::ProvinceGraph> graph,
                std::vector<ProvinceId> provinces)
        : rules_(std::move(rules)), hash_(rules_->hash()), graph_(std::move(graph)),
          provinces_(std::move(provinces)) {}

    std::string_view name() const override { return "religion.shares"; }
    Cadence cadence() const override { return Cadence::Daily; }
    void run(World& world, TickContext&) override {
        if (world.religion_enabled() && world.religion_rules_hash() == hash_)
            religion::tick_faith_shares(world, *rules_, graph_.get(), provinces_);
    }

private:
    std::shared_ptr<const religion::ReligionRules> rules_;
    std::uint64_t hash_;
    std::shared_ptr<const army::ProvinceGraph> graph_;
    std::vector<ProvinceId> provinces_;
};
}  // namespace

void install_religion_systems(Simulation& simulation,
                              std::shared_ptr<const religion::ReligionRules> rules,
                              std::shared_ptr<const army::ProvinceGraph> graph,
                              std::vector<ProvinceId> graph_provinces) {
    if (!rules)
        rules = std::make_shared<const religion::ReligionRules>(religion::ReligionRules::defaults());
    simulation.set_religion_content(rules);
    // A monthly command emitted on the decision date must precede the Council outcome.
    simulation.add_system(std::make_unique<ChurchSystem>(rules, ChurchSystem::Pass::Monthly));
    simulation.add_system(std::make_unique<ChurchSystem>(rules, ChurchSystem::Pass::Transitions));
    simulation.add_system(std::make_unique<ChurchSystem>(rules, ChurchSystem::Pass::Favor));
    simulation.add_system(
        std::make_unique<ShareSystem>(std::move(rules), std::move(graph), std::move(graph_provinces)));
}

}  // namespace pat::sim
