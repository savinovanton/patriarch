#include "pat/content/scenario_content.hpp"
#include "pat/core/string_interner.hpp"
#include "pat/game/house_council.hpp"
#include "pat/game/regency_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/court/office_honor.hpp"
#include "pat/sim/marriage_rules.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/succession_regency.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

#include "ui_loc_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::sim;
namespace bridge = pat::game;

struct House {
    World world{Date::from_ymd(1703, 5, 1), 17};
    core::StringInterner names;
    SuccessionRules succession = SuccessionRules::defaults();
    MarriageRules marriage = MarriageRules::defaults();
    DynastyId dynasty;

    House() {
        REQUIRE(world.enable_dynasty_mode());
        dynasty = world.create_dynasty(names.intern("Волковы"));
        REQUIRE(dynasty.valid());
    }

    CharacterId member(std::string_view name, int age, CharacterId father = {}) {
        CharacterInit init;
        init.dynasty = dynasty;
        init.name = names.intern(name);
        init.birth_date = age == 0 ? world.today() : Date::from_ymd(world.today().year() - age, 1, 1);
        init.sex = Sex::Male;
        init.father = father;
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    ui::HouseCouncilSnapshot snapshot(const core::StringInterner* interner) const {
        const auto before = world.compute_hash();
        const auto rng = world.rng().save();
        auto view = bridge::house_council_snapshot(
            test::ui_localizer(), world, dynasty, succession, &marriage, interner);
        CHECK(world.compute_hash() == before);
        CHECK(world.rng().save() == rng);
        return view;
    }

    ui::HouseCouncilSnapshot snapshot() const { return snapshot(&names); }
};

ui::FamilyId ui_id(CharacterId id) {
    return ui::FamilyId{id.value()};
}

}  // namespace

TEST_CASE("house council bridge: missing and extinct houses never invent a head or heirs") {
    House house;
    const auto missing =
        bridge::house_council_snapshot(test::ui_localizer(), house.world, {}, house.succession);
    CHECK(missing.status == "Нет сведений о роде");
    CHECK(missing.house.empty());
    CHECK(missing.honor_value.empty());
    CHECK(missing.members.empty());
    CHECK(missing.records.empty());
    CHECK_FALSE(missing.extinct);
    CHECK_FALSE(missing.head.valid());
    CHECK_FALSE(missing.heir.valid());

    const auto founder = house.member("Пётр", 63);
    REQUIRE(house.world.set_dynasty_head(house.dynasty, founder));
    const auto alone = house.snapshot();
    CHECK(alone.head == ui_id(founder));
    CHECK_FALSE(alone.extinct);
    CHECK_FALSE(alone.heir.valid());
    CHECK(alone.first_heir.empty());
    CHECK(alone.next_heir.empty());
    (void)house.world.advance_day();
    REQUIRE(house.world.die(founder, CauseOfDeath::Illness));

    const auto ended = house.snapshot();
    CHECK(ended.house == "Волковы");
    CHECK(ended.status == "Род угас");
    CHECK(ended.extinct);
    CHECK(ended.members.empty());
    CHECK_FALSE(ended.head.valid());
    CHECK_FALSE(ended.heir.valid());
    CHECK(ended.first_heir.empty());
    CHECK(ended.next_heir.empty());
    REQUIRE_FALSE(ended.records.empty());
    CHECK(std::ranges::any_of(ended.records, [](const ui::HouseRecord& row) {
        return row.kind == ui::RecordKind::Extinction && row.text.find("Пётр") != std::string::npos;
    }));
}

TEST_CASE("house council bridge: M1 uses the campaign roster in members, succession and records") {
    const auto loaded = content::load_scenario(std::filesystem::path(PATRIARCH_DATA_DIR), "m1");
    REQUIRE(loaded.has_value());
    const auto& definition = loaded.value();
    REQUIRE(definition.people_rules.has_value());
    auto built = content::build_scenario_world(definition, 7);
    REQUIRE(built.has_value());
    auto& roster = built.value();
    auto& world = roster.world;
    const auto dynasty = roster.dynasties.at("golitsyn");
    const auto head = roster.people.at("golitsyn.head");
    const auto& rules = definition.people_rules->succession;
    const auto& loc = test::ui_localizer();
    REQUIRE(world.record_chronicle_note(dynasty, head, {}, kNoteComeOfAge));

    const auto before = world.compute_hash();
    const auto council =
        bridge::house_council_snapshot(loc, world, dynasty, rules, nullptr, nullptr, &definition);
    CHECK(council.house == "Голицыны");
    REQUIRE_FALSE(council.members.empty());
    CHECK(council.members.front().name == "Матвей Иванович Голицын");
    CHECK(council.first_heir == "Андрей Матвеевич Голицын");
    CHECK(std::ranges::any_of(council.records, [](const ui::HouseRecord& record) {
        return record.text.find("Матвей Иванович Голицын") != std::string::npos;
    }));
    CHECK(world.compute_hash() == before);

    const auto ward = roster.people.at("golitsyn.lev");
    REQUIRE(world.set_dynasty_head(dynasty, ward));
    const cmd::AssignRegent regency{dynasty, ward, head, family::RegencyKind::Council, {}};
    REQUIRE(validate_regency_command(world, rules, {}, regency).has_value());
    apply_regency_command(world, rules, regency);
    const auto under_regency =
        bridge::house_council_snapshot(loc, world, dynasty, rules, nullptr, nullptr, &definition);
    CHECK(under_regency.succession_title.find("Лев Андреевич Голицын") != std::string::npos);
    CHECK(under_regency.succession_detail.find("Матвей Иванович Голицын") != std::string::npos);
}

TEST_CASE(
    "house council bridge: living members and distinct branches accompany the resolver's appointed winner") {
    House house;
    const auto retired = house.member("Степан", 66);
    const auto relative = house.member("Матвей", 48);
    const auto head = house.member("Пётр", 63);
    const auto elder = house.member("Иван", 39, head);
    const auto younger = house.member("Фёдор", 32, head);
    REQUIRE(house.world.set_dynasty_head(house.dynasty, head));
    REQUIRE(house.world.die(retired, CauseOfDeath::Illness));
    house.world.set_dynasty_succession_law(house.dynasty, SuccessionLaw::Appointment);
    family::SuccessionState state;
    state.dynasty = house.dynasty;
    state.designated_heir = younger;
    REQUIRE(house.world.set_family_succession(state));
    const auto first_branch = house.world.create_branch(house.dynasty, house.names.intern("Северная"));
    const auto second_branch = house.world.create_branch(house.dynasty, house.names.intern("Северная"));
    REQUIRE(house.world.set_character_branch(elder, first_branch));
    REQUIRE(house.world.set_character_branch(younger, second_branch));
    house.world.set_character_loyalty_head(elder, core::Fixed32::from_int(24));
    house.world.set_character_ambition(elder, core::Fixed32::from_int(-5));
    const auto expected = resolve_successor(house.world, house.succession, house.dynasty, head);
    REQUIRE(expected.winner == younger);
    REQUIRE_FALSE(expected.order.empty());
    REQUIRE(expected.order.front().character == elder);

    const auto view = house.snapshot();
    CHECK(view.head == ui_id(head));
    CHECK(view.heir == ui_id(expected.winner));
    CHECK(view.first_heir == "Фёдор");
    CHECK(view.succession_title.find(view.first_heir) != std::string::npos);
    CHECK(view.succession_detail.find("Иван") != std::string::npos);
    REQUIRE(view.succession_tip.terms.size() == expected.order.size());
    CHECK(view.next_heir == "Иван");
    CHECK(view.law == "Назначение");
    CHECK_FALSE(view.law_note.empty());
    REQUIRE(view.members.size() == 4);
    CHECK(view.members[0].id == ui_id(head));
    CHECK(view.members[1].id == ui_id(relative));
    CHECK_FALSE(view.members[1].branch_id.has_value());
    CHECK(view.members[1].branch.empty());
    CHECK(view.members[2].id == ui_id(elder));
    CHECK(view.members[2].name == "Иван");
    CHECK(view.members[2].age == 39);
    CHECK(view.members[2].loyalty == 24);
    CHECK(view.members[2].ambition == -5);
    CHECK(view.members[2].branch == "Северная");
    CHECK(view.members[2].branch_id == first_branch.value());
    CHECK(view.members[3].branch == view.members[2].branch);
    CHECK(view.members[3].branch_id == second_branch.value());

    const auto unnamed = house.snapshot(nullptr);
    REQUIRE(unnamed.members.size() == view.members.size());
    CHECK(unnamed.members[2].branch ==
          test::ui_localizer().format("house.council.branch", {loc::Arg("id", first_branch.value())}));
    CHECK(unnamed.members[2].branch_id == view.members[2].branch_id);
}

TEST_CASE("house council bridge: standing tooltips use content thresholds and dated localized history") {
    House house;
    const auto head = house.member("Пётр", 63);
    REQUIRE(house.world.set_dynasty_head(house.dynasty, head));
    house.marriage.ranks.min_honor = {-1000, 0, 30, 45, 99};
    const auto first_day = house.world.today();
    house.world.add_honor(house.dynasty, 40, court::kOfficeAssignedHonorReason);
    (void)house.world.advance_day();
    house.world.add_honor(house.dynasty, 11, court::kOfficeMonthlyHonorReason);
    house.world.set_dynasty_unity(house.dynasty, core::Fixed32::from_int(71));
    house.world.add_unity(house.dynasty, core::Fixed32::from_ratio(7, 2), kStandingReasonReconciliation);

    const auto& strings = test::ui_localizer();
    const auto view = house.snapshot();
    CHECK(view.honor_value == bridge::format_decimal(strings, 51, 0));
    CHECK(view.honor_rank == "Великий");
    CHECK(view.honor_tip.note == "Ранг: Великий");
    REQUIRE(view.honor_tip.terms.size() == 4);
    CHECK(view.honor_tip.terms[0].label == "Порог предыдущего ранга: Знатный");
    CHECK(view.honor_tip.terms[0].value == "30");
    CHECK(view.honor_tip.terms[1].label == "Порог следующего ранга: Первейший");
    CHECK(view.honor_tip.terms[1].value == "99");
    CHECK(view.honor_tip.terms[2].label == "Служба на должности");
    CHECK(view.honor_tip.terms[2].value == "+11");
    CHECK(view.honor_tip.terms[2].note == bridge::format_date(strings, house.world.today()));
    CHECK(view.honor_tip.terms[3].label == "Назначение на должность");
    CHECK(view.honor_tip.terms[3].note == bridge::format_date(strings, first_day));
    CHECK(view.unity_percent == 75);
    REQUIRE(view.unity_tip.terms.size() == 2);
    CHECK(view.unity_tip.terms[0].label == "Примирение");
    CHECK(view.unity_tip.terms[0].value == "+3,5");
    CHECK(view.unity_tip.terms[0].note == bridge::format_date(strings, house.world.today()));
}

TEST_CASE("house council bridge: the chronicle shows newest insertions first and keeps existing localized "
          "event kinds") {
    House house;
    const auto head = house.member("Пётр", 63);
    REQUIRE(house.world.set_dynasty_head(house.dynasty, head));
    const auto child = house.member("Иван", 0, head);
    const auto first_day = house.world.today();
    REQUIRE(house.world.record_chronicle_note(house.dynasty, head, child, 206));
    (void)house.world.advance_day();
    REQUIRE(house.world.record_chronicle_note(house.dynasty, child, {}, kNoteRegencyWardDied));
    REQUIRE(house.world.record_chronicle_note(house.dynasty, head, child, 225));

    const auto view = house.snapshot();
    REQUIRE(view.records.size() == 5);
    CHECK(view.records[0].kind == ui::RecordKind::Note);
    CHECK(view.records[0].text.find("Раздел владений") != std::string::npos);
    CHECK(view.records[0].days_ago == 0);
    CHECK(view.records[1].kind == ui::RecordKind::Note);
    CHECK(view.records[1].text.find("Иван") != std::string::npos);
    CHECK(view.records[1].text.find("регентство") != std::string::npos);
    CHECK(view.records[2].kind == ui::RecordKind::Marriage);
    CHECK(view.records[2].text == "Пётр и Иван вступили в брак.");
    CHECK(view.records[2].date == bridge::format_date(test::ui_localizer(), first_day));
    CHECK(view.records[2].days_ago == 1);
    CHECK(view.records[3].kind == ui::RecordKind::Birth);
    CHECK(view.records[3].text.find("Иван") != std::string::npos);
    CHECK(view.records[4].kind == ui::RecordKind::Head);
}

TEST_CASE("house council bridge: regency shows the ward, regent, end date and real risk") {
    House house;
    const auto guardian = house.member("Степан", 35);
    const auto head = house.member("Иван", 6);
    REQUIRE(house.world.set_dynasty_head(house.dynasty, head));
    const auto kind = family::RegencyKind::Council;
    const cmd::AssignRegent order{house.dynasty, head, guardian, kind, {}};
    REQUIRE(validate_regency_command(house.world, house.succession, {}, order).has_value());
    apply_regency_command(house.world, house.succession, order);
    const auto expected = bridge::regency_view(
        test::ui_localizer(), house.world, house.succession, house.dynasty, nullptr, &house.names);
    REQUIRE(expected.active);
    const auto view = house.snapshot();
    CHECK_FALSE(view.orders_blocked.empty());
    CHECK(view.succession_title.find("Иван") != std::string::npos);
    CHECK(view.succession_detail.find("Степан") != std::string::npos);
    CHECK(view.succession_detail.find(expected.ends) != std::string::npos);
    CHECK(view.succession_tip.value == expected.risk.value);
    CHECK(view.succession_tip.terms.size() == expected.risk.terms.size());
}

TEST_CASE("house council bridge: an open dispute suppresses a hypothetical heir") {
    House house;
    const auto head = house.member("Пётр", 63);
    const auto elder = house.member("Иван", 39, head);
    const auto younger = house.member("Фёдор", 32, head);
    REQUIRE(house.world.set_dynasty_head(house.dynasty, head));
    REQUIRE(house.world.die(head, CauseOfDeath::Illness));
    family::Dispute dispute;
    dispute.dynasty = house.dynasty;
    dispute.predecessor = head;
    dispute.opened = house.world.today();
    dispute.resolve_by = dispute.opened + 10;
    dispute.claimants_n = 2;
    dispute.claimants[0] = {elder, 20};
    dispute.claimants[1] = {younger, 10};
    REQUIRE(house.world.set_family_dispute(dispute));
    REQUIRE(resolve_successor(house.world, house.succession, house.dynasty, head).winner == elder);

    const auto view = house.snapshot();
    CHECK(view.status == "Идёт спор о наследовании");
    CHECK_FALSE(view.orders_blocked.empty());
    CHECK(view.succession_title.find(bridge::format_date(test::ui_localizer(), dispute.resolve_by)) !=
          std::string::npos);
    REQUIRE(view.succession_tip.terms.size() == 2);
    CHECK(view.succession_detail.find(view.succession_tip.terms[0].label) != std::string::npos);
    CHECK(view.succession_detail.find(view.succession_tip.terms[1].label) != std::string::npos);
    CHECK_FALSE(view.extinct);
    CHECK_FALSE(view.head.valid());
    CHECK_FALSE(view.heir.valid());
    CHECK(view.first_heir.empty());
    CHECK(view.next_heir.empty());
    CHECK(view.members.size() == 2);
}
