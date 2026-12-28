#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/dynasty_planner.hpp"
#include "pat/sim/ai/invariants.hpp"
#include "pat/sim/ai/schedule.hpp"
#include "pat/sim/education.hpp"
#include "pat/sim/family_systems.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <variant>

#include "ai_fixture.hpp"
#include "marriage_matchmaker_fixture.hpp"

namespace {
using namespace pat::sim;
namespace runtime = pat::sim::ai::runtime;

struct Scene : pat::test::marriage::MatchmakerScene {
    ai::AiRules options = ai::AiRules::defaults();

    explicit Scene(Date today = Date::from_ymd(1703, 4, 30)) : MatchmakerScene(today) {
        world.add_honor(bride_house, 80);
        REQUIRE(world.enable_ai(ai::Difficulty::Realistic, 0));
        manage(groom_house);
        for (auto& level : options.difficulty) {
            level.noise_pm = 0;
        }
    }

    void manage(DynastyId house, std::uint8_t tier = 1) {
        ai::Agent agent;
        agent.dynasty = house;
        agent.due = world.today();
        agent.base_tier = tier;
        agent.tier = tier;
        REQUIRE(world.set_ai_agent(agent));
    }

    void install(Simulation& sim, Matchmaking matchmaking = Matchmaking::Disabled) const {
        install_family_systems(sim, config().marriage_rules, {}, {}, matchmaking);
        runtime::PlannerRegistry planners;
        REQUIRE(planners.add(std::make_unique<runtime::DynastyPlanner>()));
        runtime::AgentRegistry agents;
        REQUIRE(agents.add(std::make_unique<runtime::DynastyAgent>(std::move(planners))));
        ai::install_ai_systems(sim, std::make_shared<const ai::AiRules>(options), std::move(agents));
    }
};

const cmd::AgentDeliberated& pass_for(const Simulation& sim, DynastyId house) {
    for (const auto& command : sim.pending_internal()) {
        const auto* pass = std::get_if<cmd::AgentDeliberated>(&command.payload);
        if (pass && pass->dynasty == house) {
            return *pass;
        }
    }
    FAIL("no completed or suspended pass for this house");
    static const cmd::AgentDeliberated missing;
    return missing;
}

std::size_t count(const Simulation& sim, CommandType tag) {
    return static_cast<std::size_t>(std::ranges::count_if(
        sim.pending_internal(), [tag](const Command& order) { return type_of(order) == tag; }));
}

TEST_CASE("ai dynasty: education reserves the pupil once and prevents a second decision this tick") {
    pat::test::dynasty_ai::Fixture scene;
    scene.enable();
    const auto content = scene.content();
    runtime::TickReservations reservations;
    std::vector<Command> orders;
    runtime::DecisionLogWriter log;
    runtime::CommandSink sink(scene.world, DynastyId(0), content, reservations, orders, log);
    const auto pupil = CharacterId(3);
    REQUIRE(sink.emit(cmd::SetEducation{pupil, 1, CharacterId{}}) == runtime::EmitResult::Issued);
    const auto spent = sink.spent();
    CHECK(sink.emit(cmd::SetEducation{pupil, 2, CharacterId{}}) == runtime::EmitResult::Reserved);
    CHECK(sink.spent() == spent);
    CHECK(orders.size() == 1);
    REQUIRE(reservations.resources.size() == 1);
    CHECK(reservations.resources.front().kind == ai::ObjKind::Person);
    CHECK(reservations.resources.front().id == pupil.value());
}

TEST_CASE("ai dynasty: marriage precedes a vacant appointment and schooling") {
    Scene scene;
    (void)scene.person(scene.groom_house, Sex::Male, Date::from_ymd(1685, 1, 1), scene.groom);
    (void)scene.person(scene.groom_house, Sex::Male, Date::from_ymd(1694, 1, 1), scene.groom);
    scene.world.set_dynasty_succession_law(scene.groom_house, SuccessionLaw::Appointment);
    scene.acknowledge_scenario_characters();
    Simulation sim(scene.world, scene.config());
    scene.install(sim);
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    CHECK(count(sim, CommandType::SendMarriageEnvoy) == 1);
    CHECK(count(sim, CommandType::SetHeir) == 0);
    CHECK(count(sim, CommandType::SetEducation) == 0);
    CHECK(pass_for(sim, scene.groom_house).issued == 1);
}

TEST_CASE("ai dynasty: a vacant appointment precedes schooling when no envoy qualifies") {
    Scene scene;
    const auto heir = scene.person(scene.groom_house, Sex::Male, Date::from_ymd(1685, 1, 1), scene.groom);
    (void)scene.person(scene.groom_house, Sex::Male, Date::from_ymd(1694, 1, 1), scene.groom);
    scene.world.set_dynasty_succession_law(scene.groom_house, SuccessionLaw::Appointment);
    scene.rules.matchmaker.matchmaker_min_value = 100000;
    scene.acknowledge_scenario_characters();
    Simulation sim(scene.world, scene.config());
    scene.install(sim);
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    CHECK(count(sim, CommandType::SendMarriageEnvoy) == 0);
    REQUIRE(count(sim, CommandType::SetHeir) == 1);
    CHECK(count(sim, CommandType::SetEducation) == 0);
    CHECK(pass_for(sim, scene.groom_house).issued == 1);
    for (const auto& command : sim.pending_internal()) {
        if (const auto* appointment = std::get_if<cmd::SetHeir>(&command.payload)) {
            CHECK(appointment->heir == heir);
            CHECK(command.actor == scene.groom_house);
        }
    }
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    const auto* succession = sim.world().family_succession(scene.groom_house);
    REQUIRE(succession);
    CHECK(succession->designated_heir == heir);
}

TEST_CASE("ai dynasty: a rejected marriage score leaves heir and schooling choices available") {
    Scene scene;
    scene.options.goals.match_norm = 100;  // Exercise both fallback branches at the former scale.
    scene.rules = MarriageRules::defaults();
    scene.world.add_honor(scene.bride_house, -20);
    const auto child = scene.person(scene.groom_house, Sex::Male, Date::from_ymd(1694, 1, 1), scene.groom);
    scene.world.set_dynasty_succession_law(scene.groom_house, SuccessionLaw::Appointment);
    auto expected = CommandType::SetHeir;
    SUBCASE("the admitted goal rejects the marriage candidate") {
        // The vacant heir slot keeps the goal worthwhile, but the envoy's final score is negative.
    }
    SUBCASE("the marriage goal itself falls below admission") {
        REQUIRE(scene.world.set_family_succession({scene.groom_house, child, {}, kNoDate}));
        expected = CommandType::SetEducation;
    }
    scene.acknowledge_scenario_characters();
    const ai::AiView view(scene.world, scene.groom_house, scene.options, &scene.rules);
    const auto match = view.match(scene.bride);
    REQUIRE(match);
    CHECK(match->value > scene.rules.matchmaker.matchmaker_min_value);
    CHECK(match->value < 20);
    REQUIRE(view.education_order(child));
    if (expected == CommandType::SetHeir)
        REQUIRE(view.heir_order());
    Simulation sim(scene.world, scene.config());
    scene.install(sim);
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    CHECK(count(sim, CommandType::SendMarriageEnvoy) == 0);
    CHECK(count(sim, CommandType::SetHeir) == (expected == CommandType::SetHeir ? 1 : 0));
    CHECK(count(sim, CommandType::SetEducation) == (expected == CommandType::SetEducation ? 1 : 0));
    CHECK(pass_for(sim, scene.groom_house).issued == 1);
}

TEST_CASE("ai dynasty: the enabled real profile acts on an ordinary positive marriage score") {
    Scene scene;
    scene.options = ai::AiRules::defaults();
    scene.rules = MarriageRules::defaults();
    scene.world.add_honor(scene.bride_house, -20);
    scene.acknowledge_scenario_characters();
    REQUIRE(scene.world.ai_enabled());
    REQUIRE(scene.options.goals.match_norm == 20);
    const ai::AiView view(scene.world, scene.groom_house, scene.options, &scene.rules);
    const auto match = view.match(scene.bride);
    REQUIRE(match);
    REQUIRE(match->value > scene.rules.matchmaker.matchmaker_min_value);
    REQUIRE(match->value < scene.options.goals.match_norm);
    const auto agent = view.agent();
    REQUIRE(agent);
    auto facts = view.goal_facts();
    facts.best_match = match->value;
    const ai::ActionCost cost{ai::attention_cost(scene.options.command_costs, CommandType::SendMarriageEnvoy),
                              match->cost};
    const ai::DecisionRules input{scene.options, agent->archetype, ai::Difficulty::Realistic, 0};
    const auto factors = ai::factors(ai::GoalKind::SecureLine, scene.options.goals, facts);
    CHECK(factors.opportunity == ai::match_opportunity(scene.options.goals, match->value));
    const auto utility = ai::goal_utility(input, ai::GoalKind::SecureLine, factors, cost, 0, false);
    REQUIRE(utility.net > scene.options.goals.min_utility);
    const ai::Candidate candidate{ai::object_key(ai::ObjKind::Person, scene.bride.value()),
                                  static_cast<std::uint16_t>(CommandType::SendMarriageEnvoy),
                                  ai::match_opportunity(scene.options.goals, match->value),
                                  false,
                                  match->player,
                                  cost};
    CHECK(ai::candidate_score(input, utility.net, candidate) > 0);
    Simulation sim(scene.world, scene.config());
    scene.install(sim);
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    CHECK(count(sim, CommandType::SendMarriageEnvoy) == 1);
    CHECK(pass_for(sim, scene.groom_house).issued == 1);
    const auto& log = pass_for(sim, scene.groom_house).log;
    const auto issued = std::ranges::find(log, ai::Outcome::Issued, &ai::LogEntry::outcome);
    REQUIRE(issued != log.end());
    CHECK(issued->utility > 0);
}

TEST_CASE("ai dynasty: schooling survives unavailable appointment choices without duplicate E7 orders") {
    Scene scene(Date::from_ymd(1703, 5, 2));
    const auto child = scene.person(scene.groom_house, Sex::Male, Date::from_ymd(1694, 1, 1), scene.groom);
    SUBCASE("a non-appointment law leaves education eligible") {
        scene.world.set_dynasty_succession_law(scene.groom_house, SuccessionLaw::Majorat);
    }
    SUBCASE("an appointment without a lawful heir leaves education eligible") {
        scene.world.set_dynasty_succession_law(scene.groom_house, SuccessionLaw::Appointment);
        family::PersonStatus status;
        status.character = child;
        status.flags = family::kPersonDisowned;
        status.disowned_on = scene.world.today();
        REQUIRE(scene.world.set_family_status(status));
    }
    scene.rules.matchmaker.matchmaker_min_value = 100000;
    scene.world.set_character_skill(child, Skill::Learning, pat::core::Fixed32::from_int(6));
    scene.world.set_character_skill(scene.groom, Skill::Learning, pat::core::Fixed32::from_int(10));
    scene.acknowledge_scenario_characters();
    Simulation sim(scene.world, scene.config());
    sim.add_system(make_education_system({}));
    scene.install(sim);
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    REQUIRE(is_monthly_slot(child.value(), sim.world().today()));
    CHECK(count(sim, CommandType::SendMarriageEnvoy) == 0);
    CHECK(count(sim, CommandType::SetHeir) == 0);
    REQUIRE(count(sim, CommandType::SetEducation) == 1);
    CHECK(pass_for(sim, scene.groom_house).issued == 1);
    for (const auto& command : sim.pending_internal()) {
        if (const auto* education = std::get_if<cmd::SetEducation>(&command.payload)) {
            CHECK(education->child == child);
            CHECK(education->focus == static_cast<std::uint8_t>(Skill::Learning) + 1);
            CHECK(education->tutor == scene.groom);
            CHECK(command.actor == scene.groom_house);
        }
    }
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    CHECK(sim.world().characters().education_focus[child.index()] ==
          static_cast<std::uint8_t>(Skill::Learning) + 1);
    CHECK(count(sim, CommandType::SetEducation) == 0);
    const auto education_orders = std::ranges::count_if(sim.command_log().entries(), [](const auto& entry) {
        return std::holds_alternative<cmd::SetEducation>(entry.command.payload);
    });
    CHECK(education_orders == 1);
}

TEST_CASE("ai dynasty: the planner pays for one public choice and E8 resolves the wedding") {
    Scene scene;
    scene.acknowledge_scenario_characters();
    Simulation sim(scene.world, scene.config());
    scene.install(sim, Matchmaking::Monthly);
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    REQUIRE(is_monthly_slot(scene.groom_house.value(), sim.world().today()));
    CHECK(count(sim, CommandType::SendMarriageEnvoy) == 1);
    const auto& pass = pass_for(sim, scene.groom_house);
    REQUIRE(pass.outcome == cmd::AgentPassOutcome::Complete);
    CHECK(pass.issued == 1);
    CHECK(pass.wu <= static_cast<std::uint32_t>(scene.options.budget.quota_wu));
    const auto key = ai::object_key(ai::ObjKind::Person, scene.bride.value());
    CHECK(pass.commit_object == key);
    REQUIRE(pass.commit_goal == static_cast<std::uint8_t>(ai::GoalKind::SecureLine));
    const auto receipt = std::ranges::find(pass.log, ai::Outcome::Issued, &ai::LogEntry::outcome);
    REQUIRE(receipt != pass.log.end());
    CHECK(receipt->object == key);
    CHECK(receipt->reason == 1);
    CHECK(receipt->ap == scene.options.command_costs.send_marriage_envoy);
    CHECK(receipt->utility > 0);
    CHECK(receipt->top[0].code == ai::term::kDomain);
    CHECK(receipt->top[1].code != 0);
    for (int day = 0; day < scene.rules.negotiation.answer_days + 4; ++day) {
        CHECK(sim.tick().internal_commands.rejected == 0);
        CHECK(count(sim, CommandType::SendMarriageEnvoy) == 0);
    }
    CHECK(sim.world().family().marriages.size() == 1);
    CHECK(sim.world().characters().spouse[scene.groom.index()] == scene.bride);
    CHECK(sim.world().check_invariants().empty());
}

TEST_CASE("ai dynasty: a human retains the answer and refusals start the cooldown on the actual date") {
    Scene scene;
    scene.set_player(scene.bride_house);
    scene.acknowledge_scenario_characters();
    SUBCASE("scenario closes the inbox") {
        scene.rules.matchmaker.ai_may_propose_to_player = false;
        Simulation sim(scene.world, scene.config());
        scene.install(sim);
        (void)sim.tick();
        CHECK(pass_for(sim, scene.groom_house).issued == 0);
        CHECK(count(sim, CommandType::SendMarriageEnvoy) == 0);
    }
    SUBCASE("human declines after the order reaches the inbox") {
        for (auto& row : scene.options.archetypes) {
            row.forgiveness_pm = 1000;
        }
        for (auto& row : scene.options.difficulty) {
            row.forgiveness_pm = 1000;
        }
        Simulation sim(scene.world, scene.config());
        scene.install(sim);
        (void)sim.tick();
        REQUIRE(count(sim, CommandType::SendMarriageEnvoy) == 1);
        REQUIRE(sim.tick().internal_commands.rejected == 0);
        REQUIRE(sim.world().family().negotiations.size() == 1);
        CHECK(count(sim, CommandType::RespondMarriage) == 0);
        const auto id = sim.world().family().negotiations.front().id;
        REQUIRE(
            sim.submit({scene.bride_house, cmd::RespondMarriage{id, family::NegotiationResult::Refused}}));
        REQUIRE(sim.tick().external_commands.applied == 1);
        REQUIRE_FALSE(sim.world().family().outcomes.empty());
        const auto refused = sim.world().family().outcomes.back().answered;
        for (int i = 0; i < scene.options.schedule.tier1_days + 2; ++i) {
            CHECK(sim.tick().internal_commands.rejected == 0);
            CHECK(count(sim, CommandType::SendMarriageEnvoy) == 0);
        }
        const auto* wait =
            sim.world().find_ai_cooldown(scene.groom_house,
                                         ai::GoalKind::SecureLine,
                                         ai::object_key(ai::ObjKind::Person, scene.bride.value()));
        REQUIRE(wait);
        CHECK(wait->until == refused + scene.options.cooldowns.marriage_refused_days);
        CHECK(sim.world().find_ai_agent(scene.groom_house)->commit_goal == 0);
        CHECK(sim.world().family().marriages.empty());
    }
}

TEST_CASE("ai dynasty: an earlier house reserves both people before another plans in the same tick") {
    Scene scene;
    const auto rival = scene.person(scene.third_house, Sex::Male);
    REQUIRE(scene.world.set_dynasty_head(scene.third_house, rival));
    scene.manage(scene.third_house);
    scene.acknowledge_scenario_characters();
    Simulation sim(scene.world, scene.config());
    scene.install(sim);
    (void)sim.tick();
    REQUIRE(count(sim, CommandType::SendMarriageEnvoy) == 1);
    CHECK(pass_for(sim, scene.groom_house).issued == 1);
    CHECK(pass_for(sim, scene.third_house).issued == 0);
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    REQUIRE(sim.world().family().negotiations.size() == 1);
    CHECK(sim.world().family().negotiations.front().groom == scene.groom);
}

TEST_CASE("ai dynasty: a partial schooling scan resumes by person id after a change of house") {
    Scene scene;
    const auto left = scene.person(scene.groom_house, Sex::Male);
    const auto pupil = scene.person(scene.groom_house, Sex::Female, Date::from_ymd(1694, 1, 1));
    const auto adult = scene.person(scene.groom_house, Sex::Male);
    scene.world.set_character_dynasty(left, scene.third_house);
    const auto members = scene.world.members_of(scene.groom_house);
    REQUIRE(members.size() == 3);
    REQUIRE(members[1] == adult);
    const ai::AiView view(scene.world, scene.groom_house, scene.options);
    WorkBudget budget;
    const auto cost = static_cast<std::uint64_t>(scene.options.budget.object_wu);
    budget.reset(cost);
    CharacterId cursor;
    CharacterId found;
    CHECK_FALSE(view.next_pupil(budget, cursor, found));
    CHECK(cursor == scene.groom);
    CHECK_FALSE(found.valid());
    budget.reset(cost);
    REQUIRE(view.next_pupil(budget, cursor, found));
    CHECK(found == pupil);
    CHECK(cursor == pupil);
    CHECK(budget.used() == cost);
    CHECK_FALSE(view.education_order(scene.bride));
}

TEST_CASE("ai dynasty: a saved scan and a deferred issue keep the same match without extra draws") {
    Scene scene;
    const auto other = scene.person(scene.third_house, Sex::Female);
    REQUIRE(scene.world.set_dynasty_head(scene.third_house, other));
    // The survey must resume past a strictly weaker match. Above 20 both offers
    // are capped, so equal utility would choose the earlier character instead.
    scene.world.add_honor(scene.bride_house, -65);
    scene.world.add_honor(scene.third_house, 95);
    scene.acknowledge_scenario_characters();
    Simulation full(scene.world, scene.config());
    scene.install(full);
    (void)full.tick();
    const auto best = ai::object_key(ai::ObjKind::Person, other.value());
    REQUIRE(pass_for(full, scene.groom_house).commit_object == best);
    const auto ap = pass_for(full, scene.groom_house).ap;

    auto& budget = scene.options.budget;
    budget.quota_wu = budget.pass_wu + static_cast<int>(ai::kLastGoalKind) * budget.goal_wu +
                      budget.filter_wu + budget.marriage_wu + budget.log_wu;
    budget.carry_pm = 0;
    Simulation partial(scene.world, scene.config());
    scene.install(partial);
    (void)partial.tick();
    const auto& first = pass_for(partial, scene.groom_house);
    REQUIRE(first.outcome == cmd::AgentPassOutcome::Partial);
    CHECK(first.frame.planner == ai::PlannerId::Dynasty);
    CHECK((first.frame.step & runtime::kSurveyStep) != 0);
    CHECK(first.frame.cursor == ai::object_key(ai::ObjKind::Person, scene.bride.value()));
    CHECK(first.issued == 0);
    auto saved = deserialize_save(serialize_save(partial.world(), partial.pending_internal()));
    REQUIRE(saved.has_value());
    Simulation loaded(scene.world, scene.config());
    scene.install(loaded);
    loaded.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
    for (int i = 0; i < 3; ++i) {
        REQUIRE(partial.tick().internal_commands.rejected == 0);
        REQUIRE(loaded.tick().internal_commands.rejected == 0);
        CHECK(loaded.world().compute_hash() == partial.world().compute_hash());
        CHECK(std::ranges::equal(loaded.pending_internal(), partial.pending_internal()));
        CHECK(loaded.world().rng().save() == full.world().rng().save());
        if (i == 0) {
            const auto& deferred = pass_for(loaded, scene.groom_house);
            CHECK(deferred.outcome == cmd::AgentPassOutcome::Partial);
            CHECK((deferred.frame.step & runtime::kSurveyStep) == 0);
            CHECK(deferred.frame.best_key == best);
            CHECK(deferred.issued == 0);
        } else if (i == 1) {
            const auto& issued = pass_for(loaded, scene.groom_house);
            CHECK(issued.outcome == cmd::AgentPassOutcome::Complete);
            CHECK(issued.commit_object == best);
            CHECK(issued.ap == ap);
            CHECK(issued.issued == 1);
        }
    }
    REQUIRE(loaded.world().family().negotiations.size() == 1);
    CHECK(loaded.world().family().negotiations.front().bride == other);
    CHECK(ai::check_ai_invariants(loaded.world(), scene.options).empty());
}

TEST_CASE("ai dynasty: a saved court action cannot discard the following family choice") {
    // The first attempt has already paid for the family survey. The resumed court action leaves
    // enough work for one family candidate, so the action scan itself must also survive a boundary.
    class DeferredCourt final : public runtime::Planner {
    public:
        explicit DeferredCourt(std::uint32_t cost) : cost_(cost) {}
        ai::PlannerId id() const override { return ai::PlannerId::Court; }
        std::span<const ai::GoalKind> goals() const override {
            static constexpr std::array supported{ai::GoalKind::GainOffice};
            return supported;
        }
        void opportunities(const ai::AiView&, const ai::AiRules&, ai::GoalFacts& facts) const override {
            facts.best_office = 100;
        }
        runtime::StepResult step(runtime::PassContext& context, ai::GoalKind, runtime::PlanFrame&) override {
            return context.wu.try_spend(cost_) ? runtime::StepResult::Nothing
                                               : runtime::StepResult::NeedMoreBudget;
        }
        std::optional<runtime::Plan>
        materialize(const ai::AiView&, ai::GoalKind, std::uint64_t, CommandType) const override {
            return std::nullopt;
        }

    private:
        std::uint32_t cost_;
    };

    Scene scene;
    const auto other = scene.person(scene.third_house, Sex::Female);
    REQUIRE(scene.world.set_dynasty_head(scene.third_house, other));
    // The survey must resume past a strictly weaker match. Above 20 both offers
    // are capped, so equal utility would choose the earlier character instead.
    scene.world.add_honor(scene.bride_house, -65);
    scene.world.add_honor(scene.third_house, 95);
    scene.acknowledge_scenario_characters();
    for (auto& archetype : scene.options.archetypes) {
        archetype.weights[ai::goal_index(ai::GoalKind::GainOffice)] = 2000;
    }
    scene.options.budget.carry_pm = 0;
    const auto& budget = scene.options.budget;
    const auto court_cost = static_cast<std::uint32_t>(budget.quota_wu - budget.pass_wu -
                                                       static_cast<int>(ai::kLastGoalKind) * budget.goal_wu -
                                                       budget.filter_wu - budget.marriage_wu - budget.log_wu);
    const auto install = [&](Simulation& sim) {
        install_family_systems(sim, scene.config().marriage_rules, {}, {}, Matchmaking::Disabled);
        runtime::PlannerRegistry planners;
        REQUIRE(planners.add(std::make_unique<runtime::DynastyPlanner>()));
        REQUIRE(planners.add(std::make_unique<DeferredCourt>(court_cost)));
        runtime::AgentRegistry agents;
        REQUIRE(agents.add(std::make_unique<runtime::DynastyAgent>(std::move(planners))));
        ai::install_ai_systems(sim, std::make_shared<const ai::AiRules>(scene.options), std::move(agents));
    };
    Simulation partial(scene.world, scene.config());
    install(partial);
    REQUIRE(partial.tick().internal_commands.rejected == 0);
    const auto& first = pass_for(partial, scene.groom_house);
    REQUIRE(first.outcome == cmd::AgentPassOutcome::Partial);
    REQUIRE(first.frame.planner == ai::PlannerId::Court);
    REQUIRE(first.frame.goals[0] == static_cast<std::uint8_t>(ai::GoalKind::GainOffice));
    REQUIRE(first.frame.goals[1] == static_cast<std::uint8_t>(ai::GoalKind::SecureLine));
    CHECK((first.frame.step & runtime::kSurveyStep) == 0);
    CHECK(first.issued == 0);

    auto saved = deserialize_save(serialize_save(partial.world(), partial.pending_internal()));
    REQUIRE(saved.has_value());
    Simulation loaded(scene.world, scene.config());
    install(loaded);
    loaded.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
    for (int day = 0; day < 2; ++day) {
        REQUIRE(partial.tick().internal_commands.rejected == 0);
        REQUIRE(loaded.tick().internal_commands.rejected == 0);
        CHECK(loaded.world().compute_hash() == partial.world().compute_hash());
        CHECK(std::ranges::equal(loaded.pending_internal(), partial.pending_internal()));
        CHECK(loaded.world().rng().save() == partial.world().rng().save());
        const auto& pass = pass_for(loaded, scene.groom_house);
        CHECK(pass.wu <= static_cast<std::uint32_t>(budget.quota_wu));
        if (day == 0) {
            REQUIRE(pass.outcome == cmd::AgentPassOutcome::Partial);
            CHECK(pass.frame.planner == ai::PlannerId::Dynasty);
            CHECK(pass.frame.goal_index == 1);
            CHECK((pass.frame.step & runtime::kSurveyStep) == 0);
            CHECK(pass.frame.step == 1);
            CHECK(pass.frame.cursor == ai::object_key(ai::ObjKind::Person, scene.bride.value()));
            CHECK(pass.frame.best_key == ai::object_key(ai::ObjKind::Person, scene.bride.value()));
            CHECK(pass.issued == 0);
            auto scanned = deserialize_save(serialize_save(loaded.world(), loaded.pending_internal()));
            REQUIRE(scanned.has_value());
            loaded.restore_state(std::move(scanned.value().world),
                                 std::move(scanned.value().pending_internal));
        } else {
            CHECK(pass.outcome == cmd::AgentPassOutcome::Complete);
            CHECK(pass.issued == 1);
            CHECK(pass.commit_object == ai::object_key(ai::ObjKind::Person, other.value()));
            CHECK(count(loaded, CommandType::SendMarriageEnvoy) == 1);
        }
    }
}
}  // namespace
