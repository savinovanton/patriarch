#include "court.hpp"

#include "pat/core/fixed.hpp"
#include "pat/sim/court/portfolio.hpp"
#include "pat/sim/influence.hpp"

#include <doctest/doctest.h>

#include <cstddef>

#include "../save_corruption_fixture.hpp"
#include "../world_fixture.hpp"

namespace pat::test::court_fixture {

using namespace sim;
using namespace sim::court;
using core::Fixed32;
using core::StringId;

Date today() {
    return Date::from_ymd(1703, 5, 20);
}

World make_plain_world() {
    World world(today(), 383);
    REQUIRE(world.enable_dynasty_mode());
    for (std::uint32_t i = 0; i < 3; ++i) {
        REQUIRE(world.create_dynasty(StringId(100 + i)) == DynastyId(i));
        REQUIRE(world.create_province(StringId(200 + i), DynastyId(i), Fixed32::from_int(100)) ==
                ProvinceId(i));
    }
    return world;
}

CharacterId person(World& world, std::uint32_t house) {
    CharacterInit init;
    init.dynasty = DynastyId(house);
    init.sex = Sex::Male;
    init.birth_date = Date::from_ymd(1670, 1, 1);
    const CharacterId id = world.create_character(init);
    REQUIRE(id.valid());
    return id;
}

Office office(CharacterId holder, OfficeTypeId type, std::uint32_t locus) {
    Office row;
    row.type = type;
    row.locus = locus;
    row.holder = holder;
    row.since = today() - 100;
    return row;
}

Contender contender(CharacterId candidate, std::uint32_t house, std::int32_t base, PetitionId petition) {
    Contender row;
    row.candidate = candidate;
    row.dynasty = DynastyId(house);
    for (std::size_t i = 0; i < row.terms.size(); ++i) {
        row.terms[i] = base - static_cast<std::int32_t>(3 * i);
        row.score += row.terms[i];
    }
    row.petition = petition;
    return row;
}

/// Every table non-empty, in the middle of petitions, vacancies and servants: two offices (one a province
/// seat, one appointed by the system), a disgrace, two vacancies, two decisions, a petition with a gift,
/// three servants, two favor rows with a party, portfolios in the three states, two orders, a market
/// seed and the influence balances with their log.
Fixture make_court_world() {
    Fixture f{make_plain_world(), {}};
    World& w = f.world;
    for (std::uint32_t i = 0; i < f.people.size(); ++i) {
        f.people[i] = person(w, i % 3);
    }
    const auto [a, b, c, d] = f.people;

    Office first = office(a, 1, 0);
    first.appointer = DynastyId(0);
    first.patron = b;
    first.flags = kOfficeExceptional;
    REQUIRE(w.add_court_office(first));
    Office regional = office(b, 7, 2);
    regional.flags = kOfficeBySystem | kOfficeProvinceSeat;
    REQUIRE(w.add_court_office(regional));
    REQUIRE(w.set_court_disgrace({c, today() + 400, DisgraceReason::Investigation}));

    Vacancy open;
    open.type = 4;
    open.locus = 1;
    open.opened = today() - 10;
    open.decide_by = today() + 50;
    open.reason = VacancyReason::HolderDied;
    open.previous_holder = c;
    open.postponed = 2;
    const auto vacancy = w.add_court_vacancy(open);
    REQUIRE(vacancy);
    open.type = 5;
    open.reason = VacancyReason::NewSeat;
    open.previous_holder = CharacterId{};
    open.postponed = 0;
    REQUIRE(w.add_court_vacancy(open));

    Petition petition;
    petition.vacancy = *vacancy;
    petition.petitioner = DynastyId(0);
    petition.candidate = d;
    petition.submitted = today() - 3;
    petition.gift_kop = 125'000;
    petition.flags = kPetitionService | kPetitionParty;
    const auto petition_id = w.add_court_petition(petition);
    REQUIRE(petition_id);

    Decision decided;
    decided.vacancy = 900;
    decided.type = 3;
    decided.locus = 0;
    decided.decided = today() - 40;
    decided.result = DecisionResult::Appointed;
    decided.n = 2;
    decided.contenders[0] = contender(a, 0, 20, 0);
    decided.contenders[1] = contender(b, 1, -4, *petition_id);
    REQUIRE(w.append_court_decision(decided));
    Decision none;
    none.vacancy = 901;
    none.type = 6;
    none.decided = today() - 20;
    none.result = DecisionResult::NoCandidate;
    REQUIRE(w.append_court_decision(none));

    for (std::uint32_t i = 0; i < 3; ++i) {
        Servant servant;
        servant.dynasty = DynastyId(i % 2);
        servant.name = StringId(500 + i);
        servant.birth_year = static_cast<std::uint16_t>(1680 + i);
        servant.hired_month = static_cast<std::uint16_t>(1236 + i);
        servant.role = static_cast<ServantRole>(1 + i);
        servant.sex = static_cast<std::uint8_t>(i % 2);
        servant.skill = static_cast<std::uint8_t>(5 + i);
        servant.loyalty = static_cast<std::uint8_t>(40 + 20 * i);
        servant.wage_kop = static_cast<std::uint16_t>(250 + i);
        servant.arrears = static_cast<std::uint8_t>(i);
        servant.portrait = static_cast<std::uint8_t>(9 + i);
        REQUIRE(w.add_court_servant(servant));
    }
    REQUIRE(w.set_court_market(1240, 0xC0FFEE1234ULL));

    Favor favor;
    favor.dynasty = DynastyId(1);
    favor.favor_x100 = 6200;
    favor.services = 2;
    favor.party = Party::NewService;
    favor.party_support_on = today() - 5;
    favor.gift_month = 1240;
    favor.gift_points_x100 = 300;
    favor.pressure_band = 1;
    REQUIRE(w.set_court_favor(favor));
    favor.dynasty = DynastyId(2);
    favor.favor_x100 = 1500;
    favor.services = 0;
    favor.party = Party::Church;
    favor.party_support_on = kNoDate;
    favor.gift_month = -1;
    favor.gift_points_x100 = 0;
    favor.pressure_band = 3;
    REQUIRE(w.set_court_favor(favor));

    Portfolio active;
    active.type = 11;
    active.course = 2;
    active.course_since = today() - 60;
    active.controller = DynastyId(0);
    active.set_by = DynastyId(0);  // the target stays "none": an invalid DynastyId, not 0
    active.order_ready = {today() + 10, kNoDate, today() + 30, kNoDate};
    REQUIRE(w.set_court_portfolio(active));
    Portfolio inertia = active;
    inertia.type = 4;
    inertia.locus = 1;
    inertia.state = PortfolioState::Inertia;
    inertia.next_step = today() + 90;
    inertia.set_by = DynastyId{};
    inertia.flags = kPortfolioBySystem;
    REQUIRE(w.set_court_portfolio(inertia));
    Portfolio rollback = active;
    rollback.type = 12;
    rollback.course = 5;
    rollback.controller = DynastyId(1);
    rollback.target = DynastyId(0);
    rollback.state = PortfolioState::Rollback;
    rollback.next_step = today() + 15;
    rollback.flags = kPortfolioHostile;
    REQUIRE(w.set_court_portfolio(rollback));

    PortfolioOrder order;
    order.type = 11;
    order.order = 1;
    order.issuer = DynastyId(0);
    order.holder = a;
    order.date = today() - 2;
    order.target = 2;
    order.cost_kop = 1'500'000;
    order.cost_favor_x100 = 250;
    order.power_permille = 700;
    order.execution_permille = 900;
    order.noise_x100 = 35;
    REQUIRE(w.append_court_order(order));
    order.order = 3;
    order.holder = CharacterId{};
    order.date = today();
    order.cost_favor_x100 = 0;
    REQUIRE(w.append_court_order(order));

    REQUIRE(w.add_influence(DynastyId(0), 1200, InfluenceReason::Start));
    REQUIRE(w.add_influence(DynastyId(2), 30000, InfluenceReason::Scenario));
    REQUIRE(w.add_influence(DynastyId(0), -300, InfluenceReason::PetitionPush));
    REQUIRE(w.add_influence(DynastyId(0), 50, InfluenceReason::Monthly));  // not logged
    pat::test::require_valid(w);
    return f;
}

}  // namespace pat::test::court_fixture

pat::sim::World pat::test::court_save_world() {
    return court_fixture::make_court_world().world;
}
