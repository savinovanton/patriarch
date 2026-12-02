#pragma once

#include "pat/content/history_content.hpp"
#include "pat/core/result.hpp"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Polities of the start date on the map (E5-A15, ADR-0004 section 4): which state every province of a
// zoned map (mapgen --import --zones, docs/dev/history-1703.md section 6) belongs to. The zone recipe
// data/history/<year>/zones.json names the polity and colour of each zone; the province keys of the
// map tell the zone (`<seed_prefix>-...` for provinces grown from towns, `<zone>-<n>` for the rest,
// `unclaimed-<n>` outside all zones). Only the provinces of a `playable` polity are part of the game in
// M1; the neighbours are a background without interaction (no hover, selection or inspector).
//
// Presentation only: nothing here reaches the simulation.

namespace pat::content {

inline constexpr int kBadZoneRecipe = 1;     ///< zones.json is not a valid recipe.
inline constexpr int kUnknownPolity = 2;     ///< The recipe names a polity that is not in the atlas.
inline constexpr int kRecipeReadFailed = 3;  ///< zones.json cannot be read.

/// One zone of the recipe (only the fields the map needs).
struct ZoneRecipeEntry {
    std::string key;          ///< Zone key, [a-z0-9-].
    std::string polity;       ///< hist_polity id.
    std::string seed_prefix;  ///< Prefix of the province keys grown from towns; empty without towns.
    std::uint32_t color_rgb = 0;
};

struct ZoneRecipe {
    std::vector<ZoneRecipeEntry> zones;  ///< In recipe order.
};

/// Parses a `patriarch-history-zones-recipe` v1 document.
[[nodiscard]] core::Result<ZoneRecipe, core::Error> parse_zone_recipe(std::string_view json);
[[nodiscard]] core::Result<ZoneRecipe, core::Error> read_zone_recipe(const std::filesystem::path& file);

/// A polity that owns land on the map.
struct MapPolity {
    std::string id;  ///< hist_polity id.
    std::string name_key;
    HistPolityRole role = HistPolityRole::Background;
    std::uint32_t color_rgb = 0;  ///< 0xRRGGBB of the recipe.
};

struct PolityLayer {
    /// Polities in recipe order (each once, even when several zones share it).
    std::vector<MapPolity> polities;
    /// Indexed by province id (0 = water): 1-based index into `polities`, 0 = land outside all zones
    /// (or a key that names no zone).
    std::vector<std::uint16_t> province_polity;
    std::size_t matched_provinces = 0;  ///< Provinces whose key names a zone of the recipe.

    /// The map has zones (otherwise it is a generated or pre-Geo-7 map and the layer is not used).
    [[nodiscard]] bool active() const noexcept { return matched_provinces > 0; }
    /// The polity of a province, or nullptr (water, out of range, outside all zones).
    [[nodiscard]] const MapPolity* polity_of(std::uint32_t province) const noexcept;
    /// True when the player can hover, select and inspect the province: it belongs to a playable
    /// polity, or the layer is not active (every province of a map without zones is interactive).
    [[nodiscard]] bool interactive(std::uint32_t province) const noexcept;
};

/// Assigns the provinces (`keys[i]` is the key of province i + 1, as in PTBL) to the polities of the
/// recipe. A province key belongs to the zone whose seed prefix it starts with (`ru-moskva`), or to the
/// zone it is `<zone>-<n>` of; when several match, the longest zone key wins. Errors: a zone of the
/// recipe whose polity is not in `atlas`.
[[nodiscard]] core::Result<PolityLayer, core::Error>
build_polity_layer(const HistoryAtlas& atlas, const ZoneRecipe& recipe, std::span<const std::string> keys);

/// Province colours for the background of the map view (IMapView::set_backdrop): RGBA8 indexed by
/// province id (red in the lowest byte). Interactive provinces are 0 (no backdrop); a background
/// province has its polity's colour with alpha = the polity's 1-based index, so the renderer draws one
/// area per polity; land outside all zones is a neutral grey with alpha 255. Empty when the layer is
/// not active.
[[nodiscard]] std::vector<std::uint32_t> backdrop_colors(const PolityLayer& layer);

}  // namespace pat::content
