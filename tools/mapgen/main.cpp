// mapgen - procedural test map generator and map file inspector (E3-T03, ADR-0003).
//
//   mapgen --out map.pmd [--width 8192 --height 4096 --seed 1 --provinces 400 --threads 0]
//          [--preview map.png] [--no-validate]
//   mapgen --info map.pmd [--preview map.png]      (PMD1, or one file of a PMD2 set)
//   mapgen --migrate in.pmd outdir                 (PMD1 -> outdir/physical.pmd + provinces.pmd)
//   mapgen --import stage1dir outdir [--provinces 400 --seed 1 --threads 0 --zstd-level 3]
//          [--preview map.png]                     (stage-1 geodata -> PMD2 set, Geo-3)
//
// With --out or --info, `--export-graph graph.pd --metres-per-px N [--graph-id m1]` also writes the
// province graph for the simulation (E16-T04, docs/dev/army-model.md section 5). The M1 graph:
//   mapgen --out m1.pmd --width 256 --height 128 --seed 7 --provinces 20 --threads 1
//          --export-graph data/scenarios/m1/graph.pd --metres-per-px 5000
//
// Exit codes: 0 ok, 1 generation/IO failure, 2 usage error, 3 validation failure.

#include "pat/core/file_io.hpp"
#include "pat/core/log.hpp"
#include "pat/core/png_writer.hpp"
#include "pat/mapdata/graph_export.hpp"
#include "pat/mapdata/map_format.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/mapdata/map_import.hpp"
#include "pat/mapdata/map_migrate.hpp"
#include "pat/mapdata/map_validate.hpp"
#include "pat/mapdata/nature_layer.hpp"
#include "pat/mapdata/rivers.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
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
    int zstd_level = 3;
    std::string preview;
    std::string export_graph;
    std::string graph_id = "m1";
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
        } else if (a == "--zstd-level" && (v = next()) != nullptr) {
            std::uint32_t level = 0;
            if (!parse_number(v, level) || level < 1 || level > 22) {
                return false;
            }
            o.zstd_level = static_cast<int>(level);
        } else if (a == "--preview" && (v = next()) != nullptr) {
            o.preview = v;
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
    if (static_cast<int>(generating) + static_cast<int>(inspecting) + static_cast<int>(migrating) +
            static_cast<int>(importing) !=
        1) {
        return false;  // exactly one mode
    }
    if (!o.export_graph.empty() && (migrating || importing || o.metres_per_px == 0 || o.graph_id.empty())) {
        return false;  // the graph needs a map and a scale
    }
    return o.gen.width >= 64 && o.gen.height >= 32 && o.gen.width <= 16384 && o.gen.height <= 16384 &&
           o.gen.province_count >= 1;
}

void usage() {
    std::fprintf(
        stderr,
        "usage: mapgen --out FILE [--width N --height N --seed N --provinces N --threads N]\n"
        "              [--preview FILE.png] [--no-validate]\n"
        "       mapgen --info FILE [--preview FILE.png]\n"
        "       (--out / --info) --export-graph GRAPH.pd --metres-per-px N [--graph-id ID]\n"
        "       mapgen --migrate IN.pmd OUTDIR\n"
        "       mapgen --import STAGE1DIR OUTDIR [--provinces N --seed N --threads N --zstd-level N]\n"
        "              [--preview FILE.png]\n");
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
bool write_preview(const MapData& map, const std::string& path) {
    const std::uint32_t pw = std::min<std::uint32_t>(map.width, 2048);
    const std::uint32_t ph = std::max<std::uint32_t>(
        1, static_cast<std::uint32_t>(static_cast<std::uint64_t>(map.height) * pw / map.width));
    const double step = static_cast<double>(map.width) / pw;
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(pw) * ph * 3);

    const auto sample = [&](std::int64_t x, std::int64_t y) {
        x = std::clamp<std::int64_t>(x, 0, map.width - 1);
        y = std::clamp<std::int64_t>(y, 0, map.height - 1);
        return static_cast<std::size_t>(y) * map.width + static_cast<std::size_t>(x);
    };
    const double exaggeration = 40.0 / std::max(1.0, step);

    for (std::uint32_t py = 0; py < ph; ++py) {
        for (std::uint32_t px = 0; px < pw; ++px) {
            const auto sx = static_cast<std::int64_t>((px + 0.5) * step);
            const auto sy = static_cast<std::int64_t>((py + 0.5) * step);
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
    const MapData& map = loaded.value();
    auto layers = migrate_pmd1(map);
    if (!layers) {
        std::fprintf(stderr, "error: %s\n", layers.error().message.c_str());
        return layers.error().code == migrate_error::kInvalidSource ? 3 : 1;
    }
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
    std::printf("round trip   : OK (the set loads back to the original map)\n");
    return 0;
}

/// Writes the province graph (E16-T04, docs/dev/army-model.md section 5).
int export_graph(const Options& opt, const MapData& map) {
    const GraphExport graph = export_province_graph(map, opt.metres_per_px);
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

/// Stage-1 geodata -> PMD2 set (Geo-3): builds the layers, writes them, loads the set back with
/// load_map and checks that it gives the same map.
int import_geodata(const Options& opt) {
    auto t = std::chrono::steady_clock::now();
    auto input = read_stage1(opt.import_in);
    if (!input) {
        std::fprintf(stderr, "error: %s\n", input.error().message.c_str());
        return 1;
    }
    const Stage1Data& in = input.value();
    std::printf("read %s in %.2f s: %u x %u, projection %s, %zu source file(s) without SHA-256\n",
                opt.import_in.c_str(),
                seconds_since(t),
                in.width,
                in.height,
                in.projection_id.c_str(),
                in.unverified_files);

    ImportParams params;
    params.province_count = opt.gen.province_count;
    params.seed = opt.gen.seed;
    params.threads = opt.gen.threads;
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
    std::printf(
        "provinces    : %zu placeholder + %zu islands\n", r.placeholder_provinces, r.island_provinces);

    // Rivers (E5-A10): the Natural Earth lines of stage 1 become RIVR/RVEC of physical.pmd.
    NatureLayer nature;
    const std::filesystem::path pgl_path = std::filesystem::path(opt.import_in) / kStage1RiversName;
    if (std::error_code ec; std::filesystem::is_regular_file(pgl_path, ec)) {
        auto pgl = read_pgl_file(pgl_path);
        RiverImportReport rr;
        auto rivers = pgl ? rivers_from_polylines(pgl.value(), layers.physical, &rr)
                          : pat::core::Result<RiverLayer, pat::core::Error>::err(pgl.error());
        if (!rivers) {
            std::fprintf(stderr, "error: %s\n", rivers.error().message.c_str());
            return 1;
        }
        nature.rivers = std::move(rivers.value());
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
    if (nature.rivers) {
        auto rivers_back = read_map_rivers(dir / kPhysicalFileName);
        if (!rivers_back || rivers_back.value() != nature.rivers->rivers) {
            std::fprintf(stderr, "ROUND TRIP FAILED: the rivers do not load back\n");
            return 3;
        }
    }
    print_stats(back.value());
    if (!opt.preview.empty()) {
        if (!write_preview(back.value(), opt.preview)) {
            std::fprintf(stderr, "error: cannot write preview %s\n", opt.preview.c_str());
            return 1;
        }
        std::printf("preview      : %s\n", opt.preview.c_str());
    }
    return 0;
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
        if (!write_preview(map, opt.preview)) {
            std::fprintf(stderr, "error: cannot write preview %s\n", opt.preview.c_str());
            return 1;
        }
        std::printf("preview      : %s\n", opt.preview.c_str());
    }
    if (!opt.export_graph.empty()) {
        return export_graph(opt, map);
    }
    return 0;
}
