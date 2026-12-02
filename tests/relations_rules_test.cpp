#include "pat/content/relations_content.hpp"
#include "pat/data/content_schemas.hpp"
#include "pat/data/relations_schemas.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

#include "court_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::sim;
using core::Fixed32;

constexpr std::string_view kBalance = "balance/relations.pd";

auto load_relations(std::string text) {
    auto source = court_fixture::shipped_source(false);
    source.add(std::string(kBalance), std::move(text));
    return data::load_content(source, data::content_schemas());
}

void check_term(const economy::Breakdown& breakdown, std::uint16_t code, Fixed32 value) {
    const auto node = breakdown.find(code);
    CAPTURE(code);
    REQUIRE(node != economy::kNoNode);
    CHECK(breakdown.node(node).value == value.raw());
}

}  // namespace

TEST_CASE("relations rules: shipped balance matches defaults and participates in the content hash") {
    const auto schema = data::content_schemas();
    const auto baseline = data::load_content(court_fixture::shipped_source(false), schema);
    REQUIRE(baseline.ok());
    const auto loaded = load_relations(court_fixture::shipped_text(kBalance));
    INFO(content::format_errors(loaded.errors));
    REQUIRE(loaded.ok());
    const auto built = content::build_relations_rules(loaded.registry);
    INFO((built ? "" : content::format_errors(built.error())));
    REQUIRE(built.has_value());
    CHECK(built.value() == RelationsRules::defaults());
    CHECK(loaded.registry.content_hash() != baseline.registry.content_hash());
    CHECK(loaded.registry.content_hash_excluding(data::kRelationsRulesKind) ==
          baseline.registry.content_hash());
}

TEST_CASE("relations rules: schema errors retain the file and value line") {
    auto balance = court_fixture::shipped_text(kBalance);
    court_fixture::replace_once(balance, "hysteresis = 8", "hysteresis = \"8\"");
    const auto pos = court_fixture::position_after(balance, "hysteresis", "\"8\"");
    const auto loaded = load_relations(std::move(balance));
    REQUIRE_FALSE(loaded.ok());
    REQUIRE(loaded.errors.size() == 1);
    const auto& error = loaded.errors.front();
    CHECK(error.file == kBalance);
    CHECK(error.diagnostic.pos == pos);
    CHECK(error.diagnostic.code == data::ErrorCode::WrongType);
}

TEST_CASE("relations rules: builder checks thresholds and trait pairs") {
    auto balance = court_fixture::shipped_text(kBalance);
    std::string_view anchor;
    std::string_view needle;
    SUBCASE("rivalry threshold must be lower than cooling") {
        court_fixture::replace_once(balance, "rivalry = -40", "rivalry = -15");
        anchor = "thresholds";
        needle = "rivalry";
    }
    SUBCASE("a reversed pair would apply the same reason twice") {
        court_fixture::replace_once(
            balance,
            "trait_pair { a = \"merciful\" b = \"cruel\" ab = -2 ba = -1.5 cap = 20 }",
            "trait_pair { a = \"cautious\" b = \"ambitious\" ab = -1.5 ba = -2 cap = 20 }");
        anchor = "ba = -1.5 cap = 20 }";
        needle = "trait_pair";
    }
    SUBCASE("a pair must use known traits") {
        court_fixture::replace_once(balance, "a = \"ambitious\"", "a = \"unknown_trait\"");
        anchor = "trait_pairs";
        needle = "\"unknown_trait\"";
    }
    const auto pos = court_fixture::position_after(balance, anchor, needle);
    const auto loaded = load_relations(std::move(balance));
    INFO(content::format_errors(loaded.errors));
    REQUIRE(loaded.ok());
    const auto built = content::build_relations_rules(loaded.registry);
    REQUIRE_FALSE(built.has_value());
    REQUIRE(built.error().size() == 1);
    const auto& error = built.error().front();
    CHECK(error.file == kBalance);
    CHECK(error.diagnostic.pos == pos);
    CHECK(error.diagnostic.code == data::ErrorCode::ContentRule);
}

TEST_CASE("relations rules: feud entry and hysteresis are inclusive at every level") {
    const auto rules = RelationsRules::defaults();
    const auto just_above = Fixed32::from_raw(1);
    for (std::size_t i = 0; i < rules.enter.size(); ++i) {
        const auto level = static_cast<FeudLevel>(i + 1);
        const auto lower = static_cast<FeudLevel>(i);
        const auto enter = rules.enter[i];
        const auto stay = enter + rules.hysteresis;
        CHECK(feud_level_for(enter, FeudLevel::None, rules) == level);
        CHECK(feud_level_for(enter + just_above, FeudLevel::None, rules) == lower);
        CHECK(feud_level_for(stay, level, rules) == level);
        CHECK(feud_level_for(stay + just_above, level, rules) == lower);
    }
    CHECK(feud_level_for(Fixed32::from_int(-65), FeudLevel::Cooling, rules) == FeudLevel::Feud);
    CHECK(feud_level_for(Fixed32{}, FeudLevel::Feud, rules) == FeudLevel::None);
}

TEST_CASE("relations rules: mediation explains exact power, freshness and head-party scaling") {
    const auto rules = RelationsRules::defaults();
    const auto today = Date::from_ymd(1703, 5, 20);
    const std::array<std::uint16_t, 4> traits{15, 4, 9, 0};  // diplomat, merciful, proud, empty
    MediationInput input{
        .diplomacy = Fixed32::from_int(12),
        .opinion_a_to_head = Fixed32::from_int(45),
        .opinion_b_to_head = Fixed32::from_int(-10),
        .head_traits = traits,
        .level = FeudLevel::Rivalry,
        .today = today,
        .since = today - 89,
    };
    economy::Breakdown explanation;
    const auto power = mediation_power(rules, input, &explanation);
    CHECK(power == Fixed32::from_ratio(63, 4));
    CHECK(power == mediation_power(rules, input));
    CHECK(mediation_delta(rules, power) == Fixed32::from_ratio(63, 8));
    CHECK(explanation.root().code == relations_term::kMediationPower);
    CHECK(explanation.root().unit == economy::Unit::Points);
    CHECK(explanation.total() == power.raw());
    CHECK(explanation.is_consistent());
    check_term(explanation, relations_term::kMediationBase, Fixed32::from_int(10));
    check_term(explanation, relations_term::kMediationDiplomacy, Fixed32::from_int(12));
    check_term(explanation, relations_term::kMediationRespect, Fixed32::from_ratio(7, 4));
    check_term(explanation, relations_term::kMediationTraits, Fixed32::from_int(4));
    check_term(explanation, relations_term::kMediationFreshness, Fixed32::from_int(-8));
    check_term(explanation, relations_term::kMediationDepth, Fixed32::from_int(-4));

    input.since = today - 90;
    CHECK(mediation_power(rules, input) == power + Fixed32::from_int(8));
    input.since = kNoDate;
    CHECK(mediation_power(rules, input) == power + Fixed32::from_int(8));
    input.since = today - 89;
    input.head_is_party = true;
    CHECK(mediation_power(rules, input, &explanation) == power / 2);
    CHECK(explanation.is_consistent());
    CHECK(explanation.total() == (power / 2).raw());
    CHECK(mediation_delta(rules, Fixed32::from_int(-10)) == Fixed32::from_int(3));
    CHECK(mediation_delta(rules, Fixed32::from_int(100)) == Fixed32::from_int(20));

    input.opinion_a_to_head = Fixed32::from_raw(-39);
    input.opinion_b_to_head = Fixed32{};
    input.head_is_party = false;
    const auto rounded_power = mediation_power(rules, input, &explanation);
    check_term(explanation, relations_term::kMediationRespect, Fixed32::from_raw(-1));
    CHECK(mediation_delta(rules, rounded_power).raw() == rounded_power.raw() / 2);
    input.head_is_party = true;
    CHECK(mediation_power(rules, input, &explanation).raw() == rounded_power.raw() / 2);
    CHECK(explanation.is_consistent());
}

TEST_CASE("relations rules: unity pressure counts mutual feuds once and explains the monthly cap") {
    const auto rules = RelationsRules::defaults();
    const RelationUnityPairs pairs{.cooling = 2, .rivalry = 2, .feud = 1, .mutual_feud = 1};
    economy::Breakdown explanation;
    const auto pressure = relation_unity_pressure(rules, pairs, Fixed32::from_int(40), &explanation);
    CHECK(pressure == Fixed32::from_int(-6));
    CHECK(explanation.root().code == relations_term::kUnity);
    CHECK(explanation.total() == Fixed32::from_int(-5).raw());
    CHECK(explanation.is_consistent());
    check_term(explanation, relations_term::kUnityDrift, Fixed32::from_int(1));
    check_term(explanation, relations_term::kUnityTension, Fixed32::from_int(-4));
    check_term(explanation, relations_term::kUnityFeud, Fixed32::from_int(-7));
    check_term(explanation, relations_term::kUnityCap, Fixed32::from_int(5));
    CHECK(relation_unity_pressure(rules, {.mutual_feud = 1}, Fixed32::from_int(50)) == Fixed32::from_int(-4));
}
