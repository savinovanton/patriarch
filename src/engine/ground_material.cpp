#include "pat/engine/ground_material.hpp"

#include "pat/core/rng.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numeric>

namespace pat::engine {
namespace {

constexpr int kSize = static_cast<int>(kGroundMaterialSize);
constexpr float kTau = 6.28318530718f;
using Field = std::vector<float>;

std::size_t wrapped_index(int x, int y) {
    const auto u = static_cast<unsigned>(x) & (kGroundMaterialSize - 1U);
    const auto v = static_cast<unsigned>(y) & (kGroundMaterialSize - 1U);
    return static_cast<std::size_t>(v * kGroundMaterialSize + u);
}

float unit(core::Pcg32& rng) {
    return static_cast<float>(rng.next_u32() >> 8U) * (1.0f / 16777216.0f);
}

float fade(float t) {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

// A periodic lattice with smooth first and second derivatives; no independent per-pixel noise.
// A small, periodic domain warp breaks up the alignment of the noise octaves.
void add_soil_octave(Field& height, core::Pcg32& rng, int cells, float amplitude) {
    Field lattice(static_cast<std::size_t>(cells * cells));
    for (float& v : lattice) {
        v = unit(rng) - 0.5f;
    }
    const auto at = [&lattice, cells](int x, int y) {
        const int u = (x % cells + cells) % cells;
        const int v = (y % cells + cells) % cells;
        return lattice[static_cast<std::size_t>(v * cells + u)];
    };
    for (int y = 0; y < kSize; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(kSize);
        for (int x = 0; x < kSize; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(kSize);
            const float px = u * static_cast<float>(cells) + 0.31f * std::sin(kTau * (v * 2.0f + u));
            const float py = v * static_cast<float>(cells) + 0.27f * std::sin(kTau * (u * 3.0f - v));
            const int ix = static_cast<int>(std::floor(px));
            const int iy = static_cast<int>(std::floor(py));
            const float tx = fade(px - static_cast<float>(ix));
            const float ty = fade(py - static_cast<float>(iy));
            height[wrapped_index(x, y)] +=
                amplitude * std::lerp(std::lerp(at(ix, iy), at(ix + 1, iy), tx),
                                      std::lerp(at(ix, iy + 1), at(ix + 1, iy + 1), tx),
                                      ty);
        }
    }
}

// Stamps operate on a torus, including the off-centre shadows: no special border strip or seam blur.
void soil_pebbles(Field& height, core::Pcg32& rng) {
    for (int pebble = 0; pebble < 3400; ++pebble) {
        const float cx = unit(rng) * static_cast<float>(kSize);
        const float cy = unit(rng) * static_cast<float>(kSize);
        const float rx = 0.85f + 2.4f * unit(rng);
        const float ry = rx * (0.55f + 0.7f * unit(rng));
        const float relief = (0.045f + 0.14f * unit(rng)) * (pebble % 5 == 0 ? -0.65f : 1.0f);
        const int radius = static_cast<int>(std::ceil(std::max(rx, ry)));
        const int ix = static_cast<int>(cx);
        const int iy = static_cast<int>(cy);
        for (int y = iy - radius; y <= iy + radius; ++y) {
            for (int x = ix - radius; x <= ix + radius; ++x) {
                const float dx = (static_cast<float>(x) + 0.5f - cx) / rx;
                const float dy = (static_cast<float>(y) + 0.5f - cy) / ry;
                const float cap = std::max(0.0f, 1.0f - dx * dx - dy * dy);
                height[wrapped_index(x, y)] += relief * cap * cap;
            }
        }
    }
}

void grass_blade(
    Field& grass, float cx, float cy, float angle, float length, float width, float bend, float strength) {
    const float ax = std::cos(angle);
    const float ay = std::sin(angle);
    const int radius = static_cast<int>(std::ceil(length + std::abs(bend) + 2.0f));
    const int ix = static_cast<int>(cx);
    const int iy = static_cast<int>(cy);
    for (int y = iy - radius; y <= iy + radius; ++y) {
        for (int x = ix - radius; x <= ix + radius; ++x) {
            const float dx = static_cast<float>(x) + 0.5f - cx;
            const float dy = static_cast<float>(y) + 0.5f - cy;
            const float t = (dx * ax + dy * ay) / length;
            if (t <= 0.0f || t >= 1.0f) {
                continue;
            }
            const float across = -dx * ay + dy * ax - bend * t * t;
            const float taper = width * (1.0f - 0.72f * t);
            const float bright = std::max(0.0f, 1.0f - std::abs(across) / taper);
            const float shadow = std::max(0.0f, 1.0f - std::abs(across - taper * 1.6f) / (taper * 1.5f));
            const float envelope = std::min(t * 7.0f, 1.0f) * (1.0f - t * t);
            grass[wrapped_index(x, y)] += strength * envelope * (bright - shadow * 0.65f);
        }
    }
}

void grass_tufts(Field& grass, core::Pcg32& rng) {
    for (int tuft = 0; tuft < 2300; ++tuft) {
        const float cx = unit(rng) * static_cast<float>(kSize);
        const float cy = unit(rng) * static_cast<float>(kSize);
        const float direction = unit(rng) * kTau;
        const float vigour = unit(rng);
        const int blades = 3 + static_cast<int>(rng.bounded(3));
        for (int blade = 0; blade < blades; ++blade) {
            const float angle = direction + (unit(rng) - 0.5f) * 2.6f;
            const float length = 3.0f + unit(rng) * (4.0f + vigour * 5.0f);
            const float width = 0.8f + unit(rng) * 0.75f;
            const float bend = (unit(rng) - 0.5f) * 3.5f;
            const float strength = 0.13f + unit(rng) * 0.18f;
            grass_blade(grass, cx, cy, angle, length, width, bend, strength);
        }
    }
}

std::uint32_t quantize(float v) {
    return static_cast<std::uint32_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
}

}  // namespace

std::vector<std::uint32_t> build_ground_material() {
    // Reuse the core PCG generator and the canopy texture's wrapped central differences.
    core::Pcg32 rng(1018, 41);
    const std::size_t count = static_cast<std::size_t>(kSize * kSize);
    Field height(count, 0.0f);
    Field grass(count, 0.0f);
    constexpr std::array<int, 6> kCells{4, 8, 16, 32, 64, 128};
    constexpr std::array<float, 6> kAmplitude{0.16f, 0.15f, 0.15f, 0.12f, 0.085f, 0.045f};
    for (std::size_t i = 0; i < kCells.size(); ++i) {
        add_soil_octave(height, rng, kCells[i], kAmplitude[i]);
    }
    soil_pebbles(height, rng);
    grass_tufts(grass, rng);
    const float height_mean =
        static_cast<float>(std::accumulate(height.begin(), height.end(), 0.0) / static_cast<double>(count));
    const float grass_mean =
        static_cast<float>(std::accumulate(grass.begin(), grass.end(), 0.0) / static_cast<double>(count));
    std::vector<std::uint32_t> texels(count);
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const std::size_t i = wrapped_index(x, y);
            const float du = 2.5f * (height[wrapped_index(x + 1, y)] - height[wrapped_index(x - 1, y)]);
            const float dv = 2.5f * (height[wrapped_index(x, y + 1)] - height[wrapped_index(x, y - 1)]);
            const auto r = quantize((128.0f + 127.0f * std::clamp(du, -1.0f, 1.0f)) / 255.0f);
            const auto g = quantize((128.0f + 127.0f * std::clamp(dv, -1.0f, 1.0f)) / 255.0f);
            const auto b = quantize(0.5f + height[i] - height_mean);
            const auto a = quantize(0.5f + std::clamp(grass[i] - grass_mean, -0.46f, 0.46f));
            texels[i] = r | (g << 8U) | (b << 16U) | (a << 24U);
        }
    }
    return texels;
}

}  // namespace pat::engine
