#include "pat/sim/command_changes.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/game/key_decisions.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/game/score.hpp"

#include <algorithm>
#include <optional>

namespace pat::sim::game {
namespace {

/// The only pass over the action list. Command-specific targets that can disappear (negotiations,
/// event instances) are resolved before apply, but the dispatcher has the last word on an option.
bool describe(const World& world, const Command& order, const KeyCommandRules& rules, KeyDecision& row) {
    const auto tag = type_of(order);
    row.tag = static_cast<std::uint16_t>(tag);
    row.arg = order.actor.value();
    switch (tag) {
        case CommandType::ChangeGoal: {
            const auto& change = std::get<cmd::ChangeGoal>(order.payload);
            row.weight = rules.change_goal;
            row.arg = change.slot;
            row.option = static_cast<std::uint8_t>(change.goal);
            break;
        }
        case CommandType::SetHeir:
            row.weight = rules.set_heir;
            row.arg = std::get<cmd::SetHeir>(order.payload).heir.value();
            break;
        case CommandType::ChangeSuccessionLaw:
            row.weight = rules.change_succession_law;
            row.option = static_cast<std::uint8_t>(std::get<cmd::ChangeSuccessionLaw>(order.payload).law);
            break;
        case CommandType::Disown:
            row.weight = rules.disown;
            row.arg = std::get<cmd::Disown>(order.payload).character.value();
            break;
        case CommandType::Tonsure:
            row.weight = rules.tonsure;
            row.arg = std::get<cmd::Tonsure>(order.payload).character.value();
            break;
        case CommandType::StartPlot:
            row.weight = rules.start_plot;
            break;
        case CommandType::ExecuteCoup:
            row.weight = rules.execute_coup;
            break;
        case CommandType::Denounce:
            row.weight = rules.denounce;
            row.arg = std::get<cmd::Denounce>(order.payload).accused.value();
            break;
        case CommandType::PressClaim:
            row.weight = rules.press_claim;
            row.arg = std::get<cmd::PressClaim>(order.payload).claimant.value();
            break;
        case CommandType::SetFaithStance:
            row.weight = rules.set_faith_stance;
            row.option = std::get<cmd::SetFaithStance>(order.payload).target;
            break;
        case CommandType::TakeLoan:
            if (std::get<cmd::TakeLoan>(order.payload).amount_kop <
                std::int64_t{rules.loan_min_rubles} * economy::kKopecksPerRouble)
                return false;
            row.weight = rules.take_loan;
            break;
        case CommandType::RespondMarriage: {
            const auto& response = std::get<cmd::RespondMarriage>(order.payload);
            const auto* negotiation = world.find_family_negotiation(response.negotiation);
            if (!negotiation)
                return false;
            row.weight = rules.respond_marriage;
            row.arg = negotiation->groom.value();
            row.option = static_cast<std::uint8_t>(response.result);
            break;
        }
        case CommandType::AssignOffice:
            row.weight = rules.assign_office;
            row.arg = std::get<cmd::AssignOffice>(order.payload).character.value();
            break;
        case CommandType::ChooseEventOption: {
            const auto& choice = std::get<cmd::ChooseEventOption>(order.payload);
            const auto* instance = world.find_event_instance(choice.instance);
            if (!instance || instance->recipient != order.actor)
                return false;
            row.event = instance->event_key;
            row.option = choice.option;
            row.weight = 0;
            return true;
        }
        default:
            return false;
    }
    return valid_decision_priority(row);
}

bool resolve_choice(const cmd::ChooseEventOption& choice,
                    const events::Dispatcher* dispatcher,
                    KeyDecision& row) {
    if (!dispatcher)
        return false;
    const auto& markers = dispatcher->key_decisions();
    const auto match = std::ranges::find(markers, choice.instance, &events::DecisionMarker::instance);
    if (match == markers.end() || match->option != choice.option || match->event != row.event)
        return false;
    row.arg = match->subject.value();
    row.chronicle_param = match->chronicle_param;
    row.chronicle_second = match->second;
    row.weight = match->weight;
    return true;
}

void complete_due(World& world, const CommandContent& content) {
    std::optional<DecisionSnapshot> after;
    for (const auto& row : world.game().decisions) {
        if (row.after_due > world.today() || (row.flags & kDecisionAfterFilled) != 0)
            continue;
        if (!after)
            after = decision_snapshot(
                world, *content.game_rules, player_dynasty(world), succession_or_default(content.succession));
        (void)world.complete_key_decision(row.seq, *after);
    }
}

}  // namespace

void capture_player_decision(const World& world,
                             const Command& order,
                             const CommandContent& content,
                             CommandChanges& changes,
                             std::size_t log_index) {
    if (!content.game_rules || !is_player(world, order.actor) || game_status(world) == GameStatus::Lost)
        return;
    const auto& rules = content.game_rules->key_commands;
    KeyDecision row;
    if (!describe(world, order, rules, row))
        return;
    row.date = world.today();
    row.after_due = date_plus_months(row.date, rules.consequence_months);
    row.before =
        decision_snapshot(world, *content.game_rules, order.actor, succession_or_default(content.succession));
    changes.decisions.push_back({log_index - changes.begin, row});
}

cmd::RecordKeyDecision decision_receipt(const KeyDecision& row) noexcept {
    return {row.tag, row.arg, static_cast<std::uint32_t>(row.event), row.option, row.weight};
}

void finish_key_decisions(World& world,
                          const CommandContent& content,
                          CommandChanges& changes,
                          const events::Dispatcher* dispatcher,
                          CommandLog& log,
                          ApplyStats& internal) {
    if (!content.game_rules || !has_game(world))
        return;

    // Appending a receipt can reallocate the command log. Look each index up anew and never
    // retain a reference across process_commands. No receipt is replay input.
    for (auto& change : changes.decisions) {
        const auto& entry = log.entries()[changes.begin + change.command_index];
        if (!entry.accepted() || entry.source != CommandSource::External ||
            !is_player(world, entry.command.actor) || entry.date != world.today())
            continue;
        auto& row = change.row;
        if (const auto* choice = std::get_if<cmd::ChooseEventOption>(&entry.command.payload)) {
            if (!resolve_choice(*choice, dispatcher, row))
                continue;
        }
        CommandContent internal_rules = content;
        internal_rules.key_decision = &row;
        const Command receipt{{}, decision_receipt(row)};
        const auto stats =
            process_commands(world, {&receipt, 1}, CommandSource::Internal, log, internal_rules);
        internal.applied += stats.applied;
        internal.rejected += stats.rejected;
    }
    // The final day may finish a command already accepted before extinction, but there is no
    // further observation period for the extinct house.
    if (game_status(world) != GameStatus::Lost) {
        complete_due(world, content);
    }
}

}  // namespace pat::sim::game
