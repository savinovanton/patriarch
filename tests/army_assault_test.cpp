#include "pat/sim/command_changes.hpp"
#include "pat/sim/events/dispatch.hpp"

#include <array>

#include "../src/sim/army/assault_force.hpp"
#include "army_receipt_fixture.hpp"
#include "army_siege_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::army;
using namespace pat::test::army;
using pat::core::Fixed32;

void prepare(SiegeScene& scene, std::uint16_t progress = 466, bool breached = true) {
    scene.start();
    auto siege = scene.world.army().sieges.front();
    siege.progress_pm = progress;
    siege.stage = breached ? SiegeStage::Breached : SiegeStage::Investing;
    REQUIRE(scene.world.update_siege(siege));
    auto fortress = *scene.world.find_fortress(kFort);
    fortress.wall_pm = breached ? 600 : 1000;
    REQUIRE(scene.world.set_fortress(fortress));
}

Command attack(const SiegeScene& scene, ArmyId army = 0) {
    return {DynastyId(0), cmd::OrderSiege{army ? army : scene.id, kFort, 2}};
}

void apply_attack(SiegeScene& scene, ArmyId army = 0) {
    const auto command = attack(scene, army);
    CommandLog log;
    REQUIRE(
        process_commands(scene.world, {&command, 1}, CommandSource::External, log, scene.content()).applied ==
        1);
}

void before_weekly_slot(SiegeScene& scene, SiegeId siege) {
    for (int day = 0; day < 7 && !is_weekly_slot(siege, scene.world.today() + 1); ++day)
        (void)scene.world.advance_day();
    REQUIRE(is_weekly_slot(siege, scene.world.today() + 1));
}

CharacterId commander(SiegeScene& scene) {
    CharacterInit init;
    init.dynasty = DynastyId(0);
    init.birth_date = Date::from_ymd(1663, 10, 1);
    const auto person = scene.world.create_character(init);
    REQUIRE(person.valid());
    REQUIRE(scene.world.assign_army_commander(scene.id, person));
    return person;
}

}  // namespace

TEST_SUITE("army fortress assault") {
    TEST_CASE("mode two requires an existing investment readiness ownership and actual participation") {
        SiegeScene scene;
        const auto order = std::get<cmd::OrderSiege>(attack(scene).payload);
        CHECK(has(check_siege(scene.world, DynastyId(0), order), ArmyDenial::AssaultNotReady));
        prepare(scene, 299, false);
        CHECK(has(check_siege(scene.world, DynastyId(0), order), ArmyDenial::AssaultNotReady));
        rejected_unchanged(scene.world, attack(scene), CommandSource::External, scene.content());
        auto siege = scene.world.army().sieges.front();
        siege.assault_ordered = Siege::kAssaultRepulsed;
        CHECK_FALSE(scene.world.update_siege(siege));  // Recovery without a recorded date is invalid.
        siege.assault_ordered = 0;
        siege.progress_pm = 300;
        REQUIRE(scene.world.update_siege(siege));
        CHECK(check_siege(scene.world, DynastyId(0), order).empty());
        CHECK(has(check_siege(scene.world, DynastyId(1), order), ArmyDenial::NotOwner));
        auto unused = *scene.world.find_army(scene.id);
        const auto idle = scene.world.create_army(unused);
        REQUIRE(idle);
        CHECK(has(check_siege(scene.world, DynastyId(0), {*idle, kFort, 2}), ArmyDenial::NotIdle));
        unused.owner = DynastyId(1);
        const auto rival = scene.world.create_army(unused);
        REQUIRE(rival);
        CHECK(has(check_siege(scene.world, DynastyId(1), {*rival, kFort, 2}), ArmyDenial::SiegeExists));
        const auto support = scene.join();
        CHECK(check_siege(scene.world, DynastyId(0), {support, kFort, 2}).empty());
        siege.progress_pm = 0;
        siege.stage = SiegeStage::Breached;
        REQUIRE(scene.world.update_siege(siege));
        auto fortress = *scene.world.find_fortress(kFort);
        fortress.wall_pm = 600;
        REQUIRE(scene.world.set_fortress(fortress));
        CHECK(check_siege(scene.world, DynastyId(0), order).empty());
        apply_attack(scene, support);
        CHECK(scene.world.army().sieges.front().lead_army == scene.id);
        CHECK(scene.world.army().sieges.front().assault_ordered == 1);
        CHECK(has(check_siege(scene.world, DynastyId(0), order), ArmyDenial::AssaultNotReady));
        rejected_unchanged(scene.world, attack(scene), CommandSource::External, scene.content());
    }

    TEST_CASE("pending mode-two command and accepted assault intent survive save reload") {
        SiegeScene scene;
        prepare(scene, 300, false);
        const std::array pending{attack(scene)};
        auto saved =
            deserialize_save(serialize_save(scene.world, pending), nullptr, scene.config.army_routes.get());
        REQUIRE(saved);
        REQUIRE(saved.value().pending_internal.size() == 1);
        CHECK(saved.value().pending_internal.front() == pending.front());
        CHECK(saved.value().world.compute_hash() == scene.world.compute_hash());
        CommandLog log;
        REQUIRE(process_commands(saved.value().world,
                                 saved.value().pending_internal,
                                 CommandSource::External,
                                 log,
                                 scene.content())
                    .applied == 1);
        apply_attack(scene);
        CHECK(saved.value().world.compute_hash() == scene.world.compute_hash());
        auto intent = deserialize_save(serialize_save(scene.world), nullptr, scene.config.army_routes.get());
        REQUIRE(intent);
        CHECK(intent.value().world.army().sieges.front().assault_ordered == 1);
        CHECK(intent.value().world.compute_hash() == scene.world.compute_hash());
    }

    TEST_CASE("prior commander death or skill changes cannot orphan an assault's consequences") {
        for (const bool dies : {true, false}) {
            CAPTURE(dies);
            SiegeScene scene;
            decisive(scene);
            auto rules = std::make_shared<ArmyRules>(*scene.config.army_rules);
            rules->battle_kill_winner_pm = rules->battle_kill_loser_pm = 0;
            rules->battle_wound_winner_pm = rules->battle_wound_loser_pm = 0;
            scene.config.army_rules = rules;
            prepare(scene);
            const auto person = commander(scene);
            scene.world.set_character_skill(person, Skill::Martial, Fixed32::from_int(16));
            const auto siege = scene.world.army().sieges.front().id;
            before_weekly_slot(scene, siege);
            std::vector<Command> earlier;
            if (dies) {
                earlier.push_back({{}, cmd::Die{person, CauseOfDeath::OldAge}});
            } else {
                earlier.push_back({{},
                                   cmd::AdjustSkill{person,
                                                    static_cast<std::uint8_t>(Skill::Martial),
                                                    Fixed32::from_int(10)}});
                earlier.push_back({{},
                                   cmd::AdjustSkill{person,
                                                    static_cast<std::uint8_t>(Skill::Martial),
                                                    Fixed32::from_int(-5)}});
            }
            apply_attack(scene);
            Simulation live(World(Date{}, 0), scene.config);
            live.add_system(std::make_unique<EarlierReceipts>(std::move(earlier)));
            install_army_siege_system(live);
            live.restore_state(scene.world, {});
            REQUIRE(live.tick().internal_commands.rejected == 0);
            const auto* pending = pending_battle(live);
            REQUIRE(pending);
            REQUIRE(pending->report);
            const auto expected = *pending->report;
            CHECK(expected.sides[0].commander == (dies ? CharacterId{} : person));
            if (dies) {
                CHECK(expected.sides[0].fate == CommanderFate::Unharmed);
                CHECK(std::ranges::count_if(live.pending_internal(), [](const auto& command) {
                          return std::holds_alternative<cmd::Die>(command.payload);
                      }) == 1);
            }
            REQUIRE(pending_siege(live));
            CHECK(live.tick().internal_commands.rejected == 0);
            REQUIRE(live.world().army().battle_log.size() == 1);
            CHECK(live.world().army().battle_log.front() == expected);
            if (dies)
                CHECK_FALSE(live.world().is_alive(person));
            else
                CHECK(live.world().characters().skills[person.index()][static_cast<std::size_t>(
                          Skill::Martial)] == Fixed32::from_int(15));
            CHECK(live.world().check_invariants().empty());
        }
    }

    TEST_CASE("one weekly full-force assault spends one draw and restores deterministic receipts") {
        for (const bool victory : {true, false}) {
            CAPTURE(victory);
            SiegeScene scene;
            decisive(scene);  // Seed 7; unequal strength makes both selected outcomes certain.
            auto rules = std::make_shared<ArmyRules>(*scene.config.army_rules);
            rules->battle_kill_loser_pm = rules->battle_kill_winner_pm = 0;
            rules->battle_wound_loser_pm = rules->battle_wound_winner_pm = 1000;
            if (!victory)
                rules->battle_max_loss = 200;  // Preserve every investing unit to test retry timing.
            scene.config.army_rules = rules;
            auto lead = *scene.world.find_army(scene.id);
            lead.comp = {2400, 0, 100, 0};
            lead.morale_x100 = lead.supply_x100 = 10000;
            REQUIRE(scene.world.update_army(lead));
            prepare(scene);
            const auto support_id = scene.join();
            auto support = *scene.world.find_army(support_id);
            // The loss cap still disbands a 610-man regular below its 500-man minimum.
            // Keep the second regiment in the siege for the retry and morale assertions.
            support.comp = {1000, 100, 10, 100};
            REQUIRE(scene.world.update_army(support));
            const auto person = commander(scene);
            lead = *scene.world.find_army(scene.id);
            auto fortress = *scene.world.find_fortress(kFort);
            if (!victory)
                fortress.garrison = fortress.garrison_max = 40000;
            REQUIRE(scene.world.set_fortress(fortress));
            const auto siege_id = scene.world.army().sieges.front().id;
            before_weekly_slot(scene, siege_id);
            const std::array investors{lead, support};
            const auto before_preview = scene.world.compute_hash();
            economy::Breakdown breakdown;
            const auto preview =
                assault_forecast(scene.world, *rules, siege_id, scene.config.army_routes.get(), &breakdown);
            REQUIRE(preview);
            CHECK(preview->kind == BattleKind::Assault);
            CHECK(preview->sides[0].comp_before == assault::combine(investors, scene.id).comp);
            CHECK(breakdown.root().code == siege_term::kAssault);
            CHECK(breakdown.root().unit == economy::Unit::Permille);
            CHECK(breakdown.is_consistent());
            CHECK_FALSE(assault_forecast(scene.world, *rules, siege_id + 1));
            CHECK(scene.world.compute_hash() == before_preview);
            apply_attack(scene);
            auto rng = scene.world.rng();
            const auto roll = rng.stream("army.battle").next_u64() % 1000;
            Simulation live(World(Date{}, 0), scene.config);
            install_army_siege_system(live);
            live.restore_state(scene.world, {});
            CHECK(live.tick().internal_commands.rejected == 0);
            std::size_t battles = 0, receipts = 0;
            for (const auto& command : live.pending_internal()) {
                battles += std::holds_alternative<cmd::ResolveBattle>(command.payload);
                receipts += std::holds_alternative<cmd::AdvanceSiege>(command.payload);
            }
            CHECK(battles == 1);
            CHECK(receipts == 1);
            const auto* battle = pending_battle(live);
            REQUIRE(battle);
            REQUIRE(battle->report);
            const auto report = *battle->report;
            CHECK(report.kind == BattleKind::Assault);
            CHECK(report.siege == siege_id);
            CHECK(report.winner_side == (victory ? 0 : 1));
            CHECK(report.roll == roll);
            CHECK(report.p_win_pm == preview->p_win_pm);
            CHECK(report.sides[0].comp_before == assault::combine(investors, scene.id).comp);
            CHECK(report.sides[0].commander == person);
            // The seeded winner has little exposure. A repulsed assault exposes the
            // commander to the full wound probability despite the same base rate.
            CHECK(report.sides[0].fate == (victory ? CommanderFate::Unharmed : CommanderFate::Wounded));
            CHECK(report.sides[1].army == 0);
            CHECK(report.sides[1].comp_before == assault::garrison(fortress).comp);
            CHECK(live.world().rng().save() == rng.save());
            const auto* receipt_command = pending_siege(live);
            REQUIRE(receipt_command);
            const auto receipt = std::get<cmd::AdvanceSiege>(receipt_command->payload);
            CHECK(receipt.step == (victory ? cmd::SiegeStep::End : cmd::SiegeStep::Assault));
            CHECK(receipt.end_kind == (victory ? cmd::SiegeEnd::Assault : cmd::SiegeEnd::None));
            CHECK(receipt.losses == assault::split(investors, report.sides[0].losses));
            REQUIRE(receipt.losses.size() == 2);
            CHECK(receipt.losses[0].army == scene.id);
            CHECK(receipt.losses[1].army == support_id);
            CHECK(receipt.garrison_loss == army_size(report.sides[1].losses));
            const auto issued = live.world().today();
            auto saved = deserialize_save(serialize_save(live.world(), live.pending_internal()),
                                          nullptr,
                                          scene.config.army_routes.get());
            REQUIRE(saved);
            Simulation restored(World(Date{}, 0), scene.config);
            install_army_siege_system(restored);
            restored.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
            CHECK(restored.world().compute_hash() == live.world().compute_hash());
            CHECK(std::ranges::equal(restored.pending_internal(), live.pending_internal()));

            // Apply the same receipts with change tracking to exercise the ordinary signal path.
            auto signalled = live.world();
            (void)signalled.advance_day();
            CommandLog log;
            CommandChanges changes;
            auto content = scene.content();
            content.economy = scene.config.economy_rules.get();
            REQUIRE(process_commands(signalled,
                                     live.pending_internal(),
                                     CommandSource::Internal,
                                     log,
                                     content,
                                     nullptr,
                                     nullptr,
                                     &changes)
                        .rejected == 0);
            events::Dispatcher dispatcher(std::make_shared<events::EventSet>(), events::Catalog::engine());
            dispatcher.begin(signalled);
            dispatcher.collect_occurrences(
                signalled, log.entries(), {}, {}, {}, {}, {}, {}, {}, changes.siege_ends);
            std::size_t battle_signals = 0, end_signals = 0;
            for (const auto& occurrence : dispatcher.occurrences()) {
                if (occurrence.action == events::action::kBattleResolved)
                    ++battle_signals;
                if (occurrence.action == events::action::kSiegeEnd) {
                    ++end_signals;
                    CHECK(occurrence.param == static_cast<int>(cmd::SiegeEnd::Assault));
                }
            }
            CHECK(battle_signals == 1);
            CHECK(end_signals == (victory ? 1 : 0));
            CHECK(live.tick().internal_commands.rejected == 0);
            CHECK(restored.tick().internal_commands.rejected == 0);
            CHECK(restored.world().compute_hash() == live.world().compute_hash());
            CHECK(signalled.compute_hash() == live.world().compute_hash());
            CHECK(std::ranges::equal(restored.pending_internal(), live.pending_internal()));
            REQUIRE(live.world().find_army(scene.id));
            CHECK(live.world().find_army(scene.id)->commander == (victory ? person : CharacterId{}));
            CHECK(live.world().characters().health[person.index()] ==
                  (victory ? scene.world.characters().health[person.index()] : Fixed32::from_int(75)));
            for (std::size_t i = 0; i < investors.size(); ++i) {
                const auto* survivor = live.world().find_army(investors[i].id);
                REQUIRE(survivor);
                for (std::size_t k = 0; k < kBranchCount; ++k)
                    CHECK(survivor->comp[k] == investors[i].comp[k] - receipt.losses[i].loss[k]);
                if (!victory)
                    CHECK(survivor->morale_x100 == investors[i].morale_x100 - 1500);
            }
            if (victory) {
                CHECK_FALSE(live.world().find_siege(siege_id));
                CHECK(live.world().find_fortress(kFort)->holder == FortHolder::Owner);
                CHECK(live.world().find_fortress(kFort)->garrison == 100);
                CHECK(live.world().economy().provinces.control[kFort.index()] == Fixed32::from_int(60));
                CHECK(live.world().economy().provinces.unrest[kFort.index()] == Fixed32::from_int(35));
                CHECK_FALSE(live.world().find_army_orders(scene.id));
                CHECK_FALSE(live.world().find_army_orders(support_id));
            } else {
                const auto* siege = live.world().find_siege(siege_id);
                REQUIRE(siege);
                CHECK(siege->progress_pm == 266);
                CHECK(siege->assault_ordered == Siege::kAssaultRepulsed);
                CHECK(siege->last_week == issued);
                CHECK(live.world().find_fortress(kFort)->holder == FortHolder::Rebels);
                CHECK(live.world().economy().provinces.control[kFort.index()] == Fixed32::from_int(50));
                CHECK(live.world().economy().provinces.unrest[kFort.index()] == Fixed32::from_int(40));
                auto repulsed =
                    deserialize_save(serialize_save(live.world()), nullptr, scene.config.army_routes.get());
                REQUIRE(repulsed);
                auto& retry = repulsed.value().world;
                REQUIRE(retry.compute_hash() == live.world().compute_hash());
                REQUIRE(retry.army().sieges.front().assault_ordered == Siege::kAssaultRepulsed);
                const auto order = std::get<cmd::OrderSiege>(attack(scene).payload);
                for (int day = 1; day < 7; ++day) {
                    CHECK(retry.today() == issued + day);
                    CHECK(has(check_siege(retry, DynastyId(0), order, rules.get()),
                              ArmyDenial::AssaultNotReady));
                    (void)retry.advance_day();
                }
                CHECK(retry.today() == issued + 7);
                CHECK(check_siege(retry, DynastyId(0), order, rules.get()).empty());

                // Waiting another week without a new order must not roll the cooldown forward.
                for (int day = 0; day < 7; ++day)
                    REQUIRE(live.tick().internal_commands.rejected == 0);
                const auto* ordinary = live.world().find_siege(siege_id);
                REQUIRE(ordinary);
                CHECK(ordinary->last_week == issued + 7);
                CHECK(ordinary->assault_ordered == 0);
                CHECK(check_siege(live.world(), DynastyId(0), order, rules.get()).empty());
                CHECK(live.world().rng().save() == rng.save());
            }
            CHECK(live.world().check_invariants().empty());
            CHECK(restored.world().check_invariants().empty());
        }
    }
}
