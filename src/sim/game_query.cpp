// Read-only view of the game state (E30-T02, docs/dev/game-start-model.md section 3).

#include "pat/sim/game/query.hpp"

namespace pat::sim::game {

bool has_game(const World& world) noexcept {
    return world.game().setup.present == 1;
}

DynastyId player_dynasty(const World& world) noexcept {
    return has_game(world) ? world.game().setup.player : DynastyId{};
}

bool is_player(const World& world, DynastyId dynasty) noexcept {
    return has_game(world) && dynasty.valid() && world.game().setup.player == dynasty;
}

GameStatus game_status(const World& world) noexcept {
    return world.game().setup.status;
}

bool reached_game_end(GameStatus before, std::uint8_t flags, const Setup& after) noexcept {
    switch (after.status) {
        case GameStatus::Won:
        case GameStatus::Lost:
        case GameStatus::TimeUp:
            return before != after.status;
        case GameStatus::Sandbox:
            return (flags & kGameSummaryShown) == 0 && (after.flags & kGameSummaryShown) != 0;
        default:
            return false;
    }
}

const GoalRow* goal(const World& world, std::uint8_t slot) noexcept {
    return world.find_goal(slot);
}

std::uint32_t goal_progress_ppm(const World& world, std::uint8_t slot) noexcept {
    const GoalRow* row = goal(world, slot);
    return row != nullptr ? row->progress_ppm : 0;
}

std::string_view goal_key(Goal goal) noexcept {
    switch (goal) {
        case Goal::Survive:
            return "survive";
        case Goal::Office:
            return "office";
        case Goal::Score:
            return "score";
        case Goal::Throne:
            return "throne";
        case Goal::Sandbox:
            return "sandbox";
    }
    return {};
}

bool founded_house(const World& world) noexcept {
    return has_game(world) && (world.game().setup.flags & kGameFounded) != 0;
}

const CustomTexts* custom_texts(const World& world) noexcept {
    return founded_house(world) ? &world.game().setup.custom : nullptr;
}

}  // namespace pat::sim::game
