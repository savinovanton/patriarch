#include "family.hpp"

#include "pat/core/fixed.hpp"
#include "pat/sim/family/tables.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>

#include "../save_corruption_fixture.hpp"
#include "../world_fixture.hpp"

using namespace pat::sim;
using pat::core::Fixed32;
using pat::core::StringId;

namespace pat::test::family_fixture {

using pat::test::require_valid;

Date fixture_date() {
    return Date::from_ymd(1703, 5, 20);
}

CharacterId person(World& world, DynastyId house, Sex sex, int year, CharacterId father, CharacterId mother) {
    CharacterInit init;
    init.dynasty = house;
    init.sex = sex;
    init.birth_date = Date::from_ymd(year, 1, 1);
    init.father = father;
    init.mother = mother;
    const auto id = world.create_character(init);
    REQUIRE(id.valid());
    return id;
}

family::Negotiation proposal(World& world, std::uint32_t house) {
    family::Negotiation row;
    row.initiator = DynastyId(house);
    row.groom_house = DynastyId(house);
    row.bride_house = DynastyId((house + 1) % 6);
    row.groom = person(world, row.groom_house);
    row.bride = person(world, row.bride_house, Sex::Female);
    row.sent = fixture_date() - 2;
    row.answer_due = fixture_date() + 28;
    row.cost_kop = 12'345;
    row.dowry_kop = 67'890;
    row.dowry_source = row.bride_house;
    row.dispensation = 1;
    return row;
}

namespace {

family::Marriage married_pair(World& world, std::uint32_t house = 0) {
    family::Marriage row;
    row.groom_house = DynastyId(house);
    row.bride_house = DynastyId((house + 1) % 6);
    row.groom = person(world, row.groom_house);
    row.bride = person(world, row.bride_house, Sex::Female);
    REQUIRE(world.marry(row.groom, row.bride));
    row.wedding = fixture_date() - 30;
    row.dowry_kop = 100'000;
    return row;
}

}  // namespace

// Fixed state only: no marriage, succession, demography or economy systems are installed.
World make_family_save_world() {
    World world(fixture_date(), 298);
    REQUIRE(world.enable_dynasty_mode());
    std::array<CharacterId, 6> heads;
    for (std::uint32_t i = 0; i < heads.size(); ++i) {
        const DynastyId house = world.create_dynasty(StringId(100 + i));
        REQUIRE(house == DynastyId(i));
        REQUIRE(world.create_province(StringId(200 + i), house, Fixed32::from_int(1000)) == ProvinceId(i));
        heads[i] = person(world, house, Sex::Male, 1660);
        REQUIRE(world.set_dynasty_head(house, heads[i]));
    }

    for (std::uint32_t house : {0U, 2U}) {
        REQUIRE(world.create_family_negotiation(proposal(world, house)).has_value());
    }
    for (std::uint32_t house : {0U, 1U}) {
        family::Betrothal row;
        row.groom_house = DynastyId(house);
        row.bride_house = DynastyId(house + 1);
        row.groom = person(world, row.groom_house, Sex::Male, 1693);
        row.bride = person(world, row.bride_house, Sex::Female, 1693);
        row.contracted = fixture_date();
        row.wedding_not_before = Date::from_ymd(1710, 1, 1);
        row.wedding_deadline = row.wedding_not_before + 90;
        row.dowry_kop = 23'456 + house;
        row.dowry_source = row.bride_house;
        row.dispensation = 1;
        row.origin = family::BetrothalOrigin::Command;
        REQUIRE(world.create_family_betrothal(row).has_value());
    }

    REQUIRE(world.create_family_marriage(married_pair(world)).has_value());
    auto closed = married_pair(world, 1);
    const auto closed_id = world.create_family_marriage(closed);
    REQUIRE(closed_id.has_value());
    REQUIRE(world.end_marriage(closed.groom));
    closed.id = *closed_id;
    closed.state = family::MarriageState::Closed;
    closed.ended = fixture_date() - 1;
    closed.end_reason = family::MarriageEndReason::Annulment;
    closed.refunded_kop = 12'345;
    REQUIRE(world.update_family_marriage(*closed_id, closed));

    auto widow = married_pair(world, 0);
    const auto widow_id = world.create_family_marriage(widow);
    REQUIRE(widow_id.has_value());
    REQUIRE(world.die(widow.groom, CauseOfDeath::Illness));
    widow.id = *widow_id;
    widow.state = family::MarriageState::Widowed;
    widow.ended = fixture_date();
    widow.end_reason = family::MarriageEndReason::Widowhood;
    widow.claim_kop = 35'000;
    REQUIRE(world.update_family_marriage(*widow_id, widow));
    family::PersonStatus widow_status;
    widow_status.character = widow.bride;
    widow_status.widowed_on = fixture_date();
    REQUIRE(world.set_family_status(widow_status));
    family::Betrothal widow_betrothal;
    widow_betrothal.groom_house = DynastyId(2);
    widow_betrothal.bride_house = widow.bride_house;
    widow_betrothal.groom = person(world, widow_betrothal.groom_house);
    widow_betrothal.bride = widow.bride;
    widow_betrothal.contracted = fixture_date();
    widow_betrothal.wedding_not_before = fixture_date() + 30;
    widow_betrothal.wedding_deadline = fixture_date() + 120;
    widow_betrothal.dowry_kop = widow.claim_kop;
    widow_betrothal.dowry_source = widow.groom_house;
    widow_betrothal.claim_marriage = *widow_id;
    widow_betrothal.origin = family::BetrothalOrigin::Command;
    REQUIRE(world.create_family_betrothal(widow_betrothal).has_value());

    family::PersonStatus remembered;
    remembered.character = person(world, DynastyId(1), Sex::Female);
    remembered.flags = family::kPersonTonsured | family::kPersonDisowned;
    remembered.tonsured_on = fixture_date() - 20;
    remembered.disowned_on = fixture_date() - 10;
    REQUIRE(world.set_family_status(remembered));
    REQUIRE(world.die(remembered.character, CauseOfDeath::Illness));

    for (std::uint32_t house : {0U, 1U}) {
        family::SuccessionState row;
        row.dynasty = DynastyId(house);
        row.designated_heir = person(world, row.dynasty);
        row.guardian = person(world, row.dynasty, Sex::Male, 1650);
        REQUIRE(world.die(row.guardian, CauseOfDeath::OldAge));
        row.law_changed_on = fixture_date() - 7;
        REQUIRE(world.set_family_succession(row));
    }
    for (std::uint32_t house : {2U, 4U}) {
        const CharacterId father = person(world, DynastyId(house));
        const CharacterId mother = person(world, DynastyId(1), Sex::Female, 1665);
        const CharacterId child = person(world, DynastyId(house), Sex::Male, 1695, father, mother);
        REQUIRE(world.marry(father, mother));
        REQUIRE(world.die(father, CauseOfDeath::Illness));
        REQUIRE(world.set_dynasty_head(DynastyId(house), child));
        family::Regency row;
        row.dynasty = DynastyId(house);
        row.ward = child;
        row.regent = mother;
        row.kind = family::RegencyKind::Mother;
        row.started = fixture_date() - 400;
        row.checks_done = 1;
        row.last_risk_permille = static_cast<std::uint16_t>(house * 100);
        row.excluded = heads[house];
        if (house == 4) {
            row.regent = {};
            row.kind = family::RegencyKind::Imperial;
        }
        REQUIRE(world.set_family_regency(row));
    }
    for (std::uint32_t house : {3U, 5U}) {
        REQUIRE(world.die(heads[house], CauseOfDeath::OldAge));
        REQUIRE(world.set_dynasty_head(DynastyId(house), {}));
        family::Dispute row;
        row.dynasty = DynastyId(house);
        row.predecessor = heads[house];
        row.opened = fixture_date();
        row.resolve_by = fixture_date() + 90;
        row.reason = family::DisputeReason::NoAppointment;
        row.claimants_n = 3;
        for (std::uint32_t i = 0; i < row.claimants_n; ++i) {
            row.claimants[i] = {person(world, row.dynasty, Sex::Male, 1665 + static_cast<int>(i)),
                                60 - 20 * static_cast<std::int32_t>(i)};
        }
        REQUIRE(world.set_family_dispute(row));
        REQUIRE(world.die(row.claimants[0].character, CauseOfDeath::Illness));
    }
    REQUIRE(world.enable_economy());
    for (std::uint32_t province : {0U, 1U}) {
        REQUIRE(world.set_province_administrator(ProvinceId(province), heads[province]));
        family::LandGrant row;
        row.province = ProvinceId(province);
        row.holder = heads[province];
        row.granted_on = fixture_date() - 3;
        REQUIRE(world.set_family_land_grant(row));
    }
    REQUIRE(world.set_family_godparent_cursor(3));

    const auto answered = proposal(world, 1);
    const auto id = world.create_family_negotiation(answered);
    REQUIRE(id.has_value());
    REQUIRE(world.close_family_negotiation(*id));
    family::NegotiationOutcome outcome;
    outcome.negotiation = *id;
    outcome.initiator = answered.initiator;
    outcome.responder = answered.bride_house;
    outcome.groom = answered.groom;
    outcome.bride = answered.bride;
    outcome.sent = answered.sent;
    outcome.answered = fixture_date();
    outcome.result = family::NegotiationResult::Refused;
    outcome.reason = 2;
    outcome.score = -20;
    outcome.threshold = 5;
    outcome.terms = {10, -30, 3, 4, -5, 6, 7, -15};
    REQUIRE(world.append_family_outcome(outcome).has_value());
    require_valid(world);
    return world;
}

}  // namespace pat::test::family_fixture

pat::sim::World pat::test::family_save_world() {
    auto world = family_fixture::make_family_save_world();
    // Age the fixture's refusal out of the outcome ring so the optional section is present.
    const auto row = family_fixture::proposal(world);
    REQUIRE(world.set_marriage_search_cursor(
        row.initiator, {world.characters().birth_date[row.groom.index()], row.groom, row.bride}));
    for (std::size_t i = 0; i < family::kNegotiationOutcomeRingSize; ++i) {
        const auto id = world.create_family_negotiation(row);
        REQUIRE(id.has_value());
        const auto* pending = world.find_family_negotiation(*id);
        REQUIRE(pending != nullptr);
        const auto withdrawn =
            family::negotiation_outcome(*pending, world.today(), family::NegotiationResult::Withdrawn);
        REQUIRE(world.append_family_outcome(withdrawn).has_value());
        REQUIRE(world.close_family_negotiation(*id));
    }
    return world;
}
