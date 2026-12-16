#include "pat/engine/settlement_ground.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

using namespace pat::engine;

namespace {

BuildingSite ground_site(float x, float y, BuildingKind kind = BuildingKind::Izba) {
    BuildingSite site;
    site.x = x;
    site.y = y;
    site.kind = static_cast<float>(kind);
    site.seed = 0.37f;
    return site;
}

std::uint32_t page_texel(const SettlementGround& ground, std::uint32_t page, unsigned x, unsigned y) {
    const unsigned columns = ground.atlas_width / kGroundPage;
    const unsigned px = (page - 1U) % columns * kGroundPage + x;
    const unsigned py = (page - 1U) / columns * kGroundPage + y;
    return ground.texels[static_cast<std::size_t>(py) * ground.atlas_width + px];
}

std::uint32_t ground_sample(const SettlementGround& ground, unsigned x, unsigned y) {
    constexpr unsigned interior = kGroundPage - 2;
    if (ground.texels.empty() || x / interior >= ground.columns || y / interior >= ground.rows) {
        return 0;
    }
    const auto page = ground.pages[static_cast<std::size_t>(y / interior) * ground.columns + x / interior];
    return page == 0 ? 0U : page_texel(ground, page, x % interior + 1U, y % interior + 1U);
}

std::uint32_t at(const SettlementGround& ground, float x, float y) {
    return ground_sample(
        ground, static_cast<unsigned>(x * kGroundSamples), static_cast<unsigned>(y * kGroundSamples));
}

}  // namespace

TEST_CASE("Settlement ground: empty maps, markers and fields allocate no atlas") {
    CHECK(build_settlement_ground({}, 100, 100).texels.empty());
    const std::array sites{ground_site(20, 20, BuildingKind::Outskirts),
                           ground_site(50, 50, BuildingKind::Count)};
    CHECK(build_settlement_ground(sites, 100, 100).texels.empty());
    CHECK(build_settlement_ground(sites, 0, 100).texels.empty());
    CHECK(build_settlement_ground(
              sites, std::numeric_limits<std::uint32_t>::max(), std::numeric_limits<std::uint32_t>::max())
              .texels.empty());
}

TEST_CASE("Settlement ground: neighboring gutters match their interiors, including diagonal corners") {
    const std::array sites{ground_site(15.9f, 15.9f, BuildingKind::Cathedral)};
    const SettlementGround ground = build_settlement_ground(sites, 32, 32);
    REQUIRE(ground.columns == 2);
    REQUIRE(ground.rows == 2);
    REQUIRE(ground.pages.size() == 4);
    REQUIRE(std::all_of(ground.pages.begin(), ground.pages.end(), [](auto page) { return page != 0; }));
    CHECK((at(ground, 15.9f, 15.9f) & 255U) > 200U);
    CHECK(((at(ground, 15.9f, 15.9f) >> 16U) & 255U) > 200U);
    constexpr int interior = static_cast<int>(kGroundPage) - 2;
    for (int ty = 0; ty < 2; ++ty) {
        for (int tx = 0; tx < 2; ++tx) {
            const auto page = ground.pages[static_cast<std::size_t>(ty * 2 + tx)];
            for (int y = 0; y < static_cast<int>(kGroundPage); ++y) {
                for (int x = 0; x < static_cast<int>(kGroundPage); ++x) {
                    if (x != 0 && y != 0 && x != interior + 1 && y != interior + 1) {
                        continue;
                    }
                    const auto sx = static_cast<unsigned>(std::clamp(tx * interior + x - 1, 0, 127));
                    const auto sy = static_cast<unsigned>(std::clamp(ty * interior + y - 1, 0, 127));
                    CHECK(page_texel(ground, page, static_cast<unsigned>(x), static_cast<unsigned>(y)) ==
                          ground_sample(ground, sx, sy));
                }
            }
        }
    }
}

TEST_CASE("Settlement ground: walls respect rotation and scale, yards have irregular soft edges") {
    auto wall = ground_site(32, 32, BuildingKind::StoneWall);
    wall.length = 6;
    const SettlementGround along_x = build_settlement_ground(std::span(&wall, 1), 64, 64);
    CHECK((at(along_x, 34.5f, 32) & 255U) > 0);
    CHECK(at(along_x, 32, 34.5f) == 0);
    wall.turn = std::acos(-1.0f) * 0.5f;
    const SettlementGround along_y = build_settlement_ground(std::span(&wall, 1), 64, 64);
    CHECK((at(along_y, 32, 34.5f) & 255U) > 0);
    CHECK(at(along_y, 34.5f, 32) == 0);
    wall.turn = 0;
    wall.size = 2;
    const SettlementGround enlarged = build_settlement_ground(std::span(&wall, 1), 64, 64);
    CHECK(at(along_x, 38.5f, 32) == 0);
    CHECK((at(enlarged, 38.5f, 32) & 255U) > 0);

    auto site = ground_site(8, 8);
    const SettlementGround first = build_settlement_ground(std::span(&site, 1), 16, 16);
    site.seed = 0.91f;
    const SettlementGround second = build_settlement_ground(std::span(&site, 1), 16, 16);
    CHECK(first.texels != second.texels);
    CHECK(std::any_of(first.texels.begin(), first.texels.end(), [](std::uint32_t value) {
        const auto red = value & 255U;
        return red > 0 && red < 255 && (value >> 24U) > 0;
    }));
}

TEST_CASE("Settlement ground: short local paths never radiate toward distant markers or isolated houses") {
    const std::array sites{ground_site(20, 20),
                           ground_site(22.5f, 21.5f),
                           ground_site(90, 90),
                           ground_site(60, 60, BuildingKind::Count)};
    const SettlementGround first = build_settlement_ground(sites, 128, 128);
    const SettlementGround second = build_settlement_ground(sites, 128, 128);
    CHECK(first.pages == second.pages);
    CHECK(first.texels == second.texels);
    CHECK(first.atlas_width == second.atlas_width);
    CHECK(first.atlas_height == second.atlas_height);
    CHECK(std::any_of(
        first.texels.begin(), first.texels.end(), [](std::uint32_t v) { return ((v >> 8U) & 255U) > 0; }));
    CHECK(at(first, 60, 60) == 0);
    CHECK(at(first, 45, 45) == 0);
    CHECK(((at(first, 90, 90) >> 8U) & 255U) == 0);
    CHECK(((at(first, 20, 20) >> 16U) & 255U) == 0);
}

TEST_CASE("Settlement ground: partial edge pages and invalid input remain bounded") {
    auto invalid = ground_site(4, 4);
    invalid.turn = std::numeric_limits<float>::quiet_NaN();
    auto distant = ground_site(-100, 5);
    auto huge = ground_site(4, 4);
    huge.size = std::numeric_limits<float>::infinity();
    const std::array sites{ground_site(16.9f, 16.9f), ground_site(0, 0), invalid, distant, huge};
    const SettlementGround ground = build_settlement_ground(sites, 17, 17);
    REQUIRE(ground.columns == 2);
    REQUIRE(ground.rows == 2);
    REQUIRE_FALSE(ground.texels.empty());
    CHECK((ground_sample(ground, 67, 67) & 255U) > 0);
    CHECK((ground_sample(ground, 0, 0) & 255U) > 0);
    CHECK(at(ground, 4, 4) == 0);
    CHECK(ground_sample(ground, 68, 68) == 0);
    CHECK(ground.texels.size() == static_cast<std::size_t>(ground.atlas_width) * ground.atlas_height);
}

TEST_CASE("Settlement ground: page budget rejects whole remote stamps without allocating another atlas") {
    std::vector<BuildingSite> sites;
    for (std::uint32_t i = 0; i <= kGroundMaxPages; ++i) {
        sites.push_back(ground_site(8.0f + static_cast<float>(i % 65U) * 48.0f,
                                    8.0f + static_cast<float>(i / 65U) * 48.0f));
    }
    const SettlementGround ground = build_settlement_ground(sites, 3120, 3072);
    CHECK(static_cast<std::size_t>(std::count_if(ground.pages.begin(), ground.pages.end(), [](auto page) {
              return page != 0;
          })) == kGroundMaxPages);
    CHECK(ground.texels.size() <= static_cast<std::size_t>(kGroundMaxPages) * kGroundPage * kGroundPage);
    CHECK(*std::max_element(ground.pages.begin(), ground.pages.end()) == kGroundMaxPages);
    CHECK(at(ground, sites.back().x, sites.back().y) == 0);
    CHECK((at(ground, sites.front().x, sites.front().y) & 255U) > 0);
}
