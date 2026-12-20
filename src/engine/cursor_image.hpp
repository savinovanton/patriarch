#pragma once

#include <lunasvg.h>

#include <filesystem>

namespace pat::engine::detail {

// The two cursor SVGs share a tip at the upper left. SDL places the hit point
// inside the dark outline, one pixel in from its antialiased edge.
inline constexpr int kCursorHotspot = 1;

[[nodiscard]] lunasvg::Bitmap load_cursor_bitmap(const std::filesystem::path& path);

}  // namespace pat::engine::detail
