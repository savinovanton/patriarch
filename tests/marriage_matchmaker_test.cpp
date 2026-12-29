#include "pat/sim/ai/rules.hpp"
#include "pat/sim/ai/tables.hpp"
#include "pat/sim/family_systems.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/marriage_matchmaker.hpp"
#include "pat/sim/marriage_score.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/system.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "marriage_matchmaker_fixture.hpp"

namespace {

using namespace pat::sim;

using Scene = pat::test::marriage::MatchmakerScene;

void add_matchmaker(Simulation& sim, const SimulationConfig& config) {
    auto system = make_marriage_matchmaker_system(config.marriage_rules);
    REQUIRE(system->name() == kMarriageMatchmakerSystemName);
    sim.add_system(std::move(system));
}

void check_proposal(const Simulation& sim, DynastyId actor, CharacterId groom, CharacterId bride) {
    REQUIRE(sim.pending_internal().size() == 1);
    CHECK(sim.pending_internal().front() == Command{actor, cmd::SendMarriageEnvoy{groom, bride, 0}});
}

std::vector<Command> plan_current_slot(Scene& scene, const FaithPolicy* faith = nullptr) {
    pat::core::Arena scratch;
    WorkBudget budget;
    budget.reset(SimulationConfig{}.wu_per_tick);
    SerialExecutor executor;
    std::vector<Command> commands;
    auto& world = scene.world;
    TickContext tick{world.today(),
                     events_for(world.today()),
                     world.calendar().tick_count(),
                     scratch,
                     budget,
                     executor,
                     commands};
    plan_marriage_envoys(world, scene.rules, faith, tick);
    CHECK_FALSE(budget.over_budget());
    return commands;
}

}  // namespace

TEST_CASE("marriage matchmaker: the monthly slot selects the oldest eligible adult and ranks candidates") {
    Scene scene;
    const auto excluded = scene.person(scene.groom_house, Sex::Male, Date::from_ymd(1660, 1, 1));
    family::PersonStatus status;
    status.character = excluded;
    status.flags = family::kPersonTonsured;
    status.tonsured_on = scene.world.today();
    REQUIRE(scene.world.set_family_status(status));
    const auto oldest = scene.person(scene.groom_house, Sex::Male, Date::from_ymd(1665, 1, 1));
    (void)scene.person(scene.groom_house, Sex::Male, Date::from_ymd(1665, 1, 1));
    const auto best = scene.person(scene.third_house, Sex::Female);
    (void)scene.person(scene.third_house, Sex::Female);
    REQUIRE(scene.world.set_dynasty_head(scene.third_house, best));
    scene.world.add_honor(scene.third_house, 20);

    const auto config = scene.config();
    Simulation sim(scene.world, config);
    add_matchmaker(sim, config);
    CHECK(sim.tick().internal_commands.applied == 0);
    REQUIRE(is_monthly_slot(scene.groom_house.value(), sim.world().today()));
    CHECK(sim.world().family().negotiations.empty());
    check_proposal(sim, scene.groom_house, oldest, best);

    const auto applied = sim.tick().internal_commands;
    CHECK(applied.applied == 1);
    CHECK(applied.rejected == 0);
    REQUIRE(sim.world().family().negotiations.size() == 1);
    const auto& row = sim.world().family().negotiations.front();
    CHECK(row.initiator == scene.groom_house);
    CHECK(row.groom == oldest);
    CHECK(row.bride == best);
    CHECK(sim.world().check_invariants().empty());
}

TEST_CASE("marriage matchmaker: no proposal outside the monthly slot") {
    Scene scene(Date::from_ymd(1703, 5, 2));
    const auto config = scene.config();
    Simulation sim(scene.world, config);
    add_matchmaker(sim, config);
    (void)sim.tick();
    CHECK(sim.pending_internal().empty());
}

TEST_CASE("marriage matchmaker: proposal gates apply to eligible matches") {
    Scene scene;
    std::uint64_t wu_per_tick = SimulationConfig{}.wu_per_tick;
    SUBCASE("proposing house is player-controlled") {
        scene.set_player(scene.groom_house);
    }
    SUBCASE("proposing house is managed by a dynasty agent") {
        REQUIRE(scene.world.enable_ai(ai::Difficulty::Realistic, 0));
        ai::Agent agent;
        agent.dynasty = scene.groom_house;
        agent.due = scene.world.today() + 7;
        REQUIRE(scene.world.set_ai_agent(agent));
    }
    SUBCASE("proposing member is below marriage age") {
        const auto birth = scene.world.characters().birth_date[scene.groom.index()];
        scene.rules.eligibility.min_marriage_age_male = age_years(birth, scene.world.today()) + 1;
    }
    SUBCASE("tick has no work budget") {
        wu_per_tick = 0;
    }
    SUBCASE("AI responder would refuse") {
        scene.rules.score.accept_threshold = 1;
    }
    SUBCASE("proposer value is below the minimum") {
        scene.rules.matchmaker.matchmaker_min_value = 1;
    }
    SUBCASE("treasury cannot pay for an envoy") {
        REQUIRE(scene.world.enable_economy());
        const auto cost = envoy_cost(scene.rules, false);
        REQUIRE(cost > 0);
        REQUIRE(scene.world.set_initial_treasury(economy::AccountRef::of(scene.groom_house), cost - 1));
    }
    SUBCASE("player inbox is closed by the rules") {
        scene.set_player(scene.bride_house);
        scene.rules.matchmaker.ai_may_propose_to_player = false;
    }

    auto config = scene.config();
    config.wu_per_tick = wu_per_tick;
    Simulation sim(scene.world, config);
    add_matchmaker(sim, config);
    (void)sim.tick();
    REQUIRE(is_monthly_slot(scene.groom_house.value(), sim.world().today()));
    CHECK(sim.pending_internal().empty());
}

TEST_CASE(
    "marriage matchmaker: the planner selects the highest willing match and spends the full scan budget") {
    Scene scene;
    const auto unwilling = scene.person(scene.third_house, Sex::Female);
    REQUIRE(scene.world.set_dynasty_head(scene.third_house, unwilling));
    scene.world.add_honor(scene.third_house, 20);
    scene.rules.score.accept_threshold = 0;

    const auto config = scene.config();
    Simulation sim(scene.world, config);
    add_matchmaker(sim, config);
    const auto& report = sim.tick();
    check_proposal(sim, scene.groom_house, scene.groom, scene.bride);

    const auto ai_rules = ai::AiRules::defaults();
    const auto& costs = ai_rules.budget;
    WorkBudget budget;
    budget.reset(static_cast<std::uint64_t>(costs.quota_wu));
    const auto ranked =
        rank_matches(sim.world(), scene.rules, scene.groom, {.budget = &budget, .ai = &ai_rules});
    REQUIRE(ranked.size() == 2);
    CHECK(ranked[0].person == unwilling);
    CHECK(ranked[0].would_accept == false);
    CHECK(ranked[1].person == scene.bride);
    CHECK(ranked[1].would_accept == true);
    const auto run = std::ranges::find(report.systems, kMarriageMatchmakerSystemName, &SystemRun::name);
    REQUIRE(run != report.systems.end());
    CHECK(run->wu_used == budget.used() + static_cast<std::uint64_t>(costs.filter_wu + costs.emit_wu));
}

TEST_CASE("marriage matchmaker: younger adults get a turn within the same house allowance") {
    Scene scene;
    const auto older_birth = Date::from_ymd(1665, 1, 1);
    const auto oldest = scene.person(scene.groom_house, Sex::Male, older_birth);
    (void)scene.person(scene.groom_house, Sex::Female, older_birth);
    (void)scene.person(scene.groom_house, Sex::Male);
    scene.rules.score.age_gap_penalty = 1;
    scene.rules.score.age_gap_years_cap = 5;
    scene.rules.score.accept_threshold = 0;
    scene.rules.matchmaker.matchmaker_min_value = -5;
    scene.rules.matchmaker.matchmaker_candidate_cap = 2;

    const auto ai_rules = ai::AiRules::defaults();
    const auto& costs = ai_rules.budget;
    auto wu_per_tick = SimulationConfig{}.wu_per_tick;
    auto expected = scene.groom;
    SUBCASE("the oldest cannot get a positive answer") {}
    SUBCASE("the oldest can get a positive answer even though a younger adult scores higher") {
        scene.rules.score.accept_threshold = -5;
        expected = oldest;
    }
    SUBCASE("the oldest uses the house's only candidate check") {
        scene.rules.matchmaker.matchmaker_candidate_cap = 1;
        expected = {};
    }
    SUBCASE("the house has enough work for only one pair check and an envoy") {
        wu_per_tick = static_cast<std::uint64_t>(2 * costs.filter_wu + costs.marriage_wu + costs.emit_wu);
        expected = {};
    }

    const auto older_matches = rank_matches(scene.world, scene.rules, oldest);
    const auto younger_matches = rank_matches(scene.world, scene.rules, scene.groom);
    REQUIRE(older_matches.size() == 1);
    REQUIRE(younger_matches.size() == 1);
    CHECK(older_matches.front().person == scene.bride);
    CHECK(older_matches.front().would_accept == (expected == oldest));
    CHECK(younger_matches.front().would_accept == true);
    CHECK(older_matches.front().match_value < younger_matches.front().match_value);

    auto config = scene.config();
    config.wu_per_tick = wu_per_tick;
    Simulation sim(scene.world, config);
    add_matchmaker(sim, config);
    (void)sim.tick();
    REQUIRE(is_monthly_slot(scene.groom_house.value(), sim.world().today()));
    if (expected.valid()) {
        check_proposal(sim, scene.groom_house, expected, scene.bride);
    } else {
        CHECK(sim.pending_internal().empty());
    }
}

TEST_CASE("marriage matchmaker: reused house facts preserve the exact scores for different members") {
    Scene scene;
    scene.rules = MarriageRules::defaults();
    auto member = scene.groom;
    auto side = MatchSide::Groom;
    SUBCASE("groom proposes") {
        const auto candidate = scene.person(scene.bride_house, Sex::Female, Date::from_ymd(1681, 1, 1));
        scene.world.set_character_health(candidate, pat::core::Fixed32::from_int(60));
        REQUIRE(scene.world.add_opinion(candidate, scene.groom, pat::core::Fixed32::from_int(20), 1));
    }
    SUBCASE("bride proposes") {
        const auto candidate = scene.person(scene.groom_house, Sex::Male, Date::from_ymd(1663, 1, 1));
        scene.world.set_character_health(candidate, pat::core::Fixed32::from_int(60));
        REQUIRE(scene.world.add_opinion(candidate, scene.bride, pat::core::Fixed32::from_int(20), 1));
        member = scene.bride;
        side = MatchSide::Bride;
    }
    const auto other_side = side == MatchSide::Groom ? MatchSide::Bride : MatchSide::Groom;
    const auto ranked = rank_matches(scene.world, scene.rules, member);
    REQUIRE(ranked.size() == 2);
    CHECK(ranked[0].match_value != ranked[1].match_value);
    EnvoyScoreQuery query(scene.world, scene.rules, member);
    for (const auto& row : ranked) {
        const auto exact = evaluate_envoy_match(scene.world, scene.rules, row.terms);
        REQUIRE(exact.has_value());
        CHECK(row.match_value == exact->score(side).score);
        CHECK(row.would_accept == exact->score(other_side).accepted);
        auto changed = row.terms;
        changed.dowry_kop += 55'000;
        for (const auto& terms : {row.terms, changed, row.terms}) {
            const auto one_side = query.evaluate(terms, false);
            const auto both = query.evaluate(terms, true);
            const auto reference = evaluate_envoy_match(scene.world, scene.rules, terms);
            REQUIRE(one_side.has_value());
            REQUIRE(both.has_value());
            REQUIRE(reference.has_value());
            CHECK_FALSE(one_side->would_accept.has_value());
            CHECK(one_side->match_value == reference->score(side).score);
            CHECK(both->match_value == one_side->match_value);
            CHECK(both->would_accept == reference->score(other_side).accepted);
        }
    }
}

TEST_CASE("marriage matchmaker: one bounded scan retains the proposer's ancestors across candidates") {
    Scene scene;
    const auto son = scene.person(scene.groom_house, Sex::Male, Date::from_ymd(1682, 1, 1), scene.groom);
    const auto sister = scene.person(scene.bride_house, Sex::Female, Date::from_ymd(1683, 1, 1), scene.groom);
    const auto unrelated = scene.person(scene.third_house, Sex::Female, Date::from_ymd(1684, 1, 1));
    const AdultMarriageEligibility scan(scene.world, scene.rules, son, scene.groom_house, nullptr);
    REQUIRE(scan.member_available());
    CHECK_FALSE(scan.allows(sister));
    CHECK(scan.allows(unrelated));
    CHECK_FALSE(scan.allows(sister));
    CHECK(kinship_for_marriage(scene.world, son, sister).blood_degree == 2);
}

TEST_CASE("marriage matchmaker: an adult envoy checks eligibility without a preceding filter") {
    Scene scene;
    const auto underage = scene.person(scene.bride_house, Sex::Female, Date::from_ymd(1698, 1, 1));
    const std::array<std::string_view, 3> religions{"orthodox", "orthodox", "catholic"};
    const FaithPolicy faith(religions);
    const auto wrong_faith = scene.person(scene.third_house, Sex::Female);
    REQUIRE(scene.world.set_dynasty_head(scene.third_house, wrong_faith));
    const AdultEnvoyQuery query(scene.world, scene.rules, scene.groom, &faith, {});
    REQUIRE(query.ready());
    CHECK_FALSE(query.offer(underage).has_value());
    CHECK_FALSE(query.offer(wrong_faith).has_value());
    CHECK(query.offer(scene.bride).has_value());
}

TEST_CASE("marriage matchmaker: a player receives an offer even when the AI would refuse") {
    Scene scene;
    scene.set_player(scene.bride_house);
    scene.rules.score.accept_threshold = 1;

    const auto config = scene.config();
    Simulation sim(scene.world, config);
    add_matchmaker(sim, config);
    (void)sim.tick();
    check_proposal(sim, scene.groom_house, scene.groom, scene.bride);
    const auto applied = sim.tick().internal_commands;
    CHECK(applied.applied == 1);
    CHECK(applied.rejected == 0);
    REQUIRE(sim.world().family().negotiations.size() == 1);
    CHECK(sim.world().family().negotiations.front().bride_house == scene.bride_house);
}

TEST_CASE("marriage matchmaker: same-slot houses cannot reserve the same person twice") {
    Scene scene;
    DynastyId competing_house;
    while (scene.world.dynasties().size() <= 28) {
        competing_house = scene.world.create_dynasty({});
    }
    const auto competitor = scene.person(competing_house, Sex::Male);
    REQUIRE(scene.world.set_dynasty_head(competing_house, competitor));

    const auto config = scene.config();
    Simulation sim(scene.world, config);
    add_matchmaker(sim, config);
    (void)sim.tick();
    REQUIRE(is_monthly_slot(scene.groom_house.value(), sim.world().today()));
    REQUIRE(is_monthly_slot(competing_house.value(), sim.world().today()));
    REQUIRE(sim.pending_internal().size() == 1);
    const auto& proposal = sim.pending_internal().front();
    CHECK(proposal.actor == scene.groom_house);
    const auto* envoy = std::get_if<cmd::SendMarriageEnvoy>(&proposal.payload);
    REQUIRE(envoy != nullptr);
    CHECK(envoy->bride == scene.bride);
    const auto applied = sim.tick().internal_commands;
    CHECK(applied.applied == 1);
    CHECK(applied.rejected == 0);
}

TEST_CASE(
    "marriage matchmaker: the shared ranking charges only visited blocks and respects the acting house") {
    Scene scene;
    const auto other = scene.person(scene.third_house, Sex::Female);
    REQUIRE(scene.world.set_dynasty_head(scene.third_house, other));
    scene.world.add_honor(scene.third_house, 20);
    const auto spare = scene.person(scene.bride_house, Sex::Female);
    family::PersonStatus status;
    status.character = spare;
    status.flags = family::kPersonDisowned;
    status.disowned_on = scene.world.today();
    REQUIRE(scene.world.set_family_status(status));
    REQUIRE(can_send_envoy(scene.world, scene.rules, scene.groom_house, scene.groom, spare, false).empty());

    const auto ranked = rank_matches(scene.world, scene.rules, scene.groom);
    REQUIRE(ranked.size() == 3);
    CHECK(ranked[0].person == other);
    CHECK(ranked[1].person == scene.bride);
    CHECK(ranked[2].person == spare);
    CHECK(rank_matches(scene.world, scene.rules, spare).empty());
    const auto ai_rules = ai::AiRules::defaults();
    WorkBudget budget;
    budget.reset(static_cast<std::uint64_t>(ai_rules.budget.filter_wu + ai_rules.budget.marriage_wu));
    const auto limited =
        rank_matches(scene.world, scene.rules, scene.groom, {.budget = &budget, .ai = &ai_rules});
    REQUIRE(limited.size() == 1);
    CHECK(limited.front().person == scene.bride);
    CHECK(budget.remaining() == 0);
    CHECK_FALSE(budget.over_budget());
}

TEST_CASE("marriage matchmaker: the per-house cap counts rejected detailed checks and respects the quota") {
    Scene scene;
    const auto allowed = scene.person(scene.third_house, Sex::Female);
    REQUIRE(scene.world.set_dynasty_head(scene.third_house, allowed));
    const std::array<std::string_view, 3> religions{"orthodox", "catholic", "orthodox"};
    const FaithPolicy faith(religions);
    const auto ai_rules = ai::AiRules::defaults();
    const auto& costs = ai_rules.budget;
    const auto block = static_cast<std::uint64_t>(costs.filter_wu);
    const auto pair = static_cast<std::uint64_t>(costs.marriage_wu);
    WorkBudget budget;
    const MatchFilter filter{.faith = &faith, .budget = &budget, .ai = &ai_rules};

    budget.reset(0);
    CHECK(rank_matches(scene.world, scene.rules, scene.groom, filter).empty());
    CHECK_FALSE(budget.over_budget());
    scene.rules.matchmaker.matchmaker_candidate_cap = 1;
    budget.reset(block + 2 * pair);
    CHECK(rank_matches(scene.world, scene.rules, scene.groom, filter).empty());
    CHECK(budget.used() == block + pair);
    scene.rules.matchmaker.matchmaker_candidate_cap = 2;
    budget.reset(block + 2 * pair);
    const auto ranked = rank_matches(scene.world, scene.rules, scene.groom, filter);
    REQUIRE(ranked.size() == 1);
    CHECK(ranked.front().person == allowed);
    CHECK(budget.remaining() == 0);
}

TEST_CASE("marriage matchmaker: the next monthly slot starts after the fiftieth rejected candidate") {
    Scene scene(Date::from_ymd(1703, 5, 1));
    auto boundary = scene.bride;
    for (std::int32_t i = 1; i < MarriageMatchmakerRules::kMaxCandidates; ++i) {
        boundary = scene.person(scene.bride_house, Sex::Female);
    }
    const auto match = scene.person(scene.third_house, Sex::Female);
    REQUIRE(scene.world.set_dynasty_head(scene.third_house, match));
    REQUIRE(scene.rules.matchmaker.matchmaker_candidate_cap == 50);

    std::array<std::string_view, 3> religions{"orthodox", "catholic", "orthodox"};
    SUBCASE("Legacy succession restarts from the same boundary every month") {
        scene.rules = MarriageRules::legacy_succession();
    }
    SUBCASE("Orthodox house") {}
    SUBCASE("Catholic house") {
        religions = {"catholic", "orthodox", "catholic"};
    }
    const FaithPolicy faith(religions);
    if (!scene.rules.matchmaker.resume_capped_searches) {
        CHECK(plan_current_slot(scene, &faith).empty());
        CHECK(scene.world.marriage_search_cursor(scene.groom_house) == nullptr);
        while (scene.world.today() < Date::from_ymd(1703, 6, 1)) {
            scene.world.advance_day();
        }
        CHECK(plan_current_slot(scene, &faith).empty());
        CHECK(scene.world.marriage_search_cursor(scene.groom_house) == nullptr);
        return;
    }

    CHECK(plan_current_slot(scene, &faith).empty());
    const auto* cursor = scene.world.marriage_search_cursor(scene.groom_house);
    REQUIRE(cursor != nullptr);
    CHECK(cursor->sender == scene.groom);
    CHECK(cursor->sender_birth_date == scene.world.characters().birth_date[scene.groom.index()]);
    CHECK(cursor->candidate == boundary);

    const auto next_slot = Date::from_ymd(1703, 6, 1);
    while (scene.world.today() < next_slot) {
        scene.world.advance_day();
    }
    const auto commands = plan_current_slot(scene, &faith);
    REQUIRE(commands.size() == 1);
    CHECK(commands.front() == Command{scene.groom_house, cmd::SendMarriageEnvoy{scene.groom, match, 0}});
    CHECK(scene.world.marriage_search_cursor(scene.groom_house) == nullptr);
}

TEST_CASE("marriage matchmaker: a continued search wraps to the oldest member") {
    Scene scene(Date::from_ymd(1703, 5, 1));
    const auto older = scene.person(scene.groom_house, Sex::Male, Date::from_ymd(1665, 1, 1));
    const auto younger = scene.person(scene.groom_house, Sex::Male, Date::from_ymd(1671, 1, 1));
    const auto youngest_birth = scene.world.characters().birth_date[younger.index()];
    REQUIRE(
        scene.world.set_marriage_search_cursor(scene.groom_house, {youngest_birth, younger, scene.bride}));

    const auto commands = plan_current_slot(scene);
    REQUIRE(commands.size() == 1);
    CHECK(commands.front() == Command{scene.groom_house, cmd::SendMarriageEnvoy{older, scene.bride, 0}});
    CHECK(scene.world.marriage_search_cursor(scene.groom_house) == nullptr);
}

TEST_CASE("marriage matchmaker: queued offers reserve only their own initiator's treasury") {
    Scene scene;
    const auto next_groom = scene.person(scene.groom_house, Sex::Male);
    const auto next_bride = scene.person(scene.third_house, Sex::Female);
    REQUIRE(scene.world.set_dynasty_head(scene.third_house, next_bride));
    REQUIRE(scene.world.enable_economy());
    const auto cost = envoy_cost(scene.rules, false);
    REQUIRE(cost > 0);
    REQUIRE(scene.world.set_initial_treasury(economy::AccountRef::of(scene.groom_house), cost));
    REQUIRE(scene.world.set_initial_treasury(economy::AccountRef::of(scene.third_house), cost));
    std::optional<family::Negotiation> first;
    REQUIRE(can_send_envoy(
                scene.world, scene.rules, scene.groom_house, scene.groom, scene.bride, false, nullptr, &first)
                .empty());
    REQUIRE(first.has_value());
    const auto reserved = std::span(&*first, 1);
    const auto denied = can_send_envoy(scene.world,
                                       scene.rules,
                                       scene.groom_house,
                                       next_groom,
                                       next_bride,
                                       false,
                                       nullptr,
                                       nullptr,
                                       reserved);
    CHECK(std::ranges::find(denied, MarriageDenial::InsufficientFunds) != denied.end());
    CHECK(rank_matches(scene.world, scene.rules, next_groom, {.reserved = reserved}).empty());
    CHECK(can_send_envoy(scene.world,
                         scene.rules,
                         scene.third_house,
                         next_bride,
                         next_groom,
                         false,
                         nullptr,
                         nullptr,
                         reserved)
              .empty());
    CHECK(scene.world.treasury(economy::AccountRef::of(scene.groom_house)) == cost);
}

TEST_CASE("marriage matchmaker: player decisions and queued inbox capacity are never inferred from score") {
    Scene scene;
    scene.set_player(scene.bride_house);
    scene.rules.score.accept_threshold = 1;
    scene.rules.matchmaker.player_inbox_cap = 1;
    const auto other = scene.person(scene.third_house, Sex::Male);
    REQUIRE(scene.world.set_dynasty_head(scene.third_house, other));
    (void)scene.person(scene.bride_house, Sex::Female);
    const auto first = rank_matches(scene.world, scene.rules, scene.groom);
    REQUIRE(first.size() == 2);
    CHECK_FALSE(first.front().would_accept.has_value());
    const auto reserved = std::span(&first.front().terms, 1);
    CHECK(rank_matches(scene.world, scene.rules, other, {.reserved = reserved}).empty());
    scene.rules.matchmaker.player_inbox_cap = 2;
    const auto second = rank_matches(scene.world, scene.rules, other, {.reserved = reserved});
    REQUIRE(second.size() == 1);
    CHECK(second.front().person != first.front().person);
    CHECK_FALSE(second.front().would_accept.has_value());
}

TEST_CASE("marriage matchmaker: a public search hides private traits and preserves a real forecast") {
    Scene scene;
    using pat::core::Fixed32;
    scene.rules.score = MarriageRules::defaults().score;
    scene.world.set_character_skill(scene.bride, Skill::Diplomacy, Fixed32::from_int(6));
    scene.world.set_character_health(scene.bride, Fixed32::from_int(90));
    scene.world.set_character_fertility(scene.bride, Fixed32::from_int(85));
    const auto visible = [&] {
        return rank_matches(scene.world, scene.rules, scene.groom, {.public_estimate = true});
    };
    const auto first = visible();
    REQUIRE(first.size() == 1);
    CHECK_FALSE(first.front().would_accept.has_value());
    CHECK(first.front().forecast.has_value());
    const auto exact = rank_matches(scene.world, scene.rules, scene.groom);
    REQUIRE(exact.size() == 1);
    scene.world.set_character_skill(scene.bride, Skill::Diplomacy, Fixed32::from_int(9));
    scene.world.set_character_health(scene.bride, Fixed32::from_int(60));
    scene.world.set_character_fertility(scene.bride, Fixed32::from_int(30));
    CHECK(visible() == first);
    const auto fresh = rank_matches(scene.world, scene.rules, scene.groom);
    REQUIRE(fresh.size() == 1);
    CHECK(fresh.front().match_value != exact.front().match_value);
}

TEST_CASE("marriage matchmaker: a bounded public search resumes after the last paid evaluation") {
    Scene scene;
    const auto second = scene.person(scene.bride_house, Sex::Female);
    const auto rules = ai::AiRules::defaults();
    const auto quota = static_cast<std::uint64_t>(rules.budget.filter_wu + rules.budget.marriage_wu);
    WorkBudget budget;
    budget.reset(quota);
    MatchScan scan{{}, 2, false};
    const MatchFilter filter{nullptr, {}, &budget, &rules, &scan, true};
    const auto first = rank_matches(scene.world, scene.rules, scene.groom, filter);
    REQUIRE(first.size() == 1);
    CHECK(first.front().person == scene.bride);
    CHECK_FALSE(scan.complete);
    CHECK(scan.cursor == scene.bride);
    CHECK(scan.remaining == 1);
    CHECK(budget.used() == quota);
    budget.reset(quota);
    const auto next = rank_matches(scene.world, scene.rules, scene.groom, filter);
    REQUIRE(next.size() == 1);
    CHECK(next.front().person == second);
    CHECK(scan.complete);
    CHECK(scan.remaining == 0);
    CHECK(budget.used() == quota);
}

TEST_CASE("marriage matchmaker: opt-in reaches a wedding through ordinary answers and betrothal") {
    Scene scene;
    scene.acknowledge_scenario_characters();
    const auto config = scene.config();
    Simulation sim(scene.world, config);
    install_family_systems(sim, config.marriage_rules, {}, {}, Matchmaking::Monthly);
    (void)sim.tick();
    check_proposal(sim, scene.groom_house, scene.groom, scene.bride);
    for (int day = 0; day < scene.rules.negotiation.answer_days + 4; ++day) {
        REQUIRE(sim.tick().internal_commands.rejected == 0);
    }
    REQUIRE(sim.world().family().marriages.size() == 1);
    CHECK(sim.world().family().negotiations.empty());
    CHECK(sim.world().family().betrothals.empty());
    CHECK(sim.world().characters().spouse[scene.groom.index()] == scene.bride);
    CHECK(sim.world().check_invariants().empty());
}

TEST_CASE("marriage matchmaker: pending envoy survives saving and regenerates in replay") {
    const Scene scene;
    const auto config = scene.config();
    Simulation live(scene.world, config);
    add_matchmaker(live, config);
    ReplayRecorder recorder(299, 821, scene.world.today(), 1);
    (void)live.tick();
    recorder.after_tick(live);
    check_proposal(live, scene.groom_house, scene.groom, scene.bride);

    auto saved = deserialize_save(serialize_save(live.world(), live.pending_internal()));
    REQUIRE(saved.has_value());
    Simulation resumed(scene.world, config);
    add_matchmaker(resumed, config);
    resumed.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
    check_proposal(resumed, scene.groom_house, scene.groom, scene.bride);
    CHECK(live.tick().internal_commands.applied == 1);
    CHECK(resumed.tick().internal_commands.applied == 1);
    recorder.after_tick(live);
    CHECK(resumed.world().compute_hash() == live.world().compute_hash());

    Simulation playback(scene.world, config);
    add_matchmaker(playback, config);
    CHECK(play_replay(playback, recorder.finish(live)).ok);
    CHECK(playback.world().compute_hash() == live.world().compute_hash());
}
