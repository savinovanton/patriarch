// E12-T22 / THR-A7. The CLI shares the two observer checkpoints. The last seven
// values are WorldHash parts 42..48 on the first anniversary, after two orders.
#include "pat/content/campaign.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/data/content_source.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/replay.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>

TEST_CASE("golden crisis: the M1 observer and recorded orders reproduce the seven parts of the realm") {
    namespace sim = pat::sim;
    namespace content = pat::content;
    constexpr std::uint64_t seed = 7;
    const auto prepared = content::prepare_campaign(PATRIARCH_DATA_DIR, seed, std::nullopt, nullptr);
    REQUIRE_MESSAGE(prepared.has_value(), (prepared ? "" : prepared.error().message));
    const auto& start = prepared.value();
    REQUIRE(start.commands.empty());
    REQUIRE(start.definition != nullptr);
    REQUIRE(start.definition->registry != nullptr);
    REQUIRE(start.session.campaign != nullptr);
    const auto& world = start.world;
    CHECK_FALSE(world.game().setup.present);
    CHECK(world.living().size() == 103);
    CHECK(world.dynasties().size() == 7);
    CHECK(world.provinces().size() == 324);
    CHECK(world.crisis().realm.enabled == 1);
    CHECK(world.crisis().realm.stability_x100 == 5800);
    CHECK(world.crisis().realm.phase == 1);
    CHECK(world.crisis().stances.size() == 4);

    const auto house = [&](std::string_view key) {
        const auto* entry = start.definition->registry->find("dynasty", key);
        REQUIRE(entry != nullptr);
        const auto& names = world.dynasties().name;
        const auto it = std::ranges::find(names, entry->id);
        REQUIRE(it != names.end());
        return sim::DynastyId(static_cast<sim::DynastyId::value_type>(it - names.begin()));
    };
    const auto reporter = house("sheremetev");
    const auto accused = house("golitsyn");
    auto live = content::assemble_session(start.session, world);
    const auto opening = world.today();
    const auto finish = sim::anniversary_in_year(opening, opening.year() + 1);
    sim::ReplayRecorder recorder(seed, start.session.replay_id, opening);
    std::ifstream input(std::filesystem::path(PATRIARCH_TEST_DATA_DIR) / "crisis_m1_golden.txt");
    const auto check_hash = [&](std::uint64_t value) {
        std::string expected;
        REQUIRE(static_cast<bool>(input >> expected));
        CHECK(std::format("{:016x}", value) == expected);
    };
    check_hash(live.world().compute_hash().total);
    for (int day = 0; day <= finish - opening; ++day) {
        // House IDs are looked up in the shipped roster. The initial 45 ticks
        // remain order-free for the independent simcli_m1 replay/save test.
        if (day == 50)
            REQUIRE(live.submit({reporter, sim::cmd::Denounce{0, accused}}));
        if (day == 350)
            REQUIRE(live.submit({accused, sim::cmd::Denounce{0, reporter}}));
        const auto& tick = live.tick();
        REQUIRE(tick.date == opening + day);
        if (day == 50 || day == 350)
            REQUIRE(tick.external_commands.applied == 1);
        recorder.after_tick(live);
        if (day == 44)
            check_hash(live.world().compute_hash().total);
    }
    REQUIRE(live.world().today() == finish);
    REQUIRE(live.world().check_invariants().empty());
    const auto final_hash = live.world().compute_hash();
    for (auto part = static_cast<std::size_t>(sim::ExtPart::Realm);
         part <= static_cast<std::size_t>(sim::ExtPart::CoupLog);
         ++part) {
        CAPTURE(part);
        check_hash(final_hash.ext[part]);
    }
    std::string extra;
    CHECK_FALSE(static_cast<bool>(input >> extra));

    const auto replay = sim::deserialize_replay(sim::serialize_replay(recorder.finish(live)));
    REQUIRE(replay.has_value());
    REQUIRE(replay.value().commands.size() == 2);
    auto copy = content::assemble_session(start.session, world);
    const auto result = sim::play_replay(copy, replay.value());
    REQUIRE_MESSAGE(result.ok, result.error);
    CHECK(copy.world().compute_hash() == final_hash);
    CHECK(std::ranges::equal(copy.pending_internal(), live.pending_internal()));
}
