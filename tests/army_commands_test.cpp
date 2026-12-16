#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/invariants.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/economy/recruits.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <limits>

#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;
using pat::core::Fixed32;
using pat::core::StringId;
namespace {
using D = ArmyDenial;
const ArmyRules& rules() {
    static const auto r = ArmyRules::defaults();
    return r;
}
Owner house() {
    return {OwnerKind::Dynasty, DynastyId(0)};
}
World world(bool enabled = true) {
    World w(Date::from_ymd(1703, 1, 1), 7);
    REQUIRE(w.enable_dynasty_mode());
    for (std::uint32_t d = 0; d < 2; ++d) {
        REQUIRE(w.create_dynasty(StringId(1 + d)) == DynastyId(d));
    }
    for (std::uint32_t p = 0; p < 3; ++p) {
        REQUIRE(w.create_province(StringId(10 + p), DynastyId(p == 2 ? 1 : 0), Fixed32::from_int(100)) ==
                ProvinceId(p));
    }
    REQUIRE(w.enable_economy());
    if (enabled)
        REQUIRE(w.enable_army(ProvinceId(2)));
    for (std::uint32_t p = 0; p < 3; ++p) {
        (void)w.set_group_size(ProvinceId(p), economy::Group::Peasants, 8000);
        (void)w.set_group_size(ProvinceId(p), economy::Group::Nobility, p == 0 ? 120 : 250);
    }
    REQUIRE(w.set_initial_treasury(economy::AccountRef::of(DynastyId(0)), 10'000'000));
    REQUIRE(w.set_initial_treasury(economy::AccountRef::crown(), 10'000'000));
    REQUIRE(w.add_manpower(house(), 20'000) == 20'000);
    return w;
}
cmd::RaiseArmy regular() {
    return {OwnerKind::Dynasty, DynastyId(0), ProvinceId(0), ArmyTag::Regular, {1500, 300, 0, 0}, {}, 0};
}
ArmyId standing(World& w, Composition comp = {2000, 0, 0, 0}) {
    Army row;
    row.owner_kind = OwnerKind::Dynasty;
    row.owner = DynastyId(0);
    row.tag = ArmyTag::Regular;
    row.pos_kind = PosKind::InProvince;
    row.province = row.home = ProvinceId(0);
    row.comp = comp;
    row.quality = 55;
    row.morale_x100 = 8000;
    row.supply_x100 = 10000;
    row.raised_on = w.today();
    const auto id = w.create_army(row);
    REQUIRE(id);
    return *id;
}
CharacterId commander(World& w, DynastyId dynasty = DynastyId(0)) {
    CharacterInit init;
    init.dynasty = dynasty;
    init.birth_date = Date::from_ymd(1670, 1, 1);
    init.sex = Sex::Male;
    init.skills[static_cast<std::size_t>(Skill::Martial)] = Fixed32::from_int(8);
    const auto id = w.create_character(init);
    REQUIRE(id.valid());
    return id;
}
void has(const Denials& denials, D code) {
    CHECK(std::ranges::any_of(denials, [code](const Denial& d) { return d.code == code; }));
}
void execute(World& w, const Command& c, CommandSource source = CommandSource::External) {
    REQUIRE(validate(w, c));
    CommandLog log;
    const auto stats = process_commands(w, {&c, 1}, source, log);
    REQUIRE(stats.rejected == 0);
    REQUIRE(stats.applied == 1);
    REQUIRE(log.size() == 1);
}
std::uint64_t people(const World& w) {
    std::uint64_t n = w.manpower(house());
    for (const auto& a : w.army().armies)
        n += a.size();
    return n;
}
}  // namespace

TEST_SUITE("army commands") {
    TEST_CASE("RaiseArmy debits one ledger posting and one reserve, uses canonical training plan") {
        auto w = world();
        const auto c = regular();
        const auto plan = plan_raise(w, rules(), c);
        CHECK(plan.equipment_kop == 720000);
        CHECK(plan.training_days == 120);
        const auto before = people(w);
        execute(w, {DynastyId(0), c});
        const auto& row = *w.find_army(1);
        CHECK(row.comp == c.comp);
        CHECK(row.quality == 30);
        CHECK(row.flags == kArmyTraining);
        CHECK(row.ready_on == w.today() + 120);
        CHECK(w.manpower(house()) == 18200);
        CHECK(w.economy().accounts.open_line(*w.resolve_account(economy::AccountRef::of(DynastyId(0))),
                                             economy::LedgerCode::ArmyUpkeep) == -720000);
        CHECK(w.treasury(economy::AccountRef::of(DynastyId(0))) == 9280000);
        CHECK(people(w) == before);
        auto training = check_split(w, rules(), nullptr, DynastyId(0), {1, {500, 0, 0, 0}, {}});
        has(training, D::Training);
        execute(w, {DynastyId(0), cmd::DisbandArmy{1}});
        CHECK(w.manpower(house()) == 20000);
        CHECK(people(w) == before);
        CHECK(w.treasury(economy::AccountRef::of(DynastyId(0))) == 9280000);
        pat::test::require_valid(w);
    }
    TEST_CASE("raise eligibility returns every denial without changing the world") {
        auto w = world();
        auto c = regular();
        c.comp = {40001, 0, 0, 0};
        c.province = ProvinceId(2);
        c.commander = CharacterId(99);
        const auto hash = w.compute_hash();
        const auto out = check_raise(w, rules(), nullptr, DynastyId(1), c);
        for (auto code : {D::NotOwner,
                          D::SizeTooLarge,
                          D::NoManpower,
                          D::NotOwnProvince,
                          D::CommanderUnknown,
                          D::CannotAfford})
            has(out, code);
        CHECK(verdict(out).error().code == static_cast<std::uint16_t>(D::NotOwner));
        CommandLog log;
        const Command command{DynastyId(1), c};
        CHECK(process_commands(w, {&command, 1}, CommandSource::External, log).rejected == 1);
        CHECK(w.compute_hash() == hash);
        auto off = world(false);
        has(check_raise(off, rules(), nullptr, DynastyId(0), regular()), D::ArmyOff);
        c = regular();
        c.comp = {};
        has(check_raise(w, rules(), nullptr, DynastyId(0), c), D::EmptyArmy);
        has(check_raise(w, rules(), nullptr, DynastyId(0), c), D::SizeTooSmall);
        c = regular();
        c.province = ProvinceId(99);
        has(check_raise(w, rules(), nullptr, DynastyId(0), c), D::UnknownProvince);
        c = regular();
        c.tag = ArmyTag::Guard;
        has(check_raise(w, rules(), nullptr, DynastyId(0), c), D::TagNotAllowed);
        c = regular();
        c.owner_kind = OwnerKind::Bloc;
        has(check_raise(w, rules(), nullptr, {}, c), D::BadArgument);
        c = regular();
        c.flags = 2;
        has(check_raise(w, rules(), nullptr, DynastyId(0), c), D::BadArgument);
        c = regular();
        c.flags = cmd::kRaiseArmyFree;
        has(check_raise(w, rules(), nullptr, DynastyId(0), c), D::NotSystem);
        auto limited = rules();
        limited.limits_world = limited.limits_dynasty = 1;
        (void)standing(w);
        has(check_raise(w, limited, nullptr, DynastyId(0), regular()), D::WorldArmyLimit);
        has(check_raise(w, limited, nullptr, DynastyId(0), regular()), D::OwnerArmyLimit);
    }
    TEST_CASE("levy selects the largest noble source, has exact mix, cooldown and no resource debit") {
        auto w = world();
        auto c = regular();
        c.tag = ArmyTag::Levy;
        c.comp = {std::numeric_limits<std::uint32_t>::max(), 0, 0, 0};
        const auto plan = plan_raise(w, rules(), c);
        CHECK(plan.province == ProvinceId(1));
        CHECK(plan.comp == Composition{0, 333, 0, 777});
        const auto population = w.population_persons(ProvinceId(0)) + w.population_persons(ProvinceId(1));
        const auto mood = w.economy().groups.mood[0];
        execute(w, {DynastyId(0), c});
        const auto& row = *w.find_army(1);
        CHECK(row.province == ProvinceId(1));
        CHECK(row.home == ProvinceId(1));
        CHECK(row.quality == 20);
        CHECK(row.morale_x100 == 7000);
        CHECK(row.levy_until == w.today() + 90);
        CHECK(w.economy().groups.mood[0] == mood - Fixed32::from_int(8));
        CHECK(w.find_fortress(ProvinceId(0))->levy_cooldown_until == w.today() + 180);
        CHECK(w.find_fortress(ProvinceId(1))->levy_cooldown_until == w.today() + 180);
        has(check_raise(w, rules(), nullptr, DynastyId(0), c), D::LevyCooldown);
        has(check_raise(w, rules(), nullptr, DynastyId(0), c), D::LevyNoNobles);
        execute(w, {DynastyId(0), cmd::DisbandArmy{1}});
        CHECK(w.manpower(house()) == 20000);
        CHECK(w.treasury(economy::AccountRef::of(DynastyId(0))) == 10000000);
        CHECK(w.population_persons(ProvinceId(0)) + w.population_persons(ProvinceId(1)) == population);
        pat::test::require_valid(w);
    }
    TEST_CASE("merge and split preserve composition, weighted values and assigned commanders") {
        auto w = world();
        const auto first = commander(w);
        const auto second = commander(w);
        auto a = standing(w, {1500, 500, 0, 0});
        auto b = standing(w, {500, 0, 500, 0});
        auto changed = *w.find_army(b);
        changed.quality = 25;
        changed.experience = 30;
        changed.morale_x100 = 5000;
        REQUIRE(w.update_army(changed));
        execute(w, {DynastyId(0), cmd::AssignCommander{a, first}});
        execute(w, {DynastyId(0), cmd::AssignCommander{b, second}});
        const auto total = people(w);
        execute(w, {DynastyId(0), cmd::MergeArmies{a, b}});
        CHECK(w.find_army(b) == nullptr);
        CHECK(w.find_army(a)->commander == first);
        CHECK(w.find_army(a)->quality == 45);
        CHECK(w.find_army(a)->experience == 10);
        CHECK(w.find_army(a)->morale_x100 == 7000);
        CHECK(people(w) == total);
        execute(w, {DynastyId(0), cmd::SplitArmy{a, {500, 0, 500, 0}, second}});
        CHECK(w.find_army(3)->commander == second);
        CHECK(w.find_army(a)->commander == first);
        CHECK(w.find_army(a)->comp == Composition{1500, 500, 0, 0});
        CHECK(people(w) == total);
        CHECK(w.find_army(3)->quality == 45);
        CHECK(w.find_army(3)->home == w.find_army(a)->home);
        execute(w, {DynastyId(0), cmd::AssignCommander{a, {}}});
        CHECK_FALSE(w.find_army(a)->commander.valid());
        pat::test::require_valid(w);
        CHECK(check_army_invariants(w, rules()).empty());
    }
    TEST_CASE("merging into a leaderless army releases the other commander") {
        auto w = world();
        auto a = standing(w);
        auto b = standing(w);
        auto person = commander(w);
        REQUIRE(w.assign_army_commander(b, person));
        execute(w, {DynastyId(0), cmd::MergeArmies{a, b}});
        CHECK_FALSE(w.find_army(a)->commander.valid());
        CHECK(check_commander(w, rules(), nullptr, house(), person).empty());
    }
    TEST_CASE("army and commander rejection coverage") {
        auto w = world();
        auto a = standing(w);
        auto b = standing(w);
        auto person = commander(w);
        has(check_assign(w, rules(), nullptr, DynastyId(0), {99, person}), D::UnknownArmy);
        has(check_assign(w, rules(), nullptr, DynastyId(1), {a, person}), D::NotOwner);
        has(check_commander(w, rules(), nullptr, house(), CharacterId(99)), D::CommanderUnknown);
        auto other = commander(w, DynastyId(1));
        has(check_commander(w, rules(), nullptr, house(), other), D::CommanderInvalid);
        w.set_character_skill(person, Skill::Martial, Fixed32::from_int(3));
        has(check_commander(w, rules(), nullptr, house(), person), D::CommanderInvalid);
        w.set_character_skill(person, Skill::Martial, Fixed32::from_int(4));
        REQUIRE(w.assign_army_commander(b, person));
        has(check_assign(w, rules(), nullptr, DynastyId(0), {a, person}), D::CommanderBusy);
        has(check_commander(w, rules(), nullptr, {OwnerKind::Crown, {}}, other), D::CommanderNotOffice);
        has(check_merge(w, rules(), DynastyId(0), {a, a}), D::BadArgument);
        REQUIRE(w.move_army(b, ProvinceId(1)));
        has(check_merge(w, rules(), DynastyId(0), {a, b}), D::DifferentProvince);
        has(check_split(w, rules(), nullptr, DynastyId(0), {a, {100, 0, 0, 0}, {}}), D::SizeTooSmall);
        has(check_split(w, rules(), nullptr, DynastyId(0), {a, {0, 500, 0, 0}, {}}), D::BadArgument);
        auto row = *w.find_army(a);
        row.flags = kArmyUnreliable;
        REQUIRE(w.update_army(row));
        has(check_merge(w, rules(), DynastyId(0), {a, b}), D::Unreliable);
        row.flags = kArmyResting;
        row.ready_on = w.today() + 10;
        REQUIRE(w.update_army(row));
        has(check_split(w, rules(), nullptr, DynastyId(0), {a, {500, 0, 0, 0}, {}}), D::Resting);
        has(check_disband(w, rules(), DynastyId(0), {a, cmd::ArmyDisbandReason::Event}), D::NotSystem);
        has(check_disband(w, rules(), {}, {a, cmd::ArmyDisbandReason::Expired}), D::BadArgument);
        has(check_disband(w, rules(), {}, {a, static_cast<cmd::ArmyDisbandReason>(0)}), D::BadArgument);
    }
    TEST_CASE("remaining structural and ownership denials are typed and mutation-free") {
        auto w = world();
        const auto a = standing(w);
        Army foreign = *w.find_army(a);
        foreign.owner = DynastyId(1);
        const auto b = w.create_army(foreign);
        REQUIRE(b);
        const auto before = w.compute_hash();
        has(check_merge(w, rules(), DynastyId(0), {a, *b}), D::DifferentOwner);
        CHECK(w.compute_hash() == before);
        Orders orders;
        orders.army = a;
        orders.count = 1;
        orders.items[0] = {OrderKind::Move, ProvinceId(1)};
        REQUIRE(w.set_army_orders(orders));
        has(check_split(w, rules(), nullptr, DynastyId(0), {a, {500, 0, 0, 0}, {}}), D::NotIdle);
        REQUIRE(w.clear_army_orders(a));
        Army rebel = *w.find_army(a);
        rebel.owner_kind = OwnerKind::Rebels;
        rebel.owner = {};
        rebel.tag = ArmyTag::Insurgents;
        const auto rebel_id = w.create_army(rebel);
        REQUIRE(rebel_id);
        has(check_assign(w, rules(), nullptr, DynastyId(0), {*rebel_id, {}}), D::RebelsNotOrderable);
        const auto reserve = w.manpower(house());
        execute(
            w, {{}, cmd::DisbandArmy{*rebel_id, cmd::ArmyDisbandReason::Dissolved}}, CommandSource::Internal);
        CHECK(w.manpower(house()) == reserve);
        // A levy cooldown needs one fortress-table row per contributing province, including level 0.
        for (std::uint32_t p = 3; p < 66; ++p) {
            REQUIRE(w.create_province(StringId(100 + p), DynastyId(0), Fixed32::from_int(100)) ==
                    ProvinceId(p));
            (void)w.set_group_size(ProvinceId(p), economy::Group::Nobility, 10);
        }
        auto levy = regular();
        levy.tag = ArmyTag::Levy;
        has(check_raise(w, rules(), nullptr, DynastyId(0), levy), D::TableFull);
    }
    TEST_CASE("crown creation uses its reserve, account and an existing military office") {
        auto w = world();
        const auto person = commander(w);
        w.set_character_skill(person, Skill::Martial, Fixed32::from_int(14));
        const auto court_rules = CourtRules::defaults();
        court::Office office;
        office.type = 9;
        office.holder = person;
        office.since = w.today();
        office.flags = court::kOfficeBySystem;
        REQUIRE(w.add_court_office(office));
        REQUIRE(check_commander(w, rules(), &court_rules, {OwnerKind::Crown, {}}, person).empty());
        REQUIRE(w.set_province_owner_kind(ProvinceId(2), economy::OwnerKind::Crown));
        REQUIRE(w.add_manpower({OwnerKind::Crown, {}}, 1000) == 1000);
        auto c = regular();
        c.owner_kind = OwnerKind::Crown;
        c.dynasty = {};
        c.province = ProvinceId(2);
        c.comp = {500, 0, 0, 0};
        c.commander = person;
        CommandContent content;
        content.court = &court_rules;
        Command command{{}, c};
        CommandLog log;
        REQUIRE(validate(w, command, content));
        CHECK(process_commands(w, {&command, 1}, CommandSource::Internal, log, content).applied == 1);
        CHECK(w.army().meta.crown_manpower == 500);
        CHECK(w.manpower(house()) == 20000);
        CHECK(w.treasury(economy::AccountRef::crown()) == 9850000);
        CHECK(w.treasury(economy::AccountRef::of(DynastyId(0))) == 10000000);
        auto limited = rules();
        limited.limits_crown = 1;
        has(check_raise(w, limited, &court_rules, {}, c), D::OwnerArmyLimit);
        pat::test::require_valid(w);
    }
    TEST_CASE("merge preserves the existing into commander on the day of his death") {
        auto w = world();
        const auto a = standing(w);
        const auto b = standing(w);
        const auto person = commander(w);
        REQUIRE(w.assign_army_commander(a, person));
        REQUIRE(w.die(person, CauseOfDeath::Illness));
        execute(w, {DynastyId(0), cmd::MergeArmies{a, b}});
        CHECK(w.find_army(a)->commander == person);
        pat::test::require_valid(w);
    }
    TEST_CASE("system and free flags are rejected at the external queue boundary") {
        auto w = world();
        auto c = regular();
        c.flags = cmd::kRaiseArmyFree;
        Command command{{}, c};
        CommandLog log;
        const auto hash = w.compute_hash();
        CHECK(process_commands(w, {&command, 1}, CommandSource::External, log).rejected == 1);
        CHECK(w.compute_hash() == hash);
        CHECK(process_commands(w, {&command, 1}, CommandSource::Internal, log).applied == 1);
        CHECK(w.manpower(house()) == 20000);
        CHECK(w.treasury(economy::AccountRef::of(DynastyId(0))) == 10000000);
        CHECK(log.entries().front().outcome == Rejection::NotAuthorized);
    }
    TEST_CASE("all five stable wire tags roundtrip, including pending save commands and truncated bodies") {
        const std::vector<Command> commands{
            {DynastyId(0), regular()},
            {{}, cmd::DisbandArmy{7, cmd::ArmyDisbandReason::Expired}},
            {DynastyId(0), cmd::MergeArmies{1, 2}},
            {DynastyId(0), cmd::SplitArmy{1, {500, 100, 50, 0}, CharacterId(3)}},
            {DynastyId(0), cmd::AssignCommander{1, CharacterId(3)}}};
        CommandLog log;
        for (std::size_t i = 0; i < commands.size(); ++i) {
            CHECK(static_cast<std::size_t>(type_of(commands[i])) == 176 + i);
            CHECK_FALSE(to_string(type_of(commands[i])).empty());
            log.append({Date::from_ymd(1703, 1, 1), CommandSource::Internal, Rejection::None, commands[i]});
            pat::core::ByteWriter out;
            write_command(out, commands[i]);
            pat::core::ByteReader in(out.data());
            Command read;
            REQUIRE(read_command(in, read));
            CHECK(read == commands[i]);
            CHECK(in.at_end());
            for (std::size_t n = 0; n < out.data().size(); ++n) {
                pat::core::ByteReader short_in(std::span<const std::uint8_t>(out.data()).first(n));
                CHECK_FALSE(read_command(short_in, read));
            }
        }
        auto read = CommandLog::deserialize(log.serialize());
        REQUIRE(read);
        CHECK(std::ranges::equal(read.value().entries(), log.entries()));
        const auto saved = serialize_save(world(), commands);
        const auto loaded = deserialize_save(saved);
        REQUIRE(loaded);
        CHECK(loaded.value().pending_internal == commands);
    }
    TEST_CASE("queued army input replays deterministically with custom content and saved pending input") {
        auto r = rules();
        r.branches[0].equip_kop = 301;
        SimulationConfig config;
        config.army_rules = std::make_shared<ArmyRules>(r);
        auto initial = world();
        (void)standing(initial, {3000, 500, 0, 0});
        const std::vector<Command> commands{{DynastyId(0), regular()},
                                            {DynastyId(0), cmd::SplitArmy{1, {1000, 0, 0, 0}, {}}},
                                            {DynastyId(0), cmd::MergeArmies{1, 3}},
                                            {DynastyId(0), cmd::AssignCommander{1, {}}},
                                            {DynastyId(0), cmd::DisbandArmy{2}}};
        Simulation sim(initial, config);
        ReplayRecorder recorder(7, 652, initial.today(), 1);
        for (const auto& c : commands) {
            REQUIRE(sim.submit(c));
            sim.tick();
            recorder.after_tick(sim);
        }
        const auto replay = recorder.finish(sim);
        const auto encoded = serialize_replay(replay);
        const auto read = deserialize_replay(encoded);
        REQUIRE(read);
        Simulation player(initial, config);
        const auto played = play_replay(player, read.value());
        CHECK(played.ok);
        CHECK(player.world().compute_hash() == sim.world().compute_hash());
        CHECK(replay.commands.size() == commands.size());
        const std::vector<Command> pending{{{}, regular()}};
        auto saved = deserialize_save(serialize_save(initial, pending));
        REQUIRE(saved);
        Simulation resumed(initial, config);
        resumed.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
        Simulation direct(initial, config);
        direct.restore_state(initial, pending);
        resumed.tick();
        direct.tick();
        CHECK(resumed.world().compute_hash() == direct.world().compute_hash());
    }
    TEST_CASE("E9 crown conscription is opt-in, internal, exact and conservative") {
        for (bool enabled : {false, true}) {
            auto w = world(enabled);
            REQUIRE(w.set_province_owner_kind(ProvinceId(2), economy::OwnerKind::Crown));
            w.economy_columns_mut().recruit_pool[2] = 1000;
            const auto population = w.population_persons(ProvinceId(2));
            const Command c{{}, cmd::ConscriptRecruits{ProvinceId(2), 500}};
            CommandLog log;
            if (!enabled) {
                CHECK_FALSE(validate(w, c));
                CHECK(w.conscript_recruits(ProvinceId(2), 500) == 0);
            } else {
                CHECK(process_commands(w, {&c, 1}, CommandSource::External, log).rejected == 1);
                CHECK(process_commands(w, {&c, 1}, CommandSource::Internal, log).applied == 1);
                CHECK(w.army().meta.crown_manpower == 500);
                CHECK(w.population_persons(ProvinceId(2)) == population - 500);
                CHECK(w.economy().provinces.recruit_pool[2] == 500);
                CHECK_FALSE(validate(w, {DynastyId(0), std::get<cmd::ConscriptRecruits>(c.payload)}));
            }
        }
    }
    TEST_CASE(
        "E9 delivered quotas enter enabled crown once, preserve disabled behavior and cap before debit") {
        for (bool enabled : {false, true}) {
            auto w = world(enabled);
            const auto start = w.today();
            const auto due = Date::from_ymd(1703, 2, 1);
            REQUIRE(w.set_quota(DynastyId(0), economy::QuotaKind::Recruits, 1000, start, due));
            while (w.today() < due)
                (void)w.advance_day();
            (void)w.settle_quotas(0, due);
            CHECK(w.manpower(house()) == 19000);
            CHECK(w.army().meta.crown_manpower == (enabled ? 1000 : 0));
            CHECK(w.army().meta.quota_cursor == (enabled ? 1 : 0));
            if (enabled) {
                REQUIRE(w.receive_army_recruit_quotas());
                CHECK(w.army().meta.crown_manpower == 1000);
            }
        }
        auto w = world();
        const auto maximum = std::numeric_limits<std::uint32_t>::max();
        REQUIRE(w.add_manpower({OwnerKind::Crown, {}}, maximum - 200) == maximum - 200);
        const auto due = Date::from_ymd(1703, 2, 1);
        REQUIRE(w.set_quota(DynastyId(0), economy::QuotaKind::Recruits, 1000, w.today(), due));
        while (w.today() < due)
            (void)w.advance_day();
        (void)w.settle_quotas(0, due);
        CHECK(w.manpower(house()) == 19800);
        CHECK(w.army().meta.crown_manpower == maximum);
        CHECK(w.economy().outcomes.delivered.back() == 200);
        CHECK(w.army().meta.quota_cursor == 1);
        REQUIRE(w.receive_army_recruit_quotas());
        CHECK(w.army().meta.crown_manpower == maximum);
    }
    TEST_CASE("opt-in muster expires one levy once and is dormant in no-army worlds") {
        auto w = world();
        auto c = regular();
        c.tag = ArmyTag::Levy;
        execute(w, {DynastyId(0), c});
        const auto due = w.find_army(1)->levy_until;
        Simulation sim(w);
        install_army_muster_system(sim);
        while (w.today() < due - 1)
            (void)w.advance_day();
        sim.restore_state(std::move(w), {});
        sim.tick();
        REQUIRE(sim.world().find_army(1));
        REQUIRE(sim.pending_internal().size() == 1);
        CHECK(std::get<cmd::DisbandArmy>(sim.pending_internal().front().payload).reason ==
              cmd::ArmyDisbandReason::Expired);
        sim.tick();
        CHECK(sim.world().find_army(1) == nullptr);
        CHECK(sim.pending_internal().empty());
        sim.tick();
        CHECK(sim.command_log().size() == 1);
        CHECK(sim.world().manpower(house()) == 20000);
        auto no_army = world(false);
        Simulation plain(no_army), installed(no_army);
        install_army_muster_system(installed);
        plain.run_days(3);
        installed.run_days(3);
        CHECK(plain.world().compute_hash() == installed.world().compute_hash());
        CHECK(installed.command_log().size() == 0);
    }
}  // TEST_SUITE
