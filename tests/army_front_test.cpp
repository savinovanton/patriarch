#include "pat/sim/army/crown_commanders.hpp"
#include "pat/sim/army/front.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/crisis/agenda.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <memory>
#include <variant>
#include <vector>

#include "army_route_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;

namespace {

struct FrontFixture : pat::test::army::MovementFixture {
    explicit FrontFixture(Date start = Date::from_ymd(1703, 7, 1)) : MovementFixture(start) {
        config.process_start_date = true;
        auto rules = std::make_shared<ArmyRules>(*config.army_rules);
        rules->front_noise_x100 = 0;
        config.army_rules = std::move(rules);
        config.crisis_rules = std::make_shared<const crisis::CrisisRules>(crisis::CrisisRules::defaults());
        CharacterInit person;
        person.dynasty = DynastyId(0);
        person.birth_date = Date::from_ymd(1670, 1, 1);
        const auto emperor = world.create_character(person);
        REQUIRE(emperor.valid());
        REQUIRE(world.set_dynasty_head(DynastyId(0), emperor));
        crisis::Realm realm;
        realm.enabled = 1;
        realm.throne_house = realm.line_house = DynastyId(0);
        realm.emperor = emperor;
        realm.reign_start = world.today();
        realm.agenda = {{{static_cast<std::uint8_t>(crisis::ProjectKind::War), 1, world.today(), 0},
                         {static_cast<std::uint8_t>(crisis::ProjectKind::Taxes), 0, world.today(), 0},
                         {static_cast<std::uint8_t>(crisis::ProjectKind::Purges), 0, world.today(), 0}}};
        realm.agenda_date = world.today();
        REQUIRE(world.set_crisis_realm(realm));
        Front front;
        front.front = kNorthFront;
        front.state = FrontState::War;
        front.state_since = world.today();
        front.pressure_x100 = 5000;
        front.enemy_x100 = 6000;
        REQUIRE(world.set_front(front));
        auto army = *world.find_army(id);
        army.morale_x100 = 8500;
        army.experience = 10;
        REQUIRE(world.update_army(army));
    }

    void assign() {
        const Command order{DynastyId(0), cmd::AssignToFront{id, kNorthFront}};
        CommandLog log;
        REQUIRE(process_commands(world, {&order, 1}, CommandSource::External, log, content()).applied == 1);
    }

    void war_project(std::int8_t level, Date since) {
        auto realm = world.crisis().realm;
        realm.agenda[0].level = level;
        realm.agenda[0].since = since;
        REQUIRE(world.set_crisis_realm(realm));
    }

    CommandContent content() const {
        auto result = MovementFixture::content();
        result.crisis = config.crisis_rules.get();
        return result;
    }
};

std::size_t monthly_index(std::span<const Command> queue) {
    for (std::size_t i = 0; i < queue.size(); ++i)
        if (const auto* step = std::get_if<cmd::SetFrontState>(&queue[i].payload);
            step && step->kind == cmd::FrontStep::Monthly)
            return i;
    FAIL("monthly front receipt missing");
    return queue.size();
}

void check_realm_tail(std::span<const Command> queue, std::int32_t fatigue, std::int32_t pressure, bool war) {
    REQUIRE(queue.size() >= 3);
    const auto tail = queue.last(3);
    const std::array<std::uint8_t, 3> slots{1, 3, static_cast<std::uint8_t>(war ? 5 : 6)};
    const std::array<std::int32_t, 3> values{fatigue, pressure, crisis::kRealmAtWar};
    for (std::size_t i = 0; i < tail.size(); ++i) {
        const auto* input = std::get_if<cmd::SetRealmInput>(&tail[i].payload);
        REQUIRE(input);
        CHECK(input->slot == slots[i]);
        CHECK(input->mode == 1);
        CHECK(input->value == values[i]);
    }
}

}  // namespace

TEST_SUITE("army front monthly system") {
    TEST_CASE("an overdue idle contingent is charged once per quarter and the next quarter resets it") {
        bool rest_ends_today = false;
        SUBCASE("the eligible army is already idle") {}
        SUBCASE("muster finishes its rest before the front receipt") {
            rest_ends_today = true;
        }
        FrontContribution carried;
        std::int32_t suspicion = 0;
        const std::array dates{
            Date::from_ymd(1703, 7, 1), Date::from_ymd(1703, 8, 1), Date::from_ymd(1703, 10, 1)};
        for (std::size_t month = 0; month < dates.size(); ++month) {
            FrontFixture f(dates[month]);
            auto front = *f.world.find_front(kNorthFront);
            front.state_since = front.call_since = dates[0] - 90;
            REQUIRE(f.world.set_front(front));
            if (rest_ends_today && month == 0) {
                auto army = *f.world.find_army(f.id);
                army.flags = kArmyResting;
                army.ready_on = f.world.today();
                REQUIRE(f.world.update_army(army));
            }
            if (month != 0) {
                REQUIRE(f.world.set_front_contribution(carried));
                REQUIRE(f.world.set_crisis_suspicion({DynastyId(0), suspicion, 0, dates[0]}));
            }
            Simulation simulation(f.world, f.config);
            if (rest_ends_today)
                install_army_muster_system(simulation);
            install_army_front_system(simulation);
            simulation.tick();
            std::size_t charges = 0;
            for (const auto& command : simulation.pending_internal()) {
                if (const auto* refusal = std::get_if<cmd::AdjustSuspicion>(&command.payload)) {
                    ++charges;
                    CHECK(refusal->dynasty == DynastyId(0));
                    CHECK(refusal->delta_x100 == 300);
                    CHECK(refusal->reason == 11);
                }
            }
            CHECK(charges == (month == 1 ? 0 : 1));
            CHECK(simulation.tick().internal_commands.rejected == 0);
            if (month != 1)
                suspicion += 300;
            CHECK(simulation.world().crisis_suspicion_x100(DynastyId(0)) == suspicion);
            CHECK((simulation.world().find_army(f.id)->flags & kArmyResting) == 0);
            const auto* contribution = simulation.world().find_front_contribution(kNorthFront, DynastyId(0));
            REQUIRE(contribution);
            CHECK((contribution->call_flags & kCallSuspicionCharged) != 0);
            carried = *contribution;
        }
    }

    TEST_CASE("the call grace and the minimum idle contingent both gate refusal suspicion") {
        FrontFixture f;
        auto front = *f.world.find_front(kNorthFront);
        front.state_since = front.call_since = f.world.today() - 90;
        SUBCASE("89 days is still inside the grace period") {
            front.state_since = front.call_since = f.world.today() - 89;
        }
        SUBCASE("999 idle men cannot satisfy the call") {
            auto army = *f.world.find_army(f.id);
            army.comp = {999, 0, 0, 0};
            REQUIRE(f.world.update_army(army));
        }
        REQUIRE(f.world.set_front(front));
        Simulation simulation(f.world, f.config);
        install_army_front_system(simulation);
        simulation.tick();
        for (const auto& command : simulation.pending_internal())
            CHECK_FALSE(std::holds_alternative<cmd::AdjustSuspicion>(command.payload));
        CHECK(simulation.tick().internal_commands.rejected == 0);
        CHECK(simulation.world().crisis_suspicion_x100(DynastyId(0)) == 0);
        CHECK(simulation.world().find_front_contribution(kNorthFront, DynastyId(0)) == nullptr);
    }

    TEST_CASE("a commander appointed before the front month contributes power to that same receipt") {
        FrontFixture f;
        f.config.court_rules = std::make_shared<const CourtRules>(CourtRules::defaults());
        CharacterInit init;
        init.dynasty = DynastyId(0);
        init.birth_date = Date::from_ymd(1670, 1, 1);
        init.skills[static_cast<std::size_t>(Skill::Martial)] = pat::core::Fixed32::from_int(14);
        const auto officer = f.world.create_character(init);
        REQUIRE(officer.valid());
        court::Office office;
        office.type = 8;
        office.holder = officer;
        office.since = f.world.today();
        office.flags = court::kOfficeBySystem;
        REQUIRE(f.world.add_court_office(office));
        auto crown = *f.world.find_army(f.id);
        crown.owner_kind = OwnerKind::Crown;
        crown.owner = {};
        REQUIRE(f.world.remove_army(f.id));
        const auto created = f.world.create_army(crown);
        REQUIRE(created);
        f.id = *created;
        const std::vector<Command> opening{{{}, cmd::AssignToFront{f.id, kNorthFront}}};
        Simulation simulation(f.world, f.config);
        install_army_commander_system(simulation);
        install_army_front_system(simulation);
        simulation.restore_state(f.world, opening);
        CHECK(simulation.tick().internal_commands.rejected == 0);
        const auto queue = simulation.pending_internal();
        REQUIRE(queue.size() >= 2);
        const auto* appointment = std::get_if<cmd::AssignCommander>(&queue[0].payload);
        REQUIRE(appointment);
        CHECK(appointment->army == f.id);
        CHECK(appointment->character == officer);
        CHECK(monthly_index(queue) == 1);
        auto projected = *simulation.world().find_army(f.id);
        REQUIRE(projected.pos_kind == PosKind::OnFront);
        CHECK_FALSE(projected.commander.valid());
        projected.commander = officer;
        const std::array<FrontForce, 1> forces{{{&projected, 14}}};
        const auto expected = front_month(*f.config.army_rules, *f.world.find_front(kNorthFront), forces, 0);
        const auto& receipt = std::get<cmd::SetFrontState>(queue[1].payload);
        CHECK(receipt.pressure == expected.next.pressure_x100);
        CHECK(receipt.pressure < 5005);
        CHECK(simulation.tick().internal_commands.rejected == 0);
        CHECK(simulation.world().find_army(f.id)->commander == officer);
        CHECK(simulation.world().find_army(f.id)->size() == 1978);
        CHECK(simulation.world().find_front(kNorthFront)->pressure_x100 == expected.next.pressure_x100);
    }

    TEST_CASE("a successful monthly receipt grants deployed regiments one capped experience") {
        FrontFixture f;
        auto rules = std::make_shared<ArmyRules>(*f.config.army_rules);
        rules->front_effect = 1000;
        rules->front_loss_base_ppm = rules->front_loss_pressure_ppm = 0;
        std::uint8_t experience = 10;
        std::uint8_t expected = 11;
        bool pressure_decreases = true;
        SUBCASE("a regiment needs no commander to gain experience") {}
        SUBCASE("experience reaches the cap") {
            experience = kMaxQuality - 1;
            expected = kMaxQuality;
        }
        SUBCASE("experience stays at the cap") {
            experience = expected = kMaxQuality;
        }
        SUBCASE("increasing pressure gives no experience") {
            rules->front_effect = 0;
            expected = experience;
            pressure_decreases = false;
        }
        SUBCASE("unchanged pressure gives no experience") {
            rules->front_effect = rules->front_aggr = 0;
            expected = experience;
            pressure_decreases = false;
        }
        f.config.army_rules = std::move(rules);
        auto unit = *f.world.find_army(f.id);
        unit.experience = experience;
        REQUIRE(f.world.update_army(unit));
        const auto idle = f.world.create_army(unit);
        REQUIRE(idle);
        f.assign();
        Simulation simulation(f.world, f.config);
        install_army_front_system(simulation);
        simulation.tick();
        CHECK(simulation.world().find_army(f.id)->experience == experience);
        const auto queue = simulation.pending_internal();
        const Command receipt = queue[monthly_index(queue)];
        const auto& month = std::get<cmd::SetFrontState>(receipt.payload);
        CHECK((month.pressure < 5000) == pressure_decreases);
        CHECK(simulation.tick().internal_commands.rejected == 0);
        CHECK(simulation.world().find_army(f.id)->experience == expected);
        CHECK(simulation.world().find_army(f.id)->size() == 2000);
        CHECK(simulation.world().find_army(*idle)->experience == experience);
        auto completed = simulation.world();
        CommandLog log;
        CHECK(
            process_commands(completed, {&receipt, 1}, CommandSource::Internal, log, f.content()).rejected ==
            1);
        CHECK(completed.find_army(f.id)->experience == expected);
        const Command adjustment{{},
                                 cmd::SetFrontState{kNorthFront,
                                                    cmd::FrontStep::Adjust,
                                                    FrontState::War,
                                                    cmd::FrontReason::Event,
                                                    0,
                                                    month.enemy,
                                                    month.fatigue}};
        CHECK(process_commands(completed, {&adjustment, 1}, CommandSource::Internal, log, f.content())
                  .applied == 1);
        CHECK(completed.find_army(f.id)->experience == expected);
    }

    TEST_CASE("monthly receipt applies real casualties and rewards only the assigned house") {
        FrontFixture f;
        f.assign();
        const auto honor = f.world.dynasties().honor[0];
        const auto other_honor = f.world.dynasties().honor[1];
        auto expected_rng = f.world.rng();
        (void)expected_rng.stream("army.front").next_u64();
        Simulation simulation(f.world, f.config);
        install_army_front_system(simulation);
        simulation.tick();
        CHECK(simulation.world().today() == f.world.today());
        CHECK(simulation.world().rng().save() == expected_rng.save());
        CHECK(simulation.world().find_army(f.id)->size() == 2000);
        const auto queue = simulation.pending_internal();
        const auto index = monthly_index(queue);
        REQUIRE(index == 0);
        const auto& receipt = std::get<cmd::SetFrontState>(queue[index].payload);
        CHECK(receipt.state == FrontState::War);
        CHECK(receipt.pressure == 5005);
        CHECK(receipt.enemy == 6000);
        CHECK(receipt.fatigue == 375);
        CHECK(receipt.losses == 22);
        CHECK(receipt.crossed == 0);
        REQUIRE(queue.size() >= 5);
        const auto* reward = std::get_if<cmd::AdjustHonorWithReason>(&queue[index + 1].payload);
        REQUIRE(reward);
        CHECK(reward->dynasty == DynastyId(0));
        CHECK(reward->delta == 4);
        CHECK(reward->reason == 450);
        check_realm_tail(queue, 375, 5005, true);
        const Command duplicate = queue[index];
        const auto report = simulation.tick();
        CHECK(report.internal_commands.rejected == 0);
        const auto* unit = simulation.world().find_army(f.id);
        REQUIRE(unit);
        CHECK(unit->comp == Composition{1978, 0, 0, 0});
        CHECK(unit->pos_kind == PosKind::OnFront);
        CHECK(unit->experience == 10);
        CHECK(simulation.world().find_front(kNorthFront)->losses_month == 22);
        CHECK(simulation.world().dynasties().honor[0] == honor + 4);
        CHECK(simulation.world().dynasties().honor[1] == other_honor);
        REQUIRE(simulation.world().find_front_contribution(kNorthFront, DynastyId(0)));
        CHECK(simulation.world().find_front_contribution(kNorthFront, DynastyId(0))->losses == 22);
        CHECK(simulation.world().find_front_contribution(kNorthFront, DynastyId(1)) == nullptr);
        CHECK(simulation.world().crisis().realm.war_fatigue_x100 == 375);
        CHECK(simulation.world().crisis().realm.external_pressure_x100 == 5005);
        CHECK((simulation.world().crisis().realm.flags & crisis::kRealmAtWar) != 0);
        CHECK(simulation.world().rng().save() == expected_rng.save());
        CHECK(simulation.pending_internal().empty());
        auto copy = simulation.world();
        const auto hash = copy.compute_hash();
        CommandLog log;
        CHECK(process_commands(copy, {&duplicate, 1}, CommandSource::Internal, log, f.content()).rejected ==
              1);
        CHECK(copy.compute_hash() == hash);
    }

    TEST_CASE("a pending month survives save load and continues identically after the receipt") {
        FrontFixture f;
        f.assign();
        Simulation live(f.world, f.config);
        install_army_front_system(live);
        live.tick();
        auto saved = deserialize_save(
            serialize_save(live.world(), live.pending_internal()), nullptr, f.config.army_routes.get());
        REQUIRE(saved);
        Simulation loaded(f.world, f.config);
        install_army_front_system(loaded);
        loaded.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
        CHECK(live.tick().internal_commands.rejected == 0);
        CHECK(loaded.tick().internal_commands.rejected == 0);
        CHECK(live.world().compute_hash() == loaded.world().compute_hash());
        CHECK(std::ranges::equal(live.pending_internal(), loaded.pending_internal()));
        CHECK(live.command_log() == loaded.command_log());
        auto completed = deserialize_save(
            serialize_save(live.world(), live.pending_internal()), nullptr, f.config.army_routes.get());
        REQUIRE(completed);
        loaded.restore_state(std::move(completed.value().world),
                             std::move(completed.value().pending_internal));
        live.tick();
        loaded.tick();
        CHECK(live.world().compute_hash() == loaded.world().compute_hash());
        CHECK(std::ranges::equal(live.pending_internal(), loaded.pending_internal()));
    }

    TEST_CASE("saving between the monthly receipt and reward preserves the remaining queue") {
        FrontFixture f;
        f.assign();
        Simulation source(f.world, f.config);
        install_army_front_system(source);
        source.tick();
        const auto queue = source.pending_internal();
        REQUIRE(monthly_index(queue) == 0);
        auto partial = source.world();
        (void)partial.advance_day();
        CommandLog prefix;
        REQUIRE(
            process_commands(partial, queue.first(1), CommandSource::Internal, prefix, f.content()).applied ==
            1);
        REQUIRE(partial.find_army(f.id)->size() == 1978);
        REQUIRE(partial.army().meta.last_front == f.world.today());
        const auto remainder = queue.subspan(1);
        auto saved =
            deserialize_save(serialize_save(partial, remainder), nullptr, f.config.army_routes.get());
        REQUIRE(saved);
        CHECK(std::ranges::equal(saved.value().pending_internal, remainder));
        auto uninterrupted = partial;
        CommandLog expected_log, restored_log;
        const auto expected =
            process_commands(uninterrupted, remainder, CommandSource::Internal, expected_log, f.content());
        const auto restored = process_commands(saved.value().world,
                                               saved.value().pending_internal,
                                               CommandSource::Internal,
                                               restored_log,
                                               f.content());
        CHECK(expected.rejected == 0);
        CHECK(restored.applied == expected.applied);
        CHECK(restored.rejected == 0);
        CHECK(expected_log == restored_log);
        CHECK(uninterrupted.compute_hash() == saved.value().world.compute_hash());
        Simulation live(World(Date{}, 0), f.config);
        Simulation loaded(World(Date{}, 0), f.config);
        install_army_front_system(live);
        install_army_front_system(loaded);
        live.restore_state(std::move(uninterrupted), {});
        loaded.restore_state(std::move(saved.value().world), {});
        live.tick();
        loaded.tick();
        CHECK(live.world().compute_hash() == loaded.world().compute_hash());
        CHECK(std::ranges::equal(live.pending_internal(), loaded.pending_internal()));
    }

    TEST_CASE("peace decays pressure without any random draw or army service") {
        FrontFixture f;
        auto front = *f.world.find_front(kNorthFront);
        front.state = FrontState::Peace;
        front.fatigue_x100 = 1250;
        REQUIRE(f.world.set_front(front));
        f.war_project(0, f.world.today());
        const auto rng = f.world.rng().save();
        const auto army = *f.world.find_army(f.id);
        Simulation simulation(f.world, f.config);
        install_army_front_system(simulation);
        simulation.tick();
        CHECK(simulation.world().rng().save() == rng);
        const auto queue = simulation.pending_internal();
        const auto& receipt = std::get<cmd::SetFrontState>(queue[monthly_index(queue)].payload);
        CHECK(receipt.pressure == 4500);
        CHECK(receipt.fatigue == 1250);
        CHECK(receipt.losses == 0);
        check_realm_tail(queue, 1250, 4500, false);
        CHECK(simulation.tick().internal_commands.rejected == 0);
        CHECK(simulation.world().find_front(kNorthFront)->pressure_x100 == 4500);
        CHECK(*simulation.world().find_army(f.id) == army);
        CHECK(simulation.world().rng().save() == rng);
    }

    TEST_CASE("a campaign without the northern front has no front activity") {
        pat::test::army::MovementFixture f;
        f.config.process_start_date = true;
        const auto rng = f.world.rng().save();
        Simulation simulation(f.world, f.config);
        install_army_front_system(simulation);
        simulation.tick();
        CHECK(simulation.pending_internal().empty());
        CHECK(simulation.world().rng().save() == rng);
        CHECK(simulation.world().army().meta.last_front == kNoDate);
        World disabled(f.world.today(), 7);
        Simulation inactive(disabled, f.config);
        install_army_front_system(inactive);
        inactive.tick();
        CHECK(inactive.pending_internal().empty());
        CHECK(inactive.world().rng().save() == disabled.rng().save());
    }

    TEST_CASE("an active E12 war project queues war before its monthly receipt") {
        FrontFixture f;
        auto front = *f.world.find_front(kNorthFront);
        front.state = FrontState::Tension;
        REQUIRE(f.world.set_front(front));
        Simulation simulation(f.world, f.config);
        install_army_front_system(simulation);
        simulation.tick();
        const auto queue = simulation.pending_internal();
        REQUIRE(queue.size() >= 5);
        const auto* transition = std::get_if<cmd::SetFrontState>(&queue[0].payload);
        REQUIRE(transition);
        CHECK(transition->kind == cmd::FrontStep::State);
        CHECK(transition->state == FrontState::War);
        CHECK(transition->reason == cmd::FrontReason::Project);
        CHECK(monthly_index(queue) == 1);
        CHECK(simulation.tick().internal_commands.rejected == 0);
        CHECK(simulation.world().find_front(kNorthFront)->state == FrontState::War);
        CHECK(simulation.world().find_front(kNorthFront)->call_since != kNoDate);
    }

    TEST_CASE("three elapsed months at E12 war zero queue truce and recall before realm inputs") {
        FrontFixture f;
        f.assign();
        f.war_project(0, Date::from_ymd(1703, 4, 1));
        const auto rng = f.world.rng().save();
        Simulation simulation(f.world, f.config);
        install_army_front_system(simulation);
        simulation.tick();
        const auto queue = simulation.pending_internal();
        REQUIRE(queue.size() >= 6);
        const auto* transition = std::get_if<cmd::SetFrontState>(&queue[0].payload);
        REQUIRE(transition);
        CHECK(transition->kind == cmd::FrontStep::State);
        CHECK(transition->state == FrontState::Truce);
        const auto* recall = std::get_if<cmd::RecallFromFront>(&queue[1].payload);
        REQUIRE(recall);
        CHECK(recall->army == f.id);
        CHECK(recall->reason == cmd::FrontRecall::Peace);
        CHECK(monthly_index(queue) == 2);
        check_realm_tail(queue, 0, 4500, false);
        CHECK(simulation.world().rng().save() == rng);
        CHECK(simulation.tick().internal_commands.rejected == 0);
        const auto* army = simulation.world().find_army(f.id);
        REQUIRE(army);
        CHECK(army->pos_kind == PosKind::InProvince);
        CHECK(army->province == army->home);
        CHECK(army->front == 0);
        CHECK((army->flags & kArmyResting) != 0);
        CHECK(army->comp == Composition{2000, 0, 0, 0});
        CHECK(army->experience == 10);
        CHECK(simulation.world().find_front(kNorthFront)->state == FrontState::Truce);
        CHECK((simulation.world().crisis().realm.flags & crisis::kRealmAtWar) == 0);
    }

    TEST_CASE("two elapsed months at E12 war zero keep the war active") {
        FrontFixture f;
        f.war_project(0, Date::from_ymd(1703, 5, 1));
        Simulation simulation(f.world, f.config);
        install_army_front_system(simulation);
        simulation.tick();
        CHECK(monthly_index(simulation.pending_internal()) == 0);
        const auto& step = std::get<cmd::SetFrontState>(simulation.pending_internal()[0].payload);
        CHECK(step.state == FrontState::War);
    }

    TEST_CASE("applying the E12 agenda never adds stale abstract fatigue to a live front") {
        FrontFixture f;
        auto realm = f.world.crisis().realm;
        realm.agenda_date = Date::from_ymd(1703, 6, 1);
        realm.war_fatigue_x100 = 1000;
        REQUIRE(f.world.set_crisis_realm(realm));
        Simulation simulation(f.world, f.config);
        install_army_front_system(simulation);
        simulation.tick();
        CHECK(simulation.tick().internal_commands.rejected == 0);
        auto world = simulation.world();
        const auto fatigue = world.crisis().realm.war_fatigue_x100;
        cmd::SetEmperorAgenda agenda;
        agenda.slots = {{{crisis::ProjectKind::War, 1, 0},
                         {crisis::ProjectKind::Taxes, 0, 0},
                         {crisis::ProjectKind::Purges, 0, 0}}};
        const Command command{{}, agenda};
        auto content = f.content();
        content.crisis = f.config.crisis_rules.get();
        CommandLog log;
        REQUIRE(process_commands(world, {&command, 1}, CommandSource::Internal, log, content).applied == 1);
        CHECK(world.crisis().realm.war_fatigue_x100 == fatigue);
    }
}
