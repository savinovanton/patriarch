#include "pat/core/bytes.hpp"
#include "pat/sim/court/appointment.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/eligibility.hpp"
#include "pat/sim/court/invariants.hpp"
#include "pat/sim/court/office_effects.hpp"
#include "pat/sim/economy/modifiers.hpp"
#include "pat/sim/economy/systems.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/replay.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <iterator>
#include <memory>
#include <span>

#include "world_fixture.hpp"

using namespace pat::sim;
using pat::core::Fixed32;
using pat::core::StringId;

namespace {

constexpr auto kStart = Date::from_ymd(1703, 5, 20);
constexpr std::uint64_t kSeed = 386;
constexpr DynastyId kCrown(0);
constexpr DynastyId kHouse(1);
constexpr DynastyId kLastHouse(2);
constexpr ProvinceId kProvince(0);
constexpr court::OfficeTypeId kBedchamberman = 1;
constexpr court::OfficeTypeId kSteward = 4;
constexpr court::OfficeTypeId kVoivode = 5;
constexpr court::OfficeTypeId kGovernor = 6;
constexpr court::OfficeTypeId kFavourite = 13;

struct Scene {
    World world{kStart, kSeed};
    std::shared_ptr<CourtRules> rules = std::make_shared<CourtRules>(CourtRules::defaults());
    std::shared_ptr<TraitCatalog> traits = std::make_shared<TraitCatalog>();
    CharacterId emperor;
    CharacterId head;
    CharacterId holder;
    CharacterId last;

    Scene() {
        REQUIRE(world.enable_dynasty_mode());
        for (const DynastyId house : {kCrown, kHouse, kLastHouse}) {
            REQUIRE(world.create_dynasty(StringId(1 + house.value())) == house);
            world.add_honor(house, 300);
        }
        emperor = person(kCrown);
        head = person();
        holder = person();
        last = person(kLastHouse);
        REQUIRE(world.set_dynasty_head(kCrown, emperor));
        REQUIRE(world.set_dynasty_head(kHouse, head));
        REQUIRE(world.set_dynasty_head(kLastHouse, last));
        REQUIRE(world.enable_economy(kCrown));
        REQUIRE(world.create_province(StringId(10), {}, Fixed32::from_int(100)) == kProvince);
        REQUIRE(world.set_province_owner_kind(kProvince, economy::OwnerKind::Crown));
        TraitDef trait;
        trait.id = rules->find_office(kFavourite)->grants_trait;
        traits->definitions.push_back(trait);
    }

    CharacterId person(DynastyId house = kHouse,
                       Sex sex = Sex::Male,
                       Date born = Date::from_ymd(1670, 1, 1),
                       std::int32_t skill = 15) {
        CharacterInit init;
        init.dynasty = house;
        init.sex = sex;
        init.birth_date = born;
        init.skills.fill(Fixed32::from_int(skill));
        const CharacterId character = world.create_character(init);
        REQUIRE(character.valid());
        return character;
    }

    CommandContent content() const { return {.traits = traits.get(), .court = rules.get()}; }

    Simulation simulation() const {
        Simulation result(world, {.traits = traits});
        install_court_systems(result, rules);
        return result;
    }
};

Command assign(court::OfficeTypeId type,
               CharacterId candidate,
               std::uint32_t locus = 0,
               DynastyId actor = kCrown,
               std::uint8_t flags = 0,
               CharacterId patron = {}) {
    return {actor, cmd::AssignOffice{type, locus, candidate, flags, patron}};
}

void check_rejection(const World& world,
                     const Command& command,
                     const CommandContent& content,
                     Rejection reason,
                     CourtDenial code = CourtDenial::None) {
    const auto verdict = validate(world, command, content);
    REQUIRE_FALSE(verdict.has_value());
    CHECK(verdict.error().reason == reason);
    CHECK(verdict.error().code == static_cast<std::uint16_t>(code));
    CHECK_FALSE(std::string_view(verdict.error().detail).empty());
}

void execute(Scene& scene, const Command& command) {
    REQUIRE(validate(scene.world, command, scene.content()).has_value());
    apply(scene.world, command, scene.content());
}

std::vector<events::Occurrence> office_events(const events::Dispatcher& dispatcher) {
    std::vector<events::Occurrence> office;
    std::ranges::copy_if(dispatcher.occurrences(), std::back_inserter(office), [](const auto& event) {
        return event.action == events::action::kOfficeAssigned ||
               event.action == events::action::kOfficeRemoved;
    });
    return office;
}

}  // namespace

TEST_CASE("court commands: a feud with the acting head blocks regular and exceptional appointments") {
    Scene s;
    REQUIRE(s.world.set_feud_level(s.head, s.holder, FeudLevel::Feud, s.world.today()));
    const auto normal = assign(kVoivode, s.holder, kProvince.value());
    const auto exceptional = assign(kVoivode, s.holder, kProvince.value(), kCrown, court::kOfficeExceptional);
    for (const auto& command : {normal, exceptional})
        check_rejection(s.world, command, s.content(), Rejection::InvalidState, CourtDenial::FeudRefusal);

    const auto petition_denials = check_office_eligibility(s.world,
                                                           *s.rules,
                                                           kVoivode,
                                                           kProvince.value(),
                                                           s.holder,
                                                           {.petitioner = kHouse, .faith_reference = {}});
    CHECK(petition_denials == OfficeDenials{{CourtDenial::FeudRefusal, 0, 0}});
    CHECK(court_denial_key(CourtDenial::FeudRefusal) == "court.denial.feud_refusal");
    CHECK(s.world.court().offices.empty());
}

TEST_CASE("court effects: feud reduces an incumbent's effects without removing the holder") {
    Scene s;
    constexpr court::OfficeTypeId kColonel = 8;
    auto& definition = s.rules->offices[kColonel - 1];
    definition.crown_income_permille = 1;
    definition.crown_expense_permille = -3;
    definition.court_cohesion_x100 = 101;
    definition.council_vote_weight = 1;
    const auto second = s.person();
    execute(s, assign(kColonel, s.holder));
    execute(s, assign(kColonel, second, 1));
    CHECK(court::office_effects(s.world, *s.rules) == court::OfficeEffects{2, -6, 202, 2});

    REQUIRE(s.world.set_feud_level(s.head, s.holder, FeudLevel::Rivalry, s.world.today()));
    REQUIRE(s.world.set_feud_level(second, s.head, FeudLevel::Rivalry, s.world.today()));
    CHECK(court::office_effects(s.world, *s.rules) == court::OfficeEffects{1, -4, 151, 1});

    REQUIRE(s.world.set_feud_level(s.head, s.holder, FeudLevel::Feud, s.world.today()));
    CHECK(court::office_effects(s.world, *s.rules) == court::OfficeEffects{0, -2, 75, 0});
    CHECK(check_court_invariants(s.world, *s.rules).empty());
    auto sim = s.simulation();
    (void)sim.tick();
    const auto* office = sim.world().court_office_at(kColonel, 0);
    REQUIRE(office != nullptr);
    CHECK(office->holder == s.holder);
}

TEST_CASE("court effects: the seat index follows appointments, removal and the court rebuild") {
    Scene s;
    s.world.add_honor(kHouse, 300);
    CHECK(court::office_effects(s.world, *s.rules) == court::OfficeEffects{});
    execute(s, assign(11, s.holder));
    execute(s, assign(10, s.last));
    execute(s, assign(12, s.person(kHouse, Sex::Male, Date::from_ymd(1650, 1, 1))));
    const auto treasurer = s.world.court().offices.front().id;
    const court::OfficeEffects expected{10, -10, 100, 1};
    CHECK(court::office_effects(s.world, *s.rules) == expected);
    s.world.rebuild_court_indexes();
    CHECK(court::office_effects(s.world, *s.rules) == expected);
    execute(s, {kHouse, cmd::ResignOffice{treasurer}});
    CHECK(court::office_effects(s.world, *s.rules) == court::OfficeEffects{0, 0, 100, 1});
}

TEST_CASE("court effects: empty seats, neutral loyalty and a change of guard commander are distinct") {
    Scene s;
    s.world.add_honor(kLastHouse, 300);
    CHECK_FALSE(court::guard_commander_loyalty(s.world, *s.rules, 8, 0));
    const auto general = s.person(kLastHouse, Sex::Male, Date::from_ymd(1660, 1, 1));
    execute(s, assign(9, general));
    CHECK(court::guard_commander_loyalty(s.world, *s.rules, 9, 0) == 0);
    execute(s, assign(8, s.holder, 1));
    s.world.set_character_loyalty_emperor(s.holder, Fixed32::from_int(-50));
    REQUIRE(s.world.add_opinion(s.head, s.emperor, Fixed32::from_int(65), 1));
    REQUIRE(s.world.add_opinion(s.last, s.emperor, Fixed32::from_int(-30), 1));
    CHECK(court::guard_commanders(s.world, *s.rules) == std::vector<CharacterId>{s.holder, general});
    CHECK(court::guard_commander_loyalty(s.world, *s.rules, 8, 1) == 65);
    CHECK_FALSE(court::guard_commander_loyalty(s.world, *s.rules, 8, 0));
    CHECK(court::guard_commander_loyalty(s.world, *s.rules, 9, 0) == -30);
    execute(s, {kHouse, cmd::ResignOffice{s.world.court().offices.back().id}});
    CHECK_FALSE(court::guard_commander_loyalty(s.world, *s.rules, 8, 1));
    CHECK(court::guard_commander_loyalty(s.world, *s.rules, 9, 0) == -30);
}

TEST_CASE("court effects: capped modifiers are applied once per occupied seat") {
    Scene s;
    auto& def = s.rules->offices[7];
    def.crown_income_permille = 800;
    def.crown_expense_permille = -700;
    def.court_cohesion_x100 = 6000;
    execute(s, assign(8, s.holder));
    execute(s, assign(8, s.last, 1));
    CHECK(court::office_effects(s.world, *s.rules) == court::OfficeEffects{1000, -1000, 10000, 0});
}

TEST_CASE("court effects: installing the economy before court still uses the acting voivode") {
    Scene s;
    s.world.set_character_piety(s.holder, Fixed32::from_int(100));
    execute(s, assign(kVoivode, s.holder, kProvince.value()));
    Simulation simulation(s.world, {.traits = s.traits});
    economy::install_economy_systems(simulation, economy::EconomyRules::defaults());
    install_court_systems(simulation, s.rules);
    (void)simulation.tick();
    CHECK(simulation.world().modifier_cache().value(kProvince.index()).profile() ==
          economy::AdministratorProfile{75, 60});
}

TEST_CASE("court commands: appointment validates the seat, appointer and first blocking eligibility reason") {
    Scene s;
    const auto command = assign(kSteward, s.holder);
    check_rejection(World(kStart, kSeed),
                    assign(kSteward, s.holder, 0, {}),
                    s.content(),
                    Rejection::InvalidState,
                    CourtDenial::NotInDynastyMode);
    check_rejection(s.world, command, {}, Rejection::InvalidState, CourtDenial::NoCourtRules);
    const auto reject =
        [&](const Command& candidate, Rejection reason, CourtDenial code = CourtDenial::None) {
            check_rejection(s.world, candidate, s.content(), reason, code);
        };
    reject(assign(0, s.holder), Rejection::InvalidArgument, CourtDenial::NoSuchOfficeType);
    reject(assign(kSteward, s.holder, 1), Rejection::UnknownEntity, CourtDenial::NoSuchSeat);
    reject(assign(kGovernor, s.holder), Rejection::InvalidState, CourtDenial::DateWindowClosed);
    reject(assign(kSteward, s.holder, 0, kHouse), Rejection::NotAuthorized, CourtDenial::NotAppointer);

    SUBCASE("crown without an acting head, system appointments and unsupported appointer kinds") {
        REQUIRE(s.world.set_dynasty_head(kCrown, {}));
        reject(command, Rejection::InvalidState, CourtDenial::NoEmperor);
        CHECK(validate(s.world, assign(kSteward, s.holder, 0, {}), s.content()).has_value());
        for (const auto kind :
             {OfficeAppointer::Council, OfficeAppointer::DynastyHead, OfficeAppointer::Church}) {
            s.rules->offices[kSteward - 1].appointer = kind;
            reject(
                assign(kSteward, s.holder, 0, {}), Rejection::InvalidState, CourtDenial::WrongAppointerKind);
        }
    }
    SUBCASE("invalid payload, soft denial and hard denial even in exceptional order") {
        reject(assign(kSteward, s.holder, 0, kCrown, court::kOfficeBySystem), Rejection::InvalidArgument);
        reject(assign(kSteward, s.holder, 0, kCrown, 0, CharacterId(99)), Rejection::UnknownEntity);
        const auto weak = s.person(kHouse, Sex::Male, Date::from_ymd(1670, 1, 1), 0);
        reject(assign(kSteward, weak), Rejection::InvalidState, CourtDenial::SkillTooLow);
        CHECK(validate(s.world, assign(kSteward, weak, 0, kCrown, court::kOfficeExceptional), s.content())
                  .has_value());
        const auto young = s.person(kHouse, Sex::Male, Date::from_ymd(1690, 1, 1), 0);
        reject(assign(kSteward, young, 0, kCrown, court::kOfficeExceptional),
               Rejection::InvalidState,
               CourtDenial::TooYoung);
        const auto woman = s.person(kHouse, Sex::Female);
        reject(assign(kSteward, woman), Rejection::InvalidState, CourtDenial::SexNotAllowed);
        reject(assign(kSteward, CharacterId(99)), Rejection::UnknownEntity, CourtDenial::NotAlive);
    }
    SUBCASE("an occupied place or a second counted office") {
        execute(s, command);
        reject(assign(kSteward, s.last), Rejection::InvalidState, CourtDenial::SeatOccupied);
        reject(assign(kBedchamberman, s.holder), Rejection::InvalidState, CourtDenial::AlreadyHoldsOffice);
    }
}

TEST_CASE("court commands: commission, resignation, dismissal and court favourite effects") {
    Scene s;
    const auto honor = s.world.dynasties().honor[kHouse.index()];
    execute(s, assign(kSteward, s.holder, 0, kCrown, 0, s.head));
    REQUIRE(s.world.court().offices.size() == 1);
    const auto first = s.world.court().offices.front();
    CHECK(first.appointer == kCrown);
    CHECK(first.patron == s.head);
    CHECK(s.world.dynasties().honor[kHouse.index()] ==
          honor + s.rules->find_office(kSteward)->honor_on_assign);
    CHECK(s.world.standing_changes(kHouse).back().reason == 301);

    execute(s, assign(kFavourite, s.holder));
    REQUIRE(s.world.court().offices.size() == 2);
    CHECK(check_court_invariants(s.world, *s.rules).empty());
    const auto favourite = s.world.court().offices.back().id;
    const auto trait = s.rules->find_office(kFavourite)->grants_trait;
    CHECK(check_revoke_trait(s.world, *s.traits, s.holder, trait) == TraitStatus::Ok);

    const auto reject = [&](const Command& command, Rejection reason, CourtDenial code = CourtDenial::None) {
        check_rejection(s.world, command, s.content(), reason, code);
    };
    reject({kCrown, cmd::ResignOffice{99}}, Rejection::UnknownEntity, CourtDenial::NoSuchSeat);
    reject({kCrown, cmd::DismissOffice{99}}, Rejection::UnknownEntity, CourtDenial::NoSuchSeat);
    reject({kCrown, cmd::ResignOffice{first.id}}, Rejection::NotAuthorized, CourtDenial::NotInHouse);
    reject({kHouse, cmd::ResignOffice{first.id, cmd::OfficeResignReason::Died}},
           Rejection::NotAuthorized,
           CourtDenial::InternalOnly);
    reject({kHouse, cmd::ResignOffice{first.id, static_cast<cmd::OfficeResignReason>(0)}},
           Rejection::InvalidArgument);
    reject({kHouse, cmd::DismissOffice{favourite}}, Rejection::NotAuthorized, CourtDenial::NotAppointer);
    reject({kCrown, cmd::DismissOffice{favourite, static_cast<cmd::OfficeDismissReason>(0)}},
           Rejection::InvalidArgument);
    reject({kCrown, cmd::DismissOffice{favourite, cmd::OfficeDismissReason::Investigation, 65535}},
           Rejection::InvalidArgument);

    execute(s, {kCrown, cmd::DismissOffice{favourite}});
    CHECK(s.world.court_disgrace(s.holder) == nullptr);
    CHECK(check_revoke_trait(s.world, *s.traits, s.holder, trait) == TraitStatus::Missing);
    const auto* dismissed = s.world.court_vacancy_at(kFavourite, 0);
    REQUIRE(dismissed != nullptr);
    CHECK(dismissed->reason == court::VacancyReason::Dismissed);
    CHECK(s.world.chronicle(kHouse).back().param == 3300 + kFavourite);

    execute(s, {kHouse, cmd::ResignOffice{first.id}});
    const auto* resigned = s.world.court_vacancy_at(kSteward, 0);
    REQUIRE(resigned != nullptr);
    CHECK(resigned->reason == court::VacancyReason::Resigned);
    CHECK(resigned->opened == kStart);
    CHECK(resigned->decide_by == kStart + s.rules->find_office(kSteward)->decision_delay_days);
    CHECK(resigned->previous_holder == s.holder);
    CHECK(s.world.chronicle(kHouse).back().param == 3200 + kSteward);

    execute(s, assign(kSteward, s.holder, 0, {}));
    CHECK(s.world.court_vacancy_at(kSteward, 0) == nullptr);
    REQUIRE(s.world.court().offices.size() == 1);
    const auto latest = s.world.court().offices.front();
    CHECK(latest.id > first.id);
    CHECK(latest.flags == court::kOfficeBySystem);
    CHECK_FALSE(latest.appointer.valid());
    CHECK(s.world.chronicle(kHouse).back().param == 3100 + kSteward);
    reject({kCrown, cmd::DismissOffice{latest.id}}, Rejection::NotAuthorized, CourtDenial::NotAppointer);
    execute(s, {{}, cmd::DismissOffice{latest.id, cmd::OfficeDismissReason::Event}});
    pat::test::require_valid(s.world);
}

TEST_CASE("COURT-A7: dismissing the favourite removes backing from already filed candidacies") {
    Scene s;
    execute(s, assign(kFavourite, s.holder));
    const auto favourite = s.world.court_office_at(kFavourite, 0)->id;
    const auto* office = s.rules->find_office(kBedchamberman);
    REQUIRE(office != nullptr);
    const std::array candidates{s.head, s.person()};
    std::array<court::Petition, 2> petitions;
    std::array<court::Contender, 2> before;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const auto vacancy = s.world.add_court_vacancy({.type = kBedchamberman,
                                                        .locus = static_cast<std::uint32_t>(i),
                                                        .opened = kStart,
                                                        .decide_by = kStart + office->decision_delay_days,
                                                        .previous_holder = {}});
        REQUIRE(vacancy.has_value());
        const auto petition = s.world.add_court_petition(
            {.vacancy = *vacancy, .petitioner = kHouse, .candidate = candidates[i], .submitted = kStart});
        REQUIRE(petition.has_value());
        petitions[i] = *s.world.find_court_petition(*petition);
        before[i] =
            court::office_score(s.world, *s.rules, *office, candidates[i], s.emperor, false, &petitions[i]);
        CHECK(before[i].terms.back() == s.rules->balance.favourite_points);
    }
    const auto unaffected = court::office_score(s.world, *s.rules, *office, s.last, s.emperor);

    execute(s, {kCrown, cmd::DismissOffice{favourite}});

    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const auto* pending = s.world.find_court_petition(petitions[i].id);
        REQUIRE(pending != nullptr);  // Losing the favourite removes backing, not the candidacy.
        CHECK(*pending == petitions[i]);
        const auto after =
            court::office_score(s.world, *s.rules, *office, candidates[i], s.emperor, false, pending);
        CHECK(after.terms.back() == 0);
        CHECK(after.score == before[i].score - s.rules->balance.favourite_points);
        for (std::size_t term = 0; term + 1 < after.terms.size(); ++term)
            CHECK(after.terms[term] == before[i].terms[term]);
    }
    CHECK(court::office_score(s.world, *s.rules, *office, s.last, s.emperor) == unaffected);
    pat::test::require_valid(s.world);
}

TEST_CASE(
    "court commands: voivode replaces the E9 administrator and the highest remaining office takes over") {
    Scene s;
    s.rules->offices[kGovernor - 1].from_date = kNoDate;
    const auto economy_rules = economy::EconomyRules::defaults();
    const economy::CourtAdministratorSource source(s.traits.get(), s.rules.get());
    s.world.set_character_skill(s.last, Skill::Stewardship, Fixed32::from_int(19));
    REQUIRE(s.world.set_province_administrator(kProvince, s.head));
    execute(s, assign(kVoivode, s.holder, kProvince.value(), kCrown, 0, s.head));
    CHECK(s.world.economy().provinces.administrator[kProvince.index()] == s.holder);
    REQUIRE(economy::refresh_modifier_cache(s.world, economy_rules, &source) == 1);
    CHECK(s.world.modifier_cache().value(0).profile().stewardship == 75);
    execute(s, assign(kGovernor, s.last, kProvince.value()));
    REQUIRE(economy::refresh_modifier_cache(s.world, economy_rules, &source) == 1);
    CHECK(s.world.modifier_cache().value(0).profile().stewardship == 95);
    CHECK(s.world.economy().provinces.administrator[kProvince.index()] == s.last);
    REQUIRE(s.world.court().offices.size() == 2);
    CHECK(s.world.court().offices.front().flags == court::kOfficeProvinceSeat);
    const auto governor = s.world.court().offices.back().id;
    execute(s, {kLastHouse, cmd::ResignOffice{governor}});
    CHECK(s.world.economy().provinces.administrator[kProvince.index()] == s.holder);
    REQUIRE(economy::refresh_modifier_cache(s.world, economy_rules, &source) == 1);
    CHECK(s.world.modifier_cache().value(0).profile().stewardship == 75);

    REQUIRE(s.world.set_province_owner_kind(kProvince, economy::OwnerKind::Church));
    Simulation sim = s.simulation();
    CHECK(sim.tick().internal_commands.applied == 1);
    CHECK(sim.world().court().offices.empty());
    CHECK(sim.world().court_vacancy_at(kVoivode, kProvince.value()) == nullptr);
    CHECK_FALSE(sim.world().economy().provinces.administrator[kProvince.index()].valid());
    REQUIRE(sim.command_log().entries().size() == 1);
    CHECK(std::get<cmd::ResignOffice>(sim.command_log().entries()[0].command.payload).reason ==
          cmd::OfficeResignReason::SeatClosed);
    pat::test::require_valid(sim.world());
}

TEST_CASE("court vacancy: twenty years without a player fill every opening by the configured deadline") {
    Scene s;
    // Cover the complete default court, including high-rank seats, with a supply of qualified adults.
    for (const auto house : {kHouse, kLastHouse}) {
        s.world.add_honor(house, 300);
        for (int i = 0; i < 25; ++i)
            (void)s.person(house, Sex::Male, Date::from_ymd(1668, 1, 1), 19);
    }
    Simulation sim = s.simulation();
    const auto until = Date::from_ymd(kStart.year() + 20, kStart.month(), kStart.ymd().day);
    int replacements = 0;
    while (sim.world().today() < until) {
        const auto day = sim.world().today().ymd();
        if (day.month == 1 && day.day == 1) {
            // Annual deaths exercise turnover after the original seats have been filled.
            const auto* incumbent = sim.world().court_office_at(kVoivode, kProvince.value());
            REQUIRE(incumbent != nullptr);
            REQUIRE(incumbent->holder != s.emperor);
            REQUIRE(sim.submit({{}, cmd::Die{incumbent->holder, CauseOfDeath::Illness}}));
            ++replacements;
        }
        const auto& tick = sim.tick();
        REQUIRE(tick.external_commands.rejected == 0);
        REQUIRE(tick.internal_commands.rejected == 0);
        for (const auto& seat : sim.world().court().vacancies) {
            const auto* def = s.rules->find_office(seat.type);
            REQUIRE(def != nullptr);
            const auto& balance = s.rules->balance;
            const auto limit = def->decision_delay_days + balance.max_postponements * balance.postpone_days;
            REQUIRE(tick.date - seat.opened < limit);
        }
    }
    CHECK(replacements == 20);
    CHECK(sim.world().court().vacancies.empty());
    CHECK(sim.world().court_office_at(kVoivode, kProvince.value()) != nullptr);
    CHECK(sim.world().court_office_at(kFavourite, 0) != nullptr);
    CHECK(new_court_vacancies(sim.world(), *s.rules).empty());
    CHECK(check_court_invariants(sim.world(), *s.rules).empty());
    pat::test::require_valid(sim.world());
}

TEST_CASE("court commands: same-tick death and tonsure free offices before event dispatch, and replay "
          "regenerates them") {
    Scene s;
    Simulation sim = s.simulation();
    auto dispatcher =
        install_event_systems(sim, std::make_shared<events::EventSet>(), events::Catalog::engine());
    ReplayRecorder recorder(kSeed, 386, kStart, 1);
    REQUIRE(sim.submit(assign(kVoivode, s.last, kProvince.value(), kCrown, 0, s.head)));
    REQUIRE(sim.submit(assign(kSteward, s.holder)));
    CHECK(sim.tick().external_commands.applied == 2);
    recorder.after_tick(sim);
    auto occurrences = office_events(*dispatcher);
    REQUIRE(occurrences.size() == 2);
    const auto scope = [](events::ScopeKind kind, auto id) { return events::Scope::make(kind, id.value()); };
    using enum events::ScopeKind;
    CHECK(occurrences[0].action == events::action::kOfficeAssigned);
    CHECK(occurrences[0].param == kVoivode);
    CHECK(occurrences[0].roots[0] == scope(Character, s.last));
    CHECK(occurrences[0].roots[1] == scope(Dynasty, kLastHouse));
    CHECK(occurrences[0].provided[0] == scope(Character, s.emperor));
    CHECK(occurrences[0].provided[1] == scope(Province, kProvince));
    CHECK(occurrences[0].provided[2] == scope(Dynasty, kHouse));

    const auto voivode = sim.world().court().offices.front().id;
    const auto steward = sim.world().court().offices.back().id;
    REQUIRE(sim.submit({{}, cmd::ResignOffice{steward, cmd::OfficeResignReason::Died}}));
    REQUIRE(sim.submit({{}, cmd::Die{s.last, CauseOfDeath::Illness}}));
    REQUIRE(sim.submit({kHouse, cmd::Tonsure{s.holder}}));
    const auto& tick = sim.tick();
    CHECK(tick.external_commands.applied == 2);
    CHECK(tick.external_commands.rejected == 1);
    CHECK(tick.internal_commands.applied == 2);
    recorder.after_tick(sim);
    CHECK(sim.world().dynasty_extinct(kLastHouse));
    CHECK(sim.world().is_tonsured(s.holder));
    CHECK(sim.world().court().offices.empty());
    CHECK_FALSE(sim.world().economy().provinces.administrator[kProvince.index()].valid());
    const auto* death = sim.world().court_vacancy_at(kVoivode, kProvince.value());
    const auto* tonsure = sim.world().court_vacancy_at(kSteward, 0);
    REQUIRE(death != nullptr);
    REQUIRE(tonsure != nullptr);
    CHECK(death->reason == court::VacancyReason::HolderDied);
    CHECK(tonsure->reason == court::VacancyReason::Tonsured);
    CHECK(death->opened == tick.date);
    CHECK(tonsure->opened == tick.date);
    const auto log = sim.command_log().entries();
    REQUIRE(log.size() == 7);
    CHECK(log[5] == LoggedCommand{tick.date,
                                  CommandSource::Internal,
                                  Rejection::None,
                                  {{}, cmd::ResignOffice{voivode, cmd::OfficeResignReason::Died}}});
    CHECK(log[6] == LoggedCommand{tick.date,
                                  CommandSource::Internal,
                                  Rejection::None,
                                  {{}, cmd::ResignOffice{steward, cmd::OfficeResignReason::Tonsured}}});
    occurrences = office_events(*dispatcher);
    REQUIRE(occurrences.size() == 2);
    CHECK(occurrences[0].action == events::action::kOfficeRemoved);
    CHECK(occurrences[0].param == kVoivode + 256 * 2);
    CHECK(occurrences[0].roots[0] == scope(Character, s.last));
    CHECK(occurrences[0].roots[1] == scope(Dynasty, kLastHouse));
    CHECK(occurrences[0].provided[0] == scope(Province, kProvince));
    CHECK(occurrences[0].provided[1] == scope(Character, s.emperor));
    CHECK(occurrences[1].param == kSteward + 256 * 3);

    const auto replay = recorder.finish(sim);
    CHECK(replay.commands.size() == 4);
    const auto decoded = deserialize_replay(serialize_replay(replay));
    REQUIRE(decoded.has_value());
    Simulation again = s.simulation();
    auto next = install_event_systems(again, std::make_shared<events::EventSet>(), events::Catalog::engine());
    CHECK(play_replay(again, decoded.value()).ok);
    CHECK(again.world().compute_hash() == sim.world().compute_hash());
    CHECK(office_events(*next) == occurrences);
    pat::test::require_valid(sim.world());
    CHECK(check_court_invariants(sim.world(), *s.rules).empty());
}

TEST_CASE("court disgrace: bounded dismissal applies penalties once, then expiry replays") {
    Scene s;
    constexpr std::uint16_t kDisgracedTrait = 23;
    constexpr std::uint16_t kDays = 3;
    TraitDef disgraced;
    disgraced.id = kDisgracedTrait;
    s.traits->definitions.insert(s.traits->definitions.begin(), disgraced);
    execute(s, assign(kVoivode, s.holder, kProvince.value()));

    const auto* office = s.world.court_office_at(kVoivode, kProvince.value());
    REQUIRE(office != nullptr);
    const auto vacancy_locus = office->locus;
    const auto id = office->id;
    const auto initial_honor = s.world.dynasties().honor[kHouse.index()];
    const auto honor_loss = s.rules->find_office(kVoivode)->honor_on_assign;
    REQUIRE(honor_loss > 0);
    const auto initial_favor = s.world.court_favor_x100(kHouse);
    const auto opinion_loss = -Fixed32::from_int(s.rules->balance.dismiss_opinion);
    const cmd::DismissOffice dismiss{id, cmd::OfficeDismissReason::Investigation, kDays};

    Simulation sim = s.simulation();
    ReplayRecorder recorder(kSeed, 386, kStart, 1);
    REQUIRE(sim.submit({kHouse, dismiss}));
    REQUIRE(sim.submit({kCrown, dismiss}));
    REQUIRE(sim.submit({kCrown, dismiss}));
    const auto& fired = sim.tick();
    CHECK(fired.external_commands.applied == 1);
    CHECK(fired.external_commands.rejected == 2);
    recorder.after_tick(sim);

    const Date until = fired.date + kDays;
    const auto* row = sim.world().court_disgrace(s.holder);
    REQUIRE(row != nullptr);
    CHECK(row->until == until);
    CHECK(row->reason == court::DisgraceReason::Investigation);
    CHECK(sim.world().find_court_office(id) == nullptr);
    const auto* vacancy = sim.world().court_vacancy_at(kVoivode, vacancy_locus);
    REQUIRE(vacancy != nullptr);
    CHECK(vacancy->previous_holder == s.holder);
    const auto notes = sim.world().chronicle(kHouse);
    REQUIRE(notes.size() >= 2);
    CHECK(notes[notes.size() - 2].param == 3300 + kVoivode);
    CHECK(notes.back().param == 3400 + kVoivode);
    CHECK(check_revoke_trait(sim.world(), *s.traits, s.holder, kDisgracedTrait) == TraitStatus::Ok);
    const auto denials = check_office_eligibility(sim.world(), *s.rules, kSteward, 0, s.holder);
    CHECK(std::ranges::find(denials, CourtDenial::Disgraced, &OfficeDenial::code) != denials.end());
    CHECK(office_denials_block(denials, true));

    const auto check_penalties = [&](const World& world) {
        CHECK(world.dynasties().honor[kHouse.index()] == initial_honor - honor_loss);
        const auto standing = world.standing_changes(kHouse);
        CHECK(std::ranges::count_if(standing, [](const auto& change) { return change.reason == 302; }) == 1);
        CHECK(world.court_favor_x100(kHouse) == initial_favor - s.rules->balance.disgrace_one_off_x100);
        const auto opinion = world.opinion_sources(s.holder, s.emperor);
        const auto source = std::ranges::find(opinion, 303, &OpinionSource::reason);
        REQUIRE(source != opinion.end());
        CHECK(source->value == opinion_loss);
    };
    check_penalties(sim.world());
    CHECK_FALSE(validate(sim.world(), {{}, cmd::EndDisgrace{s.holder}}, s.content()).has_value());

    while (sim.world().today() + 1 < until) {
        (void)sim.tick();
        recorder.after_tick(sim);
        REQUIRE(sim.world().court_disgrace(s.holder) != nullptr);
    }
    const cmd::EndDisgrace expire{s.holder};
    REQUIRE(sim.submit({kHouse, expire}));
    REQUIRE(sim.submit({{}, expire}));
    const auto& expired = sim.tick();
    REQUIRE(expired.date == until);
    CHECK(expired.external_commands.applied == 0);
    CHECK(expired.external_commands.rejected == 2);
    recorder.after_tick(sim);
    CHECK(sim.world().court_disgrace(s.holder) == nullptr);
    CHECK(sim.world().chronicle(kHouse).back().param == 3500);
    CHECK(check_revoke_trait(sim.world(), *s.traits, s.holder, kDisgracedTrait) == TraitStatus::Missing);
    CHECK(check_office_eligibility(sim.world(), *s.rules, kSteward, 0, s.holder).empty());
    check_penalties(sim.world());

    (void)sim.tick();
    recorder.after_tick(sim);
    check_penalties(sim.world());
    const auto log = sim.command_log().entries();
    CHECK(std::ranges::count_if(log, [&](const LoggedCommand& entry) {
              return entry == LoggedCommand{until, CommandSource::Internal, Rejection::None, {{}, expire}};
          }) == 1);
    CHECK(std::ranges::count_if(log, [](const LoggedCommand& entry) {
              return std::holds_alternative<cmd::EndDisgrace>(entry.command.payload) && entry.accepted();
          }) == 1);

    // The automatic step ran before these two external commands. A house has no authority
    // to lift disgrace, and the system actor can no longer find an expired row.
    CHECK(
        std::ranges::count(
            log, LoggedCommand{until, CommandSource::External, Rejection::NotAuthorized, {kHouse, expire}}) ==
        1);
    CHECK(std::ranges::count(
              log, LoggedCommand{until, CommandSource::External, Rejection::InvalidState, {{}, expire}}) ==
          1);

    const auto replay = recorder.finish(sim);
    REQUIRE(replay.commands.size() == 1);
    CHECK(replay.commands.front().command == Command{kCrown, dismiss});
    const auto decoded = deserialize_replay(serialize_replay(replay));
    REQUIRE(decoded.has_value());
    auto again = s.simulation();
    REQUIRE(play_replay(again, decoded.value()).ok);
    CHECK(again.world().compute_hash() == sim.world().compute_hash());
    CHECK(again.world().court_disgrace(s.holder) == nullptr);
    check_penalties(again.world());
}

TEST_CASE("court disgrace: full traits and two seats cannot cause a partial or duplicate penalty") {
    Scene s;
    const auto favourite_trait = s.rules->find_office(kFavourite)->grants_trait;
    for (std::uint16_t id : {std::uint16_t{23},
                             std::uint16_t{7},
                             std::uint16_t{6},
                             std::uint16_t{5},
                             std::uint16_t{4},
                             std::uint16_t{3},
                             std::uint16_t{2},
                             std::uint16_t{1}}) {
        TraitDef trait;
        trait.id = id;
        s.traits->definitions.insert(s.traits->definitions.begin(), trait);
    }
    execute(s, assign(kSteward, s.holder));
    execute(s, assign(kFavourite, s.holder));
    for (std::uint16_t id = 1; id <= 7; ++id)
        REQUIRE(grant_trait(s.world, *s.traits, s.holder, id) == TraitStatus::Ok);
    const auto steward = s.world.court_office_at(kSteward, 0)->id;
    const auto favourite = s.world.court_office_at(kFavourite, 0)->id;
    const Command remove_steward{kCrown, cmd::DismissOffice{steward, cmd::OfficeDismissReason::Purge, 2}};
    const Command remove_favourite{kCrown, cmd::DismissOffice{favourite, cmd::OfficeDismissReason::Event, 2}};
    const auto before = s.world.compute_hash();
    check_rejection(
        s.world, remove_steward, s.content(), Rejection::InvalidState, CourtDenial::ForbiddenTrait);
    CHECK(s.world.compute_hash() == before);

    auto sim = s.simulation();
    REQUIRE(sim.submit(remove_favourite));
    REQUIRE(sim.submit(remove_steward));
    const auto& fired = sim.tick();
    CHECK(fired.external_commands.applied == 1);
    CHECK(fired.external_commands.rejected == 1);
    const auto* row = sim.world().court_disgrace(s.holder);
    REQUIRE(row != nullptr);
    CHECK(row->reason == court::DisgraceReason::Event);
    CHECK(check_revoke_trait(sim.world(), *s.traits, s.holder, favourite_trait) == TraitStatus::Missing);
    CHECK(check_revoke_trait(sim.world(), *s.traits, s.holder, 23) == TraitStatus::Ok);
    CHECK(sim.world().court_offices_of(s.holder).empty());
    CHECK(sim.world().court_favor_x100(kHouse) ==
          s.world.court_favor_x100(kHouse) - s.rules->balance.disgrace_one_off_x100);
    (void)sim.tick();
    REQUIRE(sim.submit(assign(kSteward, s.holder)));
    CHECK(sim.tick().external_commands.applied == 1);
    CHECK(sim.world().court_disgrace(s.holder) == nullptr);
    CHECK(check_revoke_trait(sim.world(), *s.traits, s.holder, 23) == TraitStatus::Missing);
}

TEST_CASE("court disgrace: a record without the trait catalog bars appointments and clears on death") {
    Scene s;
    execute(s, assign(kVoivode, s.holder, kProvince.value()));
    const auto* office = s.world.court_office_at(kVoivode, kProvince.value());
    REQUIRE(office != nullptr);
    const auto id = office->id;
    constexpr std::uint16_t kDisgracedTrait = 23;

    Simulation sim(s.world);
    install_court_systems(sim, s.rules);
    REQUIRE(sim.submit({kCrown, cmd::DismissOffice{id, cmd::OfficeDismissReason::Sovereign, 30}}));
    REQUIRE(sim.tick().external_commands.applied == 1);
    REQUIRE(sim.world().court_disgrace(s.holder) != nullptr);
    const auto& traits = sim.world().characters().traits[s.holder.index()];
    CHECK(std::ranges::find(traits, kDisgracedTrait) == traits.end());
    auto content = s.content();
    content.traits = nullptr;
    check_rejection(sim.world(),
                    assign(kSteward, s.holder, 0, kCrown, court::kOfficeExceptional),
                    content,
                    Rejection::InvalidState,
                    CourtDenial::Disgraced);

    REQUIRE(sim.submit({{}, cmd::Die{s.holder, CauseOfDeath::Illness}}));
    REQUIRE(sim.tick().external_commands.applied == 1);
    CHECK_FALSE(sim.world().is_alive(s.holder));
    CHECK(sim.world().court_disgrace(s.holder) == nullptr);
}

TEST_CASE("court disgrace: a death frees the last slot for the next order in the same batch") {
    Scene s;
    execute(s, assign(kVoivode, s.holder, kProvince.value()));
    const auto* office = s.world.court_office_at(kVoivode, kProvince.value());
    REQUIRE(office != nullptr);
    const auto id = office->id;
    const auto until = s.world.today() + 30;
    for (std::size_t i = 0; i < court::kMaxDisgraces; ++i) {
        REQUIRE(s.world.set_court_disgrace({s.person(), until, court::DisgraceReason::Sovereign}));
    }
    const auto deceased = s.world.court().disgraces.front().character;
    auto sim = s.simulation();
    REQUIRE(sim.submit({{}, cmd::Die{deceased, CauseOfDeath::Illness}}));
    REQUIRE(sim.submit({kCrown, cmd::DismissOffice{id, cmd::OfficeDismissReason::Sovereign, 30}}));
    const auto& day = sim.tick();
    CHECK(day.external_commands.applied == 2);
    CHECK(day.external_commands.rejected == 0);
    CHECK(sim.world().court_disgrace(deceased) == nullptr);
    CHECK(sim.world().court_disgrace(s.holder) != nullptr);
    CHECK(sim.world().court().disgraces.size() == court::kMaxDisgraces);
    CHECK(sim.world().check_invariants().empty());
    const auto log = sim.command_log().entries();
    CHECK(std::ranges::count(log,
                             LoggedCommand{day.date,
                                           CommandSource::Internal,
                                           Rejection::None,
                                           {{}, cmd::EndDisgrace{deceased}}}) == 1);
}

TEST_CASE("court commands: every wire tag uses two bytes and the command log round-trips") {
    const std::array commands{
        assign(kVoivode, CharacterId(55), 12, kCrown, court::kOfficeExceptional, CharacterId(56)),
        Command{{}, cmd::ResignOffice{17, cmd::OfficeResignReason::Tonsured}},
        Command{kCrown, cmd::DismissOffice{18, cmd::OfficeDismissReason::Purge, 300}},
    };
    CommandLog log;
    std::uint16_t expected_tag = 128;
    for (const Command& command : commands) {
        CHECK(static_cast<std::uint16_t>(type_of(command)) == expected_tag);
        pat::core::ByteWriter out;
        write_command(out, command);
        REQUIRE(out.data().size() >= 2);
        CHECK(out.data()[0] == expected_tag);
        CHECK(out.data()[1] == 1);
        pat::core::ByteReader in(out.data());
        Command decoded;
        REQUIRE(read_command(in, decoded));
        CHECK(decoded == command);
        const auto bytes = std::span(out.data());
        pat::core::ByteReader truncated(bytes.first(bytes.size() - 1));
        CHECK_FALSE(read_command(truncated, decoded));
        log.append({kStart, CommandSource::External, Rejection::None, command});
        ++expected_tag;
    }
    const auto decoded = CommandLog::deserialize(log.serialize());
    REQUIRE(decoded.has_value());
    CHECK(decoded.value() == log);
}

TEST_CASE("court commands: E11 sees same-day appointments and dismissal in journal order") {
    Scene s;
    auto type = kSteward;
    SUBCASE("ordinary office") {}
    SUBCASE("COURT-A7 favourite removal hook") {
        type = kFavourite;
    }
    Simulation sim = s.simulation();
    const auto catalog = events::Catalog::engine();
    for (const char* name : {"on_office_assigned", "on_office_removed"}) {
        const auto* entry = catalog.find_on_action(name);
        REQUIRE(entry != nullptr);
        CHECK_FALSE(entry->reserved);
        CHECK_FALSE(entry->dormant);
    }
    const auto dispatcher = install_event_systems(sim, std::make_shared<events::EventSet>(), catalog);
    const auto id = sim.world().court().meta.next_office_id;
    REQUIRE(sim.submit(assign(type, s.holder)));
    REQUIRE(sim.submit({kCrown, cmd::DismissOffice{id, cmd::OfficeDismissReason::Purge}}));
    REQUIRE(sim.submit(assign(type, s.last)));
    CHECK(sim.tick().external_commands.applied == 3);
    const auto occurrences = office_events(*dispatcher);
    REQUIRE(occurrences.size() == 3);
    CHECK(occurrences[0].action == events::action::kOfficeAssigned);
    CHECK(occurrences[0].roots[0].id == s.holder.value());
    CHECK(occurrences[1].action == events::action::kOfficeRemoved);
    CHECK(occurrences[1].roots[0].id == s.holder.value());
    CHECK(occurrences[1].roots[1] == events::Scope{events::ScopeKind::Dynasty, kHouse.value()});
    CHECK(occurrences[1].provided[1] == events::Scope{events::ScopeKind::Character, s.emperor.value()});
    CHECK(occurrences[1].param == type + 256 * 13);
    CHECK(occurrences[2].action == events::action::kOfficeAssigned);
    CHECK(occurrences[2].roots[0].id == s.last.value());
    const auto* office = sim.world().court_office_at(type, 0);
    REQUIRE(office != nullptr);
    CHECK(office->holder == s.last);
}

TEST_CASE("court commands model: every occupied seat has a living eligible holder after the tick") {
    Scene s;
    std::array<CharacterId, 8> candidates;
    for (auto& who : candidates) {
        who = s.person();
    }
    Simulation sim = s.simulation();
    std::array<CharacterId, 2> expected;
    const auto check_seats = [&] {
        for (std::uint32_t seat = 0; seat < expected.size(); ++seat) {
            CAPTURE(seat);
            const auto* row = sim.world().court_office_at(kBedchamberman, seat);
            if (expected[seat].valid()) {
                REQUIRE(row != nullptr);
                CHECK(row->holder == expected[seat]);
                CHECK(sim.world().is_alive(row->holder));
                OfficeEligibilityContext recheck;
                recheck.recheck_office = row->id;
                CHECK(check_office_eligibility(sim.world(), *s.rules, row->type, seat, row->holder, recheck)
                          .empty());
            } else {
                CHECK(row == nullptr);
            }
        }
        CHECK(check_court_invariants(sim.world(), *s.rules).empty());
        pat::test::require_valid(sim.world());
    };
    for (std::size_t round = 0; round < candidates.size() / expected.size(); ++round) {
        for (std::uint32_t seat = 0; seat < expected.size(); ++seat) {
            expected[seat] = candidates[round * expected.size() + seat];
            REQUIRE(sim.submit(assign(kBedchamberman, expected[seat], seat)));
        }
        CHECK(sim.tick().external_commands.applied == 2);
        check_seats();
        REQUIRE(sim.submit({{}, cmd::Die{expected[0], CauseOfDeath::Illness}}));
        REQUIRE(sim.submit({kHouse, cmd::Tonsure{expected[1]}}));
        CHECK(sim.tick().internal_commands.applied == 2);
        expected = {};
        check_seats();
    }
}
