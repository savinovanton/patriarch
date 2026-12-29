#include "pat/sim/ai/army_view.hpp"

#include "pat/sim/ai/budget.hpp"
#include "pat/sim/ai/view.hpp"
#include "pat/sim/army/advisor.hpp"
#include "pat/sim/army/rules.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <utility>
#include <variant>

namespace pat::sim::ai {
namespace {
bool enabled(const World& world, const CommandContent* content, DynastyId house) {
    return content && content->army_routes && world.army_enabled() && world.economy_present() &&
           world.dynasty_mode() && world.exists(house) && is_ai_managed(world, house);
}
}  // namespace

std::uint64_t AiView::army_work() const {
    if (!enabled(world_, content_, viewer_))
        return 0;
    const army::Owner owner{army::OwnerKind::Dynasty, viewer_};
    // Only the house and military objectives on its own land can produce orders. Neither a
    // neighbouring column nor an undiscovered revolt may change the cost in the decision log.
    auto count = static_cast<std::uint64_t>(world_.army_count(owner));
    for (const auto& unit : world_.army().armies) {
        if (unit.owner_kind == army::OwnerKind::Rebels && unit.pos_kind == army::PosKind::InProvince &&
            owns_army_province(world_, owner, unit.province))
            ++count;
    }
    for (const auto& fort : world_.army().fortresses) {
        if (fort.holder == army::FortHolder::Rebels && owns_army_province(world_, owner, fort.province))
            ++count;
    }
    // Table in ai-model section 9: at most 100 assessments per complete military survey.
    return std::min<std::uint64_t>(100, count) * static_cast<std::uint64_t>(rules_.budget.battle_wu);
}

std::vector<ArmyChoice> AiView::army_choices() const {
    if (!enabled(world_, content_, viewer_))
        return {};
    const auto queued = pending_ ? std::span<const Command>(*pending_) : std::span<const Command>{};
    const auto snapshot = army::army_snapshot(world_, *content_, {army::OwnerKind::Dynasty, viewer_}, queued);
    auto proposals = army::propose_army_orders(snapshot, army::rules_or_defaults(content_->army));
    std::vector<ArmyChoice> choices;
    choices.reserve(proposals.size());
    for (auto& proposal : proposals) {
        auto& command = proposal.command;
        const auto tag = type_of(command);
        auto goal = GoalKind::KeepOrder;
        const auto unit_key = [](army::ArmyId id) { return object_key(ObjKind::Army, id); };
        std::uint64_t key = 0;
        switch (tag) {
            case CommandType::OrderMove:
                if (proposal.win_pm && *proposal.win_pm < rules_.goals.attack_probability_min_pm)
                    continue;
                key = unit_key(std::get<cmd::OrderMove>(command.payload).army);
                break;
            case CommandType::OrderSiege:
                key = unit_key(std::get<cmd::OrderSiege>(command.payload).army);
                break;
            case CommandType::AssignToFront:
                goal = snapshot.protect_house ? GoalKind::ProtectSelf : GoalKind::GainFavor;
                key = unit_key(std::get<cmd::AssignToFront>(command.payload).army);
                break;
            case CommandType::RaiseArmy:
                // A levy has no id (or target province) until the order settles.
                key = object_key(ObjKind::Dynasty, viewer_.value());
                break;
            case CommandType::DisbandArmy:
                key = unit_key(std::get<cmd::DisbandArmy>(command.payload).army);
                break;
            default:
                continue;
        }
        const auto score =
            proposal.win_pm ? static_cast<std::int32_t>(*proposal.win_pm) : economy::kPermilleOne;
        choices.push_back({goal,
                           std::move(command.payload),
                           {key,
                            static_cast<std::uint16_t>(tag),
                            score,
                            proposal.win_pm.has_value(),
                            false,
                            {attention_cost(rules_.command_costs, tag), 0}}});
    }
    return choices;
}
}  // namespace pat::sim::ai
