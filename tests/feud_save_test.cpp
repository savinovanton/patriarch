// E7-T26: save, migration and hash of the feud table (docs/dev/house-relations-model.md section 16): section
// 8 `feud_pairs`, hash part 38, schema 15, the schema-14 fixture, damaged files and a load that continues
// like the original run.

#include "pat/core/bytes.hpp"
#include "pat/core/fixed.hpp"
#include "pat/sim/feud.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <set>
#include <span>
#include <utility>
#include <vector>

#include "state_sections_fixture.hpp"
#include "test_bytes.hpp"
#include "world_fixture.hpp"

using namespace pat::sim;
using pat::core::Fixed32;
using pat::core::StringId;
using pat::test::edit_sections;
using pat::test::expect_rejected;
using pat::test::load_state;
using pat::test::section;
using pat::test::Sections;
using pat::test::sections_of;
using pat::test::state_bytes;

namespace {

constexpr std::uint16_t kFeudSection = 8;
constexpr std::size_t kFeudPart = 38;
constexpr std::size_t kRowBytes = 24;

Date today() {
    return Date::from_ymd(1703, 9, 3);
}

struct Fixture {
    World world{today(), 755};
    std::array<CharacterId, 5> members{};  // house 0
    CharacterId outsider;                  // house 1
    CharacterId dead;                      // house 0, archived
};

CharacterId person(World& world, std::uint32_t house) {
    CharacterInit init;
    init.dynasty = DynastyId(house);
    init.sex = Sex::Male;
    init.birth_date = Date::from_ymd(1675, 2, 2);
    const CharacterId id = world.create_character(init);
    REQUIRE(id.valid());
    return id;
}

Fixture make_plain_world() {
    Fixture f;
    World& w = f.world;
    REQUIRE(w.enable_dynasty_mode());
    for (std::uint32_t i = 0; i < 2; ++i) {
        REQUIRE(w.create_dynasty(StringId(100 + i)) == DynastyId(i));
        REQUIRE(w.create_province(StringId(200 + i), DynastyId(i), Fixed32::from_int(100)) == ProvinceId(i));
    }
    for (auto& member : f.members) {
        member = person(w, 0);
    }
    f.outsider = person(w, 1);
    f.dead = person(w, 0);
    REQUIRE(w.die(f.dead, CauseOfDeath::Illness));
    return f;
}

/// Four rows of every kind: a feud with a peak, a truce alone, a cooldown with a cooling level and a dirty
/// mark alone (rows 0..3 of the section, in this order).
Fixture make_feud_world() {
    Fixture f = make_plain_world();
    World& w = f.world;
    const auto& m = f.members;
    REQUIRE(w.set_feud_level(m[0], m[1], FeudLevel::Feud, today() - 40));
    REQUIRE(w.set_feud_level(m[1], m[0], FeudLevel::Rivalry, today() - 10));
    REQUIRE(w.begin_truce(m[1], m[2], today() + 730));
    REQUIRE(w.set_feud_level(m[3], m[2], FeudLevel::Cooling, today()));
    REQUIRE(w.set_mediation_ready(m[2], m[3], today() + 180));
    REQUIRE(w.mark_feud_dirty(m[4], m[3]));
    REQUIRE(w.feud_rows().size() == 4);
    pat::test::require_valid(w);
    return f;
}

bool has_section(const std::vector<std::uint8_t>& bytes, std::uint16_t id) {
    const auto rows = sections_of(bytes).rows;
    return std::ranges::any_of(rows, [id](const pat::test::Section& row) { return row.id == id; });
}

std::set<std::size_t> changed_parts(const WorldHash& before, const WorldHash& after) {
    std::set<std::size_t> parts;
    for (std::size_t i = 0; i < kExtPartCount; ++i) {
        if (before.ext[i] != after.ext[i]) {
            parts.insert(i);
        }
    }
    return parts;
}

std::vector<FeudRow> rows_of(const World& world) {
    return {world.feud_rows().begin(), world.feud_rows().end()};
}

/// Offset of field `at` of row `row` inside the body of section 8.
std::size_t field(std::size_t row, std::size_t at) {
    return 4 + row * kRowBytes + at;
}

}  // namespace

TEST_CASE("feud save: a world without feuds writes nothing and hashes as before") {
    const Fixture f = make_plain_world();
    const auto bytes = state_bytes(f.world);
    CHECK_FALSE(has_section(bytes, kFeudSection));
    const WorldHash hash = f.world.compute_hash();
    CHECK(hash.ext[kFeudPart] == 0);
    // The file of the previous schema is the same bytes with the older schema word.
    auto older = bytes;
    pat::test::store_le<std::uint32_t>(older, 0, 14);
    auto loaded = load_state(older);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().compute_hash() == hash);
    CHECK(loaded.value().feud_rows().empty());
    CHECK(state_bytes(loaded.value()) == bytes);  // saved again: the current schema, nothing else changes
    CHECK(World::kStateSchema == 15);
}

TEST_CASE("feud save: a non-empty table round-trips with its hash, also through the container") {
    const Fixture f = make_feud_world();
    const auto bytes = state_bytes(f.world);
    REQUIRE(has_section(bytes, kFeudSection));
    CHECK(sections_of(bytes).rows.size() > 0);
    {
        auto copy = sections_of(bytes);
        const auto& body = section(copy, kFeudSection).body;
        CHECK(body.size() == 4 + 4 * kRowBytes);
    }
    auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    CHECK(rows_of(loaded.value()) == rows_of(f.world));
    CHECK(loaded.value().compute_hash() == f.world.compute_hash());
    CHECK(loaded.value().compute_hash().ext[kFeudPart] != 0);
    CHECK(state_bytes(loaded.value()) == bytes);
    pat::test::require_valid(loaded.value());

    const auto file = serialize_save(f.world);
    auto from_file = deserialize_save(file);
    REQUIRE(from_file.has_value());
    CHECK(from_file.value().summary.state_schema == World::kStateSchema);
    CHECK(rows_of(from_file.value().world) == rows_of(f.world));
    CHECK(serialize_save(from_file.value().world) == file);

    // The flag of a formal reconciliation (set by E7-T31) is kept as it is.
    const auto reconciled = edit_sections(
        bytes, [](Sections& s) { section(s, kFeudSection).body.at(field(0, 11)) = kFeudFlagReconciled; });
    auto with_flag = load_state(reconciled);
    REQUIRE(with_flag.has_value());
    CHECK(with_flag.value().feud_rows().front().flags == kFeudFlagReconciled);
    CHECK(state_bytes(with_flag.value()) == reconciled);
    CHECK_FALSE(with_flag.value().compute_hash().ext[kFeudPart] == f.world.compute_hash().ext[kFeudPart]);
}

TEST_CASE("feud hash: every writer moves part 38 and the total only") {
    Fixture f = make_plain_world();
    World& w = f.world;
    const auto& m = f.members;
    const auto step = [&](const std::function<void()>& change) {
        const WorldHash before = w.compute_hash();
        change();
        const WorldHash after = w.compute_hash();
        CHECK(changed_parts(before, after) == std::set<std::size_t>{kFeudPart});
        CHECK_FALSE(after.total == before.total);
        pat::test::require_valid(w);
    };
    const WorldHash empty = w.compute_hash();
    step([&] { REQUIRE(w.set_feud_level(m[0], m[1], FeudLevel::Cooling, today())); });
    step([&] { REQUIRE(w.set_feud_level(m[1], m[0], FeudLevel::Feud, today())); });
    step([&] { REQUIRE(w.begin_truce(m[0], m[1], today() + 30)); });
    step([&] { REQUIRE(w.set_mediation_ready(m[0], m[1], today() + 60)); });
    step([&] { REQUIRE(w.mark_feud_dirty(m[2], m[3])); });
    step([&] { REQUIRE(w.clear_feud_dirty(m[2], m[3])); });
    // Back to no rows: the hash of the world without feuds again.
    REQUIRE(w.set_feud_level(m[0], m[1], FeudLevel::None, today()));
    REQUIRE(w.set_feud_level(m[1], m[0], FeudLevel::None, today()));
    REQUIRE(w.begin_truce(m[0], m[1], kNoDate));
    REQUIRE(w.set_mediation_ready(m[0], m[1], kNoDate));
    CHECK(w.feud_rows().empty());
    CHECK(w.compute_hash() == empty);
}

TEST_CASE("feud save: the schema-14 fixture still loads with the same hash and no feuds") {
    const auto path = std::filesystem::path(PATRIARCH_TEST_DATA_DIR) / "saves" / "dynasty_v14_feud.psv";
    const auto file = read_file(path);
    REQUIRE(file.has_value());
    auto loaded = deserialize_save(file.value());
    REQUIRE(loaded.has_value());
    const World& world = loaded.value().world;
    CHECK(loaded.value().summary.state_schema == 14);
    const WorldHash hash = world.compute_hash();
    // main 85f03d3, schema 14 (generate_dynasty_v14_feud.md)
    CHECK(hash.total == 4452210524981928273ULL);
    CHECK(hash.characters == 7620290115254132284ULL);
    CHECK(hash.ext[6] == 1656549677514613339ULL);    // the opinions of schema 14 are kept
    CHECK(hash.ext[24] == 3363412621409842453ULL);   // the event flag
    CHECK(hash.ext[33] == 16940145528938606669ULL);  // the court office
    CHECK(hash.ext[40] == 6066346649767002513ULL);   // the influence
    CHECK(hash.ext[kFeudPart] == 0);
    CHECK(world.feud_rows().empty());
    CHECK(world.get_opinion(CharacterId(0), CharacterId(1)) == Fixed32::from_int(-45));
    pat::test::require_valid(world);
    // Saved again it is a file of the current schema with the same state; its round-trip is byte-stable.
    const auto saved = serialize_save(world);
    const auto again = deserialize_save(saved);
    REQUIRE(again.has_value());
    CHECK(again.value().summary.state_schema == World::kStateSchema);
    CHECK(again.value().world.compute_hash() == hash);
    CHECK(serialize_save(again.value().world) == saved);
}

TEST_CASE("feud save: a file of the previous schema cannot hold the feud section") {
    const auto bytes = state_bytes(make_feud_world().world);
    auto older = bytes;
    pat::test::store_le<std::uint32_t>(older, 0, 14);
    expect_rejected(older);
    auto newer = bytes;
    pat::test::store_le<std::uint32_t>(newer, 0, World::kStateSchema + 1);
    expect_rejected(newer);
}

TEST_CASE("feud section: version, length, count and row order are checked before use") {
    const auto bytes = state_bytes(make_feud_world().world);
    expect_rejected(edit_sections(bytes, [](Sections& s) { section(s, kFeudSection).version = 2; }));
    for (int cut = 0; cut < 3; ++cut) {
        expect_rejected(edit_sections(bytes, [&](Sections& s) {
            auto& body = section(s, kFeudSection).body;
            body.resize(cut == 0 ? 0 : cut == 1 ? body.size() / 2 : body.size() - 1);
        }));
    }
    expect_rejected(edit_sections(bytes, [](Sections& s) { section(s, kFeudSection).body.push_back(0); }));
    for (const std::uint32_t count : {std::uint32_t{5},
                                      static_cast<std::uint32_t>(kMaxFeudRows + 1),
                                      std::numeric_limits<std::uint32_t>::max()}) {
        CAPTURE(count);
        expect_rejected(edit_sections(bytes, [&](Sections& s) {
            pat::test::store_le<std::uint32_t>(section(s, kFeudSection).body, 0, count);
        }));
    }
    // A row repeated at the front, and rows swapped, break the strict order.
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kFeudSection).body;
        const std::vector<std::uint8_t> first(body.begin() + 4, body.begin() + 4 + kRowBytes);
        body.insert(body.begin() + 4, first.begin(), first.end());
        pat::test::store_le<std::uint32_t>(body, 0, 5);
    }));
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kFeudSection).body;
        std::swap_ranges(body.begin() + 4, body.begin() + 4 + kRowBytes, body.begin() + 4 + kRowBytes);
    }));
    // The section twice.
    expect_rejected(edit_sections(bytes, [](Sections& s) { s.rows.push_back(section(s, kFeudSection)); }));
}

TEST_CASE(
    "feud section: pairs, levels, flags, empty rows, sides and dates a file may not carry are refused") {
    const Fixture f = make_feud_world();
    const auto bytes = state_bytes(f.world);
    const auto u32_at = [](std::size_t at, std::uint32_t value) {
        return [=](Sections& s) {
            pat::test::store_le<std::uint32_t>(section(s, kFeudSection).body, at, value);
        };
    };
    const auto i32_at = [](std::size_t at, std::int32_t value) {
        return
            [=](Sections& s) { pat::test::store_le<std::int32_t>(section(s, kFeudSection).body, at, value); };
    };
    const auto u8_at = [](std::size_t at, std::uint8_t value) {
        return [=](Sections& s) { section(s, kFeudSection).body.at(at) = value; };
    };
    const Date beyond = anniversary_in_year(today(), today().year() + 5) + 1;
    const std::vector<std::function<void(Sections&)>> damage{
        // R-1: lo equal to hi, lo above hi, an invalid lo
        u32_at(field(0, 0), f.members[1].value()),
        u32_at(field(0, 4), f.members[0].value()),
        u32_at(field(0, 0), std::numeric_limits<std::uint32_t>::max()),
        // R-2: unknown levels and peak, a peak below the effective level; unknown flags
        u8_at(field(0, 8), 4),
        u8_at(field(0, 9), 4),
        u8_at(field(0, 10), 4),
        u8_at(field(0, 10), 2),
        u8_at(field(0, 11), 0x04),
        // R-4: the dirty-only row without its mark, the truce-only row without its truce
        u8_at(field(3, 11), 0),
        i32_at(field(1, 16), kNoDate.days()),
        // R-3: a dead side, a side of another house, an unknown character
        u32_at(field(0, 4), f.dead.value()),
        u32_at(field(0, 4), f.outsider.value()),
        u32_at(field(0, 4), 999),
        // R-5: a truce before 1700, a cooldown more than five years ahead, a `since` in the future
        i32_at(field(1, 16), Date::from_ymd(1699, 12, 31).days()),
        i32_at(field(2, 20), beyond.days()),
        i32_at(field(0, 12), (today() + 1).days()),
    };
    for (std::size_t i = 0; i < damage.size(); ++i) {
        CAPTURE(i);
        expect_rejected(edit_sections(bytes, damage[i]));
    }
    // The controls: the boundaries themselves are accepted.
    const std::vector<std::function<void(Sections&)>> fine{
        i32_at(field(1, 16), Date::from_ymd(1700, 1, 1).days()),
        i32_at(field(2, 20), (beyond - 1).days()),
        i32_at(field(0, 12), today().days()),
    };
    for (std::size_t i = 0; i < fine.size(); ++i) {
        CAPTURE(i);
        CHECK(load_state(edit_sections(bytes, fine[i])).has_value());
    }
}

TEST_CASE("feud section: no prefix and no flipped byte of the section crashes the loader") {
    const auto bytes = state_bytes(make_feud_world().world);
    for (std::size_t length = 0; length < bytes.size(); ++length) {
        CHECK_FALSE(load_state(std::span<const std::uint8_t>(bytes).first(length)).has_value());
    }
    const auto body_size = [&] {
        auto copy = sections_of(bytes);
        return section(copy, kFeudSection).body.size();
    }();
    std::size_t checked = 0;
    for (std::size_t at = 0; at < body_size; ++at) {
        for (const std::uint8_t mask : {std::uint8_t{0x01}, std::uint8_t{0x80}, std::uint8_t{0xFF}}) {
            const auto damaged =
                edit_sections(bytes, [&](Sections& s) { section(s, kFeudSection).body[at] ^= mask; });
            auto result = load_state(damaged);
            if (result.has_value()) {
                CHECK(result.value().check_invariants().empty());  // accepted only if still a valid world
            }
            ++checked;
        }
    }
    CHECK(checked == 3 * body_size);
}

TEST_CASE("feud save: a load in the middle of a truce and a cooldown continues like the original") {
    const Fixture f = make_feud_world();
    const std::vector<Command> none;
    Simulation continuous(f.world);
    continuous.restore_state(f.world, none);
    auto loaded = deserialize_save(serialize_save(f.world, none));
    REQUIRE(loaded.has_value());
    Simulation resumed(std::move(loaded.value().world));
    resumed.restore_state(resumed.world(), loaded.value().pending_internal);
    for (int day = 0; day < 40; ++day) {
        (void)continuous.tick();
        (void)resumed.tick();
        REQUIRE(continuous.world().compute_hash() == resumed.world().compute_hash());
    }
    CHECK(state_bytes(continuous.world()) == state_bytes(resumed.world()));
    CHECK(rows_of(resumed.world()) == rows_of(continuous.world()));
    pat::test::require_valid(resumed.world());
}
