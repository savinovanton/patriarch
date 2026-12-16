#include "pat/engine/ground_material.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace {

int channel(std::uint32_t texel, unsigned c) {
    return static_cast<int>((texel >> (8U * c)) & 255U);
}

}  // namespace

TEST_CASE("ground material: deterministic, balanced detail with continuous wrapped slopes") {
    using namespace pat::engine;
    const auto texels = build_ground_material();
    REQUIRE(texels.size() == static_cast<std::size_t>(kGroundMaterialSize) * kGroundMaterialSize);
    CHECK(texels == build_ground_material());
    const int size = static_cast<int>(kGroundMaterialSize);
    const auto at = [&texels, size](int x, int y, unsigned c) {
        const int u = (x + size) % size;
        const int v = (y + size) % size;
        return channel(texels[static_cast<std::size_t>(v * size + u)], c);
    };
    for (unsigned c = 0; c < 4; ++c) {
        CAPTURE(c);
        double sum = 0.0;
        double square = 0.0;
        std::array<double, 2> interior{};
        std::array<double, 2> seam{};
        int minimum = 255;
        int maximum = 0;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const int v = at(x, y, c);
                sum += v;
                square += static_cast<double>(v) * v;
                minimum = std::min(minimum, v);
                maximum = std::max(maximum, v);
                const double dx = at(x + 1, y, c) - v;
                const double dy = at(x, y + 1, c) - v;
                (x == size - 1 ? seam[0] : interior[0]) += dx * dx;
                (y == size - 1 ? seam[1] : interior[1]) += dy * dy;
            }
        }
        const double count = static_cast<double>(texels.size());
        const double mean = sum / count;
        const double variance = square / count - mean * mean;
        CHECK(mean > 123.0);
        CHECK(mean < 132.0);
        CHECK(maximum - minimum > 30);
        CHECK(variance > 5.0);
        CHECK(variance < 1600.0);
        // First/last texels are neighbours, not duplicates. The wrap must look like an ordinary step.
        for (unsigned axis = 0; axis < 2; ++axis) {
            CAPTURE(axis);
            const double interior_rms = std::sqrt(interior[axis] / (count - size));
            const double seam_rms = std::sqrt(seam[axis] / size);
            CHECK(seam_rms < 2.5 * interior_rms + 1.0);
        }
    }
    // RG must describe B across both tile boundaries, with only 8-bit rounding error.
    // Encoding scale: 127 * 2.5 / 255 per quantized height step (positive U/V derivatives).
    constexpr double kSlopeScale = 127.0 * 2.5 / 255.0;
    for (int t = 0; t < size; ++t) {
        for (const int edge : std::array{0, size - 1}) {
            const double du = kSlopeScale * (at(edge + 1, t, 2) - at(edge - 1, t, 2));
            const double dv = kSlopeScale * (at(t, edge + 1, 2) - at(t, edge - 1, 2));
            CHECK(std::abs(at(edge, t, 0) - 128.0 - du) < 2.0);
            CHECK(std::abs(at(t, edge, 1) - 128.0 - dv) < 2.0);
        }
    }
}
