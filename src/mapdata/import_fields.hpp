#pragma once

// Internal helpers of the stage-2 readers (map_import.cpp, province_zones.cpp, physical_fixes.cpp):
// typed members of the JSON descriptors and the plain rasters next to them. Not installed.

#include "pat/core/file_io.hpp"
#include "pat/core/json_reader.hpp"
#include "pat/core/result.hpp"
#include "pat/mapdata/map_import.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "layer_codec.hpp"

namespace pat::mapdata::import_fields {

/// An integer member that fits T.
template <class T>
bool get_int(const core::JsonValue& object, std::string_view key, T& out) {
    const core::JsonValue* v = object.find(key);
    const auto i = v != nullptr ? v->as_i64() : std::nullopt;
    if (!i || !std::in_range<T>(*i)) {
        return false;
    }
    out = static_cast<T>(*i);
    return true;
}

/// A string member; null is accepted (as "") when `nullable`.
inline bool
get_string(const core::JsonValue& object, std::string_view key, std::string& out, bool nullable = false) {
    const core::JsonValue* v = object.find(key);
    if (v == nullptr) {
        return false;
    }
    if (v->is_null() && nullable) {
        out.clear();
        return true;
    }
    if (!v->is_string()) {
        return false;
    }
    out = v->text;
    return true;
}

/// An array member whose items are all strings (empty is fine).
inline bool
get_string_list(const core::JsonValue& object, std::string_view key, std::vector<std::string>& out) {
    const core::JsonValue* v = object.find(key);
    if (v == nullptr || !v->is_array()) {
        return false;
    }
    out.clear();
    for (const core::JsonValue& item : v->items) {
        if (!item.is_string()) {
            return false;
        }
        out.push_back(item.text);
    }
    return true;
}

/// A key of [a-z0-9-], 1..max characters.
inline bool key_ok(std::string_view key, std::size_t max) {
    return !key.empty() && key.size() <= max && std::ranges::all_of(key, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
    });
}

/// A file name from a descriptor: a plain name inside the descriptor's directory.
inline bool plain_file_name(const std::string& name) {
    return !name.empty() && name != "." && name != ".." && name.find_first_of("/\\:") == std::string::npos;
}

/// The bytes of `dir / name`, which must be exactly `expected` long (kIo, kRasterSize).
inline core::Result<std::vector<std::uint8_t>, core::Error>
read_raster(const std::filesystem::path& dir, const std::string& name, std::size_t expected) {
    using R = core::Result<std::vector<std::uint8_t>, core::Error>;
    auto bytes = core::read_file_bytes(dir / name);
    if (!bytes) {
        return R::err(codec::make_error(import_error::kIo, "cannot read " + (dir / name).string()));
    }
    if (bytes.value().size() != expected) {
        return R::err(codec::make_error(import_error::kRasterSize,
                                        name + ": " + std::to_string(bytes.value().size()) +
                                            " bytes, expected " + std::to_string(expected)));
    }
    return R::ok(std::move(bytes).value());
}

/// The "provenance" object of a stage-2 descriptor (stage1.json, physical_fixes.json): manifest_version,
/// sources with their files (sha256 as 64 hex digits, or null: stays all zeros and counts in
/// `unverified`) and steps (params_hash as "0x" + 16 hex digits); other members are ignored. Errors
/// carry `error_code` and start with `file`. Defined in map_import.cpp.
core::Result<Provenance, core::Error>
parse_provenance(const core::JsonValue& j, std::size_t& unverified, int error_code, std::string_view file);

}  // namespace pat::mapdata::import_fields
