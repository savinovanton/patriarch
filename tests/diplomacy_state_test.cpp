// E15-T02: the diplomacy tables of the World (docs/dev/diplomacy-model.md sections 4 and 16): storage API,
// bounds, referential integrity, the driving out of relation rows, the clean-up at a death and an extinction,
// the ascending walk and the structural invariants. Saving and hashing: E15-T03.

#include "pat/core/fixed.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/diplomacy/relations.hpp"
#include "pat/sim/diplomacy/rules.hpp"
#include "pat/sim/diplomacy/tables.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::diplomacy;
using pat::core::StringId;

namespace {

constexpr std::uint32_t kHouses = 12;

Date start() {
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

/// Every house has two members (the second one can die without an extinction).
World make_world(std::uint32_t houses = kHouses) {
    World world(start(), 1707);
    REQUIRE(world.enable_dynasty_mode());
    for (std::uint32_t i = 0; i < houses; ++i) {
        REQUIRE(world.create_dynasty(StringId(100 + i)) == DynastyId(i));
        (void)person(world, i);
        (void)person(world, i);
    }
    return world;
}

World make_dipl_world(std::uint32_t houses = kHouses) {
    World world = make_world(houses);
    REQUIRE(world.enable_diplomacy(0));
    return world;
}

DynastyId h(std::uint32_t i) {
    return DynastyId(i);
}

RelationRow relation(std::uint32_t a, std::uint32_t b, std::uint8_t trust = 50) {
    RelationRow row;
    row.a = h(a);
    row.b = h(b);
    row.trust = trust;
    row.created = start();
    return row;
}

RelationMod
mod(std::uint32_t a, std::uint32_t b, std::uint16_t reason, int initial, int total = 12, int left = 12) {
    RelationMod row;
    row.a = h(a);
    row.b = h(b);
    row.reason = reason;
    row.initial = static_cast<std::int16_t>(initial);
    row.months_total = static_cast<std::uint8_t>(total);
    row.months_left = static_cast<std::uint8_t>(left);
    row.since = start();
    return row;
}

TreatyRow treaty(TreatyKind kind, std::uint32_t a, std::uint32_t b) {
    TreatyRow row;
    row.kind = kind;
    row.a = h(a);
    row.b = h(b);
    row.start = start();
    row.end = kind == TreatyKind::MarriagePact ? kNoDate : start() + 365 * 3;
    row.amount_kop = kind == TreatyKind::Pledge ? 50'000 : 0;
    return row;
}

OfferRow offer(OfferKind kind, std::uint32_t from, std::uint32_t to) {
    OfferRow row;
    row.kind = kind;
    row.from = h(from);
    row.to = h(to);
    row.created = start();
    row.answer_on = start() + 3;
    switch (kind) {
        case OfferKind::Alliance:
        case OfferKind::ClaimSupport:
            row.months = 36;
            break;
        case OfferKind::Pledge:
            row.months = 36;
            row.amount_kop = 50'000;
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

FavorRow favor(std::uint32_t debtor, std::uint32_t creditor, std::uint8_t count = 1) {
    FavorRow row;
    row.debtor = h(debtor);
    row.creditor = h(creditor);
    row.count = count;
    row.since = start();
    return row;
}

LogEntry log_row(std::uint32_t a, std::uint32_t b, LogKind kind = LogKind::Signed) {
    LogEntry row;
    row.date = start();
    row.kind = kind;
    row.a = h(a);
    row.b = h(b);
    row.ref = 7;
    row.param = 2;
    row.top = {20001, 20002, 20003};
    return row;
}

bool invariant_fails(const World& world, const std::string& prefix) {
    for (const std::string& problem : world.check_invariants()) {
        if (problem.starts_with(prefix)) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE("diplomacy: a world without it has the default state and refuses every writer") {
    World world = make_world();
    CHECK(world.diplomacy() == State{});
    CHECK_FALSE(world.diplomacy_enabled());
    pat::test::require_valid(world);

    CHECK_FALSE(world.set_relation(relation(0, 1)));
    CHECK_FALSE(world.ensure_relation(h(0), h(1)));
    CHECK_FALSE(world.set_relation_mod(mod(0, 1, 1, 5)));
    CHECK_FALSE(world.add_treaty(treaty(TreatyKind::Alliance, 0, 1)).has_value());
    CHECK_FALSE(world.add_offer(offer(OfferKind::Alliance, 0, 1)).has_value());
    CHECK_FALSE(world.set_favor(favor(0, 1)));
    CHECK_FALSE(world.append_diplomacy_log(log_row(0, 1)).has_value());
    CHECK_FALSE(world.set_diplomacy_flags(0));
    CHECK_FALSE(world.bump_diplomacy_counter(Counter::Signed));
    CHECK(world.diplomacy() == State{});

    // A death and an extinction of a world without diplomacy touch nothing.
    REQUIRE(world.die(world.members_of(h(1)).front(), CauseOfDeath::Illness));
    CHECK(world.diplomacy() == State{});
    pat::test::require_valid(world);
}

TEST_CASE("diplomacy: enabling, the flags and the counters") {
    World world = make_world();
    CHECK_FALSE(world.enable_diplomacy(0x80));  // an unknown flag
    CHECK_FALSE(world.diplomacy_enabled());
    REQUIRE(world.enable_diplomacy(kAiMayOfferToPlayer));
    CHECK(world.diplomacy_enabled());
    CHECK(world.diplomacy().meta.flags == kAiMayOfferToPlayer);
    CHECK(world.diplomacy().meta.next_treaty_id == 1);
    CHECK(world.diplomacy().meta.next_offer_id == 1);
    CHECK_FALSE(world.enable_diplomacy(0));  // once
    pat::test::require_valid(world);

    CHECK_FALSE(world.set_diplomacy_flags(0x02));
    REQUIRE(world.set_diplomacy_flags(0));
    CHECK(world.diplomacy().meta.flags == 0);

    REQUIRE(world.bump_diplomacy_counter(Counter::Signed));
    REQUIRE(world.bump_diplomacy_counter(Counter::Signed));
    REQUIRE(world.bump_diplomacy_counter(Counter::Broken));
    REQUIRE(world.bump_diplomacy_counter(Counter::Refused));
    REQUIRE(world.bump_diplomacy_counter(Counter::Expired));
    CHECK(world.diplomacy().meta.signed_count == 2);
    CHECK(world.diplomacy().meta.broken == 1);
    CHECK(world.diplomacy().meta.refused == 1);
    CHECK(world.diplomacy().meta.expired == 1);
    pat::test::require_valid(world);
}

TEST_CASE("diplomacy: relation rows, their shape and the ascending walk") {
    World world = make_dipl_world();
    REQUIRE(world.set_relation(relation(3, 1, 70)));
    REQUIRE(world.set_relation(relation(0, 5)));
    REQUIRE(world.set_relation(relation(3, 0, 20)));
    REQUIRE(world.set_relation(relation(0, 2)));
    pat::test::require_valid(world);

    const auto& rows = world.diplomacy().relations;
    REQUIRE(rows.size() == 4);
    CHECK(rows[0].key() == std::pair{h(0), h(2)});
    CHECK(rows[1].key() == std::pair{h(0), h(5)});
    CHECK(rows[2].key() == std::pair{h(3), h(0)});
    CHECK(rows[3].key() == std::pair{h(3), h(1)});
    CHECK(world.relations_of(h(0)).size() == 2);
    CHECK(world.relations_of(h(3)).size() == 2);
    CHECK(world.relations_of(h(9)).empty());
    CHECK(world.find_relation(h(3), h(1))->trust == 70);
    CHECK(world.find_relation(h(1), h(3)) == nullptr);  // the direction matters

    // A repeat replaces the row.
    REQUIRE(world.set_relation(relation(3, 1, 10)));
    CHECK(world.find_relation(h(3), h(1))->trust == 10);
    CHECK(world.diplomacy().relations.size() == 4);

    // Shape.
    CHECK_FALSE(world.set_relation(relation(2, 2)));
    CHECK_FALSE(world.set_relation(relation(0, 99)));
    CHECK_FALSE(world.set_relation(relation(99, 0)));
    CHECK_FALSE(world.set_relation(relation(0, 7, 101)));
    RelationRow bad = relation(0, 7);
    bad.flags = 0x02;  // the reserved bits
    CHECK_FALSE(world.set_relation(bad));
    bad = relation(0, 7);
    bad.created = start() + 1;  // in the future
    CHECK_FALSE(world.set_relation(bad));
    bad = relation(0, 7);
    bad.gift_ready = Date::from_days(2'000'000);  // not a sane date
    CHECK_FALSE(world.set_relation(bad));
    bad = relation(0, 7);
    bad.flags = kRelationFeud;
    bad.gift_ready = start() + 30;
    bad.propose_ready = start() + 90;
    REQUIRE(world.set_relation(bad));
    pat::test::require_valid(world);

    // ensure_relation keeps what there is and creates a default row otherwise.
    REQUIRE(world.ensure_relation(h(3), h(1)));
    CHECK(world.find_relation(h(3), h(1))->trust == 10);
    REQUIRE(world.ensure_relation(h(4), h(1)));
    CHECK(world.find_relation(h(4), h(1))->trust == kDefaultTrust);
    CHECK(world.find_relation(h(4), h(1))->created == start());
    CHECK_FALSE(world.ensure_relation(h(4), h(4)));
    pat::test::require_valid(world);
}

TEST_CASE("diplomacy: the 41st row of a house drives out the least significant unpinned one") {
    World world = make_dipl_world(45);
    for (std::uint32_t b = 1; b <= 40; ++b) {
        REQUIRE(world.set_relation(relation(0, b)));
    }
    CHECK(world.relations_of(h(0)).size() == kMaxRelationsPerHouse);
    // b = 40 has a trust far from the default, b = 39 a modifier; the rest are equally insignificant.
    REQUIRE(world.set_relation(relation(0, 40, 90)));
    REQUIRE(world.set_relation_mod(mod(0, 39, 1, 10)));
    REQUIRE(world.set_relation_mod(mod(0, 38, 4, -5)));
    CHECK(world.relation_mods(h(0), h(38)).size() == 1);

    REQUIRE(world.set_relation(relation(0, 41, 55)));  // a little significant itself
    CHECK(world.relations_of(h(0)).size() == kMaxRelationsPerHouse);
    // Zero significance leaves with the greatest b among those: 37 (38 and 39 carry a modifier, 40 a trust).
    CHECK(world.find_relation(h(0), h(37)) == nullptr);
    CHECK(world.find_relation(h(0), h(36)) != nullptr);
    CHECK(world.find_relation(h(0), h(41)) != nullptr);
    CHECK(world.find_relation(h(0), h(40)) != nullptr);
    pat::test::require_valid(world);

    // The modifiers of a driven-out row go with it.
    REQUIRE(world.set_relation_mod(mod(0, 36, 1, 3)));
    REQUIRE(world.set_relation_mod(mod(0, 36, 4, 2)));  // 36 is now heavier than 35 and below
    REQUIRE(world.set_relation(relation(0, 42)));
    CHECK(world.find_relation(h(0), h(35)) == nullptr);
    CHECK(world.relation_mods(h(0), h(36)).size() == 2);
    CHECK(world.relation_mods(h(0), h(35)).empty());
    pat::test::require_valid(world);

    // Another house is not affected by the room of the first.
    REQUIRE(world.set_relation(relation(1, 0)));
    CHECK(world.relations_of(h(1)).size() == 1);
}

TEST_CASE("diplomacy: a pinned row is never driven out, with every row pinned the 41st is refused") {
    World world = make_dipl_world(45);
    for (std::uint32_t b = 1; b <= 40; ++b) {
        REQUIRE(world.set_favor(favor(0, b)));  // a favour pins the row debtor -> creditor
    }
    CHECK(world.relations_of(h(0)).size() == kMaxRelationsPerHouse);
    for (std::uint32_t b = 1; b <= 40; ++b) {
        CHECK(world.relation_pinned(h(0), h(b)));
        CHECK_FALSE(world.remove_relation(h(0), h(b)));
    }
    CHECK_FALSE(world.set_relation(relation(0, 41)));
    CHECK_FALSE(world.ensure_relation(h(0), h(41)));
    CHECK_FALSE(world.set_relation_mod(mod(0, 41, 1, 5)));
    CHECK_FALSE(world.add_offer(offer(OfferKind::Alliance, 0, 41)).has_value());
    CHECK_FALSE(world.add_treaty(treaty(TreatyKind::Alliance, 0, 41)).has_value());
    CHECK_FALSE(world.set_favor(favor(0, 41)));
    CHECK(world.diplomacy().relations.size() == kMaxRelationsPerHouse);
    CHECK(world.diplomacy().treaties.empty());  // nothing changed on a refusal
    CHECK(world.diplomacy().meta.next_treaty_id == 1);
    pat::test::require_valid(world);

    // Release one: the room is there again.
    REQUIRE(world.remove_favor(h(0), h(7)));
    CHECK_FALSE(world.relation_pinned(h(0), h(7)));
    REQUIRE(world.set_relation(relation(0, 41)));
    CHECK(world.find_relation(h(0), h(7)) == nullptr);  // the only unpinned row left
    pat::test::require_valid(world);
}

TEST_CASE("diplomacy: the opinion modifiers, their slots and the value now") {
    CHECK(mod_value(mod(0, 1, 1, 12)) == 12);
    CHECK(mod_value(mod(0, 1, 1, 12, 12, 6)) == 6);
    CHECK(mod_value(mod(0, 1, 1, -7, 12, 3)) == -1);  // truncated towards zero
    CHECK(mod_value(mod(0, 1, 1, 7, 12, 1)) == 0);

    World world = make_dipl_world();
    REQUIRE(world.set_relation_mod(mod(0, 1, 1, 6)));  // creates the row
    CHECK(world.find_relation(h(0), h(1)) != nullptr);
    REQUIRE(world.set_relation_mod(mod(0, 1, 4, -5)));
    REQUIRE(world.set_relation_mod(mod(0, 1, 7, -40)));
    {
        const auto mods = world.relation_mods(h(0), h(1));
        REQUIRE(mods.size() == 3);
        CHECK(mods[0].slot == 0);
        CHECK(mods[1].slot == 1);
        CHECK(mods[2].slot == 2);
        CHECK(mods[2].reason == 7);
    }
    // The same reason is replaced in its slot.
    RelationMod again = mod(0, 1, 4, -15, 24, 24);
    again.slot = 5;  // ignored
    REQUIRE(world.set_relation_mod(again));
    CHECK(world.relation_mods(h(0), h(1)).size() == 3);
    CHECK(world.find_relation_mod(h(0), h(1), 4)->initial == -15);
    CHECK(world.find_relation_mod(h(0), h(1), 4)->slot == 1);

    // Shape.
    CHECK_FALSE(world.set_relation_mod(mod(0, 1, 0, 5)));    // no reason
    CHECK_FALSE(world.set_relation_mod(mod(0, 1, 200, 5)));  // out of the space of the reasons
    CHECK_FALSE(world.set_relation_mod(mod(0, 1, 2, 101)));
    CHECK_FALSE(world.set_relation_mod(mod(0, 1, 2, 5, 0, 0)));
    CHECK_FALSE(world.set_relation_mod(mod(0, 1, 2, 5, 12, 13)));
    CHECK_FALSE(world.set_relation_mod(mod(0, 1, 2, 5, 121, 12)));
    CHECK_FALSE(world.set_relation_mod(mod(1, 1, 2, 5)));
    CHECK_FALSE(world.set_relation_mod(mod(0, 99, 2, 5)));
    CHECK(world.relation_mods(h(0), h(1)).size() == 3);

    // The 7th reason drives out the one with the least |value now|, the lower slot on a tie; the slots close
    // up.
    REQUIRE(world.set_relation_mod(mod(0, 1, 2, 3)));   // slot 3
    REQUIRE(world.set_relation_mod(mod(0, 1, 3, 3)));   // slot 4
    REQUIRE(world.set_relation_mod(mod(0, 1, 5, 20)));  // slot 5
    REQUIRE(world.relation_mods(h(0), h(1)).size() == kMaxModsPerRelation);
    REQUIRE(world.set_relation_mod(mod(0, 1, 6, -30)));  // drives out reason 2 (value 3, the lower slot)
    {
        const auto mods = world.relation_mods(h(0), h(1));
        REQUIRE(mods.size() == kMaxModsPerRelation);
        CHECK(world.find_relation_mod(h(0), h(1), 2) == nullptr);
        CHECK(world.find_relation_mod(h(0), h(1), 3) != nullptr);
        for (std::size_t i = 0; i < mods.size(); ++i) {
            CHECK(mods[i].slot == i);
        }
        CHECK(mods.back().reason == 6);
    }
    pat::test::require_valid(world);

    // Removing closes the slots up.
    REQUIRE(world.remove_relation_mod(h(0), h(1), 1));
    CHECK_FALSE(world.remove_relation_mod(h(0), h(1), 1));
    {
        const auto mods = world.relation_mods(h(0), h(1));
        REQUIRE(mods.size() == 5);
        for (std::size_t i = 0; i < mods.size(); ++i) {
            CHECK(mods[i].slot == i);
        }
    }
    // Other pairs keep their own slots.
    REQUIRE(world.set_relation_mod(mod(1, 0, 1, 4)));
    CHECK(world.relation_mods(h(1), h(0)).front().slot == 0);
    pat::test::require_valid(world);

    // A row with modifiers goes with them; an idle one is dropped, a held one is not.
    REQUIRE(world.remove_relation(h(0), h(1)));
    CHECK(world.relation_mods(h(0), h(1)).empty());
    REQUIRE(world.ensure_relation(h(5), h(6)));
    REQUIRE(world.set_relation(relation(5, 7, 60)));
    REQUIRE(world.set_favor(favor(5, 8)));
    REQUIRE(world.drop_idle_relations() ==
            1);  // (5, 6); (5, 7) has a trust, (5, 8) a favour, (1, 0) a modifier
    CHECK(world.find_relation(h(5), h(6)) == nullptr);
    CHECK(world.find_relation(h(5), h(8)) != nullptr);
    pat::test::require_valid(world);
}

TEST_CASE("diplomacy: treaties, their rows and their limits") {
    World world = make_dipl_world();
    const auto first = world.add_treaty(treaty(TreatyKind::Alliance, 0, 1));
    REQUIRE(first.has_value());
    CHECK(*first == 1);
    // The rows of both directions exist.
    CHECK(world.find_relation(h(0), h(1)) != nullptr);
    CHECK(world.find_relation(h(1), h(0)) != nullptr);
    CHECK(world.relation_pinned(h(0), h(1)));
    CHECK(world.relation_pinned(h(1), h(0)));
    CHECK_FALSE(world.remove_relation(h(1), h(0)));

    // One kind on a pair, in either order; another kind is fine.
    CHECK_FALSE(world.add_treaty(treaty(TreatyKind::Alliance, 0, 1)).has_value());
    CHECK_FALSE(world.add_treaty(treaty(TreatyKind::Alliance, 1, 0)).has_value());
    const auto pledge = world.add_treaty(treaty(TreatyKind::Pledge, 1, 0));
    REQUIRE(pledge.has_value());
    CHECK(*pledge == 2);  // the counter was not spent on the refusals
    CHECK(world.find_treaty(2)->a == h(1));
    CHECK(world.find_treaty_between(h(0), h(1), TreatyKind::Pledge)->id == 2);
    CHECK(world.find_treaty_between(h(0), h(2), TreatyKind::Pledge) == nullptr);
    CHECK(world.treaty_count_of(h(0)) == 2);

    // At most eight of a house, every kind together.
    for (std::uint32_t b = 2; b <= 7; ++b) {
        REQUIRE(world.add_treaty(treaty(TreatyKind::Alliance, 0, b)).has_value());
    }
    CHECK(world.treaty_count_of(h(0)) == kMaxTreatiesPerHouse);
    CHECK_FALSE(world.add_treaty(treaty(TreatyKind::Alliance, 0, 8)).has_value());
    CHECK_FALSE(world.add_treaty(treaty(TreatyKind::Alliance, 9, 0)).has_value());
    REQUIRE(world.add_treaty(treaty(TreatyKind::Alliance, 8, 9)).has_value());
    pat::test::require_valid(world);

    // The shape.
    CHECK_FALSE(world.add_treaty(treaty(TreatyKind::Alliance, 10, 10)).has_value());
    CHECK_FALSE(world.add_treaty(treaty(TreatyKind::Alliance, 10, 99)).has_value());
    TreatyRow bad = treaty(TreatyKind::Alliance, 10, 11);
    bad.kind = static_cast<TreatyKind>(9);
    CHECK_FALSE(world.add_treaty(bad).has_value());
    bad = treaty(TreatyKind::Alliance, 10, 11);
    bad.end = kNoDate;  // only a marriage pact has no end
    CHECK_FALSE(world.add_treaty(bad).has_value());
    bad = treaty(TreatyKind::Alliance, 10, 11);
    bad.end = start() - 1;
    CHECK_FALSE(world.add_treaty(bad).has_value());
    bad = treaty(TreatyKind::Alliance, 10, 11);
    bad.start = start() + 1;
    CHECK_FALSE(world.add_treaty(bad).has_value());
    bad = treaty(TreatyKind::Alliance, 10, 11);
    bad.amount_kop = 5;  // money is for a pledge
    CHECK_FALSE(world.add_treaty(bad).has_value());
    bad = treaty(TreatyKind::Pledge, 10, 11);
    bad.amount_kop = 0;
    CHECK_FALSE(world.add_treaty(bad).has_value());
    bad = treaty(TreatyKind::Pledge, 10, 11);
    bad.amount_kop = kMaxAmountKop + 1;
    CHECK_FALSE(world.add_treaty(bad).has_value());
    bad = treaty(TreatyKind::Alliance, 10, 11);
    bad.flags = 0;  // M1 treaties are public
    CHECK_FALSE(world.add_treaty(bad).has_value());
    bad = treaty(TreatyKind::Alliance, 10, 11);
    bad.flags = kTreatyPublic | kTreatySupportPut;  // only claim_support puts a support
    CHECK_FALSE(world.add_treaty(bad).has_value());
    bad = treaty(TreatyKind::MarriagePact, 10, 11);
    bad.end = start() + 5;
    CHECK_FALSE(world.add_treaty(bad).has_value());
    bad = treaty(TreatyKind::Alliance, 10, 11);
    bad.claimant = world.members_of(h(11)).front();
    CHECK_FALSE(world.add_treaty(bad).has_value());
    bad = treaty(TreatyKind::Alliance, 10, 11);
    bad.person_a = world.members_of(h(10)).front();
    CHECK_FALSE(world.add_treaty(bad).has_value());
    pat::test::require_valid(world);

    // A marriage pact has no end and may name the first pair.
    TreatyRow pact = treaty(TreatyKind::MarriagePact, 10, 11);
    pact.person_a = world.members_of(h(10)).front();
    pact.person_b = world.members_of(h(11)).front();
    const auto pact_id = world.add_treaty(pact);
    REQUIRE(pact_id.has_value());
    CHECK(world.find_treaty(*pact_id)->end == kNoDate);
    CHECK(world.find_treaty(*pact_id)->person_a == pact.person_a);
    pat::test::require_valid(world);

    // Replacing: the same id, kind and parties; the rest may change.
    TreatyRow changed = *world.find_treaty(1);
    changed.end = start() + 365 * 5;
    REQUIRE(world.replace_treaty(changed));
    CHECK(world.find_treaty(1)->end == start() + 365 * 5);
    changed.b = h(5);
    CHECK_FALSE(world.replace_treaty(changed));
    changed = *world.find_treaty(1);
    changed.kind = TreatyKind::Pledge;
    CHECK_FALSE(world.replace_treaty(changed));
    changed = *world.find_treaty(1);
    changed.id = 999;
    CHECK_FALSE(world.replace_treaty(changed));
    pat::test::require_valid(world);

    // Removing; the ids are not reused, the rows stay (the idle ones go with drop_idle_relations).
    REQUIRE(world.remove_treaty(2));
    CHECK_FALSE(world.remove_treaty(2));
    CHECK(world.find_treaty(2) == nullptr);
    CHECK(world.find_relation(h(1), h(0)) != nullptr);
    CHECK(world.relation_pinned(h(1), h(0)));  // the alliance still needs them
    const auto next = world.add_treaty(treaty(TreatyKind::Pledge, 1, 0));
    REQUIRE(next.has_value());
    CHECK(*next > *pact_id);
    pat::test::require_valid(world);
}

TEST_CASE("diplomacy: claim_support has one supporter, a living claimant and no money") {
    World world = make_dipl_world();
    const CharacterId claimant = world.members_of(h(1)).front();
    TreatyRow row = treaty(TreatyKind::ClaimSupport, 0, 1);
    CHECK_FALSE(world.add_treaty(row).has_value());  // no claimant
    row.claimant = claimant;
    row.flags = kTreatyPublic | kTreatySupportPut;
    REQUIRE(world.add_treaty(row).has_value());
    CHECK(world.find_treaty(1)->claimant == claimant);

    // A supporter supports one claim at a time (E12: one support per house).
    TreatyRow other = treaty(TreatyKind::ClaimSupport, 0, 2);
    other.claimant = world.members_of(h(2)).front();
    CHECK_FALSE(world.add_treaty(other).has_value());
    other.a = h(3);
    REQUIRE(world.add_treaty(other).has_value());
    pat::test::require_valid(world);
}

TEST_CASE("diplomacy: offers, their limits and their treaties") {
    World world = make_dipl_world();
    const auto a = world.add_offer(offer(OfferKind::Alliance, 0, 1));
    REQUIRE(a.has_value());
    CHECK(*a == 1);
    CHECK(world.find_relation(h(0), h(1)) != nullptr);  // the row from -> to
    CHECK(world.relation_pinned(h(0), h(1)));
    CHECK_FALSE(world.relation_pinned(h(1), h(0)));
    REQUIRE(world.add_offer(offer(OfferKind::Pledge, 1, 0)).has_value());  // either direction counts
    REQUIRE(world.add_offer(offer(OfferKind::Favor, 0, 1)).has_value());
    CHECK(world.offer_count_between(h(1), h(0)) == 3);
    CHECK_FALSE(world.add_offer(offer(OfferKind::Alliance, 1, 0)).has_value());  // at most 3 on a pair
    REQUIRE(world.add_offer(offer(OfferKind::Alliance, 0, 2)).has_value());
    pat::test::require_valid(world);

    // The shape.
    CHECK_FALSE(world.add_offer(offer(OfferKind::Alliance, 4, 4)).has_value());
    CHECK_FALSE(world.add_offer(offer(OfferKind::Alliance, 4, 99)).has_value());
    OfferRow bad = offer(OfferKind::Alliance, 4, 5);
    bad.kind = static_cast<OfferKind>(5);
    CHECK_FALSE(world.add_offer(bad).has_value());
    bad = offer(OfferKind::Alliance, 4, 5);
    bad.months = 0;
    CHECK_FALSE(world.add_offer(bad).has_value());
    bad = offer(OfferKind::Alliance, 4, 5);
    bad.months = 121;
    CHECK_FALSE(world.add_offer(bad).has_value());
    bad = offer(OfferKind::Favor, 4, 5);
    bad.months = 12;
    CHECK_FALSE(world.add_offer(bad).has_value());
    bad = offer(OfferKind::Pledge, 4, 5);
    bad.amount_kop = 0;
    CHECK_FALSE(world.add_offer(bad).has_value());
    bad = offer(OfferKind::Alliance, 4, 5);
    bad.amount_kop = 10;
    CHECK_FALSE(world.add_offer(bad).has_value());
    bad = offer(OfferKind::Pledge, 4, 5);
    bad.depositor = 2;
    CHECK_FALSE(world.add_offer(bad).has_value());
    bad = offer(OfferKind::Alliance, 4, 5);
    bad.depositor = 1;
    CHECK_FALSE(world.add_offer(bad).has_value());
    bad = offer(OfferKind::Favor, 4, 5);
    bad.favor_kind = FavorKind::None;
    CHECK_FALSE(world.add_offer(bad).has_value());
    bad = offer(OfferKind::Alliance, 4, 5);
    bad.favor_kind = FavorKind::Credit;
    CHECK_FALSE(world.add_offer(bad).has_value());
    bad = offer(OfferKind::Alliance, 4, 5);
    bad.round = 2;
    CHECK_FALSE(world.add_offer(bad).has_value());
    bad = offer(OfferKind::Alliance, 4, 5);
    bad.answer_on = start() - 1;
    CHECK_FALSE(world.add_offer(bad).has_value());
    bad = offer(OfferKind::Alliance, 4, 5);
    bad.created = start() + 1;
    bad.answer_on = start() + 5;
    CHECK_FALSE(world.add_offer(bad).has_value());
    bad = offer(OfferKind::ClaimSupport, 4, 5);  // no claimant
    CHECK_FALSE(world.add_offer(bad).has_value());
    bad.claimant = world.members_of(h(5)).front();
    REQUIRE(world.add_offer(bad).has_value());
    bad = offer(OfferKind::Alliance, 4, 6);
    bad.claimant = world.members_of(h(5)).front();
    CHECK_FALSE(world.add_offer(bad).has_value());
    bad = offer(OfferKind::Alliance, 4, 6);
    bad.treaty = 1;
    CHECK_FALSE(world.add_offer(bad).has_value());
    pat::test::require_valid(world);

    // dissolve needs a treaty of the same pair.
    OfferRow dissolve = offer(OfferKind::Dissolve, 7, 8);
    CHECK_FALSE(world.add_offer(dissolve).has_value());
    const auto treaty_id = world.add_treaty(treaty(TreatyKind::Alliance, 7, 8));
    REQUIRE(treaty_id.has_value());
    dissolve.treaty = *treaty_id;
    dissolve.from = h(7);
    dissolve.to = h(9);
    CHECK_FALSE(world.add_offer(dissolve).has_value());  // another pair
    dissolve.to = h(8);
    const auto dissolve_id = world.add_offer(dissolve);
    REQUIRE(dissolve_id.has_value());
    pat::test::require_valid(world);

    // Ending the treaty voids the offer to end it, with a record.
    REQUIRE(world.remove_treaty(*treaty_id));
    CHECK(world.find_offer(*dissolve_id) == nullptr);
    REQUIRE(world.diplomacy().log.size() == 1);
    CHECK(world.diplomacy().log.front().kind == LogKind::Void);
    CHECK(world.diplomacy().log.front().ref == *dissolve_id);
    CHECK(world.diplomacy().log.front().param == static_cast<std::uint16_t>(OfferKind::Dissolve));
    pat::test::require_valid(world);

    // Removal.
    REQUIRE(world.remove_offer(1));
    CHECK_FALSE(world.remove_offer(1));
    CHECK(world.find_offer(1) == nullptr);
    CHECK(world.find_offer(2) != nullptr);
}

TEST_CASE("diplomacy: the inbox of the player holds two offers of treaties, one from a house") {
    World world = make_dipl_world();
    pat::test::start_game(world, h(0));

    REQUIRE(world.add_offer(offer(OfferKind::Alliance, 1, 0)).has_value());
    CHECK_FALSE(world.add_offer(offer(OfferKind::Pledge, 1, 0)).has_value());  // one from a house
    REQUIRE(world.add_offer(offer(OfferKind::Alliance, 2, 0)).has_value());
    CHECK_FALSE(world.add_offer(offer(OfferKind::Alliance, 3, 0)).has_value());  // two in all
    // What is not an offer of a treaty from an AI house to the player does not count.
    REQUIRE(world.add_offer(offer(OfferKind::Favor, 3, 0)).has_value());
    OfferRow counter = offer(OfferKind::Alliance, 4, 0);
    counter.round = 1;
    REQUIRE(world.add_offer(counter).has_value());
    REQUIRE(world.add_offer(offer(OfferKind::Alliance, 0, 5)).has_value());  // from the player
    REQUIRE(world.add_offer(offer(OfferKind::Alliance, 6, 7)).has_value());  // between AI houses
    pat::test::require_valid(world);

    // Answering frees the room.
    REQUIRE(world.remove_offer(1));
    REQUIRE(world.add_offer(offer(OfferKind::Alliance, 3, 0)).has_value());
    pat::test::require_valid(world);
}

TEST_CASE("diplomacy: favours owed") {
    World world = make_dipl_world();
    REQUIRE(world.set_favor(favor(3, 1, 2)));
    REQUIRE(world.set_favor(favor(1, 3)));
    REQUIRE(world.set_favor(favor(1, 2)));
    const auto& rows = world.diplomacy().favors;
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].key() == std::pair{h(1), h(2)});
    CHECK(rows[1].key() == std::pair{h(1), h(3)});
    CHECK(rows[2].key() == std::pair{h(3), h(1)});
    CHECK(world.find_favor(h(3), h(1))->count == 2);
    CHECK(world.find_relation(h(3), h(1)) != nullptr);  // the row debtor -> creditor
    REQUIRE(world.set_favor(favor(3, 1, 3)));           // replaced
    CHECK(world.find_favor(h(3), h(1))->count == 3);
    CHECK_FALSE(world.set_favor(favor(3, 1, 4)));  // at most 3 owed
    CHECK_FALSE(world.set_favor(favor(3, 1, 0)));  // a row with none is removed, not stored
    CHECK_FALSE(world.set_favor(favor(2, 2)));
    CHECK_FALSE(world.set_favor(favor(2, 99)));
    FavorRow future = favor(4, 5);
    future.since = start() + 1;
    CHECK_FALSE(world.set_favor(future));
    CHECK(world.find_favor(h(3), h(1))->count == 3);
    pat::test::require_valid(world);
    REQUIRE(world.remove_favor(h(3), h(1)));
    CHECK_FALSE(world.remove_favor(h(3), h(1)));
    CHECK(world.find_favor(h(3), h(1)) == nullptr);
    pat::test::require_valid(world);
}

TEST_CASE("diplomacy: the ring of the journal holds 64 records and the numbers go on") {
    World world = make_dipl_world();
    CHECK(world.diplomacy().meta.log_seq == 0);
    for (std::uint32_t i = 1; i <= 70; ++i) {
        const auto seq = world.append_diplomacy_log(log_row(i % 3, 3 + i % 4));
        REQUIRE(seq.has_value());
        CHECK(*seq == i);
    }
    const auto& log = world.diplomacy().log;
    REQUIRE(log.size() == kLogRing);
    CHECK(log.front().seq == 7);  // the oldest six left
    CHECK(log.back().seq == 70);
    CHECK(world.diplomacy().meta.log_seq == 70);
    pat::test::require_valid(world);

    // The shape; a refusal does not spend a number.
    LogEntry bad = log_row(0, 1);
    bad.kind = static_cast<LogKind>(0);
    CHECK_FALSE(world.append_diplomacy_log(bad).has_value());
    bad = log_row(0, 1);
    bad.kind = static_cast<LogKind>(17);
    CHECK_FALSE(world.append_diplomacy_log(bad).has_value());
    CHECK_FALSE(world.append_diplomacy_log(log_row(2, 2)).has_value());
    CHECK_FALSE(world.append_diplomacy_log(log_row(2, 99)).has_value());
    bad = log_row(0, 1);
    bad.date = start() + 1;
    CHECK_FALSE(world.append_diplomacy_log(bad).has_value());
    CHECK(world.diplomacy().meta.log_seq == 70);
    // A record is history: a treaty that is gone since does not make it wrong.
    bad = log_row(0, 1);
    bad.ref = 424242;
    REQUIRE(world.append_diplomacy_log(bad).has_value());
    pat::test::require_valid(world);
}

TEST_CASE("diplomacy: a death clears the references to the dead person") {
    World world = make_dipl_world();
    const CharacterId head = world.members_of(h(1)).front();
    const CharacterId spouse = world.members_of(h(2)).front();
    const CharacterId claimant = world.members_of(h(4)).back();
    const CharacterId survivor = world.members_of(h(4)).front();

    TreatyRow pact = treaty(TreatyKind::MarriagePact, 1, 2);
    pact.person_a = head;
    pact.person_b = spouse;
    const auto pact_id = world.add_treaty(pact);
    REQUIRE(pact_id.has_value());
    TreatyRow support = treaty(TreatyKind::ClaimSupport, 3, 4);
    support.claimant = claimant;
    support.flags = kTreatyPublic;
    const auto support_id = world.add_treaty(support);
    REQUIRE(world.add_treaty(treaty(TreatyKind::Alliance, 3, 5)).has_value());
    REQUIRE(support_id.has_value());
    OfferRow wanted = offer(OfferKind::ClaimSupport, 6, 4);
    wanted.claimant = claimant;
    const auto offer_id = world.add_offer(wanted);
    REQUIRE(offer_id.has_value());
    OfferRow other = offer(OfferKind::ClaimSupport, 7, 4);
    other.claimant = survivor;
    REQUIRE(world.add_offer(other).has_value());
    pat::test::require_valid(world);

    // The head of a house dies: the house goes on, the person in a pact is not named any more.
    REQUIRE(world.die(head, CauseOfDeath::Illness));
    pat::test::require_valid(world);                // at once: no waiting a day
    CHECK(world.find_treaty(*pact_id) != nullptr);  // the pact lives on: its end is a rule of E15-T09
    CHECK_FALSE(world.find_treaty(*pact_id)->person_a.valid());
    CHECK(world.find_treaty(*pact_id)->person_b == spouse);
    CHECK(world.diplomacy().log.empty());

    // The claimant dies: his support ends without a penalty (ClaimGone), the offer for him goes empty.
    REQUIRE(world.die(claimant, CauseOfDeath::Illness));
    pat::test::require_valid(world);
    CHECK(world.find_treaty(*support_id) == nullptr);
    CHECK(world.find_offer(*offer_id) == nullptr);
    REQUIRE(world.diplomacy().log.size() == 2);
    const auto& ended = world.diplomacy().log[0];
    CHECK(ended.kind == LogKind::Ended);
    CHECK(ended.a == h(3));
    CHECK(ended.b == h(4));
    CHECK(ended.ref == *support_id);
    CHECK(ended.param == static_cast<std::uint16_t>(TreatyEnd::ClaimGone));
    const auto& voided = world.diplomacy().log[1];
    CHECK(voided.kind == LogKind::Void);
    CHECK(voided.ref == *offer_id);
    CHECK(voided.param == static_cast<std::uint16_t>(OfferKind::ClaimSupport));
    // What does not name the dead stays.
    CHECK(world.diplomacy().offers.size() == 1);
    CHECK(world.treaty_count_of(h(3)) == 1);

    // And nothing can aim at him any more.
    TreatyRow again = treaty(TreatyKind::ClaimSupport, 3, 4);
    again.claimant = claimant;
    CHECK_FALSE(world.add_treaty(again).has_value());
    OfferRow again_offer = offer(OfferKind::ClaimSupport, 6, 4);
    again_offer.claimant = claimant;
    CHECK_FALSE(world.add_offer(again_offer).has_value());
}

TEST_CASE("diplomacy: an extinction removes the offers, favours and unpinned rows of the house") {
    World world = make_dipl_world();
    // House 1 has two members; both die.
    const std::vector<CharacterId> members(world.members_of(h(1)).begin(), world.members_of(h(1)).end());
    REQUIRE(members.size() == 2);

    REQUIRE(world.add_treaty(treaty(TreatyKind::Pledge, 1, 2)).has_value());
    REQUIRE(world.add_offer(offer(OfferKind::Alliance, 1, 3)).has_value());
    REQUIRE(world.add_offer(offer(OfferKind::Alliance, 4, 1)).has_value());
    REQUIRE(world.add_offer(offer(OfferKind::Alliance, 4, 5)).has_value());
    REQUIRE(world.set_favor(favor(1, 6)));
    REQUIRE(world.set_favor(favor(6, 1)));
    REQUIRE(world.set_favor(favor(6, 7)));
    REQUIRE(world.set_relation(relation(8, 1, 80)));
    REQUIRE(world.set_relation_mod(mod(1, 9, 1, 8)));
    REQUIRE(world.set_relation_mod(mod(8, 9, 1, 8)));
    pat::test::require_valid(world);

    REQUIRE(world.die(members[0], CauseOfDeath::Illness));
    CHECK_FALSE(world.dynasty_extinct(h(1)));
    CHECK(world.diplomacy().offers.size() == 3);  // not yet
    REQUIRE(world.die(members[1], CauseOfDeath::Illness));
    REQUIRE(world.dynasty_extinct(h(1)));
    pat::test::require_valid(world);

    // The offers and the favours are gone, each offer with a record.
    REQUIRE(world.diplomacy().offers.size() == 1);
    CHECK(world.diplomacy().offers.front().from == h(4));
    CHECK(world.diplomacy().offers.front().to == h(5));
    REQUIRE(world.diplomacy().favors.size() == 1);
    CHECK(world.diplomacy().favors.front().key() == std::pair{h(6), h(7)});
    REQUIRE(world.diplomacy().log.size() == 2);
    for (const LogEntry& entry : world.diplomacy().log) {
        CHECK(entry.kind == LogKind::Void);
    }
    // The unpinned rows and their modifiers are gone; the rows of the pledge stay.
    CHECK(world.find_relation(h(8), h(1)) == nullptr);
    CHECK(world.find_relation(h(1), h(9)) == nullptr);
    CHECK(world.relation_mods(h(1), h(9)).empty());
    CHECK(world.find_relation(h(8), h(9)) != nullptr);
    CHECK(world.relation_mods(h(8), h(9)).size() == 1);
    CHECK(world.find_relation(h(1), h(2)) != nullptr);
    CHECK(world.find_relation(h(2), h(1)) != nullptr);
    // The treaty stays: its end, with the money of the pledge, is the work of the system of E15-T07/T08.
    REQUIRE(world.diplomacy().treaties.size() == 1);
    CHECK(world.diplomacy().treaties.front().amount_kop == 50'000);
    CHECK(world.find_treaty(1) != nullptr);
    CHECK(world.remove_treaty(1));
    CHECK(world.drop_idle_relations() == 2);
    CHECK(world.find_relation(h(1), h(2)) == nullptr);

    // An extinct house takes no new rows.
    CHECK_FALSE(world.set_relation(relation(2, 1)));
    CHECK_FALSE(world.add_treaty(treaty(TreatyKind::Alliance, 1, 2)).has_value());
    CHECK_FALSE(world.add_offer(offer(OfferKind::Alliance, 2, 1)).has_value());
    CHECK_FALSE(world.set_favor(favor(2, 1)));
    pat::test::require_valid(world);
}

TEST_CASE("diplomacy: the same operations give the same tables whatever the order") {
    const auto build = [](const std::vector<std::uint32_t>& order) {
        World world = make_dipl_world();
        for (const std::uint32_t b : order) {
            REQUIRE(world.set_relation(relation(2, b, static_cast<std::uint8_t>(40 + b))));
            REQUIRE(world.set_relation_mod(mod(2, b, 1, static_cast<int>(b))));
            REQUIRE(world.set_favor(favor(b, 2)));
        }
        pat::test::require_valid(world);
        return world;
    };
    const World ascending = build({3, 4, 5, 6, 7});
    const World shuffled = build({6, 3, 7, 5, 4});
    CHECK(ascending.diplomacy().relations == shuffled.diplomacy().relations);
    CHECK(ascending.diplomacy().mods == shuffled.diplomacy().mods);
    CHECK(ascending.diplomacy().favors == shuffled.diplomacy().favors);
    const auto& rows = ascending.diplomacy().relations;
    for (std::size_t i = 1; i < rows.size(); ++i) {
        CHECK(rows[i - 1].key() < rows[i].key());
    }
}

TEST_CASE("diplomacy: a long mixed run keeps every structural invariant") {
    World world = make_dipl_world();
    for (std::uint32_t round = 0; round < 6; ++round) {
        for (std::uint32_t a = 0; a < kHouses; ++a) {
            const std::uint32_t b = (a + 1 + round) % kHouses;
            if (b == a) {
                continue;
            }
            (void)world.set_relation_mod(
                mod(a, b, static_cast<std::uint16_t>(1 + round), 10 + static_cast<int>(a)));
            (void)world.add_treaty(treaty(round % 2 == 0 ? TreatyKind::Alliance : TreatyKind::Pledge, a, b));
            (void)world.add_offer(offer(OfferKind::Favor, b, a));
            (void)world.set_favor(favor(a, b, static_cast<std::uint8_t>(1 + round % 3)));
            (void)world.append_diplomacy_log(log_row(a, b));
        }
        pat::test::require_valid(world);
    }
    CHECK(world.diplomacy().log.size() == kLogRing);
    CHECK_FALSE(invariant_fails(world, "D-"));
    // Every treaty has its rows, every offer and favour its row.
    for (const TreatyRow& t : world.diplomacy().treaties) {
        CHECK(world.find_relation(t.a, t.b) != nullptr);
        CHECK(world.find_relation(t.b, t.a) != nullptr);
    }
    for (const OfferRow& o : world.diplomacy().offers) {
        CHECK(world.find_relation(o.from, o.to) != nullptr);
    }
}

TEST_CASE("diplomacy: AdjustRelation uses stable tag 209 and only applies internally") {
    const auto denounced = static_cast<std::uint16_t>(RelationReason::Denounced);
    const Command command{{}, cmd::AdjustRelation{h(3), h(4), denounced, -45, 36, -75, 2}};
    CHECK(type_of(command) == CommandType::AdjustRelation);
    CHECK(to_string(type_of(command)) == "AdjustRelation");
    pat::core::ByteWriter bytes;
    write_command(bytes, command);
    pat::core::ByteReader wire(bytes.data());
    std::uint16_t tag = 0;
    REQUIRE(read_command_tag(wire, tag));
    CHECK(tag == 209);
    pat::core::ByteReader reader(bytes.data());
    Command decoded;
    REQUIRE(read_command(reader, decoded));
    CHECK(reader.at_end());
    CHECK(decoded == command);

    World world = make_dipl_world();
    CommandLog log;
    auto rules = DiplomacyRules::defaults();
    CommandContent content;
    content.diplomacy = &rules;
    const auto submit = [&](const Command& action, CommandSource source = CommandSource::Internal) {
        return process_commands(world, {&action, 1}, source, log, content);
    };
    CHECK(submit(command, CommandSource::External).rejected == 1);
    CHECK(log.entries().back().outcome == Rejection::NotAuthorized);
    CHECK(world.find_relation(h(3), h(4)) == nullptr);
    CHECK(world.diplomacy().log.empty());
    CHECK(submit(Command{h(3), command.payload}).rejected == 1);
    CHECK(submit({{}, cmd::AdjustRelation{h(3), h(4), 200, -1, 1, 1, 1}}).rejected == 1);
    CHECK(submit({{}, cmd::AdjustRelation{h(3), h(4), 0, -1, 1, 1, 1}}).rejected == 1);
    CHECK(submit({{}, cmd::AdjustRelation{h(3), h(4), denounced, -1, 0, 1, 1}}).rejected == 1);
    CHECK(world.find_relation(h(3), h(4)) == nullptr);
    CHECK(world.find_favor(h(3), h(4)) == nullptr);
    REQUIRE(submit(decoded).applied == 1);
    REQUIRE(world.find_relation(h(3), h(4)) != nullptr);
    CHECK(world.find_relation(h(3), h(4))->trust == 0);
    REQUIRE(world.find_favor(h(3), h(4)) != nullptr);
    CHECK(world.find_favor(h(3), h(4))->count == 2);
    CHECK(world.find_relation(h(4), h(3)) == nullptr);
    REQUIRE(world.find_relation_mod(h(3), h(4), denounced) != nullptr);
    CHECK(world.find_relation_mod(h(3), h(4), denounced)->initial == -45);

    REQUIRE(submit({{}, cmd::AdjustRelation{h(3), h(4), denounced, -10, 48, 150, 2}}).applied == 1);
    CHECK(world.find_relation(h(3), h(4))->trust == 100);
    CHECK(world.find_favor(h(3), h(4))->count == rules.limits_favors_owed_max);
    CHECK(world.find_relation_mod(h(3), h(4), denounced)->initial == -45);
    CHECK(world.find_relation_mod(h(3), h(4), denounced)->months_left == 48);
    rules.limits_favors_owed_max = 1;
    const FavorRow saved_favor = *world.find_favor(h(3), h(4));
    REQUIRE(submit({{}, cmd::AdjustRelation{h(3), h(4), 0, 0, 0, 0, 1}}).applied == 1);
    CHECK(*world.find_favor(h(3), h(4)) == saved_favor);
    REQUIRE(submit({{}, cmd::AdjustRelation{h(3), h(4), 0, 0, 0, 0, -1}}).applied == 1);
    CHECK(world.find_favor(h(3), h(4))->count == 2);
    REQUIRE(submit({{}, cmd::AdjustRelation{h(3), h(4), 0, 0, 0, 0, -4}}).applied == 1);
    CHECK(world.find_favor(h(3), h(4)) == nullptr);

    const auto gift = static_cast<std::uint16_t>(RelationReason::Gift);
    REQUIRE(world.set_relation_mod(mod(3, 4, gift, 12, 12, 6)));
    REQUIRE(submit({{}, cmd::AdjustRelation{h(3), h(4), gift, 6, 12, 0, 0}}).applied == 1);
    CHECK(world.find_relation_mod(h(3), h(4), gift)->initial == 12);
    REQUIRE(submit({{}, cmd::AdjustRelation{h(3), h(4), gift, 12, 12, 0, 0}}).applied == 1);
    CHECK(world.find_relation_mod(h(3), h(4), gift)->initial == rules.gift_cap);
    REQUIRE(submit({{}, cmd::AdjustRelation{h(4), h(3), 0, 0, 0, 0, -1}}).applied == 1);
    CHECK(world.find_relation(h(4), h(3)) == nullptr);
    pat::test::require_valid(world);
}

TEST_CASE("diplomacy: AdjustRelation evicts the weakest unpinned row or journals a skip atomically") {
    World world = make_dipl_world(43);
    REQUIRE(world.add_treaty(treaty(TreatyKind::Alliance, 0, 1)).has_value());
    REQUIRE(world.add_offer(offer(OfferKind::Favor, 0, 2)).has_value());
    REQUIRE(world.set_favor(favor(0, 3)));
    for (std::uint32_t b = 4; b <= 40; ++b) {
        REQUIRE(world.set_relation(relation(0, b, b < 39 ? 55 : 50)));
    }
    REQUIRE(world.set_relation_mod(mod(0, 40, 100, -15)));
    REQUIRE(world.set_relation_mod(mod(0, 40, 101, 15)));

    CommandLog log;
    const Command unwritten{{}, cmd::AdjustRelation{h(0), h(41), 100, -10, 3, 2, 1}};
    REQUIRE(process_commands(world, {&unwritten, 1}, CommandSource::Internal, log).applied == 1);
    CHECK(world.relations_of(h(0)).size() == kMaxRelationsPerHouse);
    CHECK(world.find_relation(h(0), h(39)) != nullptr);
    CHECK(world.find_relation(h(0), h(40)) == nullptr);
    CHECK(world.relation_mods(h(0), h(40)).empty());
    CHECK(world.find_relation(h(0), h(1)) != nullptr);
    CHECK(world.find_relation(h(0), h(2)) != nullptr);
    CHECK(world.find_relation(h(0), h(3)) != nullptr);
    REQUIRE(world.find_relation(h(0), h(41)) != nullptr);
    CHECK(world.find_relation(h(0), h(41))->trust == 52);
    REQUIRE(world.find_favor(h(0), h(41)) != nullptr);
    CHECK(world.find_favor(h(0), h(41))->count == 1);

    for (std::uint32_t b = 4; b < 40; ++b) {
        REQUIRE(world.set_favor(favor(0, b)));
    }
    const auto before = world.diplomacy().relations;
    const Command blocked{{}, cmd::AdjustRelation{h(0), h(42), 100, -10, 3, 2, 1}};
    const auto verdict = validate(world, blocked);
    REQUIRE_FALSE(verdict.has_value());
    CHECK(verdict.error().code == 11);
    CHECK(world.diplomacy().log.empty());
    CHECK(process_commands(world, {&blocked, 1}, CommandSource::Internal, log).rejected == 1);
    CHECK(world.diplomacy().relations == before);
    CHECK(world.relation_mods(h(0), h(42)).empty());
    CHECK(world.find_favor(h(0), h(42)) == nullptr);
    REQUIRE(world.diplomacy().log.size() == 1);
    CHECK(world.diplomacy().log.back().kind == LogKind::RelationSkipped);
    CHECK(world.diplomacy().log.back().b == h(42));
    CHECK(world.diplomacy().log.back().param == 100);
    pat::test::require_valid(world);
}

TEST_CASE("diplomacy: monthly slots decay relations and resume identically from a save") {
    World world = make_dipl_world();
    auto rules = DiplomacyRules::defaults();
    rules.opinion_kin_weight_pm = 0;
    rules.opinion_head_weight_pm = 0;
    rules.favor_expiry_months = 1;
    REQUIRE(world.set_relation_mod(mod(9, 1, 9, -90, 5, 5)));
    REQUIRE(world.set_relation(relation(9, 2, 78)));
    auto alliance = treaty(TreatyKind::Alliance, 9, 2);
    alliance.end = Date::from_ymd(1707, 11, 10);
    REQUIRE(world.add_treaty(alliance).has_value());
    REQUIRE(world.set_relation(relation(9, 3, 51)));
    REQUIRE(world.set_relation(relation(9, 6, 80)));
    REQUIRE(world.add_treaty(treaty(TreatyKind::Alliance, 9, 6)).has_value());
    REQUIRE(world.set_favor(favor(9, 4)));
    REQUIRE(world.ensure_relation(h(10), h(3)));

    Simulation sim(world);
    sim.add_system(make_decay_system(rules));
    sim.tick();  // 10 October, the slot of house 9.
    const auto& october = sim.world();
    REQUIRE(october.find_relation_mod(h(9), h(1), 9) != nullptr);
    CHECK(mod_value(*october.find_relation_mod(h(9), h(1), 9)) == -72);
    CHECK((october.find_relation(h(9), h(1))->flags & kRelationFeud) != 0);
    CHECK(october.find_relation(h(9), h(2))->trust == 79);
    CHECK(october.find_relation(h(9), h(6))->trust == 80);
    CHECK(october.find_relation(h(9), h(3))->trust == 51);
    CHECK(october.find_favor(h(9), h(4)) != nullptr);
    CHECK(october.find_relation(h(10), h(3)) != nullptr);
    REQUIRE(october.diplomacy().log.size() == 1);
    CHECK(october.diplomacy().log.back().kind == LogKind::FeudOn);
    CHECK(sim.command_log().size() == 0);

    auto save = deserialize_save(serialize_save(sim.world()));
    REQUIRE(save.has_value());
    Simulation restored(std::move(world));
    restored.add_system(make_decay_system(rules));
    restored.restore_state(std::move(save.value().world), std::move(save.value().pending_internal));
    CHECK(restored.world().compute_hash().total == sim.world().compute_hash().total);

    const auto run_until = [&](Date date) {
        sim.run_days(date - sim.world().today());
        restored.run_days(date - restored.world().today());
        CHECK(restored.world().compute_hash().total == sim.world().compute_hash().total);
    };
    run_until(Date::from_ymd(1707, 10, 11));
    CHECK(sim.world().find_relation(h(10), h(3)) == nullptr);
    CHECK(sim.world().find_relation_mod(h(9), h(1), 9)->months_left == 4);
    run_until(Date::from_ymd(1707, 11, 10));
    REQUIRE(sim.world().find_relation_mod(h(9), h(1), 9) != nullptr);
    CHECK(mod_value(*sim.world().find_relation_mod(h(9), h(1), 9)) == -54);
    CHECK((sim.world().find_relation(h(9), h(1))->flags & kRelationFeud) != 0);
    CHECK(sim.world().find_relation(h(9), h(2))->trust == 79);
    CHECK(sim.world().find_favor(h(9), h(4)) == nullptr);
    CHECK(sim.world().find_relation(h(9), h(4)) == nullptr);
    CHECK(sim.world().diplomacy().log.size() == 1);

    run_until(Date::from_ymd(1707, 12, 10));
    REQUIRE(sim.world().find_relation(h(9), h(1)) != nullptr);
    CHECK((sim.world().find_relation(h(9), h(1))->flags & kRelationFeud) == 0);
    CHECK(sim.world().find_relation(h(9), h(2))->trust == 78);
    CHECK(sim.world().find_relation(h(9), h(3)) == nullptr);
    REQUIRE(sim.world().diplomacy().log.size() == 2);
    CHECK(sim.world().diplomacy().log.back().kind == LogKind::FeudOff);
    run_until(Date::from_ymd(1708, 2, 10));
    CHECK(sim.world().find_relation(h(9), h(1)) == nullptr);
    CHECK(sim.command_log().size() == 0);
    pat::test::require_valid(sim.world());
}
