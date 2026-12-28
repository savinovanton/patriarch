#include "pat/game/ai_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/ai/budget.hpp"
#include "pat/sim/ai/text.hpp"
#include "pat/sim/ai/utility.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "ai_fixture.hpp"
#include "ui_loc_fixture.hpp"
#include "world_fixture.hpp"

namespace {
using namespace pat;
using test::dynasty_ai::Fixture;
namespace ai = sim::ai;
constexpr sim::DynastyId kHouse(1);

TEST_CASE("ai view: no snapshot or controls outside developer mode, no fabricated agents when off") {
    Fixture f;
    const auto& loc = test::ui_localizer();
    const auto disabled = game::build_ai_view(true, loc, f.world, f.content(), std::nullopt);
    REQUIRE(disabled);
    CHECK_FALSE(disabled->enabled);
    CHECK(disabled->rows.empty());
    CHECK_FALSE(disabled->selected);
    f.enable();
    const auto original = f.world.compute_hash();
    CHECK_FALSE(game::build_ai_view(false, loc, f.world, f.content(), 1));
    CHECK_FALSE(game::ai_edit(false, f.world, f.content(), {ui::AiEdit::UseBackground, 1}));
    CHECK_FALSE(game::ai_edit(true, f.world, f.content(), {ui::AiEdit::UseBackground, 2}));
    CHECK_FALSE(game::ai_edit(true, f.world, f.content(), {ui::AiEdit::UseAgent, 1}));
    CHECK_FALSE(game::ai_edit(true, f.world, {}, {ui::AiEdit::UseBackground, 1}));
    const auto missing = game::build_ai_view(true, loc, f.world, f.content(), 9);
    REQUIRE(missing);
    REQUIRE(missing->selected);
    CHECK(missing->selected->house == 0);
    CHECK(f.world.compute_hash() == original);
}

TEST_CASE("ai view: selected house explains saved goals without borrowing a later order's costs") {
    Fixture f;
    f.enable();
    const auto today = f.world.today();
    auto agent = *f.world.find_ai_agent(kHouse);
    agent.ap = 14;
    agent.commit_goal = static_cast<std::uint8_t>(ai::GoalKind::GainOffice);
    agent.commit_object = ai::object_key(ai::ObjKind::Person, sim::CharacterId(1).value());
    agent.commit_since = today;
    agent.commit_utility = 78;
    REQUIRE(f.world.set_ai_agent(agent));
    ai::Goal goal;
    goal.dynasty = kHouse;
    goal.goal = ai::GoalKind::GainOffice;
    goal.utility = 78;
    goal.held_since = today;
    goal.flags = ai::kGoalCurrent | ai::kGoalCommitted;
    REQUIRE(f.world.set_ai_goal(goal));
    ai::Frame frame;
    frame.dynasty = kHouse;
    frame.started = today;
    frame.planner = ai::PlannerId::Court;
    frame.goals[0] = agent.commit_goal;
    frame.wu_spent = 320;
    REQUIRE(f.world.set_ai_frame(frame));
    ai::Cooldown cooldown;
    cooldown.dynasty = kHouse;
    cooldown.goal = goal.goal;
    cooldown.object = agent.commit_object;
    cooldown.until = today + 5;
    REQUIRE(f.world.set_ai_cooldown(cooldown));

    ai::LogEntry entry;
    entry.dynasty = sim::DynastyId(0);
    entry.date = today - 1;
    entry.reason = 3;
    entry.wu = 810;
    entry.outcome = ai::Outcome::Skipped;
    REQUIRE(f.world.append_ai_log(entry));
    entry.dynasty = kHouse;
    entry.date = today;
    entry.goal = agent.commit_goal;
    entry.outcome = ai::Outcome::GoalChanged;
    entry.reason = 10;
    entry.wu = 27;
    entry.top[0] = {ai::term::kBase, 89};
    entry.top[1] = {ai::term::kHold, -11};
    REQUIRE(f.world.append_ai_log(entry));
    entry.reason = 1;
    entry.outcome = ai::Outcome::Issued;
    entry.tag = static_cast<std::uint16_t>(sim::CommandType::PetitionForOffice);
    entry.wu = 80;
    entry.top[0] = {ai::term::kCandidateLoss, -43};
    entry.top[1] = {};
    REQUIRE(f.world.append_ai_log(entry));
    const auto original = f.world.compute_hash();
    const auto& loc = test::ui_localizer();
    game::CampaignViewNames names;
    names.house = [](auto id) { return id == kHouse ? "Example & Co" : "Other"; };
    const auto view = game::build_ai_view(true, loc, f.world, f.content(), 1, names);
    REQUIRE(view);
    REQUIRE(view->enabled);
    REQUIRE(view->rows.size() == 2);
    const auto& row = view->rows[1];
    CHECK(row.name == "Example & Co");
    CHECK(row.attention ==
          "14 / " + std::to_string(ai::attention_cap(f.rules, f.world.ai().meta.difficulty)));
    CHECK(row.due == game::format_date(loc, agent.due));
    CHECK(row.goals == loc.format(ai::goal_key(goal.goal)));
    REQUIRE(view->selected);
    const auto& detail = *view->selected;
    REQUIRE(detail.goals.size() == 1);
    CHECK(detail.goals.front().find("89") != std::string::npos);
    CHECK(detail.goals.front().find("-43") == std::string::npos);
    CHECK(detail.commitment.find("78") != std::string::npos);
    CHECK(detail.frame.find("320") != std::string::npos);
    REQUIRE(detail.cooldowns.size() == 1);
    CHECK(detail.cooldowns.front().find(game::format_date(loc, cooldown.until)) != std::string::npos);
    REQUIRE(detail.log.size() == 2);
    CHECK(detail.log[0].sequence > detail.log[1].sequence);
    CHECK(detail.log[0].reason == loc.format(ai::reason_key(1)));
    REQUIRE(detail.log[0].terms.size() == 1);
    CHECK(detail.log[0].terms.front().find("-43") != std::string::npos);
    CHECK(view->budget.recorded_today == "107");
    CHECK(view->budget.recorded_peak == "810");
    CHECK(f.world.compute_hash() == original);
}

TEST_CASE("ai view: a full event key stays unsigned in the English decision history") {
    Fixture f;
    f.enable();
    ai::LogEntry entry;
    entry.dynasty = kHouse;
    entry.date = f.world.today();
    entry.outcome = ai::Outcome::Issued;
    entry.reason = 351;
    entry.tag = static_cast<std::uint16_t>(sim::CommandType::ChooseEventOption);
    entry.object = 0xFB52'F030'0099'0001ULL;
    REQUIRE(f.world.append_ai_log(entry));
    auto loc = test::load_alpha_localizer();
    const std::string_view languages[]{"en"};
    loc.set_chain(languages);
    game::CampaignViewNames names;
    names.house = [](auto id) { return std::to_string(id.value()); };
    const auto view = game::build_ai_view(true, loc, f.world, f.content(), 1, names);
    REQUIRE(view);
    REQUIRE(view->selected);
    REQUIRE(view->selected->log.size() == 1);
    const auto& item = view->selected->log.front();
    CHECK(item.decision.find("Event " + std::to_string(entry.object)) != std::string::npos);
    CHECK(item.reason == loc.format(ai::reason_key(entry.reason)));
    CHECK(item.reason.find("[[") == std::string::npos);
}

TEST_CASE("ai view: mode and tier requests cross the simulation boundary and preserve the base tier") {
    Fixture f;
    f.enable();
    const auto& loc = test::ui_localizer();
    f.execute({{},
               sim::cmd::ConfigureAgent{
                   kHouse, ai::AgentKind::Dynasty, sim::HouseAiMode::Agent, 3, ai::Archetype::Loyalist, 0}});
    sim::Simulation sim(f.world);
    sim.set_ai_rules(std::make_shared<const ai::AiRules>(f.rules));
    const auto view = game::build_ai_view(true, loc, sim.world(), sim.installed_rules(), 1);
    REQUIRE(view);
    REQUIRE(view->selected);
    CHECK(view->selected->tier_mask == 3);
    CHECK(view->selected->can_use_background);
    CHECK_FALSE(view->selected->can_use_agent);
    const auto quote = [&](ui::AiEdit edit, std::uint8_t tier = 0) {
        return game::ai_edit(true, sim.world(), sim.installed_rules(), {edit, 1, tier});
    };
    CHECK_FALSE(quote(ui::AiEdit::SetTier, 0));
    CHECK_FALSE(quote(ui::AiEdit::SetTier, 3));
    CHECK_FALSE(quote(ui::AiEdit::SetTier, 4));
    const auto promote = quote(ui::AiEdit::SetTier, 1);
    REQUIRE(promote);
    CHECK(std::holds_alternative<pat::sim::cmd::SetAgentTier>(promote->payload));
    REQUIRE(sim.submit(*promote));
    CHECK(sim.world().find_ai_agent(kHouse)->tier == 3);
    REQUIRE(sim.tick().external_commands.applied == 1);
    CHECK(sim.world().find_ai_agent(kHouse)->tier == 1);
    const auto restore = quote(ui::AiEdit::SetTier, 3);
    REQUIRE(restore);
    REQUIRE(sim.submit(*restore));
    REQUIRE(sim.tick().external_commands.applied == 1);
    CHECK(sim.world().find_ai_agent(kHouse)->tier == 3);
    CHECK(sim.world().find_ai_agent(kHouse)->tier_until == pat::sim::kNoDate);

    const auto background = quote(ui::AiEdit::UseBackground);
    REQUIRE(background);
    CHECK(std::holds_alternative<pat::sim::cmd::ConfigureAgent>(background->payload));
    REQUIRE(sim.submit(*background));
    REQUIRE(sim.tick().external_commands.applied == 1);
    const auto* agent = sim.world().find_ai_agent(kHouse);
    REQUIRE(agent);
    CHECK(agent->mode == pat::sim::HouseAiMode::Background);
    CHECK(agent->base_tier == 3);
    CHECK(agent->archetype == ai::Archetype::Loyalist);
    CHECK_FALSE(quote(ui::AiEdit::UseBackground));
    CHECK(quote(ui::AiEdit::UseAgent));
    CHECK(sim.world().check_invariants().empty());
}

TEST_CASE("ai view: the player never receives an agent or background override") {
    Fixture f;
    test::start_game(f.world, kHouse);
    f.execute({{}, sim::cmd::SetAiOptions{}});
    f.execute(
        {{},
         sim::cmd::ConfigureAgent{
             kHouse, ai::AgentKind::Dynasty, sim::HouseAiMode::Player, 3, ai::Archetype::Ambitious, 0}});
    const auto view = game::build_ai_view(true, test::ui_localizer(), f.world, f.content(), 1);
    REQUIRE(view);
    REQUIRE(view->selected);
    CHECK_FALSE(view->selected->can_use_agent);
    CHECK_FALSE(view->selected->can_use_background);
    CHECK(view->selected->tier_mask == 0);
}
}  // namespace
