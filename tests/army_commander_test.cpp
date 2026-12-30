#include "pat/sim/army/commands.hpp"
#include "pat/sim/court_rules.hpp"

#include <doctest/doctest.h>

#include <initializer_list>

#include "army_route_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;
using pat::core::Fixed32;

namespace {
using D = ArmyDenial;

struct CommanderFixture : pat::test::army::MovementFixture {
    CourtRules court_rules = CourtRules::defaults();

    const ArmyRules& rules() const { return *config.army_rules; }

    CharacterId person(DynastyId dynasty = DynastyId(0), Date birth = Date::from_ymd(1670, 1, 1)) {
        CharacterInit init;
        init.dynasty = dynasty;
        init.birth_date = birth;
        init.sex = Sex::Male;
        init.skills[static_cast<std::size_t>(Skill::Martial)] = Fixed32::from_int(14);
        const auto created = world.create_character(init);
        REQUIRE(created.valid());
        return created;
    }

    void post(CharacterId holder, court::OfficeTypeId type) {
        court::Office row;
        row.type = type;
        row.holder = holder;
        row.since = world.today();
        row.flags = court::kOfficeBySystem;
        REQUIRE(world.add_court_office(row));
    }

    void crown(ArmyTag tag) {
        auto row = *world.find_army(id);
        row.owner_kind = OwnerKind::Crown;
        row.owner = {};
        row.tag = tag;
        REQUIRE(world.remove_army(id));
        const auto created = world.create_army(row);
        REQUIRE(created);
        id = *created;
        REQUIRE(world.set_province_owner_kind(row.province, economy::OwnerKind::Crown));
    }

    cmd::RaiseArmy raise(CharacterId commander) const {
        const auto& row = *world.find_army(id);
        return {
            row.owner_kind, row.owner, row.province, row.tag, {500, 0, 0, 0}, commander, cmd::kRaiseArmyFree};
    }

    void check_paths(CharacterId commander, std::initializer_list<D> expected) const;
};

void expect(const Denials& actual, std::initializer_list<D> expected) {
    Denials denials;
    for (const auto code : expected)
        denials.push_back({code, 0, 0});
    CHECK(actual == denials);
}

void CommanderFixture::check_paths(CharacterId commander, std::initializer_list<D> expected) const {
    const auto hash = world.compute_hash();
    expect(check_raise(world, rules(), &court_rules, {}, raise(commander)), expected);
    expect(check_split(world, rules(), &court_rules, {}, {id, {500, 0, 0, 0}, commander}), expected);
    expect(check_assign(world, rules(), &court_rules, {}, {id, commander}), expected);
    CHECK(world.compute_hash() == hash);
}
}  // namespace

TEST_SUITE("army commanders") {
    TEST_CASE("thirty days of recovery survive eviction from the battle ring for every command path") {
        CommanderFixture f;
        const auto officer = f.person();
        const auto day = f.world.today();
        auto healthy = f.world;
        BattleReport report;
        report.date = day;
        report.province = ProvinceId(0);
        report.sides[0].owner_kind = OwnerKind::Crown;
        report.sides[0].commander = officer;
        report.sides[1].owner_kind = OwnerKind::Rebels;
        REQUIRE(healthy.append_battle_report(report));
        report.sides[0].fate = CommanderFate::Wounded;
        REQUIRE(f.world.append_battle_report(report));
        f.check_paths(officer, {D::CommanderInvalid});
        report.sides[0].commander = {};
        report.sides[0].fate = CommanderFate::Unharmed;
        for (std::size_t i = 0; i < kBattleLogRing; ++i) {
            REQUIRE(f.world.append_battle_report(report));
            REQUIRE(healthy.append_battle_report(report));
        }
        REQUIRE(f.world.army().battle_log == healthy.army().battle_log);
        CHECK(f.world.compute_hash().total != healthy.compute_hash().total);
        REQUIRE(f.world.army().wounds.size() == 1);
        CHECK(f.world.army().wounds.front().until == day + 30);
        for (int i = 0; i < 30; ++i) {
            CHECK(f.world.commander_recovering(officer));
            (void)f.world.advance_day();
            (void)healthy.advance_day();
        }
        CHECK(f.world.today() == day + 30);
        CHECK_FALSE(f.world.commander_recovering(officer));
        CHECK(f.world.army().wounds.empty());
        f.check_paths(officer, {});
        CHECK(f.world.compute_hash() == healthy.compute_hash());
    }

    TEST_CASE("active disgrace blocks every command path until the first permitted day") {
        CommanderFixture f;
        const auto commander = f.person();
        REQUIRE(
            f.world.set_court_disgrace({commander, f.world.today() + 1, court::DisgraceReason::Sovereign}));
        f.check_paths(commander, {D::CommanderInvalid});
        (void)f.world.advance_day();
        REQUIRE(f.world.court_disgrace(commander));
        CHECK(f.world.court_disgrace(commander)->until == f.world.today());
        f.check_paths(commander, {});
    }

    TEST_CASE("guard assignment raising and splitting require its specific military post") {
        for (const court::OfficeTypeId type :
             {court::OfficeTypeId(7), court::OfficeTypeId(8), court::OfficeTypeId(9)}) {
            CAPTURE(type);
            CommanderFixture f;
            const auto commander = f.person();
            // This fixture's capital is rural; allow its regional commandant seat here.
            for (auto& def : f.court_rules.offices)
                if (def.slot == 7)
                    def.seats.kinds |= std::uint32_t{1}
                                       << static_cast<std::uint8_t>(economy::ProvinceKind::Rural);
            f.post(commander, type);
            f.crown(ArmyTag::Regular);
            f.check_paths(commander, {});
            f.crown(ArmyTag::Guard);
            if (type == 8)
                f.check_paths(commander, {});
            else
                f.check_paths(commander, {D::CommanderNotOffice});
        }
    }

    TEST_CASE("crown command needs an existing military post and court definitions") {
        CommanderFixture f;
        const auto commander = f.person();
        f.crown(ArmyTag::Regular);
        f.check_paths(commander, {D::CommanderNotOffice});
        f.post(commander, 1);  // A court office is insufficient.
        f.check_paths(commander, {D::CommanderNotOffice});
        f.post(commander, 9);
        f.check_paths(commander, {});
        expect(check_commander(f.world, f.rules(), nullptr, {OwnerKind::Crown, {}}, commander),
               {D::CommanderNotOffice});
    }

    TEST_CASE("a future military post is not an active command qualification") {
        CommanderFixture f;
        const auto commander = f.person();
        court::Office post;
        post.type = 8;
        post.holder = commander;
        post.since = f.world.today();
        post.flags = court::kOfficeBySystem;
        REQUIRE(f.world.add_court_office(post));
        for (auto& def : f.court_rules.offices)
            if (def.slot == 8)
                def.from_date = f.world.today() + 1;
        f.crown(ArmyTag::Guard);
        f.check_paths(commander, {D::CommanderNotOffice});
        (void)f.world.advance_day();
        f.check_paths(commander, {});
    }

    TEST_CASE("busy commanders can remain assigned to their own army and can be cleared") {
        CommanderFixture f;
        const auto commander = f.person();
        REQUIRE(f.world.assign_army_commander(f.id, commander));
        expect(check_assign(f.world, f.rules(), &f.court_rules, {}, {f.id, commander}), {});
        expect(check_raise(f.world, f.rules(), &f.court_rules, {}, f.raise(commander)), {D::CommanderBusy});
        expect(check_split(f.world, f.rules(), &f.court_rules, {}, {f.id, {500, 0, 0, 0}, commander}),
               {D::CommanderBusy});
        REQUIRE(
            f.world.set_court_disgrace({commander, f.world.today() + 1, court::DisgraceReason::Sovereign}));
        f.crown(ArmyTag::Guard);
        expect(check_assign(f.world, f.rules(), &f.court_rules, {}, {f.id, {}}), {});
        CHECK(f.world.find_army(f.id)->commander == commander);
    }

    TEST_CASE("simultaneous personal busy and office denials are stable and read only") {
        CommanderFixture f;
        const auto commander = f.person(DynastyId(0), Date::from_ymd(1690, 1, 1));
        REQUIRE(f.world.assign_army_commander(f.id, commander));
        REQUIRE(
            f.world.set_court_disgrace({commander, f.world.today() + 1, court::DisgraceReason::Sovereign}));
        f.crown(ArmyTag::Guard);
        const auto hash = f.world.compute_hash();
        expect(check_commander(
                   f.world, f.rules(), &f.court_rules, {OwnerKind::Crown, {}}, commander, 0, ArmyTag::Guard),
               {D::CommanderInvalid, D::CommanderBusy, D::CommanderNotOffice});
        expect(check_assign(f.world, f.rules(), &f.court_rules, {}, {f.id, commander}),
               {D::CommanderInvalid, D::CommanderNotOffice});
        CHECK(f.world.compute_hash() == hash);
    }

    TEST_CASE("personal eligibility retains age skill family and ownership boundaries") {
        CommanderFixture f;
        const auto commander = f.person(DynastyId(0), Date::from_ymd(1687, 7, 1));
        f.world.set_character_skill(commander, Skill::Martial, Fixed32::from_int(4));
        f.check_paths(commander, {});
        const auto young = f.person(DynastyId(0), Date::from_ymd(1687, 7, 2));
        f.check_paths(young, {D::CommanderInvalid});
        f.world.set_character_skill(commander, Skill::Martial, Fixed32::from_int(3));
        f.check_paths(commander, {D::CommanderInvalid});
        f.world.set_character_skill(commander, Skill::Martial, Fixed32::from_int(4));
        for (const auto flag : {family::kPersonTonsured, family::kPersonDisowned}) {
            family::PersonStatus status;
            status.character = commander;
            status.flags = flag;
            if (flag == family::kPersonTonsured)
                status.tonsured_on = f.world.today();
            else
                status.disowned_on = f.world.today();
            REQUIRE(f.world.set_family_status(status));
            f.check_paths(commander, {D::CommanderInvalid});
        }
        f.check_paths(f.person(DynastyId(1)), {D::CommanderInvalid});
        f.check_paths(CharacterId(999), {D::CommanderUnknown});
    }
}
