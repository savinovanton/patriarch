#include "pat/core/bytes.hpp"
#include "pat/sim/economy/ledger.hpp"
#include "pat/sim/family/tables.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <span>
#include <utility>
#include <vector>

#include "save_fixtures/family.hpp"
#include "state_sections_fixture.hpp"
#include "test_bytes.hpp"
#include "world_fixture.hpp"

using namespace pat::sim;
using pat::core::ByteReader;
using pat::core::ByteWriter;
using pat::core::StringId;

namespace {

using pat::test::family_fixture::fixture_date;
using pat::test::family_fixture::make_family_save_world;
using pat::test::family_fixture::person;
using pat::test::family_fixture::proposal;

std::filesystem::path fixture_path(const char* name) {
    return std::filesystem::path(PATRIARCH_TEST_DATA_DIR) / "saves" / name;
}

using pat::test::require_valid;

using pat::test::edit_sections;
using pat::test::expect_rejected;
using pat::test::load_state;
using pat::test::Section;
using pat::test::section;
using pat::test::Sections;
using pat::test::sections_of;
using pat::test::state_bytes;

family::State& family_state(World& world) {
    return const_cast<family::State&>(world.family());
}

}  // namespace

TEST_CASE("family save: every table and archived reference round-trips in the current schema") {
    const World world = make_family_save_world();
    const auto bytes = serialize_save(world);
    auto loaded = deserialize_save(bytes);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().summary.state_schema == World::kStateSchema);
    CHECK(loaded.value().world.family() == world.family());
    CHECK(loaded.value().world.economy() == world.economy());
    CHECK(loaded.value().world.compute_hash() == world.compute_hash());
    require_valid(loaded.value().world);
    CHECK(serialize_save(loaded.value().world) == bytes);
    CHECK(state_bytes(loaded.value().world) == state_bytes(world));
    const auto& restored = loaded.value().world;
    const auto& negotiation = restored.family().negotiations.front();
    const auto& betrothal = restored.family().betrothals.front();
    const auto& marriage = restored.family().marriages.front();
    CHECK(restored.engagement_of(negotiation.groom) == 1);
    CHECK(restored.engagement_of(betrothal.bride) == 2);
    REQUIRE(restored.family_marriage_of(marriage.groom) != nullptr);
    CHECK(restored.family_marriage_of(marriage.groom)->id == marriage.id);
    const auto& dispute = restored.family().disputes.front();
    CHECK(restored.is_archived(dispute.claimants[0].character));
    CHECK(restored.family_caretaker(dispute.dynasty) == dispute.claimants[1].character);
}

TEST_CASE("family save: committed schema-12 fixture still loads (E8-T03, the schema moved on in E11-T03)") {
    const World expected = make_family_save_world();
    const auto file = read_file(fixture_path("dynasty_v12_e8.psv"));
    REQUIRE(file.has_value());
    auto loaded = deserialize_save(file.value());
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().summary.state_schema == 12);
    CHECK(loaded.value().world.family() == expected.family());
    CHECK(loaded.value().world.compute_hash() == expected.compute_hash());
    CHECK(state_bytes(loaded.value().world) == state_bytes(expected));
    // Saved again it is a file of the current schema (the committed bytes are a fixture, not rewritten).
    const auto again = deserialize_save(serialize_save(loaded.value().world));
    REQUIRE(again.has_value());
    CHECK(again.value().summary.state_schema == World::kStateSchema);
    CHECK(again.value().world.compute_hash() == expected.compute_hash());
    require_valid(loaded.value().world);
}

TEST_CASE("family save: schema-11 economy fixture keeps its original full world hash") {
    const auto file = read_file(fixture_path("dynasty_v11_e8_economy.psv"));
    REQUIRE(file.has_value());
    REQUIRE(file.value().size() == 726);
    auto loaded = deserialize_save(file.value());
    REQUIRE(loaded.has_value());
    const World& world = loaded.value().world;
    WorldHash expected{};
    expected.total = 15479572076255755579ULL;
    expected.calendar = 14369850264643241161ULL;
    expected.rng = 4172692673313245204ULL;
    expected.dynasties = 12330653458028426818ULL;
    expected.provinces = 17062011115320500544ULL;
    expected.characters = 12579569978138345613ULL;
    expected.ext[0] = 12478008331234465636ULL;
    expected.ext[1] = 6662615029219399614ULL;
    expected.ext[5] = 2318443219762437030ULL;
    expected.ext[16] = 12620759142815849368ULL;
    CHECK(world.compute_hash() == expected);
    CHECK(world.family() == family::State{});
    CHECK(world.today() == Date::from_ymd(1703, 2, 1));
    CHECK(world.treasury(economy::AccountRef::of(DynastyId(0))) == 152'124);
    CHECK(world.treasury(economy::AccountRef::crown()) == 1'958'210);
    CHECK(world.economy().meta.closed_months == 1);
    REQUIRE(world.economy().loans.size() == 1);
    CHECK(world.economy().loans.loan_id[0] == 0);
    CHECK(world.economy().loans.principal[0] == 45'000);
    const auto borrower = world.resolve_account(economy::AccountRef::of(DynastyId(0)));
    REQUIRE(borrower.has_value());
    const auto tax = economy::ledger_index(economy::LedgerCode::TaxPeasants);
    const auto loan = economy::ledger_index(economy::LedgerCode::LoanTaken);
    REQUIRE(tax.has_value());
    REQUIRE(loan.has_value());
    CHECK(world.economy().accounts.ring_lines(*borrower, 0)[*tax] == 12'345);
    CHECK(world.economy().accounts.ring_lines(*borrower, 0)[*loan] == 50'000);
    const auto current = serialize_save(world, loaded.value().pending_internal);
    auto again = deserialize_save(current);
    REQUIRE(again.has_value());
    CHECK(again.value().world.compute_hash() == expected);
    CHECK(again.value().world.economy() == world.economy());
    CHECK(serialize_save(again.value().world, again.value().pending_internal) == current);
    require_valid(again.value().world);
}

TEST_CASE("family save: advanced counters survive after negotiations and betrothals are closed") {
    World world = make_family_save_world();
    const auto negotiations = world.family().negotiations;
    const auto betrothals = world.family().betrothals;
    for (const auto& row : negotiations) {
        REQUIRE(world.close_family_negotiation(row.id));
    }
    for (const auto& row : betrothals) {
        REQUIRE(world.close_family_betrothal(row.id));
    }
    const auto before = world.family();
    auto loaded = deserialize_save(serialize_save(world));
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().world.family() == before);
    CHECK(loaded.value().world.compute_hash() == world.compute_hash());
    REQUIRE(loaded.value().world.create_family_negotiation(proposal(loaded.value().world)).has_value());
    CHECK(loaded.value().world.family().negotiations.front().id == before.next_negotiation_id);
    CHECK(loaded.value().world.family().next_negotiation_id == before.next_negotiation_id + 1);

    World counters_only(fixture_date(), 298);
    REQUIRE(counters_only.enable_dynasty_mode());
    auto& state = family_state(counters_only);
    state.next_negotiation_id = 7;
    state.next_betrothal_id = 8;
    state.next_marriage_id = 9;
    state.next_outcome_seq = std::numeric_limits<std::uint32_t>::max();
    require_valid(counters_only);
    auto copy = deserialize_save(serialize_save(counters_only));
    REQUIRE(copy.has_value());
    CHECK(copy.value().world.family() == counters_only.family());
    CHECK(copy.value().world.compute_hash() == counters_only.compute_hash());
    CHECK(copy.value().world.compute_hash().ext[8] != 0);
}

TEST_CASE("family save: defaults are absent while a lone cursor persists in its own part") {
    World world(fixture_date(), 298);
    REQUIRE(world.enable_dynasty_mode());
    const auto empty = sections_of(state_bytes(world));
    CHECK(std::none_of(empty.rows.begin(), empty.rows.end(), [](const Section& row) {
        return row.id >= 16 && row.id <= 23;
    }));
    for (std::size_t part = 8; part <= 14; ++part) {
        CHECK(world.compute_hash().ext[part] == 0);
    }
    const auto house = world.create_dynasty(StringId(1));
    (void)person(world, house);
    REQUIRE(world.set_family_godparent_cursor(1));
    const auto bytes = state_bytes(world);
    auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().family().godparent_cursor == 1);
    CHECK(loaded.value().compute_hash() == world.compute_hash());
    for (std::size_t part = 8; part <= 14; ++part) {
        if (part == 12) {
            CHECK(world.compute_hash().ext[part] != 0);
        } else {
            CHECK(world.compute_hash().ext[part] == 0);
        }
    }
}

TEST_CASE("marriage search save: cursors survive archive and empty cursors preserve the old hash") {
    World world(fixture_date(), 298);
    REQUIRE(world.enable_dynasty_mode());
    const auto first = world.create_dynasty(StringId(1));
    const auto second = world.create_dynasty(StringId(2));
    const auto sender = person(world, first, Sex::Male, 1670);
    const auto candidate = person(world, second, Sex::Female, 1672);
    const family::MarriageSearchCursor first_cursor{Date::from_ymd(1670, 1, 1), sender, candidate};
    const family::MarriageSearchCursor second_cursor{Date::from_ymd(1672, 1, 1), candidate, sender};
    REQUIRE(world.set_marriage_search_cursor(second, second_cursor));
    REQUIRE(world.set_marriage_search_cursor(first, first_cursor));
    REQUIRE(world.die(candidate, CauseOfDeath::Illness));
    REQUIRE(world.die(sender, CauseOfDeath::Illness));
    REQUIRE(world.is_archived(candidate));
    REQUIRE(world.is_archived(sender));

    const auto bytes = state_bytes(world);
    auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    const auto* first_loaded = loaded.value().marriage_search_cursor(first);
    const auto* second_loaded = loaded.value().marriage_search_cursor(second);
    REQUIRE(first_loaded != nullptr);
    REQUIRE(second_loaded != nullptr);
    CHECK(*first_loaded == first_cursor);
    CHECK(*second_loaded == second_cursor);
    CHECK(state_bytes(loaded.value()) == bytes);
    CHECK(loaded.value().compute_hash() == world.compute_hash());

    const auto hash = world.compute_hash();
    REQUIRE(world.clear_marriage_search_cursor(first));
    REQUIRE(world.clear_marriage_search_cursor(second));
    CHECK(world.marriage_search_cursor(first) == nullptr);
    CHECK(world.marriage_search_cursor(second) == nullptr);
    constexpr auto part = static_cast<std::size_t>(ExtPart::MarriageSearch);
    CHECK(hash.ext[part] != 0);
    const auto empty_hash = world.compute_hash();
    CHECK(empty_hash.ext[part] == 0);
    CHECK(empty_hash.total != hash.total);
    auto masked = hash;
    masked.total = empty_hash.total;
    masked.ext[part] = 0;
    CHECK(masked == empty_hash);

    auto legacy = state_bytes(world);
    auto sections = sections_of(legacy);
    CHECK(std::ranges::none_of(sections.rows, [](const Section& row) { return row.id == 26; }));
    pat::test::store_le<std::uint32_t>(legacy, 0, 23);
    auto migrated = load_state(legacy);
    REQUIRE(migrated.has_value());
    CHECK(migrated.value().marriage_search_cursor(first) == nullptr);
    CHECK(migrated.value().compute_hash() == empty_hash);
}

TEST_CASE("marriage search save: invalid historical keys and malformed rows are rejected") {
    World world(fixture_date(), 298);
    REQUIRE(world.enable_dynasty_mode());
    const auto first = world.create_dynasty(StringId(1));
    const auto second = world.create_dynasty(StringId(2));
    const auto a = person(world, first);
    const auto b = person(world, second, Sex::Female);
    const auto birth_date = Date::from_ymd(1670, 1, 1);
    const family::MarriageSearchCursor cursor{birth_date, a, b};
    REQUIRE(world.set_marriage_search_cursor(first, cursor));
    REQUIRE(world.set_marriage_search_cursor(second, {birth_date, b, a}));
    CHECK_FALSE(world.set_marriage_search_cursor(first, {birth_date, a, a}));
    CHECK_FALSE(world.set_marriage_search_cursor(first, {birth_date - 1, a, b}));
    CHECK_FALSE(world.set_marriage_search_cursor(first, {world.today() + 1, a, b}));
    CHECK_FALSE(world.set_marriage_search_cursor(first, {birth_date, a, CharacterId(kMaxCharacterIds)}));
    CHECK_FALSE(world.set_marriage_search_cursor(DynastyId(2), cursor));
    const auto* saved = world.marriage_search_cursor(first);
    REQUIRE(saved != nullptr);
    CHECK(*saved == cursor);

    const auto bytes = state_bytes(world);
    constexpr std::uint16_t section_id = 26;
    const std::array invalid_fields{
        std::pair{std::size_t{0}, std::uint32_t{3}},  // too many rows
        std::pair{std::size_t{4}, std::uint32_t{2}},  // unknown dynasty
        std::pair{std::size_t{8}, static_cast<std::uint32_t>((world.today() + 1).days())},
        std::pair{std::size_t{8}, static_cast<std::uint32_t>((birth_date - 1).days())},
        std::pair{std::size_t{16}, kMaxCharacterIds},  // unallocated candidate
        std::pair{std::size_t{20}, first.value()},     // duplicate dynasty
    };
    for (const auto& [offset, value] : invalid_fields) {
        CAPTURE(offset);
        expect_rejected(edit_sections(bytes, [&](Sections& sections) {
            pat::test::store_le<std::uint32_t>(section(sections, section_id).body, offset, value);
        }));
    }

    auto earlier_schema = bytes;
    pat::test::store_le<std::uint32_t>(earlier_schema, 0, 23);
    expect_rejected(earlier_schema);
}

TEST_CASE("family hash: each table affects only its assigned part and the total") {
    const World source = make_family_save_world();
    const std::array<std::function<void(family::State&)>, 7> edits{
        [](family::State& s) { ++s.negotiations.front().cost_kop; },
        [](family::State& s) { s.betrothals.front().wedding_deadline += 1; },
        [](family::State& s) { ++s.marriages[1].refunded_kop; },
        [](family::State& s) {
            s.person_statuses.front().widowed_on = s.person_statuses.front().widowed_on - 1;
        },
        [](family::State& s) { ++s.godparent_cursor; },
        [](family::State& s) { ++s.regencies.front().last_risk_permille; },
        [](family::State& s) { ++s.disputes.front().claimants[0].score; },
    };
    const WorldHash before = source.compute_hash();
    for (std::size_t i = 0; i < edits.size(); ++i) {
        World changed = source;
        edits[i](family_state(changed));
        require_valid(changed);
        const WorldHash after = changed.compute_hash();
        const auto part = 8 + i;
        CAPTURE(part);
        CHECK(after.total != before.total);
        CHECK(after.calendar == before.calendar);
        CHECK(after.rng == before.rng);
        CHECK(after.dynasties == before.dynasties);
        CHECK(after.provinces == before.provinces);
        CHECK(after.characters == before.characters);
        for (std::size_t ext = 0; ext < before.ext.size(); ++ext) {
            if (ext == part) {
                CHECK(after.ext[ext] != before.ext[ext]);
            } else {
                CHECK(after.ext[ext] == before.ext[ext]);
            }
        }
    }
}

TEST_CASE("family sections: lengths versions counts and row order are checked before use") {
    const auto bytes = state_bytes(make_family_save_world());
    constexpr std::array<std::size_t, 8> row_sizes{0, 55, 50, 54, 17, 16, 24, 50};
    for (std::uint16_t id = 16; id <= 23; ++id) {
        CAPTURE(id);
        expect_rejected(edit_sections(bytes, [&](Sections& sections) { section(sections, id).version = 2; }));
        for (int cut = 0; cut < 3; ++cut) {
            expect_rejected(edit_sections(bytes, [&](Sections& sections) {
                auto& body = section(sections, id).body;
                body.resize(cut == 0 ? 0 : cut == 1 ? body.size() / 2 : body.size() - 1);
            }));
        }
        expect_rejected(
            edit_sections(bytes, [&](Sections& sections) { section(sections, id).body.push_back(0); }));
        if (id == 16) {
            for (std::size_t counter = 0; counter < 4; ++counter) {
                expect_rejected(edit_sections(bytes, [&](Sections& sections) {
                    pat::test::store_le<std::uint32_t>(section(sections, 16).body, counter * 4, 0);
                }));
            }
            continue;
        }
        const std::size_t count_at = id == 21 ? 4 : 0;
        expect_rejected(edit_sections(bytes, [&](Sections& sections) {
            pat::test::store_le<std::uint32_t>(
                section(sections, id).body, count_at, std::numeric_limits<std::uint32_t>::max());
        }));
        expect_rejected(edit_sections(bytes, [&](Sections& sections) {
            auto& body = section(sections, id).body;
            const auto n = pat::test::load_le<std::uint32_t>(body, count_at);
            REQUIRE(n > 0);
            const auto row_size = row_sizes[id - 16];
            const auto start = count_at + 4;
            const std::vector<std::uint8_t> first(body.begin() + static_cast<std::ptrdiff_t>(start),
                                                  body.begin() +
                                                      static_cast<std::ptrdiff_t>(start + row_size));
            body.insert(body.begin() + static_cast<std::ptrdiff_t>(start), first.begin(), first.end());
            pat::test::store_le<std::uint32_t>(body, count_at, n + 1);
        }));
    }
}

TEST_CASE("family sections: bounded malformed enum reference date and counter corpus is refused") {
    const auto bytes = state_bytes(make_family_save_world());
    const std::array<std::function<void(Sections&)>, 19> damage{
        [](Sections& s) { section(s, 17).body[4 + 54] = 255; },
        [](Sections& s) { section(s, 18).body[4 + 49] = 255; },
        [](Sections& s) { section(s, 19).body[4 + 32] = 255; },
        [](Sections& s) { section(s, 19).body[4 + 37] = 255; },
        [](Sections& s) { section(s, 20).body[4 + 4] = 128; },
        [](Sections& s) { section(s, 22).body[4 + 12] = 255; },
        [](Sections& s) { section(s, 23).body[4 + 8] = 255; },
        [](Sections& s) { section(s, 23).body[4 + 17] = 5; },
        [](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, 17).body, 4 + 8, 999'999); },
        [](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, 18).body, 4 + 24, 0); },
        [](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, 16).body, 0, 1); },
        [](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, 16).body, 4, 1); },
        [](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, 16).body, 8, 1); },
        [](Sections& s) {
            auto& body = section(s, 17).body;
            const auto outcomes_at =
                4 + 55 * static_cast<std::size_t>(pat::test::load_le<std::uint32_t>(body, 0));
            pat::test::store_le<std::uint32_t>(body, outcomes_at, 65);
        },
        [](Sections& s) {
            auto& body = section(s, 17).body;
            const auto outcome_at =
                8 + 55 * static_cast<std::size_t>(pat::test::load_le<std::uint32_t>(body, 0));
            body[outcome_at + 32] = 255;
        },
        [](Sections& s) {
            auto& body = section(s, 17).body;
            const auto outcome_at =
                8 + 55 * static_cast<std::size_t>(pat::test::load_le<std::uint32_t>(body, 0));
            pat::test::store_le<std::uint32_t>(body, outcome_at + 35, 999);
        },
        [](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, 21).body, 0, 999'999); },
        [](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, 22).body, 4 + 4, 999'999); },
        [](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, 23).body, 4 + 18, 999'999); },
    };
    for (std::size_t i = 0; i < damage.size(); ++i) {
        CAPTURE(i);
        expect_rejected(edit_sections(bytes, damage[i]));
    }
    expect_rejected(
        edit_sections(bytes, [](Sections& sections) { sections.rows.push_back(section(sections, 16)); }));
    auto earlier_schema = bytes;
    pat::test::store_le<std::uint32_t>(earlier_schema, 0, 11);
    expect_rejected(earlier_schema);
}

TEST_CASE("family save: queued death and empty-title disputes resume without gameplay systems") {
    World world = make_family_save_world();
    const auto victim = world.family().negotiations.front().groom;
    const std::vector<Command> pending{{DynastyId(), cmd::Die{victim, CauseOfDeath::Illness}}};
    Simulation continuous(world);
    continuous.restore_state(world, pending);
    auto loaded = deserialize_save(serialize_save(world, pending));
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().pending_internal == pending);
    Simulation resumed(std::move(loaded.value().world));
    resumed.restore_state(resumed.world(), loaded.value().pending_internal);
    for (int day = 0; day < 3; ++day) {
        (void)continuous.tick();
        (void)resumed.tick();
        CHECK(continuous.world().family() == resumed.world().family());
        CHECK(continuous.world().compute_hash() == resumed.world().compute_hash());
        CHECK(state_bytes(continuous.world()) == state_bytes(resumed.world()));
        for (const auto& dispute : resumed.world().family().disputes) {
            CHECK_FALSE(resumed.world().dynasties().head[dispute.dynasty.index()].valid());
        }
        require_valid(resumed.world());
    }
    CHECK(resumed.world().is_archived(victim));
    CHECK(resumed.world().family_negotiation_of(victim) == nullptr);
}

TEST_CASE("family replay: existing death commands reproduce family cleanup and saved explanations") {
    constexpr std::uint64_t scenario = 0xE8'0003ULL;
    Simulation recorded(make_family_save_world());
    const auto victim = recorded.world().family().negotiations.front().groom;
    ReplayRecorder recorder(298, scenario, recorded.world().today(), 1);
    for (int day = 0; day < 3; ++day) {
        if (day == 1) {
            REQUIRE(recorded.submit(Command{DynastyId(), cmd::Die{victim, CauseOfDeath::Illness}}));
        }
        (void)recorded.tick();
        recorder.after_tick(recorded);
    }
    auto replay = deserialize_replay(serialize_replay(recorder.finish(recorded)));
    REQUIRE(replay.has_value());
    REQUIRE(replay.value().commands.size() == 1);
    Simulation again(make_family_save_world());
    const auto result = play_replay(again, replay.value());
    CHECK(result.ok);
    CHECK(again.world().family() == recorded.world().family());
    CHECK(again.world().compute_hash() == recorded.world().compute_hash());
    CHECK(state_bytes(again.world()) == state_bytes(recorded.world()));
}
