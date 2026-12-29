#include "pat/sim/army/routes.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <array>
#include <memory>
#include <utility>
#include <vector>

using namespace pat::sim;
using namespace pat::sim::army;
using pat::core::Fixed32;
using pat::core::StringId;

namespace {

World route_world() {
    World world(Date::from_ymd(1703, 1, 1), 7);
    REQUIRE(world.enable_dynasty_mode());
    REQUIRE(world.create_dynasty(StringId(1)) == DynastyId(0));
    REQUIRE(world.create_dynasty(StringId(2)) == DynastyId(1));
    for (std::uint32_t p = 0; p < 6; ++p) {
        REQUIRE(world.create_province(StringId(100 + p), DynastyId(0), Fixed32::from_int(100)) ==
                ProvinceId(p));
    }
    return world;
}

std::shared_ptr<const ProvinceGraph> graph(std::vector<GraphNode> nodes, std::vector<GraphEdge> edges) {
    auto built = ProvinceGraph::build(std::move(nodes), std::move(edges));
    REQUIRE(built.has_value());
    return std::make_shared<const ProvinceGraph>(std::move(built).value());
}

std::shared_ptr<const ProvinceGraph> route_graph(std::vector<GraphEdge> edges = {{0, 1, 10, Road::None},
                                                                                 {1, 3, 10, Road::None},
                                                                                 {0, 2, 10, Road::None},
                                                                                 {2, 3, 10, Road::None},
                                                                                 {3, 4, 10, Road::None}}) {
    std::vector<GraphNode> nodes;
    for (std::uint32_t p = 0; p < 6; ++p) {
        nodes.push_back({StringId(100 + p), 0, 0});
    }
    return graph(std::move(nodes), std::move(edges));
}

constexpr std::array<Terrain, 6> kPlain{
    Terrain::Plain, Terrain::Plain, Terrain::Plain, Terrain::Plain, Terrain::Plain, Terrain::Plain};

Routes routes(const World& world,
              std::shared_ptr<const ProvinceGraph> network = route_graph(),
              std::span<const Terrain> terrain = kPlain,
              const ArmyRules& rules = ArmyRules::defaults()) {
    auto built = Routes::build(world, std::move(network), terrain, rules);
    REQUIRE(built.has_value());
    return std::move(built).value();
}

Army route_army(OwnerKind kind = OwnerKind::Dynasty) {
    Army row;
    row.owner_kind = kind;
    row.owner = kind == OwnerKind::Dynasty ? DynastyId(0) : DynastyId();
    row.home = ProvinceId(0);
    return row;
}

void check_path(const Routes& network,
                const World& world,
                const Army& row,
                std::vector<ProvinceId> expected) {
    REQUIRE_FALSE(expected.empty());
    const auto found = network.find(world, row, expected.front(), expected.back());
    REQUIRE(found.has_value());
    CHECK(found.value() == expected);
}

void check_error(const Routes& network,
                 const World& world,
                 const Army& row,
                 ProvinceId from,
                 ProvinceId to,
                 PathError expected) {
    const auto found = network.find(world, row, from, to);
    REQUIRE_FALSE(found.has_value());
    CHECK(found.error() == expected);
}

}  // namespace

TEST_CASE("army routes: passage rights follow current ownership in every crisis phase") {
    auto world = route_world();
    REQUIRE(world.enable_economy());
    world.set_province_owner(ProvinceId(1), DynastyId(1));
    REQUIRE(world.set_province_owner_kind(ProvinceId(2), economy::OwnerKind::Crown));
    REQUIRE(world.set_province_owner_kind(ProvinceId(3), economy::OwnerKind::Church));
    REQUIRE(world.set_province_owner_kind(ProvinceId(4), economy::OwnerKind::Unowned));
    REQUIRE(world.set_province_owner_kind(ProvinceId(5), economy::OwnerKind::Free));
    const auto network = routes(world);
    const auto house = route_army();
    for (std::uint32_t p = 0; p < 6; ++p) {
        CHECK(network.passage_allowed(world, route_army(OwnerKind::Crown), ProvinceId(p)));
        CHECK(network.passage_allowed(world, house, ProvinceId(p)) == (p != 1 && p != 5));
    }

    CharacterInit init;
    init.dynasty = DynastyId(0);
    init.birth_date = Date::from_ymd(1670, 1, 1);
    const auto emperor = world.create_character(init);
    REQUIRE(emperor.valid());
    crisis::Realm realm;
    realm.enabled = 1;
    realm.throne_house = realm.line_house = DynastyId(0);
    realm.emperor = emperor;
    realm.reign_start = world.today();
    for (std::uint8_t phase = 0; phase <= 3; ++phase) {
        realm.phase = realm.max_phase = phase;
        REQUIRE(world.set_crisis_realm(realm));
        CHECK_FALSE(network.passage_allowed(world, house, ProvinceId(1)));
        check_error(network, world, house, ProvinceId(0), ProvinceId(1), {PathFailure::TargetNotAllowed, 1});
    }

    world.set_province_owner(ProvinceId(1), DynastyId(0));
    CHECK(network.passage_allowed(world, house, ProvinceId(1)));
    check_path(network, world, house, {ProvinceId(0), ProvinceId(1)});
    world.set_province_owner(ProvinceId(1), DynastyId(1));
    CHECK_FALSE(network.passage_allowed(world, house, ProvinceId(1)));
}

TEST_CASE("army routes: foreign nodes cause detours or NoPath and the start can be left") {
    auto world = route_world();
    const auto network = routes(world);
    const auto house = route_army();
    world.set_province_owner(ProvinceId(1), DynastyId(1));
    check_path(network, world, house, {ProvinceId(0), ProvinceId(2), ProvinceId(3)});
    world.set_province_owner(ProvinceId(2), DynastyId(1));
    check_error(network, world, house, ProvinceId(0), ProvinceId(3), {PathFailure::NoPath, 3});
    check_path(network, world, route_army(OwnerKind::Crown), {ProvinceId(0), ProvinceId(1), ProvinceId(3)});
    check_path(network, world, house, {ProvinceId(1), ProvinceId(3)});
    check_path(network, world, house, {ProvinceId(1)});
    check_error(network, world, house, ProvinceId(0), ProvinceId(5), {PathFailure::Disconnected, 5});
    world.set_province_owner(ProvinceId(2), DynastyId());
    CHECK(network.passage_allowed(world, house, ProvinceId(2)));
    check_path(network, world, house, {ProvinceId(0), ProvinceId(2), ProvinceId(3)});
}

TEST_CASE("army routes: rebels are limited by edge distance from home") {
    auto world = route_world();
    const auto network = routes(world);
    const auto rebels = route_army(OwnerKind::Rebels);
    for (std::uint32_t p = 0; p < 6; ++p) {
        CHECK(network.passage_allowed(world, rebels, ProvinceId(p)) == (p <= 3));
    }
    check_path(network, world, rebels, {ProvinceId(0), ProvinceId(1), ProvinceId(3)});
    check_error(network, world, rebels, ProvinceId(0), ProvinceId(4), {PathFailure::TargetNotAllowed, 4});
    auto rules = ArmyRules::defaults();
    rules.rebels_range_edges = 1;
    const auto short_range = routes(world, route_graph(), kPlain, rules);
    CHECK(short_range.passage_allowed(world, rebels, ProvinceId(2)));
    CHECK_FALSE(short_range.passage_allowed(world, rebels, ProvinceId(3)));
    auto homeless = rebels;
    homeless.home = ProvinceId();
    CHECK_FALSE(network.passage_allowed(world, homeless, ProvinceId(0)));
}

TEST_CASE("army routes: shortest costs use destination terrain and roads with stable ties") {
    auto world = route_world();
    const auto crown = route_army(OwnerKind::Crown);
    const auto tied = routes(world);
    check_path(tied, world, crown, {ProvinceId(0), ProvinceId(1), ProvinceId(3)});
    check_path(tied, world, crown, {ProvinceId(3), ProvinceId(1), ProvinceId(0)});
    auto terrain = kPlain;
    terrain[1] = Terrain::Forest;
    const auto slower = routes(world, route_graph(), terrain);
    check_path(slower, world, crown, {ProvinceId(0), ProvinceId(2), ProvinceId(3)});
    const auto road = routes(world,
                             route_graph({{0, 1, 10, Road::None},
                                          {1, 3, 10, Road::None},
                                          {0, 2, 12, Road::Tract},
                                          {2, 3, 12, Road::Tract}}));
    check_path(road, world, crown, {ProvinceId(0), ProvinceId(2), ProvinceId(3)});
    const auto longer = routes(world,
                               route_graph({{0, 1, 10, Road::None},
                                            {1, 3, 10, Road::None},
                                            {0, 2, 12, Road::None},
                                            {2, 3, 12, Road::None}}));
    check_path(longer, world, crown, {ProvinceId(0), ProvinceId(1), ProvinceId(3)});
}

TEST_CASE("army routes: definition binding survives copies and rejects a different world") {
    auto world = route_world();
    const auto shuffled = graph(
        {{StringId(102), 0, 0},
         {StringId(100), 0, 0},
         {StringId(103), 0, 0},
         {StringId(101), 0, 0},
         {StringId(104), 0, 0},
         {StringId(105), 0, 0}},
        {{1, 3, 10, Road::Tract}, {2, 3, 10, Road::None}, {0, 1, 10, Road::None}, {0, 2, 10, Road::None}});
    const auto network = routes(world, shuffled);
    const Routes copied = network;
    check_path(copied, world, route_army(), {ProvinceId(0), ProvinceId(1), ProvinceId(3)});
    const auto* edge = copied.edge(ProvinceId(0), ProvinceId(1));
    REQUIRE(edge != nullptr);
    CHECK(edge->a == 1);
    CHECK(edge->b == 3);
    CHECK(edge->road == Road::Tract);
    CHECK(copied.edge(ProvinceId(1), ProvinceId(0)) == edge);
    CHECK(copied.edge(ProvinceId(0), ProvinceId(4)) == nullptr);
    CHECK(copied.edge(ProvinceId(), ProvinceId(1)) == nullptr);
    CHECK(copied.terrain(ProvinceId()) == Terrain{});
    CHECK(copied.terrain(ProvinceId(99)) == Terrain{});
    CHECK(copied.terrain(ProvinceId(0)) == Terrain::Plain);
    auto terrain = kPlain;
    terrain[1] = Terrain::Forest;
    const auto slower = routes(world, shuffled, terrain);
    CHECK(slower.terrain(ProvinceId(1)) == Terrain::Forest);
    check_path(slower, world, route_army(), {ProvinceId(0), ProvinceId(2), ProvinceId(3)});

    World different(world.today(), 9);
    REQUIRE(different.create_province(StringId(999), DynastyId(), Fixed32::from_int(100)).valid());
    CHECK_FALSE(copied.passage_allowed(different, route_army(OwnerKind::Crown), ProvinceId(0)));
    check_error(copied,
                different,
                route_army(OwnerKind::Crown),
                ProvinceId(0),
                ProvinceId(0),
                {PathFailure::BadNode, 1});
}

TEST_CASE("army routes: invalid bindings terrain rules and caller inputs are rejected") {
    auto world = route_world();
    CHECK_FALSE(Routes::build(world, nullptr, kPlain, ArmyRules::defaults()));
    CHECK_FALSE(Routes::build(world, std::make_shared<const ProvinceGraph>(), kPlain, ArmyRules::defaults()));
    CHECK_FALSE(Routes::build(world, route_graph(), std::span<const Terrain>{}, ArmyRules::defaults()));
    auto bad_terrain = kPlain;
    bad_terrain[0] = Terrain{};
    CHECK_FALSE(Routes::build(world, route_graph(), bad_terrain, ArmyRules::defaults()));
    auto bad_rules = ArmyRules::defaults();
    bad_rules.movement_road_pm = 0;
    CHECK_FALSE(Routes::build(world, route_graph(), kPlain, bad_rules));
    CHECK_FALSE(Routes::build(world, graph({{StringId(100), 0, 0}}, {}), kPlain, ArmyRules::defaults()));
    for (const StringId last : {StringId(), StringId(100), StringId(999)}) {
        std::vector<GraphNode> nodes;
        for (std::uint32_t p = 0; p < 5; ++p) {
            nodes.push_back({StringId(100 + p), 0, 0});
        }
        nodes.push_back({last, 0, 0});
        CHECK_FALSE(Routes::build(world, graph(std::move(nodes), {}), kPlain, ArmyRules::defaults()));
    }
    const auto network = routes(world);
    check_error(network, world, route_army(), ProvinceId(), ProvinceId(0), {PathFailure::BadNode, kNoNode});
    check_error(network, world, route_army(), ProvinceId(0), ProvinceId(99), {PathFailure::BadNode, kNoNode});
    for (const auto kind : {OwnerKind::None, OwnerKind::Bloc, static_cast<OwnerKind>(255)}) {
        CHECK_FALSE(network.passage_allowed(world, route_army(kind), ProvinceId(0)));
    }
    auto unknown = route_army();
    unknown.owner = DynastyId(99);
    CHECK_FALSE(network.passage_allowed(world, unknown, ProvinceId(0)));
    REQUIRE(world.create_province(StringId(100), DynastyId(), Fixed32::from_int(100)).valid());
    const auto terrain = std::vector<Terrain>(7, Terrain::Plain);
    std::vector<GraphNode> nodes;
    for (std::uint32_t p = 0; p < 7; ++p) {
        nodes.push_back({StringId(100 + p), 0, 0});
    }
    CHECK_FALSE(Routes::build(world, graph(std::move(nodes), {}), terrain, ArmyRules::defaults()));
}
