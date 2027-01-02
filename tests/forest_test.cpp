// Forest (E5-A8): the CPU side of the tree instancing - models, the density texture, ranges and tiles.

#include "pat/engine/forest.hpp"
#include "pat/engine/math.hpp"
#include "pat/engine/terrain.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/mapdata/vegetation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <set>
#include <utility>
#include <vector>

using namespace pat::engine;

namespace {

Mat4 view_proj_looking_at(Vec3 eye, Vec3 target) {
    return perspective(0.8f, 16.0f / 9.0f, 1.0f, 10000.0f) * look_at(eye, target, {0.0f, 0.0f, 1.0f});
}

}  // namespace

TEST_CASE("build_woodland_texture: two distinct profiles retain gaps and a consistent coverage mask") {
    const auto texture = build_woodland_texture();
    REQUIRE(texture.size() == static_cast<std::size_t>(kWoodlandTextureSize * kWoodlandTextureSize));
    CHECK(texture == build_woodland_texture());
    std::size_t gaps = 0, fir_only = 0, birch_only = 0, shared = 0, bad_masks = 0;
    for (const auto texel : texture) {
        const bool fir = (texel & 255U) != 0;
        const bool birch = (texel & 65280U) != 0;
        const auto mask = (fir ? 255U : 0U) | (birch ? 65280U : 0U);
        bad_masks += ((texel >> 16U) != mask) ? 1U : 0U;
        gaps += (!fir && !birch) ? 1U : 0U;
        fir_only += (fir && !birch) ? 1U : 0U;
        birch_only += (birch && !fir) ? 1U : 0U;
        shared += (fir && birch) ? 1U : 0U;
    }
    CHECK(bad_masks == 0);
    CHECK(gaps > texture.size() / 8);
    CHECK(shared > texture.size() / 8);
    CHECK(fir_only > 0);
    CHECK(birch_only > 0);
}

TEST_CASE("build_canopy_texture: crown groups stay smooth periodic and resolved through the mip handoff") {
    const auto texture = build_canopy_texture();
    constexpr int size = kCanopyTextureSize;
    REQUIRE(texture.size() == static_cast<std::size_t>(size * size));
    CHECK(texture == build_canopy_texture());
    const auto channel = [&](int x, int y, unsigned shift) {
        const auto texel = texture[static_cast<std::size_t>(((y + size) % size) * size + (x + size) % size)];
        return static_cast<int>((texel >> shift) & 255U);
    };
    std::uint64_t fine_energy = 0;
    std::uint64_t group_energy = 0;
    int distinct_tops = 0;
    std::vector<float> groups;
    groups.reserve(texture.size());
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            // RGB retains the original signed finite differences and fine height contract.
            const auto red = std::clamp(128 + channel(x - 1, y, 16) - channel(x + 1, y, 16), 0, 255);
            const auto green = std::clamp(128 + channel(x, y - 1, 16) - channel(x, y + 1, 16), 0, 255);
            CHECK(std::abs(channel(x, y, 0) - red) <= 2);
            CHECK(std::abs(channel(x, y, 8) - green) <= 2);
            const auto accumulate = [&](unsigned shift) {
                const int dx = channel(x + 1, y, shift) - channel(x, y, shift);
                const int dy = channel(x, y + 1, shift) - channel(x, y, shift);
                return static_cast<std::uint64_t>(dx * dx + dy * dy);
            };
            const auto peak = channel(x, y, 16);
            if (peak > 48 && peak > channel(x - 1, y, 16) && peak >= channel(x + 1, y, 16) &&
                peak > channel(x, y - 1, 16) && peak >= channel(x, y + 1, 16)) {
                ++distinct_tops;
            }
            fine_energy += accumulate(16);
            group_energy += accumulate(24);
            groups.push_back(static_cast<float>(channel(x, y, 24)));
        }
        // A seam is only an ordinary one-texel step, including where the next repeat begins.
        CHECK(std::abs(channel(0, y, 24) - channel(size - 1, y, 24)) <= 24);
        CHECK(std::abs(channel(y, 0, 24) - channel(y, size - 1, 24)) <= 24);
    }
    // A single smooth dome per cell would erase every secondary treetop on the regional map.
    CHECK(distinct_tops > 16 * 16);
    CHECK(fine_energy > 0);
    CHECK(group_energy > 0);
    CHECK(group_energy < fine_energy / 2);
    // The existing GPU texture uses linear box-filtered mips. Wide crown groups must not
    // disappear at the footprint where the individual fine crowns begin averaging away.
    int edge = size;
    for (int mip = 0; mip < 3; ++mip) {
        const int next_edge = edge / 2;
        std::vector<float> next(static_cast<std::size_t>(next_edge * next_edge));
        for (int y = 0; y < next_edge; ++y) {
            for (int x = 0; x < next_edge; ++x) {
                const auto top = static_cast<std::size_t>((y * 2) * edge + x * 2);
                const auto bottom = top + static_cast<std::size_t>(edge);
                next[static_cast<std::size_t>(y * next_edge + x)] =
                    (groups[top] + groups[top + 1] + groups[bottom] + groups[bottom + 1]) * 0.25f;
            }
        }
        groups = std::move(next);
        edge = next_edge;
    }
    const auto [low, high] = std::minmax_element(groups.begin(), groups.end());
    CHECK(*high - *low >= 64.0f);
}

TEST_CASE("build_tree_meshes: three kinds, a full and a simple model each, inside the unit tree") {
    const TreeMeshes meshes = build_tree_meshes();
    REQUIRE_FALSE(meshes.vertices.empty());
    for (std::size_t m = 0; m < kTreeDrawCount; ++m) {
        const TreeMeshRange& r = meshes.meshes[m];
        CAPTURE(m);
        REQUIRE(r.index_count > 0);
        CHECK(r.index_count % 3 == 0);
        REQUIRE(r.first_index + r.index_count <= meshes.indices.size());
        float top = 0.0f;
        bool has_crown = false;
        for (std::uint32_t i = r.first_index; i < r.first_index + r.index_count; ++i) {
            const auto v = static_cast<std::size_t>(r.base_vertex) + meshes.indices[i];
            REQUIRE(v < meshes.vertices.size());
            const TreeVertex& tv = meshes.vertices[v];
            CHECK(tv.z >= -0.06f);
            CHECK(tv.z <= 1.0f);
            CHECK(std::hypot(tv.x, tv.y) <= 0.4f);  // narrow: the trees stand close
            CHECK(std::abs(std::hypot(tv.nx, tv.ny, tv.nz) - 1.0f) < 1e-4f);
            CHECK(tv.shade > 0.0f);
            CHECK(tv.shade <= 1.0f);
            top = std::max(top, tv.z);
            has_crown = has_crown || tv.part > 0.5f;
        }
        CHECK(top == doctest::Approx(1.0f));  // every model is one tree height high
        CHECK(has_crown);
    }
    for (std::size_t k = 0; k < kTreeKindCount; ++k) {
        CAPTURE(k);
        // The simple model of a kind has far fewer triangles than the full one.
        CHECK(meshes.meshes[k * kTreeLodCount + 1].index_count * 2 <=
              meshes.meshes[k * kTreeLodCount].index_count);
    }
    CHECK(kMaxTreesPerTile <= 3000);  // #456: at most 3000 trees per tile
}

TEST_CASE("build_tree_meshes: both LODs retain crown lobes and shading within a small triangle budget") {
    const TreeMeshes meshes = build_tree_meshes();
    for (std::size_t kind = 0; kind < kTreeKindCount; ++kind) {
        for (std::size_t lod = 0; lod < kTreeLodCount; ++lod) {
            CAPTURE(kind);
            CAPTURE(lod);
            const TreeMeshRange& range = meshes.meshes[kind * kTreeLodCount + lod];
            // Bound the per-instance cost, independently of the placement/tile budget.
            CHECK(range.index_count / 3 <= (lod == 0 ? 44U : 16U));
            std::set<float> crown_tops;
            bool off_axis_top = false;
            float darkest = 1.0f;
            float lightest = 0.0f;
            for (std::uint32_t i = range.first_index; i < range.first_index + range.index_count; ++i) {
                const TreeVertex& v =
                    meshes.vertices[static_cast<std::size_t>(range.base_vertex) + meshes.indices[i]];
                if (v.part <= 0.5f) {
                    continue;
                }
                darkest = std::min(darkest, v.shade);
                lightest = std::max(lightest, v.shade);
                if (v.nz > 0.999f) {
                    crown_tops.insert(v.z);
                    off_axis_top = off_axis_top || std::hypot(v.x, v.y) > 0.02f;
                }
            }
            // A distant spruce must not collapse into one cone; broadleaf/pine crowns keep lobes.
            const bool spruce = kind == static_cast<std::size_t>(TreeKind::Spruce);
            CHECK(crown_tops.size() >= (spruce ? 3U : 2U));
            if (!spruce) {
                CHECK(off_axis_top);
            }
            CHECK(lightest - darkest >= 0.4f);
        }
    }
}

TEST_CASE("build_tree_meshes: appended close models have open branches and bounded geometric detail") {
    const TreeMeshes meshes = build_tree_meshes();
    CHECK(kTreeLodCount == 2);
    CHECK(kTreeMeshCount == 6);
    CHECK(kTreeDrawCount == 9);
    CHECK(kTreeDetailPixels > kTreeLodPixels);
    for (std::size_t kind = 0; kind < kTreeKindCount; ++kind) {
        CAPTURE(kind);
        const TreeMeshRange& range = meshes.meshes[kTreeMeshCount + kind];
        CHECK(range.index_count / 3 >= 180);
        CHECK(range.index_count / 3 <= 330);
        CHECK(range.first_index >=
              meshes.meshes[kTreeMeshCount - 1].first_index + meshes.meshes[kTreeMeshCount - 1].index_count);
        std::set<int> branch_heights;
        float darkest = 1.0f;
        float lightest = 0.0f;
        for (std::uint32_t i = range.first_index; i < range.first_index + range.index_count; i += 3) {
            const auto vertex_at = [&](std::uint32_t offset) -> const TreeVertex& {
                return meshes
                    .vertices[static_cast<std::size_t>(range.base_vertex) + meshes.indices[i + offset]];
            };
            const TreeVertex& a = vertex_at(0);
            const TreeVertex& b = vertex_at(1);
            const TreeVertex& c = vertex_at(2);
            const Vec3 ab{b.x - a.x, b.y - a.y, b.z - a.z};
            const Vec3 ac{c.x - a.x, c.y - a.y, c.z - a.z};
            const Vec3 area = cross(ab, ac);
            CHECK(dot(area, area) > 1e-12f);
            for (std::uint32_t j = 0; j < 3; ++j) {
                const TreeVertex& v = vertex_at(j);
                if (v.part > 0.5f) {
                    darkest = std::min(darkest, v.shade);
                    lightest = std::max(lightest, v.shade);
                    if (std::hypot(v.x, v.y) > 0.10f) {
                        branch_heights.insert(static_cast<int>(v.z * 20.0f));
                    }
                }
            }
        }
        CHECK(branch_heights.size() >= 5);
        CHECK(lightest - darkest > 0.4f);
    }
}

TEST_CASE("build_forest_texture: one RGBA texel per vegetation cell, river banks cleared") {
    pat::mapdata::GenParams gp;
    gp.width = 256;
    gp.height = 128;
    gp.province_count = 20;
    pat::mapdata::MapData map = pat::mapdata::generate_map(gp);
    CHECK(build_forest_texture(map, {}).empty());  // no vegetation layer, no forest

    map.vegetation = pat::mapdata::generate_vegetation(map);
    const ForestTexture tex = build_forest_texture(map, {});
    REQUIRE_FALSE(tex.empty());
    CHECK(tex.cell == 2U);
    CHECK(tex.width == 128U);
    CHECK(tex.height == 64U);
    REQUIRE(tex.texels.size() == 128U * 64U);
    std::size_t forest = 0;
    for (std::size_t i = 0; i < tex.texels.size(); ++i) {
        const std::uint32_t t = tex.texels[i];
        CHECK((t & 0xFFU) == map.vegetation.density[0][i]);
        CHECK(((t >> 8U) & 0xFFU) == map.vegetation.density[1][i]);
        CHECK(((t >> 16U) & 0xFFU) == map.vegetation.density[3][i]);  // bog
        CHECK((t >> 24U) == map.vegetation.density[2][i]);            // farmland
        forest += (t & 0xFFFFU) != 0U ? 1U : 0U;
    }
    REQUIRE(forest > 100);

    // A river point in the middle of a forested cell clears the cells around it (not the farmland).
    std::size_t cell_index = 0;
    for (std::size_t i = 0; i < tex.texels.size(); ++i) {
        const std::uint32_t x = static_cast<std::uint32_t>(i % tex.width);
        const std::uint32_t y = static_cast<std::uint32_t>(i / tex.width);
        if ((tex.texels[i] & 0xFFFFU) != 0U && x > 4 && y > 4 && x + 4 < tex.width && y + 4 < tex.height) {
            cell_index = i;
            break;
        }
    }
    REQUIRE(cell_index != 0);
    RiverVertex v;
    v.x = static_cast<float>(cell_index % tex.width) * 2.0f + 1.0f;
    v.y = static_cast<float>(cell_index / tex.width) * 2.0f + 1.0f;
    v.half_width = 0.5f;
    const ForestTexture cleared = build_forest_texture(map, std::vector<RiverVertex>{v});
    CHECK((cleared.texels[cell_index] & 0x00FFFFFFU) == 0U);
    CHECK((cleared.texels[cell_index] >> 24U) == (tex.texels[cell_index] >> 24U));
    const std::size_t distant = cell_index + 4;  // 8 texels away: untouched
    CHECK(cleared.texels[distant] == tex.texels[distant]);
}

TEST_CASE("forest_range: trees end at a few pixels, simple models before that, scaled by the quality") {
    const Mat4 vp = view_proj_looking_at({100.0f, 300.0f, 100.0f}, {100.0f, 200.0f, 0.0f});
    const float ppu = pixels_per_unit(vp, 360.0f);
    CHECK(ppu == doctest::Approx(0.5f * 360.0f / std::tan(0.4f)).epsilon(1e-3));
    const ForestRange r = forest_range(ppu, 1.0f);
    // At the far distance a tree is kTreeFadePixels high on screen.
    CHECK(kTreeHeightTexels * ppu / r.end == doctest::Approx(kTreeFadePixels));
    CHECK(r.lod > 0.0f);
    CHECK(r.lod < r.fade);
    CHECK(r.fade < r.end);
    const ForestRange half = forest_range(ppu, 0.5f);
    CHECK(half.end == doctest::Approx(0.5f * r.end));
    CHECK(forest_range(ppu, 0.0f).end == 0.0f);
    // A taller target sees the trees further.
    CHECK(forest_range(pixels_per_unit(vp, 720.0f), 1.0f).end == doctest::Approx(2.0f * r.end));
}

TEST_CASE("forest_range: locked 4K capture keeps the complete footprint at every heading") {
    TerrainGeometry g;
    g.width = 8192.0f;
    g.height = 4096.0f;
    g.relief = 120.0f;
    const Vec3 anchor{1024.0f, 1024.0f, 80.0f};
    const auto fixed = forest_range(3000.0f, 1.0f, true);
    std::vector<ForestTile> all;
    select_forest_tiles(g, anchor, Frustum{}, fixed.end, all);
    REQUIRE_FALSE(all.empty());
    CHECK(all.size() < kMaxForestTiles);
    CHECK(all.size() * kMaxTreesPerTile <= tree_mesh_capacities(true).front());
    CHECK(fixed.lod <= fixed.fade);
    CHECK(fixed.fade < fixed.end);
    const auto live = forest_range(3000.0f, 1.0f);
    CHECK(live.end == fixed.end);
    CHECK(live.lod < fixed.lod);
    CHECK(forest_range(0.0f, 1.0f, true).end == 0.0f);
}

TEST_CASE("forest_range: live placement fits all tile and mesh budgets even in single-species forest") {
    TerrainGeometry g;
    g.width = 8192.0f;
    g.height = 4096.0f;
    g.relief = 120.0f;
    const auto range = forest_range(10000.0f, 1.3f);
    std::vector<ForestTile> tiles;
    select_forest_tiles(g, {1023.9f, 1039.5f, 80.0f}, Frustum{}, range.end, tiles);
    REQUIRE_FALSE(tiles.empty());
    CHECK(tiles.size() < kMaxForestTiles);

    const auto capacities = tree_mesh_capacities(false);
    CHECK(std::accumulate(capacities.begin(), capacities.end(), 0U) == kTreeInstanceBudget);
    const float spacing = kForestTileTexels / static_cast<float>(kForestSlotsPerTile);
    CHECK(kTreeInstanceBudget * kTreeInstanceBytes <= 18U * 1024U * 1024U);
    const auto cells = [spacing](float radius) {
        // Every root is inside a distinct cell. A disk padded by one cell diagonal covers all
        // cells it touches, even if the jitter puts each root at the nearest corner.
        const float r = radius / spacing + std::numbers::sqrt2_v<float>;
        return static_cast<std::uint32_t>(std::ceil(std::numbers::pi_v<float> * r * r));
    };
    const float full_radius = range.lod * (1.0f + kTreeLodVariation);
    const float close_radius =
        full_radius * (kTreeLodPixels / kTreeDetailPixels) * (1.0f + kTreeHeightVariation);
    // No thinning or probabilistic occupancy assumptions, including in the farthest mesh.
    REQUIRE(range.end == 224.0f);
    for (std::size_t kind = 0; kind < kTreeKindCount; ++kind) {
        CHECK(cells(close_radius) <= capacities[kTreeMeshCount + kind]);
        CHECK(cells(full_radius) <= capacities[kind * kTreeLodCount]);
        CHECK(cells(range.end) <= capacities[kind * kTreeLodCount + 1]);
    }
}

TEST_CASE("select_forest_tiles: the frustum can see crowns beyond the terrain bounds") {
    TerrainGeometry g;
    g.width = kForestTileTexels;
    g.height = kForestTileTexels;
    g.relief = 30.0f;
    Frustum frustum{};
    frustum.planes[0] = {0.0f, 0.0f, 1.0f, -(g.relief + 0.5f * kTreeHeightTexels)};
    const Vec3 eye{16.0f, 16.0f, 38.0f};
    std::vector<ForestTile> tiles;
    select_forest_tiles(g, eye, frustum, 20.0f, tiles);
    REQUIRE(tiles.size() == 1);
    CHECK(tiles.front() == ForestTile{});
    frustum.planes[0].w = -(g.relief + 2.0f * kTreeHeightTexels);
    select_forest_tiles(g, eye, frustum, 20.0f, tiles);
    CHECK(tiles.empty());
}

TEST_CASE("select_forest_tiles: near the eye, in the frustum, nearest first, bounded, deterministic") {
    TerrainGeometry g;
    g.width = 4096.0f;
    g.height = 2048.0f;
    g.relief = 120.0f;
    const Vec3 eye{1000.0f, 1100.0f, 80.0f};
    const Mat4 vp = view_proj_looking_at(eye, {1000.0f, 300.0f, 0.0f});  // looking north, almost level
    const Frustum frustum = Frustum::from_view_proj(vp);

    std::vector<ForestTile> tiles;
    select_forest_tiles(g, eye, frustum, 300.0f, tiles);
    REQUIRE_FALSE(tiles.empty());
    CHECK(tiles.size() <= kMaxForestTiles);
    std::set<std::pair<int, int>> unique;
    for (const ForestTile& t : tiles) {
        unique.insert({t.x, t.y});
        const float cx = (static_cast<float>(t.x) + 0.5f) * kForestTileTexels;
        const float cy = (static_cast<float>(t.y) + 0.5f) * kForestTileTexels;
        CHECK(std::hypot(cx - eye.x, cy - eye.y) <= 300.0f + kForestTileTexels);
        CHECK(cy <=
              eye.y + 2.0f * kForestTileTexels);  // nothing behind the camera (the box test is conservative)
    }
    CHECK(unique.size() == tiles.size());
    // Nearest first: the first tile holds the point under the camera's view or is next to it.
    CHECK(std::hypot((static_cast<float>(tiles.front().x) + 0.5f) * kForestTileTexels - eye.x,
                     (static_cast<float>(tiles.front().y) + 0.5f) * kForestTileTexels - eye.y) <
          std::hypot((static_cast<float>(tiles.back().x) + 0.5f) * kForestTileTexels - eye.x,
                     (static_cast<float>(tiles.back().y) + 0.5f) * kForestTileTexels - eye.y));

    std::vector<ForestTile> again;
    select_forest_tiles(g, eye, frustum, 300.0f, again);
    CHECK(again == tiles);

    // A shorter range selects a subset; none at all without a range; a huge one is capped.
    std::vector<ForestTile> closer;
    select_forest_tiles(g, eye, frustum, 120.0f, closer);
    CHECK(closer.size() < tiles.size());
    select_forest_tiles(g, eye, frustum, 0.0f, closer);
    CHECK(closer.empty());
    select_forest_tiles(g, eye, frustum, 5000.0f, closer);
    CHECK(closer.size() == kMaxForestTiles);
}
