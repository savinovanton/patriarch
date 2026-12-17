#include "pat/sim/command.hpp"
#include "pat/sim/crisis/throne.hpp"

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>

#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::crisis;
using pat::core::StringId;

namespace {

constexpr DynastyId kThroneHouse(0);
constexpr DynastyId kRivalHouse(1);
constexpr DynastyId kAllyHouse(2);

struct Fixture {
    World world{Date::from_ymd(1703, 5, 20), 1703};
    CrisisRules rules = CrisisRules::defaults();
    CharacterId emperor;

    Fixture() {
        REQUIRE(world.enable_dynasty_mode());
        REQUIRE(world.create_dynasty(StringId(100)) == kThroneHouse);
        REQUIRE(world.create_dynasty(StringId(101)) == kRivalHouse);
        REQUIRE(world.create_dynasty(StringId(102)) == kAllyHouse);
        emperor = person(kThroneHouse);
        Realm realm;
        realm.enabled = 1;
        realm.emperor = emperor;
        realm.throne_house = kThroneHouse;
        realm.line_house = kThroneHouse;
        realm.reign_start = world.today() - 365;
        realm.guard_control_x100 = 6000;
        REQUIRE(world.set_crisis_realm(realm));
    }

    CharacterId person(DynastyId house, int birth_year = 1660, CharacterId father = {}) {
        CharacterInit init;
        init.dynasty = house;
        init.sex = Sex::Male;
        init.birth_date = Date::from_ymd(birth_year, 1, 1);
        init.father = father;
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    void phase_one() {
        auto realm = world.crisis().realm;
        realm.phase = 1;
        realm.max_phase = 1;
        realm.phase_since = world.today();
        REQUIRE(world.set_crisis_realm(realm));
    }

    CommandContent content() const { return {.crisis = &rules}; }

    void execute(const Command& command) {
        REQUIRE(validate(world, command, content()).has_value());
        apply(world, command, content());
    }

    void reject(const Command& command, std::uint16_t code) const {
        const auto result = validate(world, command, content());
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code == code);
    }
};

}  // namespace

TEST_CASE("crisis claims: timing, ownership, limits and suspicion for an open claim") {
    Fixture f;
    const auto heir = f.person(kThroneHouse, 1696, f.emperor);
    const auto second = f.person(kThroneHouse, 1697, f.emperor);
    const auto unrelated = f.person(kThroneHouse);
    const Command press{kThroneHouse, cmd::PressClaim{heir}};
    f.reject(press, 30);

    f.phase_one();
    CHECK_FALSE(validate(f.world, {kRivalHouse, cmd::PressClaim{heir}}, f.content()).has_value());
    f.reject({kThroneHouse, cmd::PressClaim{unrelated}}, 27);
    f.reject({kThroneHouse, cmd::PressClaim{f.emperor}}, 13);
    f.reject({kThroneHouse, cmd::PressClaim{heir, ClaimBasis::Appointed}}, 33);
    f.reject({kThroneHouse, cmd::PressClaim{heir, ClaimBasis::Blood, kClaimBySystem}}, 33);

    f.rules.claims.basis_max_per_house = 1;
    f.execute(press);  // An underage heir can reign under regency.
    REQUIRE(f.world.find_crisis_claim(heir) != nullptr);
    CHECK(f.world.find_crisis_claim(heir)->basis == ClaimBasis::Blood);
    CHECK(f.world.crisis_suspicion_x100(kThroneHouse) == 2500);
    REQUIRE_FALSE(f.world.chronicle(kThroneHouse).empty());
    CHECK(f.world.chronicle(kThroneHouse).back().param == 4501);
    f.reject(press, 28);
    f.reject({kThroneHouse, cmd::PressClaim{second}}, 29);

    CHECK_FALSE(validate(f.world, {kRivalHouse, cmd::WithdrawClaim{heir}}, f.content()).has_value());
    f.execute({kThroneHouse, cmd::WithdrawClaim{heir}});
    CHECK(f.world.find_crisis_claim(heir) == nullptr);
    CHECK(f.world.chronicle(kThroneHouse).back().param == 4502);
    f.reject({kThroneHouse, cmd::WithdrawClaim{heir}}, 3);
    f.execute({kThroneHouse, cmd::PressClaim{second}});
    CHECK(f.world.crisis_suspicion_x100(kThroneHouse) == 5000);
    pat::test::require_valid(f.world);
}

TEST_CASE("crisis claims: backing before a force claim, replacement and withdrawal") {
    Fixture f;
    f.phase_one();
    const auto candidate = f.person(kRivalHouse);
    const auto ally = f.person(kAllyHouse);
    const Command press{kRivalHouse, cmd::PressClaim{candidate, ClaimBasis::Force}};
    const Command ally_support{kAllyHouse, cmd::SupportClaim{candidate}};
    const Command own_support{kRivalHouse, cmd::SupportClaim{candidate}};

    f.reject({kAllyHouse, cmd::SupportClaim{f.emperor}}, 13);
    f.reject(press, 27);
    f.execute(ally_support);
    CHECK(f.world.find_crisis_claim(candidate) == nullptr);
    f.reject(ally_support, 31);
    f.reject({kAllyHouse, cmd::SupportClaim{ally, 0}}, 32);
    f.execute(own_support);
    f.reject(press, 27);  // Two supporters alone do not supply guard pull.
    f.execute({kAllyHouse, cmd::SupportClaim{ally}});
    REQUIRE(f.world.find_crisis_claim_support(kAllyHouse) != nullptr);
    CHECK(f.world.find_crisis_claim_support(kAllyHouse)->claimant == ally);
    CHECK(f.world.crisis().support.size() == 2);
    f.execute({kAllyHouse, cmd::SupportClaim{ally, 0}});
    CHECK(f.world.find_crisis_claim_support(kAllyHouse) == nullptr);

    Plot plot;
    plot.organizer = kRivalHouse;
    plot.organizer_char = candidate;
    plot.candidate = candidate;
    plot.target = f.emperor;
    plot.created = f.world.today();
    const auto id = f.world.add_crisis_plot(plot);
    REQUIRE(id.has_value());
    const auto* member = f.world.find_crisis_plot_member(*id, candidate);
    REQUIRE(member != nullptr);
    auto organizer = *member;
    organizer.contrib[static_cast<std::size_t>(Contribution::Access)] = 25;
    REQUIRE(f.world.update_crisis_plot_member(organizer));
    f.reject(press, 27);  // Guard pull alone does not supply a second supporter.
    f.execute(ally_support);
    REQUIRE_FALSE(f.world.chronicle(kAllyHouse).empty());
    CHECK(f.world.chronicle(kAllyHouse).back().param == 4503);
    f.execute(press);

    f.execute({kRivalHouse, cmd::WithdrawClaim{candidate}});
    CHECK(f.world.find_crisis_claim(candidate) == nullptr);
    CHECK(f.world.crisis().support.empty());
    pat::test::require_valid(f.world);
}

TEST_CASE("crisis claims: illness allows a claim without creating suspicion") {
    Fixture f;
    auto realm = f.world.crisis().realm;
    realm.illness = Illness::Unwell;
    realm.illness_since = f.world.today();
    REQUIRE(f.world.set_crisis_realm(realm));
    const auto heir = f.person(kThroneHouse, 1680, f.emperor);
    const auto disowned = f.person(kThroneHouse, 1682, f.emperor);
    family::PersonStatus status;
    status.character = disowned;
    status.flags = family::kPersonDisowned;
    status.disowned_on = f.world.today();
    REQUIRE(f.world.set_family_status(status));

    f.reject({kThroneHouse, cmd::PressClaim{disowned}}, 12);
    f.reject({{}, cmd::PressClaim{heir, ClaimBasis::Blood, kClaimBySystem}}, 33);
    f.execute({kThroneHouse, cmd::PressClaim{heir}});
    CHECK(f.world.crisis().suspicion.empty());
}

TEST_CASE("crisis claims: death leaves obsolete support removable by the supporting house") {
    Fixture f;
    f.phase_one();
    const auto heir = f.person(kThroneHouse, 1680, f.emperor);
    f.person(kAllyHouse);
    f.execute({kThroneHouse, cmd::PressClaim{heir}});
    f.execute({kAllyHouse, cmd::SupportClaim{heir}});
    f.reject({kThroneHouse, cmd::WithdrawClaim{heir, 2}}, 33);
    CHECK_FALSE(validate(f.world, {{}, cmd::WithdrawClaim{heir, 2}}, f.content()).has_value());

    REQUIRE(f.world.die(heir, CauseOfDeath::Illness));
    f.execute({{}, cmd::WithdrawClaim{heir, 2}});
    CHECK(f.world.find_crisis_claim(heir) == nullptr);
    REQUIRE(f.world.find_crisis_claim_support(kAllyHouse) != nullptr);
    f.execute({kAllyHouse, cmd::SupportClaim{heir, 0}});
    CHECK(f.world.find_crisis_claim_support(kAllyHouse) == nullptr);
    pat::test::require_valid(f.world);
}