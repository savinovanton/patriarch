#pragma once

#include <charconv>
#include <cstddef>
#include <optional>
#include <string_view>

namespace pat::ui::detail {

/// Reject negative, overflowing or stale action indexes before touching a row.
inline std::optional<std::size_t>
parse_row(std::string_view command, std::string_view prefix, std::size_t limit) {
    if (!command.starts_with(prefix))
        return {};
    command.remove_prefix(prefix.size());
    std::size_t value = 0;
    const auto* end = command.data() + command.size();
    const auto result = std::from_chars(command.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end || value >= limit)
        return {};
    return value;
}

}  // namespace pat::ui::detail
