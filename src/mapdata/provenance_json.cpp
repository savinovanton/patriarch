#include "pat/mapdata/provenance_json.hpp"

#include "pat/core/file_io.hpp"
#include "pat/core/json_reader.hpp"
#include "pat/mapdata/pmd2_container.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "layer_codec.hpp"

namespace pat::mapdata {

namespace {

using core::Error;
using core::json_quote;
using core::Result;

std::string hex64(std::uint64_t v) {
    constexpr char kDigits[] = "0123456789abcdef";
    std::string out = "\"0x";
    for (int shift = 60; shift >= 0; shift -= 4) {
        out += kDigits[(v >> static_cast<unsigned>(shift)) & 0xFU];
    }
    return out + '"';
}

std::string sha_json(const std::array<std::uint8_t, 32>& sha) {
    if (std::ranges::all_of(sha, [](std::uint8_t b) { return b == 0; })) {
        return "null";
    }
    constexpr char kDigits[] = "0123456789abcdef";
    std::string out = "\"";
    for (const std::uint8_t b : sha) {
        out += kDigits[b >> 4U];
        out += kDigits[b & 0xFU];
    }
    return out + '"';
}

std::string string_list(const std::vector<std::string>& items) {
    std::string out = "[";
    for (std::size_t i = 0; i < items.size(); ++i) {
        out += (i == 0 ? "" : ",") + json_quote(items[i]);
    }
    return out + "]";
}

const char* kind_name(Pmd2Kind kind) noexcept {
    switch (kind) {
        case Pmd2Kind::physical:
            return "physical";
        case Pmd2Kind::provinces:
            return "provinces";
        case Pmd2Kind::patches:
            return "corrections";
    }
    return "unknown";
}

std::string document(std::string_view container,
                     std::string_view kind,
                     std::uint32_t width,
                     std::uint32_t height,
                     std::string_view content_id,
                     const std::string& provenance,
                     const std::string& corrections) {
    std::string out = "{\"format\":\"patriarch-map-provenance\",\"format_version\":1,\"container\":" +
                      json_quote(container) + ",\"kind\":" + (kind.empty() ? "null" : json_quote(kind)) +
                      ",\"width\":" + std::to_string(width) + ",\"height\":" + std::to_string(height) +
                      ",\"content_id\":" + std::string(content_id) + ",\"provenance\":" + provenance;
    if (!corrections.empty()) {
        out += ",\"corrections\":" + corrections;
    }
    return out + "}\n";
}

}  // namespace

std::string provenance_json(const Provenance& p) {
    std::string out = "{\"provenance_version\":" + std::to_string(p.provenance_version) +
                      ",\"builder\":" + json_quote(p.builder) +
                      ",\"manifest_version\":" + std::to_string(p.manifest_version) + ",\"sources\":[";
    for (std::size_t i = 0; i < p.sources.size(); ++i) {
        const ProvSource& s = p.sources[i];
        out += (i == 0 ? "" : ",");
        out += "{\"id\":" + json_quote(s.source_id) + ",\"version\":" + json_quote(s.source_version) +
               ",\"files\":[";
        for (std::size_t k = 0; k < s.files.size(); ++k) {
            out += (k == 0 ? "" : ",");
            out += "{\"path\":" + json_quote(s.files[k].path) + ",\"sha256\":" + sha_json(s.files[k].sha256) +
                   "}";
        }
        out += "]}";
    }
    out += "],\"steps\":[";
    for (std::size_t i = 0; i < p.steps.size(); ++i) {
        out += (i == 0 ? "" : ",");
        out += "{\"id\":" + json_quote(p.steps[i].step_id) +
               ",\"params_hash\":" + hex64(p.steps[i].params_hash) + "}";
    }
    out += "],\"corrections\":[";
    for (std::size_t i = 0; i < p.corrections.size(); ++i) {
        out += (i == 0 ? "" : ",");
        out += "{\"id\":" + json_quote(p.corrections[i].correction_id) +
               ",\"content_id\":" + hex64(p.corrections[i].content_id) + "}";
    }
    return out + "]}";
}

std::string physical_fixes_json(const PhysicalFixSet& set) {
    const std::vector<std::uint64_t> hashes = physical_fix_hashes(set);
    std::string out = "{\"projection_id\":" + json_quote(set.projection_id) +
                      ",\"date\":" + json_quote(set.date) + ",\"references\":[";
    for (std::size_t i = 0; i < set.references.size(); ++i) {
        out += (i == 0 ? "" : ",");
        out += "{\"key\":" + json_quote(set.references[i].key) +
               ",\"text\":" + json_quote(set.references[i].text) + "}";
    }
    out += "],\"fixes\":[";
    for (std::size_t i = 0; i < set.fixes.size(); ++i) {
        const PhysicalFix& f = set.fixes[i];
        out += (i == 0 ? "" : ",");
        out += "{\"id\":" + json_quote(f.id) + ",\"kind\":" + json_quote(fix_kind_name(f.kind)) +
               ",\"confidence\":" + json_quote(fix_confidence_name(f.confidence)) +
               ",\"name\":" + json_quote(f.name) + ",\"year\":" + std::to_string(f.year) +
               ",\"sources\":" + string_list(f.sources) + ",\"refs\":" + string_list(f.refs) +
               ",\"note\":" + json_quote(f.note) + ",\"content_id\":" + hex64(hashes[i]) + "}";
    }
    return out + "]}";
}

Result<std::string, Error> map_provenance_json(const std::filesystem::path& file) {
    using R = Result<std::string, Error>;
    auto bytes = core::read_file_bytes(file);
    if (!bytes) {
        return R::err(codec::make_error(pmd2_error::kIo, "cannot read " + file.string()));
    }
    const std::vector<std::uint8_t>& data = bytes.value();
    if (data.size() >= 4 && data[0] == 'P' && data[1] == 'M' && data[2] == 'D' && data[3] == '1') {
        return R::ok(document("PMD1", "", 0, 0, "null", "null", ""));
    }
    Pmd2OpenOptions options;
    options.inspect = true;
    options.verify_raw = true;
    options.threads = 0;
    auto opened = Pmd2Reader::open(data, options);
    if (!opened) {
        return R::err(opened.error());
    }
    const Pmd2Reader& reader = opened.value();
    const Pmd2Header& head = reader.header();
    const std::string content = hex64(head.content_id);
    if (head.kind == Pmd2Kind::patches) {
        auto set = read_physical_fixes_container(data, false);  // the raw hashes were verified above
        if (!set) {
            return R::err(set.error());
        }
        const std::string prov = set.value().provenance ? provenance_json(*set.value().provenance) : "null";
        return R::ok(document("PMD2",
                              kind_name(head.kind),
                              head.width,
                              head.height,
                              content,
                              prov,
                              physical_fixes_json(set.value())));
    }
    std::string prov = "null";
    if (const Pmd2ChunkInfo* info = reader.find(kProvChunk); info != nullptr) {
        auto blob = reader.read_blob(kProvChunk);
        if (!blob) {
            return R::err(blob.error());
        }
        auto decoded = decode_provenance(blob.value(), head.minor > kPmd2KnownMinor);
        if (!decoded) {
            return R::err(decoded.error());
        }
        prov = provenance_json(decoded.value());
    }
    return R::ok(document("PMD2", kind_name(head.kind), head.width, head.height, content, prov, ""));
}

}  // namespace pat::mapdata
