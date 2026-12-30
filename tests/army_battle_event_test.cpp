#include "pat/sim/command_changes.hpp"
#include "pat/sim/events/dispatch.hpp"

#include <doctest/doctest.h>

#include <array>
#include <memory>
#include <vector>

#include "army_battle_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;
using namespace pat::sim::events;
using pat::test::army::MovementFixture;

namespace {
std::vector<Occurrence> collect(World& world, const CommandLog& log) {
    Dispatcher dispatcher(std::make_shared<EventSet>(), Catalog::engine());
    dispatcher.begin(world);
    dispatcher.collect_occurrences(world, log.entries());
    std::vector<Occurrence> result;
    for (const auto& occurrence : dispatcher.occurrences())
        if (occurrence.action == action::kBattleResolved || occurrence.action == action::kCommanderFate)
            result.push_back(occurrence);
    return result;
}

void append(CommandLog& log,
            const World& world,
            std::shared_ptr<const BattleReport> report,
            Rejection outcome = Rejection::None) {
    log.append(
        {world.today(), CommandSource::Internal, outcome, {{}, cmd::ResolveBattle{std::move(report)}}});
}

BattleReport report() {
    BattleReport result;
    result.seq = 27;
    result.province = ProvinceId(2);
    result.sides[0].owner_kind = OwnerKind::Dynasty;
    result.sides[0].owner = DynastyId(0);
    result.sides[1].owner_kind = OwnerKind::Dynasty;
    result.sides[1].owner = DynastyId(1);
    return result;
}

CharacterId commander(World& world, DynastyId dynasty) {
    CharacterInit init;
    init.dynasty = dynasty;
    init.birth_date = Date::from_ymd(1663, 10, 1);
    const auto id = world.create_character(init);
    REQUIRE(id.valid());
    return id;
}

Scope person(CharacterId id) {
    return Scope::make(ScopeKind::Character, id.value());
}
}  // namespace

TEST_SUITE("army battle events") {
    TEST_CASE("battle and commander action metadata exposes the documented roots and scopes") {
        const auto catalog = Catalog::engine();
        CHECK(action::kBattleResolved == 130);
        CHECK(action::kCommanderFate == 137);
        const auto* battle = catalog.find_on_action("on_battle_resolved");
        REQUIRE(battle);
        CHECK(battle->code == 130);
        CHECK(catalog.find_on_action_code(130) == battle);
        REQUIRE(battle->roles.size() == 1);
        CHECK(battle->roles[0].name == "province");
        CHECK(battle->roles[0].kind == ScopeKind::Province);
        REQUIRE(battle->provides.size() == 4);
        const std::array names{"attacker_house", "defender_house", "winner_commander", "loser_commander"};
        const std::array kinds{
            ScopeKind::Dynasty, ScopeKind::Dynasty, ScopeKind::Character, ScopeKind::Character};
        for (std::size_t i = 0; i < names.size(); ++i) {
            CHECK(battle->provides[i].name == names[i]);
            CHECK(battle->provides[i].kind == kinds[i]);
        }
        const auto* fate = catalog.find_on_action("on_commander_fate");
        REQUIRE(fate);
        CHECK(fate->code == 137);
        CHECK(catalog.find_on_action_code(137) == fate);
        REQUIRE(fate->roles.size() == 2);
        CHECK(fate->roles[0].name == "commander");
        CHECK(fate->roles[0].kind == ScopeKind::Character);
        CHECK(fate->roles[1].name == "house");
        CHECK(fate->roles[1].kind == ScopeKind::Dynasty);
        REQUIRE(fate->provides.size() == 1);
        CHECK(fate->provides[0].name == "province");
        CHECK(fate->provides[0].kind == ScopeKind::Province);
        for (const auto* entry : {battle, fate}) {
            CHECK(entry->pulse == PulseKind::None);
            CHECK_FALSE(entry->reserved);
            CHECK_FALSE(entry->dormant);
        }
    }

    TEST_CASE("accepted reports preserve both winners and every battle kind without consulting battle log") {
        MovementFixture f;
        const auto attacker = commander(f.world, DynastyId(0));
        const auto defender = commander(f.world, DynastyId(1));
        for (const auto kind : {BattleKind::Field, BattleKind::Assault, BattleKind::Relief}) {
            for (std::uint8_t winner = 0; winner < 2; ++winner) {
                auto receipt = report();
                receipt.kind = kind;
                receipt.winner_side = winner;
                receipt.sides[0].commander = attacker;
                receipt.sides[1].commander = defender;
                CommandLog log;
                append(log, f.world, std::make_shared<const BattleReport>(receipt));
                const auto occurrences = collect(f.world, log);
                REQUIRE(occurrences.size() == 1);
                const auto& occurrence = occurrences.front();
                CHECK(occurrence.action == action::kBattleResolved);
                CHECK(occurrence.root_count == 1);
                CHECK(occurrence.roots[0] == Scope::make(ScopeKind::Province, 2));
                CHECK(occurrence.provided[0] == Scope::make(ScopeKind::Dynasty, 0));
                CHECK(occurrence.provided[1] == Scope::make(ScopeKind::Dynasty, 1));
                CHECK(occurrence.provided[2] == person(winner == 0 ? attacker : defender));
                CHECK(occurrence.provided[3] == person(winner == 0 ? defender : attacker));
                CHECK(occurrence.param == winner + 256 * static_cast<int>(kind));
                CHECK(occurrence.param2 == receipt.seq);
            }
        }
    }

    TEST_CASE("rejected and absent reports are ignored without hiding a later accepted receipt") {
        MovementFixture f;
        auto receipt = report();
        receipt.sides[0].commander = commander(f.world, DynastyId(0));
        receipt.sides[0].fate = CommanderFate::Killed;
        const auto payload = std::make_shared<const BattleReport>(receipt);
        CommandLog log;
        append(log, f.world, payload, Rejection::InvalidState);
        append(log, f.world, {});
        CHECK(collect(f.world, log).empty());
        append(log, f.world, payload);
        const auto occurrences = collect(f.world, log);
        REQUIRE(occurrences.size() == 2);
        CHECK(occurrences[0].action == action::kBattleResolved);
        CHECK(occurrences[1].action == action::kCommanderFate);
    }

    TEST_CASE("each wounded or killed commander signals its own actual dynasty and province") {
        MovementFixture f;
        auto receipt = report();
        receipt.sides[0].commander = commander(f.world, DynastyId(1));
        receipt.sides[1].commander = commander(f.world, DynastyId(0));
        receipt.sides[0].fate = CommanderFate::Wounded;
        receipt.sides[1].fate = CommanderFate::Killed;
        CommandLog log;
        append(log, f.world, std::make_shared<const BattleReport>(receipt));
        const auto occurrences = collect(f.world, log);
        REQUIRE(occurrences.size() == 3);
        CHECK(occurrences[0].action == action::kBattleResolved);
        for (std::size_t side = 0; side < 2; ++side) {
            const auto& occurrence = occurrences[side + 1];
            CHECK(occurrence.action == action::kCommanderFate);
            CHECK(occurrence.root_count == 2);
            CHECK(occurrence.roots[0] == person(receipt.sides[side].commander));
            CHECK(occurrence.roots[1] == Scope::make(ScopeKind::Dynasty, side == 0 ? 1 : 0));
            CHECK(occurrence.provided[0] == Scope::make(ScopeKind::Province, 2));
            for (std::size_t i = 1; i < occurrence.provided.size(); ++i)
                CHECK(occurrence.provided[i] == Scope{});
            CHECK(occurrence.param == static_cast<int>(receipt.sides[side].fate));
            CHECK(occurrence.param2 == 0);
        }
    }

    TEST_CASE("crown and rebels get no invented battle house and only existing injured commanders signal") {
        MovementFixture f;
        auto receipt = report();
        receipt.sides[0].owner_kind = OwnerKind::Crown;
        receipt.sides[1].owner_kind = OwnerKind::Rebels;
        receipt.sides[0].commander = commander(f.world, DynastyId(1));
        receipt.sides[0].fate = CommanderFate::Wounded;
        receipt.sides[1].fate = CommanderFate::Killed;
        for (const auto absent : {CharacterId{}, CharacterId(99999)}) {
            receipt.sides[1].commander = absent;
            CommandLog log;
            append(log, f.world, std::make_shared<const BattleReport>(receipt));
            const auto occurrences = collect(f.world, log);
            REQUIRE(occurrences.size() == 2);
            CHECK(occurrences[0].action == action::kBattleResolved);
            CHECK(occurrences[0].provided[0] == Scope{});
            CHECK(occurrences[0].provided[1] == Scope{});
            CHECK(occurrences[1].action == action::kCommanderFate);
            CHECK(occurrences[1].roots[0] == person(receipt.sides[0].commander));
            CHECK(occurrences[1].roots[1] == Scope::make(ScopeKind::Dynasty, 1));
        }
        receipt.sides[0].fate = CommanderFate::Unharmed;
        CommandLog log;
        append(log, f.world, std::make_shared<const BattleReport>(receipt));
        const auto occurrences = collect(f.world, log);
        REQUIRE(occurrences.size() == 1);
        CHECK(occurrences[0].action == action::kBattleResolved);
    }
}
