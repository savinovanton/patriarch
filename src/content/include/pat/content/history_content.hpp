#pragma once

#include "pat/core/result.hpp"
#include "pat/data/content_loader.hpp"
#include "pat/data/content_registry.hpp"
#include "pat/data/content_source.hpp"
#include "pat/data/schema.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Historical metadata of the start date (Geo-7, docs/dev/history-1703.md): turns the hist_* objects of
// data/history/<year>/*.pd into a checked HistoryAtlas. Every fact carries its period, sources and
// confidence; disputed facts are flagged for the owner. Units refer to map province keys (decision
// #201), never to pixels: missing_province_keys() checks them against the keys of a provinces.pmd.
//
// Presentation and map data only: nothing here reaches the simulation (the kinds are excluded from the
// M1 compatibility hash). Every problem is a pat::data::LoadError with `[root] file:line:column`.

namespace pat::content {

enum class HistConfidence : std::uint8_t { Documented, Reconstructed, Approximate };
enum class HistSourceKind : std::uint8_t { Dataset, Map, Monograph, Treaty, Chronicle, Encyclopedia, Own };
enum class HistPolityRole : std::uint8_t { Playable, Autonomous, Background };
enum class HistUnitLevel : std::uint8_t { Razryad, Land, Uezd, Polk, Sotnya, Voivodeship };

struct HistPeriod {
    data::DateValue from;
    std::optional<data::DateValue> to;  ///< Absent: still valid after the start date.

    /// True when `date` lies in [from, to].
    [[nodiscard]] bool contains(const data::DateValue& date) const;
};

/// Period, sources and confidence shared by polities, units and borders.
struct HistFact {
    HistPeriod period;
    std::vector<std::string> sources;  ///< hist_source ids, at least one.
    HistConfidence confidence = HistConfidence::Approximate;
    bool disputed = false;
    std::string note;
};

struct HistSource {
    std::string id;
    HistSourceKind kind = HistSourceKind::Own;
    std::string title;
    std::string edition;
    std::string url;
    std::string manifest;  ///< Id in data-sources/geodata.manifest.json, empty when none.
    std::string note;
};

struct HistPolity {
    std::string id;
    std::string name_key;
    HistPolityRole role = HistPolityRole::Background;
    std::string overlord;  ///< hist_polity id, empty when sovereign.
    std::string zone;      ///< Zone key of the recipe (data/history/<year>/zones.json), empty when none.
    HistFact fact;
};

struct HistUnit {
    std::string id;
    std::string name_key;
    HistUnitLevel level = HistUnitLevel::Uezd;
    std::string polity;
    std::string parent;  ///< hist_unit id, empty when none.
    std::string seat;    ///< Province key of the seat, empty when unknown.
    std::vector<std::string> provinces;
    HistFact fact;
};

struct HistBorder {
    std::string id;
    std::array<std::string, 2> between;
    std::string by;  ///< hist_source id of the treaty, empty when none.
    HistFact fact;
};

/// All historical objects, each list sorted by id.
struct HistoryAtlas {
    std::vector<HistSource> sources;
    std::vector<HistPolity> polities;
    std::vector<HistUnit> units;
    std::vector<HistBorder> borders;
    std::uint64_t content_hash = 0;  ///< ContentRegistry::content_hash() of the loaded content.

    [[nodiscard]] const HistPolity* polity(std::string_view id) const;
    [[nodiscard]] const HistUnit* unit(std::string_view id) const;
    /// Polities, units and borders flagged `disputed` (ids, sorted): the list the owner reviews.
    [[nodiscard]] std::vector<std::string> disputed() const;
};

using HistoryAtlasResult = core::Result<HistoryAtlas, std::vector<data::LoadError>>;

/// Builds and checks the atlas from an already loaded registry (a load without errors):
///  - a period ends no earlier than it starts; every fact has a source, and a `documented` one has a
///    source that is not `own`;
///  - an `autonomous` polity has an overlord; overlords form no cycle; zone keys are `[a-z0-9-]{1,24}`;
///  - a unit's parent belongs to the same polity and is of a higher level (razryad/land > uezd/polk/
///    voivodeship > sotnya); province keys are `[a-z0-9-]{1,32}`, unique within a unit, not shared by two
///    units of one level; the seat is one of the provinces when both are given;
///  - a border is between two different polities.
[[nodiscard]] HistoryAtlasResult build_history(const data::ContentRegistry& registry);

/// Loads `roots` with content_schemas() and builds the atlas.
[[nodiscard]] HistoryAtlasResult load_history_content(std::span<const data::ContentSource* const> roots);
[[nodiscard]] HistoryAtlasResult load_history_content(const data::ContentSource& root);

/// Province keys used by units (provinces and seats) that are not in `map_keys`, sorted and unique.
[[nodiscard]] std::vector<std::string> missing_province_keys(const HistoryAtlas& atlas,
                                                             std::span<const std::string> map_keys);

}  // namespace pat::content
