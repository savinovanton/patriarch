// E10-T05: eligibility of a candidate for an office seat (docs/dev/court-model.md sections 7.3 and 8.1):
// every reason at its boundary, all reasons returned in a stable order, the soft/hard split and the
// invariant C-3 of check_court_invariants().

#include "pat/core/fixed.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/eligibility.hpp"
#include "pat/sim/court/invariants.hpp"
#include "pat/sim/court/tables.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/family/tables.hpp"
#include "pat/sim/marriage_check.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <vector>

#include "world_fixture.hpp"

using namespace pat::sim;
using pat::core::Fixed32;
using pat::core::StringId;

namespace {

// Office slots of CourtRules::defaults() (court_rules.cpp).
constexpr court::OfficeTypeId kBedchamberman = 1;  // 2 seats, age 16, honor 100
constexpr court::OfficeTypeId kOrderly = 2;        // 2 seats, age 16, martial 6
constexpr court::OfficeTypeId kTutor = 3;          // age 30, honor 500, learning 10, not dimwitted/disgraced
constexpr court::OfficeTypeId kSteward = 4;        // 1 seat, age 25, honor 100, stewardship 10
constexpr court::OfficeTypeId kGovernor = 6;       // listed provinces, from 1708-12-18
constexpr court::OfficeTypeId kFavourite = 13;     // 1 seat, age 16

Date today() {
    return Date::from_ymd(1703, 5, 20);
}

World make_world() {
    World world(today(), 385);
    REQUIRE(world.enable_dynasty_mode());
    for (std::uint32_t i = 0; i < 2; ++i) {
        REQUIRE(world.create_dynasty(StringId(100 + i)) == DynastyId(i));
        REQUIRE(world.create_province(StringId(200 + i), DynastyId(i), Fixed32::from_int(100)) ==
                ProvinceId(i));
    }
    world.add_honor(DynastyId(0), 1000);
    return world;
}

/// An able man of 33 years in dynasty 0 who meets every requirement of the default offices.
CharacterInit able(std::uint32_t dynasty = 0) {
    CharacterInit init;
    init.dynasty = DynastyId(dynasty);
    init.sex = Sex::Male;
    init.birth_date = Date::from_ymd(1670, 1, 1);
    init.skills.fill(Fixed32::from_int(15));
    return init;
}

CharacterId make(World& world, const CharacterInit& init) {
    const CharacterId id = world.create_character(init);
    REQUIRE(id.valid());
    return id;
}

court::Office office(CharacterId holder, court::OfficeTypeId type, std::uint32_t locus = 0) {
    court::Office row;
    row.type = type;
    row.locus = locus;
    row.holder = holder;
    row.since = today();
    return row;
}

std::vector<CourtDenial> codes(const OfficeDenials& denials) {
    std::vector<CourtDenial> out;
    for (const OfficeDenial& denial : denials) {
        out.push_back(denial.code);
    }
    return out;
}

class RefusingFaith final : public FaithPolicy {
public:
    [[nodiscard]] bool allows(const World&, CharacterId, CharacterId) const override { return false; }
};

}  // namespace

TEST_CASE("court eligibility: an able candidate has no reasons") {
    const CourtRules rules = CourtRules::defaults();
    World world = make_world();
    const CharacterId a = make(world, able());
    for (const court::OfficeTypeId type : {kBedchamberman, kOrderly, kTutor, kSteward, kFavourite}) {
        CAPTURE(type);
        CHECK(check_office_eligibility(world, rules, type, 0, a).empty());
    }
    pat::test::require_valid(world);
}

TEST_CASE("court eligibility: an unknown type and an unknown or dead candidate") {
    const CourtRules rules = CourtRules::defaults();
    World world = make_world();
    CHECK(check_office_eligibility(world, rules, 50, 0, CharacterId(0)) ==
          OfficeDenials{{CourtDenial::NoSuchOfficeType, 0, 0}});
    CHECK(check_office_eligibility(world, rules, kSteward, 0, CharacterId(77)) ==
          OfficeDenials{{CourtDenial::NotAlive, 0, 0}});
    // A dead candidate gives NotAlive and the seat reasons only.
    CHECK(check_office_eligibility(world, rules, kSteward, 9, CharacterId()) ==
          OfficeDenials{{CourtDenial::NotAlive, 0, 0}, {CourtDenial::NoSuchSeat, 0, 0}});
}

TEST_CASE("court eligibility: age at the boundary") {
    const CourtRules rules = CourtRules::defaults();
    World world = make_world();
    CharacterInit init = able();
    init.birth_date = Date::from_ymd(1678, 5, 20);  // 25 today
    const CharacterId exact = make(world, init);
    init.birth_date = Date::from_ymd(1678, 5, 21);  // 25 tomorrow
    const CharacterId young = make(world, init);
    CHECK(check_office_eligibility(world, rules, kSteward, 0, exact).empty());
    CHECK(check_office_eligibility(world, rules, kSteward, 0, young) ==
          OfficeDenials{{CourtDenial::TooYoung, 24, 25}});
    OfficeEligibilityContext tomorrow;
    tomorrow.on = today() + 1;
    CHECK(check_office_eligibility(world, rules, kSteward, 0, young, tomorrow).empty());
}

TEST_CASE("court eligibility: sex from the data") {
    CourtRules rules = CourtRules::defaults();
    World world = make_world();
    CharacterInit init = able();
    init.sex = Sex::Female;
    const CharacterId woman = make(world, init);
    const CharacterId man = make(world, able());
    CHECK(check_office_eligibility(world, rules, kSteward, 0, woman) ==
          OfficeDenials{{CourtDenial::SexNotAllowed, 0, 0}});
    rules.offices[kSteward - 1].requirements.sex_allowed = SexRule::Any;
    CHECK(check_office_eligibility(world, rules, kSteward, 0, woman).empty());
    rules.offices[kSteward - 1].requirements.sex_allowed = SexRule::Female;
    CHECK(check_office_eligibility(world, rules, kSteward, 0, woman).empty());
    CHECK(codes(check_office_eligibility(world, rules, kSteward, 0, man)) ==
          std::vector{CourtDenial::SexNotAllowed});
}

TEST_CASE("court eligibility: honor of the house at the boundary (soft)") {
    const CourtRules rules = CourtRules::defaults();
    World world = make_world();
    const CharacterId low = make(world, able(1));
    world.add_honor(DynastyId(1), 99);
    const OfficeDenials denials = check_office_eligibility(world, rules, kSteward, 0, low);
    CHECK(denials == OfficeDenials{{CourtDenial::RankTooLow, 99, 100}});
    CHECK(office_denials_block(denials, false));
    CHECK_FALSE(office_denials_block(denials, true));
    world.add_honor(DynastyId(1), 1);
    CHECK(check_office_eligibility(world, rules, kSteward, 0, low).empty());
}

TEST_CASE("court eligibility: skills at the boundary, one reason per skill in skill order") {
    CourtRules rules = CourtRules::defaults();
    World world = make_world();
    CharacterInit init = able();
    init.skills[static_cast<std::size_t>(Skill::Stewardship)] = Fixed32::from_int(10);
    const CharacterId exact = make(world, init);
    init.skills[static_cast<std::size_t>(Skill::Stewardship)] = Fixed32::from_int(10) - Fixed32::from_raw(1);
    init.skills[static_cast<std::size_t>(Skill::Learning)] = Fixed32::from_int(3);
    const CharacterId short_by_a_hair = make(world, init);
    CHECK(check_office_eligibility(world, rules, kSteward, 0, exact).empty());
    CHECK(check_office_eligibility(world, rules, kSteward, 0, short_by_a_hair) ==
          OfficeDenials{{CourtDenial::SkillTooLow, static_cast<std::int32_t>(Skill::Stewardship), 10}});
    rules.offices[kSteward - 1].requirements.min_skill[static_cast<std::size_t>(Skill::Learning)] = 4;
    const OfficeDenials both = check_office_eligibility(world, rules, kSteward, 0, short_by_a_hair);
    CHECK(both == OfficeDenials{{CourtDenial::SkillTooLow, static_cast<std::int32_t>(Skill::Stewardship), 10},
                                {CourtDenial::SkillTooLow, static_cast<std::int32_t>(Skill::Learning), 4}});
    CHECK_FALSE(office_denials_block(both, true));
}

TEST_CASE("court eligibility: forbidden traits, one reason per trait") {
    const CourtRules rules = CourtRules::defaults();
    const std::vector<std::uint16_t>& forbidden = rules.find_office(kTutor)->requirements.not_traits;
    REQUIRE(forbidden.size() == 2);
    World world = make_world();
    CharacterInit init = able();
    init.traits[0] = forbidden[1];
    const CharacterId one = make(world, init);
    init.traits[0] = forbidden[0];
    init.traits[1] = forbidden[1];
    const CharacterId two = make(world, init);
    CHECK(check_office_eligibility(world, rules, kTutor, 0, one) ==
          OfficeDenials{{CourtDenial::ForbiddenTrait, forbidden[1], 0}});
    const OfficeDenials denials = check_office_eligibility(world, rules, kTutor, 0, two);
    REQUIRE(denials.size() == 2);
    CHECK(denials[0].a < denials[1].a);
    CHECK(office_denials_block(denials, true));
    // The steward does not forbid them.
    CHECK(check_office_eligibility(world, rules, kSteward, 0, two).empty());
}

TEST_CASE("court eligibility: tonsure, disownment and disgrace") {
    const CourtRules rules = CourtRules::defaults();
    World world = make_world();
    const CharacterId a = make(world, able());
    family::PersonStatus status;
    status.character = a;
    status.flags = family::kPersonTonsured;
    status.tonsured_on = today();
    REQUIRE(world.set_family_status(status));
    CHECK(codes(check_office_eligibility(world, rules, kSteward, 0, a)) ==
          std::vector{CourtDenial::Tonsured});
    status.flags = family::kPersonDisowned;
    status.tonsured_on = kNoDate;
    status.disowned_on = today();
    REQUIRE(world.set_family_status(status));
    CHECK(codes(check_office_eligibility(world, rules, kSteward, 0, a)) ==
          std::vector{CourtDenial::Disowned});

    const CharacterId b = make(world, able());
    court::Disgrace disgrace;
    disgrace.character = b;
    disgrace.until = today() + 10;
    REQUIRE(world.set_court_disgrace(disgrace));
    const OfficeDenials denials = check_office_eligibility(world, rules, kSteward, 0, b);
    CHECK(denials == OfficeDenials{{CourtDenial::Disgraced, 10, 0}});
    CHECK(office_denials_block(denials, true));
    OfficeEligibilityContext last_day;
    last_day.on = today() + 9;
    CHECK(check_office_eligibility(world, rules, kSteward, 0, b, last_day) ==
          OfficeDenials{{CourtDenial::Disgraced, 1, 0}});
    OfficeEligibilityContext ended;
    ended.on = today() + 10;  // the row still exists until EndDisgrace, but the disgrace is over
    CHECK(check_office_eligibility(world, rules, kSteward, 0, b, ended).empty());
}

TEST_CASE("court eligibility: the appointer faith check needs a policy and a reference") {
    const CourtRules rules = CourtRules::defaults();
    World world = make_world();
    const CharacterId a = make(world, able());
    const CharacterId emperor = make(world, able(1));
    const RefusingFaith refusing;
    const FaithPolicy orthodox;
    OfficeEligibilityContext context;
    context.faith = &refusing;
    CHECK(check_office_eligibility(world, rules, kSteward, 0, a, context).empty());  // no reference
    context.faith_reference = emperor;
    CHECK(check_office_eligibility(world, rules, kSteward, 0, a, context) ==
          OfficeDenials{{CourtDenial::FaithMismatch, 0, 0}});
    context.faith = &orthodox;
    CHECK(check_office_eligibility(world, rules, kSteward, 0, a, context).empty());
}

TEST_CASE("court eligibility: Church policy bars schismatic appointments and preserves existing holders") {
    auto rules = CourtRules::defaults();
    rules.offices[kOrderly - 1].faith_required = true;
    const CommandContent content{.court = &rules};
    World world = make_world();
    const DynastyId house(0);
    const auto candidate = make(world, able());
    const auto incumbent = make(world, able());
    const auto reference = make(world, able(1));
    const cmd::AssignOffice appointment{kOrderly, 1, candidate, court::kOfficeExceptional, {}};
    CHECK_FALSE(religion::house_barred_from_office(world, house));
    CHECK(validate_office_command(world, {}, appointment, content).has_value());
    REQUIRE(world.add_court_office(office(incumbent, kOrderly, 0)));

    const auto religion_rules = religion::ReligionRules::defaults();
    REQUIRE(world.enable_religion(religion_rules));
    CHECK_FALSE(religion::house_barred_from_office(world, house));
    auto faith = world.dynasty_faith(house);
    faith.pending_target = static_cast<std::uint8_t>(religion::FaithStance::Schism);
    faith.pending_since = today();
    faith.pending_due = today() + 180;
    REQUIRE(world.set_dynasty_faith(faith));
    CHECK(validate_office_command(world, {}, appointment, content).has_value());

    const auto* schism_faith = religion_rules.find_faith("old_believers");
    REQUIRE(schism_faith != nullptr);
    faith.faith = schism_faith->id;
    faith.stance = religion::FaithStance::Schism;
    faith.favor_x100 = 0;
    religion::clear_pending_stance(faith);
    REQUIRE(world.set_dynasty_faith(faith));

    auto church = world.religion().church;
    church.policy = religion::ChurchPolicy::Tolerance;
    REQUIRE(world.set_church_state(church));
    CHECK_FALSE(religion::house_barred_from_office(world, house));
    CHECK(validate_office_command(world, {}, appointment, content).has_value());

    const RefusingFaith refusing;
    OfficeEligibilityContext context;
    context.faith = &refusing;
    context.faith_reference = reference;
    for (const auto policy : {religion::ChurchPolicy::Normal, religion::ChurchPolicy::Persecution}) {
        church.policy = policy;
        REQUIRE(world.set_church_state(church));
        CHECK(religion::house_barred_from_office(world, house));
        CHECK_FALSE(religion::house_barred_from_office(world, DynastyId(1)));
        const auto verdict = validate_office_command(world, {}, appointment, content);
        REQUIRE_FALSE(verdict.has_value());
        CHECK(verdict.error().code == static_cast<std::uint16_t>(CourtDenial::FaithMismatch));
        CHECK(check_office_eligibility(world, rules, kOrderly, 1, candidate, context) ==
              OfficeDenials{{CourtDenial::FaithMismatch, 0, 0}});
        CHECK(check_office_eligibility(world, rules, kSteward, 0, candidate).empty());
        CHECK(due_office_releases(world, rules).empty());
    }
}

TEST_CASE("court eligibility: offices per person, the favourite does not count") {
    const CourtRules rules = CourtRules::defaults();
    REQUIRE(rules.balance.max_offices_per_person == 1);
    World world = make_world();
    const CharacterId a = make(world, able());
    const auto orderly = world.add_court_office(office(a, kOrderly, 0));
    REQUIRE(orderly);
    CHECK(check_office_eligibility(world, rules, kBedchamberman, 0, a) ==
          OfficeDenials{{CourtDenial::AlreadyHoldsOffice, kOrderly, 0}});
    CHECK(check_office_eligibility(world, rules, kFavourite, 0, a).empty());
    OfficeEligibilityContext recheck;
    recheck.recheck_office = *orderly;
    CHECK(check_office_eligibility(world, rules, kBedchamberman, 0, a, recheck).empty());

    const CharacterId f = make(world, able());
    REQUIRE(world.add_court_office(office(f, kFavourite, 0)));
    CHECK(check_office_eligibility(world, rules, kBedchamberman, 0, f).empty());
    REQUIRE(world.add_court_office(office(f, kOrderly, 1)));
    CHECK(check_office_eligibility(world, rules, kBedchamberman, 0, f) ==
          OfficeDenials{{CourtDenial::AlreadyHoldsOffice, kOrderly, 0}});
}

TEST_CASE("court eligibility: petitioner's house and the child head") {
    const CourtRules rules = CourtRules::defaults();
    World world = make_world();
    const CharacterId a = make(world, able());
    OfficeEligibilityContext context;
    context.petitioner = DynastyId(1);
    CHECK(check_office_eligibility(world, rules, kSteward, 0, a, context) ==
          OfficeDenials{{CourtDenial::NotInHouse, 0, 0}});
    context.petitioner = DynastyId(0);
    CHECK(check_office_eligibility(world, rules, kSteward, 0, a, context).empty());

    CharacterInit init = able();
    init.birth_date = Date::from_ymd(1687, 5, 21);  // 15 today, 16 tomorrow
    const CharacterId boy = make(world, init);
    REQUIRE(world.set_dynasty_head(DynastyId(0), boy));
    CHECK(check_office_eligibility(world, rules, kFavourite, 0, boy) ==
          OfficeDenials{{CourtDenial::TooYoung, 15, 16}, {CourtDenial::ChildHead, 0, 0}});
    OfficeEligibilityContext tomorrow;
    tomorrow.on = today() + 1;
    CHECK(check_office_eligibility(world, rules, kFavourite, 0, boy, tomorrow).empty());
}

TEST_CASE("court eligibility: seat reasons") {
    const CourtRules rules = CourtRules::defaults();
    World world = make_world();
    const CharacterId a = make(world, able());
    const CharacterId b = make(world, able());
    CHECK(check_office_eligibility(world, rules, kSteward, 1, a) ==
          OfficeDenials{{CourtDenial::NoSuchSeat, 0, 0}});
    const auto held = world.add_court_office(office(b, kSteward, 0));
    REQUIRE(held);
    CHECK(check_office_eligibility(world, rules, kSteward, 0, a) ==
          OfficeDenials{{CourtDenial::SeatOccupied, 0, 0}});
    OfficeEligibilityContext recheck;
    recheck.recheck_office = *held;
    CHECK(check_office_eligibility(world, rules, kSteward, 0, b, recheck).empty());

    // The governor's window opens on 1708-12-18.
    const Date opens = Date::from_ymd(1708, 12, 18);
    CHECK(check_office_eligibility(world, rules, kGovernor, 1, a) ==
          OfficeDenials{{CourtDenial::DateWindowClosed, opens - today(), 0}});
    OfficeEligibilityContext on;
    on.on = opens;
    CHECK(check_office_eligibility(world, rules, kGovernor, 1, a, on).empty());
    CHECK(codes(check_office_eligibility(world, rules, kGovernor, 7, a, on)) ==
          std::vector{CourtDenial::NoSuchSeat});

    CourtRules closed = rules;
    closed.offices[kSteward - 1].to_date = today() - 1;
    CHECK(check_office_eligibility(world, closed, kSteward, 0, b, recheck) ==
          OfficeDenials{{CourtDenial::DateWindowClosed, 0, 0}});
    closed.offices[kSteward - 1].to_date = today();
    CHECK(check_office_eligibility(world, closed, kSteward, 0, b, recheck).empty());
}

TEST_CASE("court eligibility: all reasons at once, ascending and stable") {
    const CourtRules rules = CourtRules::defaults();
    World world = make_world();
    const CharacterId holder = make(world, able(1));
    REQUIRE(world.add_court_office(office(holder, kTutor, 0)));

    CharacterInit init = able(1);
    init.sex = Sex::Female;
    init.birth_date = Date::from_ymd(1693, 1, 1);  // 10
    init.skills.fill(Fixed32::from_int(0));
    init.traits[0] = rules.find_office(kTutor)->requirements.not_traits[0];
    const CharacterId c = make(world, init);
    REQUIRE(world.set_dynasty_head(DynastyId(1), c));
    REQUIRE(world.add_court_office(office(c, kOrderly, 0)));
    family::PersonStatus status;
    status.character = c;
    status.flags = family::kPersonDisowned;  // a head cannot be tonsured (World refuses)
    status.disowned_on = today();
    REQUIRE(world.set_family_status(status));
    court::Disgrace disgrace;
    disgrace.character = c;
    disgrace.until = today() + 30;
    REQUIRE(world.set_court_disgrace(disgrace));

    const RefusingFaith refusing;
    OfficeEligibilityContext context;
    context.petitioner = DynastyId(0);
    context.faith = &refusing;
    context.faith_reference = holder;
    const OfficeDenials denials = check_office_eligibility(world, rules, kTutor, 0, c, context);
    CHECK(codes(denials) == std::vector{CourtDenial::TooYoung,
                                        CourtDenial::SexNotAllowed,
                                        CourtDenial::RankTooLow,
                                        CourtDenial::SkillTooLow,
                                        CourtDenial::ForbiddenTrait,
                                        CourtDenial::Disowned,
                                        CourtDenial::Disgraced,
                                        CourtDenial::FaithMismatch,
                                        CourtDenial::AlreadyHoldsOffice,
                                        CourtDenial::NotInHouse,
                                        CourtDenial::ChildHead,
                                        CourtDenial::SeatOccupied});
    CHECK(check_office_eligibility(world, rules, kTutor, 0, c, context) == denials);
    for (std::size_t i = 1; i < denials.size(); ++i) {
        CHECK(denials[i - 1].code <= denials[i].code);
    }
    CHECK(court_denial_key(CourtDenial::ChildHead).size() > 0);
}

TEST_CASE("court eligibility: soft and hard reasons") {
    for (std::uint16_t code = 0; code < 128; ++code) {
        const auto denial = static_cast<CourtDenial>(code);
        CHECK(is_soft_office_denial(denial) ==
              (denial == CourtDenial::RankTooLow || denial == CourtDenial::SkillTooLow));
    }
    CHECK_FALSE(office_denials_block({}, false));
    CHECK(office_denials_block({{CourtDenial::SeatOccupied, 0, 0}}, true));
}

TEST_CASE("court invariants: C-3 requires the hard requirements of a plain holder") {
    const CourtRules rules = CourtRules::defaults();
    World world = make_world();
    CharacterInit init = able();
    init.traits[0] = rules.find_office(kTutor)->requirements.not_traits[0];
    const CharacterId a = make(world, init);
    court::Office row = office(a, kTutor, 0);
    SUBCASE("plain: violation") {
        REQUIRE(world.add_court_office(row));
        CHECK_FALSE(check_court_invariants(world, rules).empty());
    }
    SUBCASE("in exceptional order") {
        row.flags = court::kOfficeExceptional;
        REQUIRE(world.add_court_office(row));
        CHECK(check_court_invariants(world, rules).empty());
    }
    SUBCASE("by the system") {
        row.flags = court::kOfficeBySystem;
        REQUIRE(world.add_court_office(row));
        CHECK(check_court_invariants(world, rules).empty());
    }
    SUBCASE("soft reasons do not violate C-3") {
        const CharacterId poor = make(world, able(1));  // honor 0 < 500, skills fine
        REQUIRE(world.add_court_office(office(poor, kTutor, 0)));
        CHECK(check_court_invariants(world, rules).empty());
    }
}
