#include "pat/sim/religion/tables.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "save_fixtures/religion.hpp"
#include "state_sections_fixture.hpp"
#include "test_bytes.hpp"
#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::test::religion_fixture;
namespace rel = pat::sim::religion;
using pat::core::Fixed32;
using pat::core::StringId;
using pat::test::edit_sections;
using pat::test::expect_rejected;
using pat::test::load_state;
using pat::test::section;
using pat::test::Sections;
using pat::test::sections_of;
using pat::test::state_bytes;
using pat::test::store_le;

namespace {

constexpr std::uint16_t kMetaSection = 120;
constexpr std::uint16_t kDynastySection = 121;
constexpr std::uint16_t kProvinceSection = 122;
constexpr std::uint16_t kLogSection = 123;
constexpr std::array kReligionSections{kMetaSection, kDynastySection, kProvinceSection, kLogSection};

constexpr auto kReligionPart = static_cast<std::size_t>(ExtPart::Religion);
static_assert(kReligionPart == 63);

// Byte offsets within section bodies, including the row count in table sections.
constexpr std::size_t kChurchHeadFormAt = 21;
constexpr std::size_t kFirstRowAt = 4;
constexpr std::size_t kFirstStanceAt = kFirstRowAt + 5;
constexpr std::size_t kFirstLogKindAt = kFirstRowAt + 8;
constexpr std::size_t kFirstLogValueAt = kFirstLogKindAt + 5;

bool is_religion_section(const pat::test::Section& row) {
    return std::ranges::find(kReligionSections, row.id) != kReligionSections.end();
}

void check_round_trip(const World& before, const World& after) {
    CHECK(after.religion() == before.religion());
    CHECK(after.compute_hash() == before.compute_hash());
    CHECK(state_bytes(after) == state_bytes(before));
    pat::test::require_valid(after);
}

void check_religion_hash_change(const WorldHash& before, WorldHash after) {
    CHECK(after.ext[kReligionPart] != before.ext[kReligionPart]);
    CHECK(after.total != before.total);
    after.ext[kReligionPart] = before.ext[kReligionPart];
    after.total = before.total;
    CHECK(after == before);
}

std::size_t religion_size(const World& world) {
    std::size_t size = 0;
    for (const auto& row : sections_of(state_bytes(world)).rows) {
        if (is_religion_section(row)) {
            size += 8 + row.body.size();  // id, version and length, followed by the body
        }
    }
    return size;
}

}  // namespace

TEST_CASE("religion save: disabled worlds omit religion and schema 21 loads disabled") {
    const auto world = plain_world(4, 20);
    const auto bytes = state_bytes(world);
    CHECK_FALSE(std::ranges::any_of(sections_of(bytes).rows, is_religion_section));
    CHECK(world.compute_hash().ext[kReligionPart] == 0);

    // Schema 21 has the same layout for a world without religion sections.
    REQUIRE(World::kStateSchema >= 22);
    auto previous = bytes;
    store_le<std::uint32_t>(previous, 0, 21);
    auto loaded = load_state(previous);
    REQUIRE(loaded.has_value());
    CHECK_FALSE(loaded.value().religion_enabled());
    CHECK(loaded.value().religion() == rel::State{});
    CHECK(loaded.value().religion_transitions().empty());
    check_round_trip(world, loaded.value());
}

TEST_CASE("religion save: a world with sparse defaults writes only the metadata section") {
    auto world = plain_world(4, 20);
    REQUIRE(world.enable_religion(rel::ReligionRules::defaults(), 2));
    const auto bytes = state_bytes(world);
    auto sections = sections_of(bytes);
    CHECK(std::ranges::count_if(sections.rows, is_religion_section) == 1);
    CHECK(section(sections, kMetaSection).version == 1);
    CHECK(world.compute_hash().ext[kReligionPart] != 0);

    auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().religion_enabled());
    CHECK(loaded.value().province_faith(ProvinceId(0)).faith[0] == 2);
    CHECK(loaded.value().dynasty_faith(DynastyId(0)) == world.dynasty_faith(DynastyId(0)));
    CHECK(loaded.value().religion_transitions().empty());
    check_round_trip(world, loaded.value());
}

TEST_CASE("religion save: every table round-trips midway through a six-month transition") {
    const auto world = populated_world();
    const auto bytes = state_bytes(world);
    auto sections = sections_of(bytes);
    for (const auto id : kReligionSections) {
        CAPTURE(id);
        CHECK(section(sections, id).version == 1);
    }
    CHECK(world.compute_hash().ext[kReligionPart] != 0);

    const auto raw = load_state(bytes);
    REQUIRE(raw.has_value());
    check_round_trip(world, raw.value());

    const auto container = deserialize_save(serialize_save(world));
    REQUIRE(container.has_value());
    CHECK(container.value().summary.state_schema == World::kStateSchema);
    check_round_trip(world, container.value().world);
}

TEST_CASE("religion save: transition index is rebuilt in due-date and house order") {
    const auto world = populated_world();
    auto loaded = load_state(state_bytes(world));
    REQUIRE(loaded.has_value());
    auto& restored = loaded.value();

    const std::array initial{std::pair{kEarlierDue, DynastyId(2)},
                             std::pair{kTransitionDue, DynastyId(0)},
                             std::pair{kTransitionDue, DynastyId(1)}};
    CHECK(std::ranges::equal(world.religion_transitions(), initial));
    CHECK(std::ranges::equal(restored.religion_transitions(), initial));

    auto row = restored.dynasty_faith(DynastyId(1));
    row.pending_due = kEarlierDue;
    REQUIRE(restored.set_dynasty_faith(row));
    const std::array updated{std::pair{kEarlierDue, DynastyId(1)},
                             std::pair{kEarlierDue, DynastyId(2)},
                             std::pair{kTransitionDue, DynastyId(0)}};
    CHECK(std::ranges::equal(restored.religion_transitions(), updated));

    REQUIRE(restored.erase_dynasty_faith(DynastyId(2)));
    row.pending_target = 0;
    row.pending_since = kNoDate;
    row.pending_due = kNoDate;
    REQUIRE(restored.set_dynasty_faith(row));
    const std::array remaining{std::pair{kTransitionDue, DynastyId(0)}};
    CHECK(std::ranges::equal(restored.religion_transitions(), remaining));
    pat::test::require_valid(restored);
}

TEST_CASE("religion hash: changes to each persisted section affect the religion part and total") {
    const auto world = populated_world();
    const auto before = world.compute_hash();

    SUBCASE("metadata and Church state") {
        auto changed = world;
        auto meta = changed.religion().meta;
        ++meta.vetoes;
        REQUIRE(changed.set_religion_meta(meta));
        check_religion_hash_change(before, changed.compute_hash());
        const auto with_meta = changed.compute_hash();
        auto church = changed.religion().church;
        ++church.council_support_x100;
        REQUIRE(changed.set_church_state(church));
        check_religion_hash_change(with_meta, changed.compute_hash());
    }
    SUBCASE("dynasty faith") {
        auto changed = world;
        auto row = changed.dynasty_faith(DynastyId(0));
        row.donate_ready += 1;
        REQUIRE(changed.set_dynasty_faith(row));
        check_religion_hash_change(before, changed.compute_hash());
    }
    SUBCASE("province faith") {
        auto changed = world;
        auto row = changed.province_faith(ProvinceId(0));
        ++row.carry[0];
        REQUIRE(changed.set_province_faith(row));
        check_religion_hash_change(before, changed.compute_hash());
    }
    SUBCASE("log entry") {
        // Keep the log sequence and metadata identical while editing the amount of an existing entry.
        const auto edited = edit_sections(state_bytes(world), [](Sections& sections) {
            store_le<std::uint32_t>(section(sections, kLogSection).body, kFirstLogValueAt, 2400);
        });
        auto changed = load_state(edited);
        REQUIRE(changed.has_value());
        const auto& religion = changed.value().religion();
        CHECK(religion.meta == world.religion().meta);
        REQUIRE_FALSE(religion.log.empty());
        CHECK(religion.log.front().a == 2400);
        check_religion_hash_change(before, changed.value().compute_hash());
    }
}

TEST_CASE("religion save: installed rules must match summary key 27") {
    auto world = plain_world(4, 20);
    CHECK(summary_from_world(world).religion_hash == 0);
    auto rules = rel::ReligionRules::defaults();
    rules.favor_baseline_support = 62;
    REQUIRE(world.enable_religion(rules, 2));
    const auto bytes = serialize_save(world);
    const auto info = read_save_summary(bytes, bytes.size());
    REQUIRE(info.has_value());
    REQUIRE(info.value().summary.has_value());
    CHECK(info.value().summary->religion_hash == rules.hash());

    CHECK_FALSE(deserialize_save(bytes).has_value());
    auto restored = deserialize_save(bytes, &rules);
    REQUIRE(restored.has_value());
    CHECK(restored.value().world.dynasty_faith(DynastyId(0)).favor_x100 == 6200);
    CHECK(restored.value().world.province_faith(ProvinceId(0)).faith[0] == 2);
    check_round_trip(world, restored.value().world);

    auto wrong = summary_from_world(world);
    wrong.religion_hash = 0;
    CHECK_FALSE(deserialize_save(serialize_save(world, {}, wrong), &rules).has_value());
    wrong.religion_hash = rel::ReligionRules::defaults().hash();
    CHECK_FALSE(deserialize_save(serialize_save(world, {}, wrong), &rules).has_value());
}

TEST_CASE("religion save: damaged religion sections are rejected") {
    const auto bytes = state_bytes(populated_world());
    // The shared corpus covers malformed lengths, counts and section versions.
    auto old = bytes;
    store_le<std::uint32_t>(old, 0, 21);
    expect_rejected(old);

    // Even a continuous suffix with the right last sequence must contain the entire retained ring.
    expect_rejected(edit_sections(bytes, [](Sections& sections) {
        auto& body = section(sections, kLogSection).body;
        const auto count = pat::test::load_le<std::uint32_t>(body, 0);
        REQUIRE(count == rel::kMaxLogEntries);
        const auto width = (body.size() - kFirstRowAt) / count;
        body.erase(body.begin() + kFirstRowAt,
                   body.begin() + kFirstRowAt + static_cast<std::ptrdiff_t>(width));
        store_le<std::uint32_t>(body, 0, count - 1);
    }));

    struct InvalidField {
        std::uint16_t id;
        std::size_t offset;
    };
    constexpr std::array invalid_fields{
        InvalidField{kMetaSection, 0},                      // enabled flag
        InvalidField{kMetaSection, 1},                      // official faith
        InvalidField{kMetaSection, kChurchHeadFormAt - 1},  // default faith
        InvalidField{kMetaSection, kChurchHeadFormAt},      // Church head form
        InvalidField{kDynastySection, kFirstStanceAt},      // house stance
        InvalidField{kDynastySection, kFirstRowAt},         // dynasty id
        InvalidField{kProvinceSection, kFirstRowAt},        // province id
        InvalidField{kLogSection, kFirstLogKindAt},         // log kind
    };
    for (const auto [id, offset] : invalid_fields) {
        CAPTURE(id);
        CAPTURE(offset);
        expect_rejected(edit_sections(bytes, [=](Sections& sections) {
            store_le<std::uint8_t>(section(sections, id).body, offset, 0xFF);
        }));
    }

    expect_rejected(edit_sections(bytes, [](Sections& sections) {
        std::erase_if(sections.rows, [](const auto& row) { return row.id == kMetaSection; });
    }));
}

TEST_CASE("religion save: the populated sections fit the small and large world budgets") {
    CHECK(religion_size(populated_world(4, 20)) <= 10 * 1024);
    CHECK(religion_size(populated_world(100, 400)) <= 100 * 1024);
}
