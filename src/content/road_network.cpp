#include "pat/content/road_network.hpp"

#include "pat/content/settlement_sites.hpp"
#include "pat/mapdata/province_layer.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace pat::content {

core::Result<std::vector<mapdata::RoadConnection>>
build_road_connections(const mapdata::MapData& map,
                       std::span<const std::string> keys,
                       std::span<const mapdata::SettlementSite> sites,
                       const ProvinceGraphContent* graph) {
    using Connections = core::Result<std::vector<mapdata::RoadConnection>>;
    if ((!keys.empty() && keys.size() != map.province_list.size()) ||
        (graph && graph->keys.size() != graph->graph.node_count())) {
        return Connections::err({1, "Road province keys do not match the map or graph"});
    }
    std::vector<const mapdata::SettlementSite*> selected(map.province_list.size() + 1, nullptr);
    for (const auto& site : sites) {
        if (site.province == 0 || site.province >= selected.size() ||
            site.rank >= mapdata::SettlementRank::Count || !std::isfinite(site.x) || !std::isfinite(site.y) ||
            site.x < 0 || site.y < 0 || site.x >= static_cast<float>(map.width) ||
            site.y >= static_cast<float>(map.height)) {
            continue;
        }
        auto& current = selected[site.province];
        if (!current || site.rank > current->rank ||
            (site.rank == current->rank && std::tie(site.y, site.x) < std::tie(current->y, current->x))) {
            current = &site;
        }
    }
    std::map<std::pair<std::uint16_t, std::uint16_t>, mapdata::RoadKind> pairs;
    const auto add = [&](std::uint16_t a, std::uint16_t b, mapdata::RoadKind kind) {
        if (a == b || a == 0 || b == 0 || a >= selected.size() || b >= selected.size() || !selected[a] ||
            !selected[b]) {
            return;
        }
        const auto pair = std::minmax(a, b);
        const auto [it, inserted] = pairs.emplace(std::make_pair(pair.first, pair.second), kind);
        if (!inserted && kind == mapdata::RoadKind::Tract) {
            it->second = kind;
        }
    };
    for (const auto& province : map.province_list) {
        for (const auto& neighbor : province.neighbors) {
            add(province.id, neighbor.neighbor, mapdata::RoadKind::Trail);
        }
    }
    if (graph) {
        std::map<std::string, std::uint16_t, std::less<>> ids;
        for (const auto& province : map.province_list) {
            const auto key = keys.empty() ? mapdata::pmd1_province_key(province.id)
                                          : mapdata::province_content_id(keys[province.id - 1]);
            if (!key.empty() && !ids.emplace(key, province.id).second) {
                return Connections::err({1, "Duplicate map province key for road graph binding"});
            }
        }
        for (const auto& edge : graph->graph.edges()) {
            if (edge.road != sim::army::Road::Tract) {
                continue;
            }
            const auto a = ids.find(graph->keys[edge.a]);
            const auto b = ids.find(graph->keys[edge.b]);
            if (a != ids.end() && b != ids.end()) {
                add(a->second, b->second, mapdata::RoadKind::Tract);
            }
        }
    }
    std::vector<mapdata::RoadConnection> out;
    for (const auto& [pair, kind] : pairs) {
        const auto pixel = [&](std::uint16_t id) {
            return mapdata::PixelPoint{static_cast<std::uint32_t>(selected[id]->x),
                                       static_cast<std::uint32_t>(selected[id]->y)};
        };
        out.push_back({pair.first, pair.second, pixel(pair.first), pixel(pair.second), kind});
    }
    return Connections::ok(std::move(out));
}

core::Result<mapdata::RoadNetwork> build_render_roads(const mapdata::MapData& map,
                                                      std::span<const std::string> keys,
                                                      std::span<const mapdata::SettlementSite> sites,
                                                      const ProvinceGraphContent* graph,
                                                      const mapdata::RoadBuildParams& params,
                                                      std::span<const std::uint8_t> river_ranks) {
    auto connections = build_road_connections(map, keys, sites, graph);
    if (!connections) {
        return core::Result<mapdata::RoadNetwork>::err(connections.error());
    }
    // Historical seats often sit on the cartographic centreline of a major river. A render road
    // starts at its own bank, never with an emitted segment across the forbidden channel. Reuse an
    // anchor per province so all connections to that settlement meet at the same place.
    if (!river_ranks.empty() && river_ranks.size() == map.pixel_count() &&
        map.provinces.size() == map.pixel_count() && map.heights.size() == map.pixel_count() &&
        (map.water_body.empty() || map.water_body.size() == map.pixel_count())) {
        std::map<std::uint16_t, mapdata::PixelPoint> anchors;
        const auto bank = [&](std::uint16_t id, mapdata::PixelPoint point) {
            const auto [it, inserted] = anchors.emplace(id, point);
            if (inserted && map.is_land(map.index(point.x, point.y)) &&
                !mapdata::road_pixel_passable(map, point, params.max_ford_class, river_ranks)) {
                if (const auto nearest = mapdata::nearest_province_pixel(
                        map, id, point.x, point.y, kSeatSnapRadius, [&](mapdata::PixelPoint p) {
                            return mapdata::road_pixel_passable(map, p, params.max_ford_class, river_ranks);
                        })) {
                    it->second = *nearest;
                }
            }
            return it->second;
        };
        for (auto& connection : connections.value()) {
            connection.start = bank(connection.a, connection.start);
            connection.end = bank(connection.b, connection.end);
        }
    }
    return mapdata::build_road_network(map, connections.value(), params, river_ranks);
}

}  // namespace pat::content
