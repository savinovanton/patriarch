#include "pat/sim/army/commands.hpp"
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
std::vector<Occurrence>
collect(World& world, const CommandLog& log, std::span<const ArmyChange> changes = {}) {
    Dispatcher dispatcher(std::make_shared<EventSet>(), Catalog::engine());
    dispatcher.begin(world);
    dispatcher.collect_occurrences(world, log.entries(), {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, changes);
    std::vector<Occurrence> result;
    for (const auto& occurrence : dispatcher.occurrences())
        if (occurrence.action == action::kArmyRaised || occurrence.action == action::kArmyDisbanded ||
            occurrence.action == action::kArmyUnreliable)
            result.push_back(occurrence);
    return result;
}

void append(CommandLog& log, const World& world, Command command, Rejection outcome = Rejection::None) {
    log.append({world.today(), CommandSource::Internal, outcome, std::move(command)});
}

void check_roots(const Occurrence& occurrence, ProvinceId province, DynastyId owner) {
    CHECK(occurrence.root_count == 2);
    CHECK(occurrence.roots[0] == Scope::make(ScopeKind::Province, province.value()));
    CHECK(occurrence.roots[1] == (owner.valid() ? Scope::make(ScopeKind::Dynasty, owner.value()) : Scope{}));
    CHECK(occurrence.param2 == 0);
}
}  // namespace

TEST_SUITE("army unit events") {
    TEST_CASE("unit action metadata preserves documented role order and provided commander") {
        const auto catalog = Catalog::engine();
        const std::array names{"on_army_raised", "on_army_disbanded", "on_army_unreliable"};
        const std::array<std::uint16_t, 3> codes{134, 135, 136};
        CHECK(action::kArmyRaised == codes[0]);
        CHECK(action::kArmyDisbanded == codes[1]);
        CHECK(action::kArmyUnreliable == codes[2]);
        for (std::size_t i = 0; i < names.size(); ++i) {
            const auto* entry = catalog.find_on_action(names[i]);
            REQUIRE(entry);
            CHECK(entry->code == codes[i]);
            CHECK(catalog.find_on_action_code(codes[i]) == entry);
            REQUIRE(entry->roles.size() == 2);
            CHECK(entry->roles[0].name == "province");
            CHECK(entry->roles[0].kind == ScopeKind::Province);
            CHECK(entry->roles[1].name == "owner");
            CHECK(entry->roles[1].kind == ScopeKind::Dynasty);
            if (i == 0) {
                REQUIRE(entry->provides.size() == 1);
                CHECK(entry->provides[0].name == "commander");
                CHECK(entry->provides[0].kind == ScopeKind::Character);
            } else {
                CHECK(entry->provides.empty());
            }
            CHECK(entry->pulse == PulseKind::None);
            CHECK_FALSE(entry->reserved);
            CHECK_FALSE(entry->dormant);
        }
    }

    TEST_CASE("levy receipts use its real muster province and retain identity through removal") {
        MovementFixture f;
        REQUIRE(f.world.set_group_size(ProvinceId(0), economy::Group::Nobility, 120));
        REQUIRE(f.world.set_group_size(ProvinceId(2), economy::Group::Nobility, 500));
        CharacterInit init;
        init.dynasty = DynastyId(0);
        init.birth_date = Date::from_ymd(1663, 10, 1);
        init.skills[static_cast<std::size_t>(Skill::Martial)] = pat::core::Fixed32::from_int(8);
        const auto leader = f.world.create_character(init);
        REQUIRE(leader.valid());
        const Command raise{
            DynastyId(0),
            cmd::RaiseArmy{OwnerKind::Dynasty, DynastyId(0), ProvinceId(0), ArmyTag::Levy, {}, leader}};
        CommandLog log;
        CommandChanges changes;
        const auto raised = process_commands(
            f.world, {&raise, 1}, CommandSource::Internal, log, f.content(), nullptr, nullptr, &changes);
        REQUIRE(raised.applied == 1);
        REQUIRE(changes.army_changes.size() == 1);
        const auto& creation = changes.army_changes.front();
        CHECK(creation.kind == ArmyChange::Kind::Raised);
        CHECK(creation.command_index == 0);
        CHECK(creation.province == ProvinceId(2));
        CHECK(creation.owner == DynastyId(0));
        CHECK(creation.commander == leader);
        CHECK(creation.value == static_cast<std::uint8_t>(ArmyTag::Levy));
        const auto id = f.world.army().armies.back().id;
        const Command disband{DynastyId(0), cmd::DisbandArmy{id, cmd::ArmyDisbandReason::Owner}};
        const auto removed = process_commands(
            f.world, {&disband, 1}, CommandSource::Internal, log, f.content(), nullptr, nullptr, &changes);
        REQUIRE(removed.applied == 1);
        CHECK_FALSE(f.world.find_army(id));
        REQUIRE(changes.army_changes.size() == 2);
        const auto& removal = changes.army_changes.back();
        CHECK(removal.kind == ArmyChange::Kind::Disbanded);
        CHECK(removal.command_index == 1);
        CHECK(removal.province == ProvinceId(2));
        CHECK(removal.owner == DynastyId(0));
        const auto occurrences = collect(f.world, log, changes.army_changes);
        REQUIRE(occurrences.size() == 2);
        CHECK(occurrences[0].action == action::kArmyRaised);
        CHECK(occurrences[0].param == static_cast<int>(ArmyTag::Levy));
        CHECK(occurrences[0].provided[0] == Scope::make(ScopeKind::Character, leader.value()));
        CHECK(occurrences[1].action == action::kArmyDisbanded);
        CHECK(occurrences[1].param == static_cast<int>(cmd::ArmyDisbandReason::Owner));
        for (const auto& occurrence : occurrences)
            check_roots(occurrence, ProvinceId(2), DynastyId(0));
        for (const auto scope : occurrences[1].provided)
            CHECK(scope == Scope{});
        CHECK(collect(f.world, log).empty());
    }

    TEST_CASE("pay receipts announce only the first actual unreliable flag transition") {
        MovementFixture f;
        cmd::AttritionEntry entry;
        entry.army = f.id;
        entry.supply_x100 = 9000;
        entry.arrears = 5;
        entry.flags_set = kArmyUnreliable;
        const cmd::ApplyArmyAttrition batch{ProvinceId(0), cmd::AttritionReason::Pay, {entry}};
        CommandLog log;
        CommandChanges changes;
        for (std::size_t index = 0; index < 2; ++index) {
            army::apply_command(f.world, batch, f.content(), {&changes, index});
            append(log, f.world, {{}, batch});
        }
        REQUIRE(changes.army_changes.size() == 1);
        CHECK(changes.army_changes[0].kind == ArmyChange::Kind::Unreliable);
        CHECK(changes.army_changes[0].command_index == 0);
        CHECK(changes.army_changes[0].value == 5);
        const auto occurrences = collect(f.world, log, changes.army_changes);
        REQUIRE(occurrences.size() == 1);
        CHECK(occurrences[0].action == action::kArmyUnreliable);
        CHECK(occurrences[0].param == 5);
        check_roots(occurrences[0], ProvinceId(0), DynastyId(0));
        for (const auto scope : occurrences[0].provided)
            CHECK(scope == Scope{});
    }

    TEST_CASE("crown and rebel removals preserve province without inventing dynasty roots") {
        for (const auto owner_kind : {OwnerKind::Crown, OwnerKind::Rebels}) {
            MovementFixture f;
            auto row = *f.world.find_army(f.id);
            row.owner_kind = owner_kind;
            row.owner = {};
            row.tag = owner_kind == OwnerKind::Rebels ? ArmyTag::Insurgents : ArmyTag::Regular;
            const auto id = f.world.create_army(row);
            REQUIRE(id);
            const cmd::DisbandArmy disband{*id, cmd::ArmyDisbandReason::Dissolved};
            CommandChanges changes;
            army::apply_command(f.world, disband, f.content(), {&changes, 0});
            CommandLog log;
            append(log, f.world, {{}, disband});
            REQUIRE(changes.army_changes.size() == 1);
            CHECK_FALSE(changes.army_changes[0].owner.valid());
            const auto occurrences = collect(f.world, log, changes.army_changes);
            REQUIRE(occurrences.size() == 1);
            CHECK(occurrences[0].action == action::kArmyDisbanded);
            check_roots(occurrences[0], ProvinceId(0), {});
        }
    }

    TEST_CASE("stale rejected and mismatched records never hide a later valid boundary") {
        MovementFixture f;
        CommandLog log;
        append(log, f.world, {{}, cmd::DisbandArmy{9999}}, Rejection::UnknownEntity);
        append(log, f.world, {{}, cmd::SetAiOptions{}});
        append(log, f.world, {{}, cmd::DisbandArmy{f.id}});
        // Side records follow command execution order, including rejected and unmatched boundaries.
        const std::array changes{
            ArmyChange{0, ArmyChange::Kind::Disbanded, ProvinceId(0), DynastyId(0), {}, 1},
            ArmyChange{0, ArmyChange::Kind::Disbanded, ProvinceId(0), DynastyId(0), {}, 1},
            ArmyChange{1, ArmyChange::Kind::Disbanded, ProvinceId(0), DynastyId(0), {}, 1},
            ArmyChange{2, ArmyChange::Kind::Disbanded, ProvinceId(2), DynastyId(1), {}, 1},
            ArmyChange{99, ArmyChange::Kind::Disbanded, ProvinceId(0), DynastyId(0), {}, 1}};
        const auto occurrences = collect(f.world, log, changes);
        REQUIRE(occurrences.size() == 1);
        CHECK(occurrences[0].action == action::kArmyDisbanded);
        CHECK(occurrences[0].param == 1);
        check_roots(occurrences[0], ProvinceId(2), DynastyId(1));
    }
}
