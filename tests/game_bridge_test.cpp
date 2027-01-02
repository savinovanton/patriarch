// The simulation -> UI bridge (E3-T12): palettes, window data, dates, and the guarantee that readers get
// consistent snapshots while the simulation thread runs.

#include "pat/game/character_portraits.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/crisis_text.hpp"
#include "pat/sim/demo_scenario.hpp"
#include "pat/sim/religion/rules.hpp"
#include "pat/sim/religion/text.hpp"
#include "pat/sim/runner.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <set>
#include <thread>

#include "ui_loc_fixture.hpp"

using namespace pat;

namespace {

sim::World demo_world(std::uint32_t provinces = 100, std::uint32_t dynasties = 10) {
    sim::demo::Config cfg;
    cfg.seed = 3;
    cfg.provinces = provinces;
    cfg.dynasties = dynasties;
    cfg.characters_per_dynasty = 6;
    return sim::demo::make_world(cfg);
}

}  // namespace

TEST_CASE("format_date: Julian dates with month names and layout from the string table") {
    const loc::Localizer& loc = test::ui_localizer();
    CHECK(game::format_date(loc, sim::Date::from_ymd(1703, 1, 1)) == "1 января 1703");
    CHECK(game::format_date(loc, sim::Date::from_ymd(1703, 5, 16)) == "16 мая 1703");
    CHECK(game::format_date(loc, sim::Date::from_ymd(1704, 2, 29)) == "29 февраля 1704");  // Julian leap year
    CHECK(game::format_date(loc, sim::Date::from_ymd(1725, 12, 31)) == "31 декабря 1725");
    static constexpr const char* kExpected[12] = {"января",
                                                  "февраля",
                                                  "марта",
                                                  "апреля",
                                                  "мая",
                                                  "июня",
                                                  "июля",
                                                  "августа",
                                                  "сентября",
                                                  "октября",
                                                  "ноября",
                                                  "декабря"};
    for (int m = 1; m <= 12; ++m) {
        const std::string text = game::format_date(loc, sim::Date::from_ymd(1710, m, 15));
        CHECK(text == "15 " + std::string(kExpected[m - 1]) + " 1710");
    }

    // Another language changes the month name and the order of the parts.
    loc::Localizer english = test::load_ui_localizer_with_english();
    const std::string_view chain[] = {"en", "ru"};
    REQUIRE(english.set_chain(chain) == 2);
    CHECK(game::format_date(english, sim::Date::from_ymd(1703, 5, 16)) == "May 16, 1703");
}

TEST_CASE("dynasty colours are distinct, opaque and stable") {
    std::set<std::uint32_t> colors;
    for (std::uint32_t i = 0; i < 64; ++i) {
        const std::uint32_t c = game::dynasty_color(sim::DynastyId(i));
        CHECK((c >> 24U) == 0xFFU);
        colors.insert(c);
        CHECK(c == game::dynasty_color(sim::DynastyId(i)));
    }
    CHECK(colors.size() >= 60);  // essentially all distinct
    CHECK(game::dynasty_color(sim::DynastyId{}) == game::kUnownedColor);
}

TEST_CASE("owner palette follows province ownership") {
    sim::World world = demo_world(100, 10);
    auto palette = game::owner_palette(world, 100);
    REQUIRE(palette.size() == 101);
    for (std::size_t i = 0; i < 100; ++i) {
        CHECK(palette[i + 1] == game::dynasty_color(world.provinces().owner[i]));
    }

    // Changing one owner changes exactly that entry.
    const sim::DynastyId before = world.provinces().owner[41];
    const sim::DynastyId other(before.valid() && before.value() == 3 ? 4U : 3U);
    world.set_province_owner(sim::ProvinceId(41), other);
    const auto changed = game::owner_palette(world, 100);
    for (std::size_t i = 0; i < palette.size(); ++i) {
        if (i == 42) {
            CHECK(changed[i] == game::dynasty_color(other));
            CHECK(changed[i] != palette[i]);
        } else {
            CHECK(changed[i] == palette[i]);
        }
    }

    // A map with more provinces than the world has leaves the extras unowned; fewer is fine too.
    CHECK(game::owner_palette(world, 150)[150] == game::kUnownedColor);
    CHECK(game::owner_palette(world, 20).size() == 21);
}

TEST_CASE("development palette maps values to a red-to-green ramp") {
    const sim::World world = demo_world(60, 6);
    const auto palette = game::development_palette(world, 60);
    REQUIRE(palette.size() == 61);
    for (std::size_t i = 0; i < 60; ++i) {
        CHECK(palette[i + 1] != 0U);
        CHECK((palette[i + 1] >> 24U) == 0xFFU);
    }
}

TEST_CASE("character snapshots describe real characters of a world") {
    sim::World world = demo_world(60, 6);
    const std::span<const std::uint8_t> alive = world.characters().ids.alive_flags();
    std::size_t checked = 0;
    std::size_t heads = 0;
    for (std::size_t i = 0; i < alive.size(); ++i) {
        if (alive[i] == 0) {
            continue;
        }
        const sim::CharacterId id(static_cast<std::uint32_t>(i));
        const ui::CharacterSnapshot s = game::character_snapshot(test::ui_localizer(), world, id);
        CHECK_FALSE(s.given_name.empty());
        CHECK_FALSE(s.patronymic.empty());
        CHECK_FALSE(s.surname.empty());
        CHECK(s.age == game::age_in_years(world.characters().birth_date[i], world.today()));
        CHECK(s.age >= 0);
        CHECK(test::ui_localizer().resolves(s.health));  // keys of the string table, not text
        CHECK(test::ui_localizer().resolves(s.role));
        CHECK(s.dynasty_name.find("[[") == std::string::npos);
        for (const ui::RelativeCard& card : s.family) {
            CHECK(card.kinship.find("[[") == std::string::npos);
        }
        CHECK(s.relations.front().find("[[") == std::string::npos);
        CHECK(s.relations.size() <= 400);
        CHECK(s.relations.size() >= 5);  // kin and acquaintances
        for (const int v : s.skills) {
            CHECK(v >= 0);
            CHECK(v <= ui::kSkillMax);
        }
        for (std::size_t k = 0; k < ui::kSkillCount; ++k) {
            CHECK(std::stoi(s.skill_explanations[k].value) == s.skills[k]);
        }
        // Women get the feminine surname form.
        if (world.characters().sex[i] == sim::Sex::Female) {
            const std::string& sn = s.surname;
            CHECK(((sn.size() >= 2 && sn.compare(sn.size() - 2, 2, "а") == 0) ||
                   sn.find("ая") != std::string::npos));
        }
        if (s.role == "ui.character.role.head") {
            ++heads;
        }
        // Deterministic.
        CHECK(game::character_snapshot(test::ui_localizer(), world, id) == s);
        ++checked;
    }
    CHECK(checked >= 30);
    CHECK(heads >= 1);
    CHECK(heads <= 6);
}

TEST_CASE("dynasty character snapshots use trait queries and explain displayed rounded skills") {
    const loc::Localizer& loc = test::ui_localizer();
    sim::World world(sim::Date::from_ymd(1703, 1, 1), 7);
    REQUIRE(world.enable_dynasty_mode());
    sim::CharacterInit init;
    init.dynasty = world.create_dynasty(core::StringId(0));
    init.birth_date = sim::Date::from_ymd(1670, 1, 1);
    init.health = core::Fixed32::from_int(90);
    init.stress = core::Fixed32::from_ratio(119, 2);
    init.piety = core::Fixed32::from_int(92);
    init.fertility = core::Fixed32::from_ratio(169, 4);
    init.loyalty_head = core::Fixed32::from_ratio(-21, 4);
    init.skills[0] = core::Fixed32::from_ratio(37, 4);
    init.skills[1] = core::Fixed32::from_int(18);
    const sim::CharacterId id = world.create_character(init);
    REQUIRE(id.valid());

    sim::TraitCatalog catalog;
    sim::TraitDef trait;
    trait.id = 1;
    trait.key = "ambitious";
    trait.name_key = "trait.ambitious.name";
    trait.desc_key = "trait.ambitious.desc";
    trait.skill_modifiers[0] = core::Fixed32::from_ratio(5, 4);
    trait.skill_modifiers[1] = core::Fixed32::from_int(10);
    trait.attribute_modifiers[static_cast<std::size_t>(sim::CharacterAttribute::Health)] =
        core::Fixed32::from_int(-20);
    trait.health_multiplier_permille = 500;
    trait.attribute_modifiers[static_cast<std::size_t>(sim::CharacterAttribute::Fertility)] =
        core::Fixed32::from_ratio(-11, 4);
    trait.fertility_multiplier_permille = 500;
    trait.attribute_modifiers[static_cast<std::size_t>(sim::CharacterAttribute::Stress)] =
        core::Fixed32::from_ratio(1, 2);
    trait.attribute_modifiers[static_cast<std::size_t>(sim::CharacterAttribute::Piety)] =
        core::Fixed32::from_int(10);
    trait.attribute_modifiers[static_cast<std::size_t>(sim::CharacterAttribute::LoyaltyHead)] =
        core::Fixed32::from_int(-10);
    catalog.definitions.push_back(trait);
    REQUIRE(sim::validate(catalog).has_value());
    REQUIRE(sim::grant_trait(world, catalog, id, trait.id) == sim::TraitStatus::Ok);
    const auto hash = world.compute_hash();

    const ui::CharacterSnapshot snapshot = game::character_snapshot(loc, world, id, &catalog);
    CHECK(snapshot.character_id == ui::FamilyId(id.value()));
    CHECK_FALSE(snapshot.archived);
    CHECK(snapshot.born_on == game::format_date(loc, init.birth_date));
    CHECK(snapshot.died_on.empty());
    CHECK(snapshot.death_cause.empty());
    REQUIRE(snapshot.age_explanation.terms.size() == 2);
    CHECK(snapshot.age_explanation.terms[0].value == snapshot.born_on);
    CHECK(snapshot.age_explanation.terms[1].value == game::format_date(loc, world.today()));
    CHECK(snapshot.health_value == 35);
    CHECK(snapshot.fertility == 20);  // (42.25 - 2.75) * 0.5 = 19.75.
    CHECK(snapshot.stress == 60);
    CHECK(snapshot.stress_label == "ui.character.level.high");
    CHECK(snapshot.piety == 100);
    CHECK(snapshot.piety_label == "ui.character.piety.personal");
    CHECK(snapshot.loyalty == -15);
    const auto base = game::character_snapshot(loc, world, id);
    CHECK(base.health_value == 90);
    CHECK(base.piety == 92);
    CHECK(base.loyalty == -5);
    CHECK(base.stress_label == "ui.character.level.low");  // use the unrounded value for thresholds
    CHECK(base.skills[0] == 9);
    CHECK(base.traits.empty());
    auto rules = sim::kDefaultDemography;
    rules.stress_high_from = 61;
    CHECK(game::character_snapshot(loc, world, id, &catalog, rules).stress_label == "ui.character.level.low");
    CHECK(snapshot.skills[0] == 11);  // 9.25 base + 1.25 trait, rounded from 10.5.
    CHECK(snapshot.skills[1] == 20);  // The effective simulation value is clamped.
    REQUIRE(snapshot.traits.size() == 1);
    CHECK(snapshot.traits[0] == loc.format(trait.name_key));
    CHECK(snapshot.health == "ui.health.weak");  // (90 - 20) * 0.5 = 35.
    REQUIRE(snapshot.skill_explanations[0].terms.size() == 3);
    CHECK(snapshot.skill_explanations[0].label == loc.format(ui::kSkillKeys[0]));
    CHECK(snapshot.skill_explanations[0].terms[0].label == loc.format("ui.explain.base"));
    CHECK(snapshot.skill_explanations[0].terms[0].value == "+9.25");
    CHECK(snapshot.skill_explanations[0].terms[1].label ==
          loc.format("ui.explain.trait_named", {loc::Arg("name", loc.format(trait.name_key))}));
    CHECK(snapshot.skill_explanations[0].terms[1].value == "+1.25");
    CHECK(snapshot.skill_explanations[0].terms[2].label == loc.format("ui.explain.rounding"));
    CHECK(snapshot.skill_explanations[0].terms[2].value == "+0.5");
    CHECK(snapshot.skill_explanations[1].terms.back().label == loc.format("ui.explain.clamp"));
    for (std::size_t skill = 0; skill < ui::kSkillCount; ++skill) {
        const ui::Explanation& explanation = snapshot.skill_explanations[skill];
        CHECK(explanation.value == std::to_string(snapshot.skills[skill]));
        double sum = 0;
        for (const ui::Explanation& term : explanation.terms) {
            sum += std::stod(term.value);
        }
        CHECK(sum == doctest::Approx(snapshot.skills[skill]));
    }

    const ui::Explanation health = game::character_explanation(
        loc,
        catalog,
        sim::attribute_breakdown(world, catalog, id, sim::CharacterAttribute::Health),
        "ui.health.weak");
    CHECK(health.value == "35");
    REQUIRE(health.terms.size() == 3);
    CHECK(health.terms.back().value == "-35");
    CHECK(health.terms.back().note == loc.format("ui.explain.multiplier", {loc::Arg("factor", "0.5")}));
    CHECK(snapshot.health_explanation.terms == health.terms);
    const auto check_total = [](const ui::Explanation& explanation, int displayed) {
        CHECK(explanation.value == std::to_string(displayed));
        double sum = 0;
        for (const auto& term : explanation.terms) {
            sum += std::stod(term.value);
        }
        CHECK(sum == doctest::Approx(displayed));
    };
    check_total(snapshot.health_explanation, snapshot.health_value);
    check_total(snapshot.stress_explanation, snapshot.stress);
    check_total(snapshot.piety_explanation, snapshot.piety);
    check_total(snapshot.loyalty_explanation, snapshot.loyalty);
    check_total(snapshot.fertility_explanation, snapshot.fertility);
    REQUIRE(snapshot.fertility_explanation.terms.size() == 4);
    CHECK(snapshot.fertility_explanation.terms.back().label == loc.format("ui.explain.rounding"));
    CHECK(snapshot.fertility_explanation.terms.back().value == "+0.25");

    REQUIRE(snapshot.trait_explanations.size() == 1);
    const auto& explained_trait = snapshot.trait_explanations.front();
    CHECK(explained_trait.label == loc.format(trait.name_key));
    CHECK(explained_trait.note == loc.format(trait.desc_key));
    const auto fertility_effect =
        std::ranges::find_if(explained_trait.terms, [&](const ui::Explanation& term) {
            return term.label == snapshot.fertility_explanation.label && term.value == "-19.75";
        });
    REQUIRE(fertility_effect != explained_trait.terms.end());
    CHECK(fertility_effect->note == loc.format("ui.explain.multiplier", {loc::Arg("factor", "0.5")}));
    CHECK(world.compute_hash() == hash);
    CHECK(world.characters().skills[id.index()][0] == init.skills[0]);
    CHECK(world.characters().health[id.index()] == init.health);
}

TEST_CASE("dynasty character snapshots select identity portraits for every sex and life stage") {
    const auto& loc = test::ui_localizer();
    sim::World world(sim::Date::from_ymd(1703, 1, 1), 7);
    REQUIRE(world.enable_dynasty_mode());
    sim::CharacterInit subject;
    subject.dynasty = world.create_dynasty(core::StringId(0));
    subject.birth_date = sim::Date::from_ymd(1680, 1, 1);
    subject.sex = sim::Sex::Male;
    const auto person = world.create_character(subject);
    CHECK(game::character_snapshot(loc, world, person).portrait_file.empty());
    world.set_character_portrait(person, 1);
    CHECK(game::character_snapshot(loc, world, person).portrait_file == "portraits/m_prime_0.jpg");
    subject.portrait = 1;
    subject.sex = sim::Sex::Female;
    CHECK(game::character_snapshot(loc, world, world.create_character(subject)).portrait_file ==
          "portraits/f_prime_0.jpg");
    subject.birth_date = sim::Date::from_ymd(1698, 1, 1);
    CHECK(game::character_snapshot(loc, world, world.create_character(subject)).portrait_file ==
          "portraits/f_child_0.jpg");
}

TEST_CASE("dynasty character snapshots explain family opinions in the relative's direction") {
    const auto& loc = test::ui_localizer();
    sim::World world(sim::Date::from_ymd(1703, 1, 1), 7);
    REQUIRE(world.enable_dynasty_mode());
    sim::CharacterInit init;
    init.dynasty = world.create_dynasty(core::StringId(0));
    init.birth_date = sim::Date::from_ymd(1650, 1, 1);
    const auto father = world.create_character(init);
    init.birth_date = sim::Date::from_ymd(1670, 1, 1);
    init.sex = sim::Sex::Female;
    const auto mother = world.create_character(init);
    init.sex = sim::Sex::Male;
    init.father = father;
    init.mother = mother;
    init.birth_date = sim::Date::from_ymd(1690, 1, 1);
    const auto child = world.create_character(init);
    REQUIRE(
        world.add_opinion(father, child, core::Fixed32::from_ratio(-21, 4), sim::kOpinionReasonHeirRivalry));
    REQUIRE(
        world.add_opinion(father, child, core::Fixed32::from_ratio(-9, 4), sim::kOpinionReasonTraitClash));
    REQUIRE(world.add_opinion(child, father, core::Fixed32::from_int(60), sim::kOpinionReasonKindred));

    const auto snapshot = game::character_snapshot(loc, world, child);
    REQUIRE(snapshot.family.size() == 2);
    const auto& opinion = snapshot.family[0];
    CHECK(opinion.opinion == -8);
    CHECK(opinion.opinion_explanation.headline == "-8");
    CHECK(opinion.opinion_explanation.value.empty());
    REQUIRE(opinion.opinion_explanation.terms.size() == 3);
    const auto& terms = opinion.opinion_explanation.terms;
    REQUIRE(loc.resolves("relations.reason.code_42"));
    REQUIRE(loc.resolves("ui.character.opinion.reason.trait_clash"));
    CHECK(terms[0].label == loc.format("relations.reason.code_42"));
    CHECK(terms[0].value == "-5.25");
    CHECK(terms[1].label == loc.format("ui.character.opinion.reason.trait_clash"));
    CHECK(terms[1].value == "-2.25");
    CHECK(terms[2].label == loc.format("ui.explain.rounding"));
    CHECK(terms[2].value == "-0.5");
    CHECK(snapshot.family[1].opinion_key == "ui.character.opinion.neutral");
    CHECK(snapshot.family[1].opinion_explanation.headline == "0");
    CHECK(snapshot.family[1].opinion_explanation.value.empty());
    CHECK(snapshot.family[1].opinion_explanation.terms.empty());

    REQUIRE(world.die(father, sim::CauseOfDeath::OldAge));
    const auto with_archived_father = game::character_snapshot(loc, world, child);
    REQUIRE(with_archived_father.family.size() == 2);
    CHECK(with_archived_father.family[0].opinion_key.empty());
    CHECK(with_archived_father.family[0].opinion_explanation.label.empty());

    const auto archived = game::character_snapshot(loc, world, father);
    REQUIRE(archived.family.size() == 1);
    CHECK(archived.family[0].opinion_key.empty());
    CHECK(archived.family[0].opinion_explanation.label.empty());
}

TEST_CASE("dynasty character snapshots show current offices, throne claims and marriage negotiations") {
    const loc::Localizer& loc = test::ui_localizer();
    const auto today = sim::Date::from_ymd(1703, 1, 1);
    sim::World world(today, 7);
    REQUIRE(world.enable_dynasty_mode());
    const auto house = world.create_dynasty(core::StringId(0));
    const auto other_house = world.create_dynasty(core::StringId(1));
    sim::CharacterInit init;
    init.dynasty = house;
    init.birth_date = sim::Date::from_ymd(1660, 1, 1);
    const auto head = world.create_character(init);
    init.birth_date = sim::Date::from_ymd(1680, 1, 1);
    const auto groom = world.create_character(init);
    init.dynasty = other_house;
    init.sex = sim::Sex::Female;
    const auto bride = world.create_character(init);
    REQUIRE(world.set_dynasty_head(house, head));

    sim::crisis::Realm realm;
    realm.enabled = 1;
    realm.throne_house = house;
    realm.line_house = house;
    realm.emperor = head;
    realm.reign_start = today;
    REQUIRE(world.set_crisis_realm(realm));
    REQUIRE(world.set_crisis_claim({groom, house, sim::crisis::ClaimBasis::Blood, today, 0}));

    sim::court::Office office;
    office.type = 1;  // Bedchamberman.
    office.holder = groom;
    office.since = today;
    REQUIRE(world.add_court_office(office));
    office.type = 2;  // Orderly.
    REQUIRE(world.add_court_office(office));

    sim::family::Negotiation negotiation;
    negotiation.initiator = house;
    negotiation.groom = groom;
    negotiation.bride = bride;
    negotiation.groom_house = house;
    negotiation.bride_house = other_house;
    negotiation.sent = today;
    negotiation.answer_due = today + 14;
    negotiation.dowry_source = other_house;
    const auto proposal = world.create_family_negotiation(negotiation);
    REQUIRE(proposal);

    const auto groom_card = game::character_snapshot(loc, world, groom);
    CHECK(groom_card.office ==
          loc.format("office.bedchamberman.name") + " · " + loc.format("office.orderly.name"));
    REQUIRE(loc.resolves("ui.character.claims.throne"));
    CHECK(groom_card.claims == loc.format("ui.character.claims.throne"));
    CHECK(groom_card.envoy_sent);
    CHECK(groom_card.marital == "marriage.negotiation.pending");
    const auto bride_card = game::character_snapshot(loc, world, bride);
    CHECK(bride_card.envoy_sent);
    CHECK(bride_card.marital == "marriage.negotiation.pending");
    CHECK(bride_card.office.empty());
    CHECK(bride_card.claims.empty());

    REQUIRE(world.close_family_negotiation(*proposal));
    CHECK_FALSE(game::character_snapshot(loc, world, groom).envoy_sent);
    CHECK_FALSE(game::character_snapshot(loc, world, bride).envoy_sent);
    REQUIRE(world.die(groom, sim::CauseOfDeath::Illness));
    world.advance_day();
    const auto archived = game::character_snapshot(loc, world, groom);
    CHECK(archived.archived);
    CHECK(archived.born_on == game::format_date(loc, sim::Date::from_ymd(1680, 1, 1)));
    CHECK(archived.died_on == game::format_date(loc, today));
    REQUIRE(loc.resolves("tooltip.event.enum.illness"));
    CHECK(archived.death_cause == loc.format("tooltip.event.enum.illness"));
    CHECK(archived.age == 23);
    REQUIRE(archived.age_explanation.terms.size() == 2);
    CHECK(archived.age_explanation.terms[1].value == archived.died_on);
    CHECK(archived.health_explanation.label.empty());
    CHECK(archived.fertility_explanation.label.empty());
    CHECK(archived.skill_explanations[0].label.empty());
    CHECK(archived.trait_explanations.empty());
    CHECK(archived.succession_explanation.label.empty());
    CHECK_FALSE(archived.education.available);
    CHECK(archived.health.empty());
    CHECK(archived.stress_label.empty());
    CHECK(archived.piety_label.empty());
    CHECK(archived.office.empty());
    CHECK(archived.claims.empty());
    CHECK_FALSE(archived.heir);
    CHECK_FALSE(archived.envoy_sent);
}

TEST_CASE("dynasty character snapshots follow the house succession law and its current heir") {
    const loc::Localizer& loc = test::ui_localizer();
    sim::World world(sim::Date::from_ymd(1703, 1, 1), 7);
    REQUIRE(world.enable_dynasty_mode());
    const auto house = world.create_dynasty(core::StringId(0));
    sim::CharacterInit init;
    init.dynasty = house;
    init.birth_date = sim::Date::from_ymd(1660, 1, 1);
    const auto head = world.create_character(init);
    init.father = head;
    init.birth_date = sim::Date::from_ymd(1680, 1, 1);
    const auto elder = world.create_character(init);
    init.birth_date = sim::Date::from_ymd(1685, 1, 1);
    const auto younger = world.create_character(init);
    REQUIRE(world.set_dynasty_head(house, head));

    const auto majorat = game::character_snapshot(loc, world, elder);
    CHECK(majorat.heir);
    CHECK(majorat.standing == "ui.character.standing.first_heir");
    CHECK(majorat.standing_note == "ui.character.standing.majorat_eldest");
    CHECK(majorat.succession_note == "ui.character.succession.majorat");
    CHECK(majorat.succession_rank == 1);
    CHECK(majorat.succession_explanation.value == "1");
    CHECK(majorat.succession_explanation.note == loc.format(majorat.succession_note));
    REQUIRE(majorat.succession_explanation.lines.size() == 1);
    CHECK(majorat.succession_explanation.lines[0] == loc.format("ui.character.succession.reason.eldest_son"));
    const auto second = game::character_snapshot(loc, world, younger);
    CHECK_FALSE(second.heir);
    CHECK(second.succession_rank == 2);

    world.set_dynasty_succession_law(house, sim::SuccessionLaw::Minorat);
    CHECK_FALSE(game::character_snapshot(loc, world, elder).heir);
    const auto minorat = game::character_snapshot(loc, world, younger);
    CHECK(minorat.heir);
    CHECK(minorat.standing == "ui.character.standing.first_heir");
    CHECK(minorat.standing_note.empty());
    CHECK(minorat.succession_note == "ui.character.succession.minorat");
    CHECK(loc.resolves(minorat.succession_note));

    world.set_dynasty_succession_law(house, sim::SuccessionLaw::Appointment);
    const auto pending_appointment = game::character_snapshot(loc, world, elder);
    CHECK_FALSE(pending_appointment.heir);
    CHECK(pending_appointment.standing == "ui.character.standing.member");
    CHECK(pending_appointment.standing_note.empty());
    CHECK(game::character_snapshot(loc, world, head).standing.empty());
    CHECK(pending_appointment.succession_note == "ui.character.succession.appointment");
    CHECK(loc.resolves(pending_appointment.succession_note));
    sim::family::SuccessionState row;
    row.dynasty = house;
    row.designated_heir = younger;
    REQUIRE(world.set_family_succession(row));
    const auto chosen = game::character_snapshot(loc, world, younger);
    CHECK(chosen.heir);
    CHECK(chosen.standing == "ui.character.standing.appointed");
    CHECK(chosen.succession_rank == 2);
    CHECK(chosen.succession_explanation.value == "2");
    REQUIRE(chosen.succession_explanation.lines.size() == 1);
    CHECK(chosen.succession_explanation.lines[0] == loc.format("ui.character.succession.reason.appointed"));
    CHECK(chosen.badge.empty());
    CHECK(game::dynasty_heir(world, house) == younger);
}

TEST_CASE("province heads and random characters") {
    const sim::World world = demo_world(60, 6);
    std::size_t with_head = 0;
    for (std::size_t p = 1; p <= 60; ++p) {
        const sim::CharacterId head = game::head_for_province(world, p);
        if (head.valid()) {
            ++with_head;
            CHECK(world.is_alive(head));
            // The head belongs to the dynasty that owns the province.
            CHECK(world.characters().dynasty[head.index()] == world.provinces().owner[p - 1]);
        }
    }
    CHECK(with_head >= 30);
    CHECK_FALSE(game::head_for_province(world, 0).valid());
    CHECK_FALSE(game::head_for_province(world, 9999).valid());

    std::set<std::uint32_t> picked;
    for (std::uint32_t seed = 0; seed < 50; ++seed) {
        const sim::CharacterId c = game::pick_character(world, seed);
        REQUIRE(c.valid());
        CHECK(world.is_alive(c));
        CHECK(game::pick_character(world, seed) == c);
        picked.insert(c.value());
    }
    CHECK(picked.size() > 10);
}

TEST_CASE("age_in_years uses Julian years") {
    CHECK(game::age_in_years(sim::Date::from_ymd(1625, 1, 1), sim::Date::from_ymd(1703, 1, 1)) == 78);
    const sim::Date born = sim::Date::from_ymd(1680, 6, 1);
    CHECK(game::age_in_years(born, sim::Date::from_ymd(1703, 5, 31)) == 22);
    CHECK(game::age_in_years(born, sim::Date::from_ymd(1703, 6, 2)) == 23);
    CHECK(game::age_in_years(sim::Date::from_ymd(1710, 1, 1), sim::Date::from_ymd(1703, 1, 1)) ==
          0);  // never negative
}

TEST_CASE("the UI can read snapshots while the simulation thread runs, and every snapshot is consistent") {
    sim::demo::Config cfg;
    cfg.seed = 9;
    cfg.provinces = 120;
    cfg.dynasties = 12;
    cfg.characters_per_dynasty = 8;
    const auto& localizer = test::ui_localizer();
    sim::SimulationRunner runner(sim::demo::make_simulation(cfg));
    runner.start();
    // Read the initial, midpoint and final worlds even if the worker outruns the UI.
    constexpr int kBatch = 64;
    int target = 0;

    std::uint64_t last_version = 0;
    std::int64_t last_tick = -1;
    std::size_t distinct_ticks = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (std::chrono::steady_clock::now() < deadline) {
        const std::uint64_t version = runner.snapshot_version();
        const std::shared_ptr<const sim::World> world = runner.latest_snapshot();

        REQUIRE(world != nullptr);
        CHECK(version >= last_version);
        // The snapshot is a whole, valid world: invariants hold and everything the UI derives from it agrees.
        const std::int64_t tick = world->calendar().tick_count();
        CHECK(tick >= last_tick);
        if (tick != last_tick) {
            ++distinct_ticks;
            CHECK(world->check_invariants().empty());
            const auto palette = game::owner_palette(*world, 120);
            for (std::size_t i = 0; i < 120; ++i) {
                CHECK(palette[i + 1] == game::dynasty_color(world->provinces().owner[i]));
            }
            const sim::CharacterId c = game::pick_character(*world, 5);
            if (c.valid()) {
                const ui::CharacterSnapshot s = game::character_snapshot(localizer, *world, c);
                CHECK(s.age == game::age_in_years(world->characters().birth_date[c.index()], world->today()));
            }
        }
        last_version = version;
        last_tick = tick;
        if (tick == target) {
            if (target == 2 * kBatch) {
                break;
            }
            target += kBatch;
            runner.step(kBatch);
        }
        std::this_thread::yield();  // leave the publisher CPU time while waiting for progress
    }
    runner.stop();
    CHECK(runner.snapshot_version() >= 3);
    CHECK(distinct_ticks >= 3);  // the simulation really advanced while we were reading
    CHECK(last_tick == 2 * kBatch);
}

TEST_CASE("dynasty character claim tooltip nests the actual Church contribution and its blessing reasons") {
    const auto& loc = test::ui_localizer();
    const auto today = sim::Date::from_ymd(1703, 5, 1);
    sim::World world(today, 733);
    REQUIRE(world.enable_dynasty_mode());
    const auto throne = world.create_dynasty({});
    const auto house = world.create_dynasty({});
    sim::CharacterInit init;
    init.dynasty = throne;
    init.birth_date = sim::Date::from_ymd(1650, 1, 1);
    const auto sovereign = world.create_character(init);
    init.dynasty = house;
    init.birth_date = sim::Date::from_ymd(1670, 1, 1);
    const auto claimant = world.create_character(init);
    REQUIRE(world.set_dynasty_head(throne, sovereign));
    REQUIRE(world.set_dynasty_head(house, claimant));

    sim::crisis::Realm realm;
    realm.enabled = 1;
    realm.throne_house = throne;
    realm.line_house = throne;
    realm.emperor = sovereign;
    realm.reign_start = today;
    REQUIRE(world.set_crisis_realm(realm));
    REQUIRE(world.set_crisis_claim({claimant, house, sim::crisis::ClaimBasis::Force, today, 0}));

    const auto crisis = sim::crisis::CrisisRules::defaults();
    const auto faith = sim::religion::ReligionRules::defaults();
    sim::CommandContent content{.crisis = &crisis};
    const auto card = [&](sim::CharacterId person, const sim::CommandContent* rules = nullptr) {
        return game::character_snapshot(
            loc, world, person, nullptr, sim::kDefaultDemography, nullptr, nullptr, rules);
    };
    const auto legacy = card(claimant);
    CHECK_FALSE(legacy.claims.empty());
    CHECK(legacy.claims_explanation.label.empty());
    const auto without_religion = card(claimant, &content);
    CHECK_FALSE(without_religion.claims_explanation.label.empty());

    const auto crisis_label = [&](std::uint16_t code) { return loc.format(sim::crisis::term_key(code)); };
    const auto find_term = [](const ui::Explanation& parent, std::string_view label) {
        return std::ranges::find(parent.terms, label, &ui::Explanation::label);
    };
    const auto church_without_source = find_term(without_religion.claims_explanation, crisis_label(16009));
    if (church_without_source != without_religion.claims_explanation.terms.end()) {
        CHECK(church_without_source->terms.empty());
    }

    REQUIRE(world.enable_religion(faith));
    auto row = world.dynasty_faith(house);
    row.favor_x100 = 8000;
    REQUIRE(world.set_dynasty_faith(row));
    auto church = world.religion().church;
    church.authority_x100 = 8000;
    church.head_form = sim::religion::HeadForm::Patriarch;
    REQUIRE(world.set_church_state(church));
    content.religion = &faith;
    const auto hash = world.compute_hash();

    const auto current = card(claimant, &content);
    const auto& tooltip = current.claims_explanation;
    CHECK(current.claims == legacy.claims);
    const auto church_support = find_term(tooltip, crisis_label(16009));
    REQUIRE(church_support != tooltip.terms.end());
    CHECK(church_support->value == "+25,0");
    CHECK(church_support->terms.size() == 2);
    const auto weight = find_term(*church_support, crisis_label(16021));
    REQUIRE(weight != church_support->terms.end());
    CHECK(weight->value == "−39,0");

    const auto rel_label = [&](std::uint16_t code) {
        return loc.format(sim::religion::text_key(sim::religion::kBreakdownTexts, code));
    };
    const auto blessing = find_term(*church_support, rel_label(21600));
    REQUIRE(blessing != church_support->terms.end());
    CHECK(blessing->value == "+64,0");
    REQUIRE(blessing->terms.size() == 4);
    for (std::size_t index = 0; index < blessing->terms.size(); ++index) {
        CHECK(blessing->terms[index].label == rel_label(static_cast<std::uint16_t>(21601 + index)));
    }
    const auto outside = find_term(tooltip, crisis_label(16011));
    REQUIRE(outside != tooltip.terms.end());
    const auto relief = find_term(*outside, crisis_label(16020));
    REQUIRE(relief != outside->terms.end());
    CHECK(relief->value == "+10,0");

    const auto no_claim = card(sovereign, &content);
    CHECK(no_claim.claims.empty());
    CHECK(no_claim.claims_explanation.label.empty());
    CHECK(world.compute_hash() == hash);
}

TEST_CASE("Portrait index follows supplied demography and freezes a memorial at its death stage") {
    sim::World world(sim::Date::from_ymd(1703, 1, 1), 7);
    REQUIRE(world.enable_dynasty_mode());
    sim::CharacterInit subject;
    subject.dynasty = world.create_dynasty(core::StringId(0));
    subject.birth_date = sim::Date::from_ymd(1686, 1, 2);
    subject.sex = sim::Sex::Male;
    subject.portrait = 1;
    const auto person = world.create_character(subject);
    auto rules = sim::kDefaultDemography;
    rules.prime_from = 17;
    CHECK(game::CharacterPortraitIndex(world).file(person) == "portraits/m_prime_0.jpg");
    CHECK(game::CharacterPortraitIndex(world, nullptr, rules).file(person) == "portraits/m_adolescent_0.jpg");
    REQUIRE(world.die(person, sim::CauseOfDeath::Illness));
    world.advance_day();
    CHECK(game::CharacterPortraitIndex(world, nullptr, rules).file(person) == "portraits/m_adolescent_0.jpg");
}
