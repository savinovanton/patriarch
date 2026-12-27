#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

using namespace pat::sim;
using namespace pat::sim::crisis;

TEST_CASE("throne coup: only today's matching success can transfer the crown once") {
    const auto today = Date::from_ymd(1703, 5, 20);
    World world(today, 17);
    REQUIRE(world.enable_dynasty_mode());
    const auto crown = world.create_dynasty(pat::core::StringId(1));
    const auto rival = world.create_dynasty(pat::core::StringId(2));
    CharacterInit init;
    init.birth_date = Date::from_ymd(1660, 1, 1);
    init.dynasty = crown;
    const auto emperor = world.create_character(init);
    init.dynasty = rival;
    const auto candidate = world.create_character(init);
    REQUIRE(emperor.valid());
    REQUIRE(candidate.valid());
    Realm realm;
    realm.enabled = 1;
    realm.throne_house = crown;
    realm.line_house = crown;
    realm.emperor = emperor;
    realm.reign_start = today - 10;
    realm.protect_until = today + 30;
    REQUIRE(world.set_crisis_realm(realm));

    Plot plot;
    plot.organizer = rival;
    plot.organizer_char = candidate;
    plot.candidate = candidate;
    plot.target = emperor;
    plot.created = today;
    const auto id = world.add_crisis_plot(plot);
    REQUIRE(id.has_value());
    REQUIRE(world.remove_crisis_plot(*id));
    CoupLogEntry entry;
    entry.plot = *id;
    entry.date = today;
    entry.organizer = rival;
    entry.candidate = candidate;
    entry.target = emperor;
    REQUIRE(world.append_crisis_coup_log(entry).has_value());

    CommandContent content;
    const auto rules = CrisisRules::defaults();
    content.crisis = &rules;
    const cmd::TransferThrone transfer{candidate, kCoupTransfer};
    CHECK_FALSE(validate_transfer(world, rival, transfer, content).has_value());
    CHECK_FALSE(
        validate_transfer(world, {}, cmd::TransferThrone{emperor, kCoupTransfer}, content).has_value());
    REQUIRE(validate_transfer(world, {}, transfer, content).has_value());
    World vacant = world;
    auto vacancy = vacant.crisis().realm;
    vacancy.emperor = {};
    vacancy.reign_start = kNoDate;
    vacancy.interregnum_since = today;
    vacancy.interregnum_until = today + 90;
    vacancy.interregnum_reason = InterregnumReason::NoHeir;
    vacancy.phase = kCoupWindowPhase;
    vacancy.max_phase = kCoupWindowPhase;
    REQUIRE(vacant.set_crisis_realm(vacancy));
    CHECK_FALSE(validate_transfer(vacant, {}, transfer, content).has_value());
    plot.target = {};
    const auto vacant_id = vacant.add_crisis_plot(plot);
    REQUIRE(vacant_id.has_value());
    REQUIRE(vacant.remove_crisis_plot(*vacant_id));
    entry.plot = *vacant_id;
    entry.target = {};
    REQUIRE(vacant.append_crisis_coup_log(entry).has_value());
    REQUIRE(validate_transfer(vacant, {}, transfer, content).has_value());
    apply_transfer(vacant, transfer, content);
    CHECK(vacant.crisis().realm.emperor == candidate);
    apply_transfer(world, transfer, content);
    CHECK(world.crisis().realm.emperor == candidate);
    CHECK(world.crisis().realm.throne_house == rival);
    CHECK(world.crisis().realm.protect_until == kNoDate);
    CHECK_FALSE(world.mortality_shielded(candidate, today));
    CHECK(world.crisis().realm.authority_x100 == content.crisis->balance.consequences_ok_authority * 100);
    CHECK(world.crisis().realm.target_x100[kLegacySlot] ==
          content.crisis->balance.consequences_ok_legacy_x100);
    CHECK_FALSE(validate_transfer(world, {}, transfer, content).has_value());
}
