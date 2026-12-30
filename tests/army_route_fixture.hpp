#pragma once

#include "pat/sim/army/routes.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <memory>
#include <utility>
#include <vector>

namespace pat::test::army {
using namespace pat::sim;
using namespace pat::sim::army;

struct MovementFixture {
    World world;
    SimulationConfig config;
    ArmyId id = 0;

    enum class Map { Short, Detour, Long };
    explicit MovementFixture(Date date = Date::from_ymd(1703, 7, 1), Map map = Map::Short) : world(date, 7) {
        REQUIRE(world.enable_dynasty_mode());
        REQUIRE(world.create_dynasty(pat::core::StringId(1)) == DynastyId(0));
        REQUIRE(world.create_dynasty(pat::core::StringId(2)) == DynastyId(1));
        std::vector<GraphNode> nodes;
        const auto count = map == Map::Long ? 31U : 5U;
        for (std::uint32_t p = 0; p < count; ++p) {
            const pat::core::StringId name(100 + p);
            REQUIRE(world.create_province(name, DynastyId(0), pat::core::Fixed32::from_int(100)) ==
                    ProvinceId(p));
            nodes.push_back({name, 0, 0});
        }
        REQUIRE(world.enable_economy());
        REQUIRE(world.enable_army(ProvinceId(0)));
        std::vector<GraphEdge> edges;
        if (map == Map::Long) {
            for (NodeIndex b = 1; b < count; ++b)
                edges.push_back({static_cast<NodeIndex>(b - 1), b, 20, Road::None});
        } else {
            edges = {{0, 1, 120, Road::None}, {1, 2, 120, Road::None}, {2, 3, 120, Road::None}};
            if (map == Map::Detour) {
                edges.push_back({1, 4, 140, Road::None});
                edges.push_back({4, 3, 140, Road::None});
            }
        }
        auto built = ProvinceGraph::build(std::move(nodes), std::move(edges));
        REQUIRE(built);
        auto graph = std::make_shared<const ProvinceGraph>(std::move(built).value());
        const std::vector<Terrain> terrain(count, Terrain::Plain);
        config.army_rules = std::make_shared<const ArmyRules>(ArmyRules::defaults());
        auto routes = Routes::build(world, std::move(graph), terrain, *config.army_rules);
        REQUIRE(routes);
        config.army_routes = std::make_shared<const Routes>(std::move(routes).value());
        Army row;
        row.owner_kind = OwnerKind::Dynasty;
        row.owner = DynastyId(0);
        row.tag = ArmyTag::Regular;
        row.pos_kind = PosKind::InProvince;
        row.province = row.home = ProvinceId(0);
        row.comp = {2000, 0, 0, 0};
        row.quality = 55;
        row.morale_x100 = 8000;
        row.supply_x100 = 9000;
        row.raised_on = date;
        const auto created = world.create_army(row);
        REQUIRE(created);
        id = *created;
    }

    CommandContent content() const {
        return {.army = config.army_rules.get(), .army_routes = config.army_routes.get()};
    }

    Command move(std::uint32_t target, std::uint8_t append = 0) const {
        return {DynastyId(0), cmd::OrderMove{id, ProvinceId(target), append}};
    }
};
}  // namespace pat::test::army
