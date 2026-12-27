#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/parties.hpp"
#include "pat/sim/court/party_weight.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/succession_rules.hpp"

#include <doctest/doctest.h>

#include <array>
#include <memory>
#include <variant>

namespace {
using namespace pat::sim;
using namespace pat::sim::court;
using pat::core::Fixed32;

constexpr auto kStart = Date::from_ymd(1703, 4, 30);
constexpr DynastyId kCrown{0}, kA{1}, kB{2}, kC{3}, kD{4};

struct CourtScene {
    World world{kStart, 395};
    CourtRules rules = CourtRules::defaults();
    std::array<CharacterId, 5> heads{};

    CourtScene() {
        REQUIRE(world.enable_dynasty_mode());
        for (const auto house : {kCrown, kA, kB, kC, kD}) {
            REQUIRE(world.create_dynasty(pat::core::StringId(house.value() + 1U)) == house);
            CharacterInit person;
            person.dynasty = house;
            person.birth_date = Date::from_ymd(1663, 1, 1);
            const auto head = world.create_character(person);
            REQUIRE(world.set_dynasty_head(house, head));
            heads[house.index()] = head;
        }
    }

    void assign(DynastyId house, Party party) { apply_party_command(world, {house, party}); }

    void opinion(DynastyId from, DynastyId to, int value) {
        REQUIRE(world.add_opinion(heads[from.index()], heads[to.index()], Fixed32::from_int(value), 401));
    }

    PartyStandings standings() const { return party_standing(world, rules, heads[kCrown.index()]); }
};
}  // namespace

TEST_CASE("court parties: membership, data weights, deterministic rounding and empty parties") {
    CourtScene s;
    CHECK(s.standings().find(Party::None) == nullptr);
    for (const auto& row : s.standings().rows) {
        CHECK(row.share_percent == 0);
        CHECK(row.share_pm == 0);
        CHECK(row.cohesion_pm == 500);
    }
    s.assign(kA, Party::OldNobility);
    s.assign(kB, Party::NewService);
    s.assign(kC, Party::Church);
    auto table = s.standings();
    CHECK(table.rows[0].share_percent == 34);
    CHECK(table.rows[1].share_percent == 33);
    CHECK(table.rows[2].share_percent == 33);
    CHECK(table.rows[0].share_pm == 333);

    s.rules.balance.party_base_weight = 90;
    s.rules.balance.party_honor_cap = 400;
    s.rules.balance.party_honor_div = 4;
    s.world.add_honor(kA, 1000);
    s.world.add_honor(kB, -100);
    s.assign(kB, Party::OldNobility);
    table = s.standings();
    CHECK(table.rows[0].houses == 2);
    CHECK(table.rows[0].strength == 280);
    CHECK(table.rows[1].strength == 0);
    CHECK(table.rows[2].strength == 90);
    CHECK(table.rows[0].share_pm == 756);
    CHECK(table.rows[0].share_percent == 76);
    CHECK(table.rows[2].share_percent == 24);
    REQUIRE(s.world.die(s.heads[kA.index()], CauseOfDeath::Illness));
    CHECK(s.standings().rows[0].strength == 90);
    CHECK(party_of(s.world, kA) == Party::None);
}

TEST_CASE(
    "court parties: directed cohesion, active office balance and petition patronage agree with breakdown") {
    CourtScene s;
    s.assign(kA, Party::OldNobility);
    s.assign(kB, Party::OldNobility);
    s.assign(kC, Party::NewService);
    s.opinion(kA, kB, 60);
    s.opinion(kB, kA, 20);
    Office seat;
    seat.type = 12;  // duma_boyar
    seat.holder = s.heads[kA.index()];
    seat.since = kStart;
    REQUIRE(s.world.add_court_office(seat));
    auto table = s.standings();
    CHECK(table.rows[0].cohesion_pm == 700);
    CHECK(table.rows[0].office_share_pm == 1000);
    CHECK(table.rows[1].office_share_pm == 0);
    const auto terms = party_utility(s.world, s.rules, table, kC, kA, kPetitionParty);
    CHECK(terms.is_consistent());
    CHECK(terms.node(1).code == 14005);
    CHECK(terms.node(1).value == Fixed32::from_int(15).raw());
    CHECK(terms.node(2).code == 14008);
    CHECK(terms.node(2).value == Fixed32::from_int(7).raw());
    CHECK(terms.total() == Fixed32::from_int(22).raw());
    CHECK(party_utility(s.world, s.rules, table, kB, {}, 0).total() == Fixed32::from_int(-15).raw());
    CHECK(party_utility(s.world, s.rules, table, kD, kD, kPetitionParty).total() == 0);
    s.rules.balance.cohesion_pair_cap = 1;
    CHECK(s.standings().rows[0].cohesion_pm == 800);
    CHECK(party_support_denial(s.world, s.rules, kD) == CourtDenial::NoParty);
    CHECK(party_support_denial(s.world, s.rules, kA) == CourtDenial::None);
    auto row = *s.world.court_favor_row(kA);
    row.party_support_on = kStart - 364;
    REQUIRE(s.world.set_court_favor(row));
    CHECK(party_support_denial(s.world, s.rules, kA) == CourtDenial::PartySupportCooldown);
    row.party_support_on = kStart - 365;
    REQUIRE(s.world.set_court_favor(row));
    CHECK(party_support_denial(s.world, s.rules, kA) == CourtDenial::None);
}

TEST_CASE("court parties: loyalty uses exact opinion and weight thresholds") {
    const auto balance = crisis::CrisisRules::defaults().balance;
    PartyStanding row;
    row.heads = 2;
    row.share_pm = 250;
    row.opinion_sum_raw = Fixed32::from_int(-40).raw();
    CHECK(row.loyalty_term_x100(balance) == -300);
    ++row.opinion_sum_raw;
    CHECK(row.loyalty_term_x100(balance) == 0);
    row.opinion_sum_raw = Fixed32::from_int(40).raw();
    CHECK(row.loyalty_term_x100(balance) == 300);
    --row.opinion_sum_raw;
    CHECK(row.loyalty_term_x100(balance) == 0);

    row.opinion_sum_raw = 0;
    CHECK(row.loyalty_term_x100(balance) == 0);
    row.opinion_sum_raw = Fixed32::from_int(40).raw();
    row.share_pm = 249;
    row.share_percent = 25;
    CHECK(row.loyalty_term_x100(balance) == 0);
    row.share_pm = 250;
    row.heads = 0;
    row.opinion_sum_raw = 0;
    CHECK(row.loyalty_term_x100(balance) == 0);
}

TEST_CASE("court parties: loyalty and opposition honor configured thresholds") {
    auto balance = crisis::CrisisRules::defaults().balance;
    balance.phases_p1_opposition_share = 30;
    balance.phases_p1_opposition_opinion = 10;
    balance.stance_party_cap = 5;

    PartyStandings table;
    auto& row = table.rows[0];
    row.heads = 2;
    row.share_pm = 300;
    row.opinion_sum_raw = Fixed32::from_int(-20).raw();
    CHECK(row.loyalty_term_x100(balance) == -500);
    row.opinion_sum_raw = Fixed32::from_int(20).raw();
    CHECK(row.loyalty_term_x100(balance) == 500);
    CHECK(table.opposition_share_pm(balance) == 300);
    ++row.opinion_sum_raw;
    CHECK(table.opposition_share_pm(balance) == 0);
    row.share_pm = 299;
    CHECK(row.loyalty_term_x100(balance) == 0);
}

TEST_CASE("court parties: monthly crisis reads opposition at both configured thresholds") {
    CourtScene s;
    s.assign(kA, Party::OldNobility);
    s.assign(kB, Party::NewService);
    s.assign(kC, Party::NewService);
    s.assign(kD, Party::Church);
    s.opinion(kA, kCrown, -20);
    s.opinion(kB, kCrown, -38);
    const auto rules = std::make_shared<crisis::CrisisRules>(crisis::CrisisRules::defaults());
    const auto table = s.standings();
    CHECK(table.opposition_share_pm(rules->balance) == 250);
    auto changed = rules->balance;
    changed.phases_p1_opposition_share = 26;
    CHECK(table.opposition_share_pm(changed) == 0);
    changed.phases_p1_opposition_opinion = -19;
    CHECK(table.opposition_share_pm(changed) == 500);
    crisis::Realm realm;
    realm.enabled = 1;
    realm.emperor = s.heads[0];
    realm.line_house = realm.throne_house = kCrown;
    realm.reign_start = kStart;
    realm.stability_x100 = 5000;
    REQUIRE(s.world.set_crisis_realm(realm));
    Simulation sim(s.world);
    sim.set_court_content(std::make_shared<const CourtRules>(s.rules));
    crisis::install_monthly_system(sim,
                                   rules,
                                   std::make_shared<economy::EconomyRules>(economy::EconomyRules::defaults()),
                                   std::make_shared<SuccessionRules>(SuccessionRules::defaults()));
    REQUIRE(sim.tick().events.new_month);
    REQUIRE(sim.pending_internal().size() == 2);
    const auto* monthly = std::get_if<cmd::SetRealmState>(&sim.pending_internal().front().payload);
    REQUIRE(monthly != nullptr);
    // 30 points base minus 80 * 25%, weighted by 130 per mille.
    CHECK(monthly->target_x100[static_cast<std::size_t>(crisis::Component::Court)] == 130);
}
