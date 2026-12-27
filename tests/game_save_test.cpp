// E30-T03: the game sections 84..87 and the hash part 64 (docs/dev/game-start-model.md section 16): the
// observer world saves and hashes as before, a game in the middle of the play round-trips with its goals,
// key decisions and score snapshots, the migration 16 -> 17 moves the E11 player list into GameSetup, the
// save summary takes the player and the goal from GameSetup, and broken sections are refused without a
// crash.

#include "pat/core/bytes.hpp"
#include "pat/core/fixed.hpp"
#include "pat/core/hash_stream.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/events/state.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/game/tables.hpp"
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
#include <set>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "state_sections_fixture.hpp"
#include "test_bytes.hpp"
#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::game;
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

constexpr std::uint16_t kSetupSection = 84;
constexpr std::uint16_t kGoalsSection = 85;
constexpr std::uint16_t kDecisionsSection = 86;
constexpr std::uint16_t kScoresSection = 87;
constexpr std::array<std::uint16_t, 4> kGameSections{
    kSetupSection, kGoalsSection, kDecisionsSection, kScoresSection};
constexpr std::size_t kGamePart = 64;
constexpr std::size_t kEventMetaPart = 29;

// Row widths of world_game_io.cpp.
constexpr std::size_t kGoalRow = 20;
constexpr std::size_t kDecisionRow = 63;
constexpr std::size_t kDecisionDetailRow = 16;
constexpr std::size_t kScoreRow = 10;

constexpr std::uint32_t kPlayer = 1;
constexpr std::uint32_t kGone = 3;  // a dynasty without people: extinct from the start
constexpr auto kEventChoiceTag = static_cast<std::uint16_t>(CommandType::ChooseEventOption);
constexpr std::uint64_t kFullEvent = 0xFEDCBA9876543210ULL;
constexpr std::uint64_t kEventTemplate = 0xABC123456789DEF0ULL;
constexpr std::uint16_t kAfterFavor = 4761;
constexpr CharacterId kSecondCharacter(1);

Date start_day() {
    return Date::from_ymd(1703, 1, 1);
}

struct Fixture {
    World world{start_day(), 1717};

    Fixture() {
        REQUIRE(world.enable_dynasty_mode());
        for (std::uint32_t i = 0; i < 4; ++i) {
            REQUIRE(world.create_dynasty(StringId(170 + i)) == DynastyId(i));
            REQUIRE(world.create_province(StringId(270 + i), DynastyId(i), Fixed32::from_int(300)) ==
                    ProvinceId(i));
        }
        for (const std::uint32_t house : {0U, 0U, 1U, 1U, 2U}) {
            CharacterInit init;
            init.dynasty = DynastyId(house);
            init.sex = Sex::Male;
            init.birth_date = Date::from_ymd(1668, 4, 2);
            REQUIRE(world.create_character(init).valid());
        }
    }

    void advance(int days) {
        for (int i = 0; i < days; ++i) {
            world.advance_day();
        }
    }
};

KeyDecision decision(Date date, std::uint8_t weight, std::uint16_t tag, std::uint32_t arg) {
    KeyDecision row;
    row.date = date;
    row.tag = tag;
    row.arg = arg;
    row.event = tag == kEventChoiceTag ? 0xA11CE : 0;
    row.option = tag == kEventChoiceTag ? 2 : 0;
    row.weight = weight;
    row.before = {310, -45, 52, 18, 6, 1};
    row.after_due = date + 365;
    return row;
}

Setup founded_setup(const World& world) {
    Setup setup;
    setup.scenario_key = "m1";
    setup.start_date = world.today();
    setup.player = DynastyId(kPlayer);
    setup.flags = kGameFounded;
    setup.custom.surname = "Орловский";
    setup.custom.house_genitive = "Орловских";
    setup.custom.motto = "Честь превыше всего";
    setup.custom.coat = 7;
    setup.custom.look = 3;
    return setup;
}

/// A game of a founded house a year and a half in: both goal slots, a paid change of the goal, three key
/// decisions (one with its "after"), and two years of score snapshots of two houses.
Fixture make_game_world() {
    Fixture f;
    World& w = f.world;
    REQUIRE(w.create_game(founded_setup(w), Goal::Office));
    REQUIRE(w.append_key_decision(decision(w.today(), 4, 78, 0)).outcome == DecisionOutcome::Stored);
    f.advance(40);
    REQUIRE(w.append_key_decision(decision(w.today(), 9, kEventChoiceTag, 2)).outcome ==
            DecisionOutcome::Stored);
    f.advance(330);
    REQUIRE(w.set_score_snapshot({1703, DynastyId(0), 120}));
    REQUIRE(w.set_score_snapshot({1703, DynastyId(kPlayer), 95}));
    REQUIRE(w.complete_key_decision(1, {340, 12, 55, 20, 7, 2}));
    f.advance(200);
    REQUIRE(w.set_score_snapshot({1704, DynastyId(0), 130}));
    REQUIRE(w.set_score_snapshot({1704, DynastyId(kPlayer), 140}));
    GoalRow primary = *w.find_goal(kPrimarySlot);
    primary.hold_since = w.today() - 20;
    primary.progress_ppm = 250'000;
    REQUIRE(w.set_goal(primary));
    GoalRow secondary;
    secondary.slot = kSecondarySlot;
    secondary.goal = Goal::Score;
    secondary.chosen = w.today();
    secondary.streak = 1;
    secondary.progress_ppm = 40'000;
    REQUIRE(w.set_goal(secondary));
    REQUIRE(w.note_goal_change(w.today(), true));
    REQUIRE(w.append_key_decision(decision(w.today(), 6, 130, 5)).outcome == DecisionOutcome::Stored);
    pat::test::require_valid(w);
    return f;
}

KeyDecision decision_with_details(Date date) {
    KeyDecision row = decision(date, 9, kEventChoiceTag, 2);
    row.event = kFullEvent;
    row.chronicle_param = events::chronicle_event_param(kEventTemplate);
    row.chronicle_second = kSecondCharacter;
    row.before.favor_x100 = 0;
    return row;
}

Fixture make_game_with_decision_details() {
    Fixture f = make_game_world();
    World& w = f.world;
    DecisionSnapshot after{340, 12, 55, 20, 7, 2};
    after.favor_x100 = kAfterFavor;
    REQUIRE(w.complete_key_decision(2, after));
    REQUIRE(w.exists(kSecondCharacter));
    REQUIRE(w.append_key_decision(decision_with_details(w.today())).outcome == DecisionOutcome::Stored);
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

std::filesystem::path fixture_path(const char* name) {
    return std::filesystem::path(PATRIARCH_TEST_DATA_DIR) / "saves" / name;
}

/// The bytes of a schema-16 file of `world` whose E11 list names `players`: section 48 of the current
/// writer with the list put back (its layout did not change) and the schema word of 16.
std::vector<std::uint8_t> schema16_with_players(const World& world, std::span<const DynastyId> players) {
    auto bytes = edit_sections(state_bytes(world), [&](Sections& s) {
        auto& body = section(s, 48).body;
        constexpr std::size_t kCountAt = 1 + 8 + 20 + 3;
        body[kCountAt] = static_cast<std::uint8_t>(players.size());
        std::vector<std::uint8_t> ids;
        for (const DynastyId id : players) {
            for (int b = 0; b < 4; ++b) {
                ids.push_back(static_cast<std::uint8_t>(id.value() >> (8 * b)));
            }
        }
        body.insert(body.begin() + kCountAt + 1, ids.begin(), ids.end());
    });
    pat::test::store_le<std::uint32_t>(bytes, 0, 16);
    return bytes;
}

/// A world with a non-default event meta record (so that section 48 is written).
Fixture make_event_meta_world() {
    Fixture f;
    events::Meta meta = f.world.event_state().meta;
    meta.frequency_permille = 1500;
    REQUIRE(f.world.set_event_meta(meta));
    return f;
}

pat::core::Result<World, pat::core::Error> load_with_scenario(std::span<const std::uint8_t> bytes,
                                                              std::string_view scenario) {
    pat::core::ByteReader in(bytes);
    return World::load_state(in, scenario);
}

}  // namespace

TEST_CASE("game save: only an attempted coup can occupy a priority-ten decision slot") {
    auto f = make_game_world();
    auto& world = f.world;
    constexpr auto coup = static_cast<std::uint16_t>(CommandType::ExecuteCoup);
    constexpr auto plot = static_cast<std::uint16_t>(CommandType::StartPlot);
    CHECK(world.append_key_decision(decision(world.today(), 10, plot, kPlayer)).outcome ==
          DecisionOutcome::Refused);
    CHECK(world.append_key_decision(decision(world.today(), 11, coup, kPlayer)).outcome ==
          DecisionOutcome::Refused);
    const auto stored = world.append_key_decision(decision(world.today(), 10, coup, kPlayer));
    REQUIRE(stored.outcome == DecisionOutcome::Stored);
    const auto restored = load_state(state_bytes(world));
    REQUIRE(restored.has_value());
    const auto* row = restored.value().find_key_decision(stored.seq);
    REQUIRE(row != nullptr);
    CHECK(row->tag == coup);
    CHECK(row->weight == 10);
    CHECK(restored.value().compute_hash() == world.compute_hash());
}

TEST_CASE("game save: the observer world writes nothing and hashes as before") {
    const Fixture f;
    const auto bytes = state_bytes(f.world);
    for (const std::uint16_t id : kGameSections) {
        CHECK_FALSE(has_section(bytes, id));
    }
    const WorldHash hash = f.world.compute_hash();
    CHECK(hash.ext[kGamePart] == 0);
    CHECK(hash.ext[kGamePart + 1] == 0);
    // The file of the previous schema is the same bytes with the older schema word.
    auto older = bytes;
    pat::test::store_le<std::uint32_t>(older, 0, 16);
    auto loaded = load_state(older);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().compute_hash() == hash);
    CHECK(loaded.value().game() == State{});
    CHECK(state_bytes(loaded.value()) == bytes);
    CHECK(World::kStateSchema >= 17);
    CHECK(kExtPartCount == 128);
    CHECK(ext_part_name(kGamePart) == "game");
}

TEST_CASE(
    "game save: a game in the middle of the play round-trips with its hash, also through the container") {
    const Fixture f = make_game_world();
    const auto bytes = state_bytes(f.world);
    auto sections = sections_of(bytes);
    for (const std::uint16_t id : kGameSections) {
        CAPTURE(id);
        CHECK(section(sections, id).version == 1);
    }
    CHECK(section(sections, kGoalsSection).body.size() == 4 + 2 * kGoalRow);
    CHECK(section(sections, kDecisionsSection).body.size() == 4 + 3 * kDecisionRow);
    CHECK(section(sections, kScoresSection).body.size() == 4 + 4 * kScoreRow);
    CHECK(pat::core::hash_bytes(section(sections, kDecisionsSection).body) == 14582382133313711619ULL);
    CHECK(f.world.compute_hash().ext[kGamePart] == 5476146947345826967ULL);

    auto schema24 = bytes;
    pat::test::store_le<std::uint32_t>(schema24, 0, 24);
    const auto older = load_state(schema24);
    REQUIRE(older.has_value());
    REQUIRE(older.value().game().decisions.size() == 3);
    const KeyDecision& legacy_event = older.value().game().decisions[1];
    CHECK(legacy_event.event == 0xA11CE);
    CHECK(legacy_event.chronicle_param == 0);
    CHECK_FALSE(legacy_event.chronicle_second.valid());
    for (const KeyDecision& row : older.value().game().decisions) {
        CHECK(row.before.favor_x100 == kUnknownDecisionFavor);
        CHECK(row.after.favor_x100 == kUnknownDecisionFavor);
    }
    CHECK(older.value().compute_hash() == f.world.compute_hash());
    CHECK(state_bytes(older.value()) == bytes);

    auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    const World& world = loaded.value();
    CHECK(world.game() == f.world.game());
    CHECK(world.game().setup.custom.surname == "Орловский");
    CHECK(world.compute_hash() == f.world.compute_hash());
    CHECK(state_bytes(world) == bytes);
    pat::test::require_valid(world);

    const auto file = serialize_save(f.world);
    auto from_file = deserialize_save(file);
    REQUIRE(from_file.has_value());
    CHECK(from_file.value().world.game() == f.world.game());
    CHECK(from_file.value().world.compute_hash() == f.world.compute_hash());
    CHECK(serialize_save(from_file.value().world) == file);
}

TEST_CASE("game save: a founder and father's name extend the setup and round-trip with its hash") {
    const Fixture f;
    auto setup = founded_setup(f.world);
    const auto start = [&](const Setup& details) {
        World world = f.world;
        REQUIRE(world.create_game(details, Goal::Office));
        return world;
    };
    const auto legacy = start(setup);
    const auto legacy_bytes = state_bytes(legacy);
    auto legacy_sections = sections_of(legacy_bytes);
    const auto& v1 = section(legacy_sections, kSetupSection);
    REQUIRE(v1.version == 1);

    auto schema25 = legacy_bytes;
    pat::test::store_le<std::uint32_t>(schema25, 0, 25);
    const auto old_save = load_state(schema25);
    REQUIRE(old_save.has_value());
    CHECK_FALSE(old_save.value().game().setup.founder.valid());
    CHECK_FALSE(old_save.value().game().setup.founder_father_name.valid());
    CHECK(old_save.value().compute_hash() == legacy.compute_hash());
    CHECK(state_bytes(old_save.value()) == legacy_bytes);

    setup.founder = CharacterId(2);
    setup.founder_father_name = StringId(501);
    auto founded = start(setup);
    const auto info = read_save_summary(serialize_save(founded));
    REQUIRE(info.has_value());
    REQUIRE(info.value().summary.has_value());
    CHECK(info.value().summary->custom_house == setup.custom.surname);
    CHECK(info.value().summary->custom_house_genitive == setup.custom.house_genitive);
    auto previous = summary_from_world(founded);
    previous.custom_house.clear();
    previous.custom_house_genitive.clear();
    const auto older_catalog = deserialize_save(serialize_save(founded, {}, previous));
    REQUIRE(older_catalog.has_value());
    CHECK(older_catalog.value().summary.custom_house.empty());
    CHECK(older_catalog.value().world.game().setup.custom == setup.custom);
    const auto encoded = state_bytes(founded);
    auto sections = sections_of(encoded);
    const auto& v2 = section(sections, kSetupSection);
    REQUIRE(v2.version == 2);
    REQUIRE(v2.body.size() == v1.body.size() + 8);
    CHECK(std::ranges::equal(std::span<const std::uint8_t>(v2.body).first(v1.body.size()), v1.body));
    CHECK(pat::test::load_le<std::uint32_t>(v2.body, v1.body.size()) == setup.founder.value());
    CHECK(pat::test::load_le<std::uint32_t>(v2.body, v1.body.size() + 4) ==
          setup.founder_father_name.value());

    const auto hash = founded.compute_hash();
    const auto restored = load_state(encoded);
    REQUIRE(restored.has_value());
    CHECK(restored.value().game() == founded.game());
    CHECK(restored.value().compute_hash() == hash);
    CHECK(state_bytes(restored.value()) == encoded);

    const auto check_hash_change = [&](const World& different) {
        const auto other = different.compute_hash();
        CHECK(other.total != hash.total);
        CHECK(changed_parts(hash, other) == std::set<std::size_t>{kGamePart});
    };
    check_hash_change(legacy);
    auto changed = setup;
    changed.founder = CharacterId(3);
    check_hash_change(start(changed));
    changed = setup;
    changed.founder_father_name = StringId(502);
    check_hash_change(start(changed));

    REQUIRE(founded.die(setup.founder, CauseOfDeath::Illness));
    const auto archived = load_state(state_bytes(founded));
    REQUIRE(archived.has_value());
    CHECK(archived.value().is_archived(setup.founder));
    CHECK(archived.value().game().setup.founder == setup.founder);
    CHECK(archived.value().game().setup.founder_father_name == setup.founder_father_name);
}

TEST_CASE("game sections: malformed founder details and version 2 before schema 26 are refused") {
    Fixture f;
    auto setup = founded_setup(f.world);
    setup.founder = CharacterId(2);
    setup.founder_father_name = StringId(501);
    REQUIRE(f.world.create_game(setup, Goal::Office));
    const auto bytes = state_bytes(f.world);
    auto older = bytes;
    pat::test::store_le<std::uint32_t>(older, 0, 25);
    expect_rejected(older);

    auto original = sections_of(bytes);
    const auto& setup_section = section(original, kSetupSection);
    REQUIRE(setup_section.version == 2);
    REQUIRE(setup_section.body.size() >= 8);
    const auto founder_at = setup_section.body.size() - 8;
    const auto reject_body_edit = [&](const auto& damage) {
        expect_rejected(edit_sections(bytes, [&](Sections& s) { damage(section(s, kSetupSection).body); }));
    };
    reject_body_edit([](auto& body) { body.pop_back(); });
    reject_body_edit([&](auto& body) { body.resize(founder_at); });
    reject_body_edit(
        [&](auto& body) { pat::test::store_le<std::uint32_t>(body, founder_at, CharacterId::kInvalid); });
    reject_body_edit(
        [&](auto& body) { pat::test::store_le<std::uint32_t>(body, founder_at + 4, StringId::kInvalid); });
    reject_body_edit([&](auto& body) {
        pat::test::store_le<std::uint32_t>(body, founder_at, CharacterId::kInvalid);
        pat::test::store_le<std::uint32_t>(body, founder_at + 4, StringId::kInvalid);
    });
    reject_body_edit([&](auto& body) { pat::test::store_le<std::uint32_t>(body, founder_at, 1000); });
    reject_body_edit(
        [&](auto& body) { pat::test::store_le<std::uint32_t>(body, founder_at, kSecondCharacter.value()); });

    Fixture named;
    Setup named_setup;
    named_setup.scenario_key = setup.scenario_key;
    named_setup.start_date = named.world.today();
    named_setup.player = setup.player;
    REQUIRE(named.world.create_game(named_setup, Goal::Office));
    expect_rejected(edit_sections(state_bytes(named.world), [&](Sections& s) {
        auto& row = section(s, kSetupSection);
        REQUIRE(row.version == 1);
        row.version = 2;
        row.body.insert(row.body.end(), setup_section.body.end() - 8, setup_section.body.end());
    }));
}

TEST_CASE("game save: decision details round-trip with legacy rows in sequence order") {
    const Fixture f = make_game_with_decision_details();
    const auto bytes = state_bytes(f.world);
    auto sections = sections_of(bytes);
    const auto& encoded = section(sections, kDecisionsSection);
    constexpr std::size_t kDetailsAt = 4 + 4 * kDecisionRow;
    REQUIRE(encoded.version == 2);
    REQUIRE(encoded.body.size() == kDetailsAt + 4 * kDecisionDetailRow);
    CHECK(pat::test::load_le<std::uint16_t>(encoded.body, kDetailsAt) == kUnknownDecisionFavor);
    CHECK(pat::test::load_le<std::uint16_t>(encoded.body, kDetailsAt + kDecisionDetailRow + 2) ==
          kAfterFavor);
    const std::size_t event_at = kDetailsAt + 3 * kDecisionDetailRow;
    CHECK(pat::test::load_le<std::uint16_t>(encoded.body, event_at) == 0);
    CHECK(pat::test::load_le<std::uint16_t>(encoded.body, event_at + 2) == kUnknownDecisionFavor);
    CHECK(pat::test::load_le<std::uint32_t>(encoded.body, event_at + 4) == kFullEvent >> 32);
    CHECK(pat::test::load_le<std::uint32_t>(encoded.body, event_at + 8) ==
          static_cast<std::uint32_t>(events::chronicle_event_param(kEventTemplate)));
    CHECK(pat::test::load_le<std::uint32_t>(encoded.body, event_at + 12) == kSecondCharacter.value());

    const auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    const World& world = loaded.value();
    CHECK(world.game() == f.world.game());
    CHECK(world.compute_hash() == f.world.compute_hash());
    CHECK(state_bytes(world) == bytes);
    const KeyDecision* later = world.find_key_decision(2);
    REQUIRE(later != nullptr);
    CHECK(later->before.favor_x100 == kUnknownDecisionFavor);
    CHECK(later->after.favor_x100 == kAfterFavor);
    const KeyDecision* pending = world.find_key_decision(4);
    REQUIRE(pending != nullptr);
    CHECK(pending->after == DecisionSnapshot{});
    CHECK(pending->flags == 0);
    CHECK(pending->event == kFullEvent);
}

TEST_CASE("game sections: malformed decision details and version 2 before schema 25 are refused") {
    const auto bytes = state_bytes(make_game_with_decision_details().world);
    auto older = bytes;
    pat::test::store_le<std::uint32_t>(older, 0, 24);
    expect_rejected(older);

    constexpr std::size_t kDetailsAt = 4 + 4 * kDecisionRow;
    constexpr std::size_t kEventAt = kDetailsAt + 3 * kDecisionDetailRow;
    const auto reject_body_edit = [&](const auto& damage) {
        expect_rejected(
            edit_sections(bytes, [&](Sections& s) { damage(section(s, kDecisionsSection).body); }));
    };
    reject_body_edit([](auto& body) { body.pop_back(); });
    reject_body_edit([](auto& body) { body.push_back(0); });
    reject_body_edit([](auto& body) { body.assign(4, 0); });
    reject_body_edit([](auto& body) { pat::test::store_le<std::uint16_t>(body, kEventAt, 10001); });
    reject_body_edit([](auto& body) {
        pat::test::store_le<std::uint16_t>(body, kDetailsAt + kDecisionDetailRow + 2, 10001);
    });
    reject_body_edit([](auto& body) { pat::test::store_le<std::uint16_t>(body, kEventAt + 2, 0); });
    reject_body_edit([](auto& body) { pat::test::store_le<std::uint32_t>(body, kEventAt + 8, 1); });
    reject_body_edit([](auto& body) { pat::test::store_le<std::uint32_t>(body, kEventAt + 8, 0xC0000000U); });
    reject_body_edit([](auto& body) { pat::test::store_le<std::uint32_t>(body, kEventAt + 12, 1000); });
    reject_body_edit([](auto& body) {
        for (std::size_t at = kDetailsAt; at < body.size(); at += kDecisionDetailRow) {
            pat::test::store_le<std::uint16_t>(body, at, kUnknownDecisionFavor);
            pat::test::store_le<std::uint16_t>(body, at + 2, kUnknownDecisionFavor);
            pat::test::store_le<std::uint32_t>(body, at + 4, 0);
            pat::test::store_le<std::uint32_t>(body, at + 8, 0);
            pat::test::store_le<std::uint32_t>(body, at + 12, CharacterId::kInvalid);
        }
    });
}

TEST_CASE("game save: empty tables are not written, the setup always is") {
    Fixture f;
    Setup setup;
    setup.scenario_key = "m1";
    setup.start_date = f.world.today();
    setup.player = DynastyId(0);
    REQUIRE(f.world.create_game(setup, Goal::Survive));
    const auto bytes = state_bytes(f.world);
    CHECK(has_section(bytes, kSetupSection));
    CHECK(has_section(bytes, kGoalsSection));
    CHECK_FALSE(has_section(bytes, kDecisionsSection));
    CHECK_FALSE(has_section(bytes, kScoresSection));
    auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().game() == f.world.game());
    CHECK(loaded.value().compute_hash() == f.world.compute_hash());
}

TEST_CASE("game hash: every table moves part 64 and the total only") {
    Fixture f;
    World& w = f.world;
    const auto step = [&](const std::function<void()>& change) {
        const WorldHash before = w.compute_hash();
        change();
        const WorldHash after = w.compute_hash();
        CHECK(after.total != before.total);
        CHECK(after.ext[kGamePart] != 0);
        CHECK(changed_parts(before, after) == std::set<std::size_t>{kGamePart});
        pat::test::require_valid(w);
    };
    step([&] {
        Setup setup;
        setup.scenario_key = "m1";
        setup.start_date = w.today();
        setup.player = DynastyId(kPlayer);
        REQUIRE(w.create_game(setup, Goal::Survive));
    });
    f.advance(2);
    step([&] {
        GoalRow secondary;
        secondary.slot = kSecondarySlot;
        secondary.goal = Goal::Throne;
        secondary.chosen = w.today();
        REQUIRE(w.set_goal(secondary));
    });
    step([&] {
        REQUIRE(w.append_key_decision(decision(w.today(), 3, 78, 1)).outcome == DecisionOutcome::Stored);
    });
    step([&] { REQUIRE(w.set_score_snapshot({1703, DynastyId(0), 10})); });
    step([&] { REQUIRE(w.set_game_summary_shown(true)); });
}

TEST_CASE("game hash: each decision detail moves part 64 and the total") {
    const Fixture f = make_game_world();
    KeyDecision row = decision_with_details(f.world.today());
    row.after_due = row.date;
    DecisionSnapshot after;
    after.favor_x100 = kAfterFavor;
    const auto hash_with = [&](const KeyDecision& changed, const DecisionSnapshot& snapshot) {
        World w = f.world;
        const auto append = w.append_key_decision(changed);
        REQUIRE(append.outcome == DecisionOutcome::Stored);
        REQUIRE(w.complete_key_decision(append.seq, snapshot));
        return w.compute_hash();
    };
    const WorldHash base = hash_with(row, after);
    const auto check_change = [&](const KeyDecision& changed, const DecisionSnapshot& snapshot) {
        const WorldHash hash = hash_with(changed, snapshot);
        CHECK(hash.total != base.total);
        CHECK(changed_parts(base, hash) == std::set<std::size_t>{kGamePart});
    };
    KeyDecision changed = row;
    changed.before.favor_x100 = kUnknownDecisionFavor;
    check_change(changed, after);
    check_change(row, DecisionSnapshot{});
    changed = row;
    changed.event = static_cast<std::uint32_t>(kFullEvent);
    check_change(changed, after);
    changed = row;
    changed.chronicle_param = events::chronicle_event_param(kEventTemplate + 1);
    check_change(changed, after);
    changed = row;
    changed.chronicle_second = CharacterId{};
    check_change(changed, after);
}

TEST_CASE("game save: the schema-16 fixture moves its two listed players into GameSetup") {
    const auto file = read_file(fixture_path("dynasty_v16_players.psv"));
    REQUIRE(file.has_value());
    auto loaded = deserialize_save(file.value());
    REQUIRE(loaded.has_value());
    const World& world = loaded.value().world;
    CHECK(loaded.value().summary.state_schema == 16);
    // The list was {2, 1}: the smallest id plays, the other is dropped; the list itself is empty.
    REQUIRE(has_game(world));
    const Setup& s = world.game().setup;
    CHECK(s.player == DynastyId(1));
    CHECK(s.scenario_key == "m1");  // from the summary of the file
    CHECK(s.start_date == world.today());
    CHECK(s.status == GameStatus::Running);
    CHECK(s.end_reason == EndReason::None);
    CHECK(s.next_decision_seq == 1);
    CHECK(s.custom == CustomTexts{});
    REQUIRE(world.game().goals.size() == 1);
    CHECK(world.game().goals.front().goal == Goal::Survive);
    CHECK(world.game().goals.front().state == GoalState::Active);
    CHECK(is_player(world, DynastyId(1)));
    CHECK_FALSE(is_player(world, DynastyId(2)));
    CHECK(events::player_list_empty(world.event_state().meta));
    CHECK(world.event_state().meta.frequency_permille == 750);
    pat::test::require_valid(world);

    // main 98a930b, schema 16 (generate_dynasty_v16_players.md): every part but the event meta (the list
    // is gone) and the new game part is the same; the total moves with them (expected_hashes.txt).
    const WorldHash hash = world.compute_hash();
    CHECK(hash.calendar == 3340787196472229409ULL);
    CHECK(hash.characters == 2340886331387596249ULL);
    CHECK(hash.ext[0] == 12478008331234465636ULL);
    CHECK(hash.ext[1] == 12845124575769748170ULL);
    CHECK(hash.ext[5] == 12831034936493074026ULL);
    CHECK(hash.ext[kEventMetaPart] != 6372939938032661703ULL);
    CHECK(hash.ext[kEventMetaPart] != 0);  // the frequency stays
    CHECK(hash.ext[kGamePart] != 0);
    CHECK(hash.total != 10674019082467169294ULL);

    // Saved again it is a file of the current schema with the same state; its round-trip is byte-stable.
    const auto saved = serialize_save(world);
    const auto again = deserialize_save(saved);
    REQUIRE(again.has_value());
    CHECK(again.value().summary.state_schema == World::kStateSchema);
    CHECK(again.value().summary.player_dynasty == 1);
    CHECK(again.value().world.compute_hash() == hash);
    CHECK(serialize_save(again.value().world) == saved);
}

TEST_CASE("game save: the migration names the scenario of the summary, or legacy without a valid one") {
    const Fixture f = make_event_meta_world();
    const std::array<DynastyId, 1> players{DynastyId(2)};
    const auto bytes = schema16_with_players(f.world, players);
    const auto key_of = [&](std::string_view scenario) {
        auto loaded = load_with_scenario(bytes, scenario);
        REQUIRE(loaded.has_value());
        CHECK(loaded.value().game().setup.player == DynastyId(2));
        return loaded.value().game().setup.scenario_key;
    };
    CHECK(key_of("m1") == "m1");
    CHECK(key_of("dynasty") == "dynasty");
    CHECK(key_of("") == "legacy");
    CHECK(key_of("Bad Key") == "legacy");
    auto plain = load_state(bytes);  // World::load_state(in) knows no summary
    REQUIRE(plain.has_value());
    CHECK(plain.value().game().setup.scenario_key == "legacy");
}

TEST_CASE("game save: a listed house that died out migrates to a lost game") {
    const Fixture f = make_event_meta_world();
    const std::array<DynastyId, 1> players{DynastyId(kGone)};
    auto loaded = load_with_scenario(schema16_with_players(f.world, players), "m1");
    REQUIRE(loaded.has_value());
    const Setup& s = loaded.value().game().setup;
    CHECK(s.player == DynastyId(kGone));
    CHECK(s.status == GameStatus::Lost);
    CHECK(s.end_reason == EndReason::Extinction);
    CHECK(s.end_date == loaded.value().today());
    pat::test::require_valid(loaded.value());
}

TEST_CASE("game save: an empty list migrates to the observer, a listed unknown house is refused") {
    const Fixture f = make_event_meta_world();
    auto none = load_with_scenario(schema16_with_players(f.world, {}), "m1");
    REQUIRE(none.has_value());
    CHECK(none.value().game() == State{});
    CHECK(none.value().compute_hash() == f.world.compute_hash());
    const std::array<DynastyId, 1> unknown{DynastyId(9)};
    auto bad = load_with_scenario(schema16_with_players(f.world, unknown), "m1");
    CHECK_FALSE(bad.has_value());
}

TEST_CASE("game save: a schema-17 file may not list players in section 48") {
    const Fixture f = make_event_meta_world();
    const std::array<DynastyId, 1> players{DynastyId(0)};
    auto bytes = schema16_with_players(f.world, players);
    pat::test::store_le<std::uint32_t>(bytes, 0, World::kStateSchema);
    expect_rejected(bytes);
}

TEST_CASE("game save: the summary takes the player, the goal and the status from GameSetup") {
    const Fixture observer;
    const SaveSummary none = summary_from_world(observer.world);
    CHECK(none.player_dynasty == kNoPlayerDynasty);
    CHECK(none.goal_key.empty());
    CHECK_FALSE(none.goal_progress_ppm.has_value());
    CHECK(none.game_status == 0);
    CHECK(none.custom_house.empty());
    CHECK(none.custom_house_genitive.empty());
    auto observer_file = deserialize_save(serialize_save(observer.world));
    REQUIRE(observer_file.has_value());
    CHECK(observer_file.value().summary.game_status == 0);

    Fixture f = make_game_world();
    const SaveSummary summary = summary_from_world(f.world);
    CHECK(summary.player_dynasty == kPlayer);
    CHECK(summary.goal_key == "office");
    CHECK(summary.goal_progress_ppm == 250'000U);
    CHECK(summary.game_status == static_cast<std::uint8_t>(GameStatus::Running));
    const auto file = serialize_save(f.world);
    const auto info = read_save_summary(file);
    REQUIRE(info.has_value());
    REQUIRE(info.value().summary.has_value());
    CHECK(*info.value().summary == summary);

    CHECK(goal_key(Goal::Survive) == "survive");
    CHECK(goal_key(Goal::Score) == "score");
    CHECK(goal_key(Goal::Throne) == "throne");
    CHECK(goal_key(Goal::Sandbox) == "sandbox");
    CHECK(goal_key(static_cast<Goal>(0)).empty());
}

TEST_CASE("game save: the summary key 29 is read strictly") {
    const Fixture f = make_game_world();
    SaveSummary summary = summary_from_world(f.world);
    for (const std::uint8_t status : {std::uint8_t{1}, std::uint8_t{5}}) {
        summary.game_status = status;
        const auto info = read_save_summary(serialize_save(f.world, {}, summary));
        REQUIRE(info.has_value());
        CHECK(info.value().summary->game_status == status);
    }
    summary.game_status = 6;  // out of range: not written
    const auto info = read_save_summary(serialize_save(f.world, {}, summary));
    REQUIRE(info.has_value());
    CHECK(info.value().summary->game_status == 0);
}

TEST_CASE("game save: a file of the previous schema cannot hold a game section") {
    const auto bytes = state_bytes(make_game_world().world);
    auto older = bytes;
    pat::test::store_le<std::uint32_t>(older, 0, 16);
    expect_rejected(older);
    for (const std::uint16_t id : kGameSections) {
        CAPTURE(id);
        auto one = edit_sections(bytes, [id](Sections& s) {
            std::erase_if(s.rows,
                          [id](const pat::test::Section& row) { return row.id >= 84 && row.id != id; });
        });
        pat::test::store_le<std::uint32_t>(one, 0, 16);
        expect_rejected(one);
    }
}

TEST_CASE("game save: game sections in a world without dynasty mode are refused") {
    World plain(start_day(), 3);
    for (std::uint32_t i = 0; i < 4; ++i) {
        REQUIRE(plain.create_dynasty(StringId(170 + i)) == DynastyId(i));
    }
    const auto game_bytes = state_bytes(make_game_world().world);
    auto game_sections = sections_of(game_bytes);
    const auto plain_bytes = state_bytes(plain);
    REQUIRE(load_state(plain_bytes).has_value());
    const pat::test::Section setup = section(game_sections, kSetupSection);
    expect_rejected(edit_sections(plain_bytes, [&](Sections& s) { s.rows.push_back(setup); }));
}

TEST_CASE("game sections: version, length, counts, order and repeats are checked before use") {
    const auto bytes = state_bytes(make_game_world().world);
    for (const std::uint16_t id : kGameSections) {
        CAPTURE(id);
        expect_rejected(edit_sections(bytes, [id](Sections& s) { section(s, id).version = 3; }));
        expect_rejected(edit_sections(bytes, [id](Sections& s) { section(s, id).body.push_back(0); }));
        expect_rejected(edit_sections(bytes, [id](Sections& s) { section(s, id).body.pop_back(); }));
        expect_rejected(edit_sections(bytes, [id](Sections& s) { section(s, id).body.clear(); }));
    }
    // inflated counts
    for (const std::uint16_t id : {kGoalsSection, kDecisionsSection, kScoresSection}) {
        CAPTURE(id);
        expect_rejected(edit_sections(bytes, [id](Sections& s) {
            pat::test::store_le<std::uint32_t>(section(s, id).body, 0, 0xFFFFFFFFU);
        }));
    }
    // a third goal row, rows out of order or repeated
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kGoalsSection).body;
        pat::test::store_le<std::uint32_t>(body, 0, 3);
        body.insert(body.end(), body.end() - kGoalRow, body.end());
    }));
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kGoalsSection).body;
        std::swap_ranges(body.begin() + 4, body.begin() + 4 + kGoalRow, body.begin() + 4 + kGoalRow);
    }));
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kDecisionsSection).body;
        std::copy(body.begin() + 4, body.begin() + 8, body.begin() + 4 + kDecisionRow);  // seq repeated
    }));
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kScoresSection).body;
        std::swap_ranges(body.begin() + 4, body.begin() + 4 + kScoreRow, body.begin() + 4 + 3 * kScoreRow);
    }));
    // a section repeated
    expect_rejected(edit_sections(bytes, [](Sections& s) { s.rows.push_back(section(s, kScoresSection)); }));
}

TEST_CASE("game sections: unknown enumerations, texts and references a file may not carry are refused") {
    const auto bytes = state_bytes(make_game_world().world);
    constexpr std::size_t kKeyAt = 1;                    // u8 length of the scenario key
    constexpr std::size_t kStartAt = kKeyAt + 1 + 2;     // after "m1"
    constexpr std::size_t kPlayerAt = kStartAt + 4;      // u32
    constexpr std::size_t kStatusAt = kPlayerAt + 4;     // u8 status, u8 end reason
    constexpr std::size_t kFlagsAt = kStatusAt + 2 + 8;  // u8 flags, u8 goal changes
    constexpr std::size_t kSeqAt = kFlagsAt + 2 + 4;     // u32 next_decision_seq
    constexpr std::size_t kSurnameAt = kSeqAt + 4;       // u8 length of the surname
    const std::array<std::function<void(Sections&)>, 16> damage{
        [](Sections& s) { section(s, kSetupSection).body[0] = 0; },  // present 0 with a setup
        [](Sections& s) { section(s, kSetupSection).body[0] = 2; },
        [](Sections& s) { section(s, kSetupSection).body[kKeyAt + 1] = 'M'; },  // a bad scenario key
        [](Sections& s) { section(s, kSetupSection).body[kKeyAt] = 40; },       // longer than 32 bytes
        [](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, kSetupSection).body, kPlayerAt, 9); },
        [](Sections& s) { section(s, kSetupSection).body[kStatusAt] = 0; },
        [](Sections& s) { section(s, kSetupSection).body[kStatusAt] = 6; },
        [](Sections& s) { section(s, kSetupSection).body[kStatusAt + 1] = 4; },
        [](Sections& s) { section(s, kSetupSection).body[kFlagsAt] = 0x80; },
        [](Sections& s) { section(s, kSetupSection).body[kFlagsAt] = 0; },  // texts without the founded flag
        [](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, kSetupSection).body, kSeqAt, 1); },
        [](Sections& s) { section(s, kSetupSection).body[kSurnameAt + 1] = 0x01; },  // a control character
        [](Sections& s) { section(s, kGoalsSection).body[4] = 2; },                  // slot 2
        [](Sections& s) { section(s, kGoalsSection).body[4 + 1] = 6; },              // goal 6
        [](Sections& s) { section(s, kGoalsSection).body[4 + 2] = 4; },              // goal state 4
        [](Sections& s) {  // a snapshot of an unknown house
            pat::test::store_le<std::uint32_t>(section(s, kScoresSection).body, 4 + 2, 9);
        },
    };
    for (std::size_t i = 0; i < damage.size(); ++i) {
        CAPTURE(i);
        expect_rejected(edit_sections(bytes, damage[i]));
    }
    // a decision without a tag, with weight 0 and with seq 0
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        pat::test::store_le<std::uint16_t>(section(s, kDecisionsSection).body, 4 + 8, 0);
    }));
    expect_rejected(
        edit_sections(bytes, [](Sections& s) { section(s, kDecisionsSection).body[4 + 19] = 0; }));
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        pat::test::store_le<std::uint32_t>(section(s, kDecisionsSection).body, 4, 0);
    }));
    // the setup without the goals (GS-4: a game has a primary goal)
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        std::erase_if(s.rows, [](const pat::test::Section& row) { return row.id == kGoalsSection; });
    }));
    // goals without the setup (GS-1)
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        std::erase_if(s.rows, [](const pat::test::Section& row) { return row.id == kSetupSection; });
    }));
}

TEST_CASE("game sections: no prefix and no flipped byte crashes the loader") {
    const auto bytes = state_bytes(make_game_world().world);
    for (std::size_t length = 0; length < bytes.size(); ++length) {
        CHECK_FALSE(load_state(std::span<const std::uint8_t>(bytes).first(length)).has_value());
    }
    std::size_t checked = 0;
    std::size_t total = 0;
    for (const std::uint16_t id : kGameSections) {
        CAPTURE(id);
        const std::size_t body_size = [&] {
            auto copy = sections_of(bytes);
            return section(copy, id).body.size();
        }();
        total += body_size;
        for (std::size_t at = 0; at < body_size; ++at) {
            for (const std::uint8_t mask : {std::uint8_t{0x01}, std::uint8_t{0x80}, std::uint8_t{0xFF}}) {
                const auto damaged =
                    edit_sections(bytes, [&](Sections& s) { section(s, id).body[at] ^= mask; });
                auto result = load_state(damaged);
                if (result.has_value()) {
                    CHECK(result.value().check_invariants().empty());  // accepted only if still a valid world
                }
                ++checked;
            }
        }
    }
    CHECK(checked == 3 * total);
}

TEST_CASE("game save: a load in the middle of the game continues like the original") {
    const World original = make_game_world().world;
    const std::vector<Command> none;
    Simulation continuous(original);
    continuous.restore_state(original, none);
    auto loaded = deserialize_save(serialize_save(original, none));
    REQUIRE(loaded.has_value());
    Simulation resumed(std::move(loaded.value().world));
    resumed.restore_state(resumed.world(), loaded.value().pending_internal);
    for (int day = 0; day < 40; ++day) {
        (void)continuous.tick();
        (void)resumed.tick();
        REQUIRE(continuous.world().compute_hash() == resumed.world().compute_hash());
    }
    CHECK(state_bytes(continuous.world()) == state_bytes(resumed.world()));
    CHECK(resumed.world().game() == continuous.world().game());
    pat::test::require_valid(resumed.world());
}
