// E13-T11: bounded, deterministic regression corpus for every implemented save section.
#include "pat/core/compress.hpp"
#include "pat/core/rng.hpp"
#include "pat/sim/game/tables.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>
#include <zstd.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "save_corruption_fixture.hpp"
#include "save_fixture.hpp"
#include "state_sections_fixture.hpp"
#include "test_bytes.hpp"

using namespace pat::sim;
using namespace pat::test;

namespace {

struct Coverage {
    std::uint16_t id;
    std::string_view name;
};

constexpr Coverage kSections[] = {
    {1, "person"},
    {2, "dynasty"},
    {3, "kin"},
    {4, "pregnancy"},
    {5, "chronicle"},
    {6, "opinion"},
    {7, "standing"},
    {8, "feud_pairs"},
    {10, "influence"},
    {16, "family_counters"},
    {17, "negotiations"},
    {18, "betrothals"},
    {19, "marriages"},
    {20, "person_status"},
    {21, "succession"},
    {22, "regency"},
    {23, "dispute"},
    {25, "marriage_refusals"},
    {26, "marriage_search"},
    {32, "economy"},
    {33, "economy_dynasty"},
    {34, "economy_province"},
    {35, "economy_population"},
    {36, "economy_accounts"},
    {37, "economy_construction"},
    {38, "economy_credit"},
    {39, "economy_incidents"},
    {40, "economy_policy"},
    {48, "events_meta"},
    {49, "event_flags"},
    {50, "event_vars"},
    {51, "event_timers"},
    {52, "event_cooldowns"},
    {53, "event_chains"},
    {54, "event_modifiers"},
    {55, "event_queue"},
    {56, "event_history"},
    {57, "event_journal"},
    {64, "court_meta"},
    {65, "court_offices"},
    {66, "court_vacancies"},
    {67, "court_petitions"},
    {68, "court_servants"},
    {69, "court_favor"},
    {70, "court_portfolio"},
    {71, "court_orders"},
    {72, "realm"},
    {73, "suspicion"},
    {74, "throne"},
    {75, "plots"},
    {76, "denunciations"},
    {77, "stances"},
    {78, "coup_log"},
    {84, "game_setup"},
    {85, "goals"},
    {86, "key_decisions"},
    {87, "score_history"},
    {96, "army_meta"},
    {97, "armies"},
    {98, "army_orders"},
    {99, "fortresses"},
    {100, "sieges"},
    {101, "fronts"},
    {102, "battle_log"},
    {104, "ai_meta"},
    {105, "ai_agents"},
    {106, "ai_goals"},
    {107, "ai_frames"},
    {108, "ai_cooldowns"},
    {109, "ai_log"},
    {112, "dipl_meta"},
    {113, "dipl_relations"},
    {114, "dipl_mods"},
    {115, "dipl_treaties"},
    {116, "dipl_offers"},
    {117, "dipl_favors"},
    {118, "dipl_log"},
    {120, "rel_meta"},
    {121, "rel_dynasties"},
    {122, "rel_provinces"},
    {123, "rel_log"},
};

struct Sample {
    std::string name;
    std::vector<std::uint8_t> bytes;
    Sections sections;
};

const std::vector<Sample>& corpus() {
    static const auto samples = [] {
        std::vector<Sample> result;
        const auto add = [&](std::string name, const World& world, std::span<const Command> pending = {}) {
            INFO(name);
            REQUIRE(world.check_invariants().empty());
            const auto good = serialize_save(world, pending);
            const auto round_trip = deserialize_save(good);
            REQUIRE(round_trip.has_value());
            CHECK(round_trip.value().world.compute_hash() == world.compute_hash());
            CHECK(serialize_save(round_trip.value().world, round_trip.value().pending_internal) == good);
            auto bytes = state_bytes(world);
            auto sections = sections_of(bytes);
            result.push_back({std::move(name), std::move(bytes), std::move(sections)});
        };
        for (const char* file : {"dynasty_v4_provinces.psv",
                                 "dynasty_v11_pregnancy.psv",
                                 "dynasty_v12_e8.psv",
                                 "dynasty_v13_court.psv",
                                 "dynasty_v14_feud.psv",
                                 "dynasty_v15_crisis.psv",
                                 "dynasty_v16_crisis.psv",
                                 "dynasty_v16_players.psv",
                                 "dynasty_v18_army.psv",
                                 "dynasty_v19_ai.psv",
                                 "dynasty_v20_diplomacy.psv"}) {
            INFO(file);
            auto saved = read_file(save_fixture_directory() / file);
            REQUIRE(saved.has_value());
            auto loaded = deserialize_save(saved.value());
            REQUIRE(loaded.has_value());
            auto& world = loaded.value().world;
            if (std::string_view(file) == "dynasty_v16_players.psv") {
                world.add_prestige(DynastyId(1), pat::core::Fixed32::from_int(1), 1);
                game::KeyDecision decision;
                decision.date = world.today();
                decision.after_due = world.today() + 365;
                decision.tag = 78;
                decision.weight = 4;
                REQUIRE(world.append_key_decision(decision).outcome == game::DecisionOutcome::Stored);
                REQUIRE(world.set_score_snapshot(
                    {static_cast<std::int16_t>(world.today().year()), DynastyId(1), 100}));
            }
            add(file, world, loaded.value().pending_internal);
        }
        add("family fixture", family_save_world());
        add("economy fixture", economy_save_world());
        add("event fixture", event_save_world());
        add("court fixture", court_save_world());
        add("religion fixture", religion_save_world());
        return result;
    }();
    return samples;
}

const Sample& sample_for(std::uint16_t id) {
    const auto& samples = corpus();
    const auto found = std::ranges::find_if(samples, [id](const Sample& sample) {
        return std::ranges::any_of(sample.sections.rows, [id](const Section& row) { return row.id == id; });
    });
    INFO("missing corpus section ", id);
    REQUIRE(found != samples.end());
    return *found;
}

void reject_section(const std::vector<std::uint8_t>& bytes, std::uint16_t id) {
    const auto result = load_state(bytes);
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == 10);
    CHECK(result.error().message.find("section " + std::to_string(id) + ":") != std::string::npos);
}

std::uint32_t mutation_rounds() {
    const char* configured = std::getenv("PATRIARCH_SAVE_CORRUPTION_ROUNDS");
    if (configured == nullptr) {
        return 8;
    }
    const std::string_view text(configured);
    std::uint32_t rounds = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), rounds);
    REQUIRE(parsed.ec == std::errc{});
    REQUIRE(parsed.ptr == text.data() + text.size());
    REQUIRE(rounds > 0);
    REQUIRE(rounds <= 1'000'000);
    return rounds;
}

std::vector<std::uint8_t> without_frame_size(std::span<const std::uint8_t> bytes) {
    std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> context(ZSTD_createCCtx(), ZSTD_freeCCtx);
    REQUIRE(context != nullptr);
    REQUIRE(ZSTD_isError(ZSTD_CCtx_setParameter(context.get(), ZSTD_c_contentSizeFlag, 0)) == 0);
    std::vector<std::uint8_t> packed(ZSTD_compressBound(bytes.size()));
    const auto written =
        ZSTD_compress2(context.get(), packed.data(), packed.size(), bytes.data(), bytes.size());
    REQUIRE(ZSTD_isError(written) == 0);
    packed.resize(written);
    return packed;
}

}  // namespace

TEST_CASE("save corruption: corpus matches every implemented section in save-format.md") {
    std::ifstream document(std::filesystem::path(PATRIARCH_SOURCE_DIR) / "docs/dev/save-format.md");
    REQUIRE(document.good());
    std::vector<std::uint16_t> documented;
    for (std::string line; std::getline(document, line);) {
        if (!line.starts_with("| ") || line.find("| в коде |") == std::string::npos) {
            continue;
        }
        std::istringstream cell(line.substr(2));
        std::uint16_t id = 0;
        cell >> id;
        REQUIRE_FALSE(cell.fail());
        const auto found =
            std::ranges::find_if(kSections, [id](const Coverage& row) { return row.id == id; });
        CAPTURE(id);
        REQUIRE(found != std::end(kSections));
        CHECK(line.find("`" + std::string(found->name) + "`") != std::string::npos);
        documented.push_back(id);
    }
    REQUIRE(documented.size() == std::size(kSections));
    for (std::size_t i = 0; i < documented.size(); ++i) {
        CAPTURE(kSections[i].id);
        CHECK(documented[i] == kSections[i].id);
        CHECK(std::ranges::any_of(corpus(), [&](const Sample& sample) {
            return std::ranges::any_of(sample.sections.rows,
                                       [&](const Section& row) { return row.id == kSections[i].id; });
        }));
    }
    for (const auto& sample : corpus()) {
        for (const auto& row : sample.sections.rows) {
            CHECK(std::ranges::any_of(kSections, [&](const Coverage& entry) { return entry.id == row.id; }));
        }
    }
}

TEST_CASE("save corruption: every section rejects unsupported versions and truncated bodies") {
    for (const auto& entry : kSections) {
        CAPTURE(entry.id);
        CAPTURE(entry.name);
        const auto& sample = sample_for(entry.id);
        const auto section_it = std::ranges::find_if(sample.sections.rows,
                                                     [&](const Section& row) { return row.id == entry.id; });
        REQUIRE(section_it != sample.sections.rows.end());
        const auto& body = section_it->body;
        REQUIRE_FALSE(body.empty());
        reject_section(edit_sections(sample.bytes,
                                     [&](Sections& sections) {
                                         section(sections, entry.id).version =
                                             std::numeric_limits<std::uint16_t>::max();
                                     }),
                       entry.id);
        for (const std::size_t size : {std::size_t{0}, body.size() / 2, body.size() - 1}) {
            CAPTURE(size);
            reject_section(
                edit_sections(sample.bytes,
                              [&](Sections& sections) { section(sections, entry.id).body.resize(size); }),
                entry.id);
        }
        reject_section(
            edit_sections(sample.bytes,
                          [&](Sections& sections) { section(sections, entry.id).body.push_back(0); }),
            entry.id);
        // All table sections start with a u32 count. Singleton/meta sections have other layouts.
        if (entry.id != 16 && entry.id != 32 && entry.id != 48 && entry.id != 64 && entry.id != 72 &&
            entry.id != 84 && entry.id != 96 && entry.id != 104 && entry.id != 112 && entry.id != 120) {
            reject_section(edit_sections(sample.bytes,
                                         [&](Sections& sections) {
                                             store_le<std::uint32_t>(
                                                 section(sections, entry.id).body, 0, UINT32_MAX);
                                         }),
                           entry.id);
        }
        std::size_t header_at = sample.sections.count_at + 2;
        for (const auto& row : sample.sections.rows) {
            if (row.id == entry.id) {
                break;
            }
            header_at += 8 + row.body.size();
        }
        for (std::size_t field = 0; field < 8; ++field) {
            CHECK_FALSE(load_state(std::span(sample.bytes).first(header_at + field)).has_value());
        }
        auto oversized = sample.bytes;
        store_le<std::uint32_t>(oversized, header_at + 4, UINT32_MAX);
        reject_section(oversized, entry.id);
    }
}

TEST_CASE("save corruption: section references and enumerations are validated") {
    const auto& person = sample_for(1);
    reject_section(edit_sections(person.bytes,
                                 [](Sections& sections) {
                                     store_le<std::uint32_t>(section(sections, 1).body, 4, UINT32_MAX);
                                 }),
                   1);
    const auto& dynasty = sample_for(2);
    reject_section(edit_sections(dynasty.bytes,
                                 [](Sections& sections) {
                                     auto& body = section(sections, 2).body;
                                     REQUIRE(load_le<std::uint32_t>(body, 0) > 0);
                                     body[12] = 0xFF;  // the first row's succession law
                                 }),
                   2);
}

TEST_CASE("save corruption: fixed-seed section mutations preserve accepted world invariants") {
    pat::core::Pcg32 rng(376, 11);
    const auto rounds = mutation_rounds();
    for (const auto& entry : kSections) {
        CAPTURE(entry.id);
        CAPTURE(entry.name);
        const auto& sample = sample_for(entry.id);
        for (std::uint32_t trial = 0; trial < rounds; ++trial) {
            CAPTURE(trial);
            const auto bytes = edit_sections(sample.bytes, [&](Sections& sections) {
                auto& body = section(sections, entry.id).body;
                const auto at = rng.bounded(static_cast<std::uint32_t>(body.size()));
                body[at] ^= static_cast<std::uint8_t>(1U << rng.bounded(8));
            });
            const auto result = load_state(bytes);
            if (result.has_value()) {
                CHECK(result.value().check_invariants().empty());
                const auto reloaded = load_state(state_bytes(result.value()));
                REQUIRE(reloaded.has_value());
                CHECK(reloaded.value().compute_hash() == result.value().compute_hash());
            } else {
                CHECK_FALSE(result.error().message.empty());
            }
        }
    }
}

TEST_CASE("save corruption: decoded-size validation precedes allocation and bounds streaming frames") {
    const std::vector<std::uint8_t> plain(64 * 1024, 7);
    const auto known = pat::core::compress(plain);
    const auto unknown = without_frame_size(plain);
    for (const auto& packed : {known, unknown}) {
        const auto decoded = pat::core::decompress_bounded(packed, plain.size());
        REQUIRE(decoded.has_value());
        CHECK(decoded.value() == plain);
        CHECK_FALSE(pat::core::decompress_bounded(packed, 0).has_value());
        CHECK_FALSE(pat::core::decompress_bounded(packed, plain.size() - 1).has_value());
        CHECK_FALSE(pat::core::decompress_bounded(packed, std::size_t{1} << 31).has_value());
        CHECK_FALSE(pat::core::decompress_bounded(std::span(packed).first(packed.size() - 1), plain.size())
                        .has_value());
    }
    auto concatenated = known;
    concatenated.insert(concatenated.end(), unknown.begin(), unknown.end());
    auto twice = plain;
    twice.insert(twice.end(), plain.begin(), plain.end());
    const auto decoded = pat::core::decompress_bounded(concatenated, twice.size());
    REQUIRE(decoded.has_value());
    CHECK(decoded.value() == twice);
    CHECK_FALSE(pat::core::decompress_bounded(concatenated, plain.size()).has_value());

    auto saved = serialize_save(World(Date::from_ymd(1703, 1, 1), 376));
    for (const std::uint64_t size : {std::uint64_t{0}, std::uint64_t{1} << 31, UINT64_MAX}) {
        // Container v2: size is after magic, version, summary_size and summary_hash.
        store_le<std::uint64_t>(saved, 20, size);
        CHECK_FALSE(deserialize_save(saved).has_value());
    }
}
