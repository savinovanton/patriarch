// Preliminary dynasty.v1 golden, pinned until E7-T19 calibrates the default rules.
#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/sim/kinship.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <utility>

namespace {

namespace content = pat::content;
namespace sim = pat::sim;

}  // namespace

TEST_CASE("golden dynasty.v1: seeded history matches the preliminary fixture") {
    const auto path = std::filesystem::path(PATRIARCH_TEST_DATA_DIR) / "dynasty_v1_golden.txt";
    std::ifstream input(path);
    std::uint64_t seed = 0;
    int days = 0;
    std::uint64_t expected = 0;
    REQUIRE(static_cast<bool>(input >> seed >> days >> std::hex >> expected));
    REQUIRE(days > 0);

    auto history = content::assemble_session(content::SessionContent::dynasty_v1(),
                                             content::make_dynasty_scenario(seed));
    REQUIRE(history.world().check_invariants().empty());
    history.run_days(days);
    CHECK(history.world().check_invariants().empty());
    CHECK(history.world().compute_hash().total == expected);
}

TEST_CASE("dynasty.v1 DYN-A1: the founding house has births over five years") {
    const auto session = content::SessionContent::dynasty_v1();
    std::uint64_t within_range = 0;
    constexpr std::uint64_t kSeeds = 5;
    for (std::uint64_t seed = 1; seed <= kSeeds; ++seed) {
        CAPTURE(seed);
        auto world = content::make_dynasty_scenario(seed);
        const auto day = world.today();
        REQUIRE(world.dynasties().size() == 4);
        CHECK(world.living().size() == 48);
        const sim::CharacterId head = world.dynasties().head.front();
        REQUIRE(world.is_alive(head));
        const sim::CharacterId spouse = world.characters().spouse[head.index()];
        REQUIRE(world.is_alive(spouse));
        CHECK(sim::age_years(world.characters().birth_date[head.index()], day) == 45);
        CHECK(sim::age_years(world.characters().birth_date[spouse.index()], day) == 30);
        CHECK(sim::kin::children_of(world, head).size() == 3);
        const auto house = world.characters().dynasty[head.index()];
        const std::size_t initial_slots = world.characters().ids.capacity();

        auto history = content::assemble_session(session, std::move(world));
        history.run_days(sim::anniversary_in_year(day, day.year() + 5).days() - day.days());
        const auto& people = history.world().characters();
        std::size_t births = 0;
        for (std::size_t index = initial_slots; index < people.ids.capacity(); ++index) {
            const sim::CharacterId child(static_cast<std::uint32_t>(index));
            if (history.world().exists(child) && people.dynasty[index] == house) {
                ++births;
            }
        }
        if (births >= 1 && births <= 4) {
            ++within_range;
        }
        CAPTURE(births);
        CHECK(history.world().check_invariants().empty());
    }
    CHECK(within_range > kSeeds / 2);
}

TEST_CASE("succession.v1: starts with the Sheremetevs under appointment law") {
    const auto world = content::make_succession_scenario(7);
    REQUIRE(world.check_invariants().empty());
    const auto& setup = world.game().setup;
    REQUIRE(setup.present == 1);
    CHECK(setup.scenario_key == content::kSuccessionScenarioKey);
    CHECK(setup.player == sim::DynastyId(0));
    CHECK(world.dynasties().succession_law[setup.player.index()] == sim::SuccessionLaw::Appointment);
    const auto head = world.dynasties().head[setup.player.index()];
    REQUIRE(world.is_alive(head));
    CHECK(world.characters().planned_death[head.index()] == world.today() + content::kSuccessionDays);
}
