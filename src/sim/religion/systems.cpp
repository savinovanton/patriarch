#include "pat/sim/religion/systems.hpp"

#include "pat/sim/court/commands.hpp"
#include "pat/sim/religion/ai_stance.hpp"
#include "pat/sim/religion/church.hpp"
#include "pat/sim/religion/council.hpp"
#include "pat/sim/religion/economy.hpp"
#include "pat/sim/religion/favor.hpp"
#include "pat/sim/religion/shares.hpp"
#include "pat/sim/religion/stance.hpp"
#include "pat/sim/simulation.hpp"

#include <cstdint>
#include <utility>
#include <variant>

namespace pat::sim {
namespace {

void mixed_marriage_favor(const World& world, TickContext& context, const religion::ReligionRules& rules) {
    for (const auto& marriage : context.mixed_marriages) {
        // Moving the last bride can empty the original house and erase its faith row.
        if (marriage.command_index >= context.applied_commands.size() || !world.exists(marriage.recipient) ||
            world.dynasty_extinct(marriage.recipient)) {
            continue;
        }
        const auto& applied = context.applied_commands[marriage.command_index];
        if (applied.accepted() && std::holds_alternative<cmd::Wed>(applied.command.payload)) {
            context.emit({{},
                          cmd::AdjustChurchFavor{
                              marriage.recipient,
                              rules.marriage_mixed_favor * 100,
                              static_cast<std::uint16_t>(religion::ReligionReason::MixedMarriage)}});
        }
    }
}

// Monthly policy and daily passes share the same immutable rule set.
class ChurchSystem final : public System {
public:
    enum class Pass { Monthly, Transitions, Favor, AiStance };

    ChurchSystem(std::shared_ptr<const religion::ReligionRules> rules, Pass pass)
        : rules_(std::move(rules)), hash_(rules_->hash()), pass_(pass) {}

    std::string_view name() const override {
        if (pass_ == Pass::Monthly)
            return "church.monthly";
        if (pass_ == Pass::AiStance)
            return "religion.ai_stance";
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
                mixed_marriage_favor(world, context, *rules_);
                break;
            case Pass::Favor:
                religion::tick_favor(world, *rules_, context.religion_changes);
                break;
            case Pass::AiStance:
                religion::ai_stance(world, context, *rules_);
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
    void run(World& world, TickContext& context) override {
        if (world.religion_enabled() && world.religion_rules_hash() == hash_)
            religion::tick_faith_shares(world, *rules_, graph_.get(), provinces_, context.religion_changes);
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
    simulation.set_religion_effect_source(religion::make_religion_effect_source(rules));
    // A monthly command emitted on the decision date must precede the Council outcome.
    simulation.add_system(std::make_unique<ChurchSystem>(rules, ChurchSystem::Pass::Monthly));
    simulation.add_system(std::make_unique<ChurchSystem>(rules, ChurchSystem::Pass::Transitions));
    simulation.add_system(std::make_unique<ChurchSystem>(rules, ChurchSystem::Pass::Favor));
    simulation.add_system(std::make_unique<ChurchSystem>(rules, ChurchSystem::Pass::AiStance));
    simulation.add_system(
        std::make_unique<ShareSystem>(std::move(rules), std::move(graph), std::move(graph_provinces)));
}

}  // namespace pat::sim
