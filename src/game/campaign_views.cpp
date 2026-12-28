#include "pat/game/campaign_views.hpp"

#include "pat/game/campaign_labels.hpp"
#include "pat/game/event_log_view.hpp"
#include "pat/game/final_summary.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/game/goal_commands.hpp"
#include "pat/sim/game/goal_progress.hpp"
#include "pat/sim/game/query.hpp"

#include <algorithm>
#include <string_view>
#include <utility>
#include <vector>

namespace pat::game {
namespace {

namespace gm = sim::game;
using loc::Arg;

std::string date_label(const loc::Localizer& loc, sim::Date date) {
    return date == sim::kNoDate ? std::string{} : format_date(loc, date);
}

std::string goal_title(const loc::Localizer& loc, gm::Goal goal) {
    const auto key = gm::goal_key(goal);
    return key.empty() ? std::string{} : loc.format("game.goal." + std::string(key));
}

struct GoalStateLabel {
    ui::GoalStatus status;
    std::string_view key;
};

GoalStateLabel goal_state_label(gm::GoalState state) {
    switch (state) {
        case gm::GoalState::Active:
            return {ui::GoalStatus::Active, "ui.campaign.goal.active"};
        case gm::GoalState::Done:
            return {ui::GoalStatus::Done, "ui.campaign.goal.done"};
        case gm::GoalState::Failed:
            return {ui::GoalStatus::Failed, "ui.campaign.goal.failed"};
        case gm::GoalState::Withdrawn:
            return {ui::GoalStatus::Withdrawn, "ui.campaign.goal.withdrawn"};
    }
    return {ui::GoalStatus::Active, "ui.campaign.goal.active"};
}

ui::GoalCardView goal_card(const loc::Localizer& loc, const gm::GoalRow& row, const gm::GoalRules& rules) {
    ui::GoalCardView card;
    card.id = gm::goal_key(row.goal);
    card.title = goal_title(loc, row.goal);
    const auto state = goal_state_label(row.state);
    card.status = state.status;
    card.status_label = loc.format(state.key);
    card.progress_ppm = row.progress_ppm;
    if (row.goal != gm::Goal::Sandbox) {
        card.progress_label =
            loc.format("ui.fmt.percent", {Arg("value", format_decimal(loc, row.progress_ppm, 4))});
    }
    card.chosen = date_label(loc, row.chosen);
    if (row.goal == gm::Goal::Survive) {
        card.deadline = date_label(loc, rules.survive_deadline);
    }
    card.hold_since = date_label(loc, row.hold_since);
    card.resolved = date_label(loc, row.resolved);
    card.streak = row.streak;
    return card;
}

ui::GoalCardView live_goal_card(const loc::Localizer& loc,
                                const sim::World& world,
                                const gm::GoalRow& row,
                                const gm::GoalRules& rules) {
    auto progress = gm::evaluate_goal(world, rules, row);
    // A preview supplies progress and tenure, while only the command boundary can resolve a goal.
    progress.row.state = row.state;
    progress.row.resolved = row.resolved;
    auto card = goal_card(loc, progress.row, rules);
    if (row.goal != gm::Goal::Sandbox) {
        card.breakdown = breakdown_explanation(loc, progress.breakdown, {.label = {}, .probability = true});
    }
    return card;
}

std::string choice_denial(const loc::Localizer& loc, const sim::CommandError& error) {
    switch (static_cast<gm::GameDenial>(error.code)) {
        case gm::GameDenial::GoalLocked:
            return error.retry_on == sim::kNoDate
                       ? loc.format("ui.campaign.goal.exhausted")
                       : loc.format("ui.campaign.goal.locked",
                                    {Arg("date", format_date(loc, error.retry_on))});
        case gm::GameDenial::GameOver:
            return loc.format("ui.campaign.goal.game_over");
        case gm::GameDenial::SameGoal:
            return loc.format("ui.campaign.goal.same");
        case gm::GameDenial::SandboxSecondary:
            return loc.format("ui.campaign.goal.sandbox_secondary");
        default:
            return loc.format("ui.campaign.goal.unavailable");
    }
}

// The menu uses the canonical goal type. An empty secondary slot is a first choice,
// so only an existing goal can produce a paid ChangeGoal.
template <class Visitor>
void visit_goal_choices(const sim::World& world,
                        const gm::GameRules& rules,
                        std::uint8_t slot,
                        std::string_view selected,
                        Visitor visit) {
    if (!gm::has_game(world) || (slot != gm::kPrimarySlot && slot != gm::kSecondarySlot)) {
        return;
    }
    const auto player = gm::player_dynasty(world);
    const auto status = gm::game_status(world);
    const auto* current = gm::goal(world, slot);
    sim::CommandContent content{};
    content.game_rules = &rules;
    content.goals_enabled = true;
    for (std::uint8_t index = 1; index <= gm::kLastGoal; ++index) {
        const auto goal = static_cast<gm::Goal>(index);
        if ((!selected.empty() && selected != gm::goal_key(goal)) ||
            (!rules.offered_goals[index] && !gm::sandbox_after_end(status, slot, goal))) {
            continue;
        }
        const sim::Command order = current ? sim::Command{player, sim::cmd::ChangeGoal{slot, goal}}
                                           : sim::Command{player, sim::cmd::SetGoal{slot, goal}};
        visit(goal, order, sim::validate(world, order, content));
    }
}

std::vector<ui::GoalChoiceView> goal_choices(const loc::Localizer& loc,
                                             const sim::World& world,
                                             const gm::GameRules& rules,
                                             std::uint8_t slot) {
    std::vector<ui::GoalChoiceView> choices;
    visit_goal_choices(world, rules, slot, {}, [&](gm::Goal goal, const sim::Command&, const auto& verdict) {
        choices.push_back({std::string(gm::goal_key(goal)),
                           goal_title(loc, goal),
                           verdict.has_value(),
                           verdict ? std::string{} : choice_denial(loc, verdict.error())});
    });
    return choices;
}

struct FinalOutcomeLabel {
    ui::FinalOutcome outcome;
    std::string_view key;
};

FinalOutcomeLabel outcome_label(gm::GameStatus status) {
    switch (status) {
        case gm::GameStatus::Won:
            return {ui::FinalOutcome::Victory, "ui.campaign.final.victory"};
        case gm::GameStatus::Lost:
            return {ui::FinalOutcome::Defeat, "ui.campaign.final.defeat"};
        case gm::GameStatus::TimeUp:
            return {ui::FinalOutcome::TimeLimit, "ui.campaign.final.time_limit"};
        case gm::GameStatus::Sandbox:
            return {ui::FinalOutcome::Sandbox, "ui.campaign.final.sandbox"};
        case gm::GameStatus::None:
        case gm::GameStatus::Running:
            return {ui::FinalOutcome::None, {}};
    }
    return {ui::FinalOutcome::None, {}};
}

std::string_view final_reason_key(gm::EndReason reason) {
    switch (reason) {
        case gm::EndReason::Extinction:
            return "ui.campaign.final.reason.extinction";
        case gm::EndReason::GoalReached:
            return "ui.campaign.final.reason.goal";
        case gm::EndReason::TimeUp:
            return "ui.campaign.final.reason.time";
        case gm::EndReason::None:
            return {};
    }
    return {};
}

std::string character_label(const loc::Localizer& loc,
                            const sim::World& world,
                            sim::CharacterId person,
                            const CampaignViewNames& names) {
    auto text = character_display_name(loc, world, person, names.names, names.campaign);
    return text.empty() ? loc.format("chronicle.unknown_person") : text;
}

std::string decision_title(const loc::Localizer& loc,
                           const sim::World& world,
                           const gm::KeyDecision& decision,
                           const CampaignViewNames& names) {
    using sim::CommandType;
    const auto with_person = [&](std::string_view key) {
        const auto person = character_label(loc, world, sim::CharacterId(decision.arg), names);
        return loc.format(key, {Arg("name", person)});
    };
    switch (static_cast<CommandType>(decision.tag)) {
        case CommandType::ChangeGoal:
            return loc.format("ui.campaign.decision.goal",
                              {Arg("goal", goal_title(loc, static_cast<gm::Goal>(decision.option)))});
        case CommandType::SetHeir:
            return with_person("ui.campaign.decision.heir");
        case CommandType::ChangeSuccessionLaw:
            return loc.format("ui.campaign.decision.law");
        case CommandType::Disown:
            return with_person("ui.campaign.decision.disown");
        case CommandType::Tonsure:
            return with_person("ui.campaign.decision.tonsure");
        case CommandType::StartPlot:
            return loc.format("ui.campaign.decision.start_plot");
        case CommandType::ExecuteCoup:
            return loc.format("ui.campaign.decision.execute_coup");
        case CommandType::Denounce: {
            const auto id = sim::DynastyId(decision.arg);
            const auto house = campaign_house_display_name(loc, world, id, names);
            return loc.format("ui.campaign.decision.denounce", {Arg("name", house)});
        }
        case CommandType::PressClaim:
            return with_person("ui.campaign.decision.claim");
        case CommandType::SetFaithStance:
            return loc.format("ui.campaign.decision.faith");
        case CommandType::TakeLoan:
            return loc.format("ui.campaign.decision.loan");
        case CommandType::RespondMarriage:
            return with_person("ui.campaign.decision.marriage");
        case CommandType::AssignOffice:
            return with_person("ui.campaign.decision.office");
        default:
            return loc.format("ui.campaign.decision.other");
    }
}

void event_decision_text(const loc::Localizer& loc,
                         const sim::World& world,
                         const gm::KeyDecision& decision,
                         const CampaignViewNames& names,
                         ui::FinalDecisionView& view) {
    view.title = loc.format("ui.campaign.decision.event");
    view.choice = loc.format("ui.campaign.decision.option", {Arg("n", decision.option + 1)});
    const auto* event = names.events ? names.events->find(decision.event) : nullptr;
    if (!event) {
        return;
    }
    const auto person = character_label(loc, world, sim::CharacterId(decision.arg), names);
    const Arg args[] = {{"root", person}, {"actor", person}, {"character", person}};
    std::string text;
    if (loc.resolves(event->title_key) && loc.format_to(text, event->title_key, args).ok()) {
        view.title = std::move(text);
    }
    if (decision.option < event->options.size()) {
        const auto& key = event->options[decision.option].text_key;
        // Only the recorded subject survives in the decision. Retain the localized fallback if more
        // saved scopes are required for an authored title.
        if (loc.resolves(key) && loc.format_to(text, key, args).ok()) {
            view.choice = std::move(text);
        }
    }
}

ui::FinalDecisionView decision_view(const loc::Localizer& loc,
                                    const sim::World& world,
                                    const FinalDecision& decision,
                                    const CampaignViewNames& names) {
    const auto& entry = decision.entry;
    ui::FinalDecisionView view;
    view.sequence = entry.seq;
    view.date = date_label(loc, entry.date);
    view.consequences_due = date_label(loc, entry.after_due);
    if (entry.tag == static_cast<std::uint16_t>(sim::CommandType::ChooseEventOption)) {
        event_decision_text(loc, world, entry, names, view);
    } else {
        view.title = decision_title(loc, world, entry, names);
    }
    const auto& before = entry.before;
    const auto& after = entry.after;
    const auto delta = decision.delta.value_or(DecisionDelta{});
    const auto metric = [&](std::string_view key,
                            std::int64_t first,
                            std::int64_t second,
                            std::int64_t change,
                            sim::economy::Unit unit = sim::economy::Unit::Score) {
        return ui::FinalDecisionMetric{
            loc.format(key),
            format_breakdown_value(loc, unit, first, false),
            decision.delta ? format_breakdown_value(loc, unit, second, false) : std::string{},
            decision.delta ? format_breakdown_value(loc, unit, change, true) : std::string{}};
    };
    view.metrics = {
        metric("game.score.total", before.score, after.score, delta.score),
        metric("ui.campaign.decision.treasury",
               std::int64_t{before.treasury_rub} * sim::economy::kKopecksPerRouble,
               std::int64_t{after.treasury_rub} * sim::economy::kKopecksPerRouble,
               delta.treasury_rub * sim::economy::kKopecksPerRouble,
               sim::economy::Unit::Kopecks),
        metric("ui.campaign.decision.honor", before.honor, after.honor, delta.honor),
        metric("ui.campaign.decision.prestige", before.prestige, after.prestige, delta.prestige),
        metric("ui.campaign.decision.members", before.members, after.members, delta.members),
        metric("ui.campaign.decision.offices", before.offices, after.offices, delta.offices),
    };
    const bool favor_before = before.favor_x100 != gm::kUnknownDecisionFavor;
    const bool favor_after = decision.delta && after.favor_x100 != gm::kUnknownDecisionFavor;
    if (favor_before || favor_after) {
        view.metrics.push_back(
            {loc.format("ui.campaign.decision.favor"),
             favor_before ? format_decimal(loc, before.favor_x100, 2) : std::string{},
             favor_after ? format_decimal(loc, after.favor_x100, 2) : std::string{},
             delta.favor_x100 ? format_decimal(loc, *delta.favor_x100, 2, true) : std::string{}});
    }
    return view;
}

}  // namespace

std::string campaign_house_display_name(const loc::Localizer& loc,
                                        const sim::World& world,
                                        sim::DynastyId id,
                                        const CampaignViewNames& names) {
    if (!world.exists(id))
        return {};
    if (names.house) {
        auto result = names.house(id);
        if (!result.empty())
            return result;
    }
    if (names.campaign) {
        auto result = campaign_house_name(*names.campaign, world, id, loc);
        if (!result.empty())
            return result;
    }
    return house_display_name(loc, world, id);
}

ui::GoalView build_goal_view(const loc::Localizer& loc, const sim::World& world, const gm::GameRules& rules) {
    ui::GoalView view;
    if (!gm::has_game(world)) {
        return view;
    }
    view.title = loc.format("ui.campaign.goal.title");
    view.change_terms =
        loc.format(rules.goals.failed_free_change ? "ui.campaign.goal.change_terms.free_failed"
                                                  : "ui.campaign.goal.change_terms",
                   {Arg("factor", format_factor(loc, rules.change_factor_pm))});
    if (const auto* primary = gm::goal(world, gm::kPrimarySlot)) {
        view.primary = live_goal_card(loc, world, *primary, rules.goals);
    }
    if (const auto* secondary = gm::goal(world, gm::kSecondarySlot)) {
        view.secondary = live_goal_card(loc, world, *secondary, rules.goals);
    }
    view.primary_choices = goal_choices(loc, world, rules, gm::kPrimarySlot);
    view.secondary_choices = goal_choices(loc, world, rules, gm::kSecondarySlot);
    return view;
}

std::optional<sim::Command> campaign_goal_order(const sim::World& world,
                                                const gm::GameRules& rules,
                                                std::uint8_t slot,
                                                std::string_view key) {
    std::optional<sim::Command> result;
    if (!key.empty()) {
        visit_goal_choices(
            world, rules, slot, key, [&](gm::Goal, const sim::Command& order, const auto& verdict) {
                if (verdict) {
                    result = order;
                }
            });
    }
    return result;
}

ui::FinalScreenView build_final_screen_view(const loc::Localizer& loc,
                                            const sim::World& world,
                                            const gm::GameRules& rules,
                                            std::span<const sim::DynastyId> scored,
                                            const sim::SuccessionRules& succession,
                                            const CampaignViewNames& names) {
    ui::FinalScreenView view;
    const auto& setup = world.game().setup;
    const auto outcome = outcome_label(setup.status);
    const bool sandbox_deadline =
        setup.status == gm::GameStatus::Sandbox && (setup.flags & gm::kGameSummaryShown) != 0;
    if (outcome.outcome == ui::FinalOutcome::None || (setup.end_date == sim::kNoDate && !sandbox_deadline)) {
        return view;
    }
    const auto summary = build_final_summary(world, rules, scored, succession);
    const auto house = [&](sim::DynastyId id) {
        if (id == summary.player && summary.custom_house) {
            return loc.format("ui.campaign.final.custom_house",
                              {Arg("name", summary.custom_house->house_genitive)});
        }
        return campaign_house_display_name(loc, world, id, names);
    };
    view.outcome = outcome.outcome;
    view.title = loc.format(outcome.key);
    const auto reason = final_reason_key(sandbox_deadline ? gm::EndReason::TimeUp : summary.reason);
    if (!reason.empty()) {
        view.reason = loc.format(reason);
    }
    view.house = house(summary.player);
    view.start_date = date_label(loc, summary.start_date);
    const auto end_date = sandbox_deadline ? world.today() : summary.end_date;
    view.end_date = date_label(loc, end_date);
    view.years_played = loc.format("ui.campaign.final.years", {Arg("n", summary.years_played)});
    const sim::CommandContent content{.game_rules = &rules, .goals_enabled = true};
    const sim::cmd::ChangeGoal continue_in_sandbox{gm::kPrimarySlot, gm::Goal::Sandbox};
    view.can_continue = gm::validate_goal(world, summary.player, continue_in_sandbox, content).has_value() ||
                        summary.status == gm::GameStatus::Sandbox;
    view.score = breakdown_explanation(loc, summary.score);
    view.ranking_date = date_label(loc, summary.ranking_date);
    view.rank = summary.rank;
    view.scored_houses = summary.scored_houses;
    for (const auto& series : summary.score_history) {
        ui::FinalScoreLine line;
        line.house = house(series.dynasty);
        line.color = dynasty_color(series.dynasty);
        line.player = series.dynasty == summary.player;
        for (const auto& snapshot : series.snapshots) {
            line.points.push_back({snapshot.year, snapshot.score});
        }
        view.graph.push_back(std::move(line));
    }
    for (const auto& goal : summary.goals) {
        view.goals.push_back(goal_card(loc, goal, rules.goals));
    }
    for (const auto& head : summary.heads) {
        view.heads.push_back({family_id(world, head.person),
                              character_label(loc, world, head.person, names),
                              date_label(loc, head.accession),
                              head.generation
                                  ? loc.format("ui.campaign.final.generation", {Arg("n", *head.generation)})
                                  : std::string{}});
    }

    const auto chronicle = build_chronicle(loc,
                                           world,
                                           summary.player,
                                           {.from = summary.start_date, .through = end_date},
                                           names.names,
                                           names.campaign);
    for (const auto& fact : summary.chronicle) {
        if (fact.kind == FinalFactKind::GameEnd) {
            // A prior victory remains a distinct milestone on a later sandbox timeline.
            const auto key = final_reason_key(summary.reason);
            view.chronicle.push_back(
                {date_label(loc, fact.entry.date), key.empty() ? view.reason : loc.format(key)});
        } else if (const auto row = std::ranges::find(chronicle, fact.entry, &ChronicleViewRow::entry);
                   row != chronicle.end()) {
            view.chronicle.push_back({row->date, row->text});
        }
    }
    if (sandbox_deadline && summary.end_date != end_date) {
        view.chronicle.push_back({view.end_date, view.reason});
    }
    for (const auto& decision : summary.decisions) {
        view.decisions.push_back(decision_view(loc, world, decision, names));
    }
    return view;
}

}  // namespace pat::game
