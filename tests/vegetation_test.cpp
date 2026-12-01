// Vegetation densities (E5-A7, ADR-0007 section 3.7): the VCON/VBIR/VFRM/VBOG chunks of the physical
// container (PMD2 minor 1), loading them into MapData, the migration of minor-0 sets, the corruption
// corpus, and the two producers (procedural generate_vegetation, stage-1 vegetation_from_planes).
// The physical base is the committed migrated fixture (tests/data/maps/v2_migrated, minor 0).

#include "pat/core/file_io.hpp"
#include "pat/mapdata/map_format.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/mapdata/map_migrate.hpp"
#include "pat/mapdata/nature_layer.hpp"
#include "pat/mapdata/vegetation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "test_files.hpp"

using namespace pat::mapdata;

namespace {

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

const std::array<Pmd2ChunkId, kVegetationCount> kChunks = {
    pmd2_chunk_id('V', 'C', 'O', 'N'),
    pmd2_chunk_id('V', 'B', 'I', 'R'),
    pmd2_chunk_id('V', 'F', 'R', 'M'),
    pmd2_chunk_id('V', 'B', 'O', 'G'),
};

fs::path fixture(const char* name) {
    return fs::path(PATRIARCH_TEST_DATA_DIR) / "maps" / "v2_migrated" / name;
}

template <class T>
int code_of(const pat::core::Result<T, pat::core::Error>& r) {
    return r.has_value() ? 0 : r.error().code;
}

Bytes read_bytes(const fs::path& path) {
    auto bytes = pat::core::read_file_bytes(path);
    REQUIRE(bytes.has_value());
    return std::move(bytes).value();
}

PhysicalLayer physical_of(const Bytes& bytes) {
    auto layer = read_physical(bytes);
    REQUIRE_MESSAGE(layer.has_value(), (layer.has_value() ? "" : layer.error().message));
    return std::move(layer.value());
}

/// A hand-made layer: a pattern per type whose sum per cell stays at or below 255.
VegetationLayer pattern(std::uint32_t width, std::uint32_t height, std::uint8_t shift) {
    VegetationLayer v;
    v.shift = shift;
    const std::uint32_t cw = region_raster_extent(width, shift);
    const std::uint32_t ch = region_raster_extent(height, shift);
    for (std::size_t t = 0; t < kVegetationCount; ++t) {
        v.density[t].resize(static_cast<std::size_t>(cw) * ch);
        for (std::size_t i = 0; i < v.density[t].size(); ++i) {
            v.density[t][i] = static_cast<std::uint8_t>((i * (t + 3) + t * 17) % 64);
        }
    }
    return v;
}

Bytes with_vegetation(const Bytes& physical, const VegetationLayer& v, const Pmd2WriterOptions& o = {}) {
    NatureLayer n;
    n.vegetation = v;
    auto out = attach_nature(physical, n, o);
    REQUIRE_MESSAGE(out.has_value(), (out.has_value() ? "" : out.error().message));
    return std::move(out.value());
}

/// Re-writes a container through `edit(writer, chunk)`: the callback adds the chunk (possibly changed)
/// or nothing; vegetation chunks can be replaced by the caller afterwards.
template <class Fn>
Bytes rewrite(const Bytes& bytes, Fn&& edit) {
    Pmd2OpenOptions open;
    open.inspect = true;
    auto reader = Pmd2Reader::open(bytes, open);
    REQUIRE(reader.has_value());
    Pmd2Writer w(reader.value().header().kind, reader.value().header().width, reader.value().header().height);
    w.set_bind_key(reader.value().header().bind_key);
    for (const Pmd2ChunkInfo& c : reader.value().chunks()) {
        edit(w, c, reader.value().stored_bytes(c));
    }
    auto out = w.finish();
    REQUIRE(out.has_value());
    return std::move(out.value());
}

bool is_vegetation(Pmd2ChunkId id) {
    return std::find(kChunks.begin(), kChunks.end(), id) != kChunks.end();
}

/// A small procedural map (floating point at test time is fine: only invariants are checked).
MapData small_map() {
    GenParams p;
    p.width = 192;
    p.height = 96;
    p.seed = 11;
    p.province_count = 12;
    p.threads = 1;
    return generate_map(p);
}

}  // namespace

TEST_CASE("vegetation: attach and read keep every density; the other chunks stay byte for byte") {
    const Bytes base = read_bytes(fixture("physical.pmd"));
    const PhysicalLayer l = physical_of(base);
    for (std::uint8_t shift = 0; shift <= 3; ++shift) {
        CAPTURE(shift);
        const VegetationLayer v = pattern(l.width, l.height, shift);
        const Bytes bytes = with_vegetation(base, v);
        auto back = read_vegetation(bytes, l);
        REQUIRE_MESSAGE(back.has_value(), (back.has_value() ? "" : back.error().message));
        CHECK(back.value() == v);
        auto nature = read_nature(bytes, l);
        REQUIRE(nature.has_value());
        REQUIRE(nature.value().vegetation.has_value());
        CHECK(*nature.value().vegetation == v);
        CHECK(physical_of(bytes) == l);
    }

    Pmd2OpenOptions open;
    open.inspect = true;
    auto before = Pmd2Reader::open(base, open);
    auto after = Pmd2Reader::open(with_vegetation(base, pattern(l.width, l.height, 1)), open);
    REQUIRE(before.has_value());
    REQUIRE(after.has_value());
    CHECK(before.value().header().minor == 0);  // the fixture predates the vegetation chunks
    CHECK(after.value().header().minor == kPmd2KnownMinor);
    CHECK(after.value().header().bind_key == before.value().header().bind_key);
    CHECK(after.value().chunks().size() == before.value().chunks().size() + kVegetationCount);
    for (const Pmd2ChunkInfo& c : before.value().chunks()) {
        const Pmd2ChunkInfo* kept = after.value().find(c.id, c.instance);
        REQUIRE(kept != nullptr);
        CHECK(kept->raw_hash == c.raw_hash);
        CHECK(kept->stored_hash == c.stored_hash);
    }
    for (const Pmd2ChunkId id : kChunks) {
        const Pmd2ChunkInfo* info = after.value().find(id);
        REQUIRE(info != nullptr);
        CHECK(info->version == kVegetationChunkVersion);
        CHECK_FALSE(info->critical());
    }
}

TEST_CASE("vegetation: replacing the layer, threads and codec do not change the content") {
    const Bytes base = read_bytes(fixture("physical.pmd"));
    const PhysicalLayer l = physical_of(base);
    const Bytes first = with_vegetation(base, pattern(l.width, l.height, 0));
    const VegetationLayer second_layer = pattern(l.width, l.height, 2);
    const Bytes second = with_vegetation(first, second_layer);
    CHECK(read_vegetation(second, l).value() == second_layer);

    Pmd2WriterOptions one;
    one.threads = 1;
    Pmd2WriterOptions many;
    many.threads = 4;
    Pmd2WriterOptions raw;
    raw.codec = Pmd2Codec::raw;
    const VegetationLayer v = pattern(l.width, l.height, 1);
    CHECK(with_vegetation(base, v, one) == with_vegetation(base, v, many));
    Pmd2OpenOptions open;
    open.inspect = true;
    const Bytes zstd_bytes = with_vegetation(base, v, one);
    const Bytes raw_bytes = with_vegetation(base, v, raw);
    CHECK(Pmd2Reader::open(zstd_bytes, open).value().header().content_id ==
          Pmd2Reader::open(raw_bytes, open).value().header().content_id);
    CHECK(read_vegetation(raw_bytes, l).value() == v);
}

TEST_CASE("vegetation: load_map puts the densities into MapData; a minor-0 set loads without them") {
    const auto old = load_map(fixture("physical.pmd"));
    REQUIRE_MESSAGE(old.has_value(), (old.has_value() ? "" : old.error().message));
    CHECK(old.value().vegetation.empty());
    CHECK(old.value().vegetation.at(Vegetation::Conifer, 0, 0, old.value().width) == 0);

    const Bytes base = read_bytes(fixture("physical.pmd"));
    const PhysicalLayer l = physical_of(base);
    const VegetationLayer v = pattern(l.width, l.height, 1);
    pat::test::TempDir dir("vegetation_set");
    REQUIRE(
        pat::core::write_file_atomic(dir.path() / kPhysicalFileName, with_vegetation(base, v)).has_value());
    fs::copy_file(fixture("provinces.pmd"), dir.path() / kProvincesFileName);
    for (const char* name : {kPhysicalFileName, kProvincesFileName}) {
        CAPTURE(name);
        const auto map = load_map(dir.path() / name);
        REQUIRE_MESSAGE(map.has_value(), (map.has_value() ? "" : map.error().message));
        CHECK(map.value().vegetation == v);
        MapData expected = old.value();
        expected.vegetation = v;
        CHECK(map.value() == expected);  // nothing else changed: provinces.pmd is still bound
        // Nearest-cell lookup on the base grid.
        const std::uint32_t cw = region_raster_extent(l.width, 1);
        CHECK(map.value().vegetation.at(Vegetation::Farmland, 3, 5, l.width) ==
              v.density[static_cast<std::size_t>(Vegetation::Farmland)][2 * cw + 1]);
    }

    // write_map_set writes the layer of a MigratedMap.
    auto loaded = read_map_file(fs::path(PATRIARCH_TEST_DATA_DIR) / "maps" / "v1_tiny.pmd");
    REQUIRE(loaded.has_value());
    auto migrated = migrate_pmd1(loaded.value());
    REQUIRE(migrated.has_value());
    CHECK(migrated.value().vegetation.empty());  // migrate_pmd1 stays pure
    migrated.value().vegetation = generate_vegetation(loaded.value());
    pat::test::TempDir set("vegetation_migrated");
    REQUIRE(write_map_set(set.path(), migrated.value()).has_value());
    const auto back = load_map(set.path() / kPhysicalFileName);
    REQUIRE(back.has_value());
    MapData expected = loaded.value();
    expected.vegetation = migrated.value().vegetation;
    CHECK(back.value() == expected);
}

TEST_CASE("validate_vegetation: sizes, shift and the sum of a cell") {
    const std::uint32_t w = 37;
    const std::uint32_t h = 21;
    CHECK(validate_vegetation(pattern(w, h, 1), w, h).has_value());
    {
        VegetationLayer v = pattern(w, h, 1);
        v.shift = 4;
        CHECK(code_of(validate_vegetation(v, w, h)) == nature_error::kBadVegetationRaster);
    }
    {
        VegetationLayer v = pattern(w, h, 1);
        v.density[2].pop_back();
        CHECK(code_of(validate_vegetation(v, w, h)) == nature_error::kBadVegetationRaster);
    }
    {
        VegetationLayer v = pattern(w, h, 0);
        CHECK(code_of(validate_vegetation(v, w + 1, h)) == nature_error::kBadVegetationRaster);
    }
    {
        VegetationLayer v = pattern(w, h, 1);
        v.density[0][5] = 200;
        v.density[3][5] = 56;
        v.density[1][5] = 0;
        v.density[2][5] = 0;
        CHECK(code_of(validate_vegetation(v, w, h)) == nature_error::kVegetationOverflow);
        v.density[3][5] = 55;
        CHECK(validate_vegetation(v, w, h).has_value());
    }
    // attach validates against the physical layer it is attached to.
    const Bytes base = read_bytes(fixture("physical.pmd"));
    const PhysicalLayer l = physical_of(base);
    NatureLayer n;
    n.vegetation = pattern(l.width + 4, l.height, 2);
    if (region_raster_extent(l.width + 4, 2) != region_raster_extent(l.width, 2)) {
        CHECK(code_of(attach_nature(base, n)) == nature_error::kBadVegetationRaster);
    }
    n.vegetation = pattern(l.width, l.height, 0);
    n.vegetation->density[1].assign(n.vegetation->density[1].size(), 255);
    CHECK(code_of(attach_nature(base, n)) == nature_error::kVegetationOverflow);
}

TEST_CASE("vegetation reader: corruption corpus, missing chunks, mixed shifts and future versions") {
    const Bytes base = read_bytes(fixture("physical.pmd"));
    const PhysicalLayer l = physical_of(base);
    const Bytes bytes = with_vegetation(base, pattern(l.width, l.height, 1));
    Pmd2OpenOptions open;
    open.inspect = true;
    auto reader = Pmd2Reader::open(bytes, open);
    REQUIRE(reader.has_value());

    // A flipped byte anywhere inside a vegetation chunk (prefix, tile index, tile data) is an error,
    // for both readers, never a silently different layer.
    for (const Pmd2ChunkId id : kChunks) {
        const Pmd2ChunkInfo* info = reader.value().find(id);
        REQUIRE(info != nullptr);
        for (std::uint64_t at = 0; at < info->stored_size;
             at += std::max<std::uint64_t>(1, info->stored_size / 23)) {
            Bytes bad = bytes;
            bad[static_cast<std::size_t>(info->offset + at)] ^= 0xA5;
            CAPTURE(at);
            CHECK_FALSE(read_vegetation(bad, l).has_value());
            CHECK_FALSE(load_map_set(bad, read_bytes(fixture("provinces.pmd"))).has_value());
        }
    }
    // Truncation.
    for (const std::size_t cut : {std::size_t{12}, std::size_t{64}, bytes.size() / 2, bytes.size() - 1}) {
        CHECK_FALSE(read_vegetation(std::span<const std::uint8_t>(bytes.data(), cut), l).has_value());
    }
    // One of the four missing.
    for (const Pmd2ChunkId drop : kChunks) {
        const Bytes partial =
            rewrite(bytes, [&](Pmd2Writer& w, const Pmd2ChunkInfo& c, std::span<const std::uint8_t> s) {
                if (c.id != drop) {
                    REQUIRE(w.add_stored_chunk(c, s).has_value());
                }
            });
        CHECK(code_of(read_vegetation(partial, l)) == nature_error::kMissingChunk);
    }
    // Rasters of different shifts, and a u16 raster.
    const VegetationLayer fine = pattern(l.width, l.height, 0);
    const Bytes mixed =
        rewrite(bytes, [&](Pmd2Writer& w, const Pmd2ChunkInfo& c, std::span<const std::uint8_t> s) {
            if (c.id == kChunks[3]) {
                Pmd2RasterParams p;
                p.shift = 0;
                REQUIRE(w.add_raster({c.id, 1, false, 0}, p, std::span<const std::uint8_t>(fine.density[3]))
                            .has_value());
            } else {
                REQUIRE(w.add_stored_chunk(c, s).has_value());
            }
        });
    CHECK(code_of(read_vegetation(mixed, l)) == nature_error::kBadVegetationRaster);
    const VegetationLayer coarse = pattern(l.width, l.height, 1);
    const std::vector<std::uint16_t> wide(coarse.density[0].begin(), coarse.density[0].end());
    const Bytes u16 =
        rewrite(bytes, [&](Pmd2Writer& w, const Pmd2ChunkInfo& c, std::span<const std::uint8_t> s) {
            if (c.id == kChunks[0]) {
                Pmd2RasterParams p;
                p.shift = 1;
                REQUIRE(
                    w.add_raster({c.id, 1, false, 0}, p, std::span<const std::uint16_t>(wide)).has_value());
            } else {
                REQUIRE(w.add_stored_chunk(c, s).has_value());
            }
        });
    CHECK(code_of(read_vegetation(u16, l)) == nature_error::kBadVegetationRaster);
    // A cell whose densities overflow, written around attach's validation.
    VegetationLayer over = coarse;
    over.density[2].assign(over.density[2].size(), 250);
    const Bytes overflow =
        rewrite(bytes, [&](Pmd2Writer& w, const Pmd2ChunkInfo& c, std::span<const std::uint8_t> s) {
            if (c.id == kChunks[2]) {
                Pmd2RasterParams p;
                p.shift = 1;
                REQUIRE(w.add_raster({c.id, 1, false, 0}, p, std::span<const std::uint8_t>(over.density[2]))
                            .has_value());
            } else {
                REQUIRE(w.add_stored_chunk(c, s).has_value());
            }
        });
    CHECK(code_of(read_vegetation(overflow, l)) == nature_error::kVegetationOverflow);
    // A newer layout of the chunks is skipped like any unknown optional chunk (ADR-0007 2.4).
    const Bytes future = rewrite(bytes, [&](Pmd2Writer& w, Pmd2ChunkInfo c, std::span<const std::uint8_t> s) {
        if (is_vegetation(c.id)) {
            c.version = kVegetationChunkVersion + 1;
        }
        REQUIRE(w.add_stored_chunk(c, s).has_value());
    });
    auto skipped = read_vegetation(future, l);
    REQUIRE(skipped.has_value());
    CHECK(skipped.value().empty());
    // A provinces container is not a physical one.
    CHECK(code_of(read_vegetation(read_bytes(fixture("provinces.pmd")), l)) == nature_error::kWrongKind);
}

TEST_CASE("generate_vegetation: valid, deterministic, independent of threads, follows the materials") {
    const MapData map = small_map();
    VegetationParams p;
    p.seed = 3;
    p.threads = 1;
    const VegetationLayer one = generate_vegetation(map, p);
    p.threads = 4;
    CHECK(generate_vegetation(map, p) == one);
    CHECK(generate_vegetation(map, p) == generate_vegetation(map, p));
    REQUIRE(validate_vegetation(one, map.width, map.height).has_value());
    CHECK(one.shift == 1);

    // Per pixel (shift 0): water and bare materials carry nothing; forest carries trees, plains fields.
    p.shift = 0;
    const VegetationLayer px = generate_vegetation(map, p);
    REQUIRE(validate_vegetation(px, map.width, map.height).has_value());
    std::uint64_t forest_trees = 0;
    std::uint64_t forest_px = 0;
    std::uint64_t plains_fields = 0;
    std::uint64_t plains_px = 0;
    for (std::size_t i = 0; i < map.pixel_count(); ++i) {
        unsigned sum = 0;
        for (const auto& d : px.density) {
            sum += d[i];
        }
        const auto m = static_cast<Material>(map.materials[i]);
        if (!map.is_land(i) || m == Material::Beach || m == Material::Snow) {
            CHECK(sum == 0);
        }
        if (m == Material::Forest) {
            forest_trees += px.density[0][i] + px.density[1][i];
            ++forest_px;
        } else if (m == Material::Plains) {
            plains_fields += px.density[2][i];
            ++plains_px;
        }
    }
    REQUIRE(forest_px > 0);
    REQUIRE(plains_px > 0);
    CHECK(forest_trees / forest_px > 120);  // a forest is mostly trees
    CHECK(plains_fields / plains_px > 30);  // plains are partly ploughed

    // Every shift gives the right raster size; another seed gives other patches.
    for (std::uint8_t shift = 0; shift <= 3; ++shift) {
        p.shift = shift;
        CHECK(validate_vegetation(generate_vegetation(map, p), map.width, map.height).has_value());
    }
    p.shift = 1;
    p.seed = 4;
    CHECK_FALSE(generate_vegetation(map, p) == one);
}

TEST_CASE("vegetation_from_planes: pools land pixels, water counts as zero, overflow is scaled") {
    // 4 x 2 pixels, shift 1: two cells of 2 x 2.
    const std::uint32_t w = 4;
    const std::uint32_t h = 2;
    const std::size_t n = 8;
    std::vector<std::uint8_t> planes(n * kVegetationCount, 0);
    const auto set = [&](Vegetation t, std::size_t i, std::uint8_t v) {
        planes[static_cast<std::size_t>(t) * n + i] = v;
    };
    // Cell 0 (pixels 0, 1, 4, 5): conifer 200 on all, pixel 5 is water.
    for (const std::size_t i : {0U, 1U, 4U, 5U}) {
        set(Vegetation::Conifer, i, 200);
    }
    // Cell 1 (pixels 2, 3, 6, 7): pixel 2 farmland 200 + bog 200 (overflow -> 127 + 127), pixel 3 birch 9.
    set(Vegetation::Farmland, 2, 200);
    set(Vegetation::Bog, 2, 200);
    set(Vegetation::Birch, 3, 9);
    const std::vector<std::uint8_t> land = {1, 1, 1, 1, 1, 0, 1, 1};
    for (const unsigned threads : {1U, 3U}) {
        const VegetationLayer v = vegetation_from_planes(w, h, planes, land, 1, threads);
        REQUIRE(validate_vegetation(v, w, h).has_value());
        CHECK(v.density[0] == std::vector<std::uint8_t>{150, 0});  // (200 * 3 + 0) / 4
        CHECK(v.density[1] == std::vector<std::uint8_t>{0, 2});    // 9 / 4
        CHECK(v.density[2] == std::vector<std::uint8_t>{0, 31});   // 127 / 4
        CHECK(v.density[3] == std::vector<std::uint8_t>{0, 31});
    }
    // An odd size: the edge cells are smaller and divide by their own pixel count.
    const std::vector<std::uint8_t> one_land(3, 1);
    std::vector<std::uint8_t> three(3 * kVegetationCount, 0);
    three[0] = 90;
    three[1] = 90;
    three[2] = 30;
    const VegetationLayer edge = vegetation_from_planes(3, 1, three, one_land, 1, 1);
    CHECK(edge.density[0] == std::vector<std::uint8_t>{90, 30});
}
