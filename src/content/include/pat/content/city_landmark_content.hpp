#pragma once

#include "pat/content/settlement_sites.hpp"
#include "pat/data/content_loader.hpp"
#include "pat/mapdata/city_landmarks.hpp"

#include <optional>

namespace pat::content {

struct LandmarkDefinition {
    std::string key;
    std::optional<mapdata::LonLat> location;
    std::int32_t visible_from = mapdata::kLandmarkAlwaysVisible;
    mapdata::LandmarkPlan plan;
};

using LandmarkDefinitionsResult = core::Result<std::vector<LandmarkDefinition>, std::vector<data::LoadError>>;

/// Presentation data is loaded independently of the ordinary content registry and its hashes.
[[nodiscard]] LandmarkDefinitionsResult load_city_landmarks(const data::ContentSource& root);
/// With check_seat_keys, validate seat references against the effective 1703 GeoJSON if supplied.
[[nodiscard]] LandmarkDefinitionsResult load_city_landmarks(std::span<const data::ContentSource* const> roots,
                                                            bool check_seat_keys = false);

/// Match the authored keys to seats already placed on this map. Dedicated landmarks are projected
/// separately. No historical landmarks are placed when the map has no historical seat data.
[[nodiscard]] std::vector<mapdata::CityLandmark>
bind_city_landmarks(std::vector<LandmarkDefinition> definitions,
                    const mapdata::MapData& map,
                    const SettlementInputs& inputs,
                    std::span<const mapdata::SettlementSite> settlements);

}  // namespace pat::content
