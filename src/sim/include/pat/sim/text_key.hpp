#pragma once

#include <cstdint>
#include <span>
#include <string_view>

namespace pat::sim {

/// A stable numeric code and its localization key (denials, reasons, breakdown nodes of one system).
struct TextKey {
    std::uint16_t code;
    std::string_view key;
};

/// The key of `code`, empty when the table has no such code.
[[nodiscard]] constexpr std::string_view text_key(std::span<const TextKey> entries,
                                                  std::uint16_t code) noexcept {
    for (const auto& entry : entries) {
        if (entry.code == code)
            return entry.key;
    }
    return {};
}

}  // namespace pat::sim
