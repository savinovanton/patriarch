#pragma once

#include <cstdint>
#include <filesystem>
#include <span>

namespace pat::engine {

/// Writes an RGBA8 frame (as IRenderer::capture() returns it; the alpha channel is dropped) as an RGB PNG
/// file. On Windows the file is compressed by the Windows Imaging Component, elsewhere the stored
/// (uncompressed) writer of pat::core is used. The same pixels always give the same bytes. Returns false
/// when the size does not match the data or the file cannot be written.
[[nodiscard]] bool write_png_file(const std::filesystem::path& path,
                                  std::uint32_t width,
                                  std::uint32_t height,
                                  std::span<const std::uint8_t> rgba);

}  // namespace pat::engine
