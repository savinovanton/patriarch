#include "pat/sim/conception.hpp"
#include "pat/sim/dynasty_standing.hpp"
#include "pat/sim/economy/settlement.hpp"
#include "pat/sim/influence_rules.hpp"
#include "pat/sim/opinion.hpp"
#include "pat/sim/relations_causes.hpp"
#include "pat/sim/relations_commands.hpp"
#include "pat/sim/relations_rules.hpp"
#include "pat/sim/relations_systems.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/succession.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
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

    void fund() {
        REQUIRE(world.enable_economy(dynasty));
        REQUIRE(world.set_initial_treasury(economy::AccountRef::of(dynasty), 1'000'000));
        REQUIRE(world.add_influence(dynasty, 30'000, InfluenceReason::Start) == 30'000);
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

TEST_CASE("relations commands: soften preview is the applied effect and payment is exclusive") {
    House h(Date::from_ymd(1703, 1, 1));
    h.fund();
    h.conflict(1, 2, FeudLevel::Feud, true);
    const auto a = h.members[1];
    const auto b = h.members[2];
    CommandContent content;
    auto rules = RelationsRules::defaults();
    auto influence = InfluenceRules::defaults();
    influence.soften_per_level_x100 = 411;
    content.relations = &rules;
    content.influence = &influence;
    Command command{h.dynasty, cmd::MediateFeud{a, b}};
    SUBCASE("money") {}
    SUBCASE("influence uses supplied prices") {
        std::get<cmd::MediateFeud>(command.payload).pay = FeudPayment::Influence;
    }
    const auto before_hash = h.world.compute_hash();
    const auto before_rng = h.world.rng().save();
    const auto before_money = h.world.treasury(economy::AccountRef::of(h.dynasty));
    const auto before_influence = h.world.influence_x100(h.dynasty);
    const auto& payload = std::get<cmd::MediateFeud>(command.payload);
    const auto preview = preview_mediation(h.world, h.dynasty, payload, content);
    REQUIRE(preview.allowed);
    CHECK(preview.cost_kop == 9000);
    CHECK(preview.cost_influence_x100 == 1233);
    CHECK(h.world.compute_hash() == before_hash);
    REQUIRE(validate(h.world, command, content));
    apply(h.world, command, content);
    CHECK(h.world.get_opinion(a, b) == points(-65) + preview.delta_ab);
    CHECK(h.world.get_opinion(b, a) == points(-65) + preview.delta_ba);
    CHECK(h.world.feud_level(a, b) == FeudLevel::Feud);
    const auto* row = h.world.feud_pair(a, b);
    REQUIRE(row != nullptr);
    CHECK(row->mediation_ready == preview.cooldown_until);
    CHECK((row->flags & kFeudFlagDirty) != 0);
    CHECK(h.world.rng().save() == before_rng);
    CHECK(h.world.treasury(economy::AccountRef::of(h.dynasty)) ==
          before_money - (payload.pay == FeudPayment::Money ? preview.cost_kop : 0));
    CHECK(h.world.influence_x100(h.dynasty) ==
          before_influence - (payload.pay == FeudPayment::Influence ? preview.cost_influence_x100 : 0));
    const auto again = validate(h.world, command, content);
    REQUIRE_FALSE(again);
    CHECK(again.error().code == static_cast<std::uint16_t>(FeudDenial::OnCooldown));
    CHECK(h.world.check_invariants().empty());
}

TEST_CASE("relations commands: mediation denials and a participating head") {
    House h(Date::from_ymd(1703, 1, 1));
    h.fund();
    h.conflict(0, 1, FeudLevel::Feud, true);
    Command command{h.dynasty, cmd::MediateFeud{h.members[0], h.members[1]}};
    auto& payload = std::get<cmd::MediateFeud>(command.payload);
    const auto preview = preview_mediation(h.world, h.dynasty, payload);
    REQUIRE(preview.allowed);
    CHECK(preview.cost_kop == 13'500);
    CHECK(preview.cost_influence_x100 == 1350);
    FeudDenial expected = FeudDenial::None;
    SUBCASE("same character") {
        payload.b = payload.a;
        expected = FeudDenial::SameCharacter;
    }
    SUBCASE("missing member") {
        payload.b = CharacterId(99999);
        expected = FeudDenial::NotMember;
    }
    SUBCASE("no conflict") {
        payload.b = h.members[2];
        expected = FeudDenial::NoConflict;
    }
    SUBCASE("too deep") {
        payload.mode = FeudMediationMode::Reconcile;
        expected = FeudDenial::FeudTooDeep;
    }
    SUBCASE("not enough money") {
        (void)h.world.post_money(
            economy::AccountRef::of(h.dynasty), economy::LedgerCode::GiftsBribes, -999999);
        expected = FeudDenial::NotEnoughMoney;
    }
    SUBCASE("influence shortfall") {
        (void)h.world.add_influence(h.dynasty, -30'000, InfluenceReason::GiftToMember);
        payload.pay = FeudPayment::Influence;
        expected = FeudDenial::NotEnoughInfluence;
        CHECK(preview_mediation(h.world, h.dynasty, payload).influence_shortfall_x100 == 1350);
    }
    const auto verdict = validate(h.world, command);
    REQUIRE_FALSE(verdict);
    CHECK(verdict.error().code == static_cast<std::uint16_t>(expected));
}

TEST_CASE("relations commands: formal reconciliation keeps intermediate save rows valid") {
    House h(Date::from_ymd(1703, 1, 30));
    h.fund();
    h.conflict(1, 2, FeudLevel::Rivalry, true);
    const auto a = h.members[1];
    const auto b = h.members[2];
    const Command command{h.dynasty, cmd::MediateFeud{a, b, FeudMediationMode::Reconcile}};
    const auto preview = preview_mediation(h.world, h.dynasty, std::get<cmd::MediateFeud>(command.payload));
    REQUIRE(preview.allowed);
    CHECK(preview.level_ab == FeudLevel::None);
    REQUIRE(validate(h.world, command));
    const auto unity = h.world.dynasties().unity[h.dynasty.index()];
    apply(h.world, command);
    CHECK(h.world.get_opinion(a, b) == points(-10));
    CHECK(h.world.dynasties().unity[h.dynasty.index()] == unity + preview.unity_delta);
    REQUIRE(h.world.feud_pair(a, b) != nullptr);
    CHECK(h.world.feud_pair(a, b)->peak == FeudLevel::Rivalry);
    CHECK(h.world.feud_pair(a, b)->truce_until == Date::from_ymd(1705, 1, 30));
    CHECK(h.world.check_invariants().empty());
    const auto loaded = deserialize_save(serialize_save(h.world));
    REQUIRE(loaded);
    CHECK(loaded.value().world.compute_hash() == h.world.compute_hash());
    Simulation sim(loaded.value().world);
    install_relations_systems(sim);
    (void)sim.tick();
    (void)sim.tick();
    (void)sim.tick();
    REQUIRE(sim.world().feud_pair(a, b) != nullptr);
    CHECK(sim.world().feud_pair(a, b)->peak == FeudLevel::None);
    CHECK(sim.world().feud_level(a, b) == preview.level_ab);
    CHECK(sim.world().feud_level(b, a) == preview.level_ba);
    CHECK(notes(sim.world(), h.dynasty, kNoteReconciled) == 1);
    CHECK(sim.world().check_invariants().empty());
}

TEST_CASE("relations commands: gifts share the enemy selection, caps and integer rates") {
    House h(Date::from_ymd(1703, 1, 1));
    h.fund();
    h.conflict(1, 2, FeudLevel::Rivalry);
    h.conflict(1, 3, FeudLevel::Rivalry);
    const auto recipient = h.members[1];
    const auto head = h.members[0];
    Command command{h.dynasty, cmd::GiftToMember{recipient, FeudPayment::Money, 1250}};
    auto& gift = std::get<cmd::GiftToMember>(command.payload);
    SUBCASE("fractional money effect and enemy tie by id") {}
    SUBCASE("influence amount is hundredths") {
        gift.pay = FeudPayment::Influence;
        gift.amount = 125;
    }
    SUBCASE("source cap") {
        REQUIRE(h.world.add_opinion(recipient, head, points(29), 52));
    }
    SUBCASE("head is also enemy") {
        REQUIRE(h.world.add_opinion(recipient, head, points(-70), 203));
        REQUIRE(h.world.set_feud_level(recipient, head, FeudLevel::Feud, h.world.today()));
    }
    const auto before_head = h.world.get_opinion(recipient, head);
    const auto preview = preview_gift(h.world, h.dynasty, gift);
    REQUIRE(preview.allowed);
    CHECK(preview.enemy == relations::strongest_enemy(h.world, recipient));
    const auto before_enemy = h.world.get_opinion(recipient, preview.enemy);
    REQUIRE(validate(h.world, command));
    apply(h.world, command);
    if (preview.enemy == head) {
        CHECK(h.world.get_opinion(recipient, head) == before_head + preview.delta_head + preview.delta_enemy);
    } else {
        CHECK(h.world.get_opinion(recipient, head) == before_head + preview.delta_head);
        CHECK(h.world.get_opinion(recipient, preview.enemy) == before_enemy + preview.delta_enemy);
    }
    CHECK(h.world.check_invariants().empty());
}

TEST_CASE("relations commands: gift favouritism excludes remembered recipients and halves small gifts") {
    House h(Date::from_ymd(1703, 1, 1));
    h.fund();
    const auto head = h.members[0];
    CharacterInit init;
    init.dynasty = h.dynasty;
    init.father = head;
    init.birth_date = Date::from_ymd(1680, 1, 1);
    const auto recipient = h.world.create_character(init);
    const auto remembered = h.world.create_character(init);
    const auto overlooked = h.world.create_character(init);
    REQUIRE(h.world.add_opinion(remembered, head, points(2), 52));
    const Command command{h.dynasty, cmd::GiftToMember{recipient, FeudPayment::Money, 1000}};
    REQUIRE(validate(h.world, command));
    apply(h.world, command);
    CHECK(h.world.get_opinion(remembered, head) == points(2));
    CHECK(h.world.get_opinion(overlooked, head) == Fixed32::from_ratio(-5, 2));
    CHECK(h.world.get_opinion(overlooked, recipient) == points(-1));
}

TEST_CASE("relations commands: both external commands survive replay bytes with identical checkpoints") {
    House h(Date::from_ymd(1703, 1, 30));
    h.fund();
    h.conflict(1, 2, FeudLevel::Feud, true);
    const auto initial = h.world;
    Simulation sim(initial);
    install_relations_systems(sim);
    ReplayRecorder recorder(757, 760, initial.today(), 1);
    REQUIRE(sim.submit(Command{h.dynasty, cmd::MediateFeud{h.members[1], h.members[2]}}));
    REQUIRE(sim.submit(Command{h.dynasty, cmd::GiftToMember{h.members[3], FeudPayment::Influence, 125}}));
    for (int day = 0; day < 5; ++day) {
        (void)sim.tick();
        recorder.after_tick(sim);
    }
    const auto recorded = recorder.finish(sim);
    REQUIRE(recorded.commands.size() == 2);
    const auto replay = deserialize_replay(serialize_replay(recorded));
    REQUIRE(replay);
    Simulation restored(initial);
    install_relations_systems(restored);
    const auto result = play_replay(restored, replay.value());
    REQUIRE(result.ok);
    CHECK(restored.world().compute_hash() == sim.world().compute_hash());
}

TEST_CASE("relations commands: REL-A4 softens twice then reconciles without changing RNG") {
    House h(Date::from_ymd(1703, 1, 30));
    h.fund();
    h.conflict(1, 2, FeudLevel::Feud, true);
    h.world.set_character_skill(h.members[0], Skill::Diplomacy, points(20));
    const auto a = h.members[1];
    const auto b = h.members[2];
    Simulation sim(h.world);
    install_relations_systems(sim);
    const auto rng = sim.world().rng().save();
    Command reconcile{h.dynasty, cmd::MediateFeud{a, b, FeudMediationMode::Reconcile}};
    CHECK(validate(sim.world(), reconcile).error().code ==
          static_cast<std::uint16_t>(FeudDenial::FeudTooDeep));
    const Command soften{h.dynasty, cmd::MediateFeud{a, b}};
    REQUIRE(sim.submit(soften));
    (void)sim.tick();
    CHECK(sim.last_report().external_commands.applied == 1);
    const auto first = sim.world().today();
    advance_to(sim, first + 179);
    REQUIRE(sim.submit(soften));
    (void)sim.tick();
    CHECK(sim.last_report().external_commands.applied == 1);
    (void)sim.tick();
    (void)sim.tick();
    CHECK(sim.world().feud_effective_level(a, b) == FeudLevel::Rivalry);
    advance_to(sim, first + 359);
    REQUIRE(sim.submit(reconcile));
    (void)sim.tick();
    CHECK(sim.last_report().external_commands.applied == 1);
    const auto* row = sim.world().feud_pair(a, b);
    REQUIRE(row != nullptr);
    CHECK(row->truce_until == date_plus_months(sim.world().today(), 24));
    CHECK(row->mediation_ready == sim.world().today() + 365);
    CHECK(sim.world().rng().save() == rng);
    CHECK(sim.world().check_invariants().empty());
}

TEST_CASE("relations commands: full opinion rows project sequential gift eviction") {
    House h(Date::from_ymd(1703, 1, 1), 33);
    h.fund();
    const auto recipient = h.members[1];
    const auto enemy = h.members[2];
    for (std::size_t i = 2; i < 32; ++i) {
        REQUIRE(h.world.add_opinion(recipient, h.members[i], points(i == 2 ? -1 : 50), 203));
    }
    REQUIRE(h.world.opinions_from(recipient).size() == kMaxOpinions);
    REQUIRE(h.world.set_feud_level(recipient, enemy, FeudLevel::Cooling, h.world.today()));
    const Command command{h.dynasty, cmd::GiftToMember{recipient, FeudPayment::Money, 5000}};
    const auto preview = preview_gift(h.world, h.dynasty, std::get<cmd::GiftToMember>(command.payload));
    REQUIRE(preview.allowed);
    CHECK(preview.enemy == enemy);
    CHECK(preview.delta_head == points(10));
    CHECK(preview.delta_enemy ==
          points(1));  // first effect evicts the stale enemy; second cannot reinsert it
    REQUIRE(validate(h.world, command));
    apply(h.world, command);
    CHECK(h.world.get_opinion(recipient, h.members[0]) == preview.delta_head);
    CHECK(h.world.get_opinion(recipient, enemy) == points(-1) + preview.delta_enemy);
    CHECK(h.world.opinions_from(recipient).size() == kMaxOpinions);
    CHECK(h.world.check_invariants().empty());
}

TEST_CASE("relations commands: gift validates malformed values without mutating state") {
    House h(Date::from_ymd(1703, 1, 1));
    h.fund();
    Command command{h.dynasty, cmd::GiftToMember{h.members[1], FeudPayment::Money, 999}};
    auto& gift = std::get<cmd::GiftToMember>(command.payload);
    SUBCASE("below money minimum") {}
    SUBCASE("negative amount") {
        gift.amount = std::numeric_limits<std::int64_t>::min();
    }
    SUBCASE("below influence minimum") {
        gift.pay = FeudPayment::Influence;
        gift.amount = 99;
    }
    SUBCASE("max money amount is unaffordable") {
        gift.amount = std::numeric_limits<std::int64_t>::max();
    }
    SUBCASE("max influence amount is unaffordable") {
        gift.pay = FeudPayment::Influence;
        gift.amount = std::numeric_limits<std::int64_t>::max();
    }
    const auto before = h.world.compute_hash();
    const auto result = validate(h.world, command);
    REQUIRE_FALSE(result);
    CHECK(result.error().code ==
          static_cast<std::uint16_t>(
              gift.amount < 1000 && gift.pay == FeudPayment::Money      ? FeudDenial::AmountTooSmall
              : gift.pay == FeudPayment::Influence && gift.amount < 100 ? FeudDenial::AmountTooSmall
              : gift.pay == FeudPayment::Money                          ? FeudDenial::NotEnoughMoney
                                                                        : FeudDenial::NotEnoughInfluence));
    CHECK(h.world.compute_hash() == before);
}

TEST_CASE("relations systems: AI mediates only one worst pair in its own slot and skips the player") {
    House h(Date::from_ymd(1703, 1, 30));
    h.fund();
    h.conflict(1, 2, FeudLevel::Feud);
    h.conflict(1, 3, FeudLevel::Feud);
    bool player = false;
    SUBCASE("AI stable pair tie") {}
    SUBCASE("player is excluded") {
        game::Setup setup;
        setup.scenario_key = "m1";
        setup.start_date = h.world.today();
        setup.player = h.dynasty;
        REQUIRE(h.world.create_game(setup, game::Goal::Survive));
        player = true;
    }
    Simulation sim(h.world);
    install_relations_systems(sim);
    (void)sim.tick();  // day 31 has no monthly slot
    CHECK(sim.pending_internal().empty());
    (void)sim.tick();  // house 0: first day of February
    std::vector<cmd::MediateFeud> attempts;
    for (const auto& command : sim.pending_internal()) {
        if (const auto* mediate = std::get_if<cmd::MediateFeud>(&command.payload)) {
            CHECK(command.actor == h.dynasty);
            attempts.push_back(*mediate);
        }
    }
    CHECK(attempts.size() == (player ? 0 : 1));
    if (!player) {
        REQUIRE(attempts.size() == 1);
        CHECK(attempts.front().a == h.members[1]);
        CHECK(attempts.front().b == h.members[2]);
        CHECK(attempts.front().pay == FeudPayment::Money);
        (void)sim.tick();
        CHECK(sim.last_report().internal_commands.applied >= 1);
        CHECK(sim.world().get_opinion(h.members[1], h.members[2]) > points(-65));
    }
}

TEST_CASE("relations commands: common member gates and invalid enum arguments") {
    House h(Date::from_ymd(1703, 1, 1));
    h.fund();
    CharacterInit child;
    child.dynasty = h.dynasty;
    child.birth_date = Date::from_ymd(1700, 1, 1);
    const auto young = h.world.create_character(child);
    const Command gift{h.dynasty, cmd::GiftToMember{young, FeudPayment::Money, 1000}};
    const auto denied = validate(h.world, gift);
    REQUIRE_FALSE(denied);
    CHECK(denied.error().code == static_cast<std::uint16_t>(FeudDenial::NotAdult));
    World plain(h.world.today(), 760);
    const auto wrong_mode = validate(plain, gift);
    REQUIRE_FALSE(wrong_mode);
    CHECK(wrong_mode.error().code == static_cast<std::uint16_t>(FeudDenial::NotDynastyMode));
    for (const Command& malformed :
         {Command{h.dynasty, cmd::MediateFeud{h.members[1], h.members[2], static_cast<FeudMediationMode>(0)}},
          Command{h.dynasty, cmd::GiftToMember{h.members[1], static_cast<FeudPayment>(2), 1000}}}) {
        const auto result = validate(h.world, malformed);
        REQUIRE_FALSE(result);
        CHECK(result.error().reason == Rejection::InvalidArgument);
    }
}

TEST_CASE("relations commands: custom reconciliation floor can retain its level and valid peak") {
    House h(Date::from_ymd(1703, 1, 30));
    h.fund();
    h.conflict(1, 2, FeudLevel::Rivalry, true);
    auto rules = std::make_shared<RelationsRules>(RelationsRules::defaults());
    rules->mediation.reconcile_floor = -20;
    CommandContent content;
    content.relations = rules.get();
    const Command command{h.dynasty,
                          cmd::MediateFeud{h.members[1], h.members[2], FeudMediationMode::Reconcile}};
    REQUIRE(validate(h.world, command, content));
    apply(h.world, command, content);
    Simulation sim(h.world);
    install_relations_systems(sim, rules);
    for (int day = 0; day < 3; ++day) {
        (void)sim.tick();
    }
    const auto* row = sim.world().feud_pair(h.members[1], h.members[2]);
    REQUIRE(row != nullptr);
    CHECK(row->effective_level() == FeudLevel::Cooling);
    CHECK(row->peak == FeudLevel::Rivalry);
    CHECK(sim.world().check_invariants().empty());
}

TEST_CASE("relations commands: long configured durations share the World persistence cap") {
    House h(Date::from_ymd(1704, 2, 29));
    h.fund();
    h.conflict(1, 2, FeudLevel::Rivalry, true);
    auto rules = RelationsRules::defaults();
    rules.truce_months = 1200;
    rules.mediation.reconcile_cooldown_days = 36'500;
    CommandContent content;
    content.relations = &rules;
    const Command command{h.dynasty,
                          cmd::MediateFeud{h.members[1], h.members[2], FeudMediationMode::Reconcile}};
    const auto preview =
        preview_mediation(h.world, h.dynasty, std::get<cmd::MediateFeud>(command.payload), content);
    REQUIRE(preview.allowed);
    CHECK(preview.truce_until == Date::from_ymd(1709, 2, 28));
    CHECK(preview.cooldown_until == preview.truce_until);
    REQUIRE(validate(h.world, command, content));
    apply(h.world, command, content);
    const auto* row = h.world.feud_pair(h.members[1], h.members[2]);
    REQUIRE(row != nullptr);
    CHECK(row->truce_until == preview.truce_until);
    CHECK(row->mediation_ready == preview.cooldown_until);
    CHECK(h.world.check_invariants().empty());
}

TEST_CASE("relations commands: foreign mother regent mediates and gives on behalf of the ward house") {
    House h(Date::from_ymd(1703, 1, 30));
    h.fund();
    h.conflict(1, 2, FeudLevel::Feud, true);
    const auto foreign = h.world.create_dynasty({});
    CharacterInit mother_init;
    mother_init.dynasty = foreign;
    mother_init.sex = Sex::Female;
    mother_init.birth_date = Date::from_ymd(1670, 1, 1);
    const auto mother = h.world.create_character(mother_init);
    CharacterInit child_init;
    child_init.dynasty = h.dynasty;
    child_init.birth_date = Date::from_ymd(1695, 1, 1);
    child_init.father = h.members[0];
    child_init.mother = mother;
    const auto ward = h.world.create_character(child_init);
    REQUIRE(h.world.marry(h.members[0], mother));
    REQUIRE(h.world.die(h.members[0], CauseOfDeath::Illness));
    REQUIRE(h.world.set_dynasty_head(h.dynasty, ward));
    family::Regency regency;
    regency.dynasty = h.dynasty;
    regency.ward = ward;
    regency.regent = mother;
    regency.kind = family::RegencyKind::Mother;
    regency.started = h.world.today();
    REQUIRE(h.world.set_family_regency(regency));
    const auto foreign_money = h.world.treasury(economy::AccountRef::of(foreign));
    const Command mediate{h.dynasty, cmd::MediateFeud{h.members[1], h.members[2]}};
    const auto mediation = preview_mediation(h.world, h.dynasty, std::get<cmd::MediateFeud>(mediate.payload));
    REQUIRE(mediation.allowed);
    CHECK(mediation.head == mother);
    REQUIRE(validate(h.world, mediate));
    apply(h.world, mediate);
    CHECK(h.world.get_opinion(h.members[1], h.members[2]) == points(-65) + mediation.delta_ab);
    const Command gift{h.dynasty, cmd::GiftToMember{h.members[3], FeudPayment::Money, 1000}};
    const auto preview = preview_gift(h.world, h.dynasty, std::get<cmd::GiftToMember>(gift.payload));
    REQUIRE(preview.allowed);
    CHECK(preview.head == mother);
    REQUIRE(validate(h.world, gift));
    apply(h.world, gift);
    CHECK(h.world.get_opinion(h.members[3], mother) == preview.delta_head);
    CHECK(h.world.characters().dynasty[mother.index()] == foreign);
    CHECK(h.world.dynasties().head[h.dynasty.index()] == ward);
    CHECK(h.world.treasury(economy::AccountRef::of(foreign)) == foreign_money);
    CHECK(h.world.check_invariants().empty());
}
