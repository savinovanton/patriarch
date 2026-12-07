// E17-T03: save, migration and hash of the dynasty AI (docs/dev/ai-model.md section 15): sections 104..109,
// hash parts 58..61, schema 19, the schema-18 fixture and the schema-19 fixture with every table filled,
// damaged sections, every prefix and flipped byte, the sizes of the sections and a load in the middle of a
// frame that continues like the original run.

#include "pat/core/bytes.hpp"
#include "pat/core/fixed.hpp"
#include "pat/sim/ai/tables.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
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
using namespace pat::sim::ai;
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

constexpr std::uint16_t kMetaSection = 104;
constexpr std::uint16_t kAgentsSection = 105;
constexpr std::uint16_t kGoalsSection = 106;
constexpr std::uint16_t kFramesSection = 107;
constexpr std::uint16_t kCooldownsSection = 108;
constexpr std::uint16_t kLogSection = 109;
constexpr std::array<std::uint16_t, 6> kAiSections{
    kMetaSection, kAgentsSection, kGoalsSection, kFramesSection, kCooldownsSection, kLogSection};
constexpr std::size_t kAgentsPart = 58;
constexpr std::size_t kGoalsPart = 59;
constexpr std::size_t kFramesPart = 60;
constexpr std::size_t kLogPart = 61;

// Row widths of ai-model.md section 15.1.
constexpr std::size_t kMetaBytes = 31;
constexpr std::size_t kAgentRow = 48;
constexpr std::size_t kGoalRow = 22;
constexpr std::size_t kFrameRow = 50;
constexpr std::size_t kCooldownRow = 17;
constexpr std::size_t kLogRecord = 47;

constexpr std::uint32_t kHouses = 4;
constexpr std::uint32_t kPlayer = 3;

Date today() {
    return Date::from_ymd(1707, 10, 9);
}

CharacterId person(World& world, std::uint32_t dynasty) {
    CharacterInit init;
    init.dynasty = DynastyId(dynasty);
    init.sex = Sex::Male;
    init.birth_date = Date::from_ymd(1670, 1, 1);
    const CharacterId id = world.create_character(init);
    REQUIRE(id.valid());
    return id;
}

World make_plain_world(std::uint32_t houses = kHouses) {
    World world(today(), 1707);
    REQUIRE(world.enable_dynasty_mode());
    for (std::uint32_t i = 0; i < houses; ++i) {
        REQUIRE(world.create_dynasty(StringId(100 + i)) == DynastyId(i));
        (void)person(world, i);  // a house without a member is extinct
    }
    for (std::uint32_t i = 0; i < kHouses; ++i) {
        REQUIRE(world.create_province(StringId(2000 + i), DynastyId(i % houses), Fixed32::from_int(100)) ==
                ProvinceId(i));
    }
    return world;
}

Agent agent(std::uint32_t dynasty) {
    Agent row;
    row.dynasty = DynastyId(dynasty);
    row.due = today() + 7;
    return row;
}

LogEntry log_row(std::uint32_t dynasty, int utility) {
    LogEntry row;
    row.dynasty = DynastyId(dynasty);
    row.date = today();
    row.goal = 2;
    row.outcome = Outcome::Issued;
    row.reason = 7;
    row.tag = 66;
    row.object = object_key(ObjKind::Province, 1);
    row.utility = utility;
    row.top = {TopTerm{1, 300}, TopTerm{2, -50}, TopTerm{3, 10}};
    row.wu = 40;
    row.ap = 3;
    return row;
}

struct Fixture {
    World world = make_plain_world();
    CharacterId lord;  // alive; the commitment of house 0
    CharacterId rival;
};

/// Every table of the AI filled: the meta with counters, four agents (a promoted one, the player's house in
/// the Player mode), goals with a bias, a frame in the middle of a pass, cooldowns of two agents, a full
/// ring of 64 records after 70 appended, a short ring and one more.
Fixture make_ai_world() {
    Fixture f;
    World& w = f.world;
    pat::test::start_game(w, DynastyId(kPlayer));
    f.lord = CharacterId(1);  // the member of house 1 (the persons are created one per house)
    f.rival = CharacterId(2);
    REQUIRE(w.is_alive(f.lord));
    REQUIRE(w.is_alive(f.rival));
    REQUIRE(w.enable_ai(Difficulty::Ruthless, kExplainFull));
    REQUIRE(w.set_ai_wu_carry(1200));

    Agent a0 = agent(0);
    a0.base_tier = 3;
    a0.tier = 3;
    a0.archetype = Archetype::Ambitious;
    a0.ap = 20;
    a0.ap_month = Date::from_ymd(1707, 10, 1);
    a0.due = today() + 3;
    a0.last_pass = today() - 4;
    a0.last_command = today() - 10;
    a0.commit_goal = 2;
    a0.commit_object = object_key(ObjKind::Person, f.lord.value());
    a0.commit_since = today() - 30;
    a0.commit_utility = 700;
    REQUIRE(w.set_ai_agent(a0));

    Agent a1 = agent(1);
    a1.base_tier = 3;
    a1.tier = 1;
    a1.tier_until = today() + 20;
    a1.archetype = Archetype::Steward;
    a1.ap = 9;
    a1.ap_month = Date::from_ymd(1707, 10, 1);
    a1.due = today() - 1;
    a1.last_pass = today() - 9;
    REQUIRE(w.set_ai_agent(a1));

    Agent a2 = agent(2);
    a2.base_tier = 2;
    a2.tier = 2;
    a2.archetype = Archetype::Loyalist;
    REQUIRE(w.set_ai_agent(a2));

    Agent a3 = agent(kPlayer);
    a3.mode = HouseAiMode::Player;
    a3.base_tier = 1;
    a3.tier = 1;
    a3.archetype = Archetype::Steward;
    REQUIRE(w.set_ai_agent(a3));

    for (const GoalKind kind : {GoalKind::GainOffice, GoalKind::SecureLine, GoalKind::GrowWealth}) {
        Goal goal;
        goal.dynasty = DynastyId(0);
        goal.goal = kind;
        goal.utility = 400 - 100 * static_cast<int>(kind);
        goal.flags = kind == GoalKind::SecureLine ? (kGoalCurrent | kGoalCommitted) : 0;
        goal.held_since = kind == GoalKind::SecureLine ? today() - 30 : kNoDate;
        if (kind == GoalKind::GrowWealth) {
            goal.bias_pm = 200;
            goal.bias_until = today() + 30;
        }
        REQUIRE(w.set_ai_goal(goal));
    }
    Goal other;
    other.dynasty = DynastyId(2);
    other.goal = GoalKind::KeepOrder;
    other.utility = -250;
    REQUIRE(w.set_ai_goal(other));

    Frame frame;
    frame.dynasty = DynastyId(1);
    frame.started = today() - 2;
    frame.pass_seed = 0x0123456789ABCDEFULL;
    frame.goal_index = 1;
    frame.goals = {1, 2};
    frame.planner = PlannerId::Court;
    frame.step = 5;
    frame.cursor = object_key(ObjKind::Person, f.lord.value());
    frame.best_key = object_key(ObjKind::Person, f.rival.value());
    frame.best_score = 350;
    frame.best_tag = 66;
    frame.wu_spent = 120;
    frame.ap_reserved = 2;
    REQUIRE(w.set_ai_frame(frame));

    const auto cooldown = [&](std::uint32_t house, GoalKind goal, std::uint64_t object, int days) {
        Cooldown row;
        row.dynasty = DynastyId(house);
        row.goal = goal;
        row.object = object;
        row.until = today() + days;
        REQUIRE(w.set_ai_cooldown(row));
    };
    cooldown(0, GoalKind::GainOffice, object_key(ObjKind::Person, f.rival.value()), 10);
    cooldown(0, GoalKind::GainOffice, object_key(ObjKind::Province, 2), 20);
    cooldown(0, GoalKind::SecureLine, object_key(ObjKind::Dynasty, 1), 5);
    cooldown(2, GoalKind::GrowWealth, object_key(ObjKind::Offer, 77), 365);

    for (int i = 0; i < 70; ++i) {
        REQUIRE(w.append_ai_log(log_row(0, 100 + i)).has_value());
    }
    for (int i = 0; i < 3; ++i) {
        REQUIRE(w.append_ai_log(log_row(1, -100 - i)).has_value());
    }
    for (int i = 0; i < 2; ++i) {
        REQUIRE(w.append_ai_log(log_row(kPlayer, i)).has_value());
    }
    REQUIRE(w.set_ai_counters(5, 2, 300, 40));

    pat::test::require_valid(w);
    return f;
}

bool has_section(const std::vector<std::uint8_t>& bytes, std::uint16_t id) {
    const Sections sections = sections_of(bytes);
    return std::ranges::any_of(sections.rows, [id](const pat::test::Section& row) { return row.id == id; });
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

void check_resume(const World& original) {
    const std::vector<Command> none;
    Simulation continuous(original);
    continuous.restore_state(original, none);
    auto loaded = deserialize_save(serialize_save(original, none));
    REQUIRE(loaded.has_value());
    Simulation resumed(std::move(loaded.value().world));
    resumed.restore_state(resumed.world(), loaded.value().pending_internal);
    for (int day = 0; day < 3; ++day) {
        (void)continuous.tick();
        (void)resumed.tick();
        REQUIRE(continuous.world().compute_hash() == resumed.world().compute_hash());
    }
    CHECK(state_bytes(continuous.world()) == state_bytes(resumed.world()));
    CHECK(resumed.world().ai() == continuous.world().ai());
}

}  // namespace

TEST_CASE("ai save: a world without the AI writes nothing and hashes as before") {
    const World world = make_plain_world();
    const auto bytes = state_bytes(world);
    for (const std::uint16_t id : kAiSections) {
        CHECK_FALSE(has_section(bytes, id));
    }
    const WorldHash hash = world.compute_hash();
    for (std::size_t part = kAgentsPart; part <= kLogPart + 2; ++part) {
        CHECK(hash.ext[part] == 0);
    }
    // The file of the previous schema is the same bytes with the older schema word.
    auto older = bytes;
    pat::test::store_le<std::uint32_t>(older, 0, 18);
    auto loaded = load_state(older);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().compute_hash() == hash);
    CHECK(loaded.value().ai() == State{});
    CHECK_FALSE(loaded.value().ai_enabled());
    CHECK(state_bytes(loaded.value()) == bytes);
    CHECK(World::kStateSchema >= 19);
}

TEST_CASE("ai save: an enabled AI without any row saves only the meta") {
    World world = make_plain_world();
    REQUIRE(world.enable_ai(Difficulty::Friendly, kAllowPlayerAutopilot));
    const auto bytes = state_bytes(world);
    for (const std::uint16_t id : kAiSections) {
        CAPTURE(id);
        CHECK(has_section(bytes, id) == (id == kMetaSection));
    }
    auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().ai_enabled());
    CHECK(loaded.value().ai().meta.difficulty == Difficulty::Friendly);
    CHECK(loaded.value().ai().meta.started_on == today());
    CHECK(loaded.value().compute_hash() == world.compute_hash());
    CHECK(world.compute_hash().ext[kAgentsPart] != 0);
    CHECK(world.compute_hash().ext[kGoalsPart] == 0);
    CHECK(world.compute_hash().ext[kFramesPart] == 0);
    CHECK(world.compute_hash().ext[kLogPart] == 0);
    CHECK(state_bytes(loaded.value()) == bytes);
}

TEST_CASE("ai save: every table round-trips with its hash, also through the container") {
    const Fixture f = make_ai_world();
    const auto bytes = state_bytes(f.world);
    auto sections = sections_of(bytes);
    for (const std::uint16_t id : kAiSections) {
        CAPTURE(id);
        REQUIRE(has_section(bytes, id));
        CHECK(section(sections, id).version == 1);
    }
    CHECK(section(sections, kMetaSection).body.size() == kMetaBytes);
    CHECK(section(sections, kAgentsSection).body.size() == 4 + 4 * kAgentRow);
    CHECK(section(sections, kGoalsSection).body.size() == 4 + 4 * kGoalRow);
    CHECK(section(sections, kFramesSection).body.size() == 4 + kFrameRow);
    CHECK(section(sections, kCooldownsSection).body.size() == 4 + 4 * kCooldownRow);
    // three groups: a full ring of 64, three records and two
    CHECK(section(sections, kLogSection).body.size() == 4 + 3 * (4 + 1) + (64 + 3 + 2) * kLogRecord);
    CHECK(f.world.ai().meta.next_log_seq == 76);
    CHECK(f.world.ai_log_of(DynastyId(0)).size() == 64);
    CHECK(f.world.ai_log_of(DynastyId(0)).front().seq == 7);

    const WorldHash hash = f.world.compute_hash();
    for (std::size_t part = kAgentsPart; part <= kLogPart; ++part) {
        CHECK(hash.ext[part] != 0);
    }
    CHECK(hash.ext[kLogPart + 1] == 0);  // 62 and 63 are reserved

    auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().ai() == f.world.ai());
    CHECK(loaded.value().compute_hash() == hash);
    CHECK(state_bytes(loaded.value()) == bytes);
    CHECK(house_ai_mode(loaded.value(), DynastyId(kPlayer)) == HouseAiMode::Player);
    CHECK(loaded.value().find_ai_frame(DynastyId(1)) != nullptr);
    pat::test::require_valid(loaded.value());

    const auto file = serialize_save(f.world);
    auto from_file = deserialize_save(file);
    REQUIRE(from_file.has_value());
    CHECK(from_file.value().summary.state_schema == World::kStateSchema);
    CHECK(from_file.value().world.ai() == f.world.ai());
    CHECK(serialize_save(from_file.value().world) == file);
}

TEST_CASE("ai hash: every writer moves its own part and the total, nothing else") {
    const Fixture f = make_ai_world();
    const WorldHash before = f.world.compute_hash();
    const auto moved = [&](const std::function<void(World&)>& change) {
        World world = f.world;
        change(world);
        pat::test::require_valid(world);
        const WorldHash after = world.compute_hash();
        CHECK(after.total != before.total);
        return changed_parts(before, after);
    };
    using Parts = std::set<std::size_t>;

    // The meta lies in part 58 with the agents.
    CHECK(moved([](World& w) { REQUIRE(w.set_ai_wu_carry(1201)); }) == Parts{kAgentsPart});
    CHECK(moved([](World& w) { REQUIRE(w.set_ai_options(Difficulty::Friendly, kExplainFull)); }) ==
          Parts{kAgentsPart});
    CHECK(moved([](World& w) { REQUIRE(w.set_ai_counters(6, 2, 300, 40)); }) == Parts{kAgentsPart});

    // Every column of an agent is in the part 58.
    const std::vector<std::function<void(Agent&)>> columns{
        [](Agent& a) { a.mode = HouseAiMode::Background; },
        [](Agent& a) {
            a.tier = 2;
            a.tier_until = today() + 9;
        },
        [](Agent& a) { a.archetype = Archetype::Loyalist; },
        [](Agent& a) { a.ap = 21; },
        [](Agent& a) { a.ap_month = Date::from_ymd(1707, 9, 1); },
        [](Agent& a) { a.due = today() + 4; },
        [](Agent& a) { a.last_pass = today() - 5; },
        [](Agent& a) { a.last_command = today() - 11; },
        [](Agent& a) { a.commit_goal = 3; },
        [](Agent& a) { a.commit_object = object_key(ObjKind::Province, 1); },
        [](Agent& a) { a.commit_since = today() - 31; },
        [](Agent& a) { a.commit_utility = 701; },
    };
    // The agent of house 0 carries the commitment. The kind has no other value in M1 (the commands refuse
    // them) and so no case here; the base tier is the one of house 2.
    for (std::size_t i = 0; i < columns.size(); ++i) {
        CAPTURE(i);
        CHECK(moved([&](World& w) {
                  Agent row = *w.find_ai_agent(DynastyId(0));
                  columns[i](row);
                  REQUIRE(w.set_ai_agent(row));
              }) == Parts{kAgentsPart});
    }

    CHECK(moved([](World& w) {
              Agent row = *w.find_ai_agent(DynastyId(1));  // the promoted one
              row.tier_until = today() + 21;
              REQUIRE(w.set_ai_agent(row));
          }) == Parts{kAgentsPart});
    CHECK(moved([](World& w) {
              Agent row = *w.find_ai_agent(DynastyId(2));
              row.base_tier = 3;
              row.tier_until = today() + 9;
              REQUIRE(w.set_ai_agent(row));
          }) == Parts{kAgentsPart});

    // Goals and cooldowns share part 59.
    CHECK(moved([](World& w) {
              Goal row = *w.find_ai_goal(DynastyId(0), GoalKind::GainOffice);
              row.utility += 1;
              REQUIRE(w.set_ai_goal(row));
          }) == Parts{kGoalsPart});
    CHECK(moved([](World& w) {
              Goal row = *w.find_ai_goal(DynastyId(0), GoalKind::GrowWealth);
              row.bias_until = row.bias_until + 1;
              REQUIRE(w.set_ai_goal(row));
          }) == Parts{kGoalsPart});
    CHECK(moved([&](World& w) {
              Cooldown row =
                  *w.find_ai_cooldown(DynastyId(2), GoalKind::GrowWealth, object_key(ObjKind::Offer, 77));
              row.until = row.until + 1;
              REQUIRE(w.set_ai_cooldown(row));
          }) == Parts{kGoalsPart});
    // The frame is part 60 alone.
    CHECK(moved([](World& w) {
              Frame row = *w.find_ai_frame(DynastyId(1));
              row.step += 1;
              REQUIRE(w.set_ai_frame(row));
          }) == Parts{kFramesPart});
    CHECK(moved([](World& w) {
              Frame row = *w.find_ai_frame(DynastyId(1));
              row.ap_reserved = 3;
              REQUIRE(w.set_ai_frame(row));
          }) == Parts{kFramesPart});
    // A record moves the ring (61) and the counter of the meta (58).
    CHECK(moved([](World& w) { REQUIRE(w.append_ai_log(log_row(2, 5)).has_value()); }) ==
          Parts{kAgentsPart, kLogPart});

    // Emptying a table returns its part to 0 and drops its section.
    World no_frame = f.world;
    REQUIRE(no_frame.clear_ai_frame(DynastyId(1)));
    CHECK(no_frame.compute_hash().ext[kFramesPart] == 0);
    CHECK_FALSE(has_section(state_bytes(no_frame), kFramesSection));
    // Part 59 keeps standing while one of its two sections has rows.
    World no_cooldowns = f.world;
    for (const Cooldown& row : std::vector<Cooldown>(f.world.ai().cooldowns)) {
        REQUIRE(no_cooldowns.remove_ai_cooldown(row.dynasty, row.goal, row.object));
    }
    CHECK_FALSE(has_section(state_bytes(no_cooldowns), kCooldownsSection));
    CHECK(no_cooldowns.compute_hash().ext[kGoalsPart] != 0);
}

TEST_CASE("ai hash: the same bytes in two sections of one part do not collide") {
    // A goal row and a cooldown row hash under part 59 with their section ids in front.
    World with_goal = make_plain_world();
    REQUIRE(with_goal.enable_ai(Difficulty::Realistic, 0));
    REQUIRE(with_goal.set_ai_agent(agent(0)));
    World with_cooldown = with_goal;
    Goal goal;
    goal.dynasty = DynastyId(0);
    goal.goal = GoalKind::GainOffice;
    REQUIRE(with_goal.set_ai_goal(goal));
    Cooldown cooldown;
    cooldown.dynasty = DynastyId(0);
    cooldown.goal = GoalKind::GainOffice;
    cooldown.object = object_key(ObjKind::Offer, 1);
    cooldown.until = today() + 5;
    REQUIRE(with_cooldown.set_ai_cooldown(cooldown));
    CHECK(with_goal.compute_hash().ext[kGoalsPart] != with_cooldown.compute_hash().ext[kGoalsPart]);
}

TEST_CASE("ai save: the schema-18 fixture still loads with the same hash and no AI") {
    const auto file = read_file(fixture_path("18/m1_seed7_day365.psv"));
    REQUIRE(file.has_value());
    auto loaded = deserialize_save(file.value());
    REQUIRE(loaded.has_value());
    const World& world = loaded.value().world;
    CHECK(loaded.value().summary.state_schema == 18);
    const WorldHash hash = world.compute_hash();
    // main 2f1f9ae, schema 18 (tests/data/saves/README.md): the M1 scenario after a year
    CHECK(hash.total == 0x7255b74200c4c61bULL);
    CHECK(hash.total == loaded.value().summary.world_hash);
    for (std::size_t part = kAgentsPart; part <= kLogPart + 2; ++part) {
        CHECK(hash.ext[part] == 0);
    }
    CHECK(world.ai() == State{});
    CHECK_FALSE(world.ai_enabled());
    pat::test::require_valid(world);
    // Saved again it is a file of the current schema with the same state; its round-trip is byte-stable.
    const auto saved = serialize_save(world);
    const auto again = deserialize_save(saved);
    REQUIRE(again.has_value());
    CHECK(again.value().summary.state_schema == World::kStateSchema);
    CHECK(again.value().world.compute_hash() == hash);
    CHECK(serialize_save(again.value().world) == saved);
}

TEST_CASE("ai save: the schema-18 file of the armies still loads without the AI") {
    const auto file = read_file(fixture_path("dynasty_v18_army.psv"));
    REQUIRE(file.has_value());
    auto loaded = deserialize_save(file.value());
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().summary.state_schema == 18);
    CHECK(loaded.value().world.ai() == State{});
    CHECK(loaded.value().world.army_enabled());
}

// Deliberate regeneration of the schema-19 fixture (only when the layout changes on purpose, with a new
// schema): PAT_REGEN_SAVE_FIXTURES=1 patriarch_tests -tc="ai save: regenerate*". Prints the hashes to paste
// into the next test. After the next schema bump the file is historical and is never regenerated.
TEST_CASE("ai save: regenerate the schema-19 fixture (only with PAT_REGEN_SAVE_FIXTURES=1)") {
    if (std::getenv("PAT_REGEN_SAVE_FIXTURES") == nullptr) {
        return;
    }
    const Fixture f = make_ai_world();
    REQUIRE(write_file_atomic(fixture_path("dynasty_v19_ai.psv"), serialize_save(f.world)).has_value());
    const WorldHash hash = f.world.compute_hash();
    std::printf("total=%" PRIu64 "\n", hash.total);
    for (std::size_t part = kAgentsPart; part <= kLogPart; ++part) {
        std::printf("ext[%zu]=%" PRIu64 "\n", part, hash.ext[part]);
    }
}

TEST_CASE("ai save: the schema-19 fixture keeps its state and hash") {
    const auto file = read_file(fixture_path("dynasty_v19_ai.psv"));
    REQUIRE(file.has_value());
    auto loaded = deserialize_save(file.value());
    REQUIRE(loaded.has_value());
    const World& world = loaded.value().world;
    CHECK(loaded.value().summary.state_schema == 19);
    const Fixture f = make_ai_world();
    CHECK(world.ai() == f.world.ai());
    CHECK(state_bytes(world) == state_bytes(f.world));
    const WorldHash hash = world.compute_hash();
    CHECK(hash == f.world.compute_hash());
    // E17-T03, schema 19; fixed forever for this fixture (parts 58..61).
    constexpr std::array<std::uint64_t, 4> kParts{
        14963795949641142740ULL,
        4006017624719461283ULL,
        15923048084342903842ULL,
        8445828299060588834ULL,
    };
    CHECK(hash.total == 17741959081027442829ULL);
    for (std::size_t i = 0; i < kParts.size(); ++i) {
        CAPTURE(i);
        CHECK(hash.ext[kAgentsPart + i] == kParts[i]);
    }
}

TEST_CASE("ai save: a file of the previous schema cannot hold an AI section") {
    const auto bytes = state_bytes(make_ai_world().world);
    auto older = bytes;
    pat::test::store_le<std::uint32_t>(older, 0, 18);
    expect_rejected(older);
    auto newer = bytes;
    pat::test::store_le<std::uint32_t>(newer, 0, World::kStateSchema + 1);
    expect_rejected(newer);
    // Each section alone in a schema-18 file.
    for (const std::uint16_t id : kAiSections) {
        CAPTURE(id);
        auto one = edit_sections(bytes, [id](Sections& s) {
            std::erase_if(s.rows,
                          [id](const pat::test::Section& row) { return row.id >= 104 && row.id != id; });
        });
        pat::test::store_le<std::uint32_t>(one, 0, 18);
        expect_rejected(one);
    }
}

TEST_CASE("ai save: AI sections in a world without dynasty mode are refused") {
    World plain(today(), 3);
    for (std::uint32_t i = 0; i < kHouses; ++i) {
        REQUIRE(plain.create_dynasty(StringId(160 + i)) == DynastyId(i));
    }
    const auto ai_bytes = state_bytes(make_ai_world().world);
    auto ai_sections = sections_of(ai_bytes);
    const auto plain_bytes = state_bytes(plain);
    REQUIRE(load_state(plain_bytes).has_value());
    for (const std::uint16_t id : {kMetaSection, kAgentsSection}) {
        CAPTURE(id);
        const pat::test::Section copy = section(ai_sections, id);
        expect_rejected(edit_sections(plain_bytes, [&](Sections& s) { s.rows.push_back(copy); }));
    }
}

TEST_CASE("ai save: the game is read before the AI, so the player's house is known to the checks") {
    const auto bytes = state_bytes(make_ai_world().world);
    // Without the game (sections 84..87) the Player mode of house 3 belongs to nobody.
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        std::erase_if(s.rows, [](const pat::test::Section& row) { return row.id >= 84 && row.id <= 87; });
    }));
}

TEST_CASE("ai sections: version, length, counts, order and repeats are checked before use") {
    const auto bytes = state_bytes(make_ai_world().world);
    for (const std::uint16_t id : kAiSections) {
        CAPTURE(id);
        expect_rejected(edit_sections(bytes, [id](Sections& s) { section(s, id).version = 2; }));
        for (int cut = 0; cut < 3; ++cut) {
            CAPTURE(cut);
            expect_rejected(edit_sections(bytes, [&](Sections& s) {
                auto& body = section(s, id).body;
                body.resize(cut == 0 ? 0 : cut == 1 ? body.size() / 2 : body.size() - 1);
            }));
        }
        expect_rejected(edit_sections(bytes, [id](Sections& s) { section(s, id).body.push_back(0); }));
        expect_rejected(edit_sections(bytes, [id](Sections& s) { s.rows.push_back(section(s, id)); }));
        if (id == kMetaSection) {
            continue;  // one bare row, no count
        }
        for (const std::uint32_t count : {std::uint32_t{0},
                                          std::uint32_t{2},
                                          std::uint32_t{900},
                                          std::numeric_limits<std::uint32_t>::max()}) {
            CAPTURE(count);
            expect_rejected(edit_sections(bytes, [&](Sections& s) {
                pat::test::store_le<std::uint32_t>(section(s, id).body, 0, count);
            }));
        }
    }
    // Rows out of order: two agents swapped, a goal row repeated, a cooldown of an earlier key.
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kAgentsSection).body;
        std::swap_ranges(body.begin() + 4, body.begin() + 4 + kAgentRow, body.begin() + 4 + kAgentRow);
    }));
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kGoalsSection).body;
        const std::vector<std::uint8_t> first(body.begin() + 4, body.begin() + 4 + kGoalRow);
        body.insert(body.begin() + 4, first.begin(), first.end());
        pat::test::store_le<std::uint32_t>(body, 0, 5);
    }));
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kCooldownsSection).body;
        std::swap_ranges(body.begin() + 4, body.begin() + 4 + kCooldownRow, body.begin() + 4 + kCooldownRow);
    }));
}

TEST_CASE("ai sections: rows a file may not carry are refused, the boundaries are accepted") {
    const Fixture f = make_ai_world();
    const auto bytes = state_bytes(f.world);
    const auto u8_at = [](std::uint16_t id, std::size_t at, std::uint8_t value) {
        return [=](Sections& s) { section(s, id).body.at(at) = value; };
    };
    const auto u16_at = [](std::uint16_t id, std::size_t at, std::uint16_t value) {
        return [=](Sections& s) { pat::test::store_le<std::uint16_t>(section(s, id).body, at, value); };
    };
    const auto u32_at = [](std::uint16_t id, std::size_t at, std::uint32_t value) {
        return [=](Sections& s) { pat::test::store_le<std::uint32_t>(section(s, id).body, at, value); };
    };
    const auto i32_at = [](std::uint16_t id, std::size_t at, std::int32_t value) {
        return [=](Sections& s) { pat::test::store_le<std::int32_t>(section(s, id).body, at, value); };
    };
    const auto u64_at = [](std::uint16_t id, std::size_t at, std::uint64_t value) {
        return [=](Sections& s) { pat::test::store_le<std::uint64_t>(section(s, id).body, at, value); };
    };
    const std::int32_t day = today().days();
    // Rows of the agents are houses 0, 1, 2, 3; the goals (0,1) (0,2) (0,3) (2,7); the cooldowns (0,1,person)
    // (0,1,province) (0,2,dynasty) (2,3,offer); the groups of the log are houses 0 (64 records), 1 (3), 3
    // (2).
    const auto agent_row = [](std::size_t index) { return 4 + index * kAgentRow; };
    const auto goal_row = [](std::size_t index) { return 4 + index * kGoalRow; };
    const auto cooldown_row = [](std::size_t index) { return 4 + index * kCooldownRow; };
    const std::size_t group0 = 4;
    const std::size_t group1 = group0 + 5 + 64 * kLogRecord;
    const std::size_t group3 = group1 + 5 + 3 * kLogRecord;
    const auto record = [](std::size_t group, std::size_t index) { return group + 5 + index * kLogRecord; };
    const auto remove_row =
        [](std::uint16_t id, std::size_t row_bytes, std::size_t index, std::uint32_t rows) {
            return [=](Sections& s) {
                auto& body = section(s, id).body;
                const auto from = body.begin() + 4 + static_cast<std::ptrdiff_t>(index * row_bytes);
                body.erase(from, from + static_cast<std::ptrdiff_t>(row_bytes));
                pat::test::store_le<std::uint32_t>(body, 0, rows - 1);
            };
        };
    const std::vector<std::function<void(Sections&)>> damage{
        // 104: enabled 2 or 0 (a disabled AI has no rows), difficulty 0 / 4, an unknown flag, a counter of
        // the log at 0 or not above the largest seq, more partial passes than passes, a start in the future
        u8_at(kMetaSection, 0, 2),
        u8_at(kMetaSection, 0, 0),
        u8_at(kMetaSection, 1, 0),
        u8_at(kMetaSection, 1, 4),
        u8_at(kMetaSection, 2, 0x80),
        u32_at(kMetaSection, 7, 0),
        u32_at(kMetaSection, 7, 75),
        u32_at(kMetaSection, 23, 301),
        i32_at(kMetaSection, 27, day + 1),
        i32_at(kMetaSection, 27, std::numeric_limits<std::int32_t>::min()),
        // 105: an unknown or a stranger's house, kind 0 / 6 / a kind the M1 forbids, mode 0 / 5, the
        // player's house with a mode of an agent, another house with the Player mode, tiers 0 / 4, a tier
        // above the base one, a promotion without a date and a date without a promotion, archetype 0 / 9,
        // points above the largest stock, a month or a pass in the future, a pass not after the last one,
        // a commitment without an object or without a goal or with an unknown goal or a malformed or a dead
        // object or from the future or with a utility out of range or with leftovers
        u32_at(kAgentsSection, agent_row(0), 999),
        u8_at(kAgentsSection, agent_row(0) + 4, 0),
        u8_at(kAgentsSection, agent_row(0) + 4, 6),
        u8_at(kAgentsSection, agent_row(0) + 4, 2),
        u8_at(kAgentsSection, agent_row(0) + 5, 0),
        u8_at(kAgentsSection, agent_row(0) + 5, 5),
        u8_at(kAgentsSection, agent_row(3) + 5, 3),
        u8_at(kAgentsSection, agent_row(0) + 5, 1),
        u8_at(kAgentsSection, agent_row(0) + 5, 2),
        u8_at(kAgentsSection, agent_row(0) + 6, 0),
        u8_at(kAgentsSection, agent_row(0) + 6, 4),
        u8_at(kAgentsSection, agent_row(2) + 7, 3),
        u8_at(kAgentsSection, agent_row(0) + 7, 0),
        i32_at(kAgentsSection, agent_row(1) + 8, std::numeric_limits<std::int32_t>::min()),
        i32_at(kAgentsSection, agent_row(0) + 8, day + 9),
        u8_at(kAgentsSection, agent_row(0) + 12, 0),
        u8_at(kAgentsSection, agent_row(0) + 12, 9),
        u16_at(kAgentsSection, agent_row(0) + 13, 1001),
        i32_at(kAgentsSection, agent_row(0) + 15, day + 1),
        i32_at(kAgentsSection, agent_row(0) + 19, std::numeric_limits<std::int32_t>::min()),
        i32_at(kAgentsSection, agent_row(0) + 23, day + 1),
        i32_at(kAgentsSection, agent_row(0) + 27, day + 1),
        i32_at(kAgentsSection, agent_row(0) + 19, day - 4),
        u8_at(kAgentsSection, agent_row(0) + 31, 0),
        u8_at(kAgentsSection, agent_row(0) + 31, 8),
        u64_at(kAgentsSection, agent_row(0) + 32, 0),
        u64_at(kAgentsSection, agent_row(0) + 32, 5),
        u64_at(kAgentsSection, agent_row(0) + 32, object_key(ObjKind::Person, 999)),
        u64_at(kAgentsSection, agent_row(0) + 32, (1ULL << 56) | (1ULL << 40) | 1),
        i32_at(kAgentsSection, agent_row(0) + 40, day + 1),
        i32_at(kAgentsSection, agent_row(0) + 44, 10'001),
        i32_at(kAgentsSection, agent_row(2) + 44, 5),
        // 106: an unknown house, a house without an agent, goal 0 / 8, an unknown flag, a utility out of
        // range, a bias out of range or without its date, the current goal without a date
        u32_at(kGoalsSection, goal_row(0), 999),
        u8_at(kGoalsSection, goal_row(0) + 4, 0),
        u8_at(kGoalsSection, goal_row(0) + 4, 8),
        u8_at(kGoalsSection, goal_row(0) + 9, 0x04),
        i32_at(kGoalsSection, goal_row(0) + 5, 10'001),
        i32_at(kGoalsSection, goal_row(2) + 14, 501),
        i32_at(kGoalsSection, goal_row(2) + 18, std::numeric_limits<std::int32_t>::min()),
        i32_at(kGoalsSection, goal_row(1) + 10, std::numeric_limits<std::int32_t>::min()),
        // 107: an unknown house, a start in the future, goal 0 / 8, an index beyond the goals, a second goal
        // that is missing, planner 9, a malformed cursor, a score without a candidate, a dead candidate,
        // reserved points above the largest stock
        u32_at(kFramesSection, 4, 999),
        i32_at(kFramesSection, 4 + 4, day + 1),
        u8_at(kFramesSection, 4 + 17, 0),
        u8_at(kFramesSection, 4 + 17, 8),
        u8_at(kFramesSection, 4 + 16, 2),
        u8_at(kFramesSection, 4 + 18, 0),
        u8_at(kFramesSection, 4 + 19, 9),
        u64_at(kFramesSection, 4 + 22, 5),
        u64_at(kFramesSection, 4 + 30, 0),
        u64_at(kFramesSection, 4 + 30, object_key(ObjKind::Person, 999)),
        u16_at(kFramesSection, 4 + 48, 1001),
        // 108: an unknown house, goal 0 / 8, an object without a kind or a dead person, an end long ago
        u32_at(kCooldownsSection, cooldown_row(0), 999),
        u8_at(kCooldownsSection, cooldown_row(0) + 4, 0),
        u8_at(kCooldownsSection, cooldown_row(0) + 4, 8),
        u64_at(kCooldownsSection, cooldown_row(0) + 5, 0),
        u64_at(kCooldownsSection, cooldown_row(0) + 5, object_key(ObjKind::Person, 999)),
        i32_at(kCooldownsSection, cooldown_row(0) + 13, day - 2),
        // 109: an unknown house, a group of 0 or 65 records, a house twice, seq 0, falling or repeated seq,
        // a seq equal to one of another ring or not below the counter, a date in the future, a goal 8, an
        // outcome 0 / 8, a malformed object, a utility out of range
        u32_at(kLogSection, group0, 999),
        u8_at(kLogSection, group0 + 4, 0),
        u8_at(kLogSection, group0 + 4, 65),
        u32_at(kLogSection, group1, 0),
        u32_at(kLogSection, record(group0, 0), 0),
        u32_at(kLogSection, record(group0, 1), 7),
        u32_at(kLogSection, record(group0, 5), 100),
        u32_at(kLogSection, record(group1, 0), 70),
        u32_at(kLogSection, record(group1, 2), 76),
        i32_at(kLogSection, record(group3, 1) + 4, day + 1),
        u8_at(kLogSection, record(group0, 3) + 8, 8),
        u8_at(kLogSection, record(group0, 3) + 9, 0),
        u8_at(kLogSection, record(group0, 3) + 9, 8),
        u64_at(kLogSection, record(group0, 3) + 14, 5),
        i32_at(kLogSection, record(group0, 3) + 22, 10'001),
        // a row of the tables whose agent is gone: the goals of 0, the frame and the log of 1, the
        // cooldowns of 2 (the count of the agents falls with it)
        remove_row(kAgentsSection, kAgentRow, 0, 4),
        remove_row(kAgentsSection, kAgentRow, 1, 4),
        remove_row(kAgentsSection, kAgentRow, 2, 4),
    };
    for (std::size_t i = 0; i < damage.size(); ++i) {
        CAPTURE(i);
        expect_rejected(edit_sections(bytes, damage[i]));
    }
    // A table whose whole section is dropped leaves rows of other tables without an agent.
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        std::erase_if(s.rows, [](const pat::test::Section& row) { return row.id == kAgentsSection; });
    }));
    // A disabled AI (meta dropped) with rows is I-10.
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        std::erase_if(s.rows, [](const pat::test::Section& row) { return row.id == kMetaSection; });
    }));
    // The controls: values at their boundaries are accepted.
    const std::vector<std::function<void(Sections&)>> fine{
        u32_at(kMetaSection, 7, 9999),
        u32_at(kMetaSection, 3, 0xFFFFFFFFU),
        u32_at(kMetaSection, 23, 300),
        u8_at(kMetaSection, 1, 1),
        u16_at(kAgentsSection, agent_row(0) + 13, 1000),
        i32_at(kAgentsSection, agent_row(0) + 44, 10'000),
        i32_at(kAgentsSection, agent_row(0) + 40, day),
        i32_at(kGoalsSection, goal_row(2) + 14, 500),
        u16_at(kFramesSection, 4 + 48, 1000),
        i32_at(kCooldownsSection, cooldown_row(0) + 13, day - 1),
        i32_at(kLogSection, record(group3, 1) + 4, day - 1000),
        i32_at(kLogSection, record(group3, 1) + 22, 10'000),
    };
    for (std::size_t i = 0; i < fine.size(); ++i) {
        CAPTURE(i);
        CHECK(load_state(edit_sections(bytes, fine[i])).has_value());
    }
}

TEST_CASE("ai sections: no prefix and no flipped byte crashes the loader") {
    const auto bytes = state_bytes(make_ai_world().world);
    for (std::size_t length = 0; length < bytes.size(); ++length) {
        CHECK_FALSE(load_state(std::span<const std::uint8_t>(bytes).first(length)).has_value());
    }
    std::size_t checked = 0;
    std::size_t total = 0;
    for (const std::uint16_t id : kAiSections) {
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

TEST_CASE("ai save: the sections stay within the budget of 4 and of 100 agents") {
    const auto bytes_of_ai = [](const World& world) {
        const auto bytes = state_bytes(world);
        std::size_t size = 0;
        for (const auto& row : sections_of(bytes).rows) {
            if (row.id >= 104 && row.id <= 109) {
                size += row.body.size() + 8;  // the header of a section: id, version, length
            }
        }
        return size;
    };
    // Every agent has its goals, a frame, 32 cooldowns and a full ring of the log.
    const auto fill = [](World& world, std::uint32_t houses) {
        REQUIRE(world.enable_ai(Difficulty::Realistic, 0));
        for (std::uint32_t house = 0; house < houses; ++house) {
            REQUIRE(world.set_ai_agent(agent(house)));
            for (std::uint8_t kind = 1; kind <= kLastGoalKind; ++kind) {
                Goal goal;
                goal.dynasty = DynastyId(house);
                goal.goal = static_cast<GoalKind>(kind);
                goal.utility = 100 * kind;
                REQUIRE(world.set_ai_goal(goal));
            }
            Frame frame;
            frame.dynasty = DynastyId(house);
            frame.started = today();
            frame.goals = {1, 0};
            frame.planner = PlannerId::Dynasty;
            REQUIRE(world.set_ai_frame(frame));
            for (std::uint32_t object = 0; object < kMaxCooldownsPerAgent; ++object) {
                Cooldown row;
                row.dynasty = DynastyId(house);
                row.goal = GoalKind::GainOffice;
                row.object = object_key(ObjKind::Offer, object + 1);
                row.until = today() + 30;
                REQUIRE(world.set_ai_cooldown(row));
            }
            for (std::size_t i = 0; i < kLogRing; ++i) {
                REQUIRE(world.append_ai_log(log_row(house, static_cast<int>(i))).has_value());
            }
        }
        pat::test::require_valid(world);
    };
    World small = make_plain_world(4);
    fill(small, 4);
    CHECK(bytes_of_ai(small) <= 40 * 1024);
    World large = make_plain_world(100);
    fill(large, 100);
    CHECK(bytes_of_ai(large) <= 600 * 1024);
    auto loaded = load_state(state_bytes(large));
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().ai() == large.ai());
    CHECK(loaded.value().compute_hash() == large.compute_hash());
}

TEST_CASE("ai save: a load in the middle of a frame continues like the original") {
    check_resume(make_ai_world().world);
}
