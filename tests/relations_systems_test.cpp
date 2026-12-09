#include "pat/sim/dynasty_standing.hpp"
#include "pat/sim/opinion.hpp"
#include "pat/sim/relations_causes.hpp"
#include "pat/sim/relations_rules.hpp"
#include "pat/sim/relations_systems.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/succession.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace pat::sim;
using pat::core::Fixed32;

constexpr Fixed32 points(int value) {
    return Fixed32::from_int(value);
}

struct House {
    World world;
    DynastyId dynasty;
    std::vector<CharacterId> members;

    explicit House(Date start, std::size_t count = 4) : world(start, 757) {
        REQUIRE(world.enable_dynasty_mode());
        dynasty = world.create_dynasty({});
        for (std::size_t i = 0; i < count; ++i) {
            CharacterInit init;
            init.dynasty = dynasty;
            init.sex = Sex::Male;
            init.birth_date = Date::from_ymd(1670, 1, 1);
            members.push_back(world.create_character(init));
            REQUIRE(members.back().valid());
        }
        REQUIRE(world.set_dynasty_head(dynasty, members.front()));
    }

    void conflict(std::size_t a, std::size_t b, FeudLevel level, bool mutual = false) {
        const int opinion = level == FeudLevel::Feud ? -65 : -40;
        REQUIRE(world.add_opinion(members[a], members[b], points(opinion), 203));
        REQUIRE(world.set_feud_level(members[a], members[b], level, world.today()));
        if (mutual) {
            REQUIRE(world.add_opinion(members[b], members[a], points(opinion), 203));
            REQUIRE(world.set_feud_level(members[b], members[a], level, world.today()));
        }
    }
};

void advance_to(Simulation& sim, Date date) {
    while (sim.world().today() < date) {
        (void)sim.tick();
    }
}

std::vector<cmd::SetFeudLevel> level_commands(const Simulation& sim) {
    std::vector<cmd::SetFeudLevel> result;
    for (const auto& command : sim.pending_internal()) {
        if (const auto* level = std::get_if<cmd::SetFeudLevel>(&command.payload)) {
            CHECK_FALSE(command.actor.valid());
            result.push_back(*level);
        }
    }
    return result;
}

std::size_t notes(const World& world, DynastyId dynasty, int code) {
    return static_cast<std::size_t>(
        std::ranges::count_if(world.chronicle(dynasty), [code](const ChronicleEntry& row) {
            return row.kind == ChronicleKind::Note && row.param == code;
        }));
}

}  // namespace

TEST_CASE("relations systems: monthly holder slot queues sorted levels for the next boundary") {
    House h(Date::from_ymd(1703, 1, 30));
    const auto& m = h.members;
    // Insert in reverse target order; days 29..31 must not repeat monthly slots.
    REQUIRE(h.world.add_opinion(m[0], m[2], points(-65), 203));
    REQUIRE(h.world.add_opinion(m[0], m[1], points(-40), 203));
    const auto rng = h.world.rng().save();
    Simulation sim(h.world);
    install_relations_systems(sim);
    (void)sim.tick();
    CHECK(level_commands(sim).empty());
    (void)sim.tick();  // February 1: holder 0's slot.
    const auto pending = level_commands(sim);
    REQUIRE(pending.size() == 2);
    CHECK(pending[0] == cmd::SetFeudLevel{m[0], m[1], FeudLevel::Rivalry, FeudChange::Escalated});
    CHECK(pending[1] == cmd::SetFeudLevel{m[0], m[2], FeudLevel::Feud, FeudChange::Escalated});
    CHECK(sim.world().feud_rows().empty());
    CHECK(notes(sim.world(), h.dynasty, 110) == 0);
    (void)sim.tick();
    CHECK(sim.world().feud_level(m[0], m[1]) == FeudLevel::Rivalry);
    CHECK(sim.world().feud_level(m[0], m[2]) == FeudLevel::Feud);
    CHECK(notes(sim.world(), h.dynasty, 110) == 1);
    CHECK(sim.world().chronicle(h.dynasty).back().date == Date::from_ymd(1703, 2, 2));
    (void)sim.tick();
    CHECK(notes(sim.world(), h.dynasty, 110) == 1);
    CHECK(sim.world().rng().save() == rng);
}

TEST_CASE("relations systems: dirty pairs serialize two directed changes one pair per day") {
    House h(Date::from_ymd(1703, 1, 10));
    const auto a = h.members[2];
    const auto b = h.members[3];
    REQUIRE(h.world.add_opinion(a, b, points(-65), 203));
    REQUIRE(h.world.add_opinion(b, a, points(-65), 203));
    REQUIRE(h.world.mark_feud_dirty(a, b));
    Simulation sim(h.world);
    install_relations_systems(sim);
    (void)sim.tick();
    REQUIRE(level_commands(sim).size() == 1);
    (void)sim.tick();
    REQUIRE(level_commands(sim).size() == 1);
    (void)sim.tick();
    CHECK(sim.world().feud_level(a, b) == FeudLevel::Feud);
    CHECK(sim.world().feud_level(b, a) == FeudLevel::Feud);
    CHECK(level_commands(sim).empty());
    CHECK(notes(sim.world(), h.dynasty, 110) == 1);

    World cooled = sim.world();
    REQUIRE(cooled.add_opinion(a, b, points(65), 55));
    REQUIRE(cooled.add_opinion(b, a, points(65), 55));
    REQUIRE(cooled.mark_feud_dirty(a, b));
    sim.restore_state(std::move(cooled), {});
    advance_to(sim, sim.world().today() + 3);
    CHECK(sim.world().feud_pair(a, b) == nullptr);
    CHECK(notes(sim.world(), h.dynasty, 112) == 1);
}

TEST_CASE("relations systems: proud brothers reach rivalry under the section 5.4 monthly pressures") {
    // The head is 50; the sons are 24 and 22 with equal council skills.
    World world(Date::from_ymd(1703, 1, 1), 757);
    REQUIRE(world.enable_dynasty_mode());
    const auto house = world.create_dynasty({});
    std::vector<CharacterId> members;
    for (int age : {50, 24, 22}) {
        CharacterInit init;
        init.dynasty = house;
        init.sex = Sex::Male;
        init.birth_date = Date::from_ymd(1703 - age, 1, 1);
        if (age != 50) {
            init.father = members.front();
            init.traits[0] = 9;  // proud, stable shipped slot
        }
        members.push_back(world.create_character(init));
        REQUIRE(members.back().valid());
    }
    const auto head = members[0];
    const auto heir = members[1];
    const auto brother = members[2];
    REQUIRE(world.set_dynasty_head(house, head));
    family::SuccessionState succession;
    succession.dynasty = house;
    succession.designated_heir = heir;
    REQUIRE(world.set_family_succession(succession));
    const auto rng = world.rng().save();
    Simulation sim(std::move(world));
    sim.add_system(make_opinion_system());
    sim.add_system(make_dynasty_standing_system());
    install_relations_systems(sim);
    advance_to(sim, Date::from_ymd(1703, 5, 4));  // five holder slots
    CHECK(sim.world().feud_level(brother, heir) == FeudLevel::Cooling);
    advance_to(sim, Date::from_ymd(1703, 10, 4));  // ten holder slots
    CHECK(sim.world().feud_level(brother, heir) == FeudLevel::Rivalry);
    CHECK(sim.world().get_opinion(brother, heir) <= points(-40));
    CHECK(sim.world().get_opinion(brother, heir) >= points(-50));
    const auto sources = sim.world().opinion_sources(brother, heir);
    CHECK(std::ranges::any_of(sources, [](const OpinionSource& row) { return row.reason == 42; }));
    CHECK(std::ranges::any_of(sources, [](const OpinionSource& row) { return row.reason == 48; }));
    CHECK(sim.world().dynasties().unity[house.index()] < points(50));
    CHECK(sim.world().rng().save() == rng);
}

TEST_CASE("relations systems: the two ranked claimants gain capped monthly rivalry until resolution") {
    House h(Date::from_ymd(1703, 1, 1));
    const auto [head, second, first, third] =
        std::tuple{h.members[0], h.members[1], h.members[2], h.members[3]};
    REQUIRE(h.world.die(head, CauseOfDeath::Illness));
    family::Dispute dispute;
    dispute.dynasty = h.dynasty;
    dispute.predecessor = head;
    dispute.opened = h.world.today();
    dispute.resolve_by = Date::from_ymd(1704, 1, 1);
    dispute.claimants_n = 3;
    dispute.claimants = {{{first, 30}, {second, 20}, {third, 10}}};
    REQUIRE(h.world.set_family_dispute(dispute));
    REQUIRE(h.world.begin_truce(first, second, Date::from_ymd(1703, 2, 1)));
    const auto rng = h.world.rng().save();
    Simulation sim(std::move(h.world));
    install_relations_systems(sim);

    advance_to(sim, Date::from_ymd(1703, 2, 2));
    CHECK(sim.world().get_opinion(second, first) == points(-4));
    CHECK(sim.world().get_opinion(first, second) == points(0));
    (void)sim.tick();
    CHECK(sim.world().get_opinion(first, second) == points(-4));
    CHECK(sim.world().get_opinion(third, first) == points(0));
    advance_to(sim, Date::from_ymd(1703, 12, 4));
    REQUIRE(sim.world().opinion_sources(first, second).size() == 1);
    CHECK(sim.world().opinion_sources(first, second).front() ==
          OpinionSource{kOpinionReasonHeirRivalry, points(-40)});
    CHECK(sim.world().get_opinion(second, first) == points(-40));
    CHECK(sim.world().rng().save() == rng);

    auto resolved = sim.world();
    REQUIRE(resolved.clear_family_dispute(h.dynasty));
    REQUIRE(resolved.add_opinion(first, second, points(4), kOpinionReasonHeirRivalry));
    REQUIRE(resolved.add_opinion(second, first, points(4), kOpinionReasonHeirRivalry));
    sim.restore_state(std::move(resolved), {});
    advance_to(sim, Date::from_ymd(1704, 1, 4));
    CHECK(sim.world().get_opinion(first, second) == points(-36));
    CHECK(sim.world().get_opinion(second, first) == points(-36));
}

TEST_CASE("relations systems: explicit defiance is capped independently of ordinary opinions and marriage") {
    House h(Date::from_ymd(1703, 1, 1));
    const auto head = h.members[0];
    const auto member = h.members[1];
    const auto bride_house = h.world.create_dynasty({});
    CharacterInit init;
    init.dynasty = bride_house;
    init.sex = Sex::Female;
    init.birth_date = Date::from_ymd(1675, 1, 1);
    const auto bride = h.world.create_character(init);
    const auto rules = RelationsRules::defaults();
    const CommandContent content{.relations = &rules};

    const Command ordinary{{}, cmd::Marry{member, bride}};
    REQUIRE(validate(h.world, ordinary, content).has_value());
    apply(h.world, ordinary, content);
    CHECK(h.world.opinion_sources(head, member).empty());
    const Command event{{}, cmd::AdjustOpinion{head, member, points(-25), relations::kDefiedHead}};
    REQUIRE(validate(h.world, event, content).has_value());
    apply(h.world, event, content);
    apply(h.world, event, content);
    REQUIRE(h.world.opinion_sources(head, member).size() == 1);
    CHECK(h.world.opinion_sources(head, member).front() ==
          OpinionSource{relations::kDefiedHead, points(-40)});
    const auto* pair = h.world.feud_pair(head, member);
    REQUIRE(pair != nullptr);
    CHECK((pair->flags & kFeudFlagDirty) != 0);
}

TEST_CASE("relations systems: unity counts each pair once, mutual feud and the house cap") {
    House h(Date::from_ymd(1703, 1, 31));
    Fixed32 pressure;
    SUBCASE("two rivalry directions are one pair") {
        h.conflict(0, 1, FeudLevel::Rivalry, true);
        pressure = Fixed32::from_ratio(3, 2);
    }
    SUBCASE("mutual feud costs four") {
        h.conflict(0, 1, FeudLevel::Feud, true);
        pressure = points(4);
    }
    SUBCASE("multiple mutual feuds hit the cap") {
        h.conflict(0, 1, FeudLevel::Feud, true);
        h.conflict(2, 3, FeudLevel::Feud, true);
        pressure = points(6);
    }
    SUBCASE("an active truce caps consequences at cooling") {
        h.conflict(0, 1, FeudLevel::Feud, true);
        REQUIRE(h.world.add_opinion(h.members[0], h.members[1], points(55), 51));
        REQUIRE(h.world.add_opinion(h.members[1], h.members[0], points(55), 51));
        REQUIRE(h.world.begin_truce(h.members[0], h.members[1], h.world.today() + 60));
        pressure = Fixed32::from_ratio(1, 2);
    }
    h.world.set_dynasty_unity(h.dynasty, points(40));
    Simulation sim(h.world);
    sim.add_system(make_dynasty_standing_system());
    install_relations_systems(sim);
    (void)sim.tick();  // Drift happens now, pressure is a queued command.
    CHECK(sim.world().dynasties().unity[h.dynasty.index()] == points(41));
    const auto pending = sim.pending_internal();
    const auto command = std::ranges::find_if(pending, [](const Command& row) {
        const auto* unity = std::get_if<cmd::AdjustUnity>(&row.payload);
        return unity != nullptr && unity->reason == 10;
    });
    REQUIRE(command != pending.end());
    CHECK(std::get<cmd::AdjustUnity>(command->payload).delta == -pressure);
    (void)sim.tick();
    CHECK(sim.world().dynasties().unity[h.dynasty.index()] == points(41) - pressure);
}

TEST_CASE("relations systems: save resumes mid truce through expiry and its queued level change") {
    House h(Date::from_ymd(1703, 1, 10));
    const auto a = h.members[2];
    const auto b = h.members[3];
    REQUIRE(h.world.add_opinion(a, b, points(-20), 203));
    REQUIRE(h.world.begin_truce(a, b, h.world.today() + 5));
    REQUIRE(h.world.set_mediation_ready(a, b, h.world.today() + 4));
    Simulation sim(h.world);
    install_relations_systems(sim);
    (void)sim.tick();
    auto saved = deserialize_save(serialize_save(sim.world(), sim.pending_internal()));
    REQUIRE(saved.has_value());
    Simulation resumed(h.world);
    install_relations_systems(resumed);
    resumed.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
    for (int day = 0; day < 5; ++day) {
        (void)sim.tick();
        (void)resumed.tick();
        CHECK(sim.world().compute_hash() == resumed.world().compute_hash());
        CHECK(std::ranges::equal(sim.pending_internal(), resumed.pending_internal()));
        if (sim.world().today() == Date::from_ymd(1703, 1, 15)) {
            const auto pending = level_commands(sim);
            REQUIRE(pending.size() == 1);
            CHECK(pending.front().reason == FeudChange::TruceEnded);
            CHECK(pending.front().level == FeudLevel::Cooling);
        }
    }
    const auto* row = sim.world().feud_pair(a, b);
    REQUIRE(row != nullptr);
    CHECK(row->truce_until == kNoDate);
    CHECK(row->mediation_ready == kNoDate);
    CHECK(row->level_lo_hi == FeudLevel::Cooling);
}
