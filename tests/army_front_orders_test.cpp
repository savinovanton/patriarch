#include "pat/sim/army/front.hpp"
#include "pat/sim/command_log.hpp"

#include <doctest/doctest.h>

#include <algorithm>

#include "army_route_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;

namespace {
using pat::test::army::MovementFixture;

void set_state(MovementFixture& fixture, FrontState state = FrontState::War) {
    Front front;
    front.front = kNorthFront;
    front.state = state;
    front.state_since = fixture.world.today();
    REQUIRE(fixture.world.set_front(front));
}

void has_denial(const Denials& denials, ArmyDenial code) {
    CHECK(std::ranges::any_of(denials, [code](const Denial& denial) { return denial.code == code; }));
}

void assign(MovementFixture& fixture) {
    const Command command{DynastyId(0), cmd::AssignToFront{fixture.id, kNorthFront}};
    REQUIRE(validate(fixture.world, command, fixture.content(), CommandSource::External));
    CommandLog log;
    REQUIRE(process_commands(fixture.world, {&command, 1}, CommandSource::External, log, fixture.content())
                .applied == 1);
}
}  // namespace

TEST_SUITE("army front orders") {
    TEST_CASE("assignment requires the northern front to exist") {
        MovementFixture fixture;
        REQUIRE(fixture.world.find_front(kNorthFront) == nullptr);
        has_denial(check_front_assignment(
                       fixture.world, *fixture.config.army_rules, DynastyId(0), {fixture.id, kNorthFront}),
                   ArmyDenial::FrontNotWar);
        const Command command{DynastyId(0), cmd::AssignToFront{fixture.id, kNorthFront}};
        CHECK_FALSE(validate(fixture.world, command, fixture.content(), CommandSource::External));
    }

    TEST_CASE("assignment preserves origin and removes the contingent from province movement") {
        MovementFixture fixture;
        set_state(fixture);
        auto row = *fixture.world.find_army(fixture.id);
        row.province = ProvinceId(2);
        row.comp = {1000, 0, 0, 0};
        REQUIRE(fixture.world.update_army(row));
        REQUIRE(fixture.world.armies_in(ProvinceId(2)).size() == 1);
        assign(fixture);
        const auto* sent = fixture.world.find_army(fixture.id);
        REQUIRE(sent);
        CHECK(sent->pos_kind == PosKind::OnFront);
        CHECK(sent->front == kNorthFront);
        CHECK(sent->province == ProvinceId(2));
        CHECK(sent->home == ProvinceId(0));
        CHECK(sent->comp == row.comp);
        CHECK(sent->morale_x100 == row.morale_x100);
        CHECK(fixture.world.armies_in(ProvinceId(2)).empty());
        CHECK(fixture.world.armies_in(ProvinceId(0)).empty());
        CHECK(fixture.world.find_army_orders(fixture.id) == nullptr);
        const auto hash = fixture.world.compute_hash();
        has_denial(check_front_assignment(
                       fixture.world, *fixture.config.army_rules, DynastyId(0), {fixture.id, kNorthFront}),
                   ArmyDenial::AlreadyOnFront);
        CommandLog log;
        for (const Command& command : {Command{DynastyId(0), cmd::AssignToFront{fixture.id, kNorthFront}},
                                       Command{{}, cmd::OrderMove{fixture.id, ProvinceId(1), 0}}}) {
            CHECK(process_commands(
                      fixture.world, {&command, 1}, CommandSource::Internal, log, fixture.content())
                      .rejected == 1);
            CHECK(fixture.world.compute_hash() == hash);
        }
    }

    TEST_CASE("assignment requires the northern front in war and an owned ready idle army") {
        MovementFixture fixture;
        set_state(fixture);
        auto row = *fixture.world.find_army(fixture.id);
        ArmyDenial denial = ArmyDenial::BadArgument;
        DynastyId actor(0);
        std::uint8_t front = kNorthFront;
        SUBCASE("front is missing") {
            front = 2;
            denial = ArmyDenial::FrontNotWar;
        }
        SUBCASE("front is at peace") {
            set_state(fixture, FrontState::Peace);
            denial = ArmyDenial::FrontNotWar;
        }
        SUBCASE("front is in tension") {
            set_state(fixture, FrontState::Tension);
            denial = ArmyDenial::FrontNotWar;
        }
        SUBCASE("front is in truce") {
            set_state(fixture, FrontState::Truce);
            denial = ArmyDenial::FrontNotWar;
        }
        SUBCASE("another house") {
            actor = DynastyId(1);
            denial = ArmyDenial::NotOwner;
        }
        SUBCASE("too few troops") {
            row.comp = {999, 0, 0, 0};
            denial = ArmyDenial::FrontMinSize;
        }
        SUBCASE("training") {
            row.flags = kArmyTraining;
            row.ready_on = fixture.world.today() + 2;
            denial = ArmyDenial::Training;
        }
        SUBCASE("resting") {
            row.flags = kArmyResting;
            row.ready_on = fixture.world.today() + 2;
            denial = ArmyDenial::Resting;
        }
        SUBCASE("unreliable") {
            row.flags = kArmyUnreliable;
            denial = ArmyDenial::Unreliable;
        }
        SUBCASE("queued movement") {
            Orders orders;
            orders.army = fixture.id;
            orders.items[0] = {OrderKind::Move, ProvinceId(1)};
            orders.count = 1;
            REQUIRE(fixture.world.set_army_orders(orders));
            denial = ArmyDenial::NotIdle;
        }
        SUBCASE("hostile army in the province") {
            auto rebel = row;
            rebel.id = 0;
            rebel.owner_kind = OwnerKind::Rebels;
            rebel.owner = {};
            rebel.tag = ArmyTag::Insurgents;
            REQUIRE(fixture.world.create_army(rebel));
            denial = ArmyDenial::NotIdle;
        }
        SUBCASE("rebels are not orderable even by system") {
            row.owner_kind = OwnerKind::Rebels;
            row.owner = {};
            row.tag = ArmyTag::Insurgents;
            REQUIRE(fixture.world.remove_army(fixture.id));
            const auto created = fixture.world.create_army(row);
            REQUIRE(created);
            fixture.id = row.id = *created;
            actor = {};
            denial = ArmyDenial::RebelsNotOrderable;
        }
        REQUIRE(fixture.world.update_army(row));
        const auto hash = fixture.world.compute_hash();
        const cmd::AssignToFront order{fixture.id, front};
        has_denial(check_front_assignment(fixture.world, *fixture.config.army_rules, actor, order), denial);
        const Command command{actor, order};
        CHECK_FALSE(validate(fixture.world, command, fixture.content(), CommandSource::Internal));
        CommandLog log;
        CHECK(process_commands(fixture.world, {&command, 1}, CommandSource::Internal, log, fixture.content())
                  .rejected == 1);
        CHECK(fixture.world.compute_hash() == hash);
    }

    TEST_CASE("owner recall returns home for twenty days and rejects duplicate recall") {
        MovementFixture fixture;
        set_state(fixture);
        auto row = *fixture.world.find_army(fixture.id);
        row.province = ProvinceId(2);
        REQUIRE(fixture.world.update_army(row));
        assign(fixture);
        has_denial(check_front_recall(fixture.world,
                                      *fixture.config.army_rules,
                                      DynastyId(1),
                                      {fixture.id, cmd::FrontRecall::Owner}),
                   ArmyDenial::NotOwner);
        const Command command{DynastyId(0), cmd::RecallFromFront{fixture.id, cmd::FrontRecall::Owner}};
        REQUIRE(validate(fixture.world, command, fixture.content(), CommandSource::External));
        CommandLog log;
        REQUIRE(
            process_commands(fixture.world, {&command, 1}, CommandSource::External, log, fixture.content())
                .applied == 1);
        const auto* returned = fixture.world.find_army(fixture.id);
        REQUIRE(returned);
        CHECK(returned->pos_kind == PosKind::InProvince);
        CHECK(returned->province == ProvinceId(0));
        CHECK(returned->front == 0);
        CHECK((returned->flags & kArmyResting) != 0);
        CHECK(returned->ready_on == fixture.world.today() + 20);
        CHECK(fixture.world.armies_in(ProvinceId(0)).size() == 1);
        CHECK(fixture.world.armies_in(ProvinceId(2)).empty());
        const auto hash = fixture.world.compute_hash();
        has_denial(check_front_recall(fixture.world,
                                      *fixture.config.army_rules,
                                      DynastyId(0),
                                      {fixture.id, cmd::FrontRecall::Owner}),
                   ArmyDenial::NotOnFront);
        CHECK(process_commands(fixture.world, {&command, 1}, CommandSource::External, log, fixture.content())
                  .rejected == 1);
        CHECK(fixture.world.compute_hash() == hash);
    }

    TEST_CASE("peace recall requires an internal system actor and a non-war front") {
        for (const auto state : {FrontState::Peace, FrontState::Tension, FrontState::Truce}) {
            MovementFixture fixture;
            set_state(fixture);
            assign(fixture);
            const Command peace{{}, cmd::RecallFromFront{fixture.id, cmd::FrontRecall::Peace}};
            CHECK_FALSE(validate(fixture.world, peace, fixture.content(), CommandSource::Internal));
            set_state(fixture, state);
            const Command player{DynastyId(0), peace.payload};
            const auto hash = fixture.world.compute_hash();
            CommandLog log;
            for (const auto& command : {peace, player}) {
                CHECK_FALSE(validate(fixture.world, command, fixture.content(), CommandSource::External));
                CHECK(process_commands(
                          fixture.world, {&command, 1}, CommandSource::External, log, fixture.content())
                          .rejected == 1);
            }
            CHECK_FALSE(validate(fixture.world, player, fixture.content(), CommandSource::Internal));
            CHECK(fixture.world.compute_hash() == hash);
            REQUIRE(validate(fixture.world, peace, fixture.content(), CommandSource::Internal));
            REQUIRE(
                process_commands(fixture.world, {&peace, 1}, CommandSource::Internal, log, fixture.content())
                    .applied == 1);
            CHECK(fixture.world.find_army(fixture.id)->province == ProvinceId(0));
            CHECK(fixture.world.find_army(fixture.id)->ready_on == fixture.world.today() + 20);
        }
    }

    TEST_CASE("actorless assignment is accepted only from an internal source") {
        MovementFixture fixture;
        set_state(fixture);
        const Command command{{}, cmd::AssignToFront{fixture.id, kNorthFront}};
        const auto hash = fixture.world.compute_hash();
        CommandLog log;
        CHECK(process_commands(fixture.world, {&command, 1}, CommandSource::External, log, fixture.content())
                  .rejected == 1);
        CHECK(fixture.world.compute_hash() == hash);
        REQUIRE(validate(fixture.world, command, fixture.content(), CommandSource::Internal));
        CHECK(process_commands(fixture.world, {&command, 1}, CommandSource::Internal, log, fixture.content())
                  .applied == 1);
    }
}
