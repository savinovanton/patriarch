// Polities of the start date on the map (E5-A15): zone recipe, province keys -> polity, interaction and the
// backdrop colours of the map view.

#include "pat/content/history_map.hpp"
#include "pat/content/load_errors.hpp"
#include "pat/data/content_source.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

using namespace pat;
using pat::content::HistPolityRole;
using pat::data::DirectorySource;
using pat::data::MemorySource;

namespace {

constexpr std::string_view kAtlas = R"PD(format_version = 1
hist_source "own" { kind = own title = "Own sketch" }
hist_polity "russia" { name_key = "history.polity.russia.name" role = playable zone = "russia"
    period = { from = 1703.01.01 } sources = [ own ] confidence = approximate }
hist_polity "sweden" { name_key = "history.polity.sweden.name" role = background zone = "sweden"
    period = { from = 1703.01.01 } sources = [ own ] confidence = approximate }
hist_polity "qing" { name_key = "history.polity.qing.name" role = background zone = "qing"
    period = { from = 1703.01.01 } sources = [ own ] confidence = approximate }
)PD";

constexpr std::string_view kRecipe = R"JSON({
  "format": "patriarch-history-zones-recipe",
  "format_version": 1,
  "zones": [
    {"key": "sweden", "polity": "sweden", "relation": 1, "version": 1, "color": "#4a72a8"},
    {"key": "qing", "polity": "qing", "relation": 2, "version": 1, "color": "#D4B85A"},
    {"key": "qing-north", "polity": "qing", "relation": 3, "version": 1, "color": "#d4b85a"},
    {"key": "russia", "polity": "russia", "relation": 4, "version": 1, "color": "#4e7d3a", "seed_prefix": "ru"}
  ]
})JSON";

content::HistoryAtlas test_atlas() {
    MemorySource source("history");
    source.add("history/test.pd", std::string(kAtlas));
    auto r = content::load_history_content(source);
    INFO((r.has_value() ? std::string() : content::format_errors(r.error())));
    REQUIRE(r.has_value());
    return std::move(r).value();
}

content::ZoneRecipe test_recipe() {
    auto r = content::parse_zone_recipe(kRecipe);
    REQUIRE(r.has_value());
    return std::move(r).value();
}

}  // namespace

TEST_CASE("zone recipe: zones with polity, colour and seed prefix, malformed recipes are errors") {
    const content::ZoneRecipe recipe = test_recipe();
    REQUIRE(recipe.zones.size() == 4);
    CHECK(recipe.zones[0].key == "sweden");
    CHECK(recipe.zones[0].color_rgb == 0x4a72a8U);
    CHECK(recipe.zones[1].color_rgb == 0xd4b85aU);  // upper-case hex
    CHECK(recipe.zones[3].seed_prefix == "ru");
    CHECK(recipe.zones[0].seed_prefix.empty());

    CHECK_FALSE(content::parse_zone_recipe("{").has_value());
    CHECK_FALSE(
        content::parse_zone_recipe(R"({"format": "patriarch-geo-zones", "format_version": 1})").has_value());
    CHECK_FALSE(content::parse_zone_recipe(
                    R"({"format": "patriarch-history-zones-recipe", "format_version": 2, "zones": []})")
                    .has_value());
    CHECK_FALSE(
        content::parse_zone_recipe(R"({"format": "patriarch-history-zones-recipe", "format_version": 1,
        "zones": [{"key": "a", "polity": "b", "color": "4a72a8"}]})")
            .has_value());
}

TEST_CASE("polity layer: province keys name their zone, only the playable polity is interactive") {
    const content::HistoryAtlas atlas = test_atlas();
    const content::ZoneRecipe recipe = test_recipe();
    // Province ids 1..8, as in PTBL.
    const std::vector<std::string> keys = {"ru-moskva",
                                           "russia-3",
                                           "sweden-1",
                                           "qing-12",
                                           "qing-north-2",
                                           "unclaimed-1",
                                           "sweden-north",
                                           "rusalka-1"};
    auto r = content::build_polity_layer(atlas, recipe, keys);
    REQUIRE(r.has_value());
    const content::PolityLayer& layer = r.value();
    REQUIRE(layer.active());
    // One entry per polity, in recipe order, even though qing has two zones.
    REQUIRE(layer.polities.size() == 3);
    CHECK(layer.polities[0].id == "sweden");
    CHECK(layer.polities[1].id == "qing");
    CHECK(layer.polities[2].id == "russia");
    CHECK(layer.polities[2].role == HistPolityRole::Playable);
    CHECK(layer.polities[1].name_key == "history.polity.qing.name");

    REQUIRE(layer.province_polity.size() == keys.size() + 1);
    CHECK(layer.province_polity[0] == 0);  // water
    CHECK(layer.province_polity[1] == 3);  // ru-moskva: seed prefix of russia
    CHECK(layer.province_polity[2] == 3);  // russia-3: a piece of the russia zone
    CHECK(layer.province_polity[3] == 1);
    CHECK(layer.province_polity[4] == 2);
    CHECK(layer.province_polity[5] == 2);  // qing-north-2: the longer zone key wins
    CHECK(layer.province_polity[6] == 0);  // outside all zones
    CHECK(layer.province_polity[7] == 0);  // not <zone>-<digits>
    CHECK(layer.province_polity[8] == 0);  // "rusalka" is not the prefix "ru-"
    CHECK(layer.matched_provinces == 5);

    // Neighbours are a background: no hover, selection or inspector.
    CHECK(layer.interactive(1));
    CHECK(layer.interactive(2));
    CHECK_FALSE(layer.interactive(0));
    CHECK_FALSE(layer.interactive(3));
    CHECK_FALSE(layer.interactive(5));
    CHECK_FALSE(layer.interactive(6));
    CHECK_FALSE(layer.interactive(100));
    CHECK(layer.polity_of(4)->id == "qing");
    CHECK(layer.polity_of(6) == nullptr);

    // Backdrop: 0 for the game's provinces, the polity colour (RGBA8, red lowest) with its number as alpha.
    const std::vector<std::uint32_t> backdrop = content::backdrop_colors(layer);
    REQUIRE(backdrop.size() == keys.size() + 1);
    CHECK(backdrop[0] == 0U);
    CHECK(backdrop[1] == 0U);
    CHECK(backdrop[2] == 0U);
    CHECK(backdrop[3] == 0x01a8724aU);  // sweden #4a72a8, polity 1
    CHECK(backdrop[4] == 0x025ab8d4U);  // qing #d4b85a, polity 2
    CHECK(backdrop[5] == backdrop[4]);
    CHECK((backdrop[6] >> 24U) == 255U);  // land without a polity
}

TEST_CASE("polity layer: a map without zones keeps every province interactive") {
    const std::vector<std::string> keys = {"p0001", "p0002"};
    auto r = content::build_polity_layer(test_atlas(), test_recipe(), keys);
    REQUIRE(r.has_value());
    CHECK_FALSE(r.value().active());
    CHECK(r.value().interactive(1));
    CHECK(r.value().interactive(2));
    CHECK_FALSE(r.value().interactive(0));
    CHECK(content::backdrop_colors(r.value()).empty());
}

TEST_CASE("polity layer: a zone whose polity is not in the atlas is an error") {
    auto recipe =
        content::parse_zone_recipe(R"({"format": "patriarch-history-zones-recipe", "format_version": 1,
        "zones": [{"key": "atlantis", "polity": "atlantis", "color": "#000000"}]})");
    REQUIRE(recipe.has_value());
    auto r =
        content::build_polity_layer(test_atlas(), recipe.value(), std::vector<std::string>{"atlantis-1"});
    REQUIRE_FALSE(r.has_value());
    CHECK(r.error().code == content::kUnknownPolity);
}

TEST_CASE("polity layer: the shipped recipe of 1703 matches the shipped polities") {
    const std::filesystem::path data = PATRIARCH_DATA_DIR;
    const DirectorySource history{(data / "history").string()};
    auto atlas = content::load_history_content(history);
    INFO((atlas.has_value() ? std::string() : content::format_errors(atlas.error())));
    REQUIRE(atlas.has_value());
    auto recipe = content::read_zone_recipe(data / "history" / "1703" / "zones.json");
    REQUIRE(recipe.has_value());
    const std::vector<std::string> keys = {"ru-moskva", "sweden-1", "poland-lithuania-4", "crimea-1"};
    auto r = content::build_polity_layer(atlas.value(), recipe.value(), keys);
    REQUIRE(r.has_value());
    const content::PolityLayer& layer = r.value();
    CHECK(layer.matched_provinces == keys.size());
    CHECK(layer.interactive(1));
    for (std::uint32_t id = 2; id <= keys.size(); ++id) {
        CHECK_FALSE(layer.interactive(id));
    }
    CHECK(layer.polity_of(3)->id == "poland_lithuania");
    // Exactly one playable polity on the map: Russia (decision #815 C: no separate Hetmanate).
    std::size_t playable = 0;
    for (const content::MapPolity& p : layer.polities) {
        playable += p.role == HistPolityRole::Playable ? 1U : 0U;
    }
    CHECK(playable == 1);
}
