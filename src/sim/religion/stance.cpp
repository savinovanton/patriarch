#include "pat/sim/religion/stance.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/ai/faith_view.hpp"
#include "pat/sim/ai/reasons.hpp"
#include "pat/sim/ai/view.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/religion/commands.hpp"
#include "pat/sim/religion/favor.hpp"
#include "pat/sim/system.hpp"

#include <algorithm>
#include <limits>

namespace pat::sim::religion {
namespace {

using Verdict = core::Result<void, CommandError>;

const StanceCost* stance_cost(const ReligionRules& rules, FaithStance target) {
    switch (target) {
        case FaithStance::Schism:
            return &rules.stance_costs[0];
        case FaithStance::Support:
            return &rules.stance_costs[1];
        default:
            return nullptr;
    }
}

Verdict invalid_stance(FaithStance target) {
    return deny(target == FaithStance::Convert || target == FaithStance::Found ? Denial::StanceReserved
                                                                               : Denial::BadValue,
                Rejection::InvalidArgument);
}

bool has_live_head(const World& world, DynastyId house) {
    return world.is_alive(world.dynasties().head[house.index()]);
}

Date transition_due(Date start, const ReligionRules& rules) {
    return date_plus_months(start, rules.stance_transition_months);
}

int cooldown_months(const ReligionRules& rules) {
    return 12 * rules.stance_cooldown_years;
}

Date completion_cooldown(Date completed, const ReligionRules& rules) {
    return date_plus_months(completed, cooldown_months(rules));
}

void record_stance(World& world, LogKind kind, DynastyId house, std::uint8_t target, FaithStance from) {
    (void)world.append_religion_log(
        {0, kNoDate, kind, house.value(), target, static_cast<std::int32_t>(from)});
}

}  // namespace

Verdict validate_command(const World& world,
                         DynastyId actor,
                         const cmd::SetFaithStance& command,
                         const CommandContent& content) {
    if (auto allowed = validate_house(world, actor, command.house, content, false); !allowed)
        return allowed;
    const auto& rules = rules_for(content);
    const auto target = static_cast<FaithStance>(command.target);
    if (!stance_cost(rules, target))
        return invalid_stance(target);

    const auto row = world.dynasty_faith(command.house);
    const Date today = world.today();
    if (today < row.locked_until)
        return deny(Denial::Locked, Rejection::InvalidState, row.locked_until);
    if (row.pending_target != 0) {
        if (target != row.stance)
            return deny(Denial::TransitionPending, Rejection::InvalidState);
        if (!is_sane_date(date_plus_months(today, rules.stance_cancel_cooldown_months)))
            return deny(Denial::BadValue, Rejection::InvalidArgument);
        return Verdict::ok();
    }
    if (target == row.stance)
        return deny(Denial::SameStance, Rejection::InvalidState);
    if (today < row.cooldown_until)
        return deny(Denial::Cooldown, Rejection::InvalidState, row.cooldown_until);
    if (!has_live_head(world, command.house))
        return deny(Denial::NotAuthorized, Rejection::NotAuthorized);
    if (!is_sane_date(completion_cooldown(transition_due(today, rules), rules)))
        return deny(Denial::BadValue, Rejection::InvalidArgument);
    return Verdict::ok();
}

void apply_command(World& world, const cmd::SetFaithStance& command, const CommandContent& content) {
    const auto& rules = rules_for(content);
    auto row = world.dynasty_faith(command.house);
    if (row.pending_target != 0) {
        const auto cancelled = row.pending_target;
        clear_pending_stance(row);
        row.cooldown_until = date_plus_months(world.today(), rules.stance_cancel_cooldown_months);
        PAT_VERIFY(world.set_dynasty_faith(row));
        record_stance(world, LogKind::StanceCancelled, command.house, cancelled, row.stance);
        return;
    }

    // Capture the explanation before the start price changes favour. A rejected or cancelled
    // order never reaches this path, and the player's decisions have no AI explanation.
    std::optional<ai::FaithPosition> explanation;
    if (!game::is_player(world, command.house)) {
        const auto& policies = ai::rules_or_default(content.ai);
        auto view_content = content;
        view_content.religion = &rules;
        const ai::AiView view(world, command.house, policies, nullptr, nullptr, &view_content);
        const auto agent = view.agent();
        const auto bias =
            agent ? policies.archetypes[static_cast<std::size_t>(agent->archetype) - 1].faith_bias_pm : 1000;
        explanation = view.faith_stance(bias);
    }
    row.pending_target = command.target;
    row.pending_since = world.today();
    row.pending_due = transition_due(row.pending_since, rules);
    if (static_cast<FaithStance>(command.target) == FaithStance::Schism)
        change_favor(world, row, 100LL * rules.stance_schism_start_favor, rules);
    PAT_VERIFY(world.set_dynasty_faith(row));
    record_stance(world, LogKind::StanceStarted, command.house, command.target, row.stance);
    if (explanation) {
        const auto& details = explanation->evaluation.breakdown;
        // The utility's five terms are in ascending code order; threshold metadata comes last.
        for (const auto index : ai::strongest_terms(details, true, true)) {
            const auto& term = details.node(index);
            (void)world.append_religion_log({0,
                                             kNoDate,
                                             LogKind::AiStance,
                                             command.house.value(),
                                             term.code,
                                             static_cast<std::int32_t>(term.value)});
        }
    }
}

Verdict validate_command(const World& world,
                         DynastyId actor,
                         const cmd::ApplyFaithStance& command,
                         const CommandContent& content) {
    if (auto allowed = validate_house(world, actor, command.house, content, true); !allowed)
        return allowed;
    if (command.source != cmd::ApplyFaithStance::kTransition &&
        command.source != cmd::ApplyFaithStance::kEvent)
        return deny(Denial::BadValue, Rejection::InvalidArgument);

    const auto& rules = rules_for(content);
    const auto target = static_cast<FaithStance>(command.target);
    const auto* cost = stance_cost(rules, target);
    if (cost == nullptr)
        return invalid_stance(target);
    if (std::ranges::find(rules.faiths, command.faith, &FaithDef::id) == rules.faiths.end())
        return deny(Denial::UnknownFaith, Rejection::InvalidArgument);
    if (command.faith != cost->faith)
        return deny(Denial::BadValue, Rejection::InvalidArgument);

    const auto row = world.dynasty_faith(command.house);
    if (command.source == cmd::ApplyFaithStance::kTransition &&
        (!has_live_head(world, command.house) || row.pending_target != command.target ||
         world.today() < row.pending_due))
        return deny(Denial::TransitionPending, Rejection::InvalidState);
    if (target == row.stance)
        return deny(Denial::SameStance, Rejection::InvalidState);
    if (!is_sane_date(completion_cooldown(world.today(), rules)))
        return deny(Denial::BadValue, Rejection::InvalidArgument);
    return Verdict::ok();
}

void apply_command(World& world, const cmd::ApplyFaithStance& command, const CommandContent& content) {
    const auto& rules = rules_for(content);
    auto row = world.dynasty_faith(command.house);
    const auto previous = row.stance;
    row.stance = static_cast<FaithStance>(command.target);
    row.faith = command.faith;
    row.since = world.today();
    row.cooldown_until = completion_cooldown(row.since, rules);
    clear_pending_stance(row);
    const std::int64_t delta = command.source == cmd::ApplyFaithStance::kTransition
                                   ? 100LL * stance_cost(rules, row.stance)->favor - row.favor_x100
                                   : 0;
    change_favor(world, row, delta, rules);
    PAT_VERIFY(world.set_dynasty_faith(row));

    auto meta = world.religion().meta;
    if (meta.stance_changes != std::numeric_limits<std::uint32_t>::max()) {
        ++meta.stance_changes;
        PAT_VERIFY(world.set_religion_meta(meta));
    }
    record_stance(world, LogKind::StanceApplied, command.house, command.target, previous);
}

void stance_transitions(World& world, TickContext& context, const ReligionRules& rules) {
    // This pass runs after the boundary. Its commands will be processed tomorrow.
    const Date boundary = context.date + 1;
    for (const auto& [due, house] : world.religion_transitions()) {
        if (due > boundary)
            break;
        if (!has_live_head(world, house))
            continue;
        const auto target = world.dynasty_faith(house).pending_target;
        const auto* cost = stance_cost(rules, static_cast<FaithStance>(target));
        PAT_ASSERT(cost != nullptr, "invalid indexed stance target {}", target);
        context.emit(Command{
            {}, cmd::ApplyFaithStance{house, target, cost->faith, cmd::ApplyFaithStance::kTransition}});
    }
}

std::vector<Command>
stance_followups(const World& world, const cmd::ApplyFaithStance& command, const CommandContent& content) {
    if (command.source != cmd::ApplyFaithStance::kTransition)
        return {};
    const auto& cost = *stance_cost(rules_for(content), static_cast<FaithStance>(command.target));
    std::vector<Command> effects;
    effects.reserve(3);
    if (world.dynasty_mode() && content.court != nullptr)
        effects.push_back({{},
                           cmd::AdjustFavor{command.house,
                                            100 * cost.emperor_favor,
                                            0,
                                            static_cast<std::uint16_t>(ReligionReason::StanceApplied)}});
    effects.push_back({{}, cmd::AdjustHonorWithReason{command.house, cost.honor}});
    effects.push_back({{}, cmd::AdjustUnity{command.house, core::Fixed32::from_int(cost.unity)}});
    return effects;
}

economy::Breakdown faith_stance_preview(const World& world,
                                        DynastyId house,
                                        FaithStance target,
                                        const ReligionRules& rules,
                                        bool court_enabled,
                                        Date* cooldown_until) {
    if (cooldown_until != nullptr)
        *cooldown_until = kNoDate;
    const auto* cost = stance_cost(rules, target);
    if (!world.religion_enabled() || !world.exists(house) || world.dynasty_extinct(house) || cost == nullptr)
        return {};
    const auto row = world.dynasty_faith(house);
    if (row.stance == target)
        return {};

    if (cooldown_until != nullptr) {
        // A newly submitted order first reaches the command processor at tomorrow's boundary.
        const Date due = row.pending_target == static_cast<std::uint8_t>(target)
                             ? row.pending_due
                             : transition_due(std::max(world.today() + 1, row.cooldown_until), rules);
        *cooldown_until = completion_cooldown(due, rules);
    }
    economy::Breakdown result;
    result.begin(21800, economy::Unit::Hundredths, 0);
    result.add_term(economy::kRootNode, 21801, 100LL * cost->favor - row.favor_x100);
    result.add_term(economy::kRootNode, 21802, court_enabled ? 100LL * cost->emperor_favor : 0);
    result.add_term(economy::kRootNode, 21803, 100LL * cost->honor);
    result.add_term(economy::kRootNode, 21804, 100LL * cost->unity);
    result.add_term(economy::kRootNode, 21805, 0);
    PAT_VERIFY(result.set_total_from_children());
    return result;
}

}  // namespace pat::sim::religion
