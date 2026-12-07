// mapgen - procedural test map generator and map file inspector (E3-T03, ADR-0003).
//
//   mapgen --out map.pmd [--width 8192 --height 4096 --seed 1 --provinces 400 --threads 0]
//          [--preview map.png] [--no-validate]
//   mapgen --info map.pmd [--preview map.png]      (PMD1, or one file of a PMD2 set)
//   mapgen --migrate in.pmd outdir                 (PMD1 -> outdir/physical.pmd + provinces.pmd,
//                                                   with procedural vegetation densities)
//   mapgen --import stage1dir outdir [--provinces 400 --seed 1 --threads 0 --zstd-level 3]
//          [--preview map.png]                     (stage-1 geodata -> PMD2 set, Geo-3)
//          [--zones zones.json]                    (provinces from the zones of 1703, Geo-7)
//          [--physical-fixes FIXES]                (geography of 1703: reservoirs, seas, canals; Geo-6;
//                                                   FIXES = physical_fixes.json or a corrections.pmd)
//   mapgen --pack-fixes physical_fixes.json corrections.pmd   (the fixes as a PMD2 container of kind 3,
//   Geo-16;
//                                                   reads it back and checks it gives the same set)
//   mapgen --vegetation physical.pmd [--seed N]    (add or replace procedural vegetation densities
//                                                   in a PMD2 set, e.g. one written before E5-A7)
//
// --vegetation-shift N (0..3, default 1) sets the cell of the vegetation rasters (E5-A7);
// --vegetation-preview FILE.png draws them (conifer dark green, birch light green, farmland ochre,
// bog blue-grey) for any loaded or written map that has them.
//
// `mapgen --info FILE --provenance-json OUT.json` (OUT "-" = stdout) writes only the provenance of the
// file (any PMD2 kind, corrections container included) as JSON, after a strict check of every checksum;
// tools/geo/provenance.py checks it against the data-source manifest (Geo-16).
//
// --preview-crop X0 Y0 X1 Y1 limits --preview to that pixel rectangle of the map (x1, y1 exclusive),
// drawn at full resolution up to 2048 px wide: a close view of one region (Geo-19 snapshots).
//
// With --out or --info, `--export-graph graph.pd --metres-per-px N [--graph-id m1]` also writes the
// province graph for the simulation (E16-T04, docs/dev/army-model.md section 5). The M1 graph is the
// 324 provinces of 1703 on the real map (#824; eqc, 1300 m per pixel at lat_ts 60):
//   mapgen --info <map>/provinces.pmd --export-graph data/scenarios/m1/graph.pd --metres-per-px 1300
//          --graph-seeds <work>/eqc/zones.json
//
// Exit codes: 0 ok, 1 generation/IO failure, 2 usage error, 3 validation failure.

#include "pat/core/file_io.hpp"
#include "pat/core/log.hpp"
#include "pat/core/png_writer.hpp"
#include "pat/mapdata/geo_projection.hpp"
#include "pat/mapdata/graph_export.hpp"
#include "pat/mapdata/map_format.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/mapdata/map_import.hpp"
#include "pat/mapdata/map_migrate.hpp"
#include "pat/mapdata/map_validate.hpp"
#include "pat/mapdata/nature_layer.hpp"
#include "pat/mapdata/physical_fixes.hpp"
#include "pat/mapdata/provenance_json.hpp"
#include "pat/mapdata/province_layer.hpp"
#include "pat/mapdata/province_zones.hpp"
#include "pat/mapdata/rivers.hpp"
#include "pat/mapdata/vegetation.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "cli_args.hpp"

namespace {

using namespace pat::mapdata;

struct Options {
    GenParams gen;
    std::string out;
    std::string info;
    std::string migrate_in;
    std::string migrate_out;
    std::string import_in;
    std::string import_out;
    std::string vegetation;
    std::string vegetation_preview;
    std::uint8_t vegetation_shift = kDefaultVegetationShift;
    std::string zones;
    std::string physical_fixes;
    std::string pack_in;
    std::string pack_out;
    std::string provenance_json;
    int zstd_level = 3;
    std::string preview;
    std::uint32_t crop[4] = {0, 0, 0, 0};  // --preview-crop x0 y0 x1 y1; x1 == 0: the whole map
    std::string export_graph;
    std::string graph_id = "m1";
    std::string graph_seeds;  // zones.json: export only the provinces grown from its seeds (#824)
    std::uint32_t metres_per_px = 0;
    bool validate = true;
};

/// Strict unsigned parse of an option value that must fit in `T`.
template <typename T>
bool parse_number(const char* text, T& out) {
    const auto parsed = pat::tools::parse_u64(text);
    if (!parsed || *parsed > std::numeric_limits<T>::max()) {
        return false;
    }
    out = static_cast<T>(*parsed);
    return true;
}

bool parse(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : nullptr; };
        const char* v = nullptr;
        if (a == "--out" && (v = next()) != nullptr) {
            o.out = v;
        } else if (a == "--info" && (v = next()) != nullptr) {
            o.info = v;
        } else if (a == "--migrate" && (v = next()) != nullptr) {
            o.migrate_in = v;
            const char* dir = next();
            if (dir == nullptr) {
                return false;
            }
            o.migrate_out = dir;
        } else if (a == "--import" && (v = next()) != nullptr) {
            o.import_in = v;
            const char* dir = next();
            if (dir == nullptr) {
                return false;
            }
            o.import_out = dir;
        } else if (a == "--vegetation" && (v = next()) != nullptr) {
            o.vegetation = v;
        } else if (a == "--vegetation-preview" && (v = next()) != nullptr) {
            o.vegetation_preview = v;
        } else if (a == "--vegetation-shift" && (v = next()) != nullptr) {
            if (!parse_number(v, o.vegetation_shift) || o.vegetation_shift > 3) {
                return false;
            }
        } else if (a == "--zones" && (v = next()) != nullptr) {
            o.zones = v;
        } else if (a == "--physical-fixes" && (v = next()) != nullptr) {
            o.physical_fixes = v;
        } else if (a == "--pack-fixes" && (v = next()) != nullptr) {
            o.pack_in = v;
            const char* file = next();
            if (file == nullptr) {
                return false;
            }
            o.pack_out = file;
        } else if (a == "--provenance-json" && (v = next()) != nullptr) {
            o.provenance_json = v;
        } else if (a == "--zstd-level" && (v = next()) != nullptr) {
            std::uint32_t level = 0;
            if (!parse_number(v, level) || level < 1 || level > 22) {
                return false;
            }
            o.zstd_level = static_cast<int>(level);
        } else if (a == "--preview" && (v = next()) != nullptr) {
            o.preview = v;
        } else if (a == "--preview-crop") {
            for (std::uint32_t& c : o.crop) {
                if ((v = next()) == nullptr || !parse_number(v, c)) {
                    return false;
                }
            }
            if (o.crop[2] <= o.crop[0] || o.crop[3] <= o.crop[1]) {
                return false;
            }
        } else if (a == "--width" && (v = next()) != nullptr) {
            if (!parse_number(v, o.gen.width)) {
                return false;
            }
        } else if (a == "--height" && (v = next()) != nullptr) {
            if (!parse_number(v, o.gen.height)) {
                return false;
            }
        } else if (a == "--seed" && (v = next()) != nullptr) {
            if (!parse_number(v, o.gen.seed)) {
                return false;
            }
        } else if (a == "--provinces" && (v = next()) != nullptr) {
            if (!parse_number(v, o.gen.province_count)) {
                return false;
            }
        } else if (a == "--threads" && (v = next()) != nullptr) {
            if (!parse_number(v, o.gen.threads)) {
                return false;
            }
        } else if (a == "--export-graph" && (v = next()) != nullptr) {
            o.export_graph = v;
        } else if (a == "--graph-seeds" && (v = next()) != nullptr) {
            o.graph_seeds = v;
        } else if (a == "--graph-id" && (v = next()) != nullptr) {
            o.graph_id = v;
        } else if (a == "--metres-per-px" && (v = next()) != nullptr) {
            if (!parse_number(v, o.metres_per_px) || o.metres_per_px == 0) {
                return false;
            }
        } else if (a == "--no-validate") {
            o.validate = false;
        } else {
            return false;
        }
    }
    const bool generating = !o.out.empty();
    const bool inspecting = !o.info.empty();
    const bool migrating = !o.migrate_in.empty();
    const bool importing = !o.import_in.empty();
    const bool vegetating = !o.vegetation.empty();
    const bool packing = !o.pack_in.empty();
    if (static_cast<int>(generating) + static_cast<int>(inspecting) + static_cast<int>(migrating) +
            static_cast<int>(importing) + static_cast<int>(vegetating) + static_cast<int>(packing) !=
        1) {
        return false;  // exactly one mode
    }
    if (!o.provenance_json.empty() && !inspecting) {
        return false;  // the provenance is read from a file named by --info
    }
    if (!o.export_graph.empty() &&
        (migrating || importing || vegetating || packing || o.metres_per_px == 0 || o.graph_id.empty())) {
        return false;  // the graph needs a map and a scale
    }
    if (!o.graph_seeds.empty() && (o.export_graph.empty() || !inspecting)) {
        return false;  // seeds pick provinces by key: only a keyed (PMD2) map read with --info has keys
    }
    if ((!o.zones.empty() || !o.physical_fixes.empty()) && !importing) {
        return false;  // zones and physical fixes only feed the import
    }
    return o.gen.width >= 64 && o.gen.height >= 32 && o.gen.width <= 16384 && o.gen.height <= 16384 &&
           o.gen.province_count >= 1;
}

void usage() {
    std::fprintf(
        stderr,
        "usage: mapgen --out FILE [--width N --height N --seed N --provinces N --threads N]\n"
        "              [--preview FILE.png] [--no-validate]\n"
        "       mapgen --info FILE [--preview FILE.png | --provenance-json OUT.json]\n"
        "       mapgen --pack-fixes physical_fixes.json corrections.pmd\n"
        "       (with --preview) [--preview-crop X0 Y0 X1 Y1]\n"
        "       (--out / --info) --export-graph GRAPH.pd --metres-per-px N [--graph-id ID]\n"
        "              [--graph-seeds ZONES.json]   (with --info on a PMD2 map: seeded provinces only)\n"
        "       mapgen --migrate IN.pmd OUTDIR\n"
        "       mapgen --import STAGE1DIR OUTDIR [--provinces N --seed N --threads N --zstd-level N]\n"
        "              [--preview FILE.png] [--zones ZONES.json] [--physical-fixes FIXES.json]\n"
        "       mapgen --vegetation PHYSICAL.pmd [--seed N --threads N --zstd-level N]\n"
        "       (any mode) [--vegetation-shift 0..3] [--vegetation-preview FILE.png]\n");
}

void print_stats(const MapData& map) {
    std::size_t land = 0;
    for (const std::uint16_t p : map.provinces) {
        land += p != 0 ? 1U : 0U;
    }
    std::vector<std::uint32_t> areas;
    std::size_t edges = 0;
    std::size_t coastal = 0;
    for (const Province& p : map.province_list) {
        areas.push_back(p.area_px);
        edges += p.neighbors.size();
        coastal += p.coastal ? 1U : 0U;
    }
    std::sort(areas.begin(), areas.end());
    std::printf("map          : %u x %u px, seed %llu, sea level %u\n",
                map.width,
                map.height,
                static_cast<unsigned long long>(map.seed),
                map.sea_level);
    std::printf("land         : %zu px (%.1f%%)\n",
                land,
                100.0 * static_cast<double>(land) / static_cast<double>(map.pixel_count()));
    if (!areas.empty()) {
        std::printf("provinces    : %zu (area px min %u / median %u / max %u), %zu coastal\n",
                    areas.size(),
                    areas.front(),
                    areas[areas.size() / 2],
                    areas.back(),
                    coastal);
        std::printf("graph        : %zu edges, average degree %.2f, %zu reachable from province 1\n",
                    edges / 2,
                    static_cast<double>(edges) / static_cast<double>(areas.size()),
                    reachable_province_count(map));
    }
}

/// Vegetation summary (E5-A7): cell size and the mean density of each type over the cells.
void print_vegetation(const MapData& map) {
    if (map.vegetation.empty()) {
        std::printf("vegetation   : none\n");
        return;
    }
    static constexpr const char* kNames[kVegetationCount] = {"conifer", "birch", "farmland", "bog"};
    const unsigned cell = 1U << map.vegetation.shift;
    std::printf("vegetation   : cell %ux%u px, mean density", cell, cell);
    for (std::size_t t = 0; t < kVegetationCount; ++t) {
        std::uint64_t sum = 0;
        for (const std::uint8_t d : map.vegetation.density[t]) {
            sum += d;
        }
        std::printf(" %s %.1f",
                    kNames[t],
                    static_cast<double>(sum) / static_cast<double>(map.vegetation.density[t].size()));
    }
    std::printf(" (of 255)\n");
}

/// Debug picture of the vegetation densities: one pixel per cell, colours mixed by density over a
/// pale ground, water dark.
bool write_vegetation_preview(const MapData& map, const std::string& path) {
    const VegetationLayer& v = map.vegetation;
    const std::uint32_t cw = region_raster_extent(map.width, v.shift);
    const std::uint32_t ch = region_raster_extent(map.height, v.shift);
    static constexpr float kColor[kVegetationCount][3] = {
        {0.08f, 0.30f, 0.14f}, {0.55f, 0.78f, 0.35f}, {0.86f, 0.70f, 0.30f}, {0.35f, 0.45f, 0.62f}};
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(cw) * ch * 3);
    for (std::uint32_t y = 0; y < ch; ++y) {
        for (std::uint32_t x = 0; x < cw; ++x) {
            const std::size_t cell = static_cast<std::size_t>(y) * cw + x;
            const std::size_t px =
                map.index(std::min(map.width - 1, x << v.shift), std::min(map.height - 1, y << v.shift));
            const bool land = map.is_land(px);
            const float ground[3] = {land ? 0.93f : 0.12f, land ? 0.91f : 0.16f, land ? 0.85f : 0.24f};
            float rest = 1.0f;
            float mix[3] = {0.0f, 0.0f, 0.0f};
            for (std::size_t t = 0; t < kVegetationCount; ++t) {
                const float share = static_cast<float>(v.density[t][cell]) / 255.0f;
                rest -= share;
                for (std::size_t k = 0; k < 3; ++k) {
                    mix[k] += share * kColor[t][k];
                }
            }
            for (std::size_t k = 0; k < 3; ++k) {
                const float value = mix[k] + std::max(rest, 0.0f) * ground[k];
                rgb[cell * 3 + k] = static_cast<std::uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f);
            }
        }
    }
    return pat::core::write_png_rgb(path, cw, ch, rgb);
}

/// The vegetation summary and --vegetation-preview once a map is at hand; 0 or a failure exit code.
int vegetation_outputs(const std::string& preview, const MapData& map) {
    print_vegetation(map);
    if (preview.empty()) {
        return 0;
    }
    if (map.vegetation.empty()) {
        std::fprintf(stderr, "error: the map has no vegetation densities to preview\n");
        return 1;
    }
    if (!write_vegetation_preview(map, preview)) {
        std::fprintf(stderr, "error: cannot write preview %s\n", preview.c_str());
        return 1;
    }
    std::printf("vegetation preview: %s\n", preview.c_str());
    return 0;
}

struct Rgb {
    float r, g, b;
};

Rgb material_color(Material m) {
    switch (m) {
        case Material::DeepWater:
            return {0.05f, 0.14f, 0.30f};
        case Material::ShallowWater:
            return {0.12f, 0.30f, 0.46f};
        case Material::Beach:
            return {0.80f, 0.74f, 0.55f};
        case Material::Plains:
            return {0.45f, 0.58f, 0.28f};
        case Material::Steppe:
            return {0.66f, 0.62f, 0.34f};
        case Material::Forest:
            return {0.14f, 0.34f, 0.16f};
        case Material::Hills:
            return {0.48f, 0.42f, 0.28f};
        case Material::Rock:
            return {0.46f, 0.43f, 0.40f};
        case Material::Snow:
            return {0.94f, 0.95f, 0.98f};
        case Material::Tundra:
            return {0.60f, 0.64f, 0.56f};
        default:
            return {1.0f, 0.0f, 1.0f};
    }
}

/// Writes a shaded preview: terrain materials with a hill-shade, province borders drawn on top.
/// `crop` (x0, y0, x1, y1; x1 == 0 for the whole map) limits it to a rectangle of the map.
/// `rivers` (RIVR of an import, or empty) are drawn blue over the provinces.
bool write_preview(const MapData& map,
                   const std::string& path,
                   const std::uint32_t (&crop)[4],
                   std::span<const std::uint8_t> rivers = {}) {
    const bool cropped = crop[2] != 0;
    const std::uint32_t x0 = cropped ? std::min(crop[0], map.width - 1U) : 0U;
    const std::uint32_t y0 = cropped ? std::min(crop[1], map.height - 1U) : 0U;
    const std::uint32_t cw = (cropped ? std::min(crop[2], map.width) : map.width) - x0;
    const std::uint32_t ch = (cropped ? std::min(crop[3], map.height) : map.height) - y0;
    if (cw == 0 || ch == 0) {
        return false;
    }
    const std::uint32_t pw = std::min<std::uint32_t>(cw, 2048);
    const std::uint32_t ph =
        std::max<std::uint32_t>(1, static_cast<std::uint32_t>(static_cast<std::uint64_t>(ch) * pw / cw));
    const double step = static_cast<double>(cw) / pw;
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(pw) * ph * 3);

    const auto sample = [&](std::int64_t x, std::int64_t y) {
        x = std::clamp<std::int64_t>(x, 0, map.width - 1);
        y = std::clamp<std::int64_t>(y, 0, map.height - 1);
        return static_cast<std::size_t>(y) * map.width + static_cast<std::size_t>(x);
    };
    const double exaggeration = 40.0 / std::max(1.0, step);

    for (std::uint32_t py = 0; py < ph; ++py) {
        for (std::uint32_t px = 0; px < pw; ++px) {
            const auto sx = static_cast<std::int64_t>(x0 + (px + 0.5) * step);
            const auto sy = static_cast<std::int64_t>(y0 + (py + 0.5) * step);
            const std::size_t i = sample(sx, sy);
            const auto istep = static_cast<std::int64_t>(std::max(1.0, step));
            const double dzdx = (static_cast<double>(map.heights[sample(sx + istep, sy)]) -
                                 static_cast<double>(map.heights[sample(sx - istep, sy)])) /
                                (2.0 * istep);
            const double dzdy = (static_cast<double>(map.heights[sample(sx, sy + istep)]) -
                                 static_cast<double>(map.heights[sample(sx, sy - istep)])) /
                                (2.0 * istep);
            // Light from the north-west.
            const double nx = -dzdx * exaggeration / 65535.0 * 60.0;
            const double ny = -dzdy * exaggeration / 65535.0 * 60.0;
            const double inv = 1.0 / std::sqrt(nx * nx + ny * ny + 1.0);
            const double shade =
                std::clamp(0.75 + 0.9 * ((-nx * 0.55 - ny * 0.55 + 0.63) * inv - 0.63), 0.35, 1.25);

            Rgb c = material_color(static_cast<Material>(map.materials[i]));
            const std::uint16_t prov = map.provinces[i];
            if (prov != 0) {
                const std::uint32_t pc = map.province_list[prov - 1U].color_rgb;
                const Rgb pr{static_cast<float>((pc >> 16U) & 0xFFU) / 255.0f,
                             static_cast<float>((pc >> 8U) & 0xFFU) / 255.0f,
                             static_cast<float>(pc & 0xFFU) / 255.0f};
                c = {c.r * 0.55f + pr.r * 0.45f, c.g * 0.55f + pr.g * 0.45f, c.b * 0.55f + pr.b * 0.45f};
                // Province border: a different province to the right or below.
                const std::size_t right = sample(sx + istep, sy);
                const std::size_t below = sample(sx, sy + istep);
                if (map.provinces[right] != prov || map.provinces[below] != prov) {
                    c = {c.r * 0.35f, c.g * 0.35f, c.b * 0.35f};
                }
            }
            if (!rivers.empty() && rivers[i] != 0) {
                c = {0.15f, 0.35f, 0.85f};
            }
            const auto out = [&](float v) {
                return static_cast<std::uint8_t>(std::clamp(v * static_cast<float>(shade), 0.0f, 1.0f) *
                                                 255.0f);
            };
            const std::size_t o = (static_cast<std::size_t>(py) * pw + px) * 3;
            rgb[o] = out(c.r);
            rgb[o + 1] = out(c.g);
            rgb[o + 2] = out(c.b);
        }
    }
    return pat::core::write_png_rgb(path, pw, ph, rgb);
}

double seconds_since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
}

/// PMD1 -> PMD2 (ADR-0007 section 5): writes the two files and checks that loading them gives the
/// original map back.
int migrate(const Options& opt) {
    const auto t = std::chrono::steady_clock::now();
    auto loaded = read_map_file(opt.migrate_in);
    if (!loaded) {
        std::fprintf(stderr, "error: %s\n", loaded.error().message.c_str());
        return 1;
    }
    MapData map = std::move(loaded).value();
    auto layers = migrate_pmd1(map);
    if (!layers) {
        std::fprintf(stderr, "error: %s\n", layers.error().message.c_str());
        return layers.error().code == migrate_error::kInvalidSource ? 3 : 1;
    }
    // PMD1 has no vegetation: the set gets the procedural densities of the map (E5-A7).
    VegetationParams vp;
    vp.shift = opt.vegetation_shift;
    vp.seed = map.seed;
    vp.threads = opt.gen.threads;
    map.vegetation = generate_vegetation(map, vp);
    layers.value().vegetation = map.vegetation;
    auto written = write_map_set(opt.migrate_out, layers.value());
    if (!written) {
        std::fprintf(stderr, "error: %s\n", written.error().message.c_str());
        return 1;
    }
    const std::filesystem::path dir = opt.migrate_out;
    const auto kilobytes = [&](const char* name) {
        return static_cast<double>(std::filesystem::file_size(dir / name)) / 1024.0;
    };
    std::printf("migrated %s in %.2f s: %zu water bodies, %zu provinces\n",
                opt.migrate_in.c_str(),
                seconds_since(t),
                layers.value().physical.water_bodies.size(),
                layers.value().provinces.entries.size());
    std::printf("wrote %s (%.1f KB) and %s (%.1f KB)\n",
                (dir / kPhysicalFileName).string().c_str(),
                kilobytes(kPhysicalFileName),
                (dir / kProvincesFileName).string().c_str(),
                kilobytes(kProvincesFileName));
    auto back = load_map(dir / kPhysicalFileName);
    if (!back) {
        std::fprintf(stderr, "error: cannot read the migrated set: %s\n", back.error().message.c_str());
        return 1;
    }
    if (!(back.value() == map)) {
        std::fprintf(stderr, "ROUND TRIP FAILED: the migrated set does not load back to the original\n");
        return 3;
    }
    std::printf("round trip   : OK (the set loads back to the original map with its vegetation)\n");
    return vegetation_outputs(opt.vegetation_preview, back.value());
}

/// Writes the province graph (E16-T04, docs/dev/army-model.md section 5).
/// A PMD2 map read with --info names its nodes by its own keys as content ids (ru-moskva -> ru_moskva);
/// with --graph-seeds only the provinces grown from the seeds of that zones.json are nodes (the
/// provinces of the game, #824): the unseeded land of other polities and the islands are left out.
int export_graph(const Options& opt, const MapData& map) {
    GraphExport graph;
    std::vector<std::string> keys;
    if (!opt.info.empty()) {
        auto loaded = load_map_province_keys(opt.info);
        if (!loaded) {
            std::fprintf(stderr, "error: %s\n", loaded.error().message.c_str());
            return 1;
        }
        keys = std::move(loaded).value();
    }
    if (!keys.empty()) {
        if (!opt.graph_seeds.empty()) {
            const auto text = pat::core::read_file_text(opt.graph_seeds);
            if (!text) {
                std::fprintf(stderr, "error: cannot read %s\n", opt.graph_seeds.c_str());
                return 1;
            }
            const auto zones = parse_zones_descriptor(text.value());
            if (!zones) {
                std::fprintf(stderr, "error: %s\n", zones.error().message.c_str());
                return 1;
            }
            std::set<std::string, std::less<>> seeded;
            for (const ZoneSeed& seed : zones.value().seeds) {
                seeded.insert(seed.key);
            }
            for (std::string& key : keys) {
                if (!seeded.contains(key)) {
                    key.clear();
                }
            }
        }
        for (std::string& key : keys) {
            if (!key.empty()) {
                key = province_content_id(key);
            }
        }
        graph = export_province_graph(map, opt.metres_per_px, keys);
    } else if (!opt.graph_seeds.empty()) {
        std::fprintf(stderr, "error: --graph-seeds needs a map with province keys (PMD2)\n");
        return 1;
    } else {
        graph = export_province_graph(map, opt.metres_per_px);
    }
    const std::string text = format_graph_pd(graph, opt.graph_id, opt.metres_per_px);
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(text.data());
    const auto written = pat::core::write_file_atomic(opt.export_graph, std::span(bytes, text.size()));
    if (!written) {
        std::fprintf(stderr, "error: cannot write graph %s\n", opt.export_graph.c_str());
        return 1;
    }
    std::printf("graph        : %s (%zu nodes, %zu edges)\n",
                opt.export_graph.c_str(),
                graph.nodes.size(),
                graph.edges.size());
    return 0;
}

/// True if the file starts with the PMD1 magic (a PMD2 set is validated by load_map itself).
bool is_pmd1_file(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) {
        return false;
    }
    char magic[4] = {};
    const std::size_t got = std::fread(magic, 1, sizeof magic, f);
    std::fclose(f);
    return got == 4 && magic[0] == 'P' && magic[1] == 'M' && magic[2] == 'D' && magic[3] == '1';
}

/// physical_fixes.json (+ raster) -> corrections container of kind 3 (Geo-16), read back and compared.
int pack_fixes(const Options& opt) {
    auto read = read_physical_fixes(opt.pack_in);
    if (!read) {
        std::fprintf(stderr, "error: %s\n", read.error().message.c_str());
        return 1;
    }
    PhysicalFixSet set = std::move(read).value();
    Pmd2WriterOptions writer;
    writer.zstd_level = opt.zstd_level;
    writer.threads = opt.gen.threads;
    auto bytes = serialize_physical_fixes(set, writer);
    if (!bytes) {
        std::fprintf(stderr, "error: %s\n", bytes.error().message.c_str());
        return 1;
    }
    auto written = pat::core::write_file_atomic(opt.pack_out, bytes.value());
    if (!written) {
        std::fprintf(stderr, "error: cannot write %s\n", opt.pack_out.c_str());
        return 1;
    }
    auto back = read_physical_fixes_container(bytes.value());
    set.raster_file.clear();  // a container names no raster file
    if (!back || !(back.value() == set)) {
        std::fprintf(stderr, "error: the container does not read back to the same set\n");
        return 1;
    }
    std::printf("wrote %s: %zu fixes, %zu references, %.1f KB\n",
                opt.pack_out.c_str(),
                set.fixes.size(),
                set.references.size(),
                static_cast<double>(bytes.value().size()) / 1024.0);
    return 0;
}

/// --info FILE --provenance-json OUT: only the provenance, after a strict check of the file.
int provenance_output(const Options& opt) {
    auto json = map_provenance_json(opt.info);
    if (!json) {
        std::fprintf(stderr, "error: %s\n", json.error().message.c_str());
        return 1;
    }
    if (opt.provenance_json == "-") {
        std::fputs(json.value().c_str(), stdout);
        return 0;
    }
    const auto& text = json.value();
    const std::span<const std::uint8_t> bytes(reinterpret_cast<const std::uint8_t*>(text.data()),
                                              text.size());
    if (!pat::core::write_file_atomic(opt.provenance_json, bytes)) {
        std::fprintf(stderr, "error: cannot write %s\n", opt.provenance_json.c_str());
        return 1;
    }
    return 0;
}

/// Stage-1 geodata -> PMD2 set (Geo-3): builds the layers, writes them, loads the set back with
/// load_map and checks that it gives the same map.
int import_geodata(const Options& opt) {
    auto t = std::chrono::steady_clock::now();
    auto input = read_stage1(opt.import_in);
    if (!input) {
        std::fprintf(stderr, "error: %s\n", input.error().message.c_str());
        return 1;
    }
    Stage1Data& in = input.value();
    std::printf("read %s in %.2f s: %u x %u, projection %s, %zu source file(s) without SHA-256\n",
                opt.import_in.c_str(),
                seconds_since(t),
                in.width,
                in.height,
                in.projection_id.c_str(),
                in.unverified_files);

    // Geography of 1703 (Geo-6): reservoirs drained, seas raised, canals left out.
    PhysicalFixSet fixes;
    if (!opt.physical_fixes.empty()) {
        auto read = read_physical_fixes(opt.physical_fixes);
        auto applied = read ? apply_physical_fixes(read.value(), in)
                            : pat::core::Result<PhysicalFixReport, pat::core::Error>::err(read.error());
        if (!applied) {
            std::fprintf(stderr, "error: %s\n", applied.error().message.c_str());
            return 1;
        }
        fixes = std::move(read).value();
        std::printf("1703 fixes   : %zu from %s\n", fixes.fixes.size(), opt.physical_fixes.c_str());
        for (std::size_t k = 0; k < fixes.fixes.size(); ++k) {
            if (fixes.fixes[k].kind != PhysicalFixKind::drop_river) {
                std::printf("  %-28s %9zu px\n", fixes.fixes[k].id.c_str(), applied.value().changed_px[k]);
            }
        }
    }

    ImportParams params;
    params.province_count = opt.gen.province_count;
    params.seed = opt.gen.seed;
    params.threads = opt.gen.threads;
    ZoneSet zones;
    if (!opt.zones.empty()) {
        auto read = read_zones(opt.zones);
        if (!read) {
            std::fprintf(stderr, "error: %s\n", read.error().message.c_str());
            return 1;
        }
        zones = std::move(read).value();
        params.zones = &zones;
        std::printf("zones        : %zu zones, %zu seeds from %s\n",
                    zones.zones.size(),
                    zones.seeds.size(),
                    opt.zones.c_str());
    }
    // Rivers (E5-A10): the Natural Earth lines of stage 1 become RIVR/RVEC of physical.pmd; the import
    // builds them before the provinces, whose growth weighs the river crossings (Geo-24).
    PglFile river_lines;
    const std::filesystem::path pgl_path = std::filesystem::path(opt.import_in) / kStage1RiversName;
    if (std::error_code ec; std::filesystem::is_regular_file(pgl_path, ec)) {
        auto pgl = read_pgl_file(pgl_path);
        if (!pgl) {
            std::fprintf(stderr, "error: %s\n", pgl.error().message.c_str());
            return 1;
        }
        river_lines = std::move(pgl).value();
        if (!fixes.fixes.empty()) {
            std::printf("1703 fixes   : %zu river line(s) dropped (canals)\n",
                        drop_physical_fix_rivers(fixes, river_lines));
        }
        params.river_lines = &river_lines;
    }
    t = std::chrono::steady_clock::now();
    auto built = import_stage1(in, params);
    if (!built) {
        std::fprintf(stderr, "error: %s\n", built.error().message.c_str());
        return built.error().code >= 120 && built.error().code < 160 ? 3 : 1;
    }
    const ImportReport& r = built.value().report;
    const MigratedMap& layers = built.value().layers;
    std::printf("imported in %.2f s: %zu land px, %zu filled (no DEM), %zu clamped\n",
                seconds_since(t),
                r.land_px,
                r.nodata_filled_px,
                r.clamped_px);
    std::printf("water        : %zu seas, %zu lakes\n", r.seas, r.lakes);
    if (params.zones != nullptr) {
        std::printf("provinces    : %zu from seeds (%zu snapped onto land) + %zu unseeded pieces of land\n",
                    r.zone_seeded_provinces,
                    r.zone_snapped_seeds,
                    r.zone_leftover_provinces);
    } else {
        std::printf(
            "provinces    : %zu placeholder + %zu islands\n", r.placeholder_provinces, r.island_provinces);
    }

    NatureLayer nature;
    if (built.value().rivers) {
        const RiverImportReport& rr = built.value().river_report;
        nature.rivers = std::move(built.value().rivers);
        std::printf("rivers       : %zu lines, %zu chains -> %zu rivers (%zu reversed, %zu sources, %zu "
                    "dropped), %zu points, "
                    "%zu RIVR px\n",
                    rr.lines,
                    rr.chains,
                    rr.rivers,
                    rr.reversed,
                    rr.sources,
                    rr.dropped,
                    rr.points,
                    rr.pixels);
    }

    Pmd2WriterOptions wo;
    wo.zstd_level = opt.zstd_level;
    wo.threads = opt.gen.threads;
    t = std::chrono::steady_clock::now();
    const std::filesystem::path dir = opt.import_out;
    auto written = write_map_set(opt.import_out, layers, wo);
    if (written && nature.rivers) {
        if (!layers.vegetation.empty()) {
            nature.vegetation = layers.vegetation;  // rewritten with the rivers, kept (E5-A7)
        }
        written = write_physical_with_nature_file(dir / kPhysicalFileName, layers.physical, nature, wo);
    }
    if (!written) {
        std::fprintf(stderr, "error: %s\n", written.error().message.c_str());
        return 1;
    }
    const auto megabytes = [&](const char* name) {
        return static_cast<double>(std::filesystem::file_size(dir / name)) / (1024.0 * 1024.0);
    };
    std::printf("wrote %s (%.2f MiB) and %s (%.2f MiB) in %.2f s (zstd %d)\n",
                (dir / kPhysicalFileName).string().c_str(),
                megabytes(kPhysicalFileName),
                (dir / kProvincesFileName).string().c_str(),
                megabytes(kProvincesFileName),
                seconds_since(t),
                opt.zstd_level);

    auto expected = build_map_data(layers.physical, layers.provinces);
    if (expected) {
        expected.value().vegetation = layers.vegetation;
    }
    ProvinceReadOptions ro;
    ro.threads = opt.gen.threads;
    t = std::chrono::steady_clock::now();
    auto back = load_map(dir / kPhysicalFileName, ro);
    const double load_s = seconds_since(t);
    if (!back || !expected) {
        std::fprintf(stderr,
                     "error: cannot read the imported set: %s\n",
                     (!back ? back.error() : expected.error()).message.c_str());
        return 1;
    }
    if (!(back.value() == expected.value())) {
        std::fprintf(stderr, "ROUND TRIP FAILED: the written set does not load back to the imported map\n");
        return 3;
    }
    std::printf("round trip   : OK, load_map %.3f s\n", load_s);
    // Real areas (#802): the north-up projection is not equal-area, gameplay uses km^2, not pixels.
    if (auto projection = GeoProjection::create(layers.physical.georef); projection) {
        const ProvinceLayer& pl = layers.provinces;
        const std::vector<ProvinceGeoStats> stats =
            province_geo_stats(projection.value(), pl.width, pl.height, pl.province_id, pl.entries.size());
        double land = 0.0;
        double largest = 0.0;
        double area_min = 0.0;
        double area_max = 0.0;
        double scale_min = 0.0;
        double scale_max = 0.0;
        bool first = true;
        for (const ProvinceGeoStats& p : stats) {
            if (p.pixels == 0) {
                continue;
            }
            land += p.area_km2;
            largest = std::max(largest, p.area_km2);
            const double lo = std::min(p.scale.meridian, p.scale.parallel);
            const double hi = std::max(p.scale.meridian, p.scale.parallel);
            area_min = first ? p.area_scale() : std::min(area_min, p.area_scale());
            area_max = first ? p.area_scale() : std::max(area_max, p.area_scale());
            scale_min = first ? lo : std::min(scale_min, lo);
            scale_max = first ? hi : std::max(scale_max, hi);
            first = false;
        }
        std::printf(
            "real area    : %.0f km2 of land in provinces, largest province %.0f km2\n", land, largest);
        std::printf("distortion   : map/real area %.3f..%.3f, linear scale at centroids %.3f..%.3f\n",
                    area_min,
                    area_max,
                    scale_min,
                    scale_max);
    }
    if (nature.rivers) {
        auto rivers_back = read_map_rivers(dir / kPhysicalFileName);
        if (!rivers_back || rivers_back.value() != nature.rivers->rivers) {
            std::fprintf(stderr, "ROUND TRIP FAILED: the rivers do not load back\n");
            return 3;
        }
    }
    print_stats(back.value());
    if (!r.vegetation) {
        std::printf("vegetation   : stage 1 has no vegetation.u8; procedural densities: --vegetation\n");
    }
    if (const int code = vegetation_outputs(opt.vegetation_preview, back.value()); code != 0) {
        return code;
    }
    if (!opt.preview.empty()) {
        const std::span<const std::uint8_t> rivr =
            nature.rivers ? std::span<const std::uint8_t>(nature.rivers->rank_raster)
                          : std::span<const std::uint8_t>{};
        if (!write_preview(back.value(), opt.preview, opt.crop, rivr)) {
            std::fprintf(stderr, "error: cannot write preview %s\n", opt.preview.c_str());
            return 1;
        }
        std::printf("preview      : %s\n", opt.preview.c_str());
    }
    return 0;
}

/// Adds (or replaces) procedural vegetation densities in the physical file of a PMD2 set: every other
/// chunk is copied byte for byte and the coast key is kept, so provinces.pmd stays valid (E5-A7). This
/// is the migration of sets written before PMD2 minor 1.
int add_vegetation(const Options& opt) {
    const auto t = std::chrono::steady_clock::now();
    if (is_pmd1_file(opt.vegetation)) {
        std::fprintf(stderr, "error: %s is PMD1; run --migrate first\n", opt.vegetation.c_str());
        return 2;
    }
    ProvinceReadOptions ro;
    ro.threads = opt.gen.threads;
    auto loaded = load_map(opt.vegetation, ro);
    if (!loaded) {
        std::fprintf(stderr, "error: %s\n", loaded.error().message.c_str());
        return 1;
    }
    MapData map = std::move(loaded).value();
    const std::filesystem::path physical_path =
        std::filesystem::path(opt.vegetation).parent_path() / kPhysicalFileName;
    auto bytes = pat::core::read_file_bytes(physical_path);
    if (!bytes) {
        std::fprintf(stderr, "error: cannot read %s\n", physical_path.string().c_str());
        return 1;
    }
    VegetationParams vp;
    vp.shift = opt.vegetation_shift;
    vp.seed = opt.gen.seed;
    vp.threads = opt.gen.threads;
    NatureLayer nature;
    nature.vegetation = generate_vegetation(map, vp);
    Pmd2WriterOptions wo;
    wo.zstd_level = opt.zstd_level;
    wo.threads = opt.gen.threads;
    auto attached = attach_nature(bytes.value(), nature, wo);
    if (!attached) {
        std::fprintf(stderr, "error: %s\n", attached.error().message.c_str());
        return 1;
    }
    if (!pat::core::write_file_atomic(physical_path, std::span<const std::uint8_t>(attached.value()))) {
        std::fprintf(stderr, "error: cannot write %s\n", physical_path.string().c_str());
        return 1;
    }
    std::printf("vegetation   : %s rewritten in %.2f s (%.2f MiB)\n",
                physical_path.string().c_str(),
                seconds_since(t),
                static_cast<double>(attached.value().size()) / (1024.0 * 1024.0));
    map.vegetation = std::move(*nature.vegetation);
    auto back = load_map(opt.vegetation, ro);
    if (!back || !(back.value() == map)) {
        std::fprintf(stderr, "ROUND TRIP FAILED: the set does not load back with the new vegetation\n");
        return 3;
    }
    std::printf("round trip   : OK\n");
    return vegetation_outputs(opt.vegetation_preview, back.value());
}

}  // namespace

int main(int argc, char** argv) {
    Options opt;
    if (!parse(argc, argv, opt)) {
        usage();
        return 2;
    }

    if (!opt.migrate_in.empty()) {
        return migrate(opt);
    }
    if (!opt.import_in.empty()) {
        return import_geodata(opt);
    }
    if (!opt.vegetation.empty()) {
        return add_vegetation(opt);
    }
    if (!opt.pack_in.empty()) {
        return pack_fixes(opt);
    }
    if (!opt.provenance_json.empty()) {
        return provenance_output(opt);
    }

    MapData map;
    if (!opt.info.empty()) {
        auto t = std::chrono::steady_clock::now();
        ProvinceReadOptions ro;
        ro.threads = opt.gen.threads;
        auto loaded = load_map(opt.info, ro);
        if (!loaded) {
            std::fprintf(stderr, "error: %s\n", loaded.error().message.c_str());
            return 1;
        }
        map = std::move(loaded).value();
        std::printf("loaded %s in %.2f s\n", opt.info.c_str(), seconds_since(t));
    } else {
        auto t = std::chrono::steady_clock::now();
        map = generate_map(opt.gen);
        std::printf("generated in %.2f s\n", seconds_since(t));
        t = std::chrono::steady_clock::now();
        auto written = write_map_file(opt.out, map);
        if (!written) {
            std::fprintf(stderr, "error: %s\n", written.error().message.c_str());
            return 1;
        }
        std::printf("wrote %s (%.1f MB) in %.2f s\n",
                    opt.out.c_str(),
                    static_cast<double>(std::filesystem::file_size(opt.out)) / (1024.0 * 1024.0),
                    seconds_since(t));
    }

    print_stats(map);
    // A PMD2 set was validated by load_map (validate_physical + validate_provinces); validate_map is
    // the PMD1 rule set ("water <=> height <= sea_level", one landmass) and does not hold for real maps.
    if (opt.info.empty() ? opt.validate : is_pmd1_file(opt.info)) {
        const auto t = std::chrono::steady_clock::now();
        const auto valid = validate_map(map);
        if (!valid) {
            std::fprintf(stderr, "VALIDATION FAILED: %s\n", valid.error().message.c_str());
            return 3;
        }
        std::printf("validation   : OK (%.2f s)\n", seconds_since(t));
    }
    if (!opt.preview.empty()) {
        if (!write_preview(map, opt.preview, opt.crop)) {
            std::fprintf(stderr, "error: cannot write preview %s\n", opt.preview.c_str());
            return 1;
        }
        std::printf("preview      : %s\n", opt.preview.c_str());
    }
    if (!opt.info.empty()) {
        if (const int code = vegetation_outputs(opt.vegetation_preview, map); code != 0) {
            return code;
        }
    }
    if (!opt.export_graph.empty()) {
        return export_graph(opt, map);
    }
    return 0;
}
