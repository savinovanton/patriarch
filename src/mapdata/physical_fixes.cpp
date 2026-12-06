#include "pat/mapdata/physical_fixes.hpp"

#include "pat/core/file_io.hpp"
#include "pat/core/hash_stream.hpp"
#include "pat/core/json_reader.hpp"
#include "pat/mapdata/map_import.hpp"
#include "pat/mapdata/pmd2_container.hpp"

#include <algorithm>
#include <array>
#include <deque>
#include <limits>
#include <set>
#include <utility>

#include "import_fields.hpp"
#include "layer_codec.hpp"

namespace pat::mapdata {

namespace {

using core::Error;
using core::JsonValue;
using core::Result;
using import_fields::get_int;
using import_fields::get_string;
using import_fields::get_string_list;
using import_fields::key_ok;
using import_fields::plain_file_name;
using import_fields::read_raster;

constexpr std::size_t kFixIdMax = 32;
constexpr std::size_t kRiverKeyMax = 28;  ///< PGL1 key limit (docs/dev/geodata-pipeline.md 6.4).
constexpr std::size_t kSourceIdMax = 64;  ///< Manifest source ids and reference keys.
constexpr std::size_t kMaxCount = std::numeric_limits<std::uint16_t>::max();
constexpr std::int32_t kLowerMaxM = 500;
constexpr std::int32_t kLevelMinM = -450;
constexpr std::int32_t kLevelMaxM = 9000;

constexpr auto kLand = static_cast<std::uint8_t>(Stage1Water::land);
constexpr auto kSea = static_cast<std::uint8_t>(Stage1Water::sea);
constexpr auto kLake = static_cast<std::uint8_t>(Stage1Water::lake);

Error fixes_error(const std::string& what) {
    return codec::make_error(import_error::kBadFixes, "physical fixes: " + what);
}

std::uint64_t text_hash(std::string_view text) {
    core::HashStream hs;
    for (const char c : text) {
        hs.u8(static_cast<std::uint8_t>(c));
    }
    return hs.value();
}

FixConfidence confidence_of(std::string_view text) {
    for (const FixConfidence c :
         {FixConfidence::documented, FixConfidence::reconstructed, FixConfidence::approximate}) {
        if (text == fix_confidence_name(c)) {
            return c;
        }
    }
    return FixConfidence::unknown;
}

/// One entry of `fixes`: the fields of its kind and, from format 3 on, its metadata. Ranges and
/// uniqueness are checked by validate_fields.
Result<PhysicalFix, Error> parse_fix(const JsonValue& item, int version) {
    using R = Result<PhysicalFix, Error>;
    PhysicalFix f;
    std::string kind;
    if (!item.is_object() || !get_string(item, "id", f.id) || !get_string(item, "kind", kind)) {
        return R::err(fixes_error("a fix needs id and kind"));
    }
    if (kind == "drain") {
        f.kind = PhysicalFixKind::drain;
        if (!get_int(item, "code", f.code) || !get_int(item, "lower_m", f.lower_m)) {
            return R::err(fixes_error("drain '" + f.id + "' needs code 1..255 and lower_m"));
        }
    } else if (kind == "flood") {
        f.kind = PhysicalFixKind::flood;
        if (!get_int(item, "level_m", f.level_m) || !get_int(item, "x", f.x) || !get_int(item, "y", f.y)) {
            return R::err(fixes_error("flood '" + f.id + "' needs level_m, x and y"));
        }
    } else if (kind == "drop_river") {
        f.kind = PhysicalFixKind::drop_river;
        if (!get_string_list(item, "river_keys", f.river_keys)) {
            return R::err(fixes_error("drop_river '" + f.id + "' needs river_keys"));
        }
    } else {
        return R::err(fixes_error("unknown kind '" + kind + "' of '" + f.id + "'"));
    }
    if (version >= 3) {
        std::string confidence;
        if (!get_string(item, "name", f.name) || !get_int(item, "year", f.year) ||
            !get_string(item, "confidence", confidence) || !get_string(item, "note", f.note) ||
            !get_string_list(item, "sources", f.sources) || !get_string_list(item, "refs", f.refs)) {
            return R::err(
                fixes_error("fix '" + f.id + "' needs name, year, confidence, sources, refs and note"));
        }
        f.confidence = confidence_of(confidence);
        if (f.confidence == FixConfidence::unknown) {
            return R::err(fixes_error("fix '" + f.id + "': unknown confidence '" + confidence + "'"));
        }
    }
    return R::ok(std::move(f));
}

/// The rules of a set that do not need the raster (validate_physical_fixes adds the raster).
Result<void, Error> validate_fields(const PhysicalFixSet& s) {
    using R = Result<void, Error>;
    const auto bad = [](const std::string& what) { return R::err(fixes_error(what)); };
    if (s.width == 0 || s.height == 0 || s.width > kPmd2MaxDimension || s.height > kPmd2MaxDimension ||
        static_cast<std::uint64_t>(s.width) * s.height > kPmd2MaxPixels) {
        return bad("width or height invalid");
    }
    if (s.projection_id.empty() || !valid_provenance_text(s.projection_id) ||
        !valid_provenance_text(s.date)) {
        return bad("projection_id or date invalid");
    }
    if (s.references.size() > kMaxCount || s.fixes.size() > kMaxCount) {
        return bad("too many fixes or references");
    }
    std::set<std::string, std::less<>> refs;
    for (const FixReference& r : s.references) {
        if (!key_ok(r.key, kSourceIdMax) || r.text.empty() || !valid_provenance_text(r.text) ||
            !refs.insert(r.key).second) {
            return bad("reference '" + r.key + "' invalid or repeated");
        }
    }
    std::set<std::string, std::less<>> ids;
    std::set<std::uint8_t> codes;
    for (const PhysicalFix& f : s.fixes) {
        if (!key_ok(f.id, kFixIdMax) || !ids.insert(f.id).second) {
            return bad("fix id '" + f.id + "' invalid or repeated");
        }
        const std::string where = "'" + f.id + "'";
        switch (f.kind) {
            case PhysicalFixKind::drain:
                if (f.code == 0 || !codes.insert(f.code).second || f.lower_m < 0 || f.lower_m > kLowerMaxM) {
                    return bad("drain " + where + " needs a unique code 1..255 and lower_m 0..500");
                }
                break;
            case PhysicalFixKind::flood:
                if (f.level_m < kLevelMinM || f.level_m > kLevelMaxM) {
                    return bad("flood " + where + " needs level_m -450..9000");
                }
                if (f.x >= s.width || f.y >= s.height) {
                    return bad("flood " + where + " lies off the canvas");
                }
                break;
            case PhysicalFixKind::drop_river:
                if (f.river_keys.empty() || f.river_keys.size() > kMaxCount ||
                    !std::ranges::all_of(f.river_keys,
                                         [](const std::string& k) { return key_ok(k, kRiverKeyMax); })) {
                    return bad("drop_river " + where + ": river keys missing or bad");
                }
                break;
            default:
                return bad("unknown kind of " + where);
        }
        if (!valid_provenance_text(f.name) || !valid_provenance_text(f.note) ||
            f.confidence > FixConfidence::approximate || f.sources.size() > kMaxCount ||
            f.refs.size() > kMaxCount) {
            return bad("metadata of " + where + " invalid");
        }
        if (!std::ranges::all_of(f.sources, [](const std::string& id) { return key_ok(id, kSourceIdMax); })) {
            return bad("fix " + where + ": a manifest source id is not a key");
        }
        if (!std::ranges::all_of(f.refs, [&](const std::string& r) { return refs.contains(r); })) {
            return bad("fix " + where + " cites a reference the set does not list");
        }
    }
    if (s.provenance) {
        if (auto ok = validate_provenance(*s.provenance); !ok) {
            return bad(ok.error().message);
        }
    }
    return R::ok();
}

/// Every non-zero code of the raster belongs to a drain fix.
Result<void, Error> validate_codes(const PhysicalFixSet& s) {
    using R = Result<void, Error>;
    if (s.code.size() != static_cast<std::size_t>(s.width) * s.height) {
        return R::err(fixes_error("the drain raster does not match the canvas"));
    }
    std::array<bool, 256> known{};
    for (const PhysicalFix& f : s.fixes) {
        if (f.kind == PhysicalFixKind::drain) {
            known[f.code] = true;
        }
    }
    for (const std::uint8_t c : s.code) {
        if (!known[c] && c != 0) {
            const std::string where = s.raster_file.empty() ? std::string("CMSK") : s.raster_file;
            return R::err(
                fixes_error(where + " holds code " + std::to_string(c) + " that no drain fix lists"));
        }
    }
    return R::ok();
}

/// Per drain code: the bounding box of its pixels and a hash of their positions (one pass over the
/// raster for all fixes).
struct CodeExtent {
    std::uint32_t x0 = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t y0 = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t x1 = 0;
    std::uint32_t y1 = 0;
    core::HashStream pixels;
};

std::vector<CodeExtent> code_extents(const PhysicalFixSet& set) {
    std::vector<CodeExtent> out(256);
    for (std::uint32_t y = 0; y < set.height; ++y) {
        for (std::uint32_t x = 0; x < set.width; ++x) {
            const std::size_t i = static_cast<std::size_t>(y) * set.width + x;
            const std::uint8_t c = set.code[i];
            if (c == 0) {
                continue;
            }
            CodeExtent& e = out[c];
            e.x0 = std::min(e.x0, x);
            e.y0 = std::min(e.y0, y);
            e.x1 = std::max(e.x1, x);
            e.y1 = std::max(e.y1, y);
            e.pixels.u64(i);
        }
    }
    return out;
}

std::uint64_t
fix_hash(const PhysicalFixSet& set, const PhysicalFix& fix, const std::vector<CodeExtent>& extents) {
    core::HashStream hs;
    hs.u32(static_cast<std::uint32_t>(kPhysicalFixHashVersion));
    hs.u64(text_hash(fix.id));
    hs.u8(static_cast<std::uint8_t>(fix.kind));
    switch (fix.kind) {
        case PhysicalFixKind::drain:
            hs.i32(fix.lower_m);
            hs.i32(kDrainRampPx);
            hs.u32(set.width);
            hs.u32(set.height);
            hs.u64(extents[fix.code].pixels.value());
            break;
        case PhysicalFixKind::flood:
            hs.i32(fix.level_m);
            hs.u32(fix.x);
            hs.u32(fix.y);
            break;
        case PhysicalFixKind::drop_river:
            hs.u64(fix.river_keys.size());
            for (const std::string& k : fix.river_keys) {
                hs.u64(text_hash(k));
            }
            break;
    }
    return hs.value();
}

/// Pixels of one drain code that are lake or land in stage 1 become land (a reservoir that Natural Earth
/// lacks is land at the level of its surface; physical_fixes.py keeps only such pixels in the raster,
/// never natural lakes or the sea); the height drops by lower_m times
/// min(d, kDrainRampPx) / kDrainRampPx, d = 4-connected distance to the nearest pixel outside the set.
std::size_t
drain(const PhysicalFixSet& set, const PhysicalFix& fix, const CodeExtent& extent, Stage1Data& data) {
    const std::uint32_t w = set.width;
    const std::uint32_t h = set.height;
    if (extent.x0 > extent.x1) {
        return 0;
    }
    const std::uint32_t x0 = extent.x0;
    const std::uint32_t y0 = extent.y0;
    const std::uint32_t x1 = extent.x1;
    const std::uint32_t y1 = extent.y1;
    // Distances inside the bounding box; everything outside it is not drained (distance 0).
    const std::uint32_t bw = x1 - x0 + 1;
    const std::uint32_t bh = y1 - y0 + 1;
    constexpr std::int32_t kUnset = std::numeric_limits<std::int32_t>::max();
    std::vector<std::int32_t> dist(static_cast<std::size_t>(bw) * bh, 0);
    std::deque<std::uint32_t> queue;
    const auto drained = [&](std::uint32_t x, std::uint32_t y) {
        const std::size_t i = static_cast<std::size_t>(y) * w + x;
        return set.code[i] == fix.code && (data.water[i] == kLake || data.water[i] == kLand);
    };
    for (std::uint32_t by = 0; by < bh; ++by) {
        for (std::uint32_t bx = 0; bx < bw; ++bx) {
            const std::uint32_t x = x0 + bx;
            const std::uint32_t y = y0 + by;
            if (!drained(x, y)) {
                continue;
            }
            const bool edge = x == 0 || y == 0 || x + 1 == w || y + 1 == h || !drained(x - 1, y) ||
                              !drained(x + 1, y) || !drained(x, y - 1) || !drained(x, y + 1);
            const std::size_t b = static_cast<std::size_t>(by) * bw + bx;
            dist[b] = edge ? 1 : kUnset;
            if (edge) {
                queue.push_back(static_cast<std::uint32_t>(b));
            }
        }
    }
    while (!queue.empty()) {
        const std::uint32_t b = queue.front();
        queue.pop_front();
        const std::uint32_t bx = b % bw;
        const std::uint32_t by = b / bw;
        const std::array<std::pair<std::int64_t, std::int64_t>, 4> steps{{{-1, 0}, {1, 0}, {0, -1}, {0, 1}}};
        for (const auto& [dx, dy] : steps) {
            const std::int64_t nx = static_cast<std::int64_t>(bx) + dx;
            const std::int64_t ny = static_cast<std::int64_t>(by) + dy;
            if (nx < 0 || ny < 0 || nx >= static_cast<std::int64_t>(bw) ||
                ny >= static_cast<std::int64_t>(bh)) {
                continue;
            }
            const std::size_t nb = static_cast<std::size_t>(ny) * bw + static_cast<std::size_t>(nx);
            if (dist[nb] == kUnset) {
                dist[nb] = dist[b] + 1;
                queue.push_back(static_cast<std::uint32_t>(nb));
            }
        }
    }
    std::size_t changed = 0;
    for (std::uint32_t by = 0; by < bh; ++by) {
        for (std::uint32_t bx = 0; bx < bw; ++bx) {
            const std::int32_t d = dist[static_cast<std::size_t>(by) * bw + bx];
            if (d == 0) {
                continue;
            }
            const std::size_t i = static_cast<std::size_t>(y0 + by) * w + (x0 + bx);
            data.water[i] = kLand;
            ++changed;
            std::int16_t& z = data.height_m[i];
            if (z != kStage1NoData) {
                const std::int32_t drop = fix.lower_m * std::min(d, kDrainRampPx) / kDrainRampPx;
                z = static_cast<std::int16_t>(std::max<std::int32_t>(z - drop, kStage1NoData + 1));
            }
        }
    }
    return changed;
}

/// Adds the sources and files of `from` that `into` lacks (files of a listed source by path).
void merge_sources(const std::vector<ProvSource>& from, std::vector<ProvSource>& into) {
    for (const ProvSource& src : from) {
        const auto found = std::ranges::find(into, src.source_id, &ProvSource::source_id);
        if (found == into.end()) {
            into.push_back(src);
            continue;
        }
        for (const ProvFile& file : src.files) {
            if (std::ranges::find(found->files, file.path, &ProvFile::path) == found->files.end()) {
                found->files.push_back(file);
            }
        }
    }
}

/// Land below level_m (with a known height) 4-connected to the water body at (x, y) joins it.
Result<std::size_t, Error> flood(const PhysicalFix& fix, Stage1Data& data) {
    using R = Result<std::size_t, Error>;
    const std::uint32_t w = data.width;
    const std::uint32_t h = data.height;
    const std::size_t start = static_cast<std::size_t>(fix.y) * w + fix.x;
    const std::uint8_t code = data.water[start];
    if (code != kSea && code != kLake) {
        return R::err(fixes_error("flood '" + fix.id + "' does not start on water"));
    }
    std::vector<std::uint8_t> seen(data.water.size(), 0);
    std::deque<std::size_t> queue{start};
    seen[start] = 1;
    std::size_t changed = 0;
    while (!queue.empty()) {
        const std::size_t i = queue.front();
        queue.pop_front();
        const std::uint32_t x = static_cast<std::uint32_t>(i % w);
        const std::uint32_t y = static_cast<std::uint32_t>(i / w);
        const std::array<std::size_t, 4> next{
            x > 0 ? i - 1 : i, x + 1 < w ? i + 1 : i, y > 0 ? i - w : i, y + 1 < h ? i + w : i};
        for (const std::size_t j : next) {
            if (seen[j] != 0) {
                continue;
            }
            const bool same = data.water[j] == code;
            const bool below =
                data.water[j] == kLand && data.height_m[j] != kStage1NoData && data.height_m[j] < fix.level_m;
            if (!same && !below) {
                continue;
            }
            seen[j] = 1;
            if (below) {
                data.water[j] = code;
                ++changed;
            }
            queue.push_back(j);
        }
    }
    return R::ok(changed);
}

}  // namespace

const char* fix_kind_name(PhysicalFixKind kind) noexcept {
    switch (kind) {
        case PhysicalFixKind::drain:
            return "drain";
        case PhysicalFixKind::flood:
            return "flood";
        case PhysicalFixKind::drop_river:
            return "drop_river";
    }
    return "unknown";
}

const char* fix_confidence_name(FixConfidence confidence) noexcept {
    switch (confidence) {
        case FixConfidence::documented:
            return "documented";
        case FixConfidence::reconstructed:
            return "reconstructed";
        case FixConfidence::approximate:
            return "approximate";
        case FixConfidence::unknown:
            break;
    }
    return "unknown";
}

Result<void, Error> validate_physical_fixes(const PhysicalFixSet& set) {
    if (auto ok = validate_fields(set); !ok) {
        return ok;
    }
    return validate_codes(set);
}

Result<PhysicalFixSet, Error> parse_physical_fixes(std::string_view json) {
    using R = Result<PhysicalFixSet, Error>;
    auto parsed = core::parse_json(json);
    if (!parsed) {
        return R::err(fixes_error(parsed.error().message));
    }
    const JsonValue& root = parsed.value();
    std::string format;
    int version = 0;
    if (!root.is_object() || !get_string(root, "format", format) ||
        format != "patriarch-geo-physical-fixes") {
        return R::err(fixes_error("not a patriarch-geo-physical-fixes descriptor"));
    }
    if (!get_int(root, "format_version", version) || version < kPhysicalFixesOldestFormatVersion ||
        version > kPhysicalFixesFormatVersion) {
        return R::err(fixes_error(
            "unsupported format_version (expected " + std::to_string(kPhysicalFixesOldestFormatVersion) +
            ".." + std::to_string(kPhysicalFixesFormatVersion) + "; rebuild with physical_fixes.py)"));
    }
    PhysicalFixSet s;
    if (!get_int(root, "width", s.width) || !get_int(root, "height", s.height) ||
        !get_string(root, "projection_id", s.projection_id)) {
        return R::err(fixes_error("width, height or projection_id invalid"));
    }
    const JsonValue* raster = root.find("raster");
    std::string type;
    if (raster == nullptr || !get_string(*raster, "path", s.raster_file) ||
        !get_string(*raster, "type", type) || type != "uint8" || !plain_file_name(s.raster_file)) {
        return R::err(fixes_error("raster (uint8, plain file name) needed"));
    }
    const JsonValue* fixes = root.find("fixes");
    if (fixes == nullptr || !fixes->is_array()) {
        return R::err(fixes_error("fixes must be an array"));
    }
    for (const JsonValue& item : fixes->items) {
        auto fix = parse_fix(item, version);
        if (!fix) {
            return R::err(fix.error());
        }
        s.fixes.push_back(std::move(fix).value());
    }
    if (version >= 3) {
        const JsonValue* references = root.find("references");
        const JsonValue* provenance = root.find("provenance");
        if (!get_string(root, "date", s.date, true) || references == nullptr || !references->is_array() ||
            provenance == nullptr) {
            return R::err(fixes_error("format 3 needs date, references and provenance"));
        }
        for (const JsonValue& r : references->items) {
            FixReference ref;
            if (!get_string(r, "key", ref.key) || !get_string(r, "text", ref.text)) {
                return R::err(fixes_error("a reference needs key and text"));
            }
            s.references.push_back(std::move(ref));
        }
        std::size_t unverified = 0;
        auto prov = import_fields::parse_provenance(
            *provenance, unverified, import_error::kBadFixes, "physical_fixes.json");
        if (!prov) {
            return R::err(prov.error());
        }
        s.provenance = std::move(prov).value();
    }
    if (auto ok = validate_fields(s); !ok) {
        return R::err(ok.error());
    }
    return R::ok(std::move(s));
}

namespace {

constexpr std::array<char, 4> kContainerMagic{'P', 'M', 'D', '2'};

Result<PhysicalFixSet, Error> read_physical_fixes_json(const std::filesystem::path& file,
                                                       std::string_view json) {
    using R = Result<PhysicalFixSet, Error>;
    auto parsed = parse_physical_fixes(json);
    if (!parsed) {
        return parsed;
    }
    PhysicalFixSet s = std::move(parsed).value();
    auto bytes = read_raster(file.parent_path(), s.raster_file, static_cast<std::size_t>(s.width) * s.height);
    if (!bytes) {
        return R::err(bytes.error());
    }
    s.code = std::move(bytes).value();
    if (auto ok = validate_codes(s); !ok) {
        return R::err(ok.error());
    }
    return R::ok(std::move(s));
}

}  // namespace

Result<PhysicalFixSet, Error> read_physical_fixes(const std::filesystem::path& file) {
    using R = Result<PhysicalFixSet, Error>;
    auto bytes = core::read_file_bytes(file);
    if (!bytes) {
        return R::err(codec::make_error(import_error::kIo, "cannot read " + file.string()));
    }
    const std::vector<std::uint8_t>& data = bytes.value();
    if (data.size() >= kContainerMagic.size() &&
        std::equal(kContainerMagic.begin(), kContainerMagic.end(), data.begin())) {
        return read_physical_fixes_container(data);
    }
    return read_physical_fixes_json(
        file, std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));
}

// ---- the corrections container (kind 3) ----------------------------------------------------------

namespace {

std::vector<std::uint8_t> encode_fixes(const PhysicalFixSet& s) {
    core::ByteWriter w;
    codec::put_str(w, s.projection_id);
    codec::put_str(w, s.date);
    w.u16(static_cast<std::uint16_t>(s.references.size()));
    for (const FixReference& r : s.references) {
        codec::put_str(w, r.key);
        codec::put_str(w, r.text);
    }
    w.u16(static_cast<std::uint16_t>(s.fixes.size()));
    for (const PhysicalFix& f : s.fixes) {
        codec::put_str(w, f.id);
        w.u8(static_cast<std::uint8_t>(f.kind));
        w.u8(static_cast<std::uint8_t>(f.confidence));
        codec::put_str(w, f.name);
        w.i32(f.year);
        codec::put_str(w, f.note);
        w.u16(static_cast<std::uint16_t>(f.sources.size()));
        for (const std::string& id : f.sources) {
            codec::put_str(w, id);
        }
        w.u16(static_cast<std::uint16_t>(f.refs.size()));
        for (const std::string& key : f.refs) {
            codec::put_str(w, key);
        }
        switch (f.kind) {
            case PhysicalFixKind::drain:
                w.u8(f.code);
                w.i32(f.lower_m);
                break;
            case PhysicalFixKind::flood:
                w.i32(f.level_m);
                w.u32(f.x);
                w.u32(f.y);
                break;
            case PhysicalFixKind::drop_river:
                w.u16(static_cast<std::uint16_t>(f.river_keys.size()));
                for (const std::string& key : f.river_keys) {
                    codec::put_str(w, key);
                }
                break;
        }
    }
    return w.take();
}

Result<void, Error>
decode_fixes(std::span<const std::uint8_t> bytes, bool allow_trailing, PhysicalFixSet& s) {
    core::ByteReader r(bytes);
    s.projection_id = codec::get_str(r);
    s.date = codec::get_str(r);
    const std::uint16_t ref_count = r.u16();
    for (std::uint16_t i = 0; i < ref_count && r.ok(); ++i) {
        FixReference ref;
        ref.key = codec::get_str(r);
        ref.text = codec::get_str(r);
        s.references.push_back(std::move(ref));
    }
    const std::uint16_t fix_count = r.u16();
    for (std::uint16_t i = 0; i < fix_count && r.ok(); ++i) {
        PhysicalFix f;
        f.id = codec::get_str(r);
        f.kind = static_cast<PhysicalFixKind>(r.u8());
        f.confidence = static_cast<FixConfidence>(r.u8());
        f.name = codec::get_str(r);
        f.year = r.i32();
        f.note = codec::get_str(r);
        const std::uint16_t source_count = r.u16();
        for (std::uint16_t k = 0; k < source_count && r.ok(); ++k) {
            f.sources.push_back(codec::get_str(r));
        }
        const std::uint16_t ref_keys = r.u16();
        for (std::uint16_t k = 0; k < ref_keys && r.ok(); ++k) {
            f.refs.push_back(codec::get_str(r));
        }
        switch (f.kind) {
            case PhysicalFixKind::drain:
                f.code = r.u8();
                f.lower_m = r.i32();
                break;
            case PhysicalFixKind::flood:
                f.level_m = r.i32();
                f.x = r.u32();
                f.y = r.u32();
                break;
            case PhysicalFixKind::drop_river: {
                const std::uint16_t n = r.u16();
                for (std::uint16_t k = 0; k < n && r.ok(); ++k) {
                    f.river_keys.push_back(codec::get_str(r));
                }
                break;
            }
            default:
                return Result<void, Error>::err(fixes_error("CFIX: unknown kind of fix '" + f.id + "'"));
        }
        s.fixes.push_back(std::move(f));
    }
    return codec::finish_blob(r, allow_trailing, kFixesChunk, import_error::kBadFixes);
}

}  // namespace

Result<std::vector<std::uint8_t>, Error> serialize_physical_fixes(const PhysicalFixSet& set,
                                                                  const Pmd2WriterOptions& options) {
    using R = Result<std::vector<std::uint8_t>, Error>;
    if (auto ok = validate_physical_fixes(set); !ok) {
        return R::err(ok.error());
    }
    Pmd2Writer writer(Pmd2Kind::patches, set.width, set.height, options);
    if (auto ok = writer.add_blob({kFixesChunk, 1, true}, encode_fixes(set)); !ok) {
        return R::err(ok.error());
    }
    if (auto ok = writer.add_raster({kFixMaskChunk, 1, true}, {}, std::span<const std::uint8_t>(set.code));
        !ok) {
        return R::err(ok.error());
    }
    if (set.provenance) {
        if (auto ok = writer.add_blob({kProvChunk, 1, false}, encode_provenance(*set.provenance)); !ok) {
            return R::err(ok.error());
        }
    }
    return writer.finish();
}

Result<PhysicalFixSet, Error> read_physical_fixes_container(std::span<const std::uint8_t> bytes,
                                                            bool verify_raw) {
    using R = Result<PhysicalFixSet, Error>;
    Pmd2OpenOptions options;
    options.known = {{kFixesChunk, 1}, {kFixMaskChunk, 1}, {kProvChunk, 1}};
    options.verify_raw = verify_raw;
    options.threads = 0;
    auto opened = Pmd2Reader::open(bytes, options);
    if (!opened) {
        return R::err(opened.error());
    }
    const Pmd2Reader& reader = opened.value();
    const Pmd2Header& head = reader.header();
    if (head.kind != Pmd2Kind::patches) {
        return R::err(fixes_error("not a corrections container (kind " +
                                  std::to_string(static_cast<unsigned>(head.kind)) + ")"));
    }
    const bool newer = head.minor > kPmd2KnownMinor;
    PhysicalFixSet s;
    s.width = head.width;
    s.height = head.height;
    auto blob = reader.read_blob(kFixesChunk);
    if (!blob) {
        return R::err(blob.error());
    }
    if (auto ok = decode_fixes(blob.value(), newer, s); !ok) {
        return R::err(ok.error());
    }
    auto info = reader.raster_info(kFixMaskChunk);
    if (!info) {
        return R::err(info.error());
    }
    if (info.value().shift != 0 || info.value().elem_bytes != 1 || info.value().width != head.width ||
        info.value().height != head.height) {
        return R::err(fixes_error("CMSK: the raster is not a full-resolution u8 raster"));
    }
    auto mask = reader.read_raster_u8(kFixMaskChunk, 0, 0);
    if (!mask) {
        return R::err(mask.error());
    }
    s.code = std::move(mask).value();
    if (const Pmd2ChunkInfo* prov = reader.find(kProvChunk); prov != nullptr && prov->understood) {
        auto prov_bytes = reader.read_blob(kProvChunk);
        if (!prov_bytes) {
            return R::err(prov_bytes.error());
        }
        auto decoded = decode_provenance(prov_bytes.value(), newer);
        if (!decoded) {
            return R::err(decoded.error());
        }
        s.provenance = std::move(decoded).value();
    }
    if (auto ok = validate_physical_fixes(s); !ok) {
        return R::err(ok.error());
    }
    return R::ok(std::move(s));
}

std::uint64_t physical_fix_hash(const PhysicalFixSet& set, const PhysicalFix& fix) {
    return fix_hash(set, fix, code_extents(set));
}

std::vector<std::uint64_t> physical_fix_hashes(const PhysicalFixSet& set) {
    const std::vector<CodeExtent> extents = code_extents(set);
    std::vector<std::uint64_t> out;
    out.reserve(set.fixes.size());
    for (const PhysicalFix& fix : set.fixes) {
        out.push_back(fix_hash(set, fix, extents));
    }
    return out;
}

Result<PhysicalFixReport, Error> apply_physical_fixes(const PhysicalFixSet& set, Stage1Data& data) {
    using R = Result<PhysicalFixReport, Error>;
    const std::size_t n = static_cast<std::size_t>(data.width) * data.height;
    if (set.width != data.width || set.height != data.height || set.projection_id != data.projection_id ||
        set.code.size() != n || data.water.size() != n || data.height_m.size() != n) {
        return R::err(fixes_error("made for another map (size or projection differ)"));
    }
    const std::vector<CodeExtent> extents = code_extents(set);
    PhysicalFixReport report;
    core::HashStream step;
    step.u64(set.fixes.size());
    for (const PhysicalFix& fix : set.fixes) {
        std::size_t changed = 0;
        if (fix.kind == PhysicalFixKind::drain) {
            changed = drain(set, fix, extents[fix.code], data);
        } else if (fix.kind == PhysicalFixKind::flood) {
            auto flooded = flood(fix, data);
            if (!flooded) {
                return R::err(flooded.error());
            }
            changed = flooded.value();
        }
        report.changed_px.push_back(changed);
        const std::uint64_t content = fix_hash(set, fix, extents);
        step.u64(content);
        data.provenance.corrections.push_back({fix.id, content});
    }
    data.provenance.steps.push_back({kPhysicalFixesStepId, step.value()});
    if (set.provenance) {
        merge_sources(set.provenance->sources, data.provenance.sources);
    }
    return R::ok(std::move(report));
}

std::size_t drop_physical_fix_rivers(const PhysicalFixSet& set, PglFile& rivers) {
    std::set<std::string, std::less<>> keys;
    for (const PhysicalFix& f : set.fixes) {
        if (f.kind == PhysicalFixKind::drop_river) {
            keys.insert(f.river_keys.begin(), f.river_keys.end());
        }
    }
    const std::size_t before = rivers.lines.size();
    std::erase_if(rivers.lines, [&](const PglLine& line) { return keys.contains(line.key); });
    return before - rivers.lines.size();
}

}  // namespace pat::mapdata
