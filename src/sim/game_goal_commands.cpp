#include "pat/core/assert.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/game/goal_commands.hpp"
#include "pat/sim/game/goal_progress.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/game/score.hpp"

namespace pat::sim::game {

bool sandbox_after_end(GameStatus status, std::uint8_t slot, Goal goal) {
    return (status == GameStatus::Won || status == GameStatus::TimeUp) && slot == kPrimarySlot &&
           goal == Goal::Sandbox;
}

std::optional<cmd::EndGame> due_game_end(const World& world, Date deadline) {
    const auto& setup = world.game().setup;
    if (!has_game(world) || setup.status == GameStatus::Lost) {
        return std::nullopt;
    }
    if (world.dynasty_extinct(setup.player)) {
        return cmd::EndGame{GameStatus::Lost, EndReason::Extinction};
    }
    if (world.today() < deadline) {
        return std::nullopt;
    }
    if (setup.status == GameStatus::Running) {
        return cmd::EndGame{GameStatus::TimeUp, EndReason::TimeUp};
    }
    if (setup.status == GameStatus::Sandbox && (setup.flags & kGameSummaryShown) == 0) {
        return cmd::EndGame{GameStatus::Sandbox, EndReason::TimeUp};
    }
    return std::nullopt;
}

namespace {

using Verdict = core::Result<void, CommandError>;

Verdict deny(Rejection reason, GameDenial code, const char* message, Date retry_on = kNoDate) {
    return Verdict::err({reason, message, static_cast<std::uint16_t>(code), retry_on});
}

Verdict validate_game(const World& world, const CommandContent& content) {
    if (!has_game(world)) {
        return deny(Rejection::InvalidState, GameDenial::NoGame, "no game has started");
    }
    if (!content.goals_enabled || content.game_rules == nullptr) {
        return deny(Rejection::InvalidState, GameDenial::GoalNotOffered, "game goals are unavailable");
    }
    return Verdict::ok();
}

Verdict validate_choice(const World& world, const GameRules& rules, std::uint8_t slot, Goal goal) {
    const auto kind = static_cast<std::uint8_t>(goal);
    if (kind == 0 || kind > kLastGoal) {
        return deny(Rejection::InvalidArgument, GameDenial::UnknownGoal, "unknown goal");
    }
    if (slot >= kGoalSlots) {
        return deny(Rejection::InvalidArgument, GameDenial::SlotTaken, "unknown goal slot");
    }
    if (!rules.offered_goals[kind]) {
        return deny(Rejection::InvalidArgument, GameDenial::GoalNotOffered, "goal is not offered");
    }
    if (goal == Goal::Sandbox && slot != kPrimarySlot) {
        return deny(Rejection::InvalidArgument, GameDenial::SandboxSecondary, "sandbox must be primary");
    }
    const auto other_slot = slot == kPrimarySlot ? kSecondarySlot : kPrimarySlot;
    const auto* other = world.find_goal(other_slot);
    if (other != nullptr && other->goal == goal) {
        return deny(Rejection::InvalidArgument, GameDenial::SameGoal, "goal is already in the other slot");
    }
    return Verdict::ok();
}

Verdict validate_resolution(const World& world, DynastyId actor, const CommandContent& content) {
    if (actor.valid() || !content.goal_boundary || world.today().day() != 1) {
        return deny(Rejection::NotAuthorized,
                    GameDenial::InternalOnly,
                    "only the monthly goal system may resolve goals");
    }
    if (auto result = validate_game(world, content); !result) {
        return result;
    }
    if (game_status(world) != GameStatus::Running) {
        return deny(Rejection::InvalidState, GameDenial::GameOver, "game is no longer running");
    }
    if (world.dynasty_extinct(player_dynasty(world))) {
        return deny(Rejection::InvalidState, GameDenial::GameOver, "the player's dynasty is extinct");
    }
    return Verdict::ok();
}

bool free_change(const World& world, const cmd::ChangeGoal& command, const GoalRules& rules) {
    return sandbox_after_end(game_status(world), command.slot, command.goal) ||
           (rules.failed_free_change && world.find_goal(command.slot)->state == GoalState::Failed);
}

void set_goal(World& world, std::uint8_t slot, Goal goal) {
    GoalRow row;
    row.slot = slot;
    row.goal = goal;
    row.chosen = world.today();
    PAT_VERIFY(world.set_goal(row));
    if (goal == Goal::Sandbox) {
        PAT_VERIFY(world.enter_sandbox());
    }
}

void record_resolution(World& world, GoalState state) {
    const auto player = player_dynasty(world);
    const auto head = world.dynasties().head[player.index()];
    const auto subject =
        world.is_alive(head) && world.characters().dynasty[head.index()] == player ? head : CharacterId{};
    const auto key =
        state == GoalState::Done ? "chronicle.game.goal_completed" : "chronicle.game.goal_failed";
    PAT_VERIFY(world.record_chronicle_note(
        player, subject, {}, events::chronicle_event_param(events::event_key(key))));
}

}  // namespace

Verdict validate_goal(const World& world,
                      DynastyId actor,
                      const cmd::SetGoal& command,
                      const CommandContent& content) {
    if (auto result = validate_game(world, content); !result) {
        return result;
    }
    if (game_status(world) != GameStatus::Running) {
        return deny(Rejection::InvalidState, GameDenial::GameOver, "game is no longer running");
    }
    if (auto result = validate_choice(world, *content.game_rules, command.slot, command.goal); !result) {
        return result;
    }
    if (actor.valid()) {
        if (!is_player(world, actor)) {
            return deny(
                Rejection::NotAuthorized, GameDenial::NotPlayer, "only the player may set a secondary goal");
        }
        if (command.slot == kPrimarySlot) {
            return deny(Rejection::NotAuthorized,
                        GameDenial::InternalOnly,
                        "only the system may set the primary goal");
        }
    } else {
        const auto ticks = world.calendar().tick_count();
        const bool start_tick = ticks == 1 && content.start_boundary;
        const auto start = world.game().setup.start_date;
        if ((ticks != 0 && !start_tick) ||
            (start != world.today() && !(start_tick && start + 1 == world.today()))) {
            return deny(Rejection::InvalidState, GameDenial::AlreadyStarted, "the start boundary has passed");
        }
    }
    if (command.slot == kSecondarySlot && world.find_goal(command.slot) != nullptr) {
        return deny(Rejection::InvalidState, GameDenial::SlotTaken, "secondary goal slot is occupied");
    }
    return Verdict::ok();
}

Verdict validate_goal(const World& world,
                      DynastyId actor,
                      const cmd::ChangeGoal& command,
                      const CommandContent& content) {
    if (auto result = validate_game(world, content); !result) {
        return result;
    }
    if (!is_player(world, actor)) {
        return deny(Rejection::NotAuthorized, GameDenial::NotPlayer, "only the player may change a goal");
    }
    const auto status = game_status(world);
    if (status != GameStatus::Running) {
        // Continuing is always available, even when sandbox was not offered as a starting goal.
        if (sandbox_after_end(status, command.slot, command.goal) && !world.dynasty_extinct(actor)) {
            return Verdict::ok();
        }
        return deny(Rejection::InvalidState, GameDenial::GameOver, "game is no longer running");
    }
    if (auto result = validate_choice(world, *content.game_rules, command.slot, command.goal); !result) {
        return result;
    }
    const auto* current = world.find_goal(command.slot);
    if (current == nullptr) {
        return deny(Rejection::InvalidState, GameDenial::SlotTaken, "there is no goal in the slot to change");
    }
    if (current->goal == command.goal) {
        return deny(Rejection::InvalidArgument, GameDenial::SameGoal, "the selected goal has not changed");
    }
    const auto& rules = content.game_rules->goals;
    if (!free_change(world, command, rules)) {
        const auto& setup = world.game().setup;
        const Date unlock = date_plus_months(setup.last_goal_change, rules.change_lock_months);
        if (world.today() < unlock) {
            return deny(Rejection::InvalidState, GameDenial::GoalLocked, "goal change is locked", unlock);
        }
        if (setup.goal_changes == kMaxGoalChanges) {
            return deny(Rejection::InvalidState, GameDenial::GoalLocked, "paid goal changes are exhausted");
        }
    }
    return Verdict::ok();
}

Verdict validate_goal(const World& world,
                      DynastyId actor,
                      const cmd::ResolveGoal& command,
                      const CommandContent& content) {
    if (auto result = validate_resolution(world, actor, content); !result) {
        return result;
    }
    if (command.state != GoalState::Done && command.state != GoalState::Failed) {
        return deny(Rejection::InvalidArgument, GameDenial::UnknownGoal, "invalid goal resolution");
    }
    const auto* row = world.find_goal(command.slot);
    if (row == nullptr || row->state != GoalState::Active ||
        evaluate_goal(world, content.game_rules->goals, *row).row.state != command.state) {
        return deny(
            Rejection::InvalidState, GameDenial::None, "goal resolution disagrees with current progress");
    }
    return Verdict::ok();
}

Verdict validate_goal(const World& world,
                      DynastyId actor,
                      const cmd::EndGame& command,
                      const CommandContent& content) {
    if (command.status != GameStatus::Won) {
        if (actor.valid() || !content.goal_boundary) {
            return deny(
                Rejection::NotAuthorized, GameDenial::InternalOnly, "only the daily boundary may end a game");
        }
        if (auto result = validate_game(world, content); !result) {
            return result;
        }
        if (due_game_end(world, content.game_rules->goals.end_date) != command) {
            return deny(Rejection::InvalidState, GameDenial::None, "game outcome is not due");
        }
        return Verdict::ok();
    }
    if (auto result = validate_resolution(world, actor, content); !result) {
        return result;
    }
    if (command.reason != EndReason::GoalReached) {
        return deny(Rejection::InvalidArgument, GameDenial::None, "unsupported game outcome");
    }
    const auto* row = world.find_goal(kPrimarySlot);
    if (row == nullptr || row->state != GoalState::Done || row->resolved != world.today()) {
        return deny(Rejection::InvalidState, GameDenial::None, "primary goal did not complete today");
    }
    return Verdict::ok();
}

void apply_goal(World& world, const cmd::SetGoal& command, const CommandContent&) {
    set_goal(world, command.slot, command.goal);
}

void apply_goal(World& world, const cmd::ChangeGoal& command, const CommandContent& content) {
    const bool paid = !free_change(world, command, content.game_rules->goals);
    set_goal(world, command.slot, command.goal);
    PAT_VERIFY(world.note_goal_change(world.today(), paid));
}

void apply_goal(World& world, const cmd::ResolveGoal& command, const CommandContent& content) {
    const auto progress = evaluate_goal(world, content.game_rules->goals, *world.find_goal(command.slot));
    PAT_VERIFY(world.set_goal(progress.row));
    record_resolution(world, command.state);
}

void apply_goal(World& world, const cmd::EndGame& command, const CommandContent& content) {
    if (command.status != GameStatus::Sandbox) {
        PAT_VERIFY(world.end_game(command.status, command.reason, world.today()));
    }
    // A sandbox keeps the original result. A game resumed after a timeout must not show it again.
    if (command.reason == EndReason::TimeUp ||
        (command.status == GameStatus::Won && world.today() >= content.game_rules->goals.end_date)) {
        PAT_VERIFY(world.set_game_summary_shown(true));
    }
}

}  // namespace pat::sim::game
