#include "pat/core/string_interner.hpp"
#include "pat/game/family_tree.hpp"
#include "pat/game/house_succession.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/world.hpp"
#include "pat/ui/succession_snapshot.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "ui_loc_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::sim;
namespace bridge = pat::game;

static_assert(!std::is_same_v<ui::FamilyId, CharacterId>);
static_assert(!std::is_same_v<ui::SuccessionLaw, SuccessionLaw>);

struct House {
    World world{Date::from_ymd(1703, 5, 1), 17};
    core::StringInterner names;
    SuccessionRules rules = SuccessionRules::defaults();
    DynastyId dynasty;
    CharacterId head;
    CharacterId elder;
    CharacterId younger;
    CharacterId child;

    House() {
        REQUIRE(world.enable_dynasty_mode());
        dynasty = world.create_dynasty(names.intern("Волковы"));
        REQUIRE(dynasty.valid());
        head = person("Пётр", 63);
        elder = person("Иван", 39, head);
        younger = person("Фёдор", 32, head);
        child = person("Алексей", 12, elder);
        REQUIRE(world.set_dynasty_head(dynasty, head));
        REQUIRE(world.enable_economy());
        REQUIRE(world.set_initial_treasury(economy::AccountRef::of(dynasty), 90'000));
    }

    CharacterId person(std::string_view name, int age, CharacterId father = {}) {
        CharacterInit init;
        init.dynasty = dynasty;
        init.name = names.intern(name);
        init.birth_date = Date::from_ymd(world.today().year() - age, 1, 1);
        init.sex = Sex::Male;
        init.father = father;
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    ui::SuccessionView view(CharacterId heir = {},
                            CharacterId guardian = {},
                            const loc::Localizer& strings = test::ui_localizer()) const {
        const auto hash = world.compute_hash();
        const auto rng = world.rng().save();
        auto snapshot = bridge::succession_view(
            strings, world, rules, dynasty, {.heir = heir, .guardian = guardian, .names = &names});
        CHECK(world.compute_hash() == hash);
        CHECK(world.rng().save() == rng);
        return snapshot;
    }
};

ui::FamilyId ui_id(CharacterId id) {
    return ui::FamilyId{id.value()};
}

bool has_denial(const std::vector<ui::FamilyReason>& denials, SuccessionDenial reason) {
    return std::ranges::any_of(denials, [reason](const ui::FamilyReason& row) {
        return row.code == static_cast<std::uint16_t>(reason);
    });
}

void check_denials(const std::vector<ui::FamilyReason>& denials, const SuccessionDenials& expected) {
    const auto& strings = test::ui_localizer();
    REQUIRE(denials.size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const auto key = succession_denial_key(expected[i]);
        REQUIRE(strings.contains("ru", key));
        CHECK(denials[i].code == static_cast<std::uint16_t>(expected[i]));
        CHECK(denials[i].text == strings.format(key));
    }
}

std::int64_t displayed_points(const std::string& value) {
    constexpr std::string_view minus = "\xE2\x88\x92";
    return value.starts_with(minus) ? -std::stoll(value.substr(minus.size())) : std::stoll(value);
}

void check_additive_points(const ui::Explanation& actual, std::int64_t expected) {
    REQUIRE_FALSE(actual.terms.empty());
    std::int64_t total = 0;
    for (const auto& term : actual.terms) {
        REQUIRE_FALSE(term.label.empty());
        REQUIRE_FALSE(term.value.empty());
        total += displayed_points(term.value);
    }
    CHECK(total == expected);
    REQUIRE_FALSE(actual.value.empty());
    CHECK(displayed_points(actual.value) == expected);
}

}  // namespace

TEST_CASE("house succession: the living head and the resolver determine every rank and council term") {
    House house;
    const auto& strings = test::ui_localizer();
    house.world.set_dynasty_succession_law(house.dynasty, SuccessionLaw::Appointment);
    family::SuccessionState state;
    state.dynasty = house.dynasty;
    state.designated_heir = house.younger;
    state.guardian = house.elder;
    REQUIRE(house.world.set_family_succession(state));
    const auto result = resolve_successor(house.world, house.rules, house.dynasty, house.head);
    const auto view = house.view(house.child, house.elder);
    REQUIRE(view.law.has_value());
    CHECK(*view.law == ui::SuccessionLaw::Appointment);
    CHECK(view.predecessor == ui_id(result.predecessor));
    CHECK(view.winner == ui_id(result.winner));
    CHECK(view.winner == ui_id(house.younger));
    CHECK(view.lawful_heir == ui_id(result.lawful_heir));
    CHECK(view.designated_heir == ui_id(house.younger));
    CHECK(view.guardian == ui_id(house.elder));
    REQUIRE(view.order.size() == result.order.size());
    REQUIRE(view.order.size() == 3);
    CHECK(view.order.front().character == ui_id(house.elder));
    CHECK_FALSE(view.dispute.projected);
    CHECK_FALSE(view.dispute.open);

    for (std::size_t i = 0; i < result.order.size(); ++i) {
        CAPTURE(i);
        const auto& candidate = result.order[i];
        const auto& row = view.order[i];
        CHECK(row.rank == i + 1);
        CHECK(row.character == ui_id(candidate.character));
        CHECK(row.name == house.names.view(house.world.characters().name[candidate.character.index()]));
        CHECK(row.minor == candidate.minor);
        CHECK(row.reason_code == static_cast<std::uint8_t>(candidate.reason));
        const auto key = bridge::succession_reason_key(candidate.reason);
        REQUIRE(strings.contains("ru", key));
        CHECK(row.reason == strings.format(key));
        CHECK(row.score == candidate.council.total);
        REQUIRE(row.council.terms.size() == candidate.council.terms.size());
        for (std::size_t term = 0; term < candidate.council.terms.size(); ++term) {
            REQUIRE_FALSE(row.council.terms[term].value.empty());
            CHECK(displayed_points(row.council.terms[term].value) == candidate.council.terms[term]);
        }
        check_additive_points(row.council, candidate.council.total);
    }
}

TEST_CASE("house succession: the tree and character card use the same council margin as the session") {
    House house;
    const auto& strings = test::ui_localizer();
    house.world.set_dynasty_succession_law(house.dynasty, SuccessionLaw::FamilyCouncil);
    const auto check = [&](std::int32_t margin) {
        house.rules.council_clear_margin = margin;
        const auto council = house.view();
        REQUIRE_FALSE(council.order.empty());
        const auto first = council.order.front().character;
        const auto tree =
            bridge::family_tree_snapshot(strings, house.world, house.head, nullptr, &house.rules);
        const auto card = bridge::character_snapshot(strings,
                                                     house.world,
                                                     CharacterId(first.value()),
                                                     nullptr,
                                                     kDefaultDemography,
                                                     nullptr,
                                                     &house.rules);
        CHECK(tree.heir == council.winner);
        CHECK(card.heir == (council.winner == first));
        return council.winner;
    };
    CHECK(check(0).valid());
    CHECK_FALSE(check(1000).valid());
}

TEST_CASE("house succession: SetHeir projects the exact selection and guardian denials") {
    House house;
    const auto check_selection = [&](CharacterId heir, CharacterId guardian) {
        const auto expected =
            check_succession_command(house.world, house.rules, house.dynasty, cmd::SetHeir{heir, guardian});
        const auto view = house.view(heir, guardian).set_heir;
        CHECK(view.heir == ui_id(heir));
        CHECK(view.guardian == ui_id(guardian));
        CHECK(view.available == expected.empty());
        check_denials(view.denials, expected);
        return view;
    };

    CHECK(has_denial(check_selection(house.child, house.elder).denials, SuccessionDenial::LawNotAppointment));
    house.world.set_dynasty_succession_law(house.dynasty, SuccessionLaw::Appointment);
    CHECK(check_selection(house.child, house.elder).available);
    CHECK(has_denial(check_selection({}, {}).denials, SuccessionDenial::HeirRequired));
    CHECK(has_denial(check_selection(house.head, {}).denials, SuccessionDenial::HeirIsHead));
    CHECK(has_denial(check_selection(house.child, house.child).denials, SuccessionDenial::InvalidGuardian));
}

TEST_CASE(
    "house succession: selectable reforms match the simulation preview including current law and costs") {
    House house;
    const auto& strings = test::ui_localizer();
    house.rules.reform_selectable[static_cast<std::size_t>(SuccessionLaw::Minorat)] = true;
    house.rules.reform_selectable[static_cast<std::size_t>(SuccessionLaw::Partition)] = false;
    house.rules.reform_honor = 17;
    house.rules.reform_unity = 6;
    house.rules.reform_money_kop = 12'345;

    for (const auto selected : {CharacterId{}, house.younger}) {
        const auto view = house.view(selected);
        CHECK(view.reform.available);
        REQUIRE(view.reform.options.size() ==
                static_cast<std::size_t>(std::ranges::count(house.rules.reform_selectable, true)));
        for (std::size_t index = 0; index < house.rules.reform_selectable.size(); ++index) {
            CAPTURE(index);
            const auto law = static_cast<SuccessionLaw>(index);
            const auto matches_law = [law](const ui::ReformPreviewView& option) {
                return option.to == static_cast<ui::SuccessionLaw>(law);
            };
            CHECK(std::ranges::count_if(view.reform.options, matches_law) ==
                  (house.rules.reform_selectable[index] ? 1 : 0));
            if (!house.rules.reform_selectable[index])
                continue;
            const auto found = std::ranges::find_if(view.reform.options, matches_law);
            REQUIRE(found != view.reform.options.end());
            const auto& option = *found;
            const auto heir = law == SuccessionLaw::Appointment ? selected : CharacterId{};
            economy::Breakdown points, money;
            const auto expected =
                preview_law_change(house.world, house.rules, house.dynasty, law, heir, &points, &money);
            CHECK(option.from == static_cast<ui::SuccessionLaw>(expected.from));
            CHECK_FALSE(option.label.empty());
            CHECK(option.heir == ui_id(heir));
            CHECK(option.winner == ui_id(expected.after.winner));
            CHECK(option.available == expected.denials.empty());
            CHECK(option.needs_heir == expected.needs_heir);
            check_denials(option.denials, expected.denials);
            if (law == SuccessionLaw::Majorat)
                CHECK(has_denial(option.denials, SuccessionDenial::SameLaw));
            if (law == SuccessionLaw::Appointment && selected.valid()) {
                REQUIRE_FALSE(expected.losers.empty());
                CHECK(option.winner == ui_id(selected));
            }
            CHECK(option.honor_delta == expected.cost.honor_delta);
            CHECK(option.unity_delta == expected.cost.unity_delta);
            CHECK(option.cost_kop == expected.cost.money_kop);
            CHECK(points.is_consistent());
            CHECK(money.is_consistent());
            check_additive_points(option.points, points.total() / core::Fixed32::one_raw);
            REQUIRE(option.money.terms.size() == 1);
            CHECK(option.money.value == bridge::format_money(strings, money.total(), true));
            CHECK(option.money.terms.front().value == option.money.value);
            REQUIRE(option.losers.size() == expected.losers.size());
            for (std::size_t i = 0; i < expected.losers.size(); ++i) {
                const auto& loser = expected.losers[i];
                CHECK(option.losers[i].character == ui_id(loser.character));
                CHECK(option.losers[i].name ==
                      house.names.view(house.world.characters().name[loser.character.index()]));
                CHECK(option.losers[i].opinion_delta == loser.opinion_delta);
            }
        }
    }
}

TEST_CASE("house succession: missing, extinct and non-dynastic houses have no actionable succession") {
    House house;
    const auto& strings = test::ui_localizer();
    const auto missing = bridge::succession_view(strings, house.world, house.rules, {});
    CHECK_FALSE(missing.law.has_value());
    CHECK_FALSE(missing.extinct);
    CHECK(missing.order.empty());
    CHECK_FALSE(missing.set_heir.available);
    CHECK_FALSE(missing.reform.available);

    const auto single = house.world.create_dynasty(house.names.intern("Одинокий род"));
    CharacterInit founder;
    founder.dynasty = single;
    founder.birth_date = Date::from_ymd(1663, 5, 1);
    founder.sex = Sex::Male;
    const auto single_head = house.world.create_character(founder);
    REQUIRE(single_head.valid());
    REQUIRE(house.world.set_dynasty_head(single, single_head));
    const auto no_candidates = bridge::succession_view(strings, house.world, house.rules, single);
    CHECK_FALSE(no_candidates.extinct);
    REQUIRE(no_candidates.law.has_value());
    CHECK(no_candidates.order.empty());
    CHECK_FALSE(no_candidates.winner.valid());
    CHECK_FALSE(no_candidates.dispute.projected);

    const auto extinct = house.world.create_dynasty(house.names.intern("Угасший род"));
    const auto ended = bridge::succession_view(strings, house.world, house.rules, extinct);
    CHECK(ended.extinct);
    CHECK(ended.order.empty());
    CHECK_FALSE(ended.winner.valid());
    CHECK_FALSE(ended.reform.available);
    CHECK_FALSE(ended.set_heir.available);
    CHECK(has_denial(ended.reform.denials, SuccessionDenial::DynastyExtinct));
    CHECK(has_denial(ended.set_heir.denials, SuccessionDenial::DynastyExtinct));

    World ordinary{house.world.today(), 17};
    const auto ordinary_house = ordinary.create_dynasty({});
    REQUIRE(ordinary_house.valid());
    const auto hash = ordinary.compute_hash();
    const auto without_law = bridge::succession_view(strings, ordinary, house.rules, ordinary_house);
    CHECK_FALSE(without_law.law.has_value());
    CHECK_FALSE(without_law.extinct);
    CHECK(without_law.order.empty());
    CHECK_FALSE(without_law.reform.available);
    CHECK_FALSE(without_law.set_heir.available);
    CHECK(ordinary.compute_hash() == hash);
}

TEST_CASE("house succession: only the resolver can project a dispute before it opens") {
    House house;
    house.world.set_dynasty_succession_law(house.dynasty, SuccessionLaw::FamilyCouncil);
    house.rules.council_clear_margin = 1000;
    const auto result = resolve_successor(house.world, house.rules, house.dynasty, house.head);
    REQUIRE(result.kind == SuccessionKind::Dispute);
    REQUIRE(result.dispute.has_value());
    CHECK(house.world.family_dispute(house.dynasty) == nullptr);
    const auto view = house.view();
    CHECK(view.dispute.projected);
    CHECK_FALSE(view.dispute.open);
    CHECK_FALSE(view.winner.valid());
    CHECK(view.dispute.opened.empty());
    CHECK(view.dispute.resolve_by.empty());
    CHECK(view.dispute.reason_code == static_cast<std::uint8_t>(result.dispute->reason));
    REQUIRE(view.dispute.claimants.size() == result.dispute->claimants.size());
    for (std::size_t i = 0; i < result.dispute->claimants.size(); ++i) {
        const auto& claimant = result.dispute->claimants[i];
        const auto& row = view.dispute.claimants[i];
        CHECK(row.character == ui_id(claimant.character));
        CHECK(row.score == claimant.score);
        CHECK_FALSE(row.frozen_total_only);
        check_additive_points(row.explanation, claimant.score);
    }

    house.rules.council_clear_margin = 0;
    CHECK(resolve_successor(house.world, house.rules, house.dynasty, house.head).kind ==
          SuccessionKind::Successor);
    const auto settled = house.view();
    CHECK_FALSE(settled.dispute.projected);
    CHECK_FALSE(settled.dispute.open);
    CHECK(settled.dispute.claimants.empty());
}

TEST_CASE("house succession: a pending dispute preserves saved scores and order after a claimant dies") {
    House house;
    const auto& strings = test::ui_localizer();
    house.world.set_dynasty_succession_law(house.dynasty, SuccessionLaw::FamilyCouncil);
    house.rules.council_clear_margin = 1000;
    house.rules.dispute_monthly_unity = 7;
    house.rules.imperial_intervention_permille = 113;
    REQUIRE(house.world.die(house.head, CauseOfDeath::Illness));
    family::Dispute saved;
    saved.dynasty = house.dynasty;
    saved.predecessor = house.head;
    saved.reason = family::DisputeReason::CloseScores;
    saved.opened = house.world.today();
    saved.resolve_by = saved.opened + 97;
    saved.claimants_n = 2;
    saved.claimants[0] = {house.younger, 173};
    saved.claimants[1] = {house.elder, -41};
    const auto recomputed = resolve_successor(house.world, house.rules, house.dynasty, house.head);
    REQUIRE(recomputed.dispute.has_value());
    REQUIRE(recomputed.dispute->reason == saved.reason);
    for (std::size_t i = 0; i < saved.claimants_n; ++i) {
        const auto& row = saved.claimants[i];
        const auto current =
            std::ranges::find(recomputed.dispute->claimants, row.character, &SuccessionClaimant::character);
        REQUIRE(current != recomputed.dispute->claimants.end());
        CHECK(current->score != row.score);
    }
    REQUIRE(house.world.set_family_dispute(saved));
    const auto alive = house.view();
    REQUIRE(alive.dispute.claimants.size() == 2);
    CHECK(alive.dispute.claimants.front().alive);
    CHECK(alive.dispute.claimants.front().frozen_total_only);

    REQUIRE(house.world.die(house.younger, CauseOfDeath::Illness));
    house.rules.council_clear_margin = 0;
    REQUIRE(resolve_successor(house.world, house.rules, house.dynasty, house.head).winner.valid());
    const auto view = house.view();
    CHECK(view.dispute.open);
    CHECK_FALSE(view.winner.valid());
    CHECK_FALSE(view.dispute.projected);
    CHECK(view.dispute.reason_code == static_cast<std::uint8_t>(saved.reason));
    CHECK_FALSE(view.dispute.reason.empty());
    CHECK(view.dispute.opened == bridge::format_date(strings, saved.opened));
    CHECK(view.dispute.resolve_by == bridge::format_date(strings, saved.resolve_by));
    CHECK(view.dispute.unity_per_month == -house.rules.dispute_monthly_unity);
    CHECK(view.dispute.intervention_permille == house.rules.imperial_intervention_permille);
    CHECK_FALSE(view.reform.available);
    CHECK(has_denial(view.reform.denials, SuccessionDenial::DisputeOpen));
    REQUIRE(view.dispute.claimants.size() == saved.claimants_n);
    for (std::size_t i = 0; i < view.dispute.claimants.size(); ++i) {
        const auto& claimant = saved.claimants[i];
        const auto& row = view.dispute.claimants[i];
        CHECK(row.character == ui_id(claimant.character));
        CHECK(row.name == house.names.view(house.world.characters().name[claimant.character.index()]));
        CHECK(row.alive == house.world.is_alive(claimant.character));
        CHECK(row.score == claimant.score);
        CHECK(row.frozen_total_only);
        REQUIRE(row.explanation.terms.size() == 1);
        CHECK(row.explanation.value == bridge::format_decimal(strings, claimant.score, 0));
        CHECK(row.explanation.terms.front().value ==
              bridge::format_decimal(strings, claimant.score, 0, true));
        CHECK(row.explanation.terms.front().label == "Оценка при открытии спора");
    }
}

TEST_CASE("house succession: law notes, ranked reasons and denials resolve through real Russian and English "
          "tables") {
    House house;
    const data::DirectorySource base(PATRIARCH_DATA_DIR);
    const data::DirectorySource teaser(PATRIARCH_SOURCE_DIR "/apps/spike/teaser-data");
    const data::ContentSource* roots[] = {&base, &teaser};
    loc::LoadOptions options;
    options.chain = {"en", "ru"};
    const auto english = loc::load_localization(roots, options);
    REQUIRE(english.ok());

    const auto ru = house.view();
    const auto en = house.view({}, {}, english.localizer);
    const auto note = bridge::succession_note_key(SuccessionLaw::Majorat);
    REQUIRE(english.localizer.contains("en", note));
    CHECK(ru.law_note == test::ui_localizer().format(note));
    CHECK(en.law_note == english.localizer.format(note));
    CHECK(ru.law_note != en.law_note);
    CHECK(ru.law_label == "Майорат");
    CHECK(en.law_label == "Majorat");
    REQUIRE_FALSE(ru.order.empty());
    REQUIRE_FALSE(en.order.empty());
    CHECK(ru.order.front().reason == "Старший сын");
    CHECK(en.order.front().reason == "Eldest son");
    REQUIRE_FALSE(ru.set_heir.denials.empty());
    REQUIRE(ru.set_heir.denials.size() == en.set_heir.denials.size());
    for (std::size_t i = 0; i < ru.set_heir.denials.size(); ++i) {
        const auto denial = static_cast<SuccessionDenial>(en.set_heir.denials[i].code);
        const auto key = succession_denial_key(denial);
        REQUIRE(english.localizer.contains("en", key));
        CHECK(en.set_heir.denials[i].text == english.localizer.format(key));
        CHECK(ru.set_heir.denials[i].code == en.set_heir.denials[i].code);
        CHECK(ru.set_heir.denials[i].text != en.set_heir.denials[i].text);
    }
}
