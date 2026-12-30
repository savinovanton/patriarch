// E11-T03: save, migration and hash of the event tables (docs/dev/event-engine.md section 9): sections
// 48..57, hash parts 24..29, schema 13, the schema-12 fixture, damaged files and events::reconcile().

#include "pat/core/bytes.hpp"
#include "pat/core/fixed.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/events/reconcile.hpp"
#include "pat/sim/events/state.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <span>
#include <utility>
#include <vector>

#include "save_fixtures/event.hpp"
#include "state_sections_fixture.hpp"
#include "test_bytes.hpp"
#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::events;
using namespace pat::test::event_fixture;
using pat::core::Fixed32;
using pat::core::Fixed64;
using pat::core::StringId;
using pat::test::edit_sections;
using pat::test::expect_rejected;
using pat::test::load_state;
using pat::test::section;
using pat::test::Sections;
using pat::test::sections_of;
using pat::test::state_bytes;

namespace {

constexpr std::array<std::uint16_t, 10> kEventSections{48, 49, 50, 51, 52, 53, 54, 55, 56, 57};

bool has_section(const std::vector<std::uint8_t>& bytes, std::uint16_t id) {
    for (const auto& row : sections_of(bytes).rows) {
        if (row.id == id) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE("event save: a world without events writes nothing and hashes as before") {
    const World world = make_plain_world();
    const auto bytes = state_bytes(world);
    for (const auto id : kEventSections) {
        CHECK_FALSE(has_section(bytes, id));
    }
    const WorldHash hash = world.compute_hash();
    for (std::size_t i = 24; i <= 29; ++i) {
        CHECK(hash.ext[i] == 0);
    }
    // The file of the previous schema is the same bytes with the older schema word.
    auto older = bytes;
    pat::test::store_le<std::uint32_t>(older, 0, 12);
    auto loaded = load_state(older);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().compute_hash() == hash);
    CHECK(loaded.value().event_state() == State{});
    CHECK(state_bytes(loaded.value()) == bytes);  // saved again: the current schema, nothing else changes
    CHECK(World::kStateSchema >= 13);
}

TEST_CASE("event save: every table round-trips with its hash and derived counters") {
    const Fixture f = make_event_world();
    const auto bytes = state_bytes(f.world);
    for (const auto id : kEventSections) {
        CAPTURE(id);
        CHECK(has_section(bytes, id));
    }
    auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    const World& restored = loaded.value();
    CHECK(restored.event_state() == f.world.event_state());
    CHECK(restored.compute_hash() == f.world.compute_hash());
    CHECK(state_bytes(restored) == bytes);
    CHECK(restored.event_rows_of(character(f.people[0])) == f.world.event_rows_of(character(f.people[0])));
    CHECK(restored.event_rows_of(dynasty(0)) == f.world.event_rows_of(dynasty(0)));
    pat::test::require_valid(restored);

    const WorldHash hash = restored.compute_hash();
    for (std::size_t i = 24; i <= 29; ++i) {
        CHECK(hash.ext[i] != 0);
    }
    CHECK(ext_part_name(24) == "event_flags_vars");
    CHECK(ext_part_name(29) == "event_meta");

    // The save of a saved world is stable, through the container as well.
    const auto file = serialize_save(f.world);
    auto from_file = deserialize_save(file);
    REQUIRE(from_file.has_value());
    CHECK(from_file.value().world.compute_hash() == f.world.compute_hash());
    CHECK(from_file.value().summary.events_hash == 0xFEEDFACE12345678ULL);
    CHECK(serialize_save(from_file.value().world) == file);
}

TEST_CASE("event hash: each table moves only its own part and the total") {
    Fixture f = make_event_world();
    const WorldHash base = f.world.compute_hash();
    const CharacterId a = f.people[0];

    const auto changed_parts = [&](const World& world) {
        std::vector<std::size_t> parts;
        const WorldHash now = world.compute_hash();
        for (std::size_t i = 0; i < kExtPartCount; ++i) {
            if (now.ext[i] != base.ext[i]) {
                parts.push_back(i);
            }
        }
        CHECK(now.total != base.total);
        return parts;
    };
    using Parts = std::vector<std::size_t>;
    {
        World world = f.world;
        REQUIRE(world.set_event_flag(character(a), 0x99));
        CHECK(changed_parts(world) == Parts{24});
    }
    {
        World world = f.world;
        REQUIRE(world.set_event_var(realm(), 0x99, Fixed64::from_int(1)));
        CHECK(changed_parts(world) == Parts{24});
    }
    {
        World world = f.world;
        REQUIRE(world.cancel_event_timer(0));
        CHECK(changed_parts(world) == Parts{25});
    }
    {
        World world = f.world;
        REQUIRE(world.clear_event_cooldown(dynasty(0), kB));
        CHECK(changed_parts(world) == Parts{25});
    }
    {
        World world = f.world;
        REQUIRE(world.clear_event_chain(dynasty(2), kC));
        CHECK(changed_parts(world) == Parts{26});
    }
    {
        World world = f.world;
        REQUIRE(world.clear_event_modifier(realm(), kB));
        CHECK(changed_parts(world) == Parts{26});
    }
    {
        World world = f.world;
        Instance row = *world.find_event_instance(0);
        row.urgency = 3;
        REQUIRE(world.update_event_instance(row));
        CHECK(changed_parts(world) == Parts{27});
    }
    {
        World world = f.world;
        JournalEntry entry;
        entry.date = today();
        entry.recipient = DynastyId(0);
        entry.key = kC;
        REQUIRE(world.append_event_journal(entry).has_value());
        // The journal counter lives in the meta record: the part of the rings and the meta change.
        CHECK(changed_parts(world) == Parts{28, 29});
    }
    {
        World world = f.world;
        Meta meta = world.event_state().meta;
        meta.modal_count = 4;
        REQUIRE(world.set_event_meta(meta));
        CHECK(changed_parts(world) == Parts{29});
    }
    {
        // `events_hash` says which set made the world; it is not state.
        World world = f.world;
        Meta meta = world.event_state().meta;
        meta.events_hash ^= 1;
        REQUIRE(world.set_event_meta(meta));
        CHECK(world.compute_hash() == base);
        CHECK(state_bytes(world) != state_bytes(f.world));  // but it is saved
    }
    {
        // A lone `events_hash` is not state either: no part, no change of the total.
        World plain = make_plain_world();
        const WorldHash before = plain.compute_hash();
        Meta meta;
        meta.events_hash = 5;
        REQUIRE(plain.set_event_meta(meta));
        CHECK(plain.compute_hash() == before);
        auto loaded = load_state(state_bytes(plain));
        REQUIRE(loaded.has_value());
        CHECK(loaded.value().event_state().meta.events_hash == 5);
    }
    CHECK(static_cast<std::size_t>(ExtPart::EventMeta) == 29);
}

TEST_CASE("event save: the schema-12 fixture still loads with the same hash and empty events") {
    const auto path = std::filesystem::path(PATRIARCH_TEST_DATA_DIR) / "saves" / "dynasty_v12_e8.psv";
    const auto file = read_file(path);
    REQUIRE(file.has_value());
    auto loaded = deserialize_save(file.value());
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().summary.state_schema == 12);
    CHECK(loaded.value().world.compute_hash().total == 11932784967711559582ULL);  // E8-T03, schema 12
    CHECK(loaded.value().world.event_state() == State{});
    for (std::size_t i = 24; i <= 29; ++i) {
        CHECK(loaded.value().world.compute_hash().ext[i] == 0);
    }
    pat::test::require_valid(loaded.value().world);
    // Saved again it is a file of the current schema with the same state.
    const auto again = deserialize_save(serialize_save(loaded.value().world));
    REQUIRE(again.has_value());
    CHECK(again.value().summary.state_schema == World::kStateSchema);
    CHECK(again.value().world.compute_hash() == loaded.value().world.compute_hash());
}

TEST_CASE("event save: a file of the previous schema cannot hold event sections") {
    const Fixture f = make_event_world();
    auto bytes = state_bytes(f.world);
    pat::test::store_le<std::uint32_t>(bytes, 0, 12);
    expect_rejected(bytes);
    pat::test::store_le<std::uint32_t>(bytes, 0, World::kStateSchema + 1);
    expect_rejected(bytes);
}

TEST_CASE("event sections: versions, lengths, counts and row order are checked before use") {
    const auto bytes = state_bytes(make_event_world().world);
    for (std::uint16_t id = 48; id <= 57; ++id) {
        CAPTURE(id);
        expect_rejected(edit_sections(bytes, [&](Sections& s) { section(s, id).version = 2; }));
        for (int cut = 0; cut < 3; ++cut) {
            expect_rejected(edit_sections(bytes, [&](Sections& s) {
                auto& body = section(s, id).body;
                body.resize(cut == 0 ? 0 : cut == 1 ? body.size() / 2 : body.size() - 1);
            }));
        }
        expect_rejected(edit_sections(bytes, [&](Sections& s) { section(s, id).body.push_back(0); }));
        if (id == 48) {
            continue;
        }
        expect_rejected(edit_sections(bytes, [&](Sections& s) {
            pat::test::store_le<std::uint32_t>(
                section(s, id).body, 0, std::numeric_limits<std::uint32_t>::max());
        }));
        // A row repeated at the front breaks the strict order.
        expect_rejected(edit_sections(bytes, [&](Sections& s) {
            auto& body = section(s, id).body;
            const auto n = pat::test::load_le<std::uint32_t>(body, 0);
            REQUIRE(n >= 1);
            // The row sizes are fixed except for timers and the queue, whose first row is the shortest
            // one at the end of the list (no saved scopes): a duplicate of the last row is enough.
            const std::size_t fixed[] = {0, 0, 17, 21, 0, 17, 22, 21, 0, 25, 35};
            std::size_t row_size = fixed[id - 47];
            if (row_size == 0) {  // timers, queue: duplicate the whole body after the count
                std::vector<std::uint8_t> rows(body.begin() + 4, body.end());
                body.insert(body.end(), rows.begin(), rows.end());
                pat::test::store_le<std::uint32_t>(body, 0, n * 2);
                return;
            }
            const std::vector<std::uint8_t> first(body.begin() + 4, body.begin() + 4 + row_size);
            body.insert(body.begin() + 4, first.begin(), first.end());
            pat::test::store_le<std::uint32_t>(body, 0, n + 1);
        }));
    }
    expect_rejected(edit_sections(bytes, [](Sections& s) { s.rows.push_back(section(s, 49)); }));
}

TEST_CASE("event sections: counters, references and kinds that a file may not carry are refused") {
    const Fixture f = make_event_world();
    const auto bytes = state_bytes(f.world);
    const std::size_t kScopeKind = 0;  // first byte of the row of flags, variables, modifiers
    const std::array<std::function<void(Sections&)>, 14> damage{
        // unknown and reserved scope kinds, a realm that is not 0, a stale character
        [&](Sections& s) { section(s, 49).body[4 + kScopeKind] = 7; },
        [&](Sections& s) { section(s, 50).body[4 + kScopeKind] = 0; },
        [&](Sections& s) {
            section(s, 49).body[4 + 0] = 4; /* realm id must be 0 */
        },
        [&](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, 50).body, 4 + 1, 9999); },
        [&](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, 49).body, 4 + 1, 9999); },
        // zero key
        [&](Sections& s) { pat::test::store_le<std::uint64_t>(section(s, 49).body, 4 + 5, 0); },
        // counters that do not cover the rows
        [&](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, 48).body, 1 + 8 + 4, 1); },
        [&](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, 48).body, 1 + 8, 1); },
        [&](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, 48).body, 1 + 8 + 8, 0); },
        // settings and players
        [&](Sections& s) { section(s, 48).body[0] = 2; },
        [&](Sections& s) { pat::test::store_le<std::uint16_t>(section(s, 48).body, 1 + 8 + 20, 0); },
        [&](Sections& s) { section(s, 48).body[1 + 8 + 20 + 3] = 5; },
        [&](Sections& s) {  // a listed player: schema 17 moved the list into GameSetup (E30-T03)
            auto& body = section(s, 48).body;
            body[1 + 8 + 20 + 3] = 1;
            body.insert(body.begin() + 1 + 8 + 20 + 4, {0, 0, 0, 0});
        },
        // the cursor of the incident log beyond the (absent) economy
        [&](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, 48).body, 1 + 8 + 16, 9); },
    };
    for (std::size_t i = 0; i < damage.size(); ++i) {
        CAPTURE(i);
        expect_rejected(edit_sections(bytes, damage[i]));
    }
    // too many saved scopes in a timer
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, 51).body;
        body[4 + 4 + 4 + 8 + 1 + 4 + 1] = 9;
    }));
}

TEST_CASE("event sections: no prefix and no flipped byte of the event sections crashes the loader") {
    const Fixture f = make_event_world();
    const auto bytes = state_bytes(f.world);
    for (std::size_t length = 0; length < bytes.size(); ++length) {
        const auto result = load_state(std::span<const std::uint8_t>(bytes).first(length));
        CHECK_FALSE(result.has_value());
    }
    const Sections sections = sections_of(bytes);
    std::size_t checked = 0;
    for (const auto& row : sections.rows) {
        if (row.id < 48 || row.id > 57) {
            continue;
        }
        for (std::size_t at = 0; at < row.body.size(); ++at) {
            for (const std::uint8_t mask : {std::uint8_t{0x01}, std::uint8_t{0x80}, std::uint8_t{0xFF}}) {
                const auto damaged =
                    edit_sections(bytes, [&](Sections& s) { section(s, row.id).body[at] ^= mask; });
                auto result = load_state(damaged);
                if (result.has_value()) {
                    CHECK(result.value().check_invariants().empty());  // accepted only if still a valid world
                }
                ++checked;
            }
        }
    }
    CHECK(checked > 500);
}

TEST_CASE("event save: a load in the middle of a timer, a window and a chain continues like the original") {
    Fixture f = make_event_world();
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
    CHECK(resumed.world().event_state() == continuous.world().event_state());
    pat::test::require_valid(resumed.world());
}

TEST_CASE("event save: the summary key 21 carries the hash of the event set and is absent without one") {
    const World plain = make_plain_world();
    CHECK(summary_from_world(plain).events_hash == 0);
    const auto plain_file = deserialize_save(serialize_save(plain));
    REQUIRE(plain_file.has_value());
    CHECK(plain_file.value().summary.events_hash == 0);

    const Fixture f = make_event_world();
    CHECK(summary_from_world(f.world).events_hash == 0xFEEDFACE12345678ULL);
    SaveSummary summary = summary_from_world(f.world);
    summary.preview.assign(100, 7);  // the preview goes before key 21 in the file
    const auto file = serialize_save(f.world, {}, summary);
    const auto info = read_save_summary(file, file.size());
    REQUIRE(info.has_value());
    REQUIRE(info.value().summary.has_value());
    CHECK(info.value().summary->events_hash == 0xFEEDFACE12345678ULL);
    CHECK(info.value().summary->preview.size() == 100);
}

namespace {

EventDef def(EventKey key, std::size_t options) {
    EventDef event;
    event.key = key;
    event.options.resize(options);
    return event;
}

}  // namespace

TEST_CASE("event reconcile: rows of events that are gone are dropped and recorded, the rest stays") {
    Fixture f = make_event_world();
    World& world = f.world;

    EventSet complete;  // kA with 2 options, kB with 2, kC with 2
    complete.events = {def(kA, 2), def(kB, 2), def(kC, 2)};
    {
        World same = world;
        const ReconcileResult none = reconcile(same, complete);
        CHECK(none.total() == 0);
        CHECK(same.event_state() == world.event_state());
    }

    EventSet reduced;  // kA is gone, kB lost an option (the deferred window offered 2), kC unchanged
    reduced.events = {def(kB, 1), def(kC, 2)};
    const ReconcileResult result = reconcile(world, reduced);
    CHECK(result.timers == 0);
    CHECK(result.cooldowns == 1);  // the cooldown of kA on the character; the group cooldown stays
    CHECK(result.instances == 2);  // kA pending, kB with an option that no longer exists
    CHECK(world.event_state().queue.size() == 1);
    CHECK(world.event_state().queue[0].event_key == kC);
    CHECK(world.event_state().history.size() == 4);
    CHECK(world.event_state().history[2].outcome == HistoryOutcome::Cancelled);
    CHECK(world.find_event_cooldown(dynasty(0), kGroup) != nullptr);
    pat::test::require_valid(world);

    EventSet only_c;
    only_c.events = {def(kC, 2)};
    const ReconcileResult second = reconcile(world, only_c);
    CHECK(second.timers == 1);  // the timer of kB
    CHECK(world.find_event_timer(1) != nullptr);
    CHECK(world.find_event_timer(0) == nullptr);
    CHECK(world.event_state().history.back().outcome == HistoryOutcome::Disabled);
    pat::test::require_valid(world);
    // reconciled state saves and loads like any other
    auto loaded = load_state(state_bytes(world));
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().compute_hash() == world.compute_hash());
}
