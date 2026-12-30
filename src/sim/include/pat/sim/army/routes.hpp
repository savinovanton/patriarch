#pragma once

#include "pat/sim/army/path_finder.hpp"
#include "pat/sim/army/tables.hpp"

#include <memory>
#include <span>
#include <vector>

namespace pat::sim {
class World;

namespace army {

/// Immutable graph, movement costs and definition-based binding to a scenario's province ids.
/// Copies retain ownership of the graph referenced by PathNetwork. Passage uses the current World;
/// ownership changes never leave a cached route or permission behind.
class Routes {
public:
    /// Terrain is indexed by World province id, independently of graph node order.
    [[nodiscard]] static core::Result<Routes> build(const World& world,
                                                    std::shared_ptr<const ProvinceGraph> graph,
                                                    std::span<const Terrain> terrain_by_province,
                                                    const ArmyRules& rules);

    /// Visibility uses the same keyed graph as movement, including maps with permuted node indices.
    [[nodiscard]] const ProvinceGraph& graph() const noexcept { return *graph_; }
    /// A-3/A-8 for a structurally valid world. Ownership may change in transit and is checked live.
    [[nodiscard]] const char* state_problem(const World& world) const noexcept;
    [[nodiscard]] const GraphEdge* edge(ProvinceId from, ProvinceId to) const noexcept;
    /// Invalid or unbound province ids return Terrain{} (outside the terrain enumeration).
    [[nodiscard]] Terrain terrain(ProvinceId province) const noexcept;
    [[nodiscard]] bool passage_allowed(const World& world, const Army& army, ProvinceId province) const;
    /// Adjacent safe passage: origin first, then arrival supply limit, then province id.
    [[nodiscard]] ProvinceId
    retreat_to(const World&, const ArmyRules&, const Army& unit, ProvinceId origin = {}) const;
    /// Adjacent rebel spread within home range: greatest current unrest, then lowest world id.
    [[nodiscard]] ProvinceId rebel_destination(const World&, const ArmyRules&, const Army&) const;
    /// Includes both endpoints; the start can always be left, as in find_path().
    /// PathError::node is a graph node, or kNoNode when the id has no binding.
    [[nodiscard]] core::Result<std::vector<ProvinceId>, PathError>
    find(const World& world, const Army& army, ProvinceId from, ProvinceId to) const;

private:
    Routes() = default;
    [[nodiscard]] NodeIndex node(ProvinceId province) const noexcept;
    [[nodiscard]] bool bound(const World& world, ProvinceId province) const noexcept;
    [[nodiscard]] std::vector<std::uint8_t>
    passage_mask(const World& world, const Army& army, std::int32_t rebel_range_edges = -1) const;

    std::shared_ptr<const ProvinceGraph> graph_;
    PathNetwork network_;
    std::vector<NodeIndex> province_to_node_;
    std::vector<ProvinceId> node_to_province_;
    std::vector<Terrain> terrain_;
    std::int32_t rebel_range_edges_ = 0;
};

}  // namespace army
}  // namespace pat::sim
