#include "pat/mapdata/graph_export.hpp"

#include "pat/core/assert.hpp"
#include "pat/core/detail/wide_math.hpp"

#include <algorithm>
#include <format>
#include <limits>

namespace pat::mapdata {

namespace {

/// Whole km of a pixel coordinate, rounded half up.
std::int32_t to_km(std::uint32_t pixel, std::uint32_t metres_per_px) {
    const std::uint64_t metres = static_cast<std::uint64_t>(pixel) * metres_per_px;
    return static_cast<std::int32_t>((metres + 500) / 1000);
}

std::int32_t ceil_distance(std::int64_t dx, std::int64_t dy) {
    const auto sum = static_cast<std::uint64_t>(dx * dx) + static_cast<std::uint64_t>(dy * dy);
    std::uint64_t root = core::detail::isqrt_u128(core::detail::U128{0, sum});
    if (root * root < sum) {
        ++root;
    }
    return static_cast<std::int32_t>(root);
}

}  // namespace

std::string pmd1_province_key(std::uint16_t id) {
    return std::format("p{:04}", id);
}

namespace {

std::int32_t edge_length(const GraphExportNode& a, const GraphExportNode& b) {
    return std::max(kMinGraphEdgeKm,
                    ceil_distance(std::int64_t{a.x_km} - b.x_km, std::int64_t{a.y_km} - b.y_km));
}

/// Joins every connected component to the one of node 0 by the shortest straight edge between them
/// (ties: the lower node pair), smallest components first in node order, until the graph is connected.
void bridge_components(GraphExport& graph) {
    const std::size_t n = graph.nodes.size();
    while (n > 1) {
        std::vector<std::vector<std::uint16_t>> adjacent(n);
        for (const GraphExportEdge& e : graph.edges) {
            adjacent[e.a].push_back(e.b);
            adjacent[e.b].push_back(e.a);
        }
        std::vector<bool> main(n, false);
        std::vector<std::uint16_t> stack{0};
        main[0] = true;
        while (!stack.empty()) {
            const std::uint16_t v = stack.back();
            stack.pop_back();
            for (const std::uint16_t w : adjacent[v]) {
                if (!main[w]) {
                    main[w] = true;
                    stack.push_back(w);
                }
            }
        }
        // The first node outside the main component, and its component.
        std::size_t first = 0;
        while (first < n && main[first]) {
            ++first;
        }
        if (first == n) {
            return;
        }
        std::vector<bool> part(n, false);
        stack.assign(1, static_cast<std::uint16_t>(first));
        part[first] = true;
        while (!stack.empty()) {
            const std::uint16_t v = stack.back();
            stack.pop_back();
            for (const std::uint16_t w : adjacent[v]) {
                if (!part[w]) {
                    part[w] = true;
                    stack.push_back(w);
                }
            }
        }
        GraphExportEdge best{0, 0, std::numeric_limits<std::int32_t>::max()};
        for (std::size_t i = 0; i < n; ++i) {
            if (!part[i]) {
                continue;
            }
            for (std::size_t j = 0; j < n; ++j) {
                if (!main[j]) {
                    continue;
                }
                const std::int32_t length = edge_length(graph.nodes[i], graph.nodes[j]);
                const auto a = static_cast<std::uint16_t>(std::min(i, j));
                const auto b = static_cast<std::uint16_t>(std::max(i, j));
                if (length < best.length_km ||
                    (length == best.length_km && (a < best.a || (a == best.a && b < best.b)))) {
                    best = {a, b, length};
                }
            }
        }
        graph.edges.push_back(best);
    }
}

GraphExport export_graph_impl(const MapData& map,
                              std::uint32_t metres_per_px,
                              std::span<const std::string> keys,
                              bool bridge) {
    PAT_ASSERT(keys.size() == map.province_list.size(), "export_province_graph: one key per province");
    GraphExport out;
    // node[i] of province i (in province id order), or kNone for a province left out.
    constexpr std::uint16_t kNone = 0xFFFF;
    std::vector<std::uint16_t> node(map.province_list.size(), kNone);
    out.nodes.reserve(map.province_list.size());
    for (std::size_t i = 0; i < map.province_list.size(); ++i) {
        if (keys[i].empty()) {
            continue;
        }
        const Province& p = map.province_list[i];
        node[i] = static_cast<std::uint16_t>(out.nodes.size());
        out.nodes.push_back(
            {keys[i], to_km(p.centroid_x, metres_per_px), to_km(p.centroid_y, metres_per_px)});
    }
    for (std::size_t i = 0; i < map.province_list.size(); ++i) {
        if (node[i] == kNone) {
            continue;
        }
        for (const Border& border : map.province_list[i].neighbors) {
            if (border.neighbor == 0 || border.neighbor > map.province_list.size()) {
                continue;
            }
            const std::uint16_t a = node[i];
            const std::uint16_t b = node[border.neighbor - 1U];
            if (b == kNone || b <= a) {
                continue;  // each undirected edge once, from its lower end
            }
            out.edges.push_back({a, b, edge_length(out.nodes[a], out.nodes[b])});
        }
    }
    if (bridge) {
        bridge_components(out);
    }
    std::sort(out.edges.begin(), out.edges.end(), [](const GraphExportEdge& l, const GraphExportEdge& r) {
        return l.a != r.a ? l.a < r.a : l.b < r.b;
    });
    return out;
}

}  // namespace

GraphExport export_province_graph(const MapData& map, std::uint32_t metres_per_px) {
    std::vector<std::string> keys;
    keys.reserve(map.province_list.size());
    for (const Province& p : map.province_list) {
        keys.push_back(pmd1_province_key(p.id));
    }
    return export_graph_impl(map, metres_per_px, keys, false);
}

GraphExport
export_province_graph(const MapData& map, std::uint32_t metres_per_px, std::span<const std::string> keys) {
    return export_graph_impl(map, metres_per_px, keys, true);
}

std::string
format_graph_pd(const GraphExport& graph, std::string_view graph_id, std::uint32_t metres_per_px) {
    std::string text;
    text += "format_version = 1\n\n";
    text += "# Province graph for the simulation (E16-T04, docs/dev/army-model.md section 5).\n";
    text += "# Generated from the map; edit by hand only `road` of an edge (road = tract). Regenerate:\n";
    text += std::format("#   mapgen (--out MAP.pmd ... | --info MAP.pmd) --export-graph graph.pd "
                        "--metres-per-px {} --graph-id {}\n",
                        metres_per_px,
                        graph_id);
    text += "# A test compares nodes, edges and lengths with the map; roads are not compared.\n\n";
    text += std::format("province_graph \"{}\" {{\n", graph_id);
    for (const GraphExportNode& node : graph.nodes) {
        text += std::format("    node \"{}\" {{ x_km = {} y_km = {} }}\n", node.key, node.x_km, node.y_km);
    }
    for (const GraphExportEdge& edge : graph.edges) {
        text += std::format("    edge {{ from = province:{} to = province:{} length_km = {} }}\n",
                            graph.nodes[edge.a].key,
                            graph.nodes[edge.b].key,
                            edge.length_km);
    }
    text += "}\n";
    return text;
}

}  // namespace pat::mapdata
