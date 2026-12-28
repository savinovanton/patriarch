#include "pat/sim/ai/court_planner.hpp"
#include "pat/sim/ai/schedule.hpp"
#include "pat/sim/court/ai.hpp"
#include "pat/sim/court/appointment.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/invariants.hpp"
#include "pat/sim/court/petition.hpp"
#include "pat/sim/economy/loans.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/sim/influence_rules.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <variant>

#include "save_replay.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat::sim;
using pat::core::Fixed32;
using pat::core::StringId;

constexpr auto kStart = Date::from_ymd(1703, 5, 1);
constexpr DynastyId kCrown(0);
constexpr DynastyId kFirst(1);
constexpr DynastyId kSecond(2);
constexpr court::OfficeTypeId kVoivode = 5;

struct Court {
    World world{kStart, 387};
    std::shared_ptr<CourtRules> rules = std::make_shared<CourtRules>(CourtRules::defaults());
    CharacterId emperor;
    CharacterId first;
    CharacterId second;

    explicit Court(Date first_birth = Date::from_ymd(1670, 1, 1),
                   Date second_birth = Date::from_ymd(1670, 1, 1)) {
        REQUIRE(world.enable_dynasty_mode());
        for (const auto house : {kCrown, kFirst, kSecond}) {
            REQUIRE(world.create_dynasty(StringId(1 + house.value())) == house);
        }
        emperor = person(kCrown, Date::from_ymd(1650, 1, 1), 0);
        first = person(kFirst, first_birth, 19);
        second = person(kSecond, second_birth, 10);
        REQUIRE(world.set_dynasty_head(kCrown, emperor));
        REQUIRE(world.set_dynasty_head(kFirst, first));
        REQUIRE(world.set_dynasty_head(kSecond, second));
        REQUIRE(world.enable_economy(kCrown));
        province();
        for (auto& office : rules->offices) {
            if (office.slot == kVoivode) {
                office.decision_delay_days = 2;
            } else {
                office.from_date = Date::from_ymd(1709, 1, 1);
            }
        }
        rules->balance.postpone_days = 1;
    }

    CharacterId person(DynastyId house, Date birth, int skill) {
        CharacterInit init;
        init.dynasty = house;
        init.sex = Sex::Male;
        init.birth_date = birth;
        init.skills.fill(Fixed32::from_int(skill));
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    ProvinceId province() {
        const auto id = world.create_province(StringId(10), {}, Fixed32::from_int(100));
        REQUIRE(id.valid());
        REQUIRE(world.set_province_owner_kind(id, economy::OwnerKind::Crown));
        return id;
    }

    court::VacancyId vacancy(std::uint32_t locus = 0) {
        const auto result = world.add_court_vacancy({.type = kVoivode,
                                                     .locus = locus,
                                                     .opened = world.today(),
                                                     .decide_by = world.today() + 1,
                                                     .previous_holder = {}});
        REQUIRE(result.has_value());
        return *result;
    }

    court::PetitionId petition(court::VacancyId id, DynastyId house, CharacterId candidate) {
        const auto result = world.add_court_petition(
            {.vacancy = id, .petitioner = house, .candidate = candidate, .submitted = world.today()});
        REQUIRE(result.has_value());
        return *result;
    }

    Simulation simulation(CourtPetitions petitions = CourtPetitions::Manual) const {
        Simulation sim(world);
        install_court_systems(sim, rules, {}, {}, petitions);
        return sim;
    }
};

void rejected(World& world, const CourtRules& rules, const Command& command, CommandSource source) {
    CommandLog log;
    const auto hash = world.compute_hash();
    const auto stats =
        process_commands(world, std::array{command}, source, log, CommandContent{.court = &rules});
    CHECK(stats.applied == 0);
    CHECK(stats.rejected == 1);
    CHECK(world.compute_hash() == hash);
}

}  // namespace

namespace {
void enable_court_agent(Court& court) {
    REQUIRE(court.world.enable_ai(ai::Difficulty::Realistic, 0));
    ai::Agent agent;
    agent.dynasty = kFirst;
    agent.archetype = ai::Archetype::Loyalist;
    agent.base_tier = 1;
    agent.tier = 1;
    agent.due = court.world.today();
    REQUIRE(court.world.set_ai_agent(agent));
}

Simulation court_agent_simulation(const Court& court, const ai::AiRules& rules) {
    // The legacy adapter must stand aside for the managed house.
    auto sim = court.simulation(CourtPetitions::Monthly);
    ai::runtime::PlannerRegistry planners;
    REQUIRE(planners.add(std::make_unique<ai::runtime::CourtPlanner>()));
    ai::runtime::AgentRegistry agents;
    REQUIRE(agents.add(std::make_unique<ai::runtime::DynastyAgent>(std::move(planners))));
    ai::install_ai_systems(sim, std::make_shared<const ai::AiRules>(rules), std::move(agents));
    return sim;
}

const cmd::AgentDeliberated& court_pass(const Simulation& sim) {
    for (const auto& order : sim.pending_internal()) {
        const auto* pass = std::get_if<cmd::AgentDeliberated>(&order.payload);
        if (pass && pass->dynasty == kFirst)
            return *pass;
    }
    FAIL("No court agent pass");
    static const cmd::AgentDeliberated missing;
    return missing;
}

std::size_t count_order(const Simulation& sim, CommandType type) {
    return static_cast<std::size_t>(std::ranges::count_if(
        sim.pending_internal(), [type](const Command& order) { return type_of(order) == type; }));
}
}  // namespace

TEST_CASE("court agent: May opening uses one petition with a person receipt") {
    Court court;
    enable_court_agent(court);
    const auto vacancy = court.world.add_court_vacancy({.type = kVoivode,
                                                        .locus = 0,
                                                        .opened = court.world.today(),
                                                        .decide_by = court.world.today() + 3,
                                                        .previous_holder = {}});
    REQUIRE(vacancy.has_value());
    auto rules = ai::AiRules::defaults();
    for (auto& level : rules.difficulty)
        level.noise_pm = 0;
    auto sim = court_agent_simulation(court, rules);
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    CHECK(count_order(sim, CommandType::PetitionForOffice) == 1);
    const auto& pass = court_pass(sim);
    REQUIRE(pass.outcome == cmd::AgentPassOutcome::Complete);
    CHECK(pass.issued == 1);
    const auto receipt = std::ranges::find(pass.log, ai::Outcome::Issued, &ai::LogEntry::outcome);
    REQUIRE(receipt != pass.log.end());
    CHECK(receipt->reason == 1);
    CHECK(receipt->object == ai::object_key(ai::ObjKind::Vacancy, *vacancy));
    const auto detail = std::ranges::find(pass.log, 150, &ai::LogEntry::reason);
    REQUIRE(detail != pass.log.end());
    CHECK(detail->object == ai::object_key(ai::ObjKind::Person, court.first.value()));
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    CHECK(sim.world().court().petitions.size() == 1);
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    CHECK(sim.world().find_court_vacancy(*vacancy) == nullptr);
    const auto* office = sim.world().court_office_at(kVoivode, 0);
    REQUIRE(office != nullptr);
    CHECK(office->holder == court.first);
}

TEST_CASE("court agent: loyalist gifts use the archetype share and cap and exclude debt") {
    auto rules = ai::AiRules::defaults();
    const auto loyalist = static_cast<std::size_t>(ai::Archetype::Loyalist) - 1;
    rules.archetypes[loyalist].gift_share_pm = 70;
    const auto without_openings = [](Court& court) {
        enable_court_agent(court);
        for (auto& office : court.rules->offices)
            office.from_date = Date::from_ymd(1709, 1, 1);
    };
    for (auto& level : rules.difficulty)
        level.noise_pm = 0;
    for (const auto treasury : {200'000LL, 1'000'000LL}) {
        CAPTURE(treasury);
        Court court;
        without_openings(court);
        REQUIRE(court.world.set_initial_treasury(economy::AccountRef::of(kFirst), treasury));
        auto sim = court_agent_simulation(court, rules);
        REQUIRE(sim.tick().internal_commands.rejected == 0);
        CHECK(count_order(sim, CommandType::GiftToEmperor) == 1);
        for (const auto& order : sim.pending_internal()) {
            if (const auto* gift = std::get_if<cmd::GiftToEmperor>(&order.payload))
                CHECK(gift->amount_kop == std::min(treasury * 70 / 1000, 30'000LL));
        }
    }
    Court indebted;
    without_openings(indebted);
    REQUIRE(indebted.world.set_initial_treasury(economy::AccountRef::of(kFirst), 200'000));
    auto loans = economy::EconomyRules::defaults().loans;
    loans.base_limit_kop = 100'000;
    loans.max_loans_per_dynasty = 1;
    REQUIRE(indebted.world.take_loan(kFirst, 10'000, loans).has_value());
    CHECK(economy::dynasty_debt(indebted.world, kFirst) == 10'000);
    auto sim = court_agent_simulation(indebted, rules);
    REQUIRE(sim.tick().internal_commands.rejected == 0);
    CHECK(count_order(sim, CommandType::GiftToEmperor) == 0);
}

TEST_CASE("court vacancy: the second-day scan opens one free provincial seat and rejects a duplicate") {
    Court court;
    auto sim = court.simulation();
    const auto& tick = sim.tick();
    CHECK(tick.date == Date::from_ymd(1703, 5, 2));
    REQUIRE(sim.world().court().vacancies.size() == 1);
    const auto opened = sim.world().court().vacancies.front();
    CHECK(opened.type == kVoivode);
    CHECK(opened.locus == 0);
    CHECK(opened.reason == court::VacancyReason::NewSeat);
    CHECK(opened.opened == tick.date);
    CHECK(opened.decide_by == opened.opened + court.rules->find_office(kVoivode)->decision_delay_days);
    CHECK(sim.world().court_office_at(kVoivode, 0) == nullptr);
    CHECK(std::ranges::count_if(sim.command_log().entries(), [&](const LoggedCommand& entry) {
              return entry.source == CommandSource::Internal && entry.date == opened.opened &&
                     std::holds_alternative<cmd::OpenVacancy>(entry.command.payload);
          }) == 1);

    auto unchanged = sim.world();
    rejected(unchanged,
             *court.rules,
             {{}, cmd::OpenVacancy{kVoivode, 0, court::VacancyReason::NewSeat, {}}},
             CommandSource::Internal);
    (void)sim.tick();
    REQUIRE(sim.world().court().vacancies.size() == 1);
    CHECK(sim.world().court().vacancies.front() == opened);
    CHECK(sim.world().court().decisions.empty());
}

TEST_CASE("court vacancy: a start region restricts only new provincial seats") {
    Court scene;
    const auto previous = scene.vacancy();
    auto retained = *scene.world.find_court_vacancy(previous);
    retained.decide_by = kStart + 10;
    REQUIRE(scene.world.update_court_vacancy(retained));
    const auto outside = scene.province();
    const auto active = scene.province();
    for (auto& office : scene.rules->offices) {
        if (office.slot == 1)
            office.from_date = kStart;
    }

    SimulationConfig config;
    config.court_region = {active};
    Simulation sim(scene.world, std::move(config));
    install_court_systems(sim, scene.rules, {}, {}, CourtPetitions::Manual);
    (void)sim.tick();
    const auto& world = sim.world();
    REQUIRE(world.find_court_vacancy(previous) != nullptr);
    CHECK(*world.find_court_vacancy(previous) == retained);
    CHECK(world.court_vacancy_at(kVoivode, outside.value()) == nullptr);
    CHECK(world.court_vacancy_at(kVoivode, active.value()) != nullptr);
    CHECK(world.court_vacancy_at(1, 0) != nullptr);
    CHECK(world.court_vacancy_at(1, 1) != nullptr);
    CHECK(new_court_vacancies(world, *scene.rules, std::array{active}).empty());
    const auto unrestricted = new_court_vacancies(world, *scene.rules);
    REQUIRE(unrestricted.size() == 1);
    CHECK(std::get<cmd::OpenVacancy>(unrestricted.front().payload).locus == outside.value());
}

TEST_CASE("court vacancy: appointment consumes petitions and preserves the exact score terms in the ring") {
    Court court;
    const auto vacancy = court.vacancy();
    const auto submitted_first = court.petition(vacancy, kFirst, court.first);
    const auto submitted_second = court.petition(vacancy, kSecond, court.second);
    const auto favor_before = court.world.court_favor_x100(kFirst);

    auto due = court.world;
    (void)due.advance_day();
    const auto* pending = due.find_court_vacancy(vacancy);
    REQUIRE(pending != nullptr);
    const auto expected =
        court::appointment_decision(due, *court.rules, *pending, court_emperor(due, nullptr));
    REQUIRE(expected.has_value());
    REQUIRE(expected->contenders.size() == 2);
    REQUIRE(expected->contenders[0].candidate == court.first);
    REQUIRE(expected->contenders[1].candidate == court.second);

    auto first = court.simulation();
    auto second = court.simulation();
    const auto date = first.tick().date;
    CHECK(second.tick().date == date);
    CHECK(first.world().compute_hash() == second.world().compute_hash());
    CHECK(std::ranges::equal(first.command_log().entries(), second.command_log().entries()));
    CHECK(first.world().court().decisions == second.world().court().decisions);

    const auto& settled = first.world();
    REQUIRE(settled.court().decisions.size() == 1);
    const auto& decision = settled.court().decisions.front();
    CHECK(decision.decided == date);
    CHECK(decision.vacancy == vacancy);
    CHECK(decision.result == court::DecisionResult::Appointed);
    REQUIRE(decision.n == expected->contenders.size());
    CHECK(decision.contenders[0].petition == submitted_first);
    CHECK(decision.contenders[1].petition == submitted_second);
    for (std::size_t index = 0; index < decision.n; ++index) {
        const auto& contender = decision.contenders[index];
        CHECK(contender == expected->contenders[index]);
        const auto breakdown = court::office_score_breakdown(contender);
        CHECK(breakdown.is_consistent());
        CHECK(breakdown.root().code == 14000);
        for (std::size_t term = 0; term < contender.terms.size(); ++term) {
            const auto node = breakdown.find(static_cast<std::uint16_t>(14001 + term));
            REQUIRE(node != economy::kNoNode);
            CHECK(breakdown.node(node).value ==
                  static_cast<std::int64_t>(contender.terms[term]) * Fixed32::one_raw);
        }
    }

    const auto* office = settled.court_office_at(kVoivode, 0);
    REQUIRE(office != nullptr);
    CHECK(office->holder == court.first);
    CHECK(settled.economy().provinces.administrator[0] == court.first);
    CHECK(office->appointer == kCrown);
    CHECK((office->flags & court::kOfficeBySystem) != 0);
    CHECK(validate(settled,
                   {kCrown, cmd::DismissOffice{office->id, cmd::OfficeDismissReason::Sovereign, 0}},
                   CommandContent{.court = court.rules.get()})
              .has_value());
    CHECK(settled.find_court_vacancy(vacancy) == nullptr);
    CHECK(settled.court().petitions.empty());
    CHECK(settled.get_opinion(court.first, court.emperor) ==
          Fixed32::from_int(court.rules->balance.grant_opinion));
    CHECK(settled.get_opinion(court.second, court.emperor) ==
          Fixed32::from_int(-court.rules->balance.reject_opinion));
    CHECK(settled.court_favor_x100(kFirst) == favor_before + court.rules->balance.favor_on_grant_x100);
}

TEST_CASE(
    "court petition COURT-A1: a pending voivode petition survives save and replay through appointment") {
    Court court;
    pat::test::start_game(court.world, kSecond);
    // Both relatives qualify under the ordinary voivode rules. The player starts fifteen ability
    // points behind, so neither the gift nor the paid influence alone beats the earlier candidate.
    court.world.set_character_skill(court.second, Skill::Stewardship, Fixed32::from_int(16));
    court.world.set_character_skill(court.second, Skill::Martial, Fixed32::from_int(16));
    constexpr economy::Kopecks treasury = 100'000;
    constexpr economy::Kopecks gift = 10'000;
    constexpr std::uint16_t push = 3000;
    REQUIRE(court.world.set_initial_treasury(economy::AccountRef::of(kSecond), treasury));
    REQUIRE(court.world.add_influence(kSecond, push, InfluenceReason::Start) == push);
    const auto vacancy = court.vacancy();
    auto opening = *court.world.find_court_vacancy(vacancy);
    opening.decide_by = kStart + 3;
    REQUIRE(court.world.update_court_vacancy(opening));
    const auto rival_petition = court.petition(vacancy, kFirst, court.first);
    // "Хлопоты" spend influence; the retired service-credit flag stays clear.
    const cmd::PetitionForOffice offer{vacancy, court.second, gift, 0, push};
    const CommandContent content{.court = court.rules.get()};
    const auto preview = court::petition_preview(court.world, kSecond, offer, content);
    REQUIRE(preview.eligibility.empty());
    REQUIRE(preview.rank_among.size() == 2);
    REQUIRE(preview.rank == 1);
    const auto just_gift =
        court::petition_preview(court.world, kSecond, {vacancy, court.second, gift, 0, 0}, content);
    const auto just_push =
        court::petition_preview(court.world, kSecond, {vacancy, court.second, 0, 0, push}, content);
    CHECK(just_gift.rank == 2);
    CHECK(just_push.rank == 2);

    auto continuous = court.simulation();
    const auto player_petition = continuous.world().court().meta.next_petition_id;
    REQUIRE(continuous.submit({kSecond, offer}));
    const auto& submitted = continuous.tick();
    REQUIRE(submitted.external_commands.applied == 1);
    REQUIRE(submitted.external_commands.rejected == 0);
    REQUIRE(submitted.internal_commands.rejected == 0);
    REQUIRE(continuous.world().today() < opening.decide_by);
    REQUIRE(continuous.world().court().petitions.size() == 2);
    REQUIRE(continuous.world().find_court_petition(player_petition) != nullptr);
    REQUIRE(continuous.world().court().decisions.empty());
    CHECK(continuous.world().treasury(economy::AccountRef::of(kSecond)) == treasury - gift);
    CHECK(continuous.world().influence_x100(kSecond) == 0);
    const auto log_prefix = continuous.command_log().size();

    auto saved = deserialize_save(serialize_save(continuous.world(), continuous.pending_internal()));
    REQUIRE(saved.has_value());
    auto resumed = court.simulation();
    resumed.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
    CHECK(resumed.world().compute_hash() == continuous.world().compute_hash());
    CHECK(std::ranges::equal(resumed.pending_internal(), continuous.pending_internal()));
    // Replay supplies only recorded external input. The restored court must produce its own
    // appointment and opinion followups; no precomputed decision is injected after the save.
    for (int day = 0; day < 2; ++day) {
        REQUIRE(continuous.tick().internal_commands.rejected == 0);
        CHECK(pat::test::replay_saved_day(resumed, continuous.command_log()) == 0);
        CHECK(resumed.last_report().internal_commands.rejected == 0);
        CHECK(resumed.world().compute_hash() == continuous.world().compute_hash());
        CHECK(std::ranges::equal(resumed.pending_internal(), continuous.pending_internal()));
        CHECK(resumed.world().rng().save() == continuous.world().rng().save());
    }
    CHECK(std::ranges::equal(resumed.command_log().entries(),
                             continuous.command_log().entries().subspan(log_prefix)));
    const auto& settled = resumed.world();
    REQUIRE(settled.court().decisions.size() == 1);
    const auto& decision = settled.court().decisions.front();
    REQUIRE(decision.result == court::DecisionResult::Appointed);
    REQUIRE(decision.n == 2);
    CHECK(decision.decided == opening.decide_by);
    CHECK(decision.contenders[0].candidate == court.second);
    CHECK(decision.contenders[0].petition == player_petition);
    CHECK(decision.contenders[1].petition == rival_petition);
    CHECK(decision.contenders[0].terms[0] < decision.contenders[1].terms[0]);
    CHECK(decision.contenders[0].terms[5] == gift / court.rules->balance.gift_unit_kop);
    CHECK(decision.contenders[0].terms[6] == push / InfluenceRules::defaults().petition_x100_per_utility);
    CHECK(court::office_score_breakdown(decision.contenders[0]) == preview.utility);
    REQUIRE(settled.court_office_at(kVoivode, 0) != nullptr);
    CHECK(settled.court_office_at(kVoivode, 0)->holder == court.second);
    CHECK(settled.find_court_vacancy(vacancy) == nullptr);
    CHECK(settled.court().petitions.empty());
    CHECK(settled.get_opinion(court.first, court.emperor) ==
          Fixed32::from_int(-court.rules->balance.reject_opinion));
    CHECK(settled.treasury(economy::AccountRef::of(kSecond)) == treasury - gift);
    CHECK(settled.influence_x100(kSecond) == 0);
}

TEST_CASE("court vacancy: an early scenario petition waits for the opening date") {
    Court court;
    const auto vacancy = court.vacancy();
    const auto petition = court.petition(vacancy, kFirst, court.first);
    for (auto& office : court.rules->offices)
        if (office.slot == kVoivode)
            office.from_date = court.world.today() + 2;
    auto sim = court.simulation();
    CHECK(sim.tick().internal_commands.rejected == 0);
    CHECK(sim.world().find_court_vacancy(vacancy) != nullptr);
    CHECK(sim.world().find_court_petition(petition) != nullptr);
    CHECK(sim.world().court().decisions.empty());
    CHECK(sim.tick().internal_commands.rejected == 0);
    REQUIRE(sim.world().court().decisions.size() == 1);
    CHECK(sim.world().court().decisions.front().contenders.front().petition == petition);
    REQUIRE(sim.world().court_office_at(kVoivode, 0) != nullptr);
    CHECK(sim.world().court_office_at(kVoivode, 0)->holder == court.first);
}

TEST_CASE("court vacancy: a lost or expired seat releases its petitions before the due decision") {
    Court court;
    const auto vacancy = court.vacancy();
    const auto petition = court.petition(vacancy, kFirst, court.first);
    SUBCASE("crown land passes to the house") {
        court.world.set_province_owner(ProvinceId(0), kFirst);
    }
    SUBCASE("the office expires") {
        for (auto& office : court.rules->offices)
            if (office.slot == kVoivode)
                office.to_date = court.world.today();
    }
    auto sim = court.simulation();
    const auto& tick = sim.tick();
    CHECK(tick.internal_commands.rejected == 0);
    CHECK(sim.world().court().vacancies.empty());
    CHECK(sim.world().court().petitions.empty());
    CHECK(std::ranges::count_if(sim.command_log().entries(), [&](const LoggedCommand& entry) {
              const auto* order = std::get_if<cmd::WithdrawPetition>(&entry.command.payload);
              return entry.source == CommandSource::Internal && order && order->petition == petition &&
                     order->reason == cmd::WithdrawPetition::kVacancyClosed;
          }) == 1);
    CHECK(sim.world().court().decisions.empty());
    CHECK(check_court_invariants(sim.world(), *court.rules).empty());
}

TEST_CASE("court vacancy: an existing regional vacancy reserves its own seat in the type limit") {
    Court court;
    for (auto& office : court.rules->offices)
        if (office.slot == kVoivode)
            office.seats.max = 1;
    const auto province = court.province();
    court.vacancy();
    rejected(court.world,
             *court.rules,
             {kCrown, cmd::AssignOffice{kVoivode, province.value(), court.first, 0, {}}},
             CommandSource::External);
    CHECK(validate(court.world,
                   {kCrown, cmd::AssignOffice{kVoivode, 0, court.first, 0, {}}},
                   CommandContent{.court = court.rules.get()})
              .has_value());
    auto sim = court.simulation();
    (void)sim.tick();
    REQUIRE(sim.world().court().offices.size() == 1);
    CHECK(sim.world().court_office_at(kVoivode, 0) != nullptr);
    CHECK(sim.world().court().vacancies.empty());
}

TEST_CASE("court vacancy: low utility postpones once and then appoints on the new due date") {
    Court court;
    court.rules->balance.min_utility = 1000;
    court.rules->balance.max_postponements = 1;
    const auto vacancy = court.vacancy();
    auto sim = court.simulation();

    const auto first_date = sim.tick().date;
    auto& first = sim.world().court().decisions;
    REQUIRE(first.size() == 1);
    CHECK(first.front().result == court::DecisionResult::Postponed);
    CHECK(first.front().n > 0);
    const auto* delayed = sim.world().find_court_vacancy(vacancy);
    REQUIRE(delayed != nullptr);
    CHECK(delayed->postponed == 1);
    CHECK(delayed->decide_by == first_date + 1);
    CHECK(sim.world().court_office_at(kVoivode, 0) == nullptr);

    const auto second_date = sim.tick().date;
    REQUIRE(sim.world().court().decisions.size() == 2);
    const auto& second = sim.world().court().decisions.back();
    CHECK(second.decided == second_date);
    CHECK(second.result == court::DecisionResult::Appointed);
    CHECK(second.contenders.front().candidate == court.first);
    CHECK(sim.world().find_court_vacancy(vacancy) == nullptr);
}

TEST_CASE("court vacancy: no candidate retains the vacancy until a qualified adult reaches office age") {
    Court court(Date::from_ymd(1678, 5, 3), Date::from_ymd(1690, 1, 1));
    const auto vacancy = court.vacancy();
    auto sim = court.simulation();

    const auto first_date = sim.tick().date;
    REQUIRE(sim.world().court().decisions.size() == 1);
    CHECK(sim.world().court().decisions.front().result == court::DecisionResult::NoCandidate);
    CHECK(sim.world().court().decisions.front().n == 0);
    const auto* retry = sim.world().find_court_vacancy(vacancy);
    REQUIRE(retry != nullptr);
    CHECK(retry->decide_by == first_date + 1);
    CHECK(sim.world().court_office_at(kVoivode, 0) == nullptr);

    (void)sim.tick();
    REQUIRE(sim.world().court().decisions.size() == 2);
    CHECK(sim.world().court().decisions.back().result == court::DecisionResult::Appointed);
    const auto* office = sim.world().court_office_at(kVoivode, 0);
    REQUIRE(office != nullptr);
    CHECK(office->holder == court.first);
}

TEST_CASE("court vacancy: private commands reject external callers and forged decisions") {
    Court court;
    const auto second_province = court.province();
    const auto id = court.vacancy();
    const auto* open = court.world.find_court_vacancy(id);
    REQUIRE(open != nullptr);
    const auto canonical = court::appointment_decision(court.world, *court.rules, *open, court.emperor);
    REQUIRE(canonical.has_value());
    rejected(court.world, *court.rules, {{}, *canonical}, CommandSource::Internal);

    (void)court.world.advance_day();
    rejected(court.world,
             *court.rules,
             {{}, cmd::OpenVacancy{kVoivode, second_province.value(), court::VacancyReason::NewSeat, {}}},
             CommandSource::External);
    rejected(court.world, *court.rules, {{}, *canonical}, CommandSource::External);
    auto forged = *canonical;
    REQUIRE_FALSE(forged.contenders.empty());
    ++forged.contenders.front().score;
    ++forged.contenders.front().terms.front();
    rejected(court.world, *court.rules, {{}, forged}, CommandSource::Internal);
}

TEST_CASE("court vacancy: same-day seats use vacancy ID order and never appoint the same person twice") {
    Court court;
    const auto second_province = court.province();
    const auto first_id = court.vacancy(second_province.value());
    const auto second_id = court.vacancy(0);
    auto sim = court.simulation();
    const auto date = sim.tick().date;

    const auto& ring = sim.world().court().decisions;
    REQUIRE(ring.size() == 2);
    CHECK(ring[0].vacancy == first_id);
    CHECK(ring[1].vacancy == second_id);
    CHECK(ring[0].decided == date);
    CHECK(ring[1].decided == date);
    CHECK(ring[0].result == court::DecisionResult::Appointed);
    CHECK(ring[1].result == court::DecisionResult::Appointed);
    const auto* first = sim.world().court_office_at(kVoivode, second_province.value());
    const auto* second = sim.world().court_office_at(kVoivode, 0);
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    CHECK(first->holder == court.first);
    CHECK(second->holder == court.second);
    // The second winner had no petition for the first seat, so losing it carries no opinion penalty.
    CHECK(sim.world().get_opinion(court.second, court.emperor) ==
          Fixed32::from_int(court.rules->balance.grant_opinion));
    CHECK(sim.world().court().vacancies.empty());
}

TEST_CASE("court AI: one valid order per monthly slot reaches the next command boundary") {
    Court scene;
    scene.province();
    scene.rules->balance.ai_min_utility = 0;
    auto sim = scene.simulation(CourtPetitions::Monthly);
    (void)sim.tick();  // May 2 opens both seats and only house 1 has a turn.
    REQUIRE(sim.world().court().vacancies.size() == 2);
    const auto first_seat = sim.world().court().vacancies.front().id;
    const auto check_pending = [&](DynastyId actor) {
        std::size_t count = 0;
        for (const auto& order : sim.pending_internal()) {
            if (const auto* bid = std::get_if<cmd::PetitionForOffice>(&order.payload)) {
                ++count;
                CHECK(order.actor == actor);
                CHECK(bid->vacancy == first_seat);
                CHECK(
                    validate(sim.world(), order, sim.installed_rules(), CommandSource::Internal).has_value());
            }
        }
        CHECK(count == 1);
    };
    check_pending(kFirst);
    CHECK(sim.world().court().petitions.empty());
    (void)sim.tick();
    check_pending(kSecond);
    REQUIRE(sim.world().court().petitions.size() == 1);
    CHECK(sim.world().court().petitions.front().petitioner == kFirst);
    (void)sim.tick();
    CHECK(std::ranges::count_if(sim.command_log().entries(), [](const LoggedCommand& entry) {
              return entry.accepted() && entry.source == CommandSource::Internal &&
                     std::holds_alternative<cmd::PetitionForOffice>(entry.command.payload);
          }) == 2);
    CHECK(sim.world().find_court_vacancy(first_seat) == nullptr);
}

TEST_CASE("court AI: a duplicate bid or lost seat does not exclude other seats of the same type") {
    Court scene;
    scene.rules->balance.ai_min_utility = 0;
    const auto province = scene.province();
    const auto first = scene.vacancy(province.value());
    const auto second = scene.vacancy();
    SUBCASE("the same house already bid for the first seat") {
        (void)scene.petition(first, kFirst, scene.first);
    }
    SUBCASE("the first seat is no longer a crown province") {
        REQUIRE(scene.world.set_province_owner_kind(province, economy::OwnerKind::Unowned));
    }
    const CommandContent content{.court = scene.rules.get()};
    const auto decision = court::plan_office_petition(scene.world, kFirst, content);
    REQUIRE(decision.has_value());
    CHECK(decision->vacancy == second);
    CHECK(decision->candidate == scene.first);
}

TEST_CASE("court AI: first seat by id, best eligible skill then candidate id, never an expired seat") {
    Court scene;
    scene.rules->balance.ai_min_utility = 0;
    const auto first = scene.vacancy(scene.province().value());
    const auto second = scene.vacancy();
    const auto birth = Date::from_ymd(1671, 1, 1);
    const auto best = scene.person(kFirst, birth, 20);
    (void)scene.person(kFirst, birth, 20);
    (void)scene.person(kFirst, Date::from_ymd(1698, 1, 1), 20);
    const CommandContent content{.court = scene.rules.get()};
    const auto decision = court::plan_office_petition(scene.world, kFirst, content);
    REQUIRE(decision.has_value());
    CHECK(decision->vacancy == first);
    CHECK(decision->candidate == best);
    auto expired = *scene.world.find_court_vacancy(first);
    expired.decide_by = kStart;
    REQUIRE(scene.world.update_court_vacancy(expired));
    const auto next = court::plan_office_petition(scene.world, kFirst, content);
    REQUIRE(next.has_value());
    CHECK(next->vacancy == second);
    (void)scene.world.advance_day();
    CHECK_FALSE(court::plan_office_petition(scene.world, kFirst, content).has_value());
}
