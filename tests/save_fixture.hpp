#pragma once

#include "pat/core/compress.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <utility>
#include <vector>

namespace pat::test {

inline std::filesystem::path save_fixture_directory() {
    return std::filesystem::path(PATRIARCH_TEST_DATA_DIR) / "saves";
}

/// A v1 file has no summary. Read its original world schema from the decompressed payload.
inline std::vector<std::uint8_t> legacy_save_payload(std::span<const std::uint8_t> bytes) {
    const auto info = sim::read_save_summary(bytes);
    REQUIRE(info.has_value());
    REQUIRE(info.value().format_version == sim::kSaveFormatVersionLegacy);
    auto payload = core::decompress(bytes.subspan(sim::kSaveHeaderSizeV1),
                                    static_cast<std::size_t>(info.value().uncompressed_size));
    REQUIRE(payload.has_value());
    return std::move(payload).value();
}

}  // namespace pat::test
