#pragma once

#include <cstdint>
#include <vector>

namespace pat::engine {

inline constexpr std::uint32_t kGroundMaterialSize = 512;

/// Tileable, deterministic RGBA8 UNORM ground detail, with R in the least significant byte.
/// RG: positive height derivatives along texture U/V, signed about 128/255 (scale 127/255).
/// B: soil height/brightness; A: grass blade light/shadow. Both have mean approximately 0.5.
/// Wrap sampling is required. Generate ordinary filtered mip levels for all four channels.
[[nodiscard]] std::vector<std::uint32_t> build_ground_material();

}  // namespace pat::engine
