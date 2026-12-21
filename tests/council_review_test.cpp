#include "pat/core/string_interner.hpp"
#include "pat/game/council_review.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/sim/succession_commands.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>

#include "ui_loc_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::sim;
using ui::CouncilAction;
namespace bridge = pat::game;

ui::FamilyId family_id(CharacterId id) {
    return ui::FamilyId{id.value()};
}

struct House {
    World world{Date::from_ymd(1703, 5, 1), 17};
    core::StringInterner names;
    SuccessionRules rules = SuccessionRules::defaults();
    DynastyId dynasty;
    CharacterId head;
    CharacterId elder;
    CharacterId younger;

    House() {
        REQUIRE(world.enable_dynasty_mode());
        dynasty = world.create_dynasty(names.intern("Волковы"));
        head = person(dynasty, "Пётр", 63);
        elder = person(dynasty, "Иван", 39, head);
        younger = person(dynasty, "Фёдор", 32, head);
        REQUIRE(world.set_dynasty_head(dynasty, head));
        test::start_game(world, dynasty);
    }

    CharacterId person(DynastyId house, std::string_view name, int age, CharacterId father = {}) {
        CharacterInit init;
        init.dynasty = house;
        init.name = names.intern(name);
        init.birth_date = Date::from_ymd(world.today().year() - age, 1, 1);
        init.sex = Sex::Male;
        init.father = father;
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    bridge::CouncilDecision decide(ui::CouncilChoice choice) const {
        const auto hash = world.compute_hash();
        auto decision = bridge::council_decision(test::ui_localizer(), world, rules, dynasty, choice, &names);
        CHECK(world.compute_hash() == hash);
        CHECK(decision.review.choice == choice);
        CHECK(decision.review.available == decision.command.has_value());
        return decision;
    }

    void apply_decision(const bridge::CouncilDecision& decision) {
        REQUIRE(decision.command.has_value());
        const CommandContent content{.succession = &rules};
        REQUIRE(validate(world, *decision.command, content).has_value());
        const auto account = economy::AccountRef::of(dynasty);
        const auto treasury = world.economy_present() ? world.treasury(account) : 0;
        const auto honor = world.dynasties().honor[dynasty.index()];
        const auto unity = world.dynasties().unity[dynasty.index()];
        apply(world, *decision.command, content);
        const auto treasury_after = world.economy_present() ? world.treasury(account) : 0;
        const auto& loc = test::ui_localizer();
        CHECK(decision.review.money == bridge::format_money(loc, treasury_after - treasury, true));
        CHECK(decision.review.honor ==
              bridge::format_decimal(loc, world.dynasties().honor[dynasty.index()] - honor, 0, true));
        CHECK(
            decision.review.unity ==
            bridge::format_breakdown_value(
                loc, economy::Unit::Points, (world.dynasties().unity[dynasty.index()] - unity).raw(), true));
    }
};

}  // namespace

TEST_CASE("council review: an appointment reform matches the command and its applied costs") {
    House house;
    house.rules.reform_selectable[static_cast<std::size_t>(SuccessionLaw::Appointment)] = true;
    house.rules.reform_selectable[static_cast<std::size_t>(SuccessionLaw::Partition)] = false;
    house.rules.reform_honor = 17;
    house.rules.reform_unity = 6;
    house.rules.reform_money_kop = 12345;
    house.world.add_honor(house.dynasty, kMinHonor + 1);
    house.world.set_dynasty_unity(house.dynasty, core::Fixed32::from_int(2));
    SUBCASE("without an economy") {}
    SUBCASE("with a funded treasury") {
        REQUIRE(house.world.enable_economy());
        REQUIRE(house.world.set_initial_treasury(economy::AccountRef::of(house.dynasty), 90'000));
    }

    const ui::CouncilChoice choice{
        CouncilAction::Reform, ui::SuccessionLaw::Appointment, family_id(house.younger)};
    const auto decision = house.decide(choice);
    REQUIRE(decision.command.has_value());
    CHECK(*decision.command ==
          Command{house.dynasty, cmd::ChangeSuccessionLaw{SuccessionLaw::Appointment, house.younger}});
    CHECK(std::ranges::count(decision.review.laws, ui::SuccessionLaw::Partition, &ui::CouncilLaw::id) == 0);
    CHECK(std::ranges::count(decision.review.members, choice.member, &ui::CouncilCandidate::id) == 1);
    CHECK(decision.review.subject.find("→") == std::string::npos);
    CHECK(decision.review.consequence.find("Иван") != std::string::npos);
    CHECK(decision.review.consequence.find("Иван") == decision.review.consequence.rfind("Иван"));
    CHECK(decision.review.consequence.find("Фёдор") != std::string::npos);
    house.apply_decision(decision);
    REQUIRE(house.world.family_succession(house.dynasty) != nullptr);
    CHECK(house.world.family_succession(house.dynasty)->designated_heir == house.younger);
    CHECK(house.world.dynasties().succession_law[house.dynasty.index()] == SuccessionLaw::Appointment);
}

TEST_CASE("council review: appoint and disown use the real person and standing effects") {
    House house;
    house.world.set_dynasty_succession_law(house.dynasty, SuccessionLaw::Appointment);
    ui::CouncilChoice choice{
        CouncilAction::Appoint, ui::SuccessionLaw::Appointment, family_id(house.younger)};
    const auto appointment = house.decide(choice);
    REQUIRE(appointment.command.has_value());
    CHECK(*appointment.command == Command{house.dynasty, cmd::SetHeir{house.younger, {}}});
    CHECK(appointment.review.consequence.find("Иван") != std::string::npos);
    house.apply_decision(appointment);
    REQUIRE(house.world.family_succession(house.dynasty) != nullptr);
    CHECK(house.world.family_succession(house.dynasty)->designated_heir == house.younger);
    CHECK(house.decide(choice).review.consequence.find("Иван") == std::string::npos);

    choice.action = CouncilAction::Disown;
    choice.member = family_id(house.elder);
    const auto disown = house.decide(choice);
    REQUIRE(disown.command.has_value());
    CHECK(*disown.command == Command{house.dynasty, cmd::Disown{house.elder}});
    house.apply_decision(disown);
    REQUIRE(house.world.family_status(house.elder) != nullptr);
    CHECK((house.world.family_status(house.elder)->flags & family::kPersonDisowned) != 0);
    CHECK_FALSE(house.decide(choice).command.has_value());
}

TEST_CASE("council review: an empty, stale or foreign selection never substitutes another member") {
    House house;
    const auto foreign = house.world.create_dynasty(house.names.intern("Другой род"));
    const auto other = house.person(foreign, "Кирилл", 32);
    REQUIRE(house.world.set_dynasty_head(foreign, other));
    const auto& loc = test::ui_localizer();
    house.rules.reform_selectable[static_cast<std::size_t>(SuccessionLaw::Appointment)] = true;

    const ui::CouncilChoice reform{CouncilAction::Reform, ui::SuccessionLaw::Appointment, {}};
    const auto empty = house.decide(reform);
    CHECK_FALSE(empty.command.has_value());
    CHECK(empty.review.reason == loc.format(succession_denial_key(SuccessionDenial::HeirRequired)));
    CHECK_FALSE(empty.review.members.empty());

    house.world.set_dynasty_succession_law(house.dynasty, SuccessionLaw::Appointment);
    for (const auto member : {ui::FamilyId{}, ui::FamilyId{9999}, family_id(other)}) {
        CHECK_FALSE(house.decide({CouncilAction::Appoint, ui::SuccessionLaw::Appointment, member})
                        .command.has_value());
        CHECK_FALSE(house.decide({CouncilAction::Disown, ui::SuccessionLaw::Appointment, member})
                        .command.has_value());
    }
    const ui::CouncilChoice appoint_other{
        CouncilAction::Appoint, ui::SuccessionLaw::Appointment, family_id(other)};
    const auto unauthorized = bridge::council_decision(loc, house.world, house.rules, foreign, appoint_other);
    CHECK_FALSE(unauthorized.command.has_value());
    CHECK(unauthorized.review.members.empty());
    CHECK(unauthorized.review.reason == loc.format(succession_denial_key(SuccessionDenial::NotYourHouse)));
}

TEST_CASE("council review: an ordinary reform checks the treasury and carries no heir") {
    House house;
    const auto& loc = test::ui_localizer();
    house.rules.reform_selectable[static_cast<std::size_t>(SuccessionLaw::Minorat)] = true;
    house.rules.reform_money_kop = 1'000;
    const ui::CouncilChoice choice{CouncilAction::Reform, ui::SuccessionLaw::Minorat, ui::FamilyId{9999}};
    REQUIRE(house.world.enable_economy());
    const auto account = economy::AccountRef::of(house.dynasty);
    SUBCASE("one kopeck short") {
        REQUIRE(house.world.set_initial_treasury(account, 999));
        const auto too_expensive = house.decide(choice);
        CHECK_FALSE(too_expensive.command.has_value());
        CHECK(too_expensive.review.reason ==
              loc.format(succession_denial_key(SuccessionDenial::InsufficientFunds)));
        CHECK(house.world.treasury(account) == 999);
    }
    SUBCASE("an exact balance pays the full price once") {
        REQUIRE(house.world.set_initial_treasury(account, 1'000));
        const auto affordable = house.decide(choice);
        REQUIRE(affordable.command.has_value());
        CHECK(*affordable.command ==
              Command{house.dynasty, cmd::ChangeSuccessionLaw{SuccessionLaw::Minorat, {}}});
        house.apply_decision(affordable);
        CHECK(house.world.treasury(account) == 0);
    }
}
