// Court rules, data files, schema and localisation (E10-T04).
#include "pat/content/court_content.hpp"
#include "pat/content/portfolio_content.hpp"
#include "pat/data/content_loader.hpp"
#include "pat/data/content_schemas.hpp"
#include "pat/data/court_schemas.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/court_text.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "court_fixture.hpp"

using namespace pat;
using court_fixture::kBalance;
using court_fixture::kOffices;
using court_fixture::position_after;
using court_fixture::replace_once;
using court_fixture::shipped_source;
using court_fixture::shipped_text;

namespace {

content::CourtContentResult load_with(std::string_view path, const std::string& text) {
    auto source = shipped_source();
    source.add(std::string(path), text);
    return content::load_court_content(source);
}

}  // namespace

TEST_CASE("court rules: defaults are valid and the skill and trait slots match the world") {
    const auto rules = sim::CourtRules::defaults();
    const auto checked = sim::validate(rules);
    if (!checked) {
        INFO(checked.error().field << ": " << checked.error().message);
    }
    REQUIRE(checked);
    CHECK(rules.offices.size() == 13);  // 12 offices of Q2 plus the favourite
    CHECK(rules.servants.size() == 4);
    CHECK(rules.parties.size() == 3);
    CHECK(sim::kCourtSkillCount == sim::kSkillCount);
    CHECK(rules.find_office(6)->id == "governor");
    CHECK(rules.find_office(6)->from_date == sim::Date::from_ymd(1708, 12, 18));
    CHECK(rules.find_office(99) == nullptr);
    CHECK(rules.find_servant_role(2)->id == "spy");
    CHECK(rules.find_party(3)->id == "church");
    // Skill indices of the defaults follow the Skill enumeration.
    CHECK(rules.find_servant_role(1)->skill == static_cast<std::uint8_t>(sim::Skill::Stewardship));
    CHECK(rules.find_servant_role(2)->skill == static_cast<std::uint8_t>(sim::Skill::Intrigue));
    CHECK(rules.find_servant_role(3)->skill == static_cast<std::uint8_t>(sim::Skill::Learning));
    CHECK(rules.find_servant_role(4)->skill == static_cast<std::uint8_t>(sim::Skill::Martial));
    CHECK(rules.find_office(10)->requirements.min_skill[static_cast<std::size_t>(sim::Skill::Diplomacy)] ==
          12);
}

TEST_CASE("court rules: validate rejects each class of inconsistency with a field path") {
    auto rules = sim::CourtRules::defaults();
    const auto field_of = [](const sim::CourtRules& value) {
        const auto checked = sim::validate(value);
        REQUIRE_FALSE(checked);
        return checked.error().field;
    };
    SUBCASE("a number outside its corridor") {
        rules.balance.max_petitions_per_dynasty = 0;
        CHECK(field_of(rules) == "limits.max_petitions_per_dynasty");
    }
    SUBCASE("favor thresholds out of order") {
        rules.balance.favor_low_x100 = rules.balance.favor_high_x100;
        CHECK(field_of(rules) == "favor.favor_low_x100");
    }
    SUBCASE("a fixed seat rule with a maximum") {
        rules.offices[0].seats.max = 3;
        CHECK(field_of(rules) == "office bedchamberman.seats");
    }
    SUBCASE("a regional office with fixed seats") {
        rules.offices[4].seats = {sim::SeatRule::Fixed, 2, 0, 0};
        CHECK(field_of(rules) == "office voivode.seats");
    }
    SUBCASE("a date window that ends before it starts") {
        rules.offices[5].to_date = sim::Date::from_ymd(1700, 1, 1);
        CHECK(field_of(rules) == "office governor.to_date");
    }
    SUBCASE("slots must ascend") {
        std::swap(rules.offices[0], rules.offices[1]);
        CHECK(field_of(rules) == "office bedchamberman.slot");
    }
    SUBCASE("a servant skill corridor reversed") {
        rules.servants[0].skill_min = 16;
        CHECK(field_of(rules) == "servant_role steward.skill_min");
    }
    SUBCASE("two favourites") {
        auto extra = rules.offices.back();
        extra.slot = 14;
        extra.id = "second_favourite";
        rules.offices.push_back(extra);
        CHECK(field_of(rules) == "offices");
    }
}

TEST_CASE("court content: shipped files equal the defaults, field by field") {
    auto source = shipped_source();
    const auto loaded = content::load_court_content(source);
    if (!loaded.has_value()) {
        INFO(content::format_errors(loaded.error()));
    }
    REQUIRE(loaded.has_value());
    const auto& rules = loaded.value().rules;
    const auto defaults = sim::CourtRules::defaults();
    CHECK(loaded.value().content_hash != 0);
    REQUIRE(rules.offices.size() == defaults.offices.size());
    for (std::size_t i = 0; i < defaults.offices.size(); ++i) {
        CAPTURE(defaults.offices[i].id);
        CHECK(rules.offices[i] == defaults.offices[i]);
    }
    CHECK(rules.servants == defaults.servants);
    CHECK(rules.parties == defaults.parties);
    CHECK(rules.balance == defaults.balance);
    CHECK(rules == defaults);
}

TEST_CASE("court content: an office faith requirement is an optional boolean") {
    const auto baseline = content::load_court_content(shipped_source());
    REQUIRE(baseline.has_value());
    for (const auto& office : baseline.value().rules.offices) {
        CAPTURE(office.id);
        CHECK(office.faith_required == (office.id == "tsarevich_tutor" || office.id == "duma_boyar"));
    }
    constexpr std::string_view anchor = "office \"bedchamberman\" {";
    const std::string body = std::string(anchor) + "\n    faith_required = ";
    auto offices = shipped_text(kOffices);
    replace_once(offices, anchor, body + "yes");
    const auto restricted = load_with(kOffices, offices);
    REQUIRE(restricted.has_value());
    CHECK(restricted.value().rules.find_office(1)->faith_required);
    CHECK_FALSE(restricted.value().rules.find_office(2)->faith_required);
    CHECK(restricted.value().content_hash != baseline.value().content_hash);

    replace_once(offices, body + "yes", body + "no");
    const auto unrestricted = load_with(kOffices, offices);
    REQUIRE(unrestricted.has_value());
    CHECK(unrestricted.value().rules == baseline.value().rules);

    replace_once(offices, body + "no", body + "1");
    CHECK_FALSE(load_with(kOffices, offices).has_value());
}

TEST_CASE("court effects: shipped office modifiers and additional E7 trait effects") {
    auto source = shipped_source();
    const auto loaded = content::load_court_content(source);
    REQUIRE(loaded);
    const auto& rules = loaded.value().rules;
    CHECK(rules.find_office(8)->guard_commander);
    CHECK(rules.find_office(9)->guard_commander);
    CHECK_FALSE(rules.find_office(7)->guard_commander);
    CHECK(rules.find_office(11)->crown_income_permille == 10);
    CHECK(rules.find_office(11)->crown_expense_permille == -10);
    CHECK(rules.find_office(10)->court_cohesion_x100 == 100);
    CHECK(rules.find_office(1)->crown_income_permille == 0);
    CHECK(rules.find_office(1)->crown_expense_permille == 0);
    CHECK(rules.find_office(1)->court_cohesion_x100 == 0);
    CHECK(rules.administrator_traits == sim::CourtRules::defaults().administrator_traits);
    REQUIRE(rules.administrator_traits.size() == 2);
    CHECK(rules.administrator_traits[0] == sim::AdministratorTraitModifier{5, 0, 5});
    CHECK(rules.administrator_traits[1] == sim::AdministratorTraitModifier{6, 0, -10});
}

TEST_CASE("court effects: trait references load in slot order with optional zero modifiers") {
    auto text = shipped_text(kBalance);
    replace_once(text,
                 "{ trait = generous integrity = 5 }\n        { trait = greedy integrity = -10 }",
                 "{ trait = greedy stewardship = -100 integrity = 100 }\n"
                 "        { trait = generous }");
    const auto loaded = load_with(kBalance, text);
    REQUIRE(loaded);
    const auto& modifiers = loaded.value().rules.administrator_traits;
    REQUIRE(modifiers.size() == 2);
    CHECK(modifiers[0] == sim::AdministratorTraitModifier{5, 0, 0});
    CHECK(modifiers[1] == sim::AdministratorTraitModifier{6, -100, 100});
}

TEST_CASE("court effects: invalid data rejects duplicate or unknown traits and modifier corridors") {
    std::string file{kBalance};
    auto text = shipped_text(kBalance);
    std::string expected;
    SUBCASE("duplicate trait") {
        replace_once(text, "greedy integrity = -10", "generous integrity = -10");
        expected = "administrator trait is repeated";
    }
    SUBCASE("unknown E7 trait") {
        replace_once(text, "generous", "unknown_trait");
        expected = "unknown_trait";
    }
    SUBCASE("integrity outside corridor") {
        replace_once(text, "integrity = 5", "integrity = 101");
        expected = "PD104]: value 101 is out of range (-100..100)";
    }
    SUBCASE("stewardship outside corridor") {
        replace_once(text, "integrity = 5", "stewardship = -101");
        expected = "PD104]: value -101 is out of range (-100..100)";
    }
    SUBCASE("income outside corridor") {
        file = std::string(kOffices);
        text = shipped_text(kOffices);
        replace_once(text, "crown_income_permille = 10", "crown_income_permille = 1001");
        expected = "PD104]: value 1001 is out of range (-1000..1000)";
    }
    SUBCASE("expense outside corridor") {
        file = std::string(kOffices);
        text = shipped_text(kOffices);
        replace_once(text, "crown_expense_permille = -10", "crown_expense_permille = -1001");
        expected = "PD104]: value -1001 is out of range (-1000..1000)";
    }
    SUBCASE("cohesion outside corridor") {
        file = std::string(kOffices);
        text = shipped_text(kOffices);
        replace_once(text, "court_cohesion_x100 = 100", "court_cohesion_x100 = 10001");
        expected = "PD104]: value 10001 is out of range (-10000..10000)";
    }
    const auto loaded = load_with(file, text);
    REQUIRE_FALSE(loaded);
    const auto report = content::format_errors(loaded.error());
    INFO(report);
    CHECK(loaded.error().front().file == file);
    CHECK(report.find(expected) != std::string::npos);
}

TEST_CASE("court effects: standalone rules reject unsafe modifiers and unordered trait slots") {
    auto rules = sim::CourtRules::defaults();
    std::string expected;
    SUBCASE("zero trait slot") {
        rules.administrator_traits[0].trait = 0;
        expected = "administrator_traits";
    }
    SUBCASE("duplicate trait slot") {
        rules.administrator_traits[1].trait = rules.administrator_traits[0].trait;
        expected = "administrator_traits";
    }
    SUBCASE("descending trait slots") {
        std::swap(rules.administrator_traits[0], rules.administrator_traits[1]);
        expected = "administrator_traits";
    }
    SUBCASE("stewardship") {
        rules.administrator_traits[0].stewardship = 101;
        expected = "administrator_traits.stewardship";
    }
    SUBCASE("integrity") {
        rules.administrator_traits[0].integrity = -101;
        expected = "administrator_traits.integrity";
    }
    SUBCASE("income") {
        rules.offices[0].crown_income_permille = -1001;
        expected = "office bedchamberman.modifiers.crown_income_permille";
    }
    SUBCASE("expense") {
        rules.offices[0].crown_expense_permille = 1001;
        expected = "office bedchamberman.modifiers.crown_expense_permille";
    }
    SUBCASE("cohesion") {
        rules.offices[0].court_cohesion_x100 = -10001;
        expected = "office bedchamberman.modifiers.court_cohesion_x100";
    }
    const auto checked = sim::validate(rules);
    REQUIRE_FALSE(checked);
    CHECK(checked.error().field == expected);
}

TEST_CASE("court content: an edited number reaches the rules and the content hash") {
    const auto baseline = [] {
        auto source = shipped_source();
        return content::load_court_content(source);
    }();
    REQUIRE(baseline.has_value());
    SUBCASE("an office salary") {
        std::string text = shipped_text(kOffices);
        replace_once(text,
                     "salary_kop = 3500\n    honor_on_assign = 10\n    honor_monthly = 1\n    "
                     "decision_delay_days = 60\n}\n\noffice \"treasurer\"",
                     "salary_kop = 4000\n    honor_on_assign = 10\n    honor_monthly = 1\n    "
                     "decision_delay_days = 60\n}\n\noffice \"treasurer\"");
        const auto changed = load_with(kOffices, text);
        REQUIRE(changed.has_value());
        CHECK(changed.value().rules.find_office(10)->salary_kop == 4000);
        CHECK(changed.value().rules.find_office(11)->salary_kop == 3500);
        CHECK(changed.value().content_hash != baseline.value().content_hash);
    }
    SUBCASE("a balance number") {
        std::string text = shipped_text(kBalance);
        replace_once(text, "max_petitions_per_dynasty = 3", "max_petitions_per_dynasty = 4");
        const auto changed = load_with(kBalance, text);
        REQUIRE(changed.has_value());
        CHECK(changed.value().rules.balance.max_petitions_per_dynasty == 4);
        CHECK(changed.value().content_hash != baseline.value().content_hash);
    }
    SUBCASE("a loaded value is independent of file order") {
        auto source = shipped_source();
        source.add("court/zz_extra.pd", "format_version = 1\n");
        const auto again = content::load_court_content(source);
        REQUIRE(again.has_value());
        CHECK(again.value().content_hash == baseline.value().content_hash);
        CHECK(again.value().rules == baseline.value().rules);
    }
}

TEST_CASE("court content: invalid data is reported with the file and the position of the key") {
    std::string file{kOffices};
    std::string text;
    std::string anchor;
    std::string needle;
    auto code = data::ErrorCode::ContentRule;
    SUBCASE("an unknown skill in the requirements") {
        text = shipped_text(kOffices);
        replace_once(text, "skills = { martial = 6 }", "skills = { marital = 6 }");
        anchor = "office \"orderly\"";
        needle = "marital";
    }
    SUBCASE("an unknown trait reference") {
        text = shipped_text(kOffices);
        text.replace(text.find("dimwitted", text.find("office \"tsarevich_tutor\"")), 9, "dimwited");
        anchor = "office \"tsarevich_tutor\"";
        needle = "dimwited";
        code = data::ErrorCode::UnresolvedReference;
    }
    SUBCASE("two offices with the same slot") {
        text = shipped_text(kOffices);
        replace_once(text, "slot = 2\n    group = court", "slot = 1\n    group = court");
        anchor = "office \"orderly\"";
        needle = "slot = 1";
    }
    SUBCASE("seat rule that mixes fixed and maximum") {
        text = shipped_text(kOffices);
        replace_once(text,
                     "seats = { rule = fixed slots = 2 }\n    requirements = { min_age = 16  sex_allowed = "
                     "male  min_honor = 100 }",
                     "seats = { rule = fixed slots = 2 max = 3 }\n    requirements = { min_age = 16  "
                     "sex_allowed = male  min_honor = 100 }");
        anchor = "office \"bedchamberman\"";
        needle = "seats";
    }
    SUBCASE("a window that ends before it starts") {
        text = shipped_text(kOffices);
        replace_once(text, "from_date = 1708.12.18", "from_date = 1708.12.18\n    to_date = 1700.01.01");
        anchor = "office \"governor\"";
        needle = "to_date";
    }
    SUBCASE("a balance number outside the corridor") {
        file = std::string(kBalance);
        text = shipped_text(kBalance);
        replace_once(text, "max_petitions_per_dynasty = 3", "max_petitions_per_dynasty = 0");
        anchor = "limits";
        needle = "max_petitions_per_dynasty";
    }
    SUBCASE("favor thresholds out of order") {
        file = std::string(kBalance);
        text = shipped_text(kBalance);
        replace_once(text, "favor_low_x100 = 2000", "favor_low_x100 = 9000");
        anchor = "favor = {";
        needle = "favor_low_x100";
    }
    SUBCASE("a typo in a balance key") {
        file = std::string(kBalance);
        text = shipped_text(kBalance);
        replace_once(text, "retire_age", "retire_agee");
        anchor = "limits";
        needle = "retire_agee";
        code = data::ErrorCode::UnknownField;
    }
    const auto result = load_with(file, text);
    REQUIRE_FALSE(result.has_value());
    CAPTURE(content::format_errors(result.error()));
    const auto found =
        std::find_if(result.error().begin(), result.error().end(), [&](const data::LoadError& error) {
            return error.diagnostic.code == code;
        });
    REQUIRE(found != result.error().end());
    CHECK(found->file == file);
    CHECK(found->diagnostic.pos == position_after(text, anchor, needle));
}

TEST_CASE("court content: missing and repeated objects are rejected") {
    SUBCASE("no court files at all") {
        auto source = shipped_source(false);
        const auto result = content::load_court_content(source);
        REQUIRE_FALSE(result.has_value());
        CHECK(content::format_errors(result.error()).find("no office object found") != std::string::npos);
        CHECK(content::format_errors(result.error()).find("no court_balance object found") !=
              std::string::npos);
    }
    SUBCASE("a second balance object") {
        std::string text = shipped_text(kBalance);
        const auto start = text.find("court_balance \"main\"");
        REQUIRE(start != std::string::npos);
        const auto end = text.find("\nportfolio_balance ", start);
        REQUIRE(end != std::string::npos);
        std::string second = text.substr(start, end - start);
        replace_once(second, "court_balance \"main\"", "court_balance \"extra\"");
        const auto result = load_with(kBalance, text + "\n" + second);
        REQUIRE_FALSE(result.has_value());
        INFO(content::format_errors(result.error()));
        CHECK(content::format_errors(result.error()).find("only one court_balance") != std::string::npos);
    }
}

TEST_CASE("court content: the four kinds stay out of the compatibility hash") {
    const auto with_court = [] {
        auto source = shipped_source();
        return data::load_content(source, data::content_schemas());
    }();
    const auto without_court = [] {
        auto source = shipped_source(false);
        return data::load_content(source, data::content_schemas());
    }();
    REQUIRE(with_court.ok());
    REQUIRE(without_court.ok());
    CHECK(with_court.registry.content_hash() != without_court.registry.content_hash());
    CHECK(with_court.registry.content_hash_excluding(data::kCourtKinds) ==
          without_court.registry.content_hash());
    // The court ids are interned last, so no definition id (it reaches the world hash) shifts.
    const auto* trait_with = with_court.registry.find("trait", "ambitious");
    const auto* trait_without = without_court.registry.find("trait", "ambitious");
    REQUIRE(trait_with != nullptr);
    REQUIRE(trait_without != nullptr);
    CHECK(trait_with->id == trait_without->id);
    // Editing a court file leaves the excluded hash unchanged.
    std::string text = shipped_text(kBalance);
    replace_once(text, "retire_age = 65", "retire_age = 66");
    auto source = shipped_source();
    source.add(std::string(kBalance), text);
    const auto edited = data::load_content(source, data::content_schemas());
    REQUIRE(edited.ok());
    CHECK(edited.registry.content_hash() != with_court.registry.content_hash());
    CHECK(edited.registry.content_hash_excluding(data::kCourtKinds) ==
          with_court.registry.content_hash_excluding(data::kCourtKinds));
}

TEST_CASE("court schema: the balance table equals the balance fields of the rules") {
    std::vector<std::tuple<std::string_view, std::string_view, bool>> expected;
#define PAT_TEST_FIELD(group, type, name, def, lo, hi)                                                       \
    expected.emplace_back(#group, #name, sizeof(type) == 8);
    PAT_COURT_BALANCE_FIELDS(PAT_TEST_FIELD)
#undef PAT_TEST_FIELD
    CHECK(expected.size() == sim::kCourtBalanceFieldCount);
    const auto& table = data::court_balance_fields();
    REQUIRE(table.size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        CAPTURE(std::get<1>(expected[i]));
        CHECK(table[i].group == std::get<0>(expected[i]));
        CHECK(table[i].name == std::get<1>(expected[i]));
        CHECK(table[i].wide == std::get<2>(expected[i]));
        CHECK_FALSE(table[i].description.empty());
    }
    const auto schemas = data::content_schemas();
    const auto* schema = schemas.find(data::kCourtBalanceKind);
    REQUIRE(schema != nullptr);
    CHECK(schema->fields().size() == 11);  // ten balance groups and administrator trait modifiers
    for (const std::string_view kind : data::kCourtKinds) {
        CHECK(schemas.find(kind) != nullptr);
    }
}

namespace {

loc::LocLoadResult load_court_loc() {
    data::MemorySource source("court loc");
    source.add("loc/ru/court.pd", shipped_text("loc/ru/court.pd"));
    return loc::load_localization(source);
}

}  // namespace

TEST_CASE("court localisation: every key the rules and the code name exists in the Russian table") {
    const auto loaded = load_court_loc();
    std::string report;
    for (const auto& error : loaded.errors) {
        report += error.format() + "\n";
    }
    INFO(report);
    REQUIRE(loaded.ok());
    const auto& strings = loaded.localizer;
    const auto require_key = [&](std::string_view key) {
        CAPTURE(key);
        REQUIRE_FALSE(key.empty());
        CHECK(strings.contains("ru", std::string(key)));
    };
    const auto rules = sim::CourtRules::defaults();
    for (const auto& office : rules.offices) {
        require_key(office.name_key);
        require_key(office.desc_key);
    }
    for (const auto& role : rules.servants) {
        require_key(role.name_key);
        require_key(role.effect_key);
    }
    for (const auto& party : rules.parties) {
        require_key(party.name_key);
        require_key(party.agenda_key);
    }
    std::size_t denials = 0;
    for (std::uint16_t code = 1; code <= 116; ++code) {
        const auto key = sim::court_denial_key(static_cast<sim::CourtDenial>(code));
        if (!key.empty()) {
            ++denials;
            require_key(key);
        }
    }
    CHECK(denials == 45);
    CHECK(sim::court_denial_key(sim::CourtDenial::None).empty());
    std::size_t terms = 0;
    for (std::uint16_t code = 14000; code <= 14602; ++code) {
        const auto key = sim::court_term_key(code);
        if (!key.empty()) {
            ++terms;
            require_key(key);
        }
    }
    CHECK(sim::court_term_key(14503) == "court.term.t14503");  // party share rounding
    CHECK(sim::court_term_key(14405) == "court.term.t14405");  // loyalty clamping
    CHECK(terms == 40);  // families 14000...14600 of court-model section 9
    const std::pair<sim::CourtReasonKind, std::uint8_t> reason_kinds[] = {{sim::CourtReasonKind::Vacancy, 7},
                                                                          {sim::CourtReasonKind::Resign, 5},
                                                                          {sim::CourtReasonKind::Dismiss, 4},
                                                                          {sim::CourtReasonKind::Withdraw, 3},
                                                                          {sim::CourtReasonKind::Fire, 5}};
    for (const auto& [kind, count] : reason_kinds) {
        CHECK(sim::court_reason_key(kind, 0).empty());
        for (std::uint8_t reason = 1; reason <= count; ++reason) {
            require_key(sim::court_reason_key(kind, reason));
        }
        CHECK(sim::court_reason_key(kind, static_cast<std::uint8_t>(count + 1)).empty());
    }
    for (std::uint16_t kind = 1; kind <= 10; ++kind) {
        require_key(sim::court_chronicle_key(static_cast<std::uint16_t>(3000 + 100 * kind + 5)));
    }
    CHECK(sim::court_chronicle_key(3005).empty());
    CHECK(sim::court_chronicle_key(4105).empty());
}

TEST_CASE("portfolio content: shipped rules equal standalone defaults and keep stable M1 slots") {
    auto source = shipped_source();
    const data::ContentSource* roots[] = {&source};
    const auto loaded = data::load_content(roots, data::content_schemas());
    REQUIRE(loaded.errors.empty());
    const auto built = content::build_portfolio_rules(loaded.registry);
    if (!built) {
        INFO(content::format_errors(built.error()));
    }
    REQUIRE(built);
    CHECK(built.value() == sim::PortfolioRules::defaults());
    REQUIRE(sim::validate(built.value()));
    const auto& rules = built.value();
    REQUIRE(rules.portfolios.size() == 3);
    CHECK(rules.find(3)->skill == static_cast<std::uint8_t>(sim::Skill::Learning));
    CHECK(rules.find(6)->from_date == sim::Date::from_ymd(1708, 12, 18));
    CHECK(rules.find(11)->skill == static_cast<std::uint8_t>(sim::Skill::Stewardship));
    CHECK(rules.find(9) == nullptr);
    CHECK(rules.find(3)->orders[2].ai_only);
    CHECK(rules.find(11)->orders[1].cost.favor_x100 == 200);
    CHECK(rules.find(11)->orders[1].cost.fee_permille == 20);
    CHECK(rules.find(6)->orders[0].min_unrest == 40);
}

TEST_CASE("portfolio content: bad data reports the source key, including nested effects and rollback") {
    constexpr std::string_view path = "court/portfolios.pd";
    auto text = shipped_text(path);
    auto source = shipped_source();
    std::string anchor, key;
    auto code = data::ErrorCode::ContentRule;
    SUBCASE("unknown office") {
        replace_once(text, "office = office:treasurer", "office = office:missing");
        anchor = "portfolio \"treasurer\"";
        key = "office:missing";
        code = data::ErrorCode::UnresolvedReference;
    }
    SUBCASE("wrong effect domain") {
        replace_once(text,
                     "mods = { crown_tax_shift = -1 quota_permille = 850",
                     "mods = { education = 8 quota_permille = 850");
        anchor = "course \"lenient\"";
        key = "mods";
    }
    SUBCASE("unknown effect") {
        replace_once(text,
                     "mods = { crown_tax_shift = -1 quota_permille = 850",
                     "mods = { unknown_effect = -1 quota_permille = 850");
        anchor = "course \"lenient\"";
        key = "unknown_effect";
    }
    SUBCASE("effect corridor") {
        replace_once(text, "feeding_permille = 80", "feeding_permille = 1001");
        anchor = "course \"feeding\"";
        key = "feeding_permille";
    }
    SUBCASE("rollback cycle") {
        replace_once(text,
                     "course \"lenient\" { rollback_to = standard",
                     "course \"lenient\" { rollback_to = lenient");
        anchor = "course \"lenient\"";
        key = "rollback_to";
    }
    SUBCASE("missing default") {
        const auto start = text.find("portfolio \"treasurer\"");
        text.insert(text.find("default_course = standard", start) + std::string("default_course = ").size(),
                    "missing_");
        anchor = "portfolio \"treasurer\"";
        key = "default_course";
    }
    SUBCASE("course target mismatch") {
        replace_once(text,
                     "course \"patronage\" { rollback_to = standard target = dynasty",
                     "course \"patronage\" { rollback_to = standard target = province");
        anchor = "course \"patronage\"";
        key = "target";
    }
    SUBCASE("order target mismatch") {
        replace_once(text, "order \"audit\" { target = province", "order \"audit\" { target = dynasty");
        anchor = "order \"audit\"";
        key = "target";
    }
    SUBCASE("date outside office window") {
        replace_once(text, "from_date = 1708.12.18", "from_date = 1703.01.01");
        anchor = "portfolio \"governor\"";
        key = "from_date";
    }
    SUBCASE("too many orders") {
        const auto at = text.find("    order \"defer_quota\"");
        text.insert(at,
                    "    order \"extra1\" { target = dynasty cost = {} cooldown_days = 1 effect = { "
                    "defer_quota_days = 1 } }\n    order \"extra2\" { target = dynasty cost = {} "
                    "cooldown_days = 1 effect = { defer_quota_days = 1 } }\n");
        anchor = "portfolio \"treasurer\"";
        key = "order";
    }
    REQUIRE_FALSE(anchor.empty());
    source.add(std::string(path), text);
    const data::ContentSource* roots[] = {&source};
    const auto loaded = data::load_content(roots, data::content_schemas());
    auto errors = loaded.errors;
    if (errors.empty()) {
        const auto built = content::build_portfolio_rules(loaded.registry);
        REQUIRE_FALSE(built);
        errors = built.error();
    }
    REQUIRE_FALSE(errors.empty());
    const auto expected = position_after(text, anchor, key);
    CHECK(errors.front().file == path);
    CHECK(errors.front().diagnostic.code == code);
    CHECK(errors.front().diagnostic.pos == expected);
}

TEST_CASE("portfolio content: balance, price triple and compatibility hash are independent of runtime") {
    auto source = shipped_source();
    const data::ContentSource* roots[] = {&source};
    const auto baseline = data::load_content(roots, data::content_schemas());
    REQUIRE(baseline.errors.empty());
    auto text = shipped_text("court/portfolios.pd");
    replace_once(text,
                 "money_kop = 50000 influence_x100 = 200 favor_x100 = 0",
                 "money_kop = 50001 influence_x100 = 125 favor_x100 = 150");
    source.add("court/portfolios.pd", text);
    auto balance = shipped_text(kBalance);
    replace_once(balance, "course_change_cooldown_days = 90", "course_change_cooldown_days = 91");
    source.add(std::string(kBalance), balance);
    const auto edited = data::load_content(roots, data::content_schemas());
    REQUIRE(edited.errors.empty());
    CHECK(edited.registry.content_hash() == baseline.registry.content_hash());
    CHECK(edited.registry.content_hash_excluding(data::kCourtKinds) ==
          baseline.registry.content_hash_excluding(data::kCourtKinds));
    const auto built = content::build_portfolio_rules(edited.registry);
    REQUIRE(built);
    CHECK(built.value().course_change_cooldown_days == 91);
    const auto& cost = built.value().find(6)->orders[0].cost;
    CHECK(cost.money_kop == 50001);
    CHECK(cost.influence_x100 == 125);
    CHECK(cost.favor_x100 == 150);
    replace_once(balance, "bands = [20 40 60]", "bands = [40 20 60]");
    source.add(std::string(kBalance), balance);
    const auto invalid = data::load_content(roots, data::content_schemas());
    REQUIRE(invalid.errors.empty());
    const auto bad = content::build_portfolio_rules(invalid.registry);
    REQUIRE_FALSE(bad);
    CHECK(bad.error().front().file == kBalance);
    CHECK(bad.error().front().diagnostic.pos == position_after(balance, "portfolio_balance", "bands"));
}

TEST_CASE("portfolio content: all course tradeoffs, orders, denials and breakdowns have Russian text") {
    const data::DirectorySource source(PATRIARCH_DATA_DIR);
    const auto loaded = loc::load_localization(source);
    REQUIRE(loaded.errors.empty());
    const auto& strings = loaded.localizer;
    for (const auto& p : sim::PortfolioRules::defaults().portfolios) {
        const auto prefix = "portfolio." + p.id;
        CHECK(strings.contains("ru", prefix + ".name"));
        for (const auto& c : p.courses)
            for (const auto suffix : {"name", "desc", "good", "bad"})
                CHECK(strings.contains("ru", prefix + ".course." + c.id + "." + suffix));
        for (const auto& o : p.orders)
            for (const auto suffix : {"name", "desc"})
                CHECK(strings.contains("ru", prefix + ".order." + o.id + "." + suffix));
    }
    for (const auto name : {"no_portfolio",
                            "portfolio_closed",
                            "not_portfolio_owner",
                            "course_unknown",
                            "course_same",
                            "course_cooldown",
                            "target_required",
                            "target_invalid",
                            "order_unknown",
                            "order_cooldown",
                            "order_condition_unmet",
                            "favor_too_low",
                            "holder_refuses",
                            "system_not_ready",
                            "portfolio_window_closed"})
        CHECK(strings.contains("ru", std::string("court.denial.") + name));
    for (const auto code :
         {14700, 14701, 14702, 14703, 14704, 14705, 14750, 14751, 14752, 14753, 14754, 14755, 14760,
          14761, 14762, 14800, 14801, 14802, 14803, 14804, 14805, 14806, 14810, 14811, 14812, 14813})
        CHECK(strings.contains("ru", "court.term.t" + std::to_string(code)));
}

TEST_CASE("portfolio content: standalone rules reject unsafe shapes and rollback longer than three") {
    auto rules = sim::PortfolioRules::defaults();
    SUBCASE("count bounds") {
        rules.portfolios[0].courses.resize(1);
        CHECK_FALSE(sim::validate(rules));
        rules = sim::PortfolioRules::defaults();
        rules.portfolios[0].orders.resize(5);
        CHECK_FALSE(sim::validate(rules));
    }
    SUBCASE("duplicate office") {
        rules.portfolios[1].office = rules.portfolios[0].office;
        CHECK_FALSE(sim::validate(rules));
    }
    SUBCASE("duplicate order") {
        rules.portfolios[0].orders[1].id = rules.portfolios[0].orders[0].id;
        CHECK_FALSE(sim::validate(rules));
    }
    SUBCASE("three rollback steps accepted, four rejected") {
        auto& courses = rules.portfolios[0].courses;
        courses[1].rollback_to = 0;
        courses[2].rollback_to = 1;
        courses[3].rollback_to = 2;
        REQUIRE(sim::validate(rules));
        courses[4].rollback_to = 3;
        CHECK_FALSE(sim::validate(rules));
    }
    SUBCASE("balance thresholds") {
        rules.refuse_below = rules.full_at;
        CHECK_FALSE(sim::validate(rules));
    }
    SUBCASE("negative price") {
        rules.portfolios[0].orders[0].cost.influence_x100 = -1;
        CHECK_FALSE(sim::validate(rules));
    }
}
