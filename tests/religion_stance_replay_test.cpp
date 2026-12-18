#include "pat/sim/command_log.hpp"
#include "pat/sim/religion/systems.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

#include "world_fixture.hpp"

using namespace pat::sim;
namespace rel = pat::sim::religion;

namespace {

constexpr auto kStart = Date::from_ymd(1704, 1, 1);
constexpr std::uint64_t kSeed = 7;
constexpr auto kSchism = static_cast<std::uint8_t>(rel::FaithStance::Schism);

struct StanceFixture {
    World world{kStart, kSeed};
    std::shared_ptr<const rel::ReligionRules> rules =
        std::make_shared<const rel::ReligionRules>(rel::ReligionRules::defaults());
    DynastyId house;
    CharacterId head;
    CharacterId heir;

    StanceFixture() {
        REQUIRE(world.enable_dynasty_mode());
        house = world.create_dynasty(pat::core::StringId(10));
        REQUIRE(house.valid());

        CharacterInit init;
        init.dynasty = house;
        init.sex = Sex::Male;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        head = world.create_character(init);
        REQUIRE(head.valid());
        init.birth_date = Date::from_ymd(1683, 1, 1);
        init.father = head;
        heir = world.create_character(init);
        REQUIRE(heir.valid());
        REQUIRE(world.set_dynasty_head(house, head));
        world.add_honor(house, 120);
        pat::test::start_game(world, house);
        REQUIRE(world.enable_religion(*rules));
    }

    Simulation simulation() const {
        Simulation sim(world);
        install_religion_systems(sim, rules);
        return sim;
    }

    Command begin_schism() const { return {house, cmd::SetFaithStance{house, kSchism}}; }
};

void require_pending(const World& world, DynastyId house, Date since, Date due) {
    const auto row = world.dynasty_faith(house);
    CHECK(row.stance == rel::FaithStance::Support);
    CHECK(row.pending_target == kSchism);
    CHECK(row.pending_since == since);
    CHECK(row.pending_due == due);
    const auto transitions = world.religion_transitions();
    REQUIRE(transitions.size() == 1);
    CHECK(transitions.front().first == due);
    CHECK(transitions.front().second == house);
}

void require_closed(const World& world, DynastyId house) {
    const auto row = world.dynasty_faith(house);
    CHECK(row.pending_target == 0);
    CHECK(row.pending_since == kNoDate);
    CHECK(row.pending_due == kNoDate);
    CHECK(world.religion_transitions().empty());
}

bool is_stance_application(const LoggedCommand& entry) {
    return std::holds_alternative<cmd::ApplyFaithStance>(entry.command.payload);
}

}  // namespace

TEST_CASE("religion stance commands: stable wire tags and command log round-trip") {
    const DynastyId house{0x01020304U};
    const std::array<Command, 4> commands{{
        {house, cmd::SetFaithStance{house, kSchism}},
        {house, cmd::DonateToChurch{house, 0x0102030405060708LL, 1}},
        {{}, cmd::AdjustChurchFavor{house, -525, 5}},
        {{}, cmd::ApplyFaithStance{house, kSchism, 2, cmd::ApplyFaithStance::kTransition}},
    }};
    const std::array<std::uint16_t, 4> tags{216, 217, 220, 221};
    CommandLog log;
    for (std::size_t i = 0; i < commands.size(); ++i) {
        CAPTURE(i);
        pat::core::ByteWriter writer;
        write_command(writer, commands[i]);
        pat::core::ByteReader reader(writer.data());
        std::uint16_t tag = 0;
        REQUIRE(read_command_tag(reader, tag));
        CHECK(tag == tags[i]);
        const auto source = i < 2 ? CommandSource::External : CommandSource::Internal;
        log.append({kStart, source, Rejection::None, commands[i]});
    }

    const auto decoded = CommandLog::deserialize(log.serialize());
    REQUIRE(decoded.has_value());
    CHECK(decoded.value() == log);
    const std::vector<Command> replay_input{commands[0], commands[1]};
    CHECK(decoded.value().external_commands_on(kStart) == replay_input);
}

TEST_CASE("religion stance: save and replay preserve the exact six-month deadline") {
    const StanceFixture fixture;
    auto sim = fixture.simulation();
    ReplayRecorder recorder(kSeed, 730, kStart);
    REQUIRE(sim.submit(fixture.begin_schism()));
    REQUIRE(sim.tick().external_commands.applied == 1);
    recorder.after_tick(sim);

    const Date since = kStart + 1;
    const Date due = Date::from_ymd(1704, 7, 2);
    require_pending(sim.world(), fixture.house, since, due);
    const auto advance = [&](Date target) {
        while (sim.world().today() < target) {
            (void)sim.tick();
            recorder.after_tick(sim);
        }
    };
    const Date midpoint = Date::from_ymd(1704, 4, 2);
    advance(midpoint);

    auto saved = deserialize_save(serialize_save(sim.world(), sim.pending_internal()), fixture.rules.get());
    REQUIRE(saved.has_value());
    auto restored = fixture.simulation();
    restored.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
    CHECK(restored.world().compute_hash() == sim.world().compute_hash());
    require_pending(restored.world(), fixture.house, since, due);

    advance(due - 1);
    restored.run_days((due - 1) - midpoint);
    require_pending(sim.world(), fixture.house, since, due);
    require_pending(restored.world(), fixture.house, since, due);

    advance(due);
    (void)restored.tick();
    const auto replay = deserialize_replay(serialize_replay(recorder.finish(sim)));
    REQUIRE(replay.has_value());
    REQUIRE(replay.value().commands.size() == 1);
    CHECK(replay.value().commands.front().date == since);
    CHECK(replay.value().commands.front().command == fixture.begin_schism());
    auto playback = fixture.simulation();
    REQUIRE(play_replay(playback, replay.value()).ok);

    const auto expected_hash = sim.world().compute_hash();
    for (const Simulation* run : {&sim, &restored, &playback}) {
        const auto& world = run->world();
        CHECK(world.today() == due);
        CHECK(world.compute_hash() == expected_hash);
        require_closed(world, fixture.house);
        const auto row = world.dynasty_faith(fixture.house);
        CHECK(row.stance == rel::FaithStance::Schism);
        CHECK(row.since == due);
        const auto entries = run->command_log().entries();
        const auto applied = std::ranges::find_if(entries, is_stance_application);
        REQUIRE(applied != entries.end());
        CHECK(applied->accepted());
        CHECK(applied->source == CommandSource::Internal);
        CHECK(applied->date == due);
        CHECK(std::ranges::count_if(entries, is_stance_application) == 1);
        pat::test::require_valid(world);
    }
}

TEST_CASE("religion stance: death of the house head closes a pending transition without applying it") {
    const StanceFixture fixture;
    auto sim = fixture.simulation();
    REQUIRE(sim.submit(fixture.begin_schism()));
    REQUIRE(sim.tick().external_commands.applied == 1);
    const auto before = sim.world().dynasty_faith(fixture.house);
    require_pending(sim.world(), fixture.house, kStart + 1, Date::from_ymd(1704, 7, 2));
    const auto index = fixture.house.index();
    const auto honor = sim.world().dynasties().honor[index];
    const auto unity = sim.world().dynasties().unity[index];
    const auto court_favor = sim.world().court_favor_x100(fixture.house);

    REQUIRE(sim.submit({{}, cmd::Die{fixture.head, CauseOfDeath::Illness}}));
    REQUIRE(sim.tick().external_commands.applied == 1);
    REQUIRE_FALSE(sim.world().is_alive(fixture.head));
    REQUIRE(sim.world().is_alive(fixture.heir));
    CHECK(sim.world().dynasties().head[index] == fixture.heir);
    require_closed(sim.world(), fixture.house);
    CHECK(sim.world().dynasty_faith(fixture.house).favor_x100 == before.favor_x100);

    sim.run_days(before.pending_due - sim.world().today() + 1);
    require_closed(sim.world(), fixture.house);
    const auto row = sim.world().dynasty_faith(fixture.house);
    CHECK(row.stance == before.stance);
    CHECK(row.faith == before.faith);
    CHECK(sim.world().religion().meta.stance_changes == 0);
    CHECK(sim.world().dynasties().honor[index] == honor);
    CHECK(sim.world().dynasties().unity[index] == unity);
    CHECK(sim.world().court_favor_x100(fixture.house) == court_favor);
    CHECK_FALSE(std::ranges::any_of(sim.command_log().entries(), is_stance_application));
    pat::test::require_valid(sim.world());
}
