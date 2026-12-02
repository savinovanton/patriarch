// Historical metadata of the start date (Geo-7): hist_* kinds -> HistoryAtlas, checks and the shipped
// data/history/1703.

#include "pat/content/history_content.hpp"
#include "pat/content/load_errors.hpp"
#include "pat/data/content_schemas.hpp"
#include "pat/data/content_source.hpp"
#include "pat/data/history_schemas.hpp"
#include "pat/loc/localizer.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

using namespace pat;
using pat::content::HistConfidence;
using pat::content::HistoryAtlasResult;
using pat::content::HistPolityRole;
using pat::content::HistUnitLevel;
using pat::data::DirectorySource;
using pat::data::MemorySource;

namespace {

constexpr std::string_view kSources = R"PD(
hist_source "treaty" { kind = treaty title = "A treaty" }
hist_source "own" { kind = own title = "Own sketch" }
)PD";

HistoryAtlasResult load_text(const std::string& text) {
    MemorySource source("history");
    source.add("history/test.pd", "format_version = 1\n" + std::string(kSources) + text);
    return content::load_history_content(source);
}

std::string errors_of(const HistoryAtlasResult& r) {
    return r.has_value() ? std::string() : content::format_errors(r.error());
}

bool fails_with(const HistoryAtlasResult& r, std::string_view text) {
    return !r.has_value() && errors_of(r).find(text) != std::string::npos;
}

}  // namespace

TEST_CASE("history content: the kinds are registered and outside the simulation") {
    const data::SchemaSet schemas = data::content_schemas();
    for (const std::string_view kind : data::kHistoryKinds) {
        const data::ObjectSchema* schema = schemas.find(kind);
        REQUIRE(schema != nullptr);
        CHECK(schema->interned_last());
        CHECK(schema->find_field("note") >= 0);
    }
}

TEST_CASE("history content: a polity, a unit and a border are read with their facts") {
    const auto r = load_text(R"PD(
hist_polity "realm" { name_key = "k.realm" role = playable zone = "realm"
    period = { from = 1547.01.16 to = 1721.10.22 } sources = [ treaty ] confidence = documented }
hist_polity "vassal" { name_key = "k.vassal" role = autonomous overlord = realm
    period = { from = 1667.01.30 } sources = [ own ] confidence = approximate disputed = yes note = "check" }
hist_unit "land" { name_key = "k.land" level = land polity = realm
    period = { from = 1703.01.01 } sources = [ own ] confidence = reconstructed }
hist_unit "uezd" { name_key = "k.uezd" level = uezd polity = realm parent = land seat = "ru-a"
    provinces = [ "ru-a", "ru-b" ] period = { from = 1600.01.01 to = 1708.12.18 } sources = [ treaty, own ]
    confidence = documented }
hist_border "edge" { between = [ realm, vassal ] by = treaty
    period = { from = 1686.04.26 } sources = [ treaty ] confidence = documented disputed = yes }
)PD");
    INFO(errors_of(r));
    REQUIRE(r.has_value());
    const content::HistoryAtlas& a = r.value();
    REQUIRE(a.polities.size() == 2);
    const content::HistPolity* vassal = a.polity("vassal");
    REQUIRE(vassal != nullptr);
    CHECK(vassal->role == HistPolityRole::Autonomous);
    CHECK(vassal->overlord == "realm");
    CHECK(vassal->fact.disputed);
    CHECK_FALSE(vassal->fact.period.to.has_value());
    const content::HistUnit* uezd = a.unit("uezd");
    REQUIRE(uezd != nullptr);
    CHECK(uezd->level == HistUnitLevel::Uezd);
    CHECK(uezd->fact.confidence == HistConfidence::Documented);
    CHECK(uezd->provinces == std::vector<std::string>{"ru-a", "ru-b"});
    CHECK(uezd->fact.period.contains({1703, 1, 1}));
    CHECK_FALSE(uezd->fact.period.contains({1709, 1, 1}));
    CHECK(a.disputed() == std::vector<std::string>{"edge", "vassal"});

    const std::vector<std::string> map_keys{"ru-a", "sweden-1"};
    CHECK(content::missing_province_keys(a, map_keys) == std::vector<std::string>{"ru-b"});
}

TEST_CASE("history content: broken facts are errors with positions") {
    const std::string realm = R"PD(
hist_polity "realm" { name_key = "k" role = playable period = { from = 1600.01.01 } sources = [ treaty ]
    confidence = documented }
)PD";
    CHECK(fails_with(load_text(realm + R"PD(
hist_polity "p" { name_key = "k" role = background period = { from = 1703.01.01 to = 1700.01.01 }
    sources = [ treaty ] confidence = approximate })PD"),
                     "ends before it starts"));
    CHECK(fails_with(load_text(realm + R"PD(
hist_polity "p" { name_key = "k" role = background period = { from = 1703.01.01 } sources = [ ]
    confidence = approximate })PD"),
                     "needs a source"));
    CHECK(fails_with(load_text(realm + R"PD(
hist_polity "p" { name_key = "k" role = background period = { from = 1703.01.01 } sources = [ own ]
    confidence = documented })PD"),
                     "cites only own"));
    CHECK(fails_with(load_text(realm + R"PD(
hist_polity "p" { name_key = "k" role = autonomous period = { from = 1703.01.01 } sources = [ own ]
    confidence = approximate })PD"),
                     "needs an overlord"));
    CHECK(fails_with(load_text(realm + R"PD(
hist_polity "a" { name_key = "k" role = autonomous overlord = b period = { from = 1703.01.01 }
    sources = [ own ] confidence = approximate }
hist_polity "b" { name_key = "k" role = autonomous overlord = a period = { from = 1703.01.01 }
    sources = [ own ] confidence = approximate })PD"),
                     "cycle"));
    CHECK(fails_with(load_text(realm + R"PD(
hist_unit "u" { name_key = "k" level = uezd polity = realm provinces = [ "ru-a", "Bad_Key" ]
    period = { from = 1703.01.01 } sources = [ own ] confidence = approximate })PD"),
                     "must match"));
    CHECK(fails_with(load_text(realm + R"PD(
hist_unit "u" { name_key = "k" level = uezd polity = realm seat = "ru-c" provinces = [ "ru-a" ]
    period = { from = 1703.01.01 } sources = [ own ] confidence = approximate })PD"),
                     "not one of the provinces"));
    CHECK(fails_with(load_text(realm + R"PD(
hist_unit "u" { name_key = "k" level = uezd polity = realm provinces = [ "ru-a" ]
    period = { from = 1703.01.01 } sources = [ own ] confidence = approximate }
hist_unit "v" { name_key = "k" level = uezd polity = realm provinces = [ "ru-a" ]
    period = { from = 1703.01.01 } sources = [ own ] confidence = approximate })PD"),
                     "in both"));
    CHECK(fails_with(load_text(realm + R"PD(
hist_unit "top" { name_key = "k" level = sotnya polity = realm
    period = { from = 1703.01.01 } sources = [ own ] confidence = approximate }
hist_unit "u" { name_key = "k" level = uezd polity = realm parent = top
    period = { from = 1703.01.01 } sources = [ own ] confidence = approximate })PD"),
                     "not of a higher level"));
    CHECK(fails_with(load_text(realm + R"PD(
hist_border "b" { between = [ realm, realm ] period = { from = 1703.01.01 } sources = [ own ]
    confidence = approximate })PD"),
                     "two different polities"));
}

TEST_CASE("history content: the shipped data of 1703 loads and its names exist") {
    const DirectorySource dir{std::string(PATRIARCH_DATA_DIR)};
    const auto r = content::load_history_content(dir);
    INFO(errors_of(r));
    REQUIRE(r.has_value());
    const content::HistoryAtlas& a = r.value();
    const content::HistPolity* russia = a.polity("russia");
    REQUIRE(russia != nullptr);
    CHECK(russia->role == HistPolityRole::Playable);
    CHECK(russia->zone == "russia");
    // Owner decision #815 C: the Left-bank Hetmanate, Sloboda Ukraine and Zaporozhye are ordinary
    // provinces of Russia (no polity of their own, no 'Ukraine' state in 1703); polks stay units.
    CHECK(a.polity("hetmanate") == nullptr);
    CHECK(a.polity("zaporozhian_host") == nullptr);
    CHECK(std::ranges::count(a.units, std::string("left_bank"), &content::HistUnit::parent) == 10);
    for (const content::HistUnit& u : a.units) {
        CHECK(u.polity == "russia");
    }
    CHECK_FALSE(a.disputed().empty());

    loc::LocLoadResult loaded = loc::load_localization(dir);
    REQUIRE(loaded.ok());
    for (const content::HistPolity& p : a.polities) {
        INFO(p.name_key);
        CHECK(loaded.localizer.contains("ru", p.name_key));
    }
    for (const content::HistUnit& u : a.units) {
        INFO(u.name_key);
        CHECK(loaded.localizer.contains("ru", u.name_key));
    }
}
