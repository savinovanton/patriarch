#pragma once

#include "pat/data/schema.hpp"

#include <array>
#include <string_view>

// Schemas of the historical metadata of the start date (Geo-7, docs/dev/history-1703.md): sources,
// polities, administrative units and borders of 1703 with their period, source and confidence. They
// describe data/history/<year>/*.pd and are registered by content_schemas(); turning the objects into
// pat::content::HistoryAtlas and checking them is the job of src/content/history_content.cpp.
//
// The geometry is not here: polygons and province seats feed `mapgen --zones` (tools/geo/history.py);
// these objects only refer to map province keys and to zone keys of the recipe. They are outside the
// simulation compatibility hash (intern_last, excluded by the M1 loader).

namespace pat::data {

inline constexpr std::string_view kHistSourceKind = "hist_source";
inline constexpr std::string_view kHistPolityKind = "hist_polity";
inline constexpr std::string_view kHistUnitKind = "hist_unit";
inline constexpr std::string_view kHistBorderKind = "hist_border";
inline constexpr std::array<std::string_view, 4> kHistoryKinds{
    kHistSourceKind, kHistPolityKind, kHistUnitKind, kHistBorderKind};

/// Confidence of a fact or an outline, in the order of the enum (ADR-0004 section 1).
inline constexpr std::array<std::string_view, 3> kHistConfidence{
    "documented", "reconstructed", "approximate"};
/// Kinds of a source.
inline constexpr std::array<std::string_view, 7> kHistSourceKinds{
    "dataset", "map", "monograph", "treaty", "chronicle", "encyclopedia", "own"};
/// Role of a polity on the map of the start date.
inline constexpr std::array<std::string_view, 3> kHistPolityRoles{"playable", "autonomous", "background"};
/// Levels of an administrative unit.
inline constexpr std::array<std::string_view, 6> kHistUnitLevels{
    "razryad", "land", "uezd", "polk", "sotnya", "voivodeship"};

/// Registers the four kinds in `set`.
void add_history_schemas(SchemaSet& set);

}  // namespace pat::data
