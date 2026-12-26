#include "pat/content/m1_hot_reload.hpp"
#include "pat/content/m1_scenario.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/relations_causes.hpp"
#include "pat/sim/relations_commands.hpp"
#include "pat/sim/relations_systems.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/succession_rules.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>
#include <utility>

#include "family_event_checks.hpp"
#include "marriage_test_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat::sim;
namespace ev = pat::sim::events;
using pat::core::Fixed32;

const std::shared_ptr<const ev::EventSet>& shipped_events() {
    static const auto events = [] {
        const pat::data::DirectorySource source{std::filesystem::path(PATRIARCH_DATA_DIR)};
        const auto map = pat::mapdata::generate_map(pat::content::m1_map_params());
        const auto definitions = pat::content::load_m1_definitions(source, map);
        if (!definitions) {
            INFO(definitions.error().message);
            REQUIRE(definitions.has_value());
        }
        const auto compiled = pat::content::build_dev_event_set(definitions.value());
        if (!compiled) {
            INFO(compiled.error().message);
            REQUIRE(compiled.has_value());
        }
        return compiled.value();
    }();
    return events;
}

ev::Scope character_scope(CharacterId id) {
    return ev::Scope::make(ev::ScopeKind::Character, id.value());
}

struct House : pat::test::marriage::Scene {
    CharacterId older = person(groom_house, Sex::Male, Date::from_ymd(1677, 1, 1), groom);
    CharacterId younger = person(groom_house, Sex::Male, Date::from_ymd(1681, 1, 1), groom);
    CharacterId sister = person(groom_house, Sex::Female, Date::from_ymd(1682, 1, 1), groom);

    House() : Scene(Date::from_ymd(1703, 1, 1), Date::from_ymd(1659, 1, 1)) {
        REQUIRE(world.set_dynasty_head(groom_house, groom));
        REQUIRE(world.enable_economy());
    }

    economy::AccountRef account() const { return economy::AccountRef::of(groom_house); }
    ev::Scope scope() const { return ev::Scope::make(ev::ScopeKind::Dynasty, groom_house.value()); }

    Simulation start(SimulationConfig config = {}) {
        pat::test::start_game(world, groom_house);
        const auto relations = config.relations_rules;
        Simulation sim(std::move(world), std::move(config));
        if (relations) {
            install_relations_systems(sim, relations);
        }
        (void)install_event_systems(sim, shipped_events(), ev::Catalog::standard());
        return sim;
    }
};

const ev::Instance* offer(const Simulation& sim, std::string_view event) {
    const auto& queue = sim.world().event_state().queue;
    const auto key = ev::event_key(event);
    const auto found = std::ranges::find(queue, key, &ev::Instance::event_key);
    return found == queue.end() ? nullptr : &*found;
}

void require_applied(const Simulation& sim, const Command& command, CommandSource source) {
    const auto entries = sim.command_log().entries();
    const auto matches = [&](const LoggedCommand& entry) {
        return entry.date == sim.world().today() && entry.source == source && entry.command == command;
    };
    const auto found = std::ranges::find_if(entries, matches);
    REQUIRE(found != entries.end());
    REQUIRE(found->accepted());
    CHECK(std::ranges::count_if(entries, matches) == 1);
}

void apply_next(Simulation& sim, const Command& command) {
    REQUIRE(sim.submit(command));
    (void)sim.tick();
    require_applied(sim, command, CommandSource::External);
}

void set_level(Simulation& sim, CharacterId holder, CharacterId target, FeudLevel level) {
    const Command command{{}, cmd::SetFeudLevel{holder, target, level}};
    sim.restore_state(sim.world(), {command});
    (void)sim.tick();
    require_applied(sim, command, CommandSource::Internal);
    CHECK(sim.world().feud_level(holder, target) == level);
}

void answer(Simulation& sim,
            const House& house,
            std::string_view event,
            ev::Scope root,
            std::uint8_t option,
            std::string_view chronicle_key,
            CharacterId subject = {},
            CharacterId other = {},
            std::int64_t cost = 0) {
    CAPTURE(event);
    const auto* entry = offer(sim, event);
    REQUIRE(entry != nullptr);
    CHECK(entry->scope == root);
    CHECK(entry->recipient == house.groom_house);
    REQUIRE((entry->avail_mask & (1U << option)) != 0);
    const auto treasury = sim.world().treasury(house.account());
    const auto influence = sim.world().influence_x100(house.groom_house);
    const auto from = sim.world().today() + 1;
    apply_next(sim, {house.groom_house, cmd::ChooseEventOption{entry->instance, option}});
    (void)sim.tick();
    CHECK(offer(sim, event) == nullptr);
    CHECK(sim.world().treasury(house.account()) == treasury - cost);
    CHECK(sim.world().influence_x100(house.groom_house) == influence);
    pat::test::require_decision_note(sim.world(), house.groom_house, from, chronicle_key, subject, other);
}

}  // namespace

TEST_CASE("Family quarrels: yearly cooling reaches the older brother") {
    House house;
    auto level = FeudLevel::Cooling;
    SUBCASE("Cooling between brothers") {}
    SUBCASE("An established rivalry does not count as cooling") {
        level = FeudLevel::Rivalry;
    }
    REQUIRE(house.world.set_feud_level(house.older, house.younger, level, house.world.today()));
    auto sim = house.start();
    sim.run_days(3);  // Both brothers have had their yearly pulse.
    if (level != FeudLevel::Cooling) {
        CHECK(offer(sim, "quarrel.brothers") == nullptr);
        return;
    }
    const auto opinion = sim.world().get_opinion(house.younger, house.older);
    answer(sim,
           house,
           "quarrel.brothers",
           character_scope(house.older),
           0,
           "chronicle.quarrel_brothers_talk",
           house.older,
           house.younger);
    CHECK(sim.world().get_opinion(house.younger, house.older) == opinion + Fixed32::from_int(5));
    const auto sources = sim.world().opinion_sources(house.younger, house.older);
    REQUIRE(std::ranges::any_of(sources, [](const auto& source) {
        return source.reason == ev::kOpinionReasonEvent + 55 &&
               relations::reason_key(source.reason) == "relations.reason.code_555";
    }));
}

TEST_CASE("Family quarrels: seating, grievance and letter follow different relationships and levels") {
    House house;
    family::SuccessionState succession;
    succession.dynasty = house.groom_house;
    succession.designated_heir = house.younger;
    REQUIRE(house.world.set_family_succession(succession));
    const auto rules = std::make_shared<SuccessionRules>(SuccessionRules::defaults());
    auto sim = house.start({.succession_rules = rules});

    set_level(sim, house.younger, house.groom, FeudLevel::Rivalry);
    CHECK(offer(sim, "quarrel.grievance") == nullptr);
    CHECK(offer(sim, "quarrel.seating") == nullptr);

    set_level(sim, house.older, house.groom, FeudLevel::Rivalry);
    CHECK(offer(sim, "quarrel.seating") == nullptr);
    const auto grievance = sim.world().get_opinion(house.older, house.groom);
    answer(sim,
           house,
           "quarrel.grievance",
           character_scope(house.older),
           0,
           "chronicle.quarrel_grievance_hear",
           house.older,
           house.groom);
    CHECK(sim.world().get_opinion(house.older, house.groom) == grievance + Fixed32::from_int(6));

    set_level(sim, house.older, house.younger, FeudLevel::Rivalry);
    CHECK(offer(sim, "quarrel.grievance") == nullptr);
    CHECK(offer(sim, "quarrel.letter") == nullptr);
    const auto seating = sim.world().get_opinion(house.younger, house.older);
    answer(sim,
           house,
           "quarrel.seating",
           character_scope(house.older),
           0,
           "chronicle.quarrel_seating_yield",
           house.older,
           house.younger);
    CHECK(sim.world().get_opinion(house.younger, house.older) == seating + Fixed32::from_int(5));

    set_level(sim, house.older, house.younger, FeudLevel::Feud);
    CHECK(offer(sim, "quarrel.appanage") == nullptr);
    const auto letter = sim.world().get_opinion(house.older, house.younger);
    answer(sim,
           house,
           "quarrel.letter",
           character_scope(house.older),
           0,
           "chronicle.quarrel_letter_reply",
           house.older,
           house.younger);
    CHECK(sim.world().get_opinion(house.older, house.younger) == letter + Fixed32::from_int(6));
}

TEST_CASE("Family quarrels: a real estate promise turns a feud with the head into an appanage request") {
    House house;
    const auto estate =
        house.world.create_province(pat::core::StringId(3), house.groom_house, Fixed32::from_int(100));
    REQUIRE(estate.valid());
    auto sim = house.start();
    sim.run_days(3);

    const auto son = character_scope(house.older);
    const auto promise = ev::event_key("life_estate_review_promised");
    const auto opinion = sim.world().get_opinion(house.older, house.groom);
    answer(
        sim, house, "life.elder_son_estate", son, 0, "chronicle.life_elder_son_estate_review", house.older);
    REQUIRE(sim.world().has_event_flag(son, promise));
    CHECK(sim.world().get_opinion(house.older, house.groom) == opinion + Fixed32::from_int(5));
    CHECK(sim.world().provinces().owner[estate.index()] == house.groom_house);

    set_level(sim, house.older, house.groom, FeudLevel::Feud);
    CHECK(offer(sim, "quarrel.letter") == nullptr);
    answer(
        sim, house, "quarrel.appanage", son, 1, "chronicle.quarrel_appanage_delay", house.older, house.groom);
    CHECK_FALSE(sim.world().has_event_flag(son, promise));
    CHECK(sim.world().provinces().owner[estate.index()] == house.groom_house);
}

TEST_CASE("Family quarrels: peace answers charge only for a real gift after mediation") {
    House house;
    const auto opinion = Fixed32::from_int(-34);
    for (const auto& pair : {std::pair{house.older, house.younger}, std::pair{house.younger, house.older}}) {
        REQUIRE(house.world.add_opinion(pair.first, pair.second, opinion, 203));
        REQUIRE(house.world.set_feud_level(pair.first, pair.second, FeudLevel::Rivalry, house.world.today()));
    }
    auto mode = FeudMediationMode::Soften;
    constexpr std::int64_t gift_cost = 1000;
    std::uint8_t option = 0;
    SUBCASE("Head's intervention is free") {}
    SUBCASE("A paid answer gives a real gift to the participant") {
        option = 1;
    }
    SUBCASE("An empty treasury still allows waiting") {
        option = 2;
    }
    SUBCASE("A complete reconciliation leaves no untruced conflict") {
        mode = FeudMediationMode::Reconcile;
    }

    const cmd::MediateFeud mediation{house.older, house.younger, mode};
    const auto funds =
        preview_mediation(house.world, house.groom_house, mediation).cost_kop + (option == 2 ? 0 : gift_cost);
    REQUIRE(house.world.set_initial_treasury(house.account(), funds));
    const auto rules = std::make_shared<RelationsRules>(RelationsRules::defaults());
    auto sim = house.start({.relations_rules = rules});
    (void)sim.tick();
    CHECK(offer(sim, "quarrel.peace") == nullptr);
    const auto preview = preview_mediation(sim.world(), house.groom_house, mediation);
    REQUIRE(preview.allowed);
    REQUIRE(preview.delta_ab > Fixed32{});
    REQUIRE(preview.delta_ba > Fixed32{});
    apply_next(sim, {house.groom_house, mediation});
    CHECK(sim.world().treasury(house.account()) == funds - preview.cost_kop);
    CHECK(sim.world().get_opinion(house.older, house.younger) == opinion + preview.delta_ab);
    CHECK(sim.world().get_opinion(house.younger, house.older) == opinion + preview.delta_ba);
    const auto* pair = sim.world().feud_pair(house.older, house.younger);
    REQUIRE(pair != nullptr);
    if (mode == FeudMediationMode::Reconcile) {
        const auto truce_until = date_plus_months(sim.world().today(), rules->truce_months);
        REQUIRE(pair->has_truce(sim.world().today()));
        CHECK(pair->truce_until == truce_until);
        CHECK(offer(sim, "quarrel.peace") == nullptr);
        sim.run_days(2);  // The relations system clears one directional level per tick.
        CHECK(sim.world().feud_effective_level(house.older, house.younger) == FeudLevel::None);
        const auto* reconciled = sim.world().feud_pair(house.older, house.younger);
        REQUIRE(reconciled != nullptr);
        CHECK(reconciled->has_truce(sim.world().today()));
        CHECK(reconciled->truce_until == truce_until);
        CHECK(offer(sim, "quarrel.peace") == nullptr);
        CHECK(sim.world().treasury(house.account()) == funds - preview.cost_kop);
        return;
    }
    CHECK_FALSE(pair->has_truce(sim.world().today()));

    if (option == 0) {
        const auto ab = sim.world().get_opinion(house.older, house.younger);
        const auto ba = sim.world().get_opinion(house.younger, house.older);
        answer(sim,
               house,
               "quarrel.peace",
               house.scope(),
               option,
               "chronicle.quarrel_peace_head",
               house.older,
               house.younger);
        CHECK(sim.world().get_opinion(house.older, house.younger) == ab + Fixed32::from_int(4));
        CHECK(sim.world().get_opinion(house.younger, house.older) == ba + Fixed32::from_int(4));
    } else if (option == 1) {
        const auto before = sim.world().get_opinion(house.older, house.groom);
        const cmd::GiftToMember gift_command{house.older, FeudPayment::Money, gift_cost};
        const auto gift = preview_gift(sim.world(), house.groom_house, gift_command);
        REQUIRE(gift.allowed);
        REQUIRE(gift.delta_head > Fixed32{});
        answer(sim,
               house,
               "quarrel.peace",
               house.scope(),
               option,
               "chronicle.quarrel_peace_gift",
               house.older,
               house.groom,
               gift_cost);
        CHECK(sim.world().get_opinion(house.older, house.groom) == before + gift.delta_head);
    } else {
        const auto* peace = offer(sim, "quarrel.peace");
        REQUIRE(peace != nullptr);
        CHECK(peace->avail_mask == 0b101);
        answer(sim,
               house,
               "quarrel.peace",
               house.scope(),
               option,
               "chronicle.quarrel_peace_wait",
               house.older,
               house.younger);
    }
    CHECK(sim.world().feud_effective_level(house.older, house.younger) == FeudLevel::Cooling);
    CHECK(std::ranges::count_if(sim.command_log().entries(), [](const LoggedCommand& entry) {
              return type_of(entry.command) == CommandType::MediateFeud;
          }) == 1);
}

TEST_CASE("Family quarrels: court rumours need an appointment and three active conflicts") {
    House house;
    auto appointed = false;
    SUBCASE("No office holder") {}
    SUBCASE("An office holder brings the house's quarrels to court") {
        appointed = true;
    }
    constexpr court::OfficeTypeId steward = 4;
    house.world.add_honor(house.groom_house, 300);
    house.world.set_character_skill(house.older, Skill::Stewardship, Fixed32::from_int(15));
    auto sim = house.start({.court_rules = std::make_shared<CourtRules>(CourtRules::defaults())});
    if (appointed) {
        apply_next(sim, {{}, cmd::AssignOffice{steward, 0, house.older, 0, {}}});
        const auto* office = sim.world().court_office_at(steward, 0);
        REQUIRE(office != nullptr);
        CHECK(office->holder == house.older);
    }

    set_level(sim, house.older, house.younger, FeudLevel::Rivalry);
    CHECK(offer(sim, "quarrel.rumour") == nullptr);
    set_level(sim, house.older, house.sister, FeudLevel::Rivalry);
    CHECK(offer(sim, "quarrel.rumour") == nullptr);
    set_level(sim, house.younger, house.sister, FeudLevel::Rivalry);
    CHECK(house_conflict_count(sim.world(), house.groom_house) == 3);
    if (!appointed) {
        CHECK(offer(sim, "quarrel.rumour") == nullptr);
        return;
    }

    const auto honor = sim.world().dynasties().honor[house.groom_house.index()];
    answer(sim, house, "quarrel.rumour", house.scope(), 0, "chronicle.quarrel_rumour_admit", house.older);
    CHECK(sim.world().dynasties().honor[house.groom_house.index()] == honor - 3);
}

TEST_CASE("Family quarrels: a family death prompts a wake only while a conflict remains") {
    House house;
    auto conflict = false;
    SUBCASE("A peaceful house does not get the event") {}
    SUBCASE("A house at odds can gather") {
        conflict = true;
    }
    if (conflict) {
        REQUIRE(
            house.world.set_feud_level(house.older, house.younger, FeudLevel::Rivalry, house.world.today()));
    }
    auto sim = house.start();
    apply_next(sim, {{}, cmd::Die{house.sister, CauseOfDeath::Illness}});
    CHECK_FALSE(sim.world().is_alive(house.sister));
    if (!conflict) {
        CHECK(offer(sim, "quarrel.wake") == nullptr);
        return;
    }

    const auto unity = sim.world().dynasties().unity[house.groom_house.index()];
    answer(sim, house, "quarrel.wake", house.scope(), 0, "chronicle.quarrel_wake_gather");
    CHECK(sim.world().dynasties().unity[house.groom_house.index()] == unity + Fixed32::from_int(2));
}
