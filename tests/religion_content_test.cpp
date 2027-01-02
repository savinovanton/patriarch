#include "pat/content/religion_content.hpp"
#include "pat/data/content_schemas.hpp"
#include "pat/data/pd_parser.hpp"
#include "pat/data/religion_schemas.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/religion/text.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "court_fixture.hpp"

using namespace pat;
namespace {

using court_fixture::position_after;
using court_fixture::replace_once;
using court_fixture::shipped_text;

constexpr std::string_view kBalance = "balance/religion.pd";
constexpr std::string_view kFaiths = "religion/faiths.pd";

data::MemorySource shipped_source() {
    auto source = court_fixture::shipped_source(false);
    source.add(std::string(kBalance), shipped_text(kBalance));
    source.add(std::string(kFaiths), shipped_text(kFaiths));
    return source;
}

/// Lower case for ASCII and the Russian alphabet in UTF-8 (enough for the stop-word stems).
std::string fold_case(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
        } else if (c == 0xD0 && i + 1 < text.size()) {
            const auto n = static_cast<unsigned char>(text[i + 1]);
            ++i;
            if (n >= 0x90 && n <= 0x9F) {  // А...П -> а...п
                out.push_back(static_cast<char>(0xD0));
                out.push_back(static_cast<char>(n + 0x20));
            } else if (n >= 0xA0 && n <= 0xAF) {  // Р...Я -> р...я
                out.push_back(static_cast<char>(0xD1));
                out.push_back(static_cast<char>(n - 0x20));
            } else if (n == 0x81) {  // Ё -> ё
                out.push_back(static_cast<char>(0xD1));
                out.push_back(static_cast<char>(0x91));
            } else {
                out.push_back(static_cast<char>(c));
                out.push_back(static_cast<char>(n));
            }
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

std::vector<std::string> string_list(const data::ParsedFile& file, std::string_view key) {
    std::vector<std::string> out;
    for (const auto& entry : file.entries) {
        if (entry.key != key)
            continue;
        for (const auto& item : entry.value.items)
            out.push_back(item.text);
    }
    return out;
}

}  // namespace

TEST_CASE("religion content: shipped balance and faiths equal validated defaults") {
    const auto defaults = sim::religion::ReligionRules::defaults();
    const auto checked = sim::religion::validate(defaults);
    if (!checked)
        INFO(checked.error().field << ": " << checked.error().message);
    REQUIRE(checked.has_value());

    const auto loaded = content::load_religion_content(shipped_source());
    if (!loaded)
        INFO(content::format_errors(loaded.error()));
    REQUIRE(loaded.has_value());
    const auto& rules = loaded.value().rules;
    CHECK(rules == defaults);
    CHECK(loaded.value().rules_hash == defaults.hash());
    REQUIRE(rules.faiths.size() == 2);
    CHECK(rules.faiths[0].key == "orthodox");
    CHECK(rules.faiths[0].status == sim::religion::FaithStatus::Official);
    CHECK(rules.faiths[1].key == "old_believers");
    CHECK(rules.faiths[1].status == sim::religion::FaithStatus::Persecuted);
    CHECK(rules.faiths[1].tax_factor_pm[2] == 2000);
    CHECK(rules.stance_costs[0].faith == 2);
    CHECK(rules.stance_costs[1].faith == 1);
    CHECK(rules.council_threshold == 200);
    CHECK(rules.shares_dominance_pm == 500);
    CHECK(rules.shares_minority_pm == 100);
    CHECK(rules.heads[0].blessing_pm == 700);
    CHECK(rules.consent[1].piety_one_sided);
    CHECK_FALSE(rules.policy_crisis_overrides_lock);
    CHECK(rules.groups[3].persecution[2] == 10);
    CHECK(rules.groups[3].taxed);
}

TEST_CASE("religion content: opt-in kinds preserve the existing content hash and trait IDs") {
    const auto base = data::load_content(court_fixture::shipped_source(false), data::content_schemas());
    REQUIRE(base.ok());
    const auto loaded = data::load_content(shipped_source(), data::content_schemas());
    REQUIRE(loaded.ok());
    CHECK(loaded.registry.content_hash() != base.registry.content_hash());
    CHECK(loaded.registry.content_hash_excluding(data::kReligionKinds) == base.registry.content_hash());
    const auto* traits = base.registry.table("trait");
    REQUIRE(traits != nullptr);
    for (const auto& trait : traits->objects()) {
        const auto* retained = loaded.registry.find("trait", trait.object.id);
        REQUIRE(retained != nullptr);
        CHECK(retained->id == trait.id);
    }
}

TEST_CASE("religion content: number edits reach typed rules and alter their hash") {
    const auto source = shipped_source();
    const auto baseline = content::load_religion_content(source);
    REQUIRE(baseline.has_value());
    auto expected = baseline.value().rules;

    auto balance = shipped_text(kBalance);
    auto faiths = shipped_text(kFaiths);
    SUBCASE("council threshold") {
        replace_once(balance, "threshold = 200", "threshold = 260");
        expected.council_threshold = 260;
    }
    SUBCASE("consent of the patriarch") {
        replace_once(balance, "base = 250", "base = 300");
        expected.consent[0].base = 300;
    }
    SUBCASE("persecution weight of peasants") {
        replace_once(balance,
                     "persecution = [0 2 10] taxed = yes }\n        cossacks",
                     "persecution = [0 3 10] taxed = yes }\n        cossacks");
        expected.groups[3].persecution[1] = 3;
    }
    SUBCASE("trait hint") {
        replace_once(balance, "freethinker = -40", "freethinker = -30");
        expected.trait_hints[1].faith_schism = -30;
    }
    SUBCASE("faith tax factor") {
        replace_once(faiths, "tax_factor_pm = [1000 1000 2000]", "tax_factor_pm = [1000 1500 2000]");
        expected.faiths[1].tax_factor_pm[1] = 1500;
    }
    data::MemorySource mod("religion mod");
    mod.add(std::string(kBalance), balance);
    mod.add(std::string(kFaiths), faiths);
    const data::ContentSource* roots[] = {&source, &mod};
    const auto loaded = content::load_religion_content(roots);
    if (!loaded)
        INFO(content::format_errors(loaded.error()));
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().rules == expected);
    CHECK(loaded.value().rules_hash != baseline.value().rules_hash);
}

TEST_CASE("religion content: canonical hash is independent of faith declaration order") {
    auto faiths = shipped_text(kFaiths);
    const auto first = faiths.find("faith \"orthodox\"");
    const auto second = faiths.find("faith \"old_believers\"");
    REQUIRE(first != std::string::npos);
    REQUIRE(second != std::string::npos);
    const auto orthodox = faiths.substr(first, second - first);
    faiths.erase(first, second - first);
    faiths += "\n" + orthodox;
    auto source = shipped_source();
    source.add(std::string(kFaiths), faiths);
    const auto loaded = content::load_religion_content(source);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().rules_hash == sim::religion::ReligionRules::defaults().hash());
}

TEST_CASE("religion content: invalid faiths and incompatible limits have precise source positions") {
    auto source = shipped_source();
    auto balance = shipped_text(kBalance);
    auto faiths = shipped_text(kFaiths);
    std::string_view file = kBalance;
    std::string_view anchor;
    std::string_view field;
    std::string_view message;
    SUBCASE("unknown faith in a stance price") {
        replace_once(balance, "faith = old_believers", "faith = old_believers_typo");
        anchor = "schism = {";
        field = "faith =";
        message = "unknown faith 'old_believers_typo'";
    }
    SUBCASE("schism faith is not persecuted") {
        replace_once(balance, "faith = old_believers", "faith = orthodox");
        anchor = "schism = {";
        field = "faith =";
        message = "persecuted faith of the official family";
    }
    SUBCASE("two official faiths") {
        replace_once(faiths, "status = persecuted", "status = official");
        file = kFaiths;
        anchor = "faith \"old_believers\"";
        field = "status";
        message = "only one faith can be official";
    }
    SUBCASE("gap in faith IDs") {
        replace_once(faiths, "id = 2", "id = 3");
        file = kFaiths;
        anchor = "faith \"old_believers\"";
        field = "id =";
        message = "without gaps";
    }
    SUBCASE("unknown trait hint") {
        replace_once(balance, "devout = 10", "devout_typo = 10");
        anchor = "trait_hints";
        field = "devout_typo";
        message = "unknown religion trait 'devout_typo'";
    }
    SUBCASE("community floor above the minority threshold") {
        replace_once(balance, "floor_pm = 20", "floor_pm = 150");
        anchor = "shares = {";
        field = "floor_pm";
        message = "community floor must be below";
    }
    SUBCASE("more faiths than the limit") {
        replace_once(balance, "faiths_max = 16", "faiths_max = 1");
        anchor = "limits = {";
        field = "faiths_max";
        message = "do not fit";
    }
    SUBCASE("consent bounds are inverted") {
        replace_once(
            balance, "min_pm = 20\n            max_pm = 950", "min_pm = 960\n            max_pm = 950");
        anchor = "patriarch = {\n            base";
        field = "max_pm";
        message = "consent minimum exceeds";
    }
    SUBCASE("persecution list of the wrong size") {
        replace_once(balance, "persecution = [0 0 2]", "persecution = [0 2]");
        anchor = "nobility = {";
        field = "persecution";
        message = "needs exactly 3 numbers";
    }
    source.add(std::string(kBalance), balance);
    source.add(std::string(kFaiths), faiths);
    const auto loaded = content::load_religion_content(source);
    REQUIRE_FALSE(loaded.has_value());
    INFO(content::format_errors(loaded.error()));
    const auto matching = std::ranges::find_if(loaded.error(), [&](const auto& error) {
        return error.diagnostic.message.find(message) != std::string::npos;
    });
    REQUIRE(matching != loaded.error().end());
    CHECK(matching->file == file);
    const auto& text = file == kBalance ? balance : faiths;
    CHECK(matching->diagnostic.pos == position_after(text, anchor, field));
}

TEST_CASE("religion localization: faiths, codes, breakdown and UI keys resolve in Russian") {
    using namespace sim::religion;
    const data::DirectorySource root{std::string(PATRIARCH_DATA_DIR)};
    const auto localized = loc::load_localization(root);
    REQUIRE(localized.ok());
    const auto check_key = [&](std::string_view key) {
        INFO(key);
        CHECK(localized.localizer.contains("ru", key));
        std::string rendered;
        REQUIRE(localized.localizer.format_to(rendered, key).ok());
        CHECK_FALSE(rendered.empty());
    };
    for (const auto group : {std::span<const TextKey>(kStanceTexts),
                             std::span<const TextKey>(kStatusTexts),
                             std::span<const TextKey>(kHeadTexts),
                             std::span<const TextKey>(kAgendaTexts),
                             std::span<const TextKey>(kPolicyTexts),
                             std::span<const TextKey>(kCouncilOutcomeTexts),
                             std::span<const TextKey>(kDonationPurposeTexts),
                             std::span<const TextKey>(kReasonTexts),
                             std::span<const TextKey>(kLogTexts),
                             std::span<const TextKey>(kDenialTexts),
                             std::span<const TextKey>(kBreakdownTexts)}) {
        for (const auto& entry : group) {
            CHECK(text_key(group, entry.code) == entry.key);
            check_key(entry.key);
        }
    }
    CHECK(text_key(kDenialTexts, 16).empty());
    CHECK(text_key(kBreakdownTexts, 21950).empty());
    for (const auto key : kUiKeys)
        check_key(key);
    for (const auto& faith : ReligionRules::defaults().faiths)
        check_key(std::string(kFaithKeyPrefix) + faith.key);
}

TEST_CASE("religion localization: authorial texts avoid the 16+ review and forbidden words") {
    const auto rating = data::parse_pd(shipped_text("lint/content_rating.pd"));
    REQUIRE(rating.ok());
    auto stems = string_list(rating.file, "forbidden");
    const auto review = string_list(rating.file, "review");
    REQUIRE_FALSE(review.empty());
    stems.insert(stems.end(), review.begin(), review.end());
    CHECK(std::ranges::find(stems, std::string("раскольни")) != stems.end());

    const auto check_words = [&stems](std::string_view path, std::string_view prefix, bool ui) {
        const auto texts = data::parse_pd(shipped_text(path));
        REQUIRE(texts.ok());
        std::size_t checked = 0;
        for (const auto& entry : texts.file.entries) {
            if (!entry.key.starts_with(prefix) && !(ui && entry.key.starts_with("ui.rel.")))
                continue;
            ++checked;
            const auto folded = fold_case(entry.value.text);
            for (const auto& stem : stems) {
                INFO(entry.key << " contains '" << stem << "'");
                CHECK(folded.find(fold_case(stem)) == std::string::npos);
            }
        }
        CHECK(checked > 0);
        if (ui)
            CHECK(checked > 100);
        else
            CHECK(checked >= 56);
    };
    check_words("loc/ru/religion.pd", "rel.", true);
    check_words("loc/ru/events/tooltip_religion.pd", "tooltip.", false);
    // The guard itself folds case: a capitalized review word is caught.
    CHECK(fold_case("Раскольники").find("раскольни") == 0);
}
