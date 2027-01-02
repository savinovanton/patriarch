#pragma once

#include "pat/engine/dpi.hpp"

#include <cstdint>
#include <filesystem>
#include <vector>

namespace pat::engine {

/// Decodes PNG/JPEG and other WIC-supported files into premultiplied RGBA8. On failure the outputs
/// are unchanged. Thread-local COM ownership is balanced; no SDL or RmlUi state is involved.
[[nodiscard]] bool
decode_image_file(const std::filesystem::path& path, std::vector<std::uint8_t>& pixels, PixelSize& size);

}  // namespace pat::engine
