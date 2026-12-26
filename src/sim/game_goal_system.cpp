#include "pat/core/assert.hpp"
#include "pat/sim/game/goal_commands.hpp"
#include "pat/sim/game/goal_progress.hpp"
#include "pat/sim/game/goal_system.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/game/score.hpp"

namespace pat::sim::game {
namespace {

class GoalsSystem final : public System {
public:
    std::string_view name() const override { return "game.goals"; }
    Cadence cadence() const override { return Cadence::Monthly; }

    void run(World& world, TickContext& tick) override {
        if (!tick.content || !tick.content->goals_enabled || !tick.content->game_rules ||
            game_status(world) != GameStatus::Running || world.dynasty_extinct(player_dynasty(world))) {
            return;
        }
        // game.score has already published the January rows. An outcome is a journaled action,
        // never a status mutation by the progress reader.
        for (const auto& row : world.game().goals) {
            if (row.state != GoalState::Active)
                continue;
            const auto update = evaluate_goal(world, tick.content->game_rules->goals, row);
            if (update.row.state != GoalState::Active) {
                tick.goal_results[row.slot] = update.row.state;
            } else if (update.row != row) {
                PAT_VERIFY(world.set_goal(update.row));
            }
        }
    }
};

class GameEndSystem final : public System {
public:
    std::string_view name() const override { return "game.end"; }
    Cadence cadence() const override { return Cadence::Daily; }

    void run(World& world, TickContext& tick) override {
        if (tick.content && tick.content->goals_enabled && tick.content->game_rules) {
            tick.game_end = due_game_end(world, tick.content->game_rules->goals.end_date);
        }
    }
};

}  // namespace

std::unique_ptr<System> make_game_end_system() {
    return std::make_unique<GameEndSystem>();
}

std::unique_ptr<System> make_goals_system() {
    return std::make_unique<GoalsSystem>();
}

void commit_goal_results(World& world, TickContext& tick, CommandLog& log, ApplyStats& internal) {
    auto content = *tick.content;
    content.goal_boundary = true;
    const auto commit = [&](const Command& action) {
        const auto stats = process_commands(world, {&action, 1}, CommandSource::Internal, log, content);
        internal.applied += stats.applied;
        internal.rejected += stats.rejected;
        return stats.applied == 1;
    };

    if (tick.game_end) {
        PAT_VERIFY(commit({{}, *tick.game_end}));
        tick.game_end.reset();
        return;
    }
    bool won = false;
    for (std::uint8_t slot = 0; slot < kGoalSlots; ++slot) {
        const auto state = tick.goal_results[slot];
        if (state == GoalState::Active)
            continue;
        if (commit({{}, cmd::ResolveGoal{slot, state}}) && slot == kPrimarySlot && state == GoalState::Done)
            won = true;
        tick.goal_results[slot] = GoalState::Active;
    }
    if (won) {
        (void)commit({{}, cmd::EndGame{GameStatus::Won, EndReason::GoalReached}});
    }
}

}  // namespace pat::sim::game
