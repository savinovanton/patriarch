#pragma once

#include <cstdint>

namespace pat::engine {

enum class PrecipitationKind : std::uint32_t { Snow, Rain, Drizzle };

/// The vertex shader visits a cubic grid and takes one particle out of every x_stride cells along x.
struct PrecipitationGrid {
    static constexpr std::uint32_t kSide = 12;
    std::uint32_t x_stride = 1;

    [[nodiscard]] constexpr std::uint32_t instance_count() const noexcept {
        return kSide * kSide * (kSide / x_stride);
    }
};

[[nodiscard]] constexpr PrecipitationGrid precipitation_grid(PrecipitationKind kind,
                                                             bool half_density) noexcept {
    const std::uint32_t stride = kind == PrecipitationKind::Drizzle ? 2U : 1U;
    return PrecipitationGrid{stride * (half_density ? 2U : 1U)};
}

}  // namespace pat::engine
