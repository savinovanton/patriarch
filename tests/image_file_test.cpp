#include "pat/engine/image_file.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <vector>

TEST_CASE("Image file: a failed decode preserves both caller outputs") {
    const std::vector<std::uint8_t> original{11, 22, 33, 44};
    auto pixels = original;
    pat::engine::PixelSize size{123, 456};
    CHECK_FALSE(pat::engine::decode_image_file("missing-launch-image.jpg", pixels, size));
    CHECK(pixels == original);
    CHECK(size == pat::engine::PixelSize{123, 456});
}

#ifdef _WIN32
TEST_CASE("Image file: the launch panorama decodes as opaque premultiplied RGBA") {
    const auto path =
        std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui/patriarch/art/dynasty_legacy_panorama.jpg";
    std::vector<std::uint8_t> pixels;
    pat::engine::PixelSize size;
    REQUIRE(pat::engine::decode_image_file(path, pixels, size));
    REQUIRE(size.w > 0);
    REQUIRE(size.h > 0);
    REQUIRE(pixels.size() == static_cast<std::size_t>(size.w) * static_cast<std::size_t>(size.h) * 4);
    // Sample one row of a real JPEG; WIC must supply opaque alpha, not uninitialized DIB padding.
    for (int x = 0; x < size.w; ++x) {
        CHECK(pixels[static_cast<std::size_t>(x) * 4 + 3] == 255);
    }
}
#endif
