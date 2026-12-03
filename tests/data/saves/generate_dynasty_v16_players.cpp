// Generate once with main 98a930b, before E30-T03 moves the E11 player list into GameSetup (schema 17).
// Reproduction and the captured hashes: generate_dynasty_v16_players.md.

#include "pat/core/fixed.hpp"
#include "pat/sim/events/state.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/world.hpp"

#include <cinttypes>
#include <cstdio>
#include <filesystem>

using namespace pat::sim;
using pat::core::Fixed32;
using pat::core::StringId;

static_assert(World::kStateSchema == 16, "This generator must use the pre-E30-T03 code");
static_assert(kSaveFormatVersion == 2);

namespace {

bool checked(bool ok, const char* operation) {
    if (!ok) {
        std::fprintf(stderr, "failed: %s\n", operation);
    }
    return ok;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: generate_dynasty_v16_players <output.psv>\n");
        return 2;
    }

    const Date today = Date::from_ymd(1704, 5, 21);
    World world(today, 1606);
    if (!checked(world.enable_dynasty_mode(), "enable dynasty mode")) {
        return 3;
    }
    DynastyId houses[3];
    for (std::uint32_t i = 0; i < 3; ++i) {
        houses[i] = world.create_dynasty(StringId(150 + i));
        const ProvinceId province =
            world.create_province(StringId(250 + i), houses[i], Fixed32::from_int(400 + 30 * i));
        CharacterInit init;
        init.dynasty = houses[i];
        init.sex = Sex::Male;
        init.birth_date = Date::from_ymd(1660 + static_cast<int>(i), 6, 7);
        init.name = StringId(360 + i);
        const CharacterId head = world.create_character(init);
        if (!checked(province.valid() && head.valid() && world.set_dynasty_head(houses[i], head),
                     "create province and head")) {
            return 3;
        }
    }
    // The E11 player list of section 48 (set by SetEventSettings before E30): two players listed out of
    // the order of their ids, so the migration keeps the smaller id and drops the other one.
    events::Meta meta = world.event_state().meta;
    meta.frequency_permille = 750;
    meta.player_count = 2;
    meta.players[0] = houses[2];
    meta.players[1] = houses[1];
    if (!checked(world.set_event_meta(meta), "event meta with two players")) {
        return 3;
    }

    const auto problems = world.check_invariants();
    for (const auto& problem : problems) {
        std::fprintf(stderr, "%s\n", problem.c_str());
    }
    if (!problems.empty()) {
        return 4;
    }
    const WorldHash original = world.compute_hash();
    SaveSummary summary = summary_from_world(world);
    summary.scenario = "m1";
    summary.player_dynasty = houses[1].value();
    summary.name = "Schema 16 before E30-T03";
    const auto bytes = serialize_save(world, {}, summary);
    auto loaded = deserialize_save(bytes);
    if (!checked(loaded.has_value(), "read fixture with original schema-16 reader") ||
        !checked(loaded.value().world.compute_hash() == original, "original full world hash")) {
        return 4;
    }
    const auto written = write_file_atomic(std::filesystem::path(argv[1]), bytes);
    if (!checked(written.has_value(), "write fixture")) {
        return 5;
    }
    std::printf("source=98a930b schema=%u container=%u bytes=%zu players=%u,%u\n",
                World::kStateSchema,
                static_cast<unsigned>(kSaveFormatVersion),
                bytes.size(),
                houses[2].value(),
                houses[1].value());
    std::printf("total=%" PRIu64 " calendar=%" PRIu64 " rng=%" PRIu64 " dynasties=%" PRIu64
                " provinces=%" PRIu64 " characters=%" PRIu64 "\n",
                original.total,
                original.calendar,
                original.rng,
                original.dynasties,
                original.provinces,
                original.characters);
    for (std::size_t i = 0; i < original.ext.size(); ++i) {
        if (original.ext[i] != 0) {
            std::printf("ext[%zu]=%" PRIu64 "\n", i, original.ext[i]);
        }
    }
    return 0;
}
