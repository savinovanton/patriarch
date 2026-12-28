#include "pat/sim/court/ai.hpp"
#include "pat/sim/court/appointment.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/invariants.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <variant>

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

    Simulation simulation() const {
        Simulation sim(world);
        install_court_systems(sim, rules);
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
    auto sim = scene.simulation();
    sim.add_system(court::make_petition_ai_system());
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
