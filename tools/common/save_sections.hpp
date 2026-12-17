#pragma once

#include "pat/core/bytes.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace pat::save_tools {

struct SectionView {
    std::uint16_t id;
    std::uint16_t version;
    std::span<const std::uint8_t> body;
    std::size_t header_bytes;
};

struct SectionLayout {
    std::size_t core_end;
    std::size_t count_at;
    std::size_t end;
    std::vector<SectionView> rows;
};

/// Locate the extension block of a world with schema >= 2. Views borrow the original bytes.
/// This inspects framing only and allows bytes after the world, such as pending commands.
[[nodiscard]] inline std::optional<SectionLayout> locate_sections(std::span<const std::uint8_t> bytes) {
    core::ByteReader in(bytes);
    if (in.u32() < 2) {
        return std::nullopt;
    }
    const auto skip_rows = [&in](std::uint32_t count, std::size_t row_bytes) {
        if (!in.can_hold(count, row_bytes)) {
            in.fail();
            return;
        }
        (void)in.bytes(std::size_t{count} * row_bytes);
    };

    (void)in.i32();           // date
    (void)in.i64();           // tick
    (void)in.u64();           // master seed
    skip_rows(in.u32(), 24);  // RNG streams
    const auto dynasties = in.u32();
    skip_rows(dynasties, 12);
    for (std::uint32_t i = 0; i < dynasties && in.ok(); ++i) {
        skip_rows(in.u32(), 4);  // members
        skip_rows(in.u32(), 4);  // owned provinces
    }
    skip_rows(in.u32(), 13);  // provinces
    const auto capacity = in.u32();
    skip_rows(capacity, 1);   // slot flags
    skip_rows(capacity, 4);   // slot generations
    skip_rows(in.u32(), 4);   // free slots
    skip_rows(capacity, 21);  // character records

    const auto core_end = in.position();
    (void)in.u32();  // world flags
    const auto count_at = in.position();
    const auto count = in.u16();
    if (!in.can_hold(count, 8)) {
        return std::nullopt;
    }

    SectionLayout layout{core_end, count_at, 0, {}};
    layout.rows.reserve(count);
    for (std::uint16_t i = 0; i < count; ++i) {
        const auto header_start = in.position();
        const auto id = in.u16();
        const auto version = in.u16();
        const auto length = in.u32();
        const auto header_bytes = in.position() - header_start;
        const auto body = in.bytes(length);
        if (!in.ok()) {
            return std::nullopt;
        }
        layout.rows.push_back({id, version, body, header_bytes});
    }
    layout.end = in.position();
    return layout;
}

}  // namespace pat::save_tools
