#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/game/family_tree.hpp"
#include "pat/game/marriage_search.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/dynasty_standing.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/succession.hpp"
#include "pat/ui/family_tree_layout.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <string_view>
#include <vector>

#include "marriage_test_fixture.hpp"
#include "ui_loc_fixture.hpp"
#include "world_fixture.hpp"

using namespace pat;

namespace {

struct TreeFamily {
    sim::World world{sim::Date::from_ymd(1703, 1, 1), 7};
    sim::DynastyId house;
    sim::DynastyId other;
    sim::CharacterId grandfather;
    sim::CharacterId head;
    sim::CharacterId wife;
    sim::CharacterId son;
    sim::CharacterId daughter;
    sim::CharacterId unrelated;

    TreeFamily() {
        REQUIRE(world.enable_dynasty_mode());
        house = world.create_dynasty(core::StringId(0));
        other = world.create_dynasty(core::StringId(1));
        grandfather = add(house, 1625, sim::Sex::Male);
        head = add(house, 1660, sim::Sex::Male, grandfather);
        wife = add(other, 1665, sim::Sex::Female);
        REQUIRE(world.marry(head, wife));
        son = add(house, 1685, sim::Sex::Male, head, wife);
        daughter = add(other, 1688, sim::Sex::Female, head, wife);
        unrelated = add(other, 1660, sim::Sex::Male);
        REQUIRE(world.set_dynasty_head(house, head));
        REQUIRE(world.set_dynasty_head(other, unrelated));
        REQUIRE(world.die(grandfather, sim::CauseOfDeath::OldAge));
        test::start_game(world, house);
    }

    sim::CharacterId add(sim::DynastyId dynasty,
                         int year,
                         sim::Sex sex,
                         sim::CharacterId father = {},
                         sim::CharacterId mother = {}) {
        sim::CharacterInit init;
        init.dynasty = dynasty;
        init.birth_date = sim::Date::from_ymd(year, 1, 1);
        init.sex = sex;
        init.father = father;
        init.mother = mother;
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }
};

struct MarriageFamily : test::marriage::Scene {
    sim::MarriageRules rules = sim::MarriageRules::defaults();

    MarriageFamily() {
        REQUIRE(world.set_dynasty_head(groom_house, person(groom_house, sim::Sex::Male)));
        REQUIRE(world.set_dynasty_head(bride_house, person(bride_house, sim::Sex::Male)));
    }

    void execute(const sim::Command& command) {
        const sim::CommandContent content{.marriage = &rules};
        REQUIRE(sim::validate(world, command, content).has_value());
        sim::apply(world, command, content);
    }
};

const ui::FamilyPerson& person(const ui::FamilyTreeSnapshot& tree, sim::CharacterId id) {
    const auto found = std::find_if(tree.people.begin(), tree.people.end(), [&](const auto& entry) {
        return entry.id.value() == id.value();
    });
    REQUIRE(found != tree.people.end());
    return *found;
}

}  // namespace

TEST_CASE("family bridge: the heir's pending envoy and the answering house come from the same world") {
    const auto& loc = test::ui_localizer();
    for (const bool outgoing : {true, false}) {
        CAPTURE(outgoing);
        TreeFamily f;
        const auto rules = sim::MarriageRules::defaults();
        const auto bride = f.add(f.other, 1684, sim::Sex::Female);
        const auto snapshot = [&] { return game::family_tree_snapshot(loc, f.world, f.head, &rules); };
        const auto before = snapshot();
        REQUIRE(before.heir.value() == f.son.value());
        CHECK(before.heir_match.state == ui::FamilyMatchState::Available);
        CHECK(game::family_tree_snapshot(loc, f.world, f.unrelated).heir_match.state ==
              ui::FamilyMatchState::Hidden);

        const auto sender = outgoing ? f.house : f.other;
        REQUIRE(sim::can_send_envoy(f.world, rules, sender, f.son, bride, false).empty());
        const auto id = sim::send_marriage_envoy(f.world, rules, sender, f.son, bride, false);
        REQUIRE(id != 0);
        const auto hash = f.world.compute_hash();
        const auto during = snapshot();
        CHECK(during.heir == before.heir);
        CHECK(during.heir_match.state ==
              (outgoing ? ui::FamilyMatchState::Outgoing : ui::FamilyMatchState::Incoming));
        CHECK(during.heir_match.other_house == game::house_display_name(loc, f.world, f.other));
        CHECK(person(during, f.son).envoy_sent);
        CHECK(f.world.compute_hash() == hash);
        REQUIRE(sim::can_withdraw_envoy(f.world, sender, id).empty());
        sim::withdraw_marriage_envoy(f.world, rules, id);
        CHECK(snapshot().heir_match == before.heir_match);
        REQUIRE(f.world.marry(f.son, bride));
        CHECK(snapshot().heir_match.state == ui::FamilyMatchState::Hidden);
    }
}

TEST_CASE("family bridge preserves actual family links, external relatives and archived people") {
    TreeFamily f;
    const auto& loc = test::ui_localizer();
    const auto before = f.world.compute_hash();
    const auto tree = game::family_tree_snapshot(loc, f.world, f.head);
    CHECK(tree.house == game::dynasty_name(f.house));
    CHECK(tree.head.value() == f.head.value());
    CHECK(tree.focus.value() == f.head.value());
    CHECK(tree.heir.value() ==
          sim::resolve_successor(f.world, sim::SuccessionRules::defaults(), f.house, f.head).winner.value());
    REQUIRE(tree.people.size() == 5);
    CHECK(person(tree, f.head).father.value() == f.grandfather.value());
    CHECK(person(tree, f.head).spouse.value() == f.wife.value());
    CHECK(person(tree, f.wife).spouse.value() == f.head.value());
    CHECK(person(tree, f.son).father.value() == f.head.value());
    CHECK(person(tree, f.son).mother.value() == f.wife.value());
    CHECK(person(tree, f.daughter).father.value() == f.head.value());
    CHECK_FALSE(person(tree, f.wife).member);
    CHECK_FALSE(person(tree, f.daughter).member);
    CHECK(person(tree, f.son).member);
    const auto& dead = person(tree, f.grandfather);
    CHECK(dead.archived);
    CHECK(dead.birth_year == 1625);
    CHECK(dead.death_year == 1703);
    CHECK(dead.age == 78);
    CHECK(dead.full_name == game::character_display_name(f.world, f.grandfather));
    CHECK_FALSE(dead.name.empty());
    CHECK_FALSE(dead.spouse.valid());
    CHECK(game::family_tree_snapshot(loc, f.world, f.head) == tree);
    CHECK(f.world.compute_hash() == before);

    const auto card = game::character_snapshot(loc, f.world, f.head);
    CHECK(dead.name == "Василий");
    CHECK(card.given_name == "Иван");
    CHECK(card.patronymic == "Васильевич");
    CHECK(game::character_snapshot(loc, f.world, f.son).patronymic == "Иванович");
    CHECK(game::character_snapshot(loc, f.world, f.daughter).patronymic == "Ивановна");
    REQUIRE(card.family.size() == 4);
    CHECK(card.family.front().name == dead.full_name);
    CHECK(card.family[1].name == person(tree, f.wife).full_name);
    const auto* married = std::get_if<ui::marriage_status::Married>(&card.marriage_status);
    REQUIRE(married != nullptr);
    CHECK(married->spouse.value() == f.wife.value());
    CHECK(married->since.empty());
    CHECK_FALSE(married->dowry_kop.has_value());
    CHECK(card.marital == "marriage.state.active");

    const auto partner = game::character_snapshot(loc, f.world, f.wife);
    REQUIRE_FALSE(partner.family.empty());
    CHECK(partner.family.front().name == person(tree, f.head).full_name);
    CHECK(partner.family.front().kinship.starts_with(loc.format("ui.character.kin.husband")));
    const auto son_card = game::character_snapshot(loc, f.world, f.son);
    CHECK(son_card.heir == (tree.heir.value() == f.son.value()));
}

TEST_CASE("family bridge and character cards resolve campaign names in the live world and archive") {
    const auto& loc = test::ui_localizer();
    auto loaded = content::load_scenario(std::filesystem::path(PATRIARCH_DATA_DIR), content::kCampaignKey);
    REQUIRE(loaded.has_value());
    auto& definition = loaded.value();
    auto built = content::build_people(definition, 7);
    REQUIRE(built.has_value());
    auto& roster = built.value();
    auto& world = roster.world;
    REQUIRE(definition.people_rules.has_value());
    const auto& rules = *definition.people_rules;
    const auto card = [&](sim::CharacterId id) {
        return game::character_snapshot(loc,
                                        world,
                                        id,
                                        &rules.traits,
                                        rules.demography,
                                        &rules.marriage,
                                        &rules.succession,
                                        nullptr,
                                        &definition);
    };
    const auto tree = [&](sim::CharacterId id) {
        return game::family_tree_snapshot(loc, world, id, &rules.marriage, &rules.succession, &definition);
    };

    const auto father = roster.people.at("golitsyn.head");
    const auto son = roster.people.at("golitsyn.andrei");
    const auto living = tree(son);
    CHECK(living.house == "Голицыны");
    CHECK(person(living, father).name == "Матвей");
    CHECK(person(living, father).full_name == "Матвей Иванович Голицын");
    CHECK(card(son).full_name() == "Андрей Матвеевич Голицын");
    CHECK(card(son).dynasty_name == "Род Голицыных");
    const auto son_card = card(son);
    REQUIRE_FALSE(son_card.family.empty());
    CHECK(son_card.family.front().opinion_explanation.label == "Матвей Иванович Голицын");
    CHECK(son_card.family.front().opinion_explanation.note ==
          loc.format("ui.character.opinion.about", {loc::Arg("name", "Андрей Матвеевич Голицын")}));
    REQUIRE(world.die(father, sim::CauseOfDeath::Illness));
    const auto archived = tree(son);
    CHECK(person(archived, father).archived);
    CHECK(person(archived, father).full_name == "Матвей Иванович Голицын");
    CHECK(card(father).archived);
    CHECK(card(father).full_name() == "Матвей Иванович Голицын");
    const auto child = card(son);
    REQUIRE_FALSE(child.family.empty());
    CHECK(child.family.front().name == "Матвей Иванович Голицын");

    sim::CharacterInit member;
    member.name = world.characters().name[son.index()];
    member.dynasty = roster.dynasties.at("golitsyn");
    member.birth_date = sim::Date::from_ymd(1680, 2, 2);
    const auto newcomer = world.create_character(member);
    REQUIRE(newcomer.valid());
    CHECK(card(newcomer).full_name() == "Андрей Голицын");
    std::erase_if(definition.people_rules->names.surnames,
                  [](const auto& surname) { return surname.dynasty_id == "golitsyn"; });
    CHECK(card(newcomer).full_name() == "Андрей");

    REQUIRE(definition.registry != nullptr);
    const auto* founded = definition.registry->find("dynasty", "custom_house");
    REQUIRE(founded != nullptr);
    const auto custom_house = world.create_dynasty(founded->id);
    member.dynasty = custom_house;
    const auto founder = world.create_character(member);
    REQUIRE(world.set_dynasty_head(custom_house, founder));
    sim::game::Setup setup;
    setup.scenario_key = content::kCampaignKey;
    setup.start_date = world.today();
    setup.player = custom_house;
    setup.flags = sim::game::kGameFounded;
    setup.custom = {"Белов Старицкий", "Беловых Старицких", {}};
    REQUIRE(world.create_game(setup, sim::game::Goal::Survive));
    const auto founder_card = card(founder);
    CHECK(founder_card.patronymic.empty());
    CHECK(founder_card.surname == "Белов Старицкий");
    CHECK(founder_card.full_name() == "Андрей Белов Старицкий");
    CHECK(founder_card.dynasty_name == "Род Беловых Старицких");
}

TEST_CASE("family bridge: standing uses the focused house's real prestige and influence") {
    TreeFamily f;
    f.world.add_prestige(f.house, core::Fixed32::from_ratio(51, 4), sim::kStandingReasonUnspecified);
    REQUIRE(f.world.add_influence(f.house, 1234, sim::InfluenceReason::Start) == 1234);
    REQUIRE(f.world.add_influence(f.other, 500, sim::InfluenceReason::Start) == 500);
    auto loc = test::load_alpha_localizer();
    const auto before = f.world.compute_hash();
    for (const bool english : {false, true}) {
        const auto chain =
            english ? std::vector<std::string_view>{"en", "ru"} : std::vector<std::string_view>{"ru"};
        loc.set_chain(chain);
        const auto own = game::family_tree_snapshot(loc, f.world, f.head);
        const auto other = game::family_tree_snapshot(loc, f.world, f.unrelated);
        CHECK(own.standing == (english ? "Prestige   62     ·     Influence   12.34"
                                       : "Престиж   62     ·     Влияние   12,34"));
        CHECK(other.standing ==
              (english ? "Prestige   50     ·     Influence   5" : "Престиж   50     ·     Влияние   5"));
    }
    CHECK(f.world.compute_hash() == before);
}

TEST_CASE("family bridge shows each living relative's opinion of the selected character") {
    TreeFamily f;
    const auto& loc = test::ui_localizer();
    REQUIRE(f.world.add_opinion(f.wife, f.head, core::Fixed32::from_ratio(81, 2), 1));
    REQUIRE(f.world.add_opinion(f.head, f.wife, core::Fixed32::from_int(-8), 1));
    REQUIRE(f.world.add_opinion(f.son, f.head, core::Fixed32::from_int(10), 1));
    f.world.set_character_stress(f.son, core::Fixed32::from_int(90));
    const auto before = f.world.compute_hash();
    const auto card = game::character_snapshot(loc, f.world, f.head);
    REQUIRE(card.family.size() == 4);
    CHECK(card.family[0].opinion_key.empty());  // archived father
    CHECK(card.family[1].opinion == 41);
    CHECK(card.family[1].opinion_explanation.label == card.family[1].name);
    CHECK(card.family[1].opinion_explanation.headline == "+41");
    CHECK(card.family[1].opinion_explanation.value.empty());
    CHECK(card.family[1].opinion_explanation.wide);
    CHECK(card.family[1].opinion_explanation.note ==
          loc.format("ui.character.opinion.about", {loc::Arg("name", card.full_name())}));
    CHECK(card.family[1].opinion_key == "ui.character.opinion.favourable");
    CHECK(card.family[2].opinion_key == "ui.character.opinion.good");
    CHECK(card.family[3].opinion == 0);
    CHECK(card.family[3].opinion_key == "ui.character.opinion.neutral");
    CHECK(loc.resolves(card.family[3].opinion_key));
    const auto spouse = game::character_snapshot(loc, f.world, f.wife);
    REQUIRE_FALSE(spouse.family.empty());
    CHECK(spouse.family[0].opinion == -8);
    CHECK(spouse.family[0].opinion_explanation.label == card.full_name());
    CHECK(spouse.family[0].opinion_explanation.note ==
          loc.format("ui.character.opinion.about", {loc::Arg("name", spouse.full_name())}));
    CHECK(spouse.family[0].opinion_key == "ui.character.opinion.cool");
    const auto son = game::character_snapshot(loc, f.world, f.son);
    CHECK(son.stress_label == "ui.character.level.critical");
    CHECK(loc.resolves(son.stress_label));
    CHECK(f.world.compute_hash() == before);
}

TEST_CASE("family bridge falls back to the saved player and switches to an external relative's house") {
    TreeFamily f;
    const auto& loc = test::ui_localizer();
    const auto tree = game::family_tree_snapshot(loc, f.world);
    CHECK(tree.focus.value() == f.head.value());
    CHECK(game::family_tree_snapshot(loc, f.world, sim::CharacterId(100000)) == tree);
    const auto other = game::family_tree_snapshot(loc, f.world, f.wife);
    CHECK(other.focus.value() == f.wife.value());
    CHECK(other.house == game::dynasty_name(f.other));
    CHECK(person(other, f.wife).member);
    CHECK_FALSE(person(other, f.head).member);
    const auto archived = game::family_tree_snapshot(loc, f.world, f.grandfather);
    CHECK(archived.focus.value() == f.grandfather.value());
    CHECK(person(archived, f.grandfather).archived);
}

TEST_CASE("family bridge preserves childless former marriages alongside the current marriage") {
    TreeFamily f;
    const auto former = f.add(f.house, 1670, sim::Sex::Female);
    const auto current = f.add(f.house, 1672, sim::Sex::Female);
    REQUIRE(f.world.marry(f.unrelated, former));
    REQUIRE(f.world.die(former, sim::CauseOfDeath::Illness));

    const auto& loc = test::ui_localizer();
    const auto widowed = game::family_tree_snapshot(loc, f.world, f.unrelated);
    const auto& widower = person(widowed, f.unrelated);
    CHECK_FALSE(widower.spouse.valid());
    REQUIRE(widower.former_spouses.size() == 1);
    CHECK(widower.former_spouses.front().value() == former.value());
    const auto& deceased = person(widowed, former);
    CHECK(deceased.archived);
    CHECK_FALSE(deceased.spouse.valid());
    REQUIRE(deceased.former_spouses.size() == 1);
    CHECK(deceased.former_spouses.front().value() == f.unrelated.value());

    REQUIRE(f.world.marry(f.unrelated, current));
    const auto remarried = game::family_tree_snapshot(loc, f.world, f.unrelated);
    const auto& husband = person(remarried, f.unrelated);
    CHECK(husband.spouse.value() == current.value());
    REQUIRE(husband.former_spouses.size() == 1);
    CHECK(husband.former_spouses.front().value() == former.value());
    CHECK(person(remarried, current).spouse.value() == f.unrelated.value());
    CHECK(person(remarried, current).former_spouses.empty());
    CHECK(person(remarried, former).former_spouses == deceased.former_spouses);
}

TEST_CASE("family bridge returns empty for an empty world and never invents links for isolated people") {
    sim::World world(sim::Date::from_ymd(1703, 1, 1), 9);
    const auto& loc = test::ui_localizer();
    CHECK(game::family_tree_snapshot(loc, world) == ui::FamilyTreeSnapshot{});
    const auto house = world.create_dynasty(core::StringId(0));
    sim::CharacterInit init;
    init.dynasty = house;
    init.birth_date = sim::Date::from_ymd(1670, 1, 1);
    const auto isolated = world.create_character(init);
    const auto tree = game::family_tree_snapshot(loc, world);
    REQUIRE(tree.people.size() == 1);
    CHECK(tree.focus.value() == isolated.value());
    CHECK_FALSE(tree.heir.valid());
    CHECK_FALSE(tree.people.front().father.valid());
    CHECK_FALSE(tree.people.front().mother.valid());
    CHECK_FALSE(tree.people.front().spouse.valid());
}

TEST_CASE("family bridge projects a pending envoy for both participants without introducing a family link") {
    MarriageFamily f;
    const auto& loc = test::ui_localizer();
    const auto initial = game::character_snapshot(loc, f.world, f.groom);
    CHECK(std::holds_alternative<ui::marriage_status::Single>(initial.marriage_status));
    CHECK(initial.marital == "marriage.state.single");
    CHECK(loc.resolves(initial.marital));
    CHECK_FALSE(initial.envoy_sent);
    const auto initial_tree = game::family_tree_snapshot(loc, f.world, f.groom);
    CHECK_FALSE(person(initial_tree, f.groom).envoy_sent);

    f.rules.negotiation.answer_days = 7;
    REQUIRE(f.world.enable_economy());
    REQUIRE(f.world.set_initial_treasury(sim::economy::AccountRef::of(f.groom_house), 1'000'000));
    f.execute({f.groom_house, sim::cmd::SendMarriageEnvoy{f.groom, f.bride, 0}});
    REQUIRE(f.world.family().negotiations.size() == 1);
    const auto row = f.world.family().negotiations.front();
    REQUIRE(row.cost_kop > 0);
    const auto before_read = f.world.compute_hash();
    for (const auto id : {f.groom, f.bride}) {
        const auto partner = id == f.groom ? f.bride : f.groom;
        const auto card = game::character_snapshot(loc, f.world, id);
        const auto* pending = std::get_if<ui::marriage_status::Negotiating>(&card.marriage_status);
        REQUIRE(pending != nullptr);
        CHECK(pending->partner.value() == partner.value());
        CHECK(pending->sent == game::format_date(loc, row.sent));
        CHECK(pending->answer_due == game::format_date(loc, row.answer_due));
        CHECK(pending->days_left == 7);
        CHECK(pending->cost_kop == row.cost_kop);
        CHECK(card.envoy_sent);
        CHECK(card.marital == "marriage.negotiation.pending");

        const auto tree = game::family_tree_snapshot(loc, f.world, id);
        CHECK(person(tree, id).envoy_sent);
        CHECK_FALSE(person(tree, id).spouse.valid());
        CHECK(std::ranges::none_of(tree.people,
                                   [&](const auto& member) { return member.id.value() == partner.value(); }));
    }
    CHECK(f.world.compute_hash() == before_read);

    f.execute({f.groom_house, sim::cmd::WithdrawMarriageEnvoy{row.id}});
    const auto after = game::character_snapshot(loc, f.world, f.groom);
    CHECK(std::holds_alternative<ui::marriage_status::Single>(after.marriage_status));
    CHECK_FALSE(after.envoy_sent);
    CHECK(after.marital == initial.marital);
    CHECK(game::family_tree_snapshot(loc, f.world, f.groom) == initial_tree);
}

TEST_CASE("family bridge projects betrothal, recorded marriage, widowhood and tonsure") {
    MarriageFamily f;
    const auto& loc = test::ui_localizer();
    const auto card_for = [&](sim::CharacterId id) {
        return game::character_snapshot(loc, f.world, id, nullptr, sim::kDefaultDemography, &f.rules);
    };
    constexpr std::int64_t dowry = 1'000;
    f.rules.eligibility.mourning_days_female = 41;
    REQUIRE(f.world.enable_economy());
    REQUIRE(f.world.set_initial_treasury(sim::economy::AccountRef::of(f.bride_house), dowry));
    f.execute({{}, sim::cmd::Betroth{f.groom, f.bride, dowry, f.bride_house, false}});
    const auto* engagement = f.world.family_betrothal_of(f.groom);
    REQUIRE(engagement != nullptr);

    const auto betrothed = card_for(f.groom);
    const auto* terms = std::get_if<ui::marriage_status::Betrothed>(&betrothed.marriage_status);
    REQUIRE(terms != nullptr);
    CHECK(terms->partner.value() == f.bride.value());
    CHECK(terms->wedding_not_before == game::format_date(loc, engagement->wedding_not_before));
    CHECK(terms->wedding_deadline == game::format_date(loc, engagement->wedding_deadline));
    CHECK(terms->agreed_dowry_kop == dowry);
    CHECK_FALSE(betrothed.envoy_sent);
    CHECK(betrothed.marital == "marriage.betrothal.active");
    CHECK_FALSE(person(game::family_tree_snapshot(loc, f.world, f.groom), f.groom).envoy_sent);

    f.execute({{}, sim::cmd::Wed{engagement->id}});
    const auto married = card_for(f.bride);
    const auto* marriage = std::get_if<ui::marriage_status::Married>(&married.marriage_status);
    REQUIRE(marriage != nullptr);
    CHECK(marriage->spouse.value() == f.groom.value());
    CHECK(marriage->since == game::format_date(loc, f.world.today()));
    CHECK(marriage->dowry_kop == dowry);

    (void)f.world.advance_day();
    REQUIRE(f.world.die(f.groom, sim::CauseOfDeath::Illness));
    const auto pending_settlement = card_for(f.bride);
    const auto* pending = std::get_if<ui::marriage_status::Widowed>(&pending_settlement.marriage_status);
    REQUIRE(pending != nullptr);
    CHECK(pending->spouse.value() == f.groom.value());
    CHECK_FALSE(pending->claim_kop.has_value());
    CHECK(pending->since == game::format_date(loc, f.world.today()));
    CHECK(pending->mourning_until == game::format_date(loc, f.world.today() + 41));

    f.execute({{}, sim::cmd::SettleWidowhood{f.groom}});
    const auto widowed = card_for(f.bride);
    const auto* widow = std::get_if<ui::marriage_status::Widowed>(&widowed.marriage_status);
    REQUIRE(widow != nullptr);
    const auto* row = f.world.family_marriage_of(f.bride);
    REQUIRE(row != nullptr);
    CHECK(widow->claim_kop == row->claim_kop);
    CHECK(widowed.marital == "marriage.state.widowed");
    const auto without_rules = game::character_snapshot(loc, f.world, f.bride);
    CHECK(std::get<ui::marriage_status::Widowed>(without_rules.marriage_status).mourning_until.empty());

    const auto house = f.world.characters().dynasty[f.bride.index()];
    f.execute({house, sim::cmd::Tonsure{f.bride}});
    const auto tonsured = card_for(f.bride);
    const auto* status = std::get_if<ui::marriage_status::Tonsured>(&tonsured.marriage_status);
    REQUIRE(status != nullptr);
    CHECK(status->since == game::format_date(loc, f.world.today()));
    CHECK(tonsured.marital == "marriage.end.tonsure");
    CHECK_FALSE(tonsured.envoy_sent);

    REQUIRE(f.world.die(f.bride, sim::CauseOfDeath::Illness));
    CHECK(card_for(f.bride).marriage_status == tonsured.marriage_status);
}

TEST_CASE("family bridge: the short scenario exposes manual matchmaking for a reachable groom in v2") {
    const auto& loc = test::ui_localizer();
    const auto rules = content::succession_v2_marriage_rules();
    const auto find_groom = [](const sim::World& world, sim::DynastyId house) {
        const auto& people = world.characters();
        const auto members = world.members_of(house);
        const auto found = std::ranges::find_if(members, [&](sim::CharacterId id) {
            return world.is_alive(id) && people.sex[id.index()] == sim::Sex::Male &&
                   game::age_in_years(people.birth_date[id.index()], world.today()) == 22;
        });
        REQUIRE(found != members.end());
        return *found;
    };
    const auto card = [&](const sim::World& world, sim::CharacterId id, const sim::MarriageRules& marriage) {
        return game::character_snapshot(loc, world, id, nullptr, sim::kDefaultDemography, &marriage);
    };
    for (const auto& house : content::kSuccessionHouses) {
        CAPTURE(house.key);
        const auto v2 = content::make_succession_v2_scenario(7, house.dynasty);
        const auto groom = find_groom(v2, house.dynasty);
        const auto tree = game::family_tree_snapshot(loc, v2, {}, rules.get());
        CHECK(tree.focus == game::family_id(v2, v2.dynasties().head[house.dynasty.index()]));
        const auto id = game::family_id(v2, groom);
        const auto layout = ui::layout_family_tree(tree, {});
        CHECK(std::ranges::find(layout.nodes, id, &ui::FamilyNode::id) != layout.nodes.end());
        CHECK(card(v2, groom, *rules).can_search_marriage);
        CHECK_FALSE(card(v2, sim::CharacterId(tree.head.value()), *rules).can_search_marriage);

        REQUIRE(v2.family().negotiations.size() == 1);
        const auto pending = card(v2, v2.family().negotiations.front().bride, *rules);
        CHECK(pending.envoy_sent);
        CHECK(pending.envoy_incoming);
        CHECK_FALSE(pending.can_search_marriage);
        auto one_envoy = *rules;
        one_envoy.negotiation.max_parallel_negotiations = 1;
        CHECK_FALSE(card(v2, groom, one_envoy).can_search_marriage);

        const auto v1 = content::make_succession_scenario(7, house.dynasty);
        const auto legacy_groom = find_groom(v1, house.dynasty);
        CHECK_FALSE(game::can_search_marriage(v1, *rules, legacy_groom));
        CHECK_FALSE(card(v1, legacy_groom, *rules).can_search_marriage);
    }
}