#include "pat/mapdata/vegetation.hpp"

#include "pat/mapdata/map_gen.hpp"
#include "pat/mapdata/nature_layer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <vector>

#include "parallel.hpp"

namespace pat::mapdata {

namespace {

using Densities = std::array<std::uint8_t, kVegetationCount>;

/// Shares (0..1, any sum) to densities whose sum is at most 255.
Densities to_densities(const std::array<float, kVegetationCount>& share) {
    std::array<int, kVegetationCount> v{};
    int sum = 0;
    for (std::size_t t = 0; t < kVegetationCount; ++t) {
        v[t] = static_cast<int>(std::lround(std::clamp(share[t], 0.0f, 1.0f) * 255.0f));
        sum += v[t];
    }
    Densities out{};
    for (std::size_t t = 0; t < kVegetationCount; ++t) {
        out[t] = static_cast<std::uint8_t>(sum > 255 ? v[t] * 255 / sum : v[t]);
    }
    return out;
}

/// Pools per-pixel densities into cells of 2^shift pixels; fn(x, y, i) gives a pixel's densities
/// (their sum at most 255). Cell rows are independent, so the result does not depend on `threads`.
template <class Fn>
VegetationLayer pool(std::uint32_t w, std::uint32_t h, std::uint8_t shift, unsigned threads, Fn&& fn) {
    VegetationLayer out;
    out.shift = shift;
    const std::uint32_t cw = region_raster_extent(w, shift);
    const std::uint32_t ch = region_raster_extent(h, shift);
    for (std::vector<std::uint8_t>& d : out.density) {
        d.assign(static_cast<std::size_t>(cw) * ch, 0);
    }
    parallel::parallel_rows(
        ch, parallel::resolve_threads(threads), [&](std::uint32_t row0, std::uint32_t row1) {
            std::vector<std::uint32_t> sum(static_cast<std::size_t>(cw) * kVegetationCount);
            for (std::uint32_t cy = row0; cy < row1; ++cy) {
                std::fill(sum.begin(), sum.end(), 0U);
                const std::uint32_t y0 = cy << shift;
                const std::uint32_t y1 = std::min(h, (cy + 1U) << shift);
                for (std::uint32_t y = y0; y < y1; ++y) {
                    for (std::uint32_t x = 0; x < w; ++x) {
                        const Densities d = fn(x, y, static_cast<std::size_t>(y) * w + x);
                        std::uint32_t* s = &sum[static_cast<std::size_t>(x >> shift) * kVegetationCount];
                        for (std::size_t t = 0; t < kVegetationCount; ++t) {
                            s[t] += d[t];
                        }
                    }
                }
                for (std::uint32_t cx = 0; cx < cw; ++cx) {
                    const std::uint32_t x0 = cx << shift;
                    const std::uint32_t x1 = std::min(w, (cx + 1U) << shift);
                    const std::uint32_t count = (x1 - x0) * (y1 - y0);
                    const std::size_t cell = static_cast<std::size_t>(cy) * cw + cx;
                    for (std::size_t t = 0; t < kVegetationCount; ++t) {
                        out.density[t][cell] = static_cast<std::uint8_t>(
                            sum[static_cast<std::size_t>(cx) * kVegetationCount + t] / count);
                    }
                }
            }
        });
    return out;
}

float unit_noise(float x, float y, std::uint32_t seed, int octaves) {
    return std::clamp(0.5f + 0.5f * generated_noise(x, y, seed, octaves), 0.0f, 1.0f);
}

}  // namespace

VegetationLayer generate_vegetation(const MapData& map, const VegetationParams& params) {
    const std::uint32_t w = map.width;
    const std::uint32_t h = map.height;
    const auto seed = static_cast<std::uint32_t>(params.seed ^ (params.seed >> 32U)) * 2654435761U + 0x7E6EU;
    const float metres = static_cast<float>(map.metres_per_unit_milli) / 1000.0f;

    return pool(w, h, params.shift, params.threads, [&](std::uint32_t x, std::uint32_t y, std::size_t i) {
        if (!map.is_land(i)) {
            return Densities{};
        }
        const auto m = static_cast<Material>(map.materials[i]);
        const float north = 1.0f - (static_cast<float>(y) + 0.5f) / static_cast<float>(h);  // 1 = top row
        const float fx = static_cast<float>(x);
        const float fy = static_cast<float>(y);
        const float patch = unit_noise(fx / 96.0f, fy / 96.0f, seed, 3);        // clearings, fields
        const float detail = unit_noise(fx / 24.0f, fy / 24.0f, seed + 1U, 2);  // density of the stand
        const float wet = unit_noise(fx / 40.0f, fy / 40.0f, seed + 2U, 3);     // where bogs lie

        // Bogs: low and flat ground, more of them in the north.
        const int hv = map.heights[i];
        int relief = 0;
        const auto neighbour = [&](std::uint32_t nx, std::uint32_t ny) {
            relief = std::max(
                relief, std::abs(static_cast<int>(map.heights[static_cast<std::size_t>(ny) * w + nx]) - hv));
        };
        neighbour(x > 0 ? x - 1 : x, y);
        neighbour(x + 1 < w ? x + 1 : x, y);
        neighbour(x, y > 0 ? y - 1 : y);
        neighbour(x, y + 1 < h ? y + 1 : y);
        const float elevation_m = static_cast<float>(hv - static_cast<int>(map.sea_level)) * metres;
        const float slope_m = static_cast<float>(relief) * metres;
        const float lowland = std::clamp((300.0f - elevation_m) / 200.0f, 0.0f, 1.0f);
        const float flat = std::clamp((20.0f - slope_m) / 16.0f, 0.0f, 1.0f);
        float bog = lowland * flat * std::clamp(wet * 1.6f - 0.5f, 0.0f, 1.0f) * (0.5f + 0.5f * north) * 0.9f;

        float woods = 0.0f;
        float farmland = 0.0f;
        float conifer_share = std::clamp(0.25f + 0.65f * north + 0.35f * (patch - 0.5f), 0.1f, 0.95f);
        switch (m) {
            case Material::Forest:
                farmland = std::max(0.0f, patch - 0.75f) * 0.8f;
                woods = (0.80f + 0.15f * detail) * (1.0f - farmland);
                break;
            case Material::Plains:
                farmland = std::clamp(0.15f + 0.75f * patch, 0.0f, 0.85f) * (1.0f - 0.6f * north);
                woods = (1.0f - farmland) * 0.6f * detail;
                conifer_share *= 0.6f;
                break;
            case Material::Steppe:
                farmland = std::clamp(patch * 0.6f - 0.1f, 0.0f, 0.5f);
                woods = detail > 0.75f ? 0.25f : 0.03f;  // birch groves (kolki)
                conifer_share = 0.05f;
                bog *= 0.3f;
                break;
            case Material::Hills:
                farmland = std::max(0.0f, patch - 0.6f) * 0.5f;
                woods = 0.55f + 0.25f * detail;
                conifer_share = std::clamp(conifer_share + 0.15f, 0.1f, 0.95f);
                bog = 0.0f;
                break;
            case Material::Tundra:
                bog = 0.25f + 0.45f * wet;
                woods = 0.05f * detail;
                conifer_share = 0.0f;
                break;
            case Material::Rock:
                woods = 0.1f * detail;
                conifer_share = 1.0f;
                bog = 0.0f;
                break;
            default:  // beach, snow (and water materials on land never happen)
                return Densities{};
        }
        const float dry = 1.0f - bog;
        return to_densities(
            {woods * conifer_share * dry, woods * (1.0f - conifer_share) * dry, farmland * dry, bog});
    });
}

VegetationLayer vegetation_from_planes(std::uint32_t width,
                                       std::uint32_t height,
                                       std::span<const std::uint8_t> planes,
                                       std::span<const std::uint8_t> land,
                                       std::uint8_t shift,
                                       unsigned threads) {
    const std::size_t n = static_cast<std::size_t>(width) * height;
    return pool(width, height, shift, threads, [&](std::uint32_t, std::uint32_t, std::size_t i) {
        if (land[i] == 0) {
            return Densities{};
        }
        Densities d{};
        unsigned sum = 0;
        for (std::size_t t = 0; t < kVegetationCount; ++t) {
            d[t] = planes[t * n + i];
            sum += d[t];
        }
        if (sum > 255U) {  // rounding of the stage-1 averages
            for (std::uint8_t& v : d) {
                v = static_cast<std::uint8_t>(v * 255U / sum);
            }
        }
        return d;
    });
}

}  // namespace pat::mapdata
