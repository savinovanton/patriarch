#include "pat/sim/army/routes.hpp"

#include "pat/sim/army/supply.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace pat::sim::army {

core::Result<Routes> Routes::build(const World& world,
                                   std::shared_ptr<const ProvinceGraph> graph,
                                   std::span<const Terrain> terrain_by_province,
                                   const ArmyRules& rules) {
    using Result = core::Result<Routes>;
    if (!graph || graph->node_count() == 0 || graph->node_count() != world.provinces().size()) {
        return Result::err({1, "army routes require one graph node per world province"});
    }
    if (terrain_by_province.size() != world.provinces().size()) {
        return Result::err({1, "army routes terrain count differs from the province count"});
    }
    if (const auto checked = validate(rules); !checked) {
        return Result::err({1, checked.error().field + ": " + checked.error().message});
    }

    Routes routes;
    routes.graph_ = std::move(graph);
    routes.rebel_range_edges_ = rules.rebels_range_edges;
    const auto count = routes.graph_->node_count();
    routes.province_to_node_.resize(count, kNoNode);
    routes.node_to_province_.resize(count);
    routes.terrain_.assign(terrain_by_province.begin(), terrain_by_province.end());

    std::map<core::StringId, ProvinceId> provinces;
    for (std::size_t p = 0; p < count; ++p) {
        const auto definition = world.provinces().name[p];
        if (!definition.valid() ||
            !provinces.emplace(definition, ProvinceId(static_cast<std::uint32_t>(p))).second) {
            return Result::err({1, "army routes require unique, valid province definitions"});
        }
        const auto terrain = static_cast<std::size_t>(routes.terrain_[p]);
        if (terrain < 1 || terrain > kTerrainCount) {
            return Result::err({1, "army routes contain an invalid terrain"});
        }
    }

    MoveCosts costs;
    costs.road_move_pm = {1000, rules.movement_road_pm};
    costs.enter_move_pm.resize(count);
    for (std::size_t n = 0; n < count; ++n) {
        const auto found = provinces.find(routes.graph_->nodes()[n].definition);
        if (found == provinces.end() || routes.province_to_node_[found->second.index()] != kNoNode) {
            return Result::err({1, "army routes graph definitions do not match world provinces"});
        }
        const auto province = found->second;
        routes.province_to_node_[province.index()] = static_cast<NodeIndex>(n);
        routes.node_to_province_[n] = province;
        const auto terrain = static_cast<std::size_t>(routes.terrain_[province.index()]);
        costs.enter_move_pm[n] = rules.terrains[terrain - 1].move_pm;
    }
    auto network = PathNetwork::build(*routes.graph_, costs);
    if (!network) {
        return Result::err(network.error());
    }
    routes.network_ = std::move(network).value();
    return Result::ok(std::move(routes));
}

NodeIndex Routes::node(ProvinceId province) const noexcept {
    return province.valid() && province.index() < province_to_node_.size()
               ? province_to_node_[province.index()]
               : kNoNode;
}

bool Routes::bound(const World& world, ProvinceId province) const noexcept {
    const auto index = node(province);
    return index != kNoNode && world.exists(province) &&
           world.provinces().name[province.index()] == graph_->node(index).definition;
}

const char* Routes::state_problem(const World& world) const noexcept {
    if (!world.army_enabled())
        return nullptr;
    if (world.provinces().size() != province_to_node_.size())
        return "A-3: province count differs from the army graph";
    for (const auto province : node_to_province_) {
        if (!bound(world, province))
            return "A-3: the army graph belongs to a different world";
    }
    for (const auto& army : world.army().armies) {
        if (army.pos_kind == PosKind::OnEdge && !edge(army.province, army.to))
            return "A-3: army is on an unknown edge";
    }
    for (const auto& queue : world.army().orders) {
        const auto* unit = world.find_army(queue.army);
        if (!unit || queue.path_pos > queue.path_len || queue.path_len > queue.path.size())
            return "A-8: invalid army route cursor";
        const auto position = unit->pos_kind == PosKind::OnEdge ? unit->to : unit->province;
        if (queue.path_pos && ProvinceId(queue.path[queue.path_pos - 1]) != position)
            return "A-8: army position differs from its stored route";
        auto last = queue.path_pos ? ProvinceId(queue.path[0]) : position;
        for (std::size_t i = queue.path_pos ? 1U : 0U; i < queue.path_len; ++i) {
            const auto next = ProvinceId(queue.path[i]);
            if (!edge(last, next))
                return "A-8: army route contains a nonadjacent step";
            last = next;
        }
        if (queue.path_len && queue.path_len < queue.path.size() && queue.items[0].kind == OrderKind::Move &&
            last != queue.items[0].target)
            return "A-8: short route does not reach its waypoint";
    }
    return nullptr;
}

const GraphEdge* Routes::edge(ProvinceId from, ProvinceId to) const noexcept {
    return graph_->find_edge(node(from), node(to));
}

Terrain Routes::terrain(ProvinceId province) const noexcept {
    return node(province) != kNoNode ? terrain_[province.index()] : Terrain{};
}

std::vector<std::uint8_t>
Routes::passage_mask(const World& world, const Army& army, std::int32_t rebel_range_edges) const {
    if (rebel_range_edges < 0)
        rebel_range_edges = rebel_range_edges_;
    const auto count = graph_->node_count();
    std::vector<std::uint8_t> allowed(count, 0);
    if (army.owner_kind == OwnerKind::Rebels) {
        if (!bound(world, army.home)) {
            return allowed;
        }
        // One breadth-first traversal builds the entire range mask, independent of edge costs.
        std::vector<std::int32_t> distance(count, -1);
        std::vector<NodeIndex> queue;
        queue.reserve(count);
        const auto home = node(army.home);
        distance[home] = 0;
        queue.push_back(home);
        for (std::size_t next = 0; next < queue.size(); ++next) {
            const auto at = queue[next];
            allowed[at] = static_cast<std::uint8_t>(bound(world, node_to_province_[at]));
            if (distance[at] >= rebel_range_edges) {
                continue;
            }
            for (const auto& neighbor : graph_->neighbors(at)) {
                if (distance[neighbor.node] < 0) {
                    distance[neighbor.node] = distance[at] + 1;
                    queue.push_back(neighbor.node);
                }
            }
        }
        return allowed;
    }

    for (std::size_t n = 0; n < count; ++n) {
        allowed[n] = static_cast<std::uint8_t>(passage_allowed(world, army, node_to_province_[n]));
    }
    return allowed;
}

bool Routes::passage_allowed(const World& world, const Army& army, ProvinceId province) const {
    if (!bound(world, province)) {
        return false;
    }
    if (army.owner_kind == OwnerKind::Rebels) {
        return passage_mask(world, army)[node(province)] != 0;
    }
    if (army.owner_kind == OwnerKind::Crown) {
        return true;
    }
    if (army.owner_kind != OwnerKind::Dynasty || !world.exists(army.owner)) {
        return false;
    }
    const auto p = province.index();
    const auto owner = world.provinces().owner[p];
    if (!world.economy_present()) {
        return !owner.valid() || owner == army.owner;
    }
    switch (static_cast<economy::OwnerKind>(world.economy().provinces.owner_kind[p])) {
        case economy::OwnerKind::Dynasty:
            return owner == army.owner;
        case economy::OwnerKind::Unowned:
        case economy::OwnerKind::Crown:
        case economy::OwnerKind::Church:
            return true;
        case economy::OwnerKind::Free:
            return false;  // Reserved for a future passage rule.
    }
    return false;
}

ProvinceId Routes::rebel_destination(const World& world, const ArmyRules& rules, const Army& unit) const {
    if (!world.economy_present() || unit.owner_kind != OwnerKind::Rebels || unit.tag != ArmyTag::Insurgents ||
        unit.pos_kind != PosKind::InProvince || !bound(world, unit.province))
        return {};
    const auto allowed = passage_mask(world, unit, rules.rebels_range_edges);
    const auto threshold = core::Fixed32::from_int(rules.rebels_spread_unrest);
    ProvinceId best;
    core::Fixed32 best_unrest;
    for (const auto& neighbor : graph_->neighbors(node(unit.province))) {
        if (!allowed[neighbor.node])
            continue;
        const auto candidate = node_to_province_[neighbor.node];
        const auto unrest = world.economy().provinces.unrest[candidate.index()];
        if (unrest >= threshold &&
            (!best.valid() || unrest > best_unrest || (unrest == best_unrest && candidate < best))) {
            best = candidate;
            best_unrest = unrest;
        }
    }
    return best;
}

ProvinceId
Routes::retreat_to(const World& world, const ArmyRules& rules, const Army& unit, ProvinceId origin) const {
    if (!bound(world, unit.province)) {
        return {};
    }
    const auto allowed = passage_mask(world, unit);
    ProvinceId best;
    std::int64_t best_limit = 0;
    const auto& positions = world.army_index().by_province;
    for (const auto& neighbor : graph_->neighbors(node(unit.province))) {
        if (!allowed[neighbor.node]) {
            continue;
        }
        const auto candidate = node_to_province_[neighbor.node];
        const auto occupants =
            std::ranges::equal_range(positions, candidate, {}, &std::pair<ProvinceId, ArmyId>::first);
        const bool enemy = std::ranges::any_of(occupants, [&](const auto& entry) {
            const auto* other = world.find_army(entry.second);
            return other && hostile(unit.side(), other->side());
        });
        if (enemy) {
            continue;
        }
        if (candidate == origin) {
            return candidate;
        }
        const auto limit = arrival_supply(world, rules, *this, unit, candidate).limit;
        if (!best.valid() || limit > best_limit || (limit == best_limit && candidate < best)) {
            best = candidate;
            best_limit = limit;
        }
    }
    return best;
}

core::Result<std::vector<ProvinceId>, PathError>
Routes::find(const World& world, const Army& army, ProvinceId from, ProvinceId to) const {
    using Result = core::Result<std::vector<ProvinceId>, PathError>;
    if (!bound(world, from)) {
        return Result::err({PathFailure::BadNode, node(from)});
    }
    if (!bound(world, to)) {
        return Result::err({PathFailure::BadNode, node(to)});
    }
    const auto allowed = passage_mask(world, army);
    auto result = find_path(network_, node(from), node(to), Passage{allowed, 0});
    if (!result) {
        return Result::err(result.error());
    }
    std::vector<ProvinceId> path;
    path.reserve(result.value().nodes.size());
    for (const auto n : result.value().nodes) {
        path.push_back(node_to_province_[n]);
    }
    return Result::ok(std::move(path));
}

}  // namespace pat::sim::army
