#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/losses.hpp"
#include "pat/sim/army/rebels.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/economy/unrest.hpp"

#include <algorithm>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

#include "army_route_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;
using pat::test::army::MovementFixture;

namespace {
struct RebelScene : MovementFixture {
    explicit RebelScene(Date date = Date::from_ymd(1703, 7, 1)) : MovementFixture(date) {
        config.economy_rules =
            std::make_shared<const economy::EconomyRules>(economy::EconomyRules::defaults());
        auto unit = *world.find_army(id);
        REQUIRE(world.remove_army(id));
        unit.owner_kind = OwnerKind::Rebels;
        unit.owner = {};
        unit.tag = ArmyTag::Insurgents;
        const auto created = world.create_army(unit);
        REQUIRE(created);
        id = *created;
        config.process_start_date = true;
    }
    void size(std::uint32_t count) {
        auto unit = *world.find_army(id);
        unit.comp = {count, 0, 0, 0};
        REQUIRE(world.update_army(unit));
    }
    void old(Date raised) {
        auto unit = *world.find_army(id);
        unit.raised_on = raised;
        REQUIRE(world.remove_army(id));
        const auto created = world.create_army(unit);
        REQUIRE(created);
        id = *created;
    }
    void restless(std::uint32_t province = 1) {
        world.economy_columns_mut().unrest[province] = pat::core::Fixed32::from_int(80);
    }
    ArmyRules& rules() {
        auto copy = std::make_shared<ArmyRules>(*config.army_rules);
        config.army_rules = copy;
        return *copy;
    }
};

template <typename T>
std::vector<T> pending(const Simulation& simulation) {
    std::vector<T> result;
    for (const auto& command : simulation.pending_internal())
        if (const auto* row = std::get_if<T>(&command.payload))
            result.push_back(*row);
    return result;
}

class EarlierReceipts final : public System {
public:
    explicit EarlierReceipts(std::vector<Command> commands) : commands_(std::move(commands)) {}
    std::string_view name() const override { return "test.earlier.receipts"; }
    Cadence cadence() const override { return Cadence::Daily; }
    void run(World&, TickContext& tick) override {
        for (auto& command : commands_)
            tick.emit(std::move(command));
        commands_.clear();
    }

private:
    std::vector<Command> commands_;
};

Date move_slot(ArmyId id) {
    return Date::from_days(28 * 45 + static_cast<std::int32_t>(id % 28));
}
}  // namespace

TEST_SUITE("army rebel orders") {
    TEST_CASE("monthly standing effects and decay preserve the supplied composition and state") {
        RebelScene scene;
        auto unit = *scene.world.find_army(scene.id);
        unit.comp = {101, 79, 0, 388};
        REQUIRE(scene.world.update_army(unit));
        Simulation simulation(scene.world, scene.config);
        install_army_rebel_orders(simulation);
        (void)simulation.tick();
        const auto control = pending<cmd::AdjustProvinceControl>(simulation);
        const auto unrest = pending<cmd::AdjustProvinceUnrest>(simulation);
        const auto decay = pending<cmd::ApplyArmyAttrition>(simulation);
        REQUIRE(control.size() == 1);
        REQUIRE(unrest.size() == 1);
        CHECK(control[0].province == unit.province);
        CHECK(control[0].delta == pat::core::Fixed32::from_int(-3));
        CHECK(unrest[0].delta == pat::core::Fixed32::from_int(2));
        REQUIRE(decay.size() == 1);
        REQUIRE(decay[0].entries.size() == 1);
        CHECK(decay[0].reason == cmd::AttritionReason::Supply);
        const auto& entry = decay[0].entries[0];
        CHECK(entry.loss == distribute_losses(*scene.config.army_rules, unit.comp, 8));
        CHECK(entry.morale_delta == 0);
        CHECK(entry.supply_x100 == unit.supply_x100);
        CHECK(entry.arrears == unit.pay_arrears_months);
        const auto& applied = simulation.tick();
        CHECK(applied.internal_commands.rejected == 0);
        REQUIRE(simulation.world().find_army(scene.id));
        CHECK(simulation.world().find_army(scene.id)->size() == 560);
        CHECK(simulation.world().find_army(scene.id)->morale_x100 == unit.morale_x100);
        CHECK(pending<cmd::ApplyArmyAttrition>(simulation).empty());
    }

    TEST_CASE("decay crosses the minimum exactly once and current undersized armies dissolve") {
        for (const auto count : {199U, 200U, 202U, 203U}) {
            RebelScene scene;
            scene.size(count);
            Simulation simulation(scene.world, scene.config);
            install_army_rebel_orders(simulation);
            (void)simulation.tick();
            const auto disbands = pending<cmd::DisbandArmy>(simulation);
            CHECK(disbands.size() == (count == 199 ? 1 : 0));
            const auto& report = simulation.tick();
            CHECK(report.internal_commands.rejected == 0);
            if (count == 203) {
                REQUIRE(simulation.world().find_army(scene.id));
                CHECK(simulation.world().find_army(scene.id)->size() == 200);
            } else {
                CHECK_FALSE(simulation.world().find_army(scene.id));
            }
            CHECK(simulation.pending_internal().empty());
        }
    }

    TEST_CASE("configured dissolution threshold also applies after monthly decay") {
        RebelScene scene;
        scene.size(301);
        scene.rules().rebels_dissolve_size = 300;
        Simulation simulation(scene.world, scene.config);
        install_army_rebel_orders(simulation);
        (void)simulation.tick();
        REQUIRE(pending<cmd::ApplyArmyAttrition>(simulation).size() == 1);
        REQUIRE(pending<cmd::DisbandArmy>(simulation).size() == 1);
        const auto& report = simulation.tick();
        CHECK(report.internal_commands.rejected == 0);
        CHECK_FALSE(simulation.world().find_army(scene.id));
    }

    TEST_CASE("24 calendar months dissolve armies on an edge, including an earlier arrival receipt") {
        RebelScene scene(Date::from_ymd(1705, 7, 12));
        scene.old(Date::from_ymd(1703, 7, 12));
        REQUIRE(scene.world.march_army(scene.id, ProvinceId(1), scene.world.today()));
        Simulation simulation(scene.world, scene.config);
        install_army_movement_system(simulation);
        install_army_rebel_orders(simulation);
        (void)simulation.tick();
        REQUIRE(pending<cmd::StepArmy>(simulation).size() == 1);
        const auto disbands = pending<cmd::DisbandArmy>(simulation);
        REQUIRE(disbands.size() == 1);
        CHECK(disbands[0].reason == cmd::ArmyDisbandReason::Dissolved);
        const auto& report = simulation.tick();
        CHECK(report.internal_commands.rejected == 0);
        CHECK_FALSE(simulation.world().find_army(scene.id));
    }

    TEST_CASE("age expiry waits for the anniversary day and clamps the last day of the month") {
        RebelScene scene(Date::from_ymd(1704, 2, 28));
        scene.old(Date::from_ymd(1703, 1, 31));
        scene.rules().rebels_max_months = 13;
        Simulation simulation(scene.world, scene.config);
        install_army_rebel_orders(simulation);
        (void)simulation.tick();
        CHECK(pending<cmd::DisbandArmy>(simulation).empty());
        (void)simulation.tick();
        REQUIRE(pending<cmd::DisbandArmy>(simulation).size() == 1);
    }

    TEST_CASE("natural dissolution returns only an unsieged rebel home fortress to its owner") {
        RebelScene scene(Date::from_ymd(1705, 7, 12));
        scene.old(Date::from_ymd(1703, 7, 12));
        REQUIRE(scene.world.move_army(scene.id, ProvinceId(1)));
        Fortress fort;
        fort.province = ProvinceId(0);
        fort.level = 2;
        fort.holder = FortHolder::Rebels;
        fort.garrison = 123;
        fort.garrison_max = 400;
        fort.stores_days = 37;
        fort.wall_pm = 731;
        fort.levy_cooldown_until = scene.world.today() + 40;
        bool besieged = false;
        bool present = true;
        SUBCASE("rebel home fortress") {}
        SUBCASE("owner home fortress") {
            fort.holder = FortHolder::Owner;
        }
        SUBCASE("no home fortress") {
            present = false;
        }
        SUBCASE("besieged rebel home fortress") {
            besieged = true;
        }
        if (present)
            REQUIRE(scene.world.set_fortress(fort));
        Siege siege;
        if (besieged) {
            auto besieger = *scene.world.find_army(scene.id);
            besieger.owner_kind = OwnerKind::Dynasty;
            besieger.owner = DynastyId(0);
            besieger.tag = ArmyTag::Regular;
            besieger.province = ProvinceId(0);
            const auto lead = scene.world.create_army(besieger);
            REQUIRE(lead);
            siege.province = ProvinceId(0);
            siege.besieger_kind = OwnerKind::Dynasty;
            siege.besieger = DynastyId(0);
            siege.lead_army = *lead;
            siege.started = scene.world.today();
            const auto id = scene.world.add_siege(siege);
            REQUIRE(id);
            siege.id = *id;
        }
        Simulation simulation(scene.world, scene.config);
        install_army_rebel_orders(simulation);
        (void)simulation.tick();
        const auto disbands = pending<cmd::DisbandArmy>(simulation);
        REQUIRE(disbands.size() == 1);
        CHECK(disbands[0].reason == cmd::ArmyDisbandReason::Dissolved);
        const auto& report = simulation.tick();
        CHECK(report.internal_commands.rejected == 0);
        CHECK_FALSE(simulation.world().find_army(scene.id));
        if (present) {
            if (!besieged)
                fort.holder = FortHolder::Owner;
            REQUIRE(simulation.world().find_fortress(ProvinceId(0)));
            CHECK(*simulation.world().find_fortress(ProvinceId(0)) == fort);
        } else {
            CHECK_FALSE(simulation.world().find_fortress(ProvinceId(0)));
        }
        CHECK_FALSE(simulation.world().find_fortress(ProvinceId(1)));
        if (besieged) {
            REQUIRE(simulation.world().find_siege(siege.id));
            CHECK(*simulation.world().find_siege(siege.id) == siege);
        }
        CHECK(simulation.pending_internal().empty());
    }

    TEST_CASE("weekly merging keeps the oldest army and never extends its lifetime") {
        RebelScene scene(move_slot(2));
        auto older = *scene.world.find_army(scene.id);
        older.raised_on = scene.world.today() - 50;
        const auto older_id = scene.world.create_army(older);
        REQUIRE(older_id);
        Simulation simulation(scene.world, scene.config);
        install_army_rebel_orders(simulation);
        (void)simulation.tick();
        const auto merges = pending<cmd::MergeArmies>(simulation);
        REQUIRE(merges.size() == 1);
        CHECK(merges[0].into == *older_id);
        CHECK(merges[0].from == scene.id);
        const auto& report = simulation.tick();
        CHECK(report.internal_commands.rejected == 0);
        REQUIRE(simulation.world().find_army(*older_id));
        CHECK(simulation.world().find_army(*older_id)->raised_on == older.raised_on);
        CHECK(simulation.world().find_army(*older_id)->size() == 4000);
        CHECK_FALSE(simulation.world().find_army(scene.id));
    }

    TEST_CASE("merge size limits and nonidle armies prevent merge receipts") {
        RebelScene scene(move_slot(2));
        const auto other = scene.world.create_army(*scene.world.find_army(scene.id));
        REQUIRE(other);
        SUBCASE("combined size exceeds configured limit") {
            scene.rules().limits_max_size = 3000;
        }
        SUBCASE("partner is moving") {
            REQUIRE(scene.world.march_army(*other, ProvinceId(1), scene.world.today() + 3));
        }
        Simulation simulation(scene.world, scene.config);
        install_army_rebel_orders(simulation);
        (void)simulation.tick();
        CHECK(pending<cmd::MergeArmies>(simulation).empty());
    }

    TEST_CASE("movement uses the 28 day weekly slot, size threshold, unrest, and idle state") {
        RebelScene scene(move_slot(2));
        scene.size(400);
        scene.restless();
        bool expected = true;
        SUBCASE("threshold met") {}
        SUBCASE("too small") {
            scene.size(399);
            expected = false;
        }
        SUBCASE("unrest below threshold") {
            scene.world.economy_columns_mut().unrest[1] = pat::core::Fixed32::from_int(59);
            expected = false;
        }
        SUBCASE("already moving") {
            REQUIRE(scene.world.march_army(scene.id, ProvinceId(1), scene.world.today() + 3));
            expected = false;
        }
        SUBCASE("contested") {
            auto enemy = *scene.world.find_army(scene.id);
            enemy.owner_kind = OwnerKind::Dynasty;
            enemy.owner = DynastyId(0);
            enemy.tag = ArmyTag::Regular;
            enemy.comp = {1000, 0, 0, 0};
            REQUIRE(scene.world.create_army(enemy));
            expected = false;
        }
        Simulation simulation(scene.world, scene.config);
        install_army_rebel_orders(simulation);
        (void)simulation.tick();
        const auto moves = pending<cmd::OrderMove>(simulation);
        REQUIRE(moves.size() == (expected ? 1 : 0));
        if (expected) {
            CHECK(moves[0].target == ProvinceId(1));
            const auto& report = simulation.tick();
            CHECK(report.internal_commands.rejected == 0);
            CHECK(simulation.world().find_army(scene.id)->pos_kind == PosKind::OnEdge);
        }
    }

    TEST_CASE("a weekly day outside the 28 day slot leaves an army standing") {
        RebelScene scene(move_slot(2) + 7);
        scene.restless();
        Simulation simulation(scene.world, scene.config);
        install_army_rebel_orders(simulation);
        (void)simulation.tick();
        CHECK(pending<cmd::OrderMove>(simulation).empty());
    }

    TEST_CASE("earlier supply receipts determine monthly decay and do not resurrect losses or supply") {
        RebelScene scene;
        scene.size(1000);
        cmd::AttritionEntry supplied{scene.id, {100, 0, 0, 0}, -150, 4500, 0, 0, 0};
        Simulation simulation(scene.world, scene.config);
        simulation.add_system(std::make_unique<EarlierReceipts>(std::vector<Command>{
            {{}, cmd::ApplyArmyAttrition{ProvinceId(0), cmd::AttritionReason::Supply, {supplied}}}}));
        install_army_rebel_orders(simulation);
        (void)simulation.tick();
        const auto receipts = pending<cmd::ApplyArmyAttrition>(simulation);
        REQUIRE(receipts.size() == 2);
        REQUIRE(receipts[1].entries.size() == 1);
        CHECK(army_size(receipts[1].entries[0].loss) == 13);
        CHECK(receipts[1].entries[0].supply_x100 == 4500);
        const auto& report = simulation.tick();
        CHECK(report.internal_commands.rejected == 0);
        const auto* after = simulation.world().find_army(scene.id);
        REQUIRE(after);
        CHECK(after->size() == 887);
        CHECK(after->supply_x100 == 4500);
        CHECK(after->morale_x100 == 7850);
    }

    TEST_CASE("a prior receipt that dissolves the army produces no duplicate decay or disband") {
        RebelScene scene;
        scene.size(200);
        const cmd::AttritionEntry supplied{scene.id, {1, 0, 0, 0}, 0, 4500, 0, 0, 0};
        Simulation simulation(scene.world, scene.config);
        simulation.add_system(std::make_unique<EarlierReceipts>(std::vector<Command>{
            {{}, cmd::ApplyArmyAttrition{ProvinceId(0), cmd::AttritionReason::Supply, {supplied}}}}));
        install_army_rebel_orders(simulation);
        (void)simulation.tick();
        CHECK(simulation.pending_internal().size() == 1);
        const auto& report = simulation.tick();
        CHECK(report.internal_commands.rejected == 0);
        CHECK_FALSE(simulation.world().find_army(scene.id));
    }
}
