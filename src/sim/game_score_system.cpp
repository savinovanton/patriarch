#include "pat/core/assert.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/game/score_system.hpp"

#include <algorithm>
#include <utility>

namespace pat::sim::game {
namespace {

class ScoreSystem final : public System {
public:
    ScoreSystem(GameRules rules, std::vector<DynastyId> scored, SuccessionRules succession)
        : rules_(std::move(rules)), scored_(std::move(scored)), succession_(std::move(succession)) {}

    std::string_view name() const override { return "game.score"; }
    Cadence cadence() const override { return Cadence::Yearly; }
    void run(World& world, TickContext& context) override;

private:
    GameRules rules_;
    std::vector<DynastyId> scored_;
    SuccessionRules succession_;
};

void ScoreSystem::run(World& world, TickContext& context) {
    (void)context;
    (void)record_annual_scores(world, rules_, scored_, succession_);
}

}  // namespace

bool record_annual_scores(World& world,
                          const GameRules& rules,
                          std::span<const DynastyId> scored,
                          const SuccessionRules& succession) {
    const auto date = world.today().ymd();
    if (game_status(world) != GameStatus::Running || date.month != 1 || date.day != 1 ||
        date.year < kFirstScoreYear || date.year > kLastScoreYear ||
        date.year < world.game().setup.start_date.year()) {
        return false;
    }
    std::vector<DynastyId> houses(scored.begin(), scored.end());
    houses.push_back(player_dynasty(world));
    auto scores = dynasty_ranking(world, rules, houses, static_cast<std::int16_t>(date.year), succession);
    std::erase_if(scores, [&](const ScoreRow& row) {
        return world.find_score_snapshot(row.year, row.dynasty) != nullptr;
    });
    if (scores.size() > kMaxScoreRows - world.game().scores.size()) {
        return false;
    }
    for (const auto& score : scores) {
        PAT_VERIFY(world.set_score_snapshot(score));
    }
    return true;
}

std::unique_ptr<System>
make_score_system(GameRules rules, std::vector<DynastyId> scored, SuccessionRules succession) {
    return std::make_unique<ScoreSystem>(std::move(rules), std::move(scored), std::move(succession));
}

}  // namespace pat::sim::game
