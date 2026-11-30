// Generate once with main 85f03d3, before E7-T26 saves the feud table (schema 15).
// Reproduction and the captured hashes: generate_dynasty_v14_feud.md.

#include "pat/core/fixed.hpp"
#include "pat/sim/court/tables.hpp"
#include "pat/sim/events/state.hpp"
#include "pat/sim/influence.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/world.hpp"

#include <cinttypes>
#include <cstdio>
#include <filesystem>

using namespace pat::sim;
using pat::core::Fixed32;
using pat::core::StringId;

static_assert(World::kStateSchema == 14, "This generator must use the pre-E7-T26 code");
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
        std::fprintf(stderr, "usage: generate_dynasty_v14_feud <output.psv>\n");
        return 2;
    }

    const Date today = Date::from_ymd(1703, 7, 9);
    World world(today, 1404);
    if (!checked(world.enable_dynasty_mode(), "enable dynasty mode")) {
        return 3;
    }
    CharacterId heads[3];
    CharacterId brothers[3];
    for (std::uint32_t i = 0; i < 3; ++i) {
        const DynastyId house = world.create_dynasty(StringId(120 + i));
        const ProvinceId province =
            world.create_province(StringId(220 + i), house, Fixed32::from_int(400 + 50 * i));
        CharacterInit init;
        init.dynasty = house;
        init.sex = Sex::Male;
        init.birth_date = Date::from_ymd(1660 + static_cast<int>(i), 5, 6);
        init.name = StringId(320 + i);
        heads[i] = world.create_character(init);
        init.birth_date = Date::from_ymd(1675 + static_cast<int>(i), 8, 9);
        init.name = StringId(330 + i);
        brothers[i] = world.create_character(init);
        if (!checked(province.valid() && heads[i].valid() && brothers[i].valid() &&
                         world.set_dynasty_head(house, heads[i]),
                     "create province, head and brother")) {
            return 3;
        }
    }
    // Rows of schema 14 next to the feud table, which schema 14 does not save: hostile opinions inside a
    // house (the future feud pairs are derived from them), an event flag, a court office and influence.
    if (!checked(world.add_opinion(heads[0], brothers[0], Fixed32::from_int(-30), 41) &&
                     world.add_opinion(heads[0], brothers[0], Fixed32::from_int(-15), 47) &&
                     world.add_opinion(brothers[0], heads[0], Fixed32::from_int(-45), 42) &&
                     world.add_opinion(heads[1], heads[2], Fixed32::from_int(12), 3),
                 "opinions")) {
        return 3;
    }
    if (!checked(
            world.set_event_flag(events::Scope::make(events::ScopeKind::Character, heads[1].value()), 0x4444),
            "event flag")) {
        return 3;
    }
    court::Office office;
    office.type = 2;
    office.locus = 0;
    office.holder = brothers[1];
    office.since = today - 40;
    if (!checked(world.add_court_office(office).has_value(), "court office") ||
        !checked(world.add_influence(DynastyId(0), 750, InfluenceReason::Start).has_value(), "influence")) {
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
    summary.scenario = "schema14.feud.fixture";
    summary.player_dynasty = 0;
    summary.name = "Schema 14 before E7-T26";
    const auto bytes = serialize_save(world, {}, summary);
    auto loaded = deserialize_save(bytes);
    if (!checked(loaded.has_value(), "read fixture with original schema-14 reader") ||
        !checked(loaded.value().world.compute_hash() == original, "original full world hash")) {
        return 4;
    }
    const auto written = write_file_atomic(std::filesystem::path(argv[1]), bytes);
    if (!checked(written.has_value(), "write fixture")) {
        return 5;
    }
    std::printf("source=85f03d3 schema=%u container=%u bytes=%zu\n",
                World::kStateSchema,
                static_cast<unsigned>(kSaveFormatVersion),
                bytes.size());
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
