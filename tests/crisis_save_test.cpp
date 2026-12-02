// E12-T03: save, migration and hash of the throne crisis (docs/dev/throne-crisis-model.md section 13):
// sections 72..78, hash parts 42..48, schema 16, the schema-15 and schema-16 fixtures, damaged sections,
// every prefix and flipped byte, and loads in the middle of a plot, an interregnum and a denunciation that
// continue like the original run.

#include "pat/core/bytes.hpp"
#include "pat/core/fixed.hpp"
#include "pat/sim/crisis/tables.hpp"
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
using namespace pat::sim::crisis;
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

constexpr std::uint16_t kRealmSection = 72;
constexpr std::uint16_t kSuspicionSection = 73;
constexpr std::uint16_t kThroneSection = 74;
constexpr std::uint16_t kPlotsSection = 75;
constexpr std::uint16_t kDenunciationsSection = 76;
constexpr std::uint16_t kStancesSection = 77;
constexpr std::uint16_t kCoupLogSection = 78;
constexpr std::array<std::uint16_t, 7> kCrisisSections{kRealmSection,
                                                       kSuspicionSection,
                                                       kThroneSection,
                                                       kPlotsSection,
                                                       kDenunciationsSection,
                                                       kStancesSection,
                                                       kCoupLogSection};
constexpr std::size_t kRealmPart = 42;
constexpr std::size_t kSuspicionPart = 43;
constexpr std::size_t kThronePart = 44;
constexpr std::size_t kPlotsPart = 45;
constexpr std::size_t kDenunciationPart = 46;
constexpr std::size_t kStancePart = 47;
constexpr std::size_t kCoupLogPart = 48;

// Row widths of section 13.1.
constexpr std::size_t kRealmBytes = 231;
constexpr std::size_t kSuspicionRow = 13;
constexpr std::size_t kClaimRow = 14;
constexpr std::size_t kPlotRow = 43;
constexpr std::size_t kMemberRow = 27;
constexpr std::size_t kDenunciationRow = 24;
constexpr std::size_t kStanceRow = 17;
constexpr std::size_t kCoupLogRow = 68;

Date today() {
    return Date::from_ymd(1703, 11, 20);
}

struct Fixture {
    World world{today(), 1611};
    CharacterId emperor;    // house 0
    CharacterId prince;     // house 0, a claimant
    CharacterId organizer;  // house 1
    CharacterId kinsman;    // house 1, a member
    CharacterId candidate;  // house 2, a claimant and a member
    CharacterId informer;   // house 3
    PlotId plot = 0;
};

CharacterId person(World& world, std::uint32_t house, int born) {
    CharacterInit init;
    init.dynasty = DynastyId(house);
    init.sex = Sex::Male;
    init.birth_date = Date::from_ymd(born, 3, 9);
    const CharacterId id = world.create_character(init);
    REQUIRE(id.valid());
    return id;
}

Fixture make_plain_world() {
    Fixture f;
    World& w = f.world;
    REQUIRE(w.enable_dynasty_mode());
    for (std::uint32_t i = 0; i < 4; ++i) {
        REQUIRE(w.create_dynasty(StringId(160 + i)) == DynastyId(i));
        REQUIRE(w.create_province(StringId(260 + i), DynastyId(i), Fixed32::from_int(300)) == ProvinceId(i));
    }
    f.emperor = person(w, 0, 1672);
    f.prince = person(w, 0, 1690);
    f.organizer = person(w, 1, 1660);
    f.kinsman = person(w, 1, 1681);
    f.candidate = person(w, 2, 1670);
    f.informer = person(w, 3, 1665);
    return f;
}

/// An enabled realm with every column away from its default.
Realm full_realm(const Fixture& f) {
    Realm r;
    r.enabled = 1;
    r.throne_house = DynastyId(0);
    r.line_house = DynastyId(0);
    r.emperor = f.emperor;
    r.reign_start = Date::from_ymd(1682, 4, 27);
    r.stability_x100 = 5800;
    r.stability_delta_x100 = -120;
    r.contrib_x100 = {700, -300, 450, -1200, 0, 200, -50, 900, -400};
    r.target_x100 = {650, -250, 500, -1100, 10, 150, -60, 950, -380};
    r.reason = {1, 2, 3, 4, 5, 6, 7, 8};
    r.last_calc = today() - 1;
    r.band = 1;
    r.phase = 1;
    r.max_phase = 2;
    r.phase_since = today() - 90;
    r.war_fatigue_x100 = 1500;
    r.church_conflict_x100 = 300;
    r.external_pressure_x100 = 700;
    r.purge_heat_x100 = 200;
    r.flags = kRealmAtWar;
    r.authority_x100 = 6000;
    r.illness = Illness::Unwell;
    r.illness_since = today() - 12;
    r.protect_until = today() + 30;
    r.agenda[0] = AgendaItem{1, 2, today() - 200, 4000};
    r.agenda[1] = AgendaItem{2, -1, today() - 40, 1250};
    r.agenda_date = today() - 5;
    r.agenda_noise_pm = -35;
    r.purge_target = DynastyId(3);
    r.guard_control_x100 = 6000;
    r.guard_shift_x100 = -150;
    r.quota_cursor = 7;
    r.incident_cursor = 3;
    return r;
}

/// Every table non-empty: suspicion, claims and support, a forming plot with three members and their
/// contributions, an unresolved denunciation of it, stances, and the outcome of an exposed earlier plot.
Fixture make_crisis_world() {
    Fixture f = make_plain_world();
    World& w = f.world;
    REQUIRE(w.set_crisis_realm(full_realm(f)));

    REQUIRE(w.set_crisis_suspicion(Suspicion{DynastyId(1), 4200, 1, today() - 30}));
    REQUIRE(w.set_crisis_suspicion(Suspicion{DynastyId(3), 8100, 3, today() - 3}));

    REQUIRE(w.set_crisis_claim(Claim{f.prince, DynastyId(0), ClaimBasis::Blood, today() - 20, 0}));
    REQUIRE(
        w.set_crisis_claim(Claim{f.candidate, DynastyId(2), ClaimBasis::Force, today() - 8, kClaimBySystem}));
    REQUIRE(w.set_crisis_claim_support(ClaimSupport{DynastyId(1), f.candidate, today() - 7}));
    REQUIRE(w.set_crisis_claim_support(ClaimSupport{DynastyId(3), f.prince, today() - 6}));

    // An earlier plot of house 3, exposed: only its outcome remains.
    Plot earlier;
    earlier.organizer = DynastyId(3);
    earlier.organizer_char = f.informer;
    earlier.candidate = f.prince;
    earlier.target = f.emperor;
    earlier.created = today() - 60;
    const auto earlier_id = w.add_crisis_plot(earlier);
    REQUIRE(earlier_id.has_value());
    REQUIRE(w.remove_crisis_plot(*earlier_id));
    CoupLogEntry exposed;
    exposed.plot = *earlier_id;
    exposed.date = today() - 50;
    exposed.organizer = DynastyId(3);
    exposed.candidate = f.prince;
    exposed.target = f.emperor;
    exposed.outcome = CoupOutcome::PlotExposed;
    exposed.terms = {100, 200, 300, 400, 500, 600, 700, 800, 900};
    REQUIRE(w.append_crisis_coup_log(exposed).has_value());

    Plot plot;
    plot.organizer = DynastyId(1);
    plot.organizer_char = f.organizer;
    plot.candidate = f.candidate;
    plot.target = f.emperor;
    plot.created = today() - 25;
    plot.secrecy_x100 = 6700;
    const auto id = w.add_crisis_plot(plot);
    REQUIRE(id.has_value());
    f.plot = *id;
    plot.id = *id;
    plot.readiness_x100 = 6500;
    plot.exposure_x100 = 1200;
    plot.known = kPlotKnown;
    REQUIRE(w.update_crisis_plot(plot));
    PlotMember member;
    member.plot = *id;
    member.character = f.kinsman;
    member.dynasty = DynastyId(1);
    member.role = PlotRole::Member;
    member.joined = today() - 20;
    REQUIRE(w.add_crisis_plot_member(member));
    member.contrib = {30, 0, 12, 5, 0};
    REQUIRE(w.update_crisis_plot_member(member));
    member.character = f.candidate;
    member.dynasty = DynastyId(2);
    member.contrib = {};
    REQUIRE(w.add_crisis_plot_member(member));
    member.contrib = {0, 40, 0, 0, 9};
    REQUIRE(w.update_crisis_plot_member(member));

    REQUIRE(
        w.add_crisis_denunciation(Denunciation{0, DynastyId(3), DynastyId(1), *id, today() - 2, today() + 28})
            .has_value());

    REQUIRE(
        w.set_crisis_stance(StanceRow{DynastyId(1), Stance::Plotter, -4000, today() - 100, today() - 10}));
    REQUIRE(w.set_crisis_stance(StanceRow{DynastyId(2), Stance::Opportunist, 500, today() - 100, kNoDate}));
    REQUIRE(w.set_crisis_stance(StanceRow{DynastyId(3), Stance::Loyalist, 7000, today() - 100, today() - 1}));
    pat::test::require_valid(w);
    return f;
}

/// The throne vacant (an interregnum in phase 3) and the plot executing its coup.
Fixture make_interregnum_world() {
    Fixture f = make_crisis_world();
    World& w = f.world;
    Realm r = w.crisis().realm;
    r.emperor = CharacterId{};
    r.interregnum_since = today() - 4;
    r.interregnum_until = today() + 26;
    r.interregnum_reason = InterregnumReason::Contested;
    r.phase = kCoupWindowPhase;
    r.max_phase = kCoupWindowPhase;
    r.phase_since = today() - 4;
    REQUIRE(w.set_crisis_realm(r));
    Plot plot = *w.find_crisis_plot(f.plot);
    plot.state = PlotState::Executing;
    plot.decision = today();
    REQUIRE(w.update_crisis_plot(plot));
    pat::test::require_valid(w);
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

/// Offset of the first row of the second table of a section whose first table has `rows` of `width`.
std::size_t second_table(std::size_t rows, std::size_t width) {
    return 4 + rows * width + 4;
}

void check_resume(const World& original) {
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
    CHECK(resumed.world().crisis() == continuous.world().crisis());
    pat::test::require_valid(resumed.world());
}

}  // namespace

TEST_CASE("crisis save: a world without a crisis writes nothing and hashes as before") {
    const Fixture f = make_plain_world();
    const auto bytes = state_bytes(f.world);
    for (const std::uint16_t id : kCrisisSections) {
        CHECK_FALSE(has_section(bytes, id));
    }
    const WorldHash hash = f.world.compute_hash();
    for (std::size_t part = kRealmPart; part <= kCoupLogPart + 1; ++part) {
        CHECK(hash.ext[part] == 0);
    }
    // The file of the previous schema is the same bytes with the older schema word.
    auto older = bytes;
    pat::test::store_le<std::uint32_t>(older, 0, 15);
    auto loaded = load_state(older);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().compute_hash() == hash);
    CHECK(loaded.value().crisis() == State{});
    CHECK(state_bytes(loaded.value()) == bytes);
    CHECK(World::kStateSchema == 16);
}

TEST_CASE("crisis save: every table round-trips with its hash, also through the container") {
    const Fixture f = make_crisis_world();
    const auto bytes = state_bytes(f.world);
    auto sections = sections_of(bytes);
    for (const std::uint16_t id : kCrisisSections) {
        CAPTURE(id);
        REQUIRE(has_section(bytes, id));
        CHECK(section(sections, id).version == 1);
    }
    CHECK(section(sections, kRealmSection).body.size() == kRealmBytes);
    CHECK(section(sections, kSuspicionSection).body.size() == 4 + 2 * kSuspicionRow);
    CHECK(section(sections, kPlotsSection).body.size() == 4 + kPlotRow + 4 + 3 * kMemberRow);
    CHECK(section(sections, kDenunciationsSection).body.size() == 4 + kDenunciationRow);
    CHECK(section(sections, kCoupLogSection).body.size() == 4 + kCoupLogRow);

    const WorldHash hash = f.world.compute_hash();
    for (std::size_t part = kRealmPart; part <= kCoupLogPart; ++part) {
        CHECK(hash.ext[part] != 0);
    }
    CHECK(hash.ext[kCoupLogPart + 1] == 0);  // part 49 is reserved

    auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().crisis() == f.world.crisis());
    CHECK(loaded.value().compute_hash() == hash);
    CHECK(state_bytes(loaded.value()) == bytes);
    CHECK(loaded.value().crisis_plot_of(f.kinsman) == f.plot);  // the derived indexes are rebuilt
    CHECK(loaded.value().crisis_claims_of(DynastyId(2)) == std::vector<CharacterId>{f.candidate});
    pat::test::require_valid(loaded.value());

    const auto file = serialize_save(f.world);
    auto from_file = deserialize_save(file);
    REQUIRE(from_file.has_value());
    CHECK(from_file.value().summary.state_schema == World::kStateSchema);
    CHECK(from_file.value().world.crisis() == f.world.crisis());
    CHECK(serialize_save(from_file.value().world) == file);
}

TEST_CASE("crisis save: an interregnum with an executing coup and a pressed claim round-trips") {
    const Fixture f = make_interregnum_world();
    const auto bytes = state_bytes(f.world);
    auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    const State& crisis = loaded.value().crisis();
    CHECK(crisis == f.world.crisis());
    CHECK_FALSE(crisis.realm.emperor.valid());
    CHECK(crisis.realm.interregnum_reason == InterregnumReason::Contested);
    CHECK(crisis.plots.front().state == PlotState::Executing);
    CHECK(loaded.value().find_crisis_claim_support(DynastyId(1))->claimant == f.candidate);
    CHECK(loaded.value().compute_hash() == f.world.compute_hash());
    CHECK(state_bytes(loaded.value()) == bytes);
}

TEST_CASE("crisis hash: every writer moves its own part (and the Realm for a new id) and the total") {
    Fixture f = make_plain_world();
    World& w = f.world;
    const WorldHash empty = w.compute_hash();
    const auto step = [&](const std::set<std::size_t>& expected, const std::function<void()>& change) {
        const WorldHash before = w.compute_hash();
        change();
        const WorldHash after = w.compute_hash();
        CHECK(changed_parts(before, after) == expected);
        CHECK_FALSE(after.total == before.total);
        pat::test::require_valid(w);
    };
    step({kRealmPart}, [&] { REQUIRE(w.set_crisis_realm(full_realm(f))); });
    step({kSuspicionPart},
         [&] { REQUIRE(w.set_crisis_suspicion(Suspicion{DynastyId(2), 900, 0, today()})); });
    step({kThronePart}, [&] {
        REQUIRE(w.set_crisis_claim(Claim{f.prince, DynastyId(0), ClaimBasis::Appointed, today(), 0}));
    });
    step({kThronePart},
         [&] { REQUIRE(w.set_crisis_claim_support(ClaimSupport{DynastyId(3), f.prince, today()})); });
    PlotId id = 0;
    step({kRealmPart, kPlotsPart}, [&] {
        Plot plot;
        plot.organizer = DynastyId(1);
        plot.organizer_char = f.organizer;
        plot.candidate = f.candidate;
        plot.target = f.emperor;
        plot.created = today();
        const auto added = w.add_crisis_plot(plot);
        REQUIRE(added.has_value());
        id = *added;
    });
    step({kPlotsPart}, [&] {
        PlotMember member;
        member.plot = id;
        member.character = f.kinsman;
        member.dynasty = DynastyId(1);
        member.joined = today();
        REQUIRE(w.add_crisis_plot_member(member));
    });
    step({kRealmPart, kDenunciationPart}, [&] {
        REQUIRE(w.add_crisis_denunciation(Denunciation{0, DynastyId(3), DynastyId(1), id, today(), today()})
                    .has_value());
    });
    step({kStancePart}, [&] {
        REQUIRE(w.set_crisis_stance(StanceRow{DynastyId(2), Stance::Loyalist, 0, today(), kNoDate}));
    });
    step({kRealmPart, kCoupLogPart}, [&] {
        CoupLogEntry entry;
        entry.plot = id;
        entry.date = today();
        entry.organizer = DynastyId(1);
        entry.candidate = f.candidate;
        entry.target = f.emperor;
        entry.outcome = CoupOutcome::PlotExposed;
        REQUIRE(w.append_crisis_coup_log(entry).has_value());
    });
    // The writers above leave the other parts alone; a world whose crisis was never enabled hashes as
    // before (checked in the first test), and only part 49 stays reserved.
    CHECK(w.compute_hash().ext[kCoupLogPart + 1] == 0);
    CHECK_FALSE(w.compute_hash().total == empty.total);
}

TEST_CASE("crisis save: the schema-15 fixture still loads with the same hash and no crisis") {
    const auto file = read_file(fixture_path("dynasty_v15_crisis.psv"));
    REQUIRE(file.has_value());
    auto loaded = deserialize_save(file.value());
    REQUIRE(loaded.has_value());
    const World& world = loaded.value().world;
    CHECK(loaded.value().summary.state_schema == 15);
    const WorldHash hash = world.compute_hash();
    // main cdf4ad5, schema 15 (generate_dynasty_v15_crisis.md)
    CHECK(hash.total == 17845222217375702145ULL);
    CHECK(hash.characters == 5111938776902141355ULL);
    CHECK(hash.ext[6] == 16562906623502336493ULL);   // the opinion
    CHECK(hash.ext[24] == 18434174826325811013ULL);  // the event flag
    CHECK(hash.ext[33] == 2980856776666532190ULL);   // the court office
    CHECK(hash.ext[38] == 17751861852522242762ULL);  // the feud pair
    CHECK(hash.ext[40] == 9031512306144296277ULL);   // the influence
    for (std::size_t part = kRealmPart; part <= kCoupLogPart; ++part) {
        CHECK(hash.ext[part] == 0);
    }
    CHECK(world.crisis() == State{});
    pat::test::require_valid(world);
    // Saved again it is a file of the current schema with the same state; its round-trip is byte-stable.
    const auto saved = serialize_save(world);
    const auto again = deserialize_save(saved);
    REQUIRE(again.has_value());
    CHECK(again.value().summary.state_schema == World::kStateSchema);
    CHECK(again.value().world.compute_hash() == hash);
    CHECK(serialize_save(again.value().world) == saved);
}

// Deliberate regeneration of the schema-16 fixture (only when the layout changes on purpose, with a new
// schema): PAT_REGEN_SAVE_FIXTURES=1 patriarch_tests -tc="crisis save: regenerate*". Prints the hashes
// to paste into the next test.
TEST_CASE("crisis save: regenerate the schema-16 fixture (only with PAT_REGEN_SAVE_FIXTURES=1)") {
    if (std::getenv("PAT_REGEN_SAVE_FIXTURES") == nullptr) {
        return;
    }
    const Fixture f = make_crisis_world();
    const World& world = f.world;
    REQUIRE(write_file_atomic(fixture_path("dynasty_v16_crisis.psv"), serialize_save(world)).has_value());
    const WorldHash hash = world.compute_hash();
    std::printf("total=%" PRIu64 "\n", hash.total);
    for (std::size_t part = kRealmPart; part <= kCoupLogPart; ++part) {
        std::printf("ext[%zu]=%" PRIu64 "\n", part, hash.ext[part]);
    }
}

TEST_CASE("crisis save: the schema-16 fixture keeps its bytes, state and hash") {
    const auto file = read_file(fixture_path("dynasty_v16_crisis.psv"));
    REQUIRE(file.has_value());
    auto loaded = deserialize_save(file.value());
    REQUIRE(loaded.has_value());
    const World& world = loaded.value().world;
    CHECK(loaded.value().summary.state_schema == 16);
    const Fixture f = make_crisis_world();
    CHECK(world.crisis() == f.world.crisis());
    CHECK(state_bytes(world) == state_bytes(f.world));
    CHECK(serialize_save(world) == file.value());
    const WorldHash hash = world.compute_hash();
    CHECK(hash == f.world.compute_hash());
    // E12-T03, schema 16; fixed forever for this fixture (parts 42..48).
    constexpr std::array<std::uint64_t, 7> kParts{
        16312740449835186320ULL,
        17591421914827950377ULL,
        4619375158599348062ULL,
        16555151088760791190ULL,
        13594515023438559227ULL,
        1347981771548041419ULL,
        15098758711112611975ULL,
    };
    CHECK(hash.total == 12818468531172185670ULL);
    for (std::size_t i = 0; i < kParts.size(); ++i) {
        CAPTURE(i);
        CHECK(hash.ext[kRealmPart + i] == kParts[i]);
    }
}

TEST_CASE("crisis save: a file of the previous schema cannot hold a crisis section") {
    const auto bytes = state_bytes(make_crisis_world().world);
    auto older = bytes;
    pat::test::store_le<std::uint32_t>(older, 0, 15);
    expect_rejected(older);
    auto newer = bytes;
    pat::test::store_le<std::uint32_t>(newer, 0, World::kStateSchema + 1);
    expect_rejected(newer);
    // Each section alone in a schema-15 file.
    for (const std::uint16_t id : kCrisisSections) {
        CAPTURE(id);
        auto one = edit_sections(bytes, [id](Sections& s) {
            std::erase_if(s.rows,
                          [id](const pat::test::Section& row) { return row.id >= 72 && row.id != id; });
        });
        pat::test::store_le<std::uint32_t>(one, 0, 15);
        expect_rejected(one);
    }
}

TEST_CASE("crisis save: crisis sections in a world without dynasty mode are refused") {
    World plain(today(), 3);
    for (std::uint32_t i = 0; i < 4; ++i) {
        REQUIRE(plain.create_dynasty(StringId(160 + i)) == DynastyId(i));
    }
    const auto crisis_bytes = state_bytes(make_crisis_world().world);
    auto crisis_sections = sections_of(crisis_bytes);
    const auto plain_bytes = state_bytes(plain);
    REQUIRE(load_state(plain_bytes).has_value());
    for (const std::uint16_t id : {kSuspicionSection, kStancesSection}) {
        CAPTURE(id);
        const pat::test::Section copy = section(crisis_sections, id);
        expect_rejected(edit_sections(plain_bytes, [&](Sections& s) { s.rows.push_back(copy); }));
    }
}

TEST_CASE("crisis sections: version, length, counts, order and repeats are checked before use") {
    const auto bytes = state_bytes(make_crisis_world().world);
    for (const std::uint16_t id : kCrisisSections) {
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
        if (id == kRealmSection) {
            continue;  // one bare row, no count
        }
        for (const std::uint32_t count :
             {std::uint32_t{40}, std::uint32_t{241}, std::numeric_limits<std::uint32_t>::max()}) {
            CAPTURE(count);
            expect_rejected(edit_sections(bytes, [&](Sections& s) {
                pat::test::store_le<std::uint32_t>(section(s, id).body, 0, count);
            }));
        }
    }
    // Rows out of order: the two suspicion rows swapped, a stance repeated.
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kSuspicionSection).body;
        std::swap_ranges(
            body.begin() + 4, body.begin() + 4 + kSuspicionRow, body.begin() + 4 + kSuspicionRow);
    }));
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kStancesSection).body;
        const std::vector<std::uint8_t> first(body.begin() + 4, body.begin() + 4 + kStanceRow);
        body.insert(body.begin() + 4, first.begin(), first.end());
        pat::test::store_le<std::uint32_t>(body, 0, 4);
    }));
}

TEST_CASE("crisis sections: unknown enumerations, references and counters a file may not carry are refused") {
    const Fixture f = make_crisis_world();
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
    const std::size_t members = second_table(1, kPlotRow);
    const std::size_t support = second_table(2, kClaimRow);
    const std::vector<std::function<void(Sections&)>> damage{
        // 72: enabled 2, phase and max phase 4, illness 3, interregnum reason 5, an unknown flag, an unknown
        // throne house and emperor, an agenda project 4, the plot counter not above the largest plot id
        u8_at(kRealmSection, 0, 2),
        u8_at(kRealmSection, 127, 4),
        u8_at(kRealmSection, 128, 4),
        u8_at(kRealmSection, 154, 3),
        u8_at(kRealmSection, 25, 5),
        u8_at(kRealmSection, 149, 0x80),
        u32_at(kRealmSection, 1, 999),
        u32_at(kRealmSection, 9, 999),
        u8_at(kRealmSection, 163, 4),
        u32_at(kRealmSection, 219, f.plot),
        i32_at(kRealmSection, 26, 10001),
        // 73: an unknown dynasty, band 4, a negative value
        u32_at(kSuspicionSection, 4 + kSuspicionRow, 999),
        u8_at(kSuspicionSection, 4 + 8, 4),
        i32_at(kSuspicionSection, 4 + 4, -1),
        // 74: basis 0 and 5, an unknown claimant, an unknown flag; support of an unknown claimant
        u8_at(kThroneSection, 4 + 8, 0),
        u8_at(kThroneSection, 4 + 8, 5),
        u32_at(kThroneSection, 4 + kClaimRow, 999),
        u8_at(kThroneSection, 4 + 13, 0x80),
        u32_at(kThroneSection, support + 4, 999),
        // 75: plot kind 2, state 0 and 4, an unknown known flag, id 0, an unknown organizer; a member of
        // role 3, of no plot, with a negative contribution
        u8_at(kPlotsSection, 4 + 4, 2),
        u8_at(kPlotsSection, 4 + 5, 0),
        u8_at(kPlotsSection, 4 + 5, 4),
        u8_at(kPlotsSection, 4 + 42, 0x80),
        u32_at(kPlotsSection, 4, 0),
        u32_at(kPlotsSection, 4 + 6, 999),
        u8_at(kPlotsSection, members + 12, 3),
        u32_at(kPlotsSection, members + 2 * kMemberRow, 99),
        u16_at(kPlotsSection, members + 17, 0xFFFF),
        // 76: the accused is the denouncer, a plot never handed out, id 0
        u32_at(kDenunciationsSection, 4 + 8, 3),
        u32_at(kDenunciationsSection, 4 + 12, 999),
        u32_at(kDenunciationsSection, 4, 0),
        // 77: stance 0 and 4 (Rebel is reserved), an unknown dynasty
        u8_at(kStancesSection, 4 + 4, 0),
        u8_at(kStancesSection, 4 + 4, 4),
        u32_at(kStancesSection, 4 + 2 * kStanceRow, 999),
        // 78: outcome 0 and 5, seq 0, a plot never handed out, a severity on an exposure
        u8_at(kCoupLogSection, 4 + 24, 0),
        u8_at(kCoupLogSection, 4 + 24, 5),
        u32_at(kCoupLogSection, 4, 0),
        u32_at(kCoupLogSection, 4 + 4, 999),
        u8_at(kCoupLogSection, 4 + 25, 2),
    };
    for (std::size_t i = 0; i < damage.size(); ++i) {
        CAPTURE(i);
        expect_rejected(edit_sections(bytes, damage[i]));
    }
    // The controls: values at their boundaries are accepted.
    const std::vector<std::function<void(Sections&)>> fine{
        i32_at(kRealmSection, 26, 10000),
        u8_at(kRealmSection, 128, 3),
        u32_at(kRealmSection, 219, f.plot + 5),
        u8_at(kThroneSection, 4 + 8, 4),
    };
    for (std::size_t i = 0; i < fine.size(); ++i) {
        CAPTURE(i);
        CHECK(load_state(edit_sections(bytes, fine[i])).has_value());
    }
}

TEST_CASE("crisis sections: no prefix and no flipped byte crashes the loader") {
    const auto bytes = state_bytes(make_crisis_world().world);
    for (std::size_t length = 0; length < bytes.size(); ++length) {
        CHECK_FALSE(load_state(std::span<const std::uint8_t>(bytes).first(length)).has_value());
    }
    std::size_t checked = 0;
    std::size_t total = 0;
    for (const std::uint16_t id : kCrisisSections) {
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

TEST_CASE("crisis save: a load in the middle of a plot and a denunciation continues like the original") {
    check_resume(make_crisis_world().world);
}

TEST_CASE("crisis save: a load in an interregnum with an executing coup continues like the original") {
    check_resume(make_interregnum_world().world);
}
