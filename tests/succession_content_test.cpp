#include "pat/content/succession_content.hpp"
#include "pat/data/content_loader.hpp"
#include "pat/data/succession_schemas.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "court_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::sim;
using court_fixture::position_after;
using court_fixture::replace_once;

constexpr std::string_view kBalance = "balance/succession.pd";
constexpr std::string_view kObject = "succession_rules \"main\"";
constexpr std::string_view kReforms = "reform_selectable = [ majorat, partition, appointment ]";
constexpr std::string_view kRegents = "regent_priority = [ mother, guardian, uncle, council, imperial ]";

using RulesResult = core::Result<SuccessionRules, std::vector<data::LoadError>>;

RulesResult load_rules(const std::string& text) {
    data::MemorySource source("succession fixture");
    source.add(std::string(kBalance), text);
    data::SchemaSet schemas;
    data::add_succession_schemas(schemas);
    auto loaded = data::load_content(source, schemas);
    if (!loaded.ok()) {
        return RulesResult::err(std::move(loaded.errors));
    }
    return content::build_succession_rules(loaded.registry);
}

std::string edit_balance(std::string_view before, std::string_view after) {
    auto text = court_fixture::shipped_text(kBalance);
    replace_once(text, before, after);
    return text;
}

void check_error_at(const std::string& text, data::ErrorCode code, data::SourcePos position) {
    const auto loaded = load_rules(text);
    REQUIRE_FALSE(loaded.has_value());
    CHECK(std::ranges::any_of(loaded.error(), [&](const auto& error) {
        return error.file == kBalance && error.diagnostic.code == code && error.diagnostic.pos == position;
    }));
}

}  // namespace

TEST_CASE("succession content: shipped rules equal the simulation defaults") {
    const auto loaded = load_rules(court_fixture::shipped_text(kBalance));
    REQUIRE(loaded.has_value());
    CHECK(loaded.value() == SuccessionRules::defaults());
}

TEST_CASE("succession content: an edited son bonus changes the family council's decision") {
    const auto baseline = load_rules(court_fixture::shipped_text(kBalance));
    const auto changed = load_rules(edit_balance("son_bonus = 30", "son_bonus = 0"));
    REQUIRE(baseline.has_value());
    REQUIRE(changed.has_value());

    World world(Date::from_ymd(1703, 1, 1), 31);
    REQUIRE(world.enable_dynasty_mode());
    const auto house = world.create_dynasty(core::StringId(1));
    REQUIRE(house.valid());
    world.set_dynasty_succession_law(house, SuccessionLaw::FamilyCouncil);
    const auto person = [&](std::int32_t year, CharacterId father = {}) {
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = Date::from_ymd(year, 1, 1);
        init.father = father;
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    };
    const auto predecessor = person(1650);
    const auto son = person(1680, predecessor);
    const auto other = person(1680);
    REQUIRE(world.set_dynasty_head(house, predecessor));
    REQUIRE(world.die(predecessor, CauseOfDeath::Illness));

    const auto decided = resolve_successor(world, baseline.value(), house, predecessor);
    REQUIRE(decided.kind == SuccessionKind::Successor);
    CHECK(decided.winner == son);

    const auto disputed = resolve_successor(world, changed.value(), house, predecessor);
    REQUIRE(disputed.kind == SuccessionKind::Dispute);
    REQUIRE(disputed.dispute.has_value());
    CHECK(disputed.dispute->reason == family::DisputeReason::CloseScores);
    CHECK(std::ranges::any_of(disputed.dispute->claimants,
                              [&](const auto& claimant) { return claimant.character == other; }));
}

TEST_CASE("succession content: every law can be enabled independently") {
    struct LawCase {
        SuccessionLaw law;
        std::string_view field;
    };
    constexpr std::array laws{
        LawCase{SuccessionLaw::Majorat, "reform_selectable = [ majorat ]"},
        LawCase{SuccessionLaw::Minorat, "reform_selectable = [ minorat ]"},
        LawCase{SuccessionLaw::Partition, "reform_selectable = [ partition ]"},
        LawCase{SuccessionLaw::FamilyCouncil, "reform_selectable = [ family_council ]"},
        LawCase{SuccessionLaw::Appointment, "reform_selectable = [ appointment ]"},
    };
    for (const auto& law : laws) {
        CAPTURE(law.field);
        const auto loaded = load_rules(edit_balance(kReforms, law.field));
        REQUIRE(loaded.has_value());
        auto expected = SuccessionRules::defaults();
        expected.reform_selectable.fill(false);
        expected.reform_selectable[static_cast<std::size_t>(law.law)] = true;
        CHECK(loaded.value() == expected);
    }
}

TEST_CASE("succession content: female policy, ordered regency and both trait modifiers reach the rules") {
    auto text = edit_balance(kRegents, "regent_priority = [ council, uncle, guardian, mother, imperial ]");
    replace_once(text, "ambitious = 40", "ambitious = 81");
    replace_once(text, "loyal = -30", "loyal = -72");
    const auto expected_priority = std::array{family::RegencyKind::Council,
                                              family::RegencyKind::Uncle,
                                              family::RegencyKind::Guardian,
                                              family::RegencyKind::Mother,
                                              family::RegencyKind::Imperial};
    for (const auto& [field, policy] : {
             std::pair{"female_succession = never", FemaleSuccession::Never},
             std::pair{"female_succession = if_no_adult_male", FemaleSuccession::IfNoAdultMale},
             std::pair{"female_succession = always", FemaleSuccession::Always},
         }) {
        CAPTURE(field);
        auto edited = text;
        replace_once(edited, "female_succession = if_no_adult_male", field);
        const auto loaded = load_rules(edited);
        REQUIRE(loaded.has_value());
        CHECK(loaded.value().female_succession == policy);
        CHECK(loaded.value().regent_priority == expected_priority);
        CHECK(loaded.value().regency_trait_risk ==
              std::array{RegentTraitRisk{"ambitious", 81}, RegentTraitRisk{"loyal", -72}});
    }
}

TEST_CASE("succession content: a singleton and required fields are enforced") {
    CHECK_FALSE(load_rules("format_version = 1\n").has_value());
    CHECK_FALSE(load_rules(edit_balance(kObject, "succession_rules \"other\"")).has_value());

    const auto text = court_fixture::shipped_text(kBalance);
    const auto object = text.substr(text.find(kObject));
    const auto duplicate = text + "\n# Second object\n" + object;
    check_error_at(
        duplicate, data::ErrorCode::DuplicateObject, position_after(duplicate, "# Second object", kObject));

    const auto missing = load_rules(edit_balance("adult_age = 16", ""));
    REQUIRE_FALSE(missing.has_value());
    CHECK(std::ranges::any_of(missing.error(), [](const auto& error) {
        return error.file == kBalance && error.diagnostic.code == data::ErrorCode::MissingField &&
               error.diagnostic.pos.line > 0;
    }));

    const auto duplicate_field = edit_balance("son_bonus = 30", "son_bonus = 30\nson_bonus = 31");
    check_error_at(duplicate_field,
                   data::ErrorCode::DuplicateField,
                   position_after(duplicate_field, "son_bonus = 30", "son_bonus = 31"));
}

TEST_CASE("succession content: invalid domains and overflows retain their field location") {
    struct InvalidCase {
        std::string_view original;
        std::string_view edited;
    };
    for (const auto& change : {
             InvalidCase{kReforms, "reform_selectable = [ ]"},
             InvalidCase{kReforms, "reform_selectable = [ majorat, majorat ]"},
             InvalidCase{kRegents, "regent_priority = [ mother, guardian, uncle, imperial ]"},
             InvalidCase{kRegents, "regent_priority = [ mother, guardian, uncle, uncle, imperial ]"},
             InvalidCase{kRegents, "regent_priority = [ imperial, mother, guardian, uncle, council ]"},
             InvalidCase{"loyal = -30", "honest = -30"},
             InvalidCase{"loyal = -30", "loyal = -30 honest = 1"},
             InvalidCase{"adult_age = 16", "adult_age = 17"},
             InvalidCase{"regency_divisor = 2500", "regency_divisor = 0"},
             InvalidCase{"regency_cap = 600", "regency_cap = -1"},
             InvalidCase{"regency_cap = 600", "regency_cap = 65536"},
             InvalidCase{"dispute_days = 180", "dispute_days = 0"},
             InvalidCase{"reform_money_kop = 30000", "reform_money_kop = -1"},
             InvalidCase{"reform_money_kop = 30000", "reform_money_kop = 999999999999999999"},
         }) {
        CAPTURE(change.edited);
        const auto text = edit_balance(change.original, change.edited);
        const auto loaded = load_rules(text);
        REQUIRE_FALSE(loaded.has_value());
        const auto position = position_after(text, change.edited, change.edited);
        CHECK(std::ranges::any_of(loaded.error(), [&](const auto& error) {
            return error.file == kBalance && error.diagnostic.pos.line == position.line;
        }));
    }

    const auto unknown = edit_balance(kReforms, "reform_selectable = [ primogeniture ]");
    check_error_at(unknown,
                   data::ErrorCode::UnknownEnumValue,
                   position_after(unknown, "reform_selectable", "primogeniture"));
    const auto wide = edit_balance("son_bonus = 30", "son_bonus = 2147483648");
    check_error_at(wide, data::ErrorCode::ValueOutOfRange, position_after(wide, "son_bonus", "2147483648"));
    const auto overflow = edit_balance("reform_money_kop = 30000", "reform_money_kop = 1000000000000000000");
    check_error_at(overflow,
                   data::ErrorCode::OutOfRange,
                   position_after(overflow, "reform_money_kop", "1000000000000000000"));
}
