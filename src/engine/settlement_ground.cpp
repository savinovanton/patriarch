#include "pat/engine/settlement_ground.hpp"

#include "pat/core/rng.hpp"
#include "pat/engine/math.hpp"
#include "pat/engine/sky.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace pat::engine {
namespace {

constexpr int kInterior = static_cast<int>(kGroundTile * kGroundSamples);
constexpr std::size_t kMaxIndexEntries = 4U * 1024U * 1024U;
constexpr std::size_t kMaxSites = 65536;
constexpr float kNeighborRange = 4.0f;

struct Plot {
    Vec3 position;
    float turn;
    float size;
    float stretch;
    float seed;
    BuildingKind kind;
};

struct Stamp {
    Vec3 centre;
    float cosine;
    float sine;
    float rx;
    float ry;
    float seed;
    bool path = false;
    bool paving = false;
    bool accepted = false;
};

struct SampleBounds {
    int x0;
    int y0;
    int x1;
    int y1;
};

bool house(BuildingKind kind) {
    return kind == BuildingKind::Izba || kind == BuildingKind::RaisedIzba;
}

bool public_building(BuildingKind kind) {
    return kind == BuildingKind::Cathedral || kind == BuildingKind::TownCathedral ||
           kind == BuildingKind::Church || kind == BuildingKind::TentChurch ||
           kind == BuildingKind::WoodChapel;
}

float lattice(int x, int y, std::uint64_t seed) {
    std::uint64_t state =
        (static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) << 32U) | static_cast<std::uint32_t>(y);
    state ^= seed;
    return static_cast<float>(core::split_mix64_next(state) >> 40U) / 16777215.0f;
}

// Continuous world-space variation: a stamp and its gutter samples use identical edge roughness.
float edge_noise(float x, float y, float seed) {
    const float px = x * 1.8f;
    const float py = y * 1.8f;
    const int ix = static_cast<int>(std::floor(px));
    const int iy = static_cast<int>(std::floor(py));
    const float tx = smoothstep(0.0f, 1.0f, px - static_cast<float>(ix));
    const float ty = smoothstep(0.0f, 1.0f, py - static_cast<float>(iy));
    const auto key = static_cast<std::uint64_t>(seed * 65535.0f);
    const float a = std::lerp(lattice(ix, iy, key), lattice(ix + 1, iy, key), tx);
    const float b = std::lerp(lattice(ix, iy + 1, key), lattice(ix + 1, iy + 1, key), tx);
    return std::lerp(a, b, ty) - 0.5f;
}

std::uint32_t byte(float value) {
    return static_cast<std::uint32_t>(std::clamp(value * 255.0f + 0.5f, 0.0f, 255.0f));
}

std::uint32_t sample(const Stamp& stamp, float x, float y) {
    const float dx = x - stamp.centre.x;
    const float dy = y - stamp.centre.y;
    const float u = std::abs(dx * stamp.cosine + dy * stamp.sine);
    const float v = std::abs(-dx * stamp.sine + dy * stamp.cosine);
    const float noise = edge_noise(x, y, stamp.seed);
    if (stamp.path) {
        const float d = std::hypot(std::max(u - stamp.rx, 0.0f), v) / stamp.ry + noise * 0.35f;
        const float track = 1.0f - smoothstep(0.25f, 1.25f, d);
        const float verge = (1.0f - smoothstep(0.7f, 1.65f, d)) * 0.30f;
        return (byte(track * 0.90f) << 8U) | (byte(verge) << 24U);
    }
    // A softened, irregular rectangular plot, rather than a disk around an instance centre.
    const float a = u / stamp.rx;
    const float b = v / stamp.ry;
    const float d = std::max(a, b) + 0.12f * std::min(a, b) + noise * 0.24f;
    const float yard = 1.0f - smoothstep(0.62f, 1.20f, d);
    const float paving = stamp.paving ? 1.0f - smoothstep(0.58f, 1.05f, d) : 0.0f;
    const float fringe = smoothstep(0.55f, 0.95f, d) * (1.0f - smoothstep(1.05f, 1.65f, d));
    return byte(yard) | (byte(paving * 0.92f) << 16U) | (byte(fringe * 0.72f) << 24U);
}

SampleBounds bounds(const Stamp& stamp, std::uint32_t width, std::uint32_t height) {
    const float rx = stamp.path ? stamp.rx + 1.9f * stamp.ry : stamp.rx * 1.9f;
    const float ry = stamp.ry * 1.9f;
    const float ex = std::abs(stamp.cosine) * rx + std::abs(stamp.sine) * ry;
    const float ey = std::abs(stamp.sine) * rx + std::abs(stamp.cosine) * ry;
    const int last_x = static_cast<int>(width * kGroundSamples) - 1;
    const int last_y = static_cast<int>(height * kGroundSamples) - 1;
    return {std::clamp(static_cast<int>(std::floor((stamp.centre.x - ex) * kGroundSamples)), 0, last_x),
            std::clamp(static_cast<int>(std::floor((stamp.centre.y - ey) * kGroundSamples)), 0, last_y),
            std::clamp(static_cast<int>(std::ceil((stamp.centre.x + ex) * kGroundSamples)) - 1, 0, last_x),
            std::clamp(static_cast<int>(std::ceil((stamp.centre.y + ey) * kGroundSamples)) - 1, 0, last_y)};
}

Stamp yard(const Plot& plot) {
    float rx = 0.95f;
    float ry = 0.80f;
    const bool paved = plot.kind == BuildingKind::Cathedral || plot.kind == BuildingKind::TownCathedral;
    if (public_building(plot.kind)) {
        rx = paved ? 2.0f : 1.25f;
        ry = paved ? 1.65f : 1.10f;
    } else if (plot.kind == BuildingKind::StoneWall || plot.kind == BuildingKind::Palisade) {
        rx = 0.55f;
        ry = 0.36f;
    }
    return {plot.position,
            std::cos(plot.turn),
            std::sin(plot.turn),
            rx * plot.size * plot.stretch,
            ry * plot.size,
            plot.seed,
            false,
            paved,
            false};
}

void path_segment(std::vector<Stamp>& stamps, Vec3 from, Vec3 to, const Plot& plot) {
    const Vec3 delta = to - from;
    const float distance = length(delta);
    if (distance < 0.05f) {
        return;
    }
    stamps.push_back({(from + to) * 0.5f,
                      delta.x / distance,
                      delta.y / distance,
                      distance * 0.5f,
                      0.16f * std::clamp(plot.size, 0.75f, 1.5f),
                      plot.seed,
                      true,
                      false,
                      false});
}

void add_paths(std::vector<Stamp>& stamps, const std::vector<Plot>& plots) {
    using Cell = std::pair<int, int>;
    std::map<Cell, std::vector<std::size_t>> cells;
    const auto cell = [](Vec3 p) {
        return Cell{static_cast<int>(p.x / kNeighborRange), static_cast<int>(p.y / kNeighborRange)};
    };
    for (std::size_t i = 0; i < plots.size(); ++i) {
        if (house(plots[i].kind) || public_building(plots[i].kind)) {
            auto& bucket = cells[cell(plots[i].position)];
            if (bucket.size() < 128) {
                bucket.push_back(i);  // bound work even for malformed, coincident input
            }
        }
    }
    for (std::size_t i = 0; i < plots.size(); ++i) {
        const Plot& plot = plots[i];
        if (!house(plot.kind)) {
            continue;
        }
        const auto [cx, cy] = cell(plot.position);
        std::size_t nearest = plots.size();
        float best = kNeighborRange * kNeighborRange;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const auto found = cells.find({cx + dx, cy + dy});
                if (found == cells.end()) {
                    continue;
                }
                for (const std::size_t j : found->second) {
                    if (j == i) {
                        continue;
                    }
                    const Vec3 delta = plots[j].position - plot.position;
                    const float distance_sq = dot(delta, delta);
                    if (distance_sq > 0.25f && distance_sq < best) {
                        best = distance_sq;
                        nearest = j;
                    }
                }
            }
        }
        if (nearest == plots.size()) {
            continue;
        }
        const Vec3 to = plots[nearest].position;
        // Follow the house's street orientation, with a local corner; never fan out to a map marker.
        const Vec3 axis{std::cos(plot.turn), std::sin(plot.turn), 0.0f};
        const Vec3 corner = plot.position + axis * dot(to - plot.position, axis);
        path_segment(stamps, plot.position, corner, plot);
        path_segment(stamps, corner, to, plot);
    }
}

std::uint32_t merge(std::uint32_t a, std::uint32_t b) {
    std::uint32_t result = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        result |= std::max((a >> shift) & 255U, (b >> shift) & 255U) << shift;
    }
    return result;
}

}  // namespace

SettlementGround
build_settlement_ground(std::span<const BuildingSite> sites, std::uint32_t width, std::uint32_t height) {
    SettlementGround result;
    if (width == 0 || height == 0 || sites.empty()) {
        return result;
    }
    const std::uint32_t columns = (width - 1U) / kGroundTile + 1U;
    const std::uint32_t rows = (height - 1U) / kGroundTile + 1U;
    if (static_cast<std::uint64_t>(columns) * rows > kMaxIndexEntries) {
        return result;
    }
    std::vector<Plot> plots;
    for (const BuildingSite& site : sites.first(std::min(sites.size(), kMaxSites))) {
        if (!(std::isfinite(site.x) && std::isfinite(site.y) && std::isfinite(site.turn) &&
              std::isfinite(site.size) && std::isfinite(site.length) && std::isfinite(site.kind)) ||
            site.x < 0.0f || site.y < 0.0f || site.x >= static_cast<float>(width) ||
            site.y >= static_cast<float>(height) || site.size < 0.1f || site.size > 8.0f ||
            site.length < 0.1f || site.length > 64.0f || site.kind < 0.0f ||
            site.kind >= static_cast<float>(kBuildingKindCount)) {
            continue;
        }
        const auto kind = static_cast<BuildingKind>(static_cast<unsigned>(site.kind + 0.5f));
        if (kind == BuildingKind::Outskirts || kind == BuildingKind::Count) {
            continue;
        }
        plots.push_back({{site.x, site.y, 0.0f},
                         site.turn,
                         site.size,
                         site.length,
                         std::isfinite(site.seed) ? std::clamp(site.seed, 0.0f, 1.0f) : 0.0f,
                         kind});
    }
    std::vector<Stamp> stamps;
    stamps.reserve(plots.size() * 3);
    for (const Plot& plot : plots) {
        stamps.push_back(yard(plot));
    }
    add_paths(stamps, plots);
    result.columns = columns;
    result.rows = rows;
    result.pages.resize(static_cast<std::size_t>(columns) * rows);
    std::vector<std::pair<int, int>> occupied;
    // Discover genuinely occupied interiors first. Rasterization below writes directly into the final
    // atlas, avoiding a second atlas-sized temporary allocation. Reject a whole stamp at the page cap.
    for (Stamp& stamp : stamps) {
        const SampleBounds area = bounds(stamp, width, height);
        std::vector<std::pair<int, int>> needed;
        for (int ty = area.y0 / kInterior; ty <= area.y1 / kInterior; ++ty) {
            for (int tx = area.x0 / kInterior; tx <= area.x1 / kInterior; ++tx) {
                const auto index = static_cast<std::size_t>(ty) * columns + static_cast<unsigned>(tx);
                if (result.pages[index] != 0) {
                    continue;
                }
                bool nonzero = false;
                for (int y = std::max(area.y0, ty * kInterior);
                     y <= std::min(area.y1, (ty + 1) * kInterior - 1) && !nonzero;
                     ++y) {
                    for (int x = std::max(area.x0, tx * kInterior);
                         x <= std::min(area.x1, (tx + 1) * kInterior - 1);
                         ++x) {
                        if (sample(stamp,
                                   (static_cast<float>(x) + 0.5f) / kGroundSamples,
                                   (static_cast<float>(y) + 0.5f) / kGroundSamples) != 0) {
                            nonzero = true;
                            break;
                        }
                    }
                }
                if (nonzero) {
                    needed.emplace_back(tx, ty);
                }
            }
        }
        if (occupied.size() + needed.size() > kGroundMaxPages) {
            continue;
        }
        stamp.accepted = true;
        for (const auto& tile : needed) {
            occupied.push_back(tile);
            result
                .pages[static_cast<std::size_t>(tile.second) * columns + static_cast<unsigned>(tile.first)] =
                static_cast<std::uint32_t>(occupied.size());
        }
    }
    if (occupied.empty()) {
        return result;
    }
    const auto page_columns = static_cast<std::uint32_t>(std::min<std::size_t>(occupied.size(), 64));
    result.atlas_width = page_columns * kGroundPage;
    result.atlas_height =
        static_cast<std::uint32_t>((occupied.size() + page_columns - 1) / page_columns) * kGroundPage;
    result.texels.resize(static_cast<std::size_t>(result.atlas_width) * result.atlas_height);
    const auto atlas_index = [&](std::uint32_t page, int x, int y) {
        const std::uint32_t px = (page - 1U) % page_columns * kGroundPage + static_cast<unsigned>(x);
        const std::uint32_t py = (page - 1U) / page_columns * kGroundPage + static_cast<unsigned>(y);
        return static_cast<std::size_t>(py) * result.atlas_width + px;
    };
    for (const Stamp& stamp : stamps) {
        if (!stamp.accepted) {
            continue;
        }
        const SampleBounds area = bounds(stamp, width, height);
        for (int y = area.y0; y <= area.y1; ++y) {
            for (int x = area.x0; x <= area.x1; ++x) {
                const auto page = result.pages[static_cast<std::size_t>(y / kInterior) * columns +
                                               static_cast<unsigned>(x / kInterior)];
                if (page == 0) {
                    continue;
                }
                const auto value = sample(stamp,
                                          (static_cast<float>(x) + 0.5f) / kGroundSamples,
                                          (static_cast<float>(y) + 0.5f) / kGroundSamples);
                auto& texel = result.texels[atlas_index(page, x % kInterior + 1, y % kInterior + 1)];
                texel = merge(texel, value);
            }
        }
    }
    for (std::size_t i = 0; i < occupied.size(); ++i) {
        const auto [tx, ty] = occupied[i];
        for (int y = 0; y < static_cast<int>(kGroundPage); ++y) {
            for (int x = 0; x < static_cast<int>(kGroundPage); ++x) {
                if (x != 0 && y != 0 && x != kInterior + 1 && y != kInterior + 1) {
                    continue;
                }
                const int sx =
                    std::clamp(tx * kInterior + x - 1, 0, static_cast<int>(width * kGroundSamples) - 1);
                const int sy =
                    std::clamp(ty * kInterior + y - 1, 0, static_cast<int>(height * kGroundSamples) - 1);
                const auto source = result.pages[static_cast<std::size_t>(sy / kInterior) * columns +
                                                 static_cast<unsigned>(sx / kInterior)];
                const auto value =
                    source == 0 ? 0U
                                : result.texels[atlas_index(source, sx % kInterior + 1, sy % kInterior + 1)];
                result.texels[atlas_index(static_cast<std::uint32_t>(i + 1), x, y)] = value;
            }
        }
    }
    return result;
}

}  // namespace pat::engine
