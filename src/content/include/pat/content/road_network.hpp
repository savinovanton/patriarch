#pragma once

#include "pat/content/graph_content.hpp"
#include "pat/mapdata/roads.hpp"

namespace pat::content {

/// Tracts from the keyed province graph, plus trails between neighbouring map provinces with sites
/// of rank Village or higher. One undirected connection per province pair; tract wins. Site selection
/// is independent of input order (highest rank, then raster order); missing sites/graph keys are skipped.
/// keys[id - 1] is the original PMD2 key (normalized with province_content_id for graph binding);
/// empty uses PMD1's existing generated keys.
[[nodiscard]] core::Result<std::vector<mapdata::RoadConnection>>
build_road_connections(const mapdata::MapData& map,
                       std::span<const std::string> keys,
                       std::span<const mapdata::SettlementSite> sites,
                       const ProvinceGraphContent* graph = nullptr);

/// Ordinary load-time entry point; all data is derived and returned to the caller for T03 drawing.
/// A seat on a wide RIVR channel uses the nearest legal bank in its own province within kSeatSnapRadius
/// (same anchor for all its roads); no segment from the seat across that channel is emitted.
[[nodiscard]] core::Result<mapdata::RoadNetwork>
build_render_roads(const mapdata::MapData& map,
                   std::span<const std::string> keys,
                   std::span<const mapdata::SettlementSite> sites,
                   const ProvinceGraphContent* graph = nullptr,
                   const mapdata::RoadBuildParams& params = {},
                   std::span<const std::uint8_t> river_ranks = {});

}  // namespace pat::content
