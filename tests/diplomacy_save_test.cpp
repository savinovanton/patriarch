// E15-T03: save, migration and hash of the diplomacy (docs/dev/diplomacy-model.md section 17): sections
// 112..118, hash part 62, schema 20, the ledger codes 206..209 of the pledge of peace, the schema-19 fixture
// and the schema-20 fixture with every table filled, damaged sections, every prefix and flipped byte, the
// sizes of the sections and a load in the middle of a treaty that continues like the original run.

#include "pat/core/bytes.hpp"
#include "pat/core/fixed.hpp"
#include "pat/sim/diplomacy/tables.hpp"
#include "pat/sim/economy/ledger.hpp"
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
#include <string>
#include <utility>
#include <vector>

#include "state_sections_fixture.hpp"
#include "test_bytes.hpp"
#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::diplomacy;
using pat::core::Fixed32;
using pat::core::StringId;
using pat::sim::economy::AccountRef;
using pat::sim::economy::LedgerCode;
using pat::test::edit_sections;
using pat::test::expect_rejected;
using pat::test::load_state;
using pat::test::section;
using pat::test::Sections;
using pat::test::sections_of;
using pat::test::state_bytes;

namespace {

constexpr std::uint16_t kMetaSection = 112;
constexpr std::uint16_t kRelationsSection = 113;
constexpr std::uint16_t kModsSection = 114;
constexpr std::uint16_t kTreatiesSection = 115;
constexpr std::uint16_t kOffersSection = 116;
constexpr std::uint16_t kFavorsSection = 117;
constexpr std::uint16_t kLogSection = 118;
constexpr std::array<std::uint16_t, 7> kDiplSections{kMetaSection,
                                                     kRelationsSection,
                                                     kModsSection,
                                                     kTreatiesSection,
                                                     kOffersSection,
                                                     kFavorsSection,
                                                     kLogSection};
constexpr std::size_t kPart = 62;

// Row widths of diplomacy-model.md section 17.1.
constexpr std::size_t kMetaBytes = 30;
constexpr std::size_t kRelationRow = 22;
constexpr std::size_t kModRow = 19;
constexpr std::size_t kTreatyRow = 42;
constexpr std::size_t kOfferRow = 42;
constexpr std::size_t kFavorRow = 13;
constexpr std::size_t kLogRecord = 29;

constexpr std::uint32_t kHouses = 6;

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

/// Houses with two members each (the second one can stand as a claimant or in a pact), a province each and
/// the economy on (the pledge lives in the ledger).
World make_plain_world(std::uint32_t houses = kHouses, bool economy = true) {
    World world(today(), 1707);
    REQUIRE(world.enable_dynasty_mode());
    for (std::uint32_t i = 0; i < houses; ++i) {
        REQUIRE(world.create_dynasty(StringId(100 + i)) == DynastyId(i));
        (void)person(world, i);
        (void)person(world, i);
    }
    for (std::uint32_t i = 0; i < houses; ++i) {
        REQUIRE(world.create_province(StringId(2000 + i), DynastyId(i), Fixed32::from_int(100)) ==
                ProvinceId(i));
    }
    if (economy) {
        REQUIRE(world.enable_economy());
    }
    return world;
}

DynastyId h(std::uint32_t i) {
    return DynastyId(i);
}

TreatyRow treaty(TreatyKind kind, std::uint32_t a, std::uint32_t b, int years = 3) {
    TreatyRow row;
    row.kind = kind;
    row.a = h(a);
    row.b = h(b);
    row.start = today() - 40;
    row.end = kind == TreatyKind::MarriagePact ? kNoDate : today() + 365 * years;
    row.amount_kop = kind == TreatyKind::Pledge ? 50'000 : 0;
    return row;
}

OfferRow offer(OfferKind kind, std::uint32_t from, std::uint32_t to) {
    OfferRow row;
    row.kind = kind;
    row.from = h(from);
    row.to = h(to);
    row.created = today() - 1;
    row.answer_on = today() + 6;
    switch (kind) {
        case OfferKind::Alliance:
        case OfferKind::ClaimSupport:
            row.months = 36;
            break;
        case OfferKind::Pledge:
            row.months = 24;
            row.amount_kop = 30'000;
            row.depositor = 1;
            break;
        case OfferKind::Favor:
            row.amount_kop = 10'000;
            row.favor_kind = FavorKind::Credit;
            break;
        default:
            break;
    }
    return row;
}

LogEntry log_row(std::uint32_t a, std::uint32_t b, LogKind kind, std::uint32_t ref) {
    LogEntry row;
    row.date = today() - 3;
    row.kind = kind;
    row.a = h(a);
    row.b = h(b);
    row.ref = ref;
    row.param = static_cast<std::uint16_t>(ref % 7);
    row.top = {20001, 20002, 20003};
    return row;
}

struct Fixture {
    World world = make_plain_world();
    std::uint32_t pledge = 0;    // the id of the pledge treaty
    std::uint32_t alliance = 0;  // the id of the alliance
};

/// Every table of the diplomacy filled: the meta with counters, relations with a feud, a trust, dates and
/// several modifiers, an alliance, a pledge (50 000 kop held by the crown in the ledger), a marriage pact, a
/// claim_support with the support put out, a pledge offer, a favour offer, a dissolve offer and a counter,
/// favours owed and a full ring of 64 records after 70 appended.
Fixture make_dipl_world() {
    Fixture f;
    World& w = f.world;
    REQUIRE(w.enable_diplomacy(kAiMayOfferToPlayer));

    const auto alliance = w.add_treaty(treaty(TreatyKind::Alliance, 0, 1));
    REQUIRE(alliance.has_value());
    f.alliance = *alliance;
    const auto pledge = w.add_treaty(treaty(TreatyKind::Pledge, 2, 3, 2));
    REQUIRE(pledge.has_value());
    f.pledge = *pledge;
    TreatyRow pact = treaty(TreatyKind::MarriagePact, 0, 2);
    pact.person_a = w.members_of(h(0)).front();
    pact.person_b = w.members_of(h(2)).back();
    REQUIRE(w.add_treaty(pact).has_value());
    TreatyRow claim = treaty(TreatyKind::ClaimSupport, 1, 3);
    claim.claimant = w.members_of(h(3)).back();
    claim.flags = kTreatyPublic | kTreatySupportPut;
    REQUIRE(w.add_treaty(claim).has_value());

    // The relation rows the treaties made, with the columns that the rules write.
    RelationRow row = *w.find_relation(h(0), h(1));
    row.trust = 71;
    row.flags = kRelationFeud;
    row.gift_ready = today() + 21;
    row.propose_ready = today() + 90;
    row.created = today() - 400;
    REQUIRE(w.set_relation(row));
    row = *w.find_relation(h(1), h(0));
    row.trust = 12;
    REQUIRE(w.set_relation(row));
    row = RelationRow{};
    row.a = h(4);
    row.b = h(5);
    row.trust = 0;
    row.created = today() - 5;
    REQUIRE(w.set_relation(row));

    const std::array<std::pair<std::uint16_t, int>, 4> reasons{
        std::pair<std::uint16_t, int>{static_cast<std::uint16_t>(RelationReason::Gift), 14},
        {static_cast<std::uint16_t>(RelationReason::TreatyHonoured), 6},
        {static_cast<std::uint16_t>(RelationReason::OfferRefused), -9},
        {static_cast<std::uint16_t>(RelationReason::Scenario), -100},
    };
    for (std::size_t i = 0; i < reasons.size(); ++i) {
        RelationMod mod;
        mod.a = h(0);
        mod.b = h(1);
        mod.reason = reasons[i].first;
        mod.initial = static_cast<std::int16_t>(reasons[i].second);
        mod.months_total = static_cast<std::uint8_t>(12 + 6 * i);
        mod.months_left = static_cast<std::uint8_t>(12 + 6 * i - i);
        mod.since = today() - static_cast<int>(30 * i);
        REQUIRE(w.set_relation_mod(mod));
    }
    RelationMod mod;
    mod.a = h(4);
    mod.b = h(5);
    mod.reason = 100;  // an event of E11
    mod.initial = -35;
    mod.months_total = 120;
    mod.months_left = 3;
    mod.since = today() - 2;
    REQUIRE(w.set_relation_mod(mod));

    REQUIRE(w.add_offer(offer(OfferKind::Pledge, 0, 4)).has_value());
    REQUIRE(w.add_offer(offer(OfferKind::Favor, 4, 1)).has_value());
    OfferRow dissolve = offer(OfferKind::Dissolve, 1, 0);
    dissolve.treaty = f.alliance;
    REQUIRE(w.add_offer(dissolve).has_value());
    OfferRow counter = offer(OfferKind::ClaimSupport, 5, 2);
    counter.claimant = w.members_of(h(2)).front();
    counter.round = 1;
    REQUIRE(w.add_offer(counter).has_value());

    FavorRow favor;
    favor.debtor = h(1);
    favor.creditor = h(0);
    favor.count = 2;
    favor.since = today() - 60;
    REQUIRE(w.set_favor(favor));
    favor.debtor = h(3);
    favor.creditor = h(4);
    favor.count = 1;
    favor.since = today() - 9;
    REQUIRE(w.set_favor(favor));

    for (std::uint32_t i = 0; i < 70; ++i) {
        REQUIRE(w.append_diplomacy_log(log_row(i % 5, 5, static_cast<LogKind>(1 + i % kLastLogKind), i))
                    .has_value());
    }
    REQUIRE(w.bump_diplomacy_counter(Counter::Signed));
    REQUIRE(w.bump_diplomacy_counter(Counter::Signed));
    REQUIRE(w.bump_diplomacy_counter(Counter::Broken));
    REQUIRE(w.bump_diplomacy_counter(Counter::Refused));
    REQUIRE(w.bump_diplomacy_counter(Counter::Expired));

    // The pledge of the treaty 2 -> 3 is held by the crown; an earlier one went back to a house: the four
    // codes of the pledge all have a line.
    (void)w.post_money(AccountRef::of(h(2)), LedgerCode::Adjustment, 200'000);
    (void)w.post_money(AccountRef::crown(), LedgerCode::Adjustment, 100'000);
    REQUIRE(w.transfer(AccountRef::of(h(2)),
                       AccountRef::crown(),
                       LedgerCode::PledgePosted,
                       LedgerCode::PledgeHeld,
                       50'000) == 50'000);
    REQUIRE(w.transfer(AccountRef::crown(),
                       AccountRef::of(h(4)),
                       LedgerCode::PledgeReleased,
                       LedgerCode::PledgePaid,
                       7'000) == 7'000);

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
    CHECK(resumed.world().diplomacy() == continuous.world().diplomacy());
}

}  // namespace

TEST_CASE("diplomacy save: a world without diplomacy writes nothing and hashes as before") {
    const World world = make_plain_world();
    const auto bytes = state_bytes(world);
    for (const std::uint16_t id : kDiplSections) {
        CHECK_FALSE(has_section(bytes, id));
    }
    const WorldHash hash = world.compute_hash();
    CHECK(hash.ext[kPart] == 0);
    // The file of the previous schema is the same bytes with the older schema word.
    auto older = bytes;
    pat::test::store_le<std::uint32_t>(older, 0, 19);
    auto loaded = load_state(older);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().compute_hash() == hash);
    CHECK(loaded.value().diplomacy() == State{});
    CHECK_FALSE(loaded.value().diplomacy_enabled());
    CHECK(state_bytes(loaded.value()) == bytes);
    CHECK(World::kStateSchema >= 20);
}

TEST_CASE("diplomacy save: an enabled diplomacy without any row saves only the meta") {
    World world = make_plain_world();
    REQUIRE(world.enable_diplomacy(0));
    const auto bytes = state_bytes(world);
    for (const std::uint16_t id : kDiplSections) {
        CAPTURE(id);
        CHECK(has_section(bytes, id) == (id == kMetaSection));
    }
    auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().diplomacy_enabled());
    CHECK(loaded.value().diplomacy().meta.next_treaty_id == 1);
    CHECK(loaded.value().diplomacy().meta.log_seq == 0);
    CHECK(loaded.value().compute_hash() == world.compute_hash());
    CHECK(world.compute_hash().ext[kPart] != 0);
    CHECK(state_bytes(loaded.value()) == bytes);
}

TEST_CASE("diplomacy save: every table round-trips with its hash, also through the container") {
    const Fixture f = make_dipl_world();
    const auto bytes = state_bytes(f.world);
    auto sections = sections_of(bytes);
    for (const std::uint16_t id : kDiplSections) {
        CAPTURE(id);
        REQUIRE(has_section(bytes, id));
        CHECK(section(sections, id).version == 1);
    }
    const State& d = f.world.diplomacy();
    CHECK(section(sections, kMetaSection).body.size() == kMetaBytes);
    CHECK(section(sections, kRelationsSection).body.size() == 4 + d.relations.size() * kRelationRow);
    CHECK(section(sections, kModsSection).body.size() == 4 + 5 * kModRow);
    CHECK(section(sections, kTreatiesSection).body.size() == 4 + 4 * kTreatyRow);
    CHECK(section(sections, kOffersSection).body.size() == 4 + 4 * kOfferRow);
    CHECK(section(sections, kFavorsSection).body.size() == 4 + 2 * kFavorRow);
    CHECK(section(sections, kLogSection).body.size() == 4 + 64 * kLogRecord);
    CHECK(d.meta.log_seq == 70);
    CHECK(d.log.front().seq == 7);
    CHECK(d.meta.next_treaty_id == 5);
    CHECK(d.meta.next_offer_id == 5);

    const WorldHash hash = f.world.compute_hash();
    CHECK(hash.ext[kPart] != 0);
    CHECK(hash.ext[kPart - 1] == 0);  // 62 is E15's alone; 61 is the AI's and 63 is E31's
    CHECK(hash.ext[kPart + 1] == 0);

    auto loaded = load_state(bytes);
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().diplomacy() == d);
    CHECK(loaded.value().compute_hash() == hash);
    CHECK(state_bytes(loaded.value()) == bytes);
    pat::test::require_valid(loaded.value());
    // The pledge in the ledger of the economy came along.
    const auto& accounts = loaded.value().economy().accounts;
    const auto crown = *loaded.value().resolve_account(AccountRef::crown());
    CHECK(accounts.open_line(crown, LedgerCode::PledgeHeld) == 50'000);
    CHECK(accounts.open_line(crown, LedgerCode::PledgeReleased) == -7'000);
    CHECK(accounts.open_line(*loaded.value().resolve_account(AccountRef::of(h(2))),
                             LedgerCode::PledgePosted) == -50'000);
    CHECK(accounts.open_line(*loaded.value().resolve_account(AccountRef::of(h(4))), LedgerCode::PledgePaid) ==
          7'000);

    const auto file = serialize_save(f.world);
    auto from_file = deserialize_save(file);
    REQUIRE(from_file.has_value());
    CHECK(from_file.value().summary.state_schema == World::kStateSchema);
    CHECK(from_file.value().world.diplomacy() == d);
    CHECK(serialize_save(from_file.value().world) == file);
}

TEST_CASE("diplomacy hash: every writer moves part 62 and the total, nothing else") {
    const Fixture f = make_dipl_world();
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
    const Parts only{kPart};

    CHECK(moved([](World& w) { REQUIRE(w.set_diplomacy_flags(0)); }) == only);
    CHECK(moved([](World& w) { REQUIRE(w.bump_diplomacy_counter(Counter::Signed)); }) == only);
    CHECK(moved([](World& w) { REQUIRE(w.bump_diplomacy_counter(Counter::Expired)); }) == only);

    // Every column of a relation row.
    const std::vector<std::function<void(RelationRow&)>> relation_columns{
        [](RelationRow& r) { r.trust = 72; },
        [](RelationRow& r) { r.flags = 0; },
        [](RelationRow& r) { r.gift_ready = r.gift_ready + 1; },
        [](RelationRow& r) { r.propose_ready = r.propose_ready + 1; },
        [](RelationRow& r) { r.created = r.created + 1; },
    };
    for (std::size_t i = 0; i < relation_columns.size(); ++i) {
        CAPTURE(i);
        CHECK(moved([&](World& w) {
                  RelationRow row = *w.find_relation(h(0), h(1));
                  relation_columns[i](row);
                  REQUIRE(w.set_relation(row));
              }) == only);
    }
    CHECK(moved([](World& w) {
              RelationRow row;
              row.a = h(5);
              row.b = h(0);
              row.trust = 51;
              row.created = today();
              REQUIRE(w.set_relation(row));
          }) == only);

    // Every column of a modifier (a modifier of the same reason is replaced in its slot).
    const std::vector<std::function<void(RelationMod&)>> mod_columns{
        [](RelationMod& m) { m.initial += 1; },
        [](RelationMod& m) { m.months_total += 1; },
        [](RelationMod& m) { m.months_left -= 1; },
        [](RelationMod& m) { m.since = m.since - 1; },
    };
    for (std::size_t i = 0; i < mod_columns.size(); ++i) {
        CAPTURE(i);
        CHECK(moved([&](World& w) {
                  RelationMod row =
                      *w.find_relation_mod(h(0), h(1), static_cast<std::uint16_t>(RelationReason::Gift));
                  mod_columns[i](row);
                  REQUIRE(w.set_relation_mod(row));
              }) == only);
    }
    CHECK(moved([](World& w) {
              REQUIRE(w.remove_relation_mod(h(0), h(1), static_cast<std::uint16_t>(RelationReason::Gift)));
          }) == only);

    // Every column of a treaty that the rules may rewrite.
    const std::vector<std::function<void(TreatyRow&)>> treaty_columns{
        [](TreatyRow& t) { t.end = t.end + 1; },
        [](TreatyRow& t) { t.start = t.start - 1; },
    };
    for (std::size_t i = 0; i < treaty_columns.size(); ++i) {
        CAPTURE(i);
        CHECK(moved([&](World& w) {
                  TreatyRow row = *w.find_treaty(f.alliance);
                  treaty_columns[i](row);
                  REQUIRE(w.replace_treaty(row));
              }) == only);
    }
    CHECK(moved([&](World& w) {
              TreatyRow row = *w.find_treaty(f.pledge);
              row.amount_kop -= 1;
              REQUIRE(w.replace_treaty(row));
          }) == only);
    CHECK(moved([](World& w) {
              TreatyRow row = *w.find_treaty(4);  // the claim support
              row.flags = kTreatyPublic;
              REQUIRE(w.replace_treaty(row));
          }) == only);
    CHECK(moved([](World& w) {
              TreatyRow row = *w.find_treaty(3);  // the marriage pact
              row.person_b = w.members_of(h(2)).front();
              REQUIRE(w.replace_treaty(row));
          }) == only);
    CHECK(moved([](World& w) { REQUIRE(w.remove_treaty(1)); }) == only);

    // Offers, favours and the journal.
    CHECK(moved([](World& w) { REQUIRE(w.remove_offer(2)); }) == only);
    CHECK(moved([](World& w) {
              OfferRow row = offer(OfferKind::Alliance, 3, 5);
              row.months = 37;
              REQUIRE(w.add_offer(row).has_value());
          }) == only);
    CHECK(moved([](World& w) {
              FavorRow row = *w.find_favor(h(1), h(0));
              row.count = 3;
              REQUIRE(w.set_favor(row));
          }) == only);
    CHECK(moved([](World& w) { REQUIRE(w.remove_favor(h(3), h(4))); }) == only);
    CHECK(moved([](World& w) {
              REQUIRE(w.append_diplomacy_log(log_row(0, 1, LogKind::Gift, 9)).has_value());
          }) == only);

    // The ledger is not in the part (the economy has its own), the pledge is.
    World with_pledge_back = f.world;
    REQUIRE(with_pledge_back.transfer(AccountRef::crown(),
                                      AccountRef::of(h(2)),
                                      LedgerCode::PledgeReleased,
                                      LedgerCode::PledgePaid,
                                      50'000) == 50'000);
    const Parts ledger_parts = changed_parts(before, with_pledge_back.compute_hash());
    CHECK(ledger_parts.contains(static_cast<std::size_t>(ExtPart::Economy)));
    CHECK_FALSE(ledger_parts.contains(kPart));

    // Emptying a table returns its section to nothing, and the part keeps standing while any content is.
    World no_offers = f.world;
    for (const OfferRow& row : std::vector<OfferRow>(f.world.diplomacy().offers)) {
        REQUIRE(no_offers.remove_offer(row.id));
    }
    CHECK_FALSE(has_section(state_bytes(no_offers), kOffersSection));
    CHECK(no_offers.compute_hash().ext[kPart] != 0);
}

TEST_CASE(
    "diplomacy hash: a table that holds the same relation rows in two worlds still tells a favour apart") {
    // Both worlds have the relation row 1 -> 0; only one of them owes a favour on it.
    World with_favor = make_plain_world(kHouses, false);
    REQUIRE(with_favor.enable_diplomacy(0));
    World without_favor = with_favor;
    FavorRow favor;
    favor.debtor = h(1);
    favor.creditor = h(0);
    favor.count = 1;
    favor.since = today() - 1;
    REQUIRE(with_favor.set_favor(favor));
    RelationRow row = *with_favor.find_relation(h(1), h(0));
    REQUIRE(without_favor.set_relation(row));
    CHECK(with_favor.diplomacy().relations == without_favor.diplomacy().relations);
    CHECK(with_favor.compute_hash().ext[kPart] != without_favor.compute_hash().ext[kPart]);
    CHECK(with_favor.compute_hash().total != without_favor.compute_hash().total);
}

TEST_CASE("diplomacy ledger: the codes 206..209 are issued, paired and posted by transfer only") {
    using economy::is_ledger_pair;
    using economy::is_transfer_code;
    CHECK(static_cast<int>(LedgerCode::PledgePosted) == 206);
    CHECK(static_cast<int>(LedgerCode::PledgeHeld) == 207);
    CHECK(static_cast<int>(LedgerCode::PledgeReleased) == 208);
    CHECK(static_cast<int>(LedgerCode::PledgePaid) == 209);
    for (const LedgerCode code : {LedgerCode::PledgePosted,
                                  LedgerCode::PledgeHeld,
                                  LedgerCode::PledgeReleased,
                                  LedgerCode::PledgePaid}) {
        CHECK(economy::is_issued(code));
        CHECK(is_transfer_code(code));
    }
    CHECK(is_ledger_pair(LedgerCode::PledgePosted, LedgerCode::PledgeHeld));
    CHECK(is_ledger_pair(LedgerCode::PledgeReleased, LedgerCode::PledgePaid));
    CHECK_FALSE(is_ledger_pair(LedgerCode::PledgeHeld, LedgerCode::PledgePosted));
    CHECK_FALSE(is_ledger_pair(LedgerCode::PledgePosted, LedgerCode::PledgePaid));
    // A gift and a favour are two single postings (diplomacy-model.md decision D11, F1): 106 and 13 stay
    // single codes, because E10, E12 and E14 post them alone.
    CHECK_FALSE(is_transfer_code(LedgerCode::GiftsBribes));
    CHECK_FALSE(is_transfer_code(LedgerCode::GrantsIn));
    CHECK_FALSE(is_ledger_pair(LedgerCode::GiftsBribes, LedgerCode::GrantsIn));
    // The dense lines follow the codes: the pledge lines lie between the interest and the adjustment.
    CHECK(*economy::ledger_index(LedgerCode::PledgePosted) ==
          *economy::ledger_index(LedgerCode::InterestCollected) + 1);
    CHECK(*economy::ledger_index(LedgerCode::Adjustment) ==
          *economy::ledger_index(LedgerCode::PledgePaid) + 1);
    CHECK(economy::kLedgerLineCount == 39);

    World world = make_plain_world();
    const AccountRef house = AccountRef::of(h(2));
    // The pledge leaves the house and is held by the crown; the sum of both lines over all accounts is 0.
    REQUIRE(world.transfer(
                house, AccountRef::crown(), LedgerCode::PledgePosted, LedgerCode::PledgeHeld, 700) == 700);
    REQUIRE(world.transfer(
                AccountRef::crown(), house, LedgerCode::PledgeReleased, LedgerCode::PledgePaid, 300) == 300);
    CHECK(world.treasury(house) == -400);
    CHECK(world.treasury(AccountRef::crown()) == 400);
    pat::test::require_valid(world);  // E-M3: both pairs cancel out over all the accounts
    CHECK(world.economy().accounts.open_line(*world.resolve_account(house), LedgerCode::PledgePosted) ==
          -700);
    CHECK(world.economy().accounts.open_line(*world.resolve_account(house), LedgerCode::PledgePaid) == 300);
}

TEST_CASE("diplomacy save: the schema-19 fixture still loads with the same hash and no diplomacy") {
    const auto file = read_file(fixture_path("19/m1_seed7_day365.psv"));
    REQUIRE(file.has_value());
    auto loaded = deserialize_save(file.value());
    REQUIRE(loaded.has_value());
    const World& world = loaded.value().world;
    CHECK(loaded.value().summary.state_schema == 19);
    const WorldHash hash = world.compute_hash();
    // main 72896f8, schema 19 (tests/data/saves/README.md): the M1 scenario after a year, the same state as
    // the schema-18 fixture (the AI and the diplomacy do not exist in it)
    CHECK(hash.total == 0x7255b74200c4c61bULL);
    CHECK(hash.total == loaded.value().summary.world_hash);
    CHECK(hash.ext[kPart] == 0);
    CHECK(world.diplomacy() == State{});
    CHECK_FALSE(world.diplomacy_enabled());
    pat::test::require_valid(world);
    // The economy of the file has no lines for the codes of the pledge: they read as zero.
    REQUIRE(world.economy_present());
    const auto& accounts = world.economy().accounts;
    for (std::size_t row = 0; row < accounts.size(); ++row) {
        for (const LedgerCode code : {LedgerCode::PledgePosted,
                                      LedgerCode::PledgeHeld,
                                      LedgerCode::PledgeReleased,
                                      LedgerCode::PledgePaid}) {
            CHECK(accounts.open_line(row, code) == 0);
        }
    }
    // Saved again it is a file of the current schema with the same state; its round-trip is byte-stable.
    const auto saved = serialize_save(world);
    const auto again = deserialize_save(saved);
    REQUIRE(again.has_value());
    CHECK(again.value().summary.state_schema == World::kStateSchema);
    CHECK(again.value().world.compute_hash() == hash);
    CHECK(serialize_save(again.value().world) == saved);
}

TEST_CASE("diplomacy save: the schema-19 file of the AI still loads without diplomacy") {
    const auto file = read_file(fixture_path("dynasty_v19_ai.psv"));
    REQUIRE(file.has_value());
    auto loaded = deserialize_save(file.value());
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().summary.state_schema == 19);
    CHECK(loaded.value().world.diplomacy() == State{});
    CHECK(loaded.value().world.ai_enabled());
}

// Deliberate regeneration of the schema-20 fixture (only when the layout changes on purpose, with a new
// schema): PAT_REGEN_SAVE_FIXTURES=1 patriarch_tests -tc="diplomacy save: regenerate*". Prints the hashes to
// paste into the next test. After the next schema bump the file is historical and is never regenerated.
TEST_CASE("diplomacy save: regenerate the schema-20 fixture (only with PAT_REGEN_SAVE_FIXTURES=1)") {
    if (std::getenv("PAT_REGEN_SAVE_FIXTURES") == nullptr) {
        return;
    }
    const Fixture f = make_dipl_world();
    REQUIRE(
        write_file_atomic(fixture_path("dynasty_v20_diplomacy.psv"), serialize_save(f.world)).has_value());
    const WorldHash hash = f.world.compute_hash();
    std::printf("total=%" PRIu64 "\n", hash.total);
    std::printf("ext[%zu]=%" PRIu64 "\n", kPart, hash.ext[kPart]);
}

TEST_CASE("diplomacy save: the schema-20 fixture keeps its state and hash") {
    const auto file = read_file(fixture_path("dynasty_v20_diplomacy.psv"));
    REQUIRE(file.has_value());
    auto loaded = deserialize_save(file.value());
    REQUIRE(loaded.has_value());
    const World& world = loaded.value().world;
    CHECK(loaded.value().summary.state_schema == 20);
    const Fixture f = make_dipl_world();
    CHECK(world.diplomacy() == f.world.diplomacy());
    CHECK(state_bytes(world) == state_bytes(f.world));
    const WorldHash hash = world.compute_hash();
    CHECK(hash == f.world.compute_hash());
    // E15-T03, schema 20; fixed forever for this fixture (part 62).
    CHECK(hash.total == 3028975908977548363ULL);
    CHECK(hash.ext[kPart] == 465148486385186890ULL);
}

TEST_CASE("diplomacy save: a file of the previous schema cannot hold a diplomacy section") {
    const auto bytes = state_bytes(make_dipl_world().world);
    auto older = bytes;
    pat::test::store_le<std::uint32_t>(older, 0, 19);
    expect_rejected(older);
    auto newer = bytes;
    pat::test::store_le<std::uint32_t>(newer, 0, World::kStateSchema + 1);
    expect_rejected(newer);
    // Each section alone in a schema-19 file.
    for (const std::uint16_t id : kDiplSections) {
        CAPTURE(id);
        auto one = edit_sections(bytes, [id](Sections& s) {
            std::erase_if(s.rows,
                          [id](const pat::test::Section& row) { return row.id >= 112 && row.id != id; });
        });
        pat::test::store_le<std::uint32_t>(one, 0, 19);
        expect_rejected(one);
    }
}

TEST_CASE("diplomacy save: diplomacy sections in a world without dynasty mode are refused") {
    World plain(today(), 3);
    for (std::uint32_t i = 0; i < kHouses; ++i) {
        REQUIRE(plain.create_dynasty(StringId(160 + i)) == DynastyId(i));
    }
    const auto dipl_bytes = state_bytes(make_dipl_world().world);
    auto dipl_sections = sections_of(dipl_bytes);
    const auto plain_bytes = state_bytes(plain);
    REQUIRE(load_state(plain_bytes).has_value());
    const pat::test::Section copy = section(dipl_sections, kMetaSection);
    expect_rejected(edit_sections(plain_bytes, [&](Sections& s) { s.rows.push_back(copy); }));
}

TEST_CASE("diplomacy sections: version, length, counts, order and repeats are checked before use") {
    const auto bytes = state_bytes(make_dipl_world().world);
    for (const std::uint16_t id : kDiplSections) {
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
                                          std::uint32_t{1},
                                          std::uint32_t{9000},
                                          std::numeric_limits<std::uint32_t>::max()}) {
            CAPTURE(count);
            expect_rejected(edit_sections(bytes, [&](Sections& s) {
                pat::test::store_le<std::uint32_t>(section(s, id).body, 0, count);
            }));
        }
    }
    // Rows out of order: two relation rows swapped, two treaties swapped, a favour repeated.
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kRelationsSection).body;
        std::swap_ranges(body.begin() + 4, body.begin() + 4 + kRelationRow, body.begin() + 4 + kRelationRow);
    }));
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kTreatiesSection).body;
        std::swap_ranges(body.begin() + 4, body.begin() + 4 + kTreatyRow, body.begin() + 4 + kTreatyRow);
    }));
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        auto& body = section(s, kFavorsSection).body;
        const std::vector<std::uint8_t> first(body.begin() + 4, body.begin() + 4 + kFavorRow);
        body.insert(body.begin() + 4, first.begin(), first.end());
        pat::test::store_le<std::uint32_t>(body, 0, 3);
    }));
}

TEST_CASE("diplomacy sections: rows a file may not carry are refused, the boundaries are accepted") {
    const Fixture f = make_dipl_world();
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
    const auto i64_at = [](std::uint16_t id, std::size_t at, std::int64_t value) {
        return [=](Sections& s) { pat::test::store_le<std::int64_t>(section(s, id).body, at, value); };
    };
    const std::int32_t day = today().days();
    // The rows: relations (0,1) (0,2) (1,0) (1,2)? -- the order is by key; the tests below read the position
    // of the row they damage from the table itself.
    const State& d = f.world.diplomacy();
    const auto relation_row = [&](std::uint32_t a, std::uint32_t b) {
        const auto at = std::ranges::find_if(
            d.relations, [&](const RelationRow& r) { return r.a == h(a) && r.b == h(b); });
        REQUIRE(at != d.relations.end());
        return 4 + static_cast<std::size_t>(at - d.relations.begin()) * kRelationRow;
    };
    const auto mod_row = [&](std::size_t index) { return 4 + index * kModRow; };
    const auto treaty_row = [](std::size_t index) {
        return 4 + index * kTreatyRow;
    };  // by id: 1 alliance, 2 pledge, 3 pact, 4 claim
    const auto offer_row = [](std::size_t index) {
        return 4 + index * kOfferRow;
    };  // 1 pledge, 2 favor, 3 dissolve, 4 claim
    const auto favor_row = [](std::size_t index) { return 4 + index * kFavorRow; };
    const auto record = [](std::size_t index) { return 4 + index * kLogRecord; };
    const std::size_t r01 = relation_row(0, 1);
    const std::size_t r10 = relation_row(1, 0);
    const std::size_t r45 = relation_row(4, 5);

    const std::vector<std::function<void(Sections&)>> damage{
        // 112: enabled 2 or 0 (a disabled diplomacy has rows), an unknown flag, a counter of the treaties at
        // 0 or not above the largest id, a counter of the offers at 0 or not above the largest id, a journal
        // counter that is not the last number
        u8_at(kMetaSection, 0, 2),
        u8_at(kMetaSection, 0, 0),
        u8_at(kMetaSection, 1, 0x80),
        u32_at(kMetaSection, 2, 0),
        u32_at(kMetaSection, 2, 4),
        u32_at(kMetaSection, 6, 0),
        u32_at(kMetaSection, 6, 4),
        u32_at(kMetaSection, 10, 69),
        u32_at(kMetaSection, 10, 71),
        // 113: an unknown house, a house with itself, trust 101, an unknown flag, a date in the future for
        // the creation, a date that is not a date, a row of an extinct pair is for the invariants
        u32_at(kRelationsSection, r01, 999),
        u32_at(kRelationsSection, r01 + 4, 0),
        u8_at(kRelationsSection, r01 + 8, 101),
        u8_at(kRelationsSection, r01 + 9, 0x02),
        i32_at(kRelationsSection, r01 + 18, day + 1),
        i32_at(kRelationsSection, r01 + 10, std::numeric_limits<std::int32_t>::max()),
        // a treaty without the row of its other side: the row 1 -> 0 gone (the offers and the favours need
        // it too), the row of the pact
        // 114: a pair without a row, slot 6, reason 0 / 200, initial 101, a term 0 / 121, months left above
        // the term, a date in the future, the slots of a pair not running 0..n-1, a reason twice
        u32_at(kModsSection, mod_row(0), 999),
        u8_at(kModsSection, mod_row(0) + 8, 6),
        u8_at(kModsSection, mod_row(1) + 8, 3),
        u16_at(kModsSection, mod_row(0) + 9, 0),
        u16_at(kModsSection, mod_row(0) + 9, 200),
        u16_at(kModsSection, mod_row(1) + 9, static_cast<std::uint16_t>(RelationReason::Gift)),
        u16_at(kModsSection, mod_row(0) + 11, 101),
        u8_at(kModsSection, mod_row(0) + 13, 0),
        u8_at(kModsSection, mod_row(0) + 13, 121),
        u8_at(kModsSection, mod_row(0) + 14, 0),
        u8_at(kModsSection, mod_row(0) + 14, 13),
        i32_at(kModsSection, mod_row(0) + 15, day + 1),
        // 115: an id of 0 or not below the counter, kind 0 / 5, a stranger or the same house, a start in the
        // future, an end before the start, an end on a pact, no end on an alliance, money on an alliance or
        // none on a pledge or too much, a claimant on an alliance or none on a claim or a dead one, persons
        // on an alliance, a flag without public or unknown
        u32_at(kTreatiesSection, treaty_row(0), 0),
        u32_at(kTreatiesSection, treaty_row(0), 5),
        u8_at(kTreatiesSection, treaty_row(0) + 4, 0),
        u8_at(kTreatiesSection, treaty_row(0) + 4, 5),
        u32_at(kTreatiesSection, treaty_row(0) + 5, 999),
        u32_at(kTreatiesSection, treaty_row(0) + 9, 0),
        i32_at(kTreatiesSection, treaty_row(0) + 13, day + 1),
        i32_at(kTreatiesSection, treaty_row(0) + 17, day - 100),
        i32_at(kTreatiesSection, treaty_row(2) + 17, day + 1),
        i32_at(kTreatiesSection, treaty_row(0) + 17, std::numeric_limits<std::int32_t>::min()),
        i64_at(kTreatiesSection, treaty_row(0) + 21, 5),
        i64_at(kTreatiesSection, treaty_row(1) + 21, 0),
        i64_at(kTreatiesSection, treaty_row(1) + 21, -1),
        i64_at(kTreatiesSection, treaty_row(1) + 21, 1'000'000'000'001LL),
        u32_at(kTreatiesSection, treaty_row(0) + 29, 0),
        u32_at(kTreatiesSection, treaty_row(3) + 29, 0xFFFFFFFFU),
        u32_at(kTreatiesSection, treaty_row(3) + 29, 99999),
        u32_at(kTreatiesSection, treaty_row(0) + 33, 0),
        u8_at(kTreatiesSection, treaty_row(0) + 41, 0),
        u8_at(kTreatiesSection, treaty_row(0) + 41, 0x03),
        u8_at(kTreatiesSection, treaty_row(0) + 41, 0x81),
        // 116: an id of 0 or not below the counter, kind 0 / 5 / 18, a stranger or the same house, a term 0 /
        // 121 for an alliance or one for a favour, money on a claim or none on a favour, a depositor of 2, a
        // claimant on a pledge or none on a claim, a treaty on a pledge or an absent one on a dissolve, a
        // favour kind on a pledge or none on a favour or 8, a creation in the future, an answer day before
        // it,
        // round 2
        u32_at(kOffersSection, offer_row(0), 0),
        u32_at(kOffersSection, offer_row(0), 5),
        u8_at(kOffersSection, offer_row(0) + 4, 0),
        u8_at(kOffersSection, offer_row(0) + 4, 5),
        u8_at(kOffersSection, offer_row(0) + 4, 18),
        u32_at(kOffersSection, offer_row(0) + 5, 999),
        u32_at(kOffersSection, offer_row(0) + 9, 0),
        u16_at(kOffersSection, offer_row(0) + 13, 0),
        u16_at(kOffersSection, offer_row(0) + 13, 121),
        u16_at(kOffersSection, offer_row(1) + 13, 12),
        i64_at(kOffersSection, offer_row(0) + 15, 0),
        i64_at(kOffersSection, offer_row(1) + 15, 0),
        i64_at(kOffersSection, offer_row(3) + 15, 5),
        u8_at(kOffersSection, offer_row(0) + 23, 2),
        u8_at(kOffersSection, offer_row(1) + 23, 1),
        u32_at(kOffersSection, offer_row(0) + 24, 5),
        u32_at(kOffersSection, offer_row(3) + 24, 0xFFFFFFFFU),
        u32_at(kOffersSection, offer_row(0) + 28, 1),
        u32_at(kOffersSection, offer_row(2) + 28, 0),
        u32_at(kOffersSection, offer_row(2) + 28, 2),
        u8_at(kOffersSection, offer_row(0) + 32, 1),
        u8_at(kOffersSection, offer_row(1) + 32, 0),
        u8_at(kOffersSection, offer_row(1) + 32, 8),
        i32_at(kOffersSection, offer_row(0) + 33, day + 1),
        i32_at(kOffersSection, offer_row(0) + 37, day - 20),
        u8_at(kOffersSection, offer_row(0) + 41, 2),
        // 117: a house with itself, a debt of 0 or 4, a date in the future, a debt without the relation row
        u32_at(kFavorsSection, favor_row(0), 999),
        u32_at(kFavorsSection, favor_row(0) + 4, 1),
        u8_at(kFavorsSection, favor_row(0) + 8, 0),
        u8_at(kFavorsSection, favor_row(0) + 8, 4),
        i32_at(kFavorsSection, favor_row(0) + 9, day + 1),
        // 118: a seq of 0, falling, repeated or with a gap, a date in the future, kind 0 / 17, a stranger or
        // the same house, the last number not the counter
        u32_at(kLogSection, record(0), 0),
        u32_at(kLogSection, record(1), 7),
        u32_at(kLogSection, record(5), 100),
        u32_at(kLogSection, record(63), 71),
        i32_at(kLogSection, record(3) + 4, day + 1),
        u8_at(kLogSection, record(3) + 8, 0),
        u8_at(kLogSection, record(3) + 8, 17),
        u32_at(kLogSection, record(3) + 9, 999),
        u32_at(kLogSection, record(3) + 13, 4),
    };
    for (std::size_t i = 0; i < damage.size(); ++i) {
        CAPTURE(i);
        expect_rejected(edit_sections(bytes, damage[i]));
    }
    // A treaty without a row, an offer without a row, a modifier without a row: the rows dropped.
    for (const std::size_t at : {r01, r10, r45}) {
        CAPTURE(at);
        expect_rejected(edit_sections(bytes, [&](Sections& s) {
            auto& body = section(s, kRelationsSection).body;
            body.erase(body.begin() + static_cast<std::ptrdiff_t>(at),
                       body.begin() + static_cast<std::ptrdiff_t>(at + kRelationRow));
            pat::test::store_le<std::uint32_t>(body, 0, static_cast<std::uint32_t>(d.relations.size() - 1));
        }));
    }
    // The tables whose whole section is dropped leave rows that need them.
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        std::erase_if(s.rows, [](const pat::test::Section& row) { return row.id == kRelationsSection; });
    }));
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        std::erase_if(s.rows, [](const pat::test::Section& row) { return row.id == kTreatiesSection; });
    }));
    // A disabled diplomacy (meta dropped) with rows is D-0.
    expect_rejected(edit_sections(bytes, [](Sections& s) {
        std::erase_if(s.rows, [](const pat::test::Section& row) { return row.id == kMetaSection; });
    }));
    // The controls: values at their boundaries are accepted.
    const std::vector<std::function<void(Sections&)>> fine{
        u32_at(kMetaSection, 2, 5),
        u32_at(kMetaSection, 6, 5),
        u32_at(kMetaSection, 2, 0xFFFFFFFFU),
        u32_at(kMetaSection, 14, 0xFFFFFFFFU),
        u8_at(kMetaSection, 1, 0),
        u8_at(kRelationsSection, r01 + 8, 100),
        u8_at(kRelationsSection, r01 + 8, 0),
        i32_at(kRelationsSection, r01 + 18, day),
        i32_at(kRelationsSection, r01 + 10, std::numeric_limits<std::int32_t>::min()),  // kNoDate
        u16_at(kModsSection, mod_row(0) + 11, 100),
        u8_at(kModsSection, mod_row(0) + 13, 120),
        i32_at(kModsSection, mod_row(0) + 15, day),
        i64_at(kTreatiesSection, treaty_row(1) + 21, 1),
        i64_at(kTreatiesSection, treaty_row(1) + 21, 1'000'000'000'000LL),
        i32_at(kTreatiesSection, treaty_row(0) + 17, day - 40),
        u8_at(kTreatiesSection, treaty_row(0) + 41, 0x01),
        u16_at(kOffersSection, offer_row(0) + 13, 120),
        u8_at(kOffersSection, offer_row(0) + 23, 0),
        i32_at(kOffersSection, offer_row(0) + 37, day - 1),
        u8_at(kOffersSection, offer_row(0) + 41, 1),
        u8_at(kFavorsSection, favor_row(0) + 8, 3),
        i32_at(kLogSection, record(3) + 4, day - 1000),
    };
    for (std::size_t i = 0; i < fine.size(); ++i) {
        CAPTURE(i);
        CHECK(load_state(edit_sections(bytes, fine[i])).has_value());
    }
}

TEST_CASE("diplomacy sections: no prefix and no flipped byte crashes the loader") {
    const auto bytes = state_bytes(make_dipl_world().world);
    for (std::size_t length = 0; length < bytes.size(); ++length) {
        CHECK_FALSE(load_state(std::span<const std::uint8_t>(bytes).first(length)).has_value());
    }
    std::size_t checked = 0;
    std::size_t total = 0;
    for (const std::uint16_t id : kDiplSections) {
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

TEST_CASE("diplomacy save: the sections stay within the budget of 4 and of 100 houses") {
    const auto bytes_of_diplomacy = [](const World& world) {
        const auto bytes = state_bytes(world);
        std::size_t size = 0;
        for (const auto& row : sections_of(bytes).rows) {
            if (row.id >= 112 && row.id <= 118) {
                size += row.body.size() + 8;  // the header of a section: id, version, length
            }
        }
        return size;
    };
    // Every house holds relation rows with the next ones (40 for a house in a large world, three in a small
    // one), with modifiers, eight treaties, offers, favours and a full ring.
    const auto fill = [](World& world, std::uint32_t houses, std::uint32_t rows_per_house) {
        REQUIRE(world.enable_diplomacy(0));
        for (std::uint32_t a = 0; a < houses; ++a) {
            for (std::uint32_t k = 1; k <= rows_per_house; ++k) {
                const std::uint32_t b = (a + k) % houses;
                RelationRow row;
                row.a = h(a);
                row.b = h(b);
                row.trust = static_cast<std::uint8_t>(30 + k);
                row.created = today() - 3;
                REQUIRE(world.set_relation(row));
                for (std::uint16_t reason = 1; reason <= 2; ++reason) {
                    RelationMod mod;
                    mod.a = h(a);
                    mod.b = h(b);
                    mod.reason = reason;
                    mod.initial = static_cast<std::int16_t>(5 * reason);
                    mod.months_total = 12;
                    mod.months_left = 9;
                    mod.since = today() - 20;
                    REQUIRE(world.set_relation_mod(mod));
                }
            }
        }
        for (std::uint32_t a = 0; a + 1 < houses; a += 2) {
            REQUIRE(world.add_treaty(treaty(TreatyKind::Alliance, a, a + 1)).has_value());
            REQUIRE(world.add_offer(offer(OfferKind::Favor, a + 1, a)).has_value());
        }
        for (std::size_t i = 0; i < kLogRing; ++i) {
            REQUIRE(world.append_diplomacy_log(log_row(0, 1, LogKind::Gift, static_cast<std::uint32_t>(i)))
                        .has_value());
        }
        pat::test::require_valid(world);
    };
    World small = make_plain_world(4, false);
    fill(small, 4, 3);
    CHECK(bytes_of_diplomacy(small) <= 20 * 1024);
    World large = make_plain_world(100, false);
    fill(large, 100, kMaxRelationsPerHouse);
    CHECK(bytes_of_diplomacy(large) <= 500 * 1024);
    auto loaded = load_state(state_bytes(large));
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().diplomacy() == large.diplomacy());
    CHECK(loaded.value().compute_hash() == large.compute_hash());
}

TEST_CASE("diplomacy save: a load in the middle of a treaty and a pledge continues like the original") {
    check_resume(make_dipl_world().world);
}
