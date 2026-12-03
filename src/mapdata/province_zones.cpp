#include "pat/mapdata/province_zones.hpp"

#include "pat/core/file_io.hpp"
#include "pat/core/hash_stream.hpp"
#include "pat/core/json_reader.hpp"
#include "pat/mapdata/map_import.hpp"
#include "pat/mapdata/pmd2_container.hpp"

#include <algorithm>
#include <limits>
#include <set>
#include <utility>

#include "layer_codec.hpp"
#include "raster_label.hpp"

namespace pat::mapdata {

namespace {

using core::Error;
using core::JsonValue;
using core::Result;

constexpr std::size_t kZoneKeyMax = 24;      ///< Leaves room for "-<n>" within the 32 of a province key.
constexpr std::size_t kProvinceKeyMax = 32;  ///< PTBL key limit (ADR-0007, decision #201).
constexpr const char* kUnclaimedKey = "unclaimed";
constexpr std::int32_t kColorJitter = 24;  ///< Largest shift of a channel from the zone colour.

Error zones_error(const std::string& what) {
    return codec::make_error(import_error::kBadZones, "zones: " + what);
}

bool key_ok(std::string_view key, std::size_t max) {
    return !key.empty() && key.size() <= max && std::ranges::all_of(key, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
    });
}

template <class T>
bool get_int(const JsonValue& object, std::string_view key, T& out) {
    const JsonValue* v = object.find(key);
    const auto i = v != nullptr ? v->as_i64() : std::nullopt;
    if (!i || !std::in_range<T>(*i)) {
        return false;
    }
    out = static_cast<T>(*i);
    return true;
}

bool get_string(const JsonValue& object, std::string_view key, std::string& out) {
    const JsonValue* v = object.find(key);
    if (v == nullptr || !v->is_string()) {
        return false;
    }
    out = v->text;
    return true;
}

bool plain_file_name(const std::string& name) {
    return !name.empty() && name != "." && name != ".." && name.find_first_of("/\\:") == std::string::npos;
}

std::uint64_t fnv1a(std::string_view text) {
    std::uint64_t h = 0xcbf29ce484222325ULL;
    for (const char c : text) {
        h ^= static_cast<std::uint8_t>(c);
        h *= 0x100000001b3ULL;
    }
    return h;
}

/// The zone colour shifted per channel by up to kColorJitter, chosen by the key.
std::uint32_t jitter(std::uint32_t rgb, std::string_view key) {
    const std::uint64_t h = fnv1a(key);
    std::uint32_t out = 0;
    for (int ch = 0; ch < 3; ++ch) {
        const auto base = static_cast<std::int32_t>((rgb >> (8 * ch)) & 0xFFU);
        const auto shift =
            static_cast<std::int32_t>((h >> (16 * ch)) % (2 * kColorJitter + 1)) - kColorJitter;
        out |= static_cast<std::uint32_t>(std::clamp(base + shift, 0, 255)) << (8 * ch);
    }
    return out;
}

}  // namespace

Result<ZoneSet, Error> parse_zones_descriptor(std::string_view json) {
    using R = Result<ZoneSet, Error>;
    auto parsed = core::parse_json(json);
    if (!parsed) {
        return R::err(zones_error(parsed.error().message));
    }
    const JsonValue& root = parsed.value();
    std::string format;
    int version = 0;
    if (!root.is_object() || !get_string(root, "format", format) || format != "patriarch-geo-zones") {
        return R::err(zones_error("not a patriarch-geo-zones descriptor"));
    }
    if (!get_int(root, "format_version", version) || version != kZonesFormatVersion) {
        return R::err(zones_error("unsupported format_version (expected 1)"));
    }
    ZoneSet z;
    if (!get_int(root, "width", z.width) || !get_int(root, "height", z.height) || z.width == 0 ||
        z.height == 0 || z.width > kPmd2MaxDimension || z.height > kPmd2MaxDimension ||
        !get_string(root, "projection_id", z.projection_id)) {
        return R::err(zones_error("width, height or projection_id invalid"));
    }
    const JsonValue* raster = root.find("raster");
    std::string type;
    if (raster == nullptr || !get_string(*raster, "path", z.raster_file) ||
        !get_string(*raster, "type", type) || type != "uint16le" || !plain_file_name(z.raster_file)) {
        return R::err(zones_error("raster (uint16le, plain file name) needed"));
    }
    const JsonValue* zones = root.find("zones");
    const JsonValue* seeds = root.find("seeds");
    if (zones == nullptr || !zones->is_array() || seeds == nullptr || !seeds->is_array()) {
        return R::err(zones_error("zones and seeds must be arrays"));
    }
    if (zones->items.size() >= std::numeric_limits<std::uint16_t>::max()) {
        return R::err(zones_error("too many zones"));
    }
    std::set<std::string, std::less<>> zone_keys;
    for (const JsonValue& item : zones->items) {
        ZoneInfo info;
        if (!item.is_object() || !get_int(item, "id", info.id) || !get_string(item, "key", info.key) ||
            !get_int(item, "color_rgb", info.color_rgb) || info.color_rgb > 0xFFFFFFU) {
            return R::err(zones_error("a zone needs id, key and color_rgb"));
        }
        if (info.id != z.zones.size() + 1) {
            return R::err(zones_error("zone ids must be 1..N in order"));
        }
        if (!key_ok(info.key, kZoneKeyMax) || info.key == kUnclaimedKey ||
            !zone_keys.insert(info.key).second) {
            return R::err(zones_error("bad or repeated zone key '" + info.key + "'"));
        }
        z.zones.push_back(std::move(info));
    }
    std::set<std::string, std::less<>> seed_keys;
    for (const JsonValue& item : seeds->items) {
        ZoneSeed seed;
        if (!item.is_object() || !get_string(item, "key", seed.key) || !get_int(item, "zone", seed.zone) ||
            !get_int(item, "x", seed.x) || !get_int(item, "y", seed.y)) {
            return R::err(zones_error("a seed needs key, zone, x and y"));
        }
        if (!key_ok(seed.key, kProvinceKeyMax) || !seed_keys.insert(seed.key).second) {
            return R::err(zones_error("bad or repeated seed key '" + seed.key + "'"));
        }
        if (seed.zone == 0 || seed.zone > z.zones.size() || seed.x >= z.width || seed.y >= z.height) {
            return R::err(zones_error("seed '" + seed.key + "' has an unknown zone or lies off the canvas"));
        }
        z.seeds.push_back(std::move(seed));
    }
    return R::ok(std::move(z));
}

Result<ZoneSet, Error> read_zones(const std::filesystem::path& file) {
    using R = Result<ZoneSet, Error>;
    auto text = core::read_file_text(file);
    if (!text) {
        return R::err(codec::make_error(import_error::kIo, "cannot read " + file.string()));
    }
    auto parsed = parse_zones_descriptor(text.value());
    if (!parsed) {
        return parsed;
    }
    ZoneSet z = std::move(parsed).value();
    const std::filesystem::path raster = file.parent_path() / z.raster_file;
    auto bytes = core::read_file_bytes(raster);
    if (!bytes) {
        return R::err(codec::make_error(import_error::kIo, "cannot read " + raster.string()));
    }
    const std::size_t n = static_cast<std::size_t>(z.width) * z.height;
    const std::vector<std::uint8_t>& raw = bytes.value();
    if (raw.size() != n * 2) {
        return R::err(codec::make_error(import_error::kRasterSize,
                                        z.raster_file + ": " + std::to_string(raw.size()) +
                                            " bytes, expected " + std::to_string(n * 2)));
    }
    z.zone.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        z.zone[i] = static_cast<std::uint16_t>(raw[2 * i] | (raw[2 * i + 1] << 8U));
        if (z.zone[i] > z.zones.size()) {
            return R::err(zones_error(z.raster_file + " holds zone " + std::to_string(z.zone[i]) +
                                      " that zones.json does not list"));
        }
    }
    return R::ok(std::move(z));
}

std::uint64_t zones_hash(const ZoneSet& zones) {
    core::HashStream hs;
    hs.u32(static_cast<std::uint32_t>(kZonesFormatVersion));
    hs.u32(zones.width);
    hs.u32(zones.height);
    hs.u32(kZoneSeedSnapRadius);
    hs.u64(zones.zones.size());
    for (const ZoneInfo& z : zones.zones) {
        hs.u16(z.id);
        hs.u64(fnv1a(z.key));
        hs.u32(z.color_rgb);
    }
    hs.u64(zones.seeds.size());
    for (const ZoneSeed& s : zones.seeds) {
        hs.u64(fnv1a(s.key));
        hs.u16(s.zone);
        hs.u32(s.x);
        hs.u32(s.y);
    }
    for (const std::uint16_t v : zones.zone) {
        hs.u16(v);
    }
    return hs.value();
}

Result<ZoneProvinces, Error> zone_provinces(const ZoneSet& zones, std::span<const std::uint8_t> land) {
    using R = Result<ZoneProvinces, Error>;
    const std::size_t w = zones.width;
    const std::size_t h = zones.height;
    const std::size_t n = w * h;
    if (land.size() != n || zones.zone.size() != n) {
        return R::err(zones_error("the zone raster does not match the map size"));
    }
    ZoneProvinces out;
    out.province_id.assign(n, 0);
    const auto zone_at = [&](std::size_t i) { return zones.zone[i]; };

    if (zones.seeds.size() > std::numeric_limits<std::uint16_t>::max()) {
        return R::err(zones_error("more than 65535 provinces"));
    }

    // Reserve all original land positions first. A relocated seed cannot displace another seed
    // already on land, even if that seed comes later in the descriptor.
    std::vector<std::size_t> queue;
    queue.reserve(n / 4);
    for (std::size_t k = 0; k < zones.seeds.size(); ++k) {
        const ZoneSeed& s = zones.seeds[k];
        const std::size_t at = static_cast<std::size_t>(s.y) * w + s.x;
        if (land[at] == 0 || zone_at(at) != s.zone) {
            queue.push_back(n);
            continue;
        }
        const std::uint16_t claimed = out.province_id[at];
        if (claimed != 0) {
            return R::err(zones_error("seeds '" + zones.seeds[claimed - 1U].key + "' and '" + s.key +
                                      "' fall on one pixel"));
        }
        out.province_id[at] = static_cast<std::uint16_t>(k + 1);
        queue.push_back(at);
    }

    // Resolve the remaining seeds in descriptor order. Keep the existing ring search (row-major
    // within each ring) and the original queue order, so IDs and flood-fill tie-breaks stay stable.
    for (std::size_t k = 0; k < zones.seeds.size(); ++k) {
        const ZoneSeed& s = zones.seeds[k];
        if (queue[k] == n) {
            std::size_t at = n;
            for (std::uint32_t r = 1; r <= kZoneSeedSnapRadius && at == n; ++r) {
                const auto y0 = static_cast<std::int64_t>(s.y) - r;
                const auto y1 = static_cast<std::int64_t>(s.y) + r;
                const auto x0 = static_cast<std::int64_t>(s.x) - r;
                const auto x1 = static_cast<std::int64_t>(s.x) + r;
                for (std::int64_t y = y0; y <= y1 && at == n; ++y) {
                    if (y < 0 || y >= static_cast<std::int64_t>(h)) {
                        continue;
                    }
                    const bool edge_row = y == y0 || y == y1;
                    for (std::int64_t x = x0; x <= x1; x += edge_row ? 1 : (x1 - x0)) {
                        if (x >= 0 && x < static_cast<std::int64_t>(w)) {
                            const std::size_t i =
                                static_cast<std::size_t>(y) * w + static_cast<std::size_t>(x);
                            if (land[i] != 0 && zone_at(i) == s.zone && out.province_id[i] == 0) {
                                at = i;
                                break;
                            }
                        }
                    }
                }
            }
            if (at == n) {
                return R::err(zones_error("seed '" + s.key + "' has no free land of its zone within " +
                                          std::to_string(kZoneSeedSnapRadius) + " px"));
            }
            out.province_id[at] = static_cast<std::uint16_t>(k + 1);
            queue[k] = at;
            ++out.snapped;
        }
        out.keys.push_back(s.key);
        out.colors.push_back(jitter(zones.zones[s.zone - 1U].color_rgb, s.key));
    }
    out.seeded = zones.seeds.size();

    // One breadth-first search from all seeds: a pixel goes to the seed that reaches it first.
    for (std::size_t head = 0; head < queue.size(); ++head) {
        const std::size_t i = queue[head];
        const std::uint16_t id = out.province_id[i];
        const std::uint16_t z = zone_at(i);
        const auto visit = [&](std::size_t j) {
            if (land[j] != 0 && out.province_id[j] == 0 && zone_at(j) == z) {
                out.province_id[j] = id;
                queue.push_back(j);
            }
        };
        const std::size_t x = i % w;
        if (i >= w) {
            visit(i - w);
        }
        if (x > 0) {
            visit(i - 1);
        }
        if (x + 1 < w) {
            visit(i + 1);
        }
        if (i + w < n) {
            visit(i + w);
        }
    }

    // Land no seed reached: one province per 4-connected piece of one zone (class = zone + 1).
    std::vector<std::uint16_t> klass(n, 0);
    for (std::size_t i = 0; i < n; ++i) {
        if (land[i] != 0 && out.province_id[i] == 0) {
            if (zone_at(i) == std::numeric_limits<std::uint16_t>::max()) {
                return R::err(zones_error("zone id 65535 is reserved"));
            }
            klass[i] = static_cast<std::uint16_t>(zone_at(i) + 1U);
        }
    }
    std::vector<std::uint16_t> piece;
    bool overflow = false;
    const std::size_t pieces =
        raster::label_components(w, std::span<const std::uint16_t>(klass), piece, overflow);
    if (overflow || out.seeded + pieces > std::numeric_limits<std::uint16_t>::max()) {
        return R::err(zones_error("more than 65535 provinces"));
    }
    // Number the pieces per zone in raster order of their first pixel (= label order).
    std::vector<std::uint16_t> piece_zone(pieces + 1, 0);
    for (std::size_t i = 0; i < n; ++i) {
        if (piece[i] != 0 && piece_zone[piece[i]] == 0) {
            piece_zone[piece[i]] = klass[i];  // zone + 1
        }
    }
    std::vector<std::size_t> per_zone(zones.zones.size() + 1, 0);
    for (std::size_t p = 1; p <= pieces; ++p) {
        const std::size_t zone = piece_zone[p] - 1U;
        const std::string base = zone == 0 ? std::string(kUnclaimedKey) : zones.zones[zone - 1].key;
        out.keys.push_back(base + "-" + std::to_string(++per_zone[zone]));
        const std::uint32_t rgb = zone == 0 ? 0x808080U : zones.zones[zone - 1].color_rgb;
        out.colors.push_back(jitter(rgb, out.keys.back()));
    }
    for (std::size_t i = 0; i < n; ++i) {
        if (piece[i] != 0) {
            out.province_id[i] = static_cast<std::uint16_t>(out.seeded + piece[i]);
        }
    }
    out.leftover = pieces;

    std::set<std::string_view> unique(out.keys.begin(), out.keys.end());
    if (unique.size() != out.keys.size()) {
        return R::err(zones_error("a seed key repeats a generated key (<zone>-<n>); rename the seed"));
    }
    return R::ok(std::move(out));
}

}  // namespace pat::mapdata
