#include "pat/sim/family_systems.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/relations_rules.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/succession_disputes.hpp"
#include "pat/sim/succession_regency.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numeric>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace pat::sim;

constexpr Date kStart = Date::from_ymd(1703, 1, 1);
constexpr std::uint64_t kSeed = 31;

struct Family {
    World world{kStart, kSeed};
    DynastyId dynasty;
    SuccessionRules rules = SuccessionRules::defaults();

    Family() {
        REQUIRE(world.enable_dynasty_mode());
        dynasty = world.create_dynasty(pat::core::StringId(1));
    }

    CharacterId person(int age,
                       Sex sex = Sex::Male,
                       CharacterId father = {},
                       CharacterId mother = {},
                       DynastyId house = {}) {
        CharacterInit init;
        init.dynasty = house.valid() ? house : dynasty;
        init.birth_date = Date::from_ymd(kStart.year() - age, 1, 1);
        init.sex = sex;
        init.father = father;
        init.mother = mother;
        const CharacterId id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    void retire(CharacterId id) { REQUIRE(world.die(id, CauseOfDeath::Illness)); }

    [[nodiscard]] CharacterId successor(CharacterId predecessor) const {
        return fallback_successor(world, dynasty, predecessor);
    }

    [[nodiscard]] SuccessionResult resolve(CharacterId predecessor = {}) const {
        return resolve_successor(world, rules, dynasty, predecessor);
    }

    void law(SuccessionLaw value) { world.set_dynasty_succession_law(dynasty, value); }

    void status(CharacterId id, std::uint8_t flags) {
        family::PersonStatus row;
        row.character = id;
        row.flags = flags;
        if ((flags & family::kPersonTonsured) != 0) {
            row.tonsured_on = world.today();
        }
        if ((flags & family::kPersonDisowned) != 0) {
            row.disowned_on = world.today();
        }
        REQUIRE(world.set_family_status(row));
    }

    void designate(CharacterId id) {
        family::SuccessionState row;
        row.dynasty = dynasty;
        row.designated_heir = id;
        REQUIRE(world.set_family_succession(row));
    }

    void skill_points(CharacterId id, int value) {
        world.set_character_skill(id, Skill::Stewardship, pat::core::Fixed32::from_int(value));
    }
};

std::vector<CharacterId> order_ids(const SuccessionResult& result) {
    std::vector<CharacterId> ids;
    for (const auto& row : result.order) {
        ids.push_back(row.character);
    }
    return ids;
}

SuccessionRules neutral_council_rules() {
    auto rules = SuccessionRules::defaults();
    rules.skills_weight_permille = 1000;
    rules.age_weight_permille = 0;
    rules.son_bonus = 0;
    rules.daughter_bonus = 0;
    rules.brother_bonus = 0;
    rules.nephew_bonus = 0;
    rules.opinion_weight_permille = 0;
    rules.loyalty_weight_permille = 0;
    rules.piety_weight_permille = 0;
    rules.legitimized_penalty = 0;
    rules.female_penalty = 0;
    return rules;
}

Command die(CharacterId id) {
    return Command{DynastyId{}, cmd::Die{id, CauseOfDeath::Illness}};
}

std::size_t successor_commands(const Simulation& sim) {
    std::size_t count = 0;
    for (const auto& entry : sim.command_log().entries()) {
        if (entry.accepted() && entry.source == CommandSource::Internal &&
            std::holds_alternative<cmd::SetDynastyHead>(entry.command.payload)) {
            ++count;
        }
    }
    return count;
}

}  // namespace

TEST_CASE("fallback succession: sons, brothers and nephews precede an older unrelated adult") {
    Family f;
    const CharacterId mother = f.person(89, Sex::Female);
    const CharacterId head = f.person(64, Sex::Male, {}, mother);
    const CharacterId brother = f.person(55, Sex::Male, {}, mother);
    const CharacterId nephew = f.person(29, Sex::Male, brother);
    const CharacterId younger = f.person(30, Sex::Male, head);
    const CharacterId first_older = f.person(35, Sex::Male, head);
    const CharacterId second_older = f.person(35, Sex::Male, head);
    const CharacterId daughter = f.person(39, Sex::Female, head);
    const CharacterId elder = f.person(72);
    const CharacterId minor = f.person(15, Sex::Male, head);

    f.retire(head);
    CHECK(f.successor(head) == first_older);
    f.retire(first_older);
    CHECK(f.successor(head) == second_older);
    f.retire(second_older);
    CHECK(f.successor(head) == younger);
    f.retire(younger);
    CHECK(f.successor(head) == brother);
    f.retire(brother);
    CHECK(f.successor(head) == nephew);
    f.retire(nephew);
    CHECK(f.successor(head) == elder);
    f.retire(elder);
    CHECK(f.successor(head) == daughter);
    CHECK(f.world.is_alive(minor));
}

TEST_CASE("fallback succession: daughters and their adult children precede unrelated women") {
    Family f;
    const CharacterId head = f.person(65);
    const CharacterId elder = f.person(72, Sex::Female);
    const CharacterId daughter = f.person(41, Sex::Female, head);
    const CharacterId granddaughter = f.person(19, Sex::Female, {}, daughter);
    const CharacterId minor = f.person(15, Sex::Male, head);

    f.retire(head);
    CHECK(f.successor(head) == daughter);
    f.retire(daughter);
    CHECK(f.successor(head) == granddaughter);
    f.retire(granddaughter);
    CHECK(f.successor(head) == elder);
    f.retire(elder);
    CHECK_FALSE(f.successor(head).valid());
    CHECK(f.world.is_alive(minor));
    CHECK_FALSE(f.world.dynasty_extinct(f.dynasty));
}

TEST_CASE("succession: a head death appoints a survivor after the whole batch and replays the appointment") {
    Family f;
    const CharacterId head = f.person(67);
    const CharacterId first = f.person(38, Sex::Male, head);
    const CharacterId survivor = f.person(29, Sex::Male, head);
    REQUIRE(f.world.set_dynasty_head(f.dynasty, head));

    Simulation sim(f.world);
    ReplayRecorder recorder(kSeed, 0x5155ULL, kStart, 1);
    REQUIRE(sim.submit(die(head)));
    REQUIRE(sim.submit(die(first)));
    (void)sim.tick();
    recorder.after_tick(sim);
    REQUIRE(sim.world().dynasties().head[f.dynasty.index()] == survivor);
    REQUIRE(successor_commands(sim) == 1);
    CHECK(sim.world().is_archived(first));
    CHECK(sim.world().check_invariants().empty());

    const auto entries = sim.world().query_chronicle(
        f.dynasty, sim.world().today(), sim.world().today(), ChronicleKind::HeadChanged);
    REQUIRE(entries.size() == 1);
    CHECK(entries.front().b == survivor);

    auto parsed = deserialize_replay(serialize_replay(recorder.finish(sim)));
    REQUIRE(parsed.has_value());
    CHECK(parsed.value().commands.size() == 2);
    Simulation replayed(f.world);
    CHECK(play_replay(replayed, parsed.value()).ok);
    CHECK(replayed.world().compute_hash() == sim.world().compute_hash());
    CHECK(successor_commands(replayed) == 1);

    (void)sim.tick();
    CHECK(successor_commands(sim) == 1);
}

TEST_CASE("succession: a saved internal death appoints the successor and the last death marks extinction") {
    Family f;
    const CharacterId head = f.person(61);
    const CharacterId child = f.person(30, Sex::Male, head);
    REQUIRE(f.world.set_dynasty_head(f.dynasty, head));
    CHECK_FALSE(f.world.dynasty_extinct(f.dynasty));
    CHECK_FALSE(f.world.dynasty_extinct(DynastyId{}));

    Simulation original(f.world);
    original.restore_state(f.world, {die(head)});
    auto loaded = deserialize_save(serialize_save(original.world(), original.pending_internal()));
    REQUIRE(loaded.has_value());
    Simulation resumed(f.world);
    resumed.restore_state(std::move(loaded.value().world), std::move(loaded.value().pending_internal));

    (void)original.tick();
    (void)resumed.tick();
    CHECK(original.world().compute_hash() == resumed.world().compute_hash());
    CHECK(resumed.world().dynasties().head[f.dynasty.index()] == child);
    CHECK(successor_commands(resumed) == 1);

    REQUIRE(resumed.submit(die(child)));
    (void)resumed.tick();
    CHECK(resumed.world().dynasty_extinct(f.dynasty));
    CHECK_FALSE(resumed.world().dynasties().head[f.dynasty.index()].valid());
    CHECK(successor_commands(resumed) == 1);
    const auto entries = resumed.world().query_chronicle(
        f.dynasty, kStart, resumed.world().today(), ChronicleKind::Extinction);
    REQUIRE(entries.size() == 1);
    CHECK(entries.front().a == child);
}

TEST_CASE("succession: unrelated and rejected deaths leave the head, an explicit appointment prevails") {
    Family f;
    const CharacterId head = f.person(65);
    const CharacterId relative = f.person(32, Sex::Male, head);
    const CharacterId appointment = f.person(55);
    const CharacterId other = f.person(50);
    REQUIRE(f.world.set_dynasty_head(f.dynasty, head));

    Simulation sim(std::move(f.world));
    REQUIRE(sim.submit(Command{DynastyId{}, cmd::Die{head, CauseOfDeath::None}}));
    REQUIRE(sim.submit(die(other)));
    (void)sim.tick();
    CHECK(sim.world().dynasties().head[f.dynasty.index()] == head);
    CHECK(successor_commands(sim) == 0);

    REQUIRE(sim.submit(die(head)));
    REQUIRE(sim.submit(Command{DynastyId{}, cmd::SetDynastyHead{f.dynasty, appointment}}));
    (void)sim.tick();
    CHECK(sim.world().dynasties().head[f.dynasty.index()] == appointment);
    CHECK(sim.world().is_alive(relative));
    CHECK(successor_commands(sim) == 0);

    Family headless;
    const CharacterId member = headless.person(51);
    const CharacterId other_member = headless.person(24, Sex::Male, member);
    Simulation without_head(std::move(headless.world));
    REQUIRE(without_head.submit(die(member)));
    (void)without_head.tick();
    CHECK(without_head.world().is_alive(other_member));
    CHECK_FALSE(without_head.world().dynasties().head[headless.dynasty.index()].valid());
    CHECK(successor_commands(without_head) == 0);
}

TEST_CASE("succession runtime: E8 appoints by law and records the predecessor and reason") {
    Family f;
    const auto head = f.person(60);
    bool appointment = false;
    SUBCASE("the adult daughter receives the female-head honor cost") {}
    SUBCASE("a vacant appointment with one claimant succeeds directly") {
        appointment = true;
    }
    const auto successor = f.person(20, appointment ? Sex::Male : Sex::Female, head);
    if (appointment) {
        f.law(SuccessionLaw::Appointment);
    }
    REQUIRE(f.world.set_dynasty_head(f.dynasty, head));
    const auto honor = f.world.dynasties().honor[f.dynasty.index()];
    Simulation sim(std::move(f.world));
    install_family_systems(sim, {}, {}, std::make_shared<const SuccessionRules>(f.rules));
    REQUIRE(sim.submit(die(head)));
    CHECK(sim.tick().internal_commands.applied == 1);
    CHECK(sim.world().dynasties().head[f.dynasty.index()] == successor);
    CHECK(sim.world().family_dispute(f.dynasty) == nullptr);
    CHECK(sim.world().dynasties().honor[f.dynasty.index()] ==
          honor + (appointment ? 0 : f.rules.female_head_honor));
    const auto reason = appointment ? HeirReason::EldestSon : HeirReason::Daughter;
    const auto& entry = sim.command_log().entries().back();
    CHECK(entry.command.payload == CommandPayload{cmd::Succeed{f.dynasty, successor, reason}});
    const auto history =
        sim.world().query_chronicle(f.dynasty, kStart, sim.world().today(), ChronicleKind::HeadChanged);
    REQUIRE(history.size() == 2);
    CHECK(history.back().a == head);
    CHECK(history.back().b == successor);
    CHECK(history.back().param == static_cast<std::int32_t>(reason));
    CHECK(sim.world().check_invariants().empty());
}

TEST_CASE("succession runtime: dispute authority, saved weights, penalties, save and replay") {
    using pat::core::Fixed32;
    const auto defaults = SuccessionRules::defaults();
    CHECK(defaults.dispute_days == 180);
    CHECK(defaults.dispute_loser_loyalty == 10);
    Family f;
    f.rules = neutral_council_rules();
    f.rules.lawful_bonus = 0;
    f.rules.dispute_days = 2;
    f.rules.dispute_loser_loyalty = 7;
    const auto head = f.person(60);
    const auto first_adult = f.person(30);
    const auto second_adult = f.person(24);
    const auto minor = f.person(13);
    f.skill_points(first_adult, 10);
    f.skill_points(second_adult, 8);
    f.skill_points(minor, 15);
    f.law(SuccessionLaw::FamilyCouncil);
    f.world.set_dynasty_unity(f.dynasty, Fixed32::from_int(80));
    REQUIRE(f.world.set_dynasty_head(f.dynasty, head));
    const auto rules = std::make_shared<const SuccessionRules>(f.rules);
    Simulation sim(f.world);
    install_succession_systems(sim, rules);
    ReplayRecorder recorder(311, kSeed, kStart, 1);

    REQUIRE(sim.submit(die(head)));
    (void)sim.tick();
    recorder.after_tick(sim);
    const auto* opened = sim.world().family_dispute(f.dynasty);
    REQUIRE(opened != nullptr);
    const auto snapshot = *opened;
    CHECK(snapshot.predecessor == head);
    CHECK(snapshot.resolve_by == snapshot.opened + rules->dispute_days);
    CHECK(snapshot.claimants_n == 3);
    CHECK(snapshot.claimants[0] == family::DisputeClaimant{minor, 15});
    CHECK(snapshot.claimants[1] == family::DisputeClaimant{first_adult, 10});
    CHECK(snapshot.claimants[2] == family::DisputeClaimant{second_adult, 8});
    CHECK_FALSE(sim.world().dynasties().head[f.dynasty.index()].valid());
    CHECK(family_acting_head(sim.world(), f.dynasty) == first_adult);

    REQUIRE(sim.submit(die(first_adult)));
    REQUIRE(sim.submit(Command{{}, cmd::SetDynastyHead{f.dynasty, second_adult}}));
    REQUIRE(sim.submit(Command{{}, cmd::Succeed{f.dynasty, second_adult, HeirReason::CouncilChoice}}));
    (void)sim.tick();
    recorder.after_tick(sim);
    CHECK(sim.last_report().external_commands.rejected == 2);
    REQUIRE(sim.world().family_dispute(f.dynasty) != nullptr);
    CHECK(*sim.world().family_dispute(f.dynasty) == snapshot);
    CHECK(family_acting_head(sim.world(), f.dynasty) == second_adult);
    CHECK_FALSE(sim.world().dynasties().head[f.dynasty.index()].valid());

    auto mid_save = deserialize_save(serialize_save(sim.world(), sim.pending_internal()));
    REQUIRE(mid_save.has_value());
    Simulation resumed(f.world);
    install_succession_systems(resumed, rules);
    resumed.restore_state(std::move(mid_save.value().world), std::move(mid_save.value().pending_internal));
    const auto month = Date::from_ymd(1703, 2, 1);
    while (sim.world().today() < month) {
        (void)sim.tick();
        (void)resumed.tick();
        recorder.after_tick(sim);
        CHECK(sim.world().compute_hash() == resumed.world().compute_hash());
    }
    CHECK_FALSE(sim.world().dynasties().head[f.dynasty.index()].valid());
    CHECK(sim.world().dynasties().unity[f.dynasty.index()] == Fixed32::from_int(80));
    REQUIRE(sim.pending_internal().size() == 2);
    const auto& choice = std::get<cmd::ResolveSuccessionDispute>(sim.pending_internal()[1].payload);
    auto expected_streams = f.world.rng();
    auto& expected = expected_streams.stream("dynasty.dispute");
    (void)expected.bounded(1000);
    const auto winner = expected.bounded(23) < 15 ? minor : second_adult;
    const auto loser = winner == minor ? second_adult : minor;
    CHECK(choice.winner == winner);
    CHECK(choice.intervention == 0);
    CHECK(sim.world().rng().save() == expected_streams.save());

    auto queued = deserialize_save(serialize_save(sim.world(), sim.pending_internal()));
    REQUIRE(queued.has_value());
    REQUIRE(queued.value().pending_internal.size() == 2);
    CHECK(queued.value().pending_internal[1] == sim.pending_internal()[1]);
    Simulation pending(f.world);
    install_succession_systems(pending, rules);
    pending.restore_state(std::move(queued.value().world), std::move(queued.value().pending_internal));
    (void)sim.tick();
    (void)resumed.tick();
    (void)pending.tick();
    recorder.after_tick(sim);
    CHECK(sim.world().compute_hash() == resumed.world().compute_hash());
    CHECK(sim.world().compute_hash() == pending.world().compute_hash());
    CHECK(sim.world().rng().save() == expected_streams.save());
    CHECK(sim.world().family_dispute(f.dynasty) == nullptr);
    CHECK(sim.world().dynasties().head[f.dynasty.index()] == winner);
    CHECK(sim.world().get_opinion(loser, winner) == Fixed32::from_int(-rules->dispute_loser_opinion));
    CHECK(sim.world().characters().loyalty_head[loser.index()] ==
          f.world.characters().loyalty_head[loser.index()] - Fixed32::from_int(rules->dispute_loser_loyalty));
    CHECK(sim.world().dynasties().unity[f.dynasty.index()] ==
          Fixed32::from_int(80 - rules->dispute_monthly_unity - rules->dispute_resolution_unity));
    const auto standing = sim.world().standing_changes(f.dynasty);
    REQUIRE(standing.size() >= 2);
    CHECK(standing[standing.size() - 2].reason == kStandingReasonDisputeMonthly);
    CHECK(standing.back().reason == kStandingReasonDisputeResolved);
    CHECK(sim.world().check_invariants().empty());

    const auto log = CommandLog::deserialize(sim.command_log().serialize());
    REQUIRE(log.has_value());
    CHECK(log.value() == sim.command_log());
    const auto replay = deserialize_replay(serialize_replay(recorder.finish(sim)));
    REQUIRE(replay.has_value());
    Simulation playback(f.world);
    install_succession_systems(playback, rules);
    CHECK(play_replay(playback, replay.value()).ok);
    CHECK(playback.world().compute_hash() == sim.world().compute_hash());
}

TEST_CASE("succession runtime: an exhausted dispute closes and preserves dynasty extinction") {
    Family f;
    const auto head = f.person(60);
    const auto adult = f.person(25);
    const auto minor = f.person(13);
    f.law(SuccessionLaw::Appointment);
    f.rules.dispute_days = 1;
    f.rules.dispute_margin = 1000;
    REQUIRE(f.world.set_dynasty_head(f.dynasty, head));
    Simulation sim(f.world);
    install_succession_systems(sim, std::make_shared<const SuccessionRules>(f.rules));
    REQUIRE(sim.submit(die(head)));
    (void)sim.tick();
    REQUIRE(sim.world().family_dispute(f.dynasty) != nullptr);
    CHECK(family_acting_head(sim.world(), f.dynasty) == adult);
    REQUIRE(sim.submit(die(adult)));
    (void)sim.tick();
    CHECK(sim.world().family_caretaker(f.dynasty) == minor);
    CHECK_FALSE(sim.world().dynasties().head[f.dynasty.index()].valid());
    REQUIRE(sim.submit(die(minor)));
    sim.run_days(Date::from_ymd(1703, 2, 1) - sim.world().today());
    REQUIRE(sim.pending_internal().size() == 2);
    const auto& choice = std::get<cmd::ResolveSuccessionDispute>(sim.pending_internal().back().payload);
    CHECK_FALSE(choice.winner.valid());
    auto expected_streams = f.world.rng();
    auto& expected = expected_streams.stream("dynasty.dispute");
    (void)expected.bounded(1000);
    (void)expected.bounded(1);
    CHECK(sim.world().rng().save() == expected_streams.save());
    (void)sim.tick();
    CHECK(sim.world().dynasty_extinct(f.dynasty));
    CHECK(sim.world().family_dispute(f.dynasty) == nullptr);
    CHECK_FALSE(sim.world().dynasties().head[f.dynasty.index()].valid());
    const auto extinctions =
        sim.world().query_chronicle(f.dynasty, kStart, sim.world().today(), ChronicleKind::Extinction);
    REQUIRE(extinctions.size() == 1);
    CHECK(extinctions.front().a == minor);
    CHECK(sim.world().check_invariants().empty());
}

TEST_CASE("succession runtime: signed weights are shifted uniformly and a departed claimant is skipped") {
    Family f;
    const auto head = f.person(60);
    const auto leader = f.person(25);
    const auto runner_up = f.person(23);
    const auto departed = f.person(30);
    REQUIRE(f.world.set_dynasty_head(f.dynasty, head));
    f.retire(head);
    family::Dispute dispute;
    dispute.dynasty = f.dynasty;
    dispute.predecessor = head;
    dispute.opened = kStart;
    dispute.resolve_by = kStart;
    dispute.claimants_n = 3;
    dispute.claimants[0] = {departed, 5};
    dispute.claimants[1] = {leader, 0};
    dispute.claimants[2] = {runner_up, -3};
    REQUIRE(f.world.set_family_dispute(dispute));
    const auto other_house = f.world.create_dynasty(pat::core::StringId(2));
    f.world.set_character_dynasty(departed, other_house);
    REQUIRE(f.world.set_dynasty_head(other_house, departed));
    CHECK(f.world.family_caretaker(f.dynasty) == leader);
    CHECK(f.world.check_invariants().empty());

    f.rules.imperial_intervention_permille = 1000;
    Simulation sim(f.world);
    install_succession_systems(sim, std::make_shared<const SuccessionRules>(f.rules));
    sim.run_days(Date::from_ymd(1703, 2, 1) - kStart);
    REQUIRE(sim.pending_internal().size() == 2);
    const auto& choice = std::get<cmd::ResolveSuccessionDispute>(sim.pending_internal().back().payload);
    auto expected_streams = f.world.rng();
    auto& expected = expected_streams.stream("dynasty.dispute");
    (void)expected.bounded(1000);
    const auto winner = expected.bounded(5) < 4 ? leader : runner_up;
    CHECK(choice.winner == winner);
    CHECK(choice.intervention == 1);
    CHECK(sim.world().rng().save() == expected_streams.save());
    (void)sim.tick();
    CHECK(sim.world().dynasties().head[f.dynasty.index()] == winner);
    CHECK(sim.world().get_opinion(departed, winner) == pat::core::Fixed32{});
    CHECK(sim.world().check_invariants().empty());
}

TEST_CASE("regency: accession chooses a widow, guardian, eldest paternal uncle, council or crown") {
    Family f;
    const auto foreign_house = f.world.create_dynasty(pat::core::StringId(2));
    const auto grandfather = f.person(70);
    const auto predecessor = f.person(45, Sex::Male, grandfather);
    const auto widow = f.person(40, Sex::Female, {}, {}, foreign_house);
    const auto elder_uncle = f.person(42, Sex::Male, grandfather);
    const auto younger_uncle = f.person(38, Sex::Male, grandfather);
    const auto guardian = f.person(35);
    const auto council = f.person(34);
    const auto ward = f.person(10, Sex::Male, predecessor, widow);
    REQUIRE(f.world.marry(predecessor, widow));
    REQUIRE(f.world.set_dynasty_head(f.dynasty, predecessor));
    REQUIRE(f.world.set_family_succession({f.dynasty, {}, guardian}));
    f.rules.unpopular_dispute_enabled = false;

    auto expected = widow;
    auto kind = family::RegencyKind::Mother;
    SUBCASE("the widow keeps her birth house") {}
    SUBCASE("a former spouse is ineligible and the testamentary guardian takes office") {
        REQUIRE(f.world.end_marriage(predecessor));
        expected = guardian;
        kind = family::RegencyKind::Guardian;
    }
    SUBCASE("a dead guardian yields to the older paternal uncle") {
        f.retire(widow);
        f.retire(guardian);
        expected = elder_uncle;
        kind = family::RegencyKind::Uncle;
    }
    SUBCASE("council chooses the highest existing council score") {
        f.retire(widow);
        f.retire(guardian);
        f.retire(elder_uncle);
        f.retire(younger_uncle);
        f.rules = neutral_council_rules();
        f.skill_points(council, 15);
        expected = council;
        kind = family::RegencyKind::Council;
    }
    SUBCASE("without adults the crown leaves the ward as the acting head") {
        f.retire(widow);
        f.retire(guardian);
        f.retire(elder_uncle);
        f.retire(younger_uncle);
        f.retire(council);
        f.retire(grandfather);
        expected = {};
        kind = family::RegencyKind::Imperial;
    }

    Simulation sim(f.world);
    install_succession_systems(sim, std::make_shared<const SuccessionRules>(f.rules));
    REQUIRE(sim.submit(die(predecessor)));
    (void)sim.tick();
    CHECK(sim.world().dynasties().head[f.dynasty.index()] == ward);
    const auto* row = sim.world().family_regency(f.dynasty);
    REQUIRE(row != nullptr);
    CHECK(row->ward == ward);
    CHECK(row->regent == expected);
    CHECK(row->kind == kind);
    CHECK(row->started == sim.world().today());
    CHECK(family_acting_head(sim.world(), f.dynasty) == (expected.valid() ? expected : ward));
    CHECK(sim.world().characters().dynasty[widow.index()] == foreign_house);
    CHECK(sim.command_log().entries().back().command.payload ==
          CommandPayload{cmd::AssignRegent{f.dynasty, ward, expected, kind}});
    CHECK(sim.world().check_invariants().empty());
}

TEST_CASE("regency: the council and explicit assignment bar a ward's enemy until a truce") {
    Family f;
    f.rules = neutral_council_rules();
    const auto ward = f.person(10);
    const auto enemy = f.person(35);
    const auto younger = f.person(27);
    const auto first_older = f.person(30);
    const auto second_older = f.person(30);
    REQUIRE(f.world.set_dynasty_head(f.dynasty, ward));
    f.skill_points(enemy, 20);
    for (const auto candidate : {younger, first_older, second_older}) {
        f.skill_points(candidate, 10);
    }

    auto holder = ward;
    auto target = enemy;
    SUBCASE("ward to candidate") {}
    SUBCASE("candidate to ward") {
        std::swap(holder, target);
    }
    REQUIRE(f.world.set_feud_level(holder, target, FeudLevel::Feud, f.world.today()));
    const Command manual{{}, cmd::AssignRegent{f.dynasty, ward, enemy, family::RegencyKind::Council}};
    const CommandContent content{.succession = &f.rules};
    CHECK_FALSE(validate(f.world, manual, content).has_value());
    const auto regular = choose_regent(f.world, f.rules, f.dynasty);
    REQUIRE(regular.has_value());
    CHECK(regular->kind == family::RegencyKind::Council);
    CHECK(regular->regent == first_older);

    REQUIRE(f.world.begin_truce(ward, enemy, f.world.today() + 30));
    CHECK(validate(f.world, manual, content).has_value());
    const auto truced = choose_regent(f.world, f.rules, f.dynasty);
    REQUIRE(truced.has_value());
    CHECK(truced->regent == enemy);
}

TEST_CASE("regency: unauthorized dismissal fails and replacements never restore dismissed regents") {
    using pat::core::Fixed32;
    Family f;
    const auto ward = f.person(10);
    const auto regent = f.person(60);
    const auto replacement = f.person(40);
    const auto last = f.person(20);
    const auto foreign_house = f.world.create_dynasty(pat::core::StringId(2));
    REQUIRE(f.world.set_dynasty_head(f.dynasty, ward));
    family::Regency row;
    row.dynasty = f.dynasty;
    row.ward = ward;
    row.regent = regent;
    row.kind = family::RegencyKind::Council;
    row.started = kStart;
    REQUIRE(f.world.set_family_regency(row));
    f.rules.dismiss_support_threshold = 0;
    auto rules = std::make_shared<const SuccessionRules>(f.rules);
    Simulation sim(f.world);
    install_succession_systems(sim, rules);

    const cmd::DismissRegent dismiss{f.dynasty};
    REQUIRE(sim.submit({foreign_house, dismiss}));
    REQUIRE(sim.submit({{}, dismiss}));
    CHECK(sim.tick().external_commands.rejected == 2);
    CHECK(family_acting_head(sim.world(), f.dynasty) == regent);
    REQUIRE(sim.submit({f.dynasty, dismiss}));
    CHECK(sim.tick().external_commands.applied == 1);
    CHECK(family_acting_head(sim.world(), f.dynasty) == replacement);
    CHECK(sim.world().get_opinion(regent, ward) == Fixed32::from_int(-f.rules.dismiss_opinion));
    CHECK(sim.world().dynasties().honor[f.dynasty.index()] ==
          f.world.dynasties().honor[f.dynasty.index()] - f.rules.dismiss_honor);
    REQUIRE(sim.submit({f.dynasty, dismiss}));
    (void)sim.tick();
    CHECK(family_acting_head(sim.world(), f.dynasty) == last);
    REQUIRE(sim.submit(die(last)));
    (void)sim.tick();
    REQUIRE(sim.world().family_regency(f.dynasty) != nullptr);
    CHECK(sim.world().family_regency(f.dynasty)->kind == family::RegencyKind::Imperial);
    CHECK(family_acting_head(sim.world(), f.dynasty) == ward);
    CHECK(sim.world().check_invariants().empty());
}

TEST_CASE("regency: dispute uses a minor caretaker until majority without transferring the title") {
    Family f;
    const auto predecessor = f.person(55);
    const auto ward = f.person(15);
    const auto younger = f.person(12);
    const auto regent = f.person(30);
    REQUIRE(f.world.set_dynasty_head(f.dynasty, predecessor));
    f.retire(predecessor);
    family::Dispute dispute;
    dispute.dynasty = f.dynasty;
    dispute.predecessor = predecessor;
    dispute.opened = kStart;
    dispute.resolve_by = kStart + 400;
    dispute.claimants_n = 2;
    dispute.claimants[0] = {ward, 60};
    dispute.claimants[1] = {younger, 50};
    REQUIRE(f.world.set_family_dispute(dispute));
    Simulation sim(f.world);
    install_succession_systems(sim);
    (void)sim.tick();
    const auto* row = sim.world().family_regency(f.dynasty);
    REQUIRE(row != nullptr);
    CHECK(row->ward == ward);
    CHECK(family_acting_head(sim.world(), f.dynasty) == regent);
    CHECK_FALSE(sim.world().dynasties().head[f.dynasty.index()].valid());

    const Date birthday = adulthood_date(f.world.characters().birth_date[ward.index()]);
    sim.run_days(birthday - sim.world().today());
    CHECK(sim.world().family_regency(f.dynasty) == nullptr);
    CHECK(sim.world().family_dispute(f.dynasty) != nullptr);
    CHECK(family_acting_head(sim.world(), f.dynasty) == ward);
    CHECK_FALSE(sim.world().dynasties().head[f.dynasty.index()].valid());
    (void)sim.tick();
    const auto history = sim.world().chronicle(f.dynasty);
    CHECK(std::ranges::count_if(history, [&](const auto& note) {
              return note.kind == ChronicleKind::Note && note.param == kNoteRegencyEnded &&
                     note.date == birthday && note.a == ward && note.b == regent;
          }) == 1);
    CHECK(sim.world().check_invariants().empty());
}

TEST_CASE("regency: queued yearly check consumes one draw, survives save and obeys foreign usurpation rule") {
    using pat::core::Fixed32;
    Family f;
    auto house = f.dynasty;
    bool foreign = false;
    auto base = 1000;
    SUBCASE("a domestic regent takes the title") {}
    SUBCASE("a foreign mother keeps her house and leaves the title with the ward") {
        foreign = true;
        house = f.world.create_dynasty(pat::core::StringId(2));
    }
    SUBCASE("zero risk still consumes a draw") {
        base = 0;
    }
    const auto predecessor = f.person(45);
    const auto mother = f.person(40, Sex::Female, {}, {}, house);
    const auto ward = f.person(10, Sex::Male, predecessor, mother);
    REQUIRE(f.world.marry(predecessor, mother));
    REQUIRE(f.world.set_dynasty_head(f.dynasty, predecessor));
    f.rules.regency_base_permille = base;
    f.rules.regency_cap = 1000;
    const auto rules = std::make_shared<const SuccessionRules>(f.rules);
    f.world.set_dynasty_unity(f.dynasty, Fixed32::from_int(50));
    Simulation sim(f.world);
    install_succession_systems(sim, rules);
    REQUIRE(sim.submit(die(predecessor)));
    (void)sim.tick();
    const auto* row = sim.world().family_regency(f.dynasty);
    REQUIRE(row != nullptr);
    const auto anniversary = anniversary_in_year(row->started, row->started.year() + 1);
    economy::Breakdown explain;
    CHECK(regent_risk(sim.world(), *rules, *row, nullptr, &explain) == base);
    CHECK(explain.is_consistent());
    auto expected_rng = sim.world().rng();
    (void)expected_rng.stream("dynasty.regency").bounded(1000);
    sim.run_days(anniversary - sim.world().today());
    CHECK(sim.world().rng().save() == expected_rng.save());
    REQUIRE(sim.pending_internal().size() == 1);
    const auto& check = std::get<cmd::RegencyCheck>(sim.pending_internal().front().payload);
    CHECK(check.risk_permille == base);
    CHECK(check.regent == mother);
    CHECK(check.ward == ward);
    CHECK(check.foreign == static_cast<std::uint8_t>(foreign));
    CHECK(check.usurp == static_cast<std::uint8_t>(base != 0));

    auto saved = deserialize_save(serialize_save(sim.world(), sim.pending_internal()));
    REQUIRE(saved.has_value());
    REQUIRE(saved.value().pending_internal.size() == 1);
    CHECK(saved.value().pending_internal.front() == sim.pending_internal().front());
    Simulation resumed(f.world);
    install_succession_systems(resumed, rules);
    resumed.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
    (void)sim.tick();
    (void)resumed.tick();
    CHECK(resumed.world().compute_hash() == sim.world().compute_hash());
    CHECK(sim.world().rng().save() == expected_rng.save());
    CHECK(sim.world().characters().dynasty[mother.index()] == house);
    if (!foreign && base != 0) {
        CHECK(sim.world().dynasties().head[f.dynasty.index()] == mother);
        CHECK(sim.world().family_regency(f.dynasty) == nullptr);
    } else {
        CHECK(sim.world().dynasties().head[f.dynasty.index()] == ward);
        const auto* next = sim.world().family_regency(f.dynasty);
        REQUIRE(next != nullptr);
        CHECK(next->last_risk_permille == base);
        CHECK(next->checks_done == 1);
    }
    CHECK(sim.world().check_invariants().empty());
}

TEST_CASE("regency: risk uses directed ward opinion until the ward becomes the regent's own house head") {
    using pat::core::Fixed32;
    Family f;
    const auto ward = f.person(8);
    const auto other_house = f.world.create_dynasty(pat::core::StringId(2));
    auto regent_house = f.dynasty;
    SUBCASE("same-house dispute caretaker") {}
    SUBCASE("foreign mother") {
        regent_house = other_house;
    }
    const auto regent = f.person(30, Sex::Female, {}, {}, regent_house);
    f.world.set_dynasty_unity(f.dynasty, Fixed32::from_int(50));
    f.world.set_character_ambition(regent, Fixed32::from_int(100));
    f.world.set_character_loyalty_head(regent, Fixed32::from_int(100));
    family::Regency row;
    row.dynasty = f.dynasty;
    row.ward = ward;
    row.regent = regent;
    row.kind = regent_house == f.dynasty ? family::RegencyKind::Council : family::RegencyKind::Mother;
    row.started = kStart;
    const auto base = f.rules.regency_base_permille;
    CHECK(regent_loyalty(f.world, row) == Fixed32{});
    CHECK(regent_risk(f.world, f.rules, row) == base + 80);
    REQUIRE(f.world.add_opinion(ward, regent, Fixed32::from_int(50), 1));
    CHECK(regent_loyalty(f.world, row) == Fixed32{});
    CHECK(regent_risk(f.world, f.rules, row) == base + 80);
    REQUIRE(f.world.add_opinion(regent, ward, Fixed32::from_int(-50), 1));
    CHECK(regent_loyalty(f.world, row) == Fixed32::from_int(-50));
    CHECK(regent_risk(f.world, f.rules, row) == base + 120);
    REQUIRE(f.world.set_dynasty_head(f.dynasty, ward));
    CHECK(regent_loyalty(f.world, row) == Fixed32::from_int(regent_house == f.dynasty ? 100 : -50));
    CHECK(regent_risk(f.world, f.rules, row) == (regent_house == f.dynasty ? base : base + 120));

    row.kind = family::RegencyKind::Imperial;
    CHECK_FALSE(regent_loyalty(f.world, row).has_value());
    row.kind = family::RegencyKind::Council;
    row.regent = {};
    CHECK_FALSE(regent_loyalty(f.world, row).has_value());
}

TEST_CASE("regency: dismissal explains the exact fixed-point support, with risk checked separately") {
    using pat::core::Fixed32;
    Family f;
    const auto ward = f.person(8);
    const auto first = f.person(20);
    const auto second = f.person(30);
    const auto foreign_house = f.world.create_dynasty(pat::core::StringId(2));
    const auto regent = f.person(40, Sex::Female, {}, {}, foreign_house);
    for (const auto adult : {first, second}) {
        REQUIRE(f.world.add_opinion(adult, regent, Fixed32::from_raw(-3), 1));
        f.world.set_character_loyalty_head(adult, Fixed32::from_raw(19));
    }
    REQUIRE(f.world.add_opinion(ward, regent, Fixed32::from_int(-80), 1));
    f.world.set_character_loyalty_head(ward, Fixed32::from_int(80));

    family::Regency row;
    row.dynasty = f.dynasty;
    row.ward = ward;
    row.regent = regent;
    row.kind = family::RegencyKind::Mother;
    row.started = kStart;
    const auto without_explanation = regent_dismissal_support(f.world, f.rules, row);
    CHECK(without_explanation.points == 4);
    CHECK_FALSE(without_explanation.meets_risk_threshold);

    economy::Breakdown explain;
    row.last_risk_permille = f.rules.dismiss_risk_threshold;
    const auto support = regent_dismissal_support(f.world, f.rules, row, &explain);
    CHECK(support.points == without_explanation.points);
    CHECK(support.meets_risk_threshold);
    REQUIRE(explain.size() == 3);
    CHECK(explain.is_consistent());
    CHECK(explain.root().code == succession_term::kDismissalSupport);
    CHECK(explain.root().unit == economy::Unit::Points);
    CHECK(explain.total() == support.points);
    const auto opinions = explain.find(succession_term::kDismissalOpinions);
    const auto loyalty = explain.find(succession_term::kDismissalLoyalty);
    REQUIRE(opinions != economy::kNoNode);
    REQUIRE(loyalty != economy::kNoNode);
    CHECK(explain.node(opinions).value == 2);
    CHECK(explain.node(loyalty).value == 2);

    row.kind = family::RegencyKind::Imperial;
    row.regent = {};
    const auto imperial = regent_dismissal_support(f.world, f.rules, row, &explain);
    CHECK(imperial.points == 0);
    CHECK_FALSE(imperial.meets_risk_threshold);
    CHECK(explain.is_consistent());
    CHECK(explain.total() == 0);
}

TEST_CASE("succession laws: majorat admits the eldest son at seventeen and a minor needs a regent") {
    Family f;
    const auto head = f.person(60);
    const auto elder = f.person(17, Sex::Male, head);
    const auto younger = f.person(12, Sex::Male, head);
    f.retire(head);
    const auto result = f.resolve(head);
    CHECK(result.kind == SuccessionKind::Successor);
    CHECK(result.winner == elder);
    CHECK_FALSE(result.minor);
    CHECK_FALSE(result.female_head);
    CHECK(result.honor_delta == 0);
    CHECK(order_ids(result) == std::vector<CharacterId>{elder, younger});
    CHECK(result.order.front().reason == HeirReason::EldestSon);
    f.retire(elder);
    const auto regency = f.resolve(head);
    CHECK(regency.winner == younger);
    CHECK(regency.minor);
}

TEST_CASE("succession laws: representation crosses dead foreign and excluded branches") {
    Family f;
    const auto head = f.person(80);
    const auto elder = f.person(55, Sex::Male, head);
    const auto younger = f.person(40, Sex::Male, head);
    const auto grandchild = f.person(32, Sex::Male, elder);
    const auto great_grandchild = f.person(10, Sex::Male, grandchild);
    f.retire(head);
    SUBCASE("dead elder is represented before the living younger son") {
        f.retire(elder);
    }
    SUBCASE("a transferred elder still connects his own-house descendants") {
        const auto foreign = f.world.create_dynasty(pat::core::StringId(2));
        f.world.set_character_dynasty(elder, foreign);
    }
    SUBCASE("disowning the elder does not disown his descendants") {
        f.status(elder, family::kPersonDisowned);
    }
    SUBCASE("tonsure of the elder does not remove the branch") {
        f.status(elder, family::kPersonTonsured);
    }
    SUBCASE("illegitimacy of the elder does not exclude his lawful descendants") {
        f.world.set_character_legitimacy(elder, Legitimacy::Illegitimate);
    }
    auto result = f.resolve(head);
    CHECK(order_ids(result) == std::vector<CharacterId>{grandchild, great_grandchild, younger});
    CHECK(result.winner == grandchild);
    CHECK(result.order.front().reason == HeirReason::SonLine);
    f.retire(grandchild);
    result = f.resolve(head);
    CHECK(result.winner == great_grandchild);
    CHECK(result.minor);
}

TEST_CASE("succession laws: minorat reverses generations by birth with ascending id ties") {
    Family f;
    const auto head = f.person(80);
    const auto elder = f.person(55, Sex::Male, head);
    const auto younger = f.person(45, Sex::Male, head);
    const auto first_twin = f.person(20, Sex::Male, younger);
    const auto second_twin = f.person(20, Sex::Male, younger);
    const auto older_grandchild = f.person(25, Sex::Male, younger);
    f.retire(head);
    f.law(SuccessionLaw::Minorat);
    auto result = f.resolve(head);
    CHECK(result.winner == younger);
    CHECK(result.order.front().reason == HeirReason::YoungestSon);
    CHECK(order_ids(result) ==
          std::vector<CharacterId>{younger, first_twin, second_twin, older_grandchild, elder});
    f.retire(younger);
    result = f.resolve(head);
    CHECK(result.winner == first_twin);
    CHECK(result.order.front().reason == HeirReason::SonLine);
}

TEST_CASE("succession laws: daughters brothers nephews and nearest kin have distinct reasons") {
    Family f;
    f.rules.female_succession = FemaleSuccession::Always;
    const auto father = f.person(95);
    const auto uncle = f.person(85);
    const auto head = f.person(65, Sex::Male, father);
    const auto brother = f.person(55, Sex::Male, father);
    const auto sister = f.person(60, Sex::Female, father);
    const auto daughter = f.person(40, Sex::Female, head);
    const auto grandson = f.person(19, Sex::Male, {}, daughter);
    const auto brother_son = f.person(30, Sex::Male, brother);
    const auto sister_son = f.person(35, Sex::Male, {}, sister);
    const auto unrelated = f.person(90);
    static_cast<void>(uncle);
    f.retire(head);
    const auto result = f.resolve(head);
    const auto ids = order_ids(result);
    const auto rank = [&](CharacterId id) { return std::ranges::find(ids, id) - ids.begin(); };
    const auto reason = [&](CharacterId id) {
        return result.order[static_cast<std::size_t>(rank(id))].reason;
    };
    CHECK(result.winner == daughter);
    CHECK(result.female_head);
    CHECK(result.honor_delta == -10);
    CHECK(rank(daughter) < rank(grandson));
    CHECK(rank(grandson) < rank(brother));
    CHECK(rank(brother) < rank(brother_son));
    CHECK(rank(brother_son) < rank(sister_son));
    CHECK(rank(sister_son) < rank(father));
    CHECK(rank(father) < rank(sister));
    CHECK(rank(sister) < rank(unrelated));
    CHECK(reason(daughter) == HeirReason::Daughter);
    CHECK(reason(grandson) == HeirReason::DaughterLine);
    CHECK(reason(brother) == HeirReason::Brother);
    CHECK(reason(brother_son) == HeirReason::Nephew);
    CHECK(reason(sister_son) == HeirReason::Nephew);
    CHECK(reason(father) == HeirReason::Kin);
    CHECK(reason(sister) == HeirReason::Kin);
    CHECK(reason(unrelated) == HeirReason::Kin);
}

TEST_CASE("succession laws: eligibility and female policies use eligible adult men only") {
    Family f;
    const auto head = f.person(60);
    const auto daughter = f.person(30, Sex::Female, head);
    const auto man = f.person(40);
    const auto boy = f.person(10);
    f.retire(head);
    CHECK(f.resolve(head).winner == man);
    f.status(man, family::kPersonDisowned);
    auto result = f.resolve(head);
    CHECK(result.winner == daughter);
    CHECK(result.female_head);
    CHECK(order_ids(result) == std::vector<CharacterId>{daughter, boy});

    f.rules.female_succession = FemaleSuccession::Never;
    CHECK(f.resolve(head).winner == boy);
    f.law(SuccessionLaw::Appointment);
    f.designate(daughter);
    result = f.resolve(head);
    REQUIRE(result.dispute.has_value());
    CHECK(result.dispute->reason == family::DisputeReason::NoAppointment);

    f.rules.female_succession = FemaleSuccession::Always;
    REQUIRE(f.world.clear_family_status(man));
    result = f.resolve(head);
    CHECK(result.winner == daughter);
    CHECK(result.order.front().reason == HeirReason::Appointed);

    f.rules.female_succession = FemaleSuccession::IfNoAdultMale;
    CHECK(f.resolve(head).winner == daughter);  // valid appointment bypasses this sex preference
    f.law(SuccessionLaw::Majorat);
    CHECK(f.resolve(head).winner == man);  // a designation alone does not change the law
    f.world.set_character_legitimacy(man, Legitimacy::Illegitimate);
    CHECK(f.resolve(head).winner == daughter);
    f.rules.illegitimate_inherit = true;
    CHECK(f.resolve(head).winner == man);
    f.world.set_character_legitimacy(man, Legitimacy::Legitimized);
    f.rules.illegitimate_inherit = false;
    CHECK(f.resolve(head).winner == man);
}

TEST_CASE("succession eligibility agrees with the candidate pool under every law") {
    Family f;
    const auto head = f.person(60);
    const auto girl = f.person(0, Sex::Female, head);
    const auto boy = f.person(0, Sex::Male, head);
    const auto adult = f.person(30, Sex::Male, head);
    const auto illegitimate = f.person(25, Sex::Male, head);
    const auto tonsured = f.person(35, Sex::Male, head);
    const auto disowned = f.person(40, Sex::Male, head);
    const auto foreign_house = f.world.create_dynasty(pat::core::StringId(2));
    const auto foreigner = f.person(25, Sex::Male, {}, {}, foreign_house);
    f.world.set_character_legitimacy(illegitimate, Legitimacy::Illegitimate);
    f.status(tonsured, family::kPersonTonsured);
    f.status(disowned, family::kPersonDisowned);
    f.retire(head);

    // Check membership, not rank: making an exception to the female preference must neither
    // appoint anyone nor let a designation bypass the hard exclusions.
    for (std::uint8_t law = 0; law < kSuccessionLawCount; ++law) {
        f.law(static_cast<SuccessionLaw>(law));
        for (const auto policy :
             {FemaleSuccession::Never, FemaleSuccession::IfNoAdultMale, FemaleSuccession::Always}) {
            f.rules.female_succession = policy;
            for (const bool allow_illegitimate : {false, true}) {
                f.rules.illegitimate_inherit = allow_illegitimate;
                for (const auto designated : {CharacterId{}, girl, disowned}) {
                    f.designate(designated);
                    const auto order = order_ids(f.resolve(head));
                    for (const auto candidate :
                         {head, girl, boy, adult, illegitimate, tonsured, disowned, foreigner}) {
                        const bool in_order = std::ranges::find(order, candidate) != order.end();
                        CHECK(succession_inheritance_eligible(f.world, f.rules, f.dynasty, head, candidate) ==
                              in_order);
                    }
                }
            }
        }
    }
}

TEST_CASE("succession laws: an ineligible appointment reports a proposal even with one claimant") {
    Family f;
    const auto head = f.person(60);
    const auto heir = f.person(12, Sex::Male, head);
    const auto excluded = f.person(30);
    f.retire(head);
    f.status(excluded, family::kPersonDisowned);
    f.designate(excluded);
    f.law(SuccessionLaw::Appointment);
    const auto result = f.resolve(head);
    CHECK(result.kind == SuccessionKind::Dispute);
    CHECK_FALSE(result.winner.valid());
    REQUIRE(result.dispute.has_value());
    CHECK(result.dispute->reason == family::DisputeReason::NoAppointment);
    REQUIRE(result.dispute->claimants.size() == 1);
    CHECK(result.dispute->claimants.front().character == heir);
    CHECK(result.lawful_heir == heir);
    CHECK_FALSE(f.world.family_dispute(f.dynasty));
    CHECK_FALSE(f.world.family_regency(f.dynasty));
    f.designate(heir);
    const auto appointed = f.resolve(head);
    CHECK(appointed.winner == heir);
    CHECK(appointed.minor);
    CHECK(appointed.order.front().reason == HeirReason::Appointed);
}

TEST_CASE("succession laws: appointment chooses the designated member and keeps majorat display order") {
    Family f;
    const auto head = f.person(65);
    const auto elder = f.person(40, Sex::Male, head);
    const auto appointed = f.person(30, Sex::Male, head);
    f.retire(head);
    f.law(SuccessionLaw::Appointment);
    f.designate(appointed);
    const auto result = f.resolve(head);
    CHECK(result.winner == appointed);
    CHECK(result.lawful_heir == elder);
    CHECK(order_ids(result) == std::vector<CharacterId>{elder, appointed});
    CHECK(result.order[1].reason == HeirReason::Appointed);
}

TEST_CASE("succession laws: council score preserves fractional skills and zero opinions in the mean") {
    using pat::core::Fixed32;
    Family f;
    const auto head = f.person(70);
    const auto son = f.person(40, Sex::Male, head);
    const auto admirer = f.person(30, Sex::Female);
    const auto critic = f.person(45);
    const auto neutral = f.person(20);
    const auto child = f.person(10);
    f.retire(head);
    for (std::size_t i = 0; i < kSkillCount; ++i) {
        f.world.set_character_skill(son, static_cast<Skill>(i), Fixed32::from_ratio(35, 2));
    }
    f.world.set_character_loyalty_head(son, Fixed32::from_int(-25));
    f.world.set_character_piety(son, Fixed32::from_int(75));
    f.world.set_character_legitimacy(son, Legitimacy::Legitimized);
    REQUIRE(f.world.add_opinion(admirer, son, Fixed32::from_int(80), kOtherOpinionReason));
    REQUIRE(f.world.add_opinion(critic, son, Fixed32::from_int(-20), kOtherOpinionReason));
    REQUIRE(f.world.add_opinion(child, son, Fixed32::from_int(100), kOtherOpinionReason));
    static_cast<void>(neutral);
    economy::Breakdown explain;
    const auto score = council_score(f.world, f.rules, f.dynasty, head, son, &explain);
    CHECK(score.terms == std::array<std::int32_t, kCouncilScoreTerms>{35, 12, 30, 10, -5, 7, -10, 0});
    CHECK(score.total == 79);
    CHECK(score.opinion_mean == 20);
    CHECK(score.support == 8);
    CHECK(explain.total() == 79 * std::int64_t{Fixed32::one_raw});
    CHECK(explain.is_consistent());
    CHECK(explain.root().unit == economy::Unit::Points);
    CHECK(score == council_score(f.world, f.rules, f.dynasty, head, son));
    const auto result = f.resolve(head);
    const auto row = std::ranges::find(result.order, son, &SuccessionCandidate::character);
    REQUIRE(row != result.order.end());
    CHECK(row->council == score);
    for (std::size_t i = 0; i < explain.size(); ++i) {
        const auto code = explain.node(static_cast<economy::NodeIndex>(i)).code;
        CHECK_FALSE(succession_term_key(code).empty());
    }
    CHECK(succession_term_key(65535).empty());
}

TEST_CASE("succession laws: council hostility counts adult pairs once and caps each level") {
    Family f;
    const auto predecessor = f.person(70);
    const auto candidate = f.person(29, Sex::Male, predecessor);
    f.retire(predecessor);
    f.rules = neutral_council_rules();

    const auto rival = f.person(40);
    const auto enemy = f.person(40);
    REQUIRE(f.world.set_feud_level(rival, candidate, FeudLevel::Rivalry, f.world.today()));
    REQUIRE(f.world.set_feud_level(candidate, rival, FeudLevel::Rivalry, f.world.today()));
    REQUIRE(f.world.set_feud_level(candidate, enemy, FeudLevel::Rivalry, f.world.today()));
    REQUIRE(f.world.set_feud_level(enemy, candidate, FeudLevel::Feud, f.world.today()));
    const auto score_of_candidate = [&] {
        return council_score(f.world, f.rules, f.dynasty, predecessor, candidate);
    };
    CHECK(score_of_candidate().terms.back() == -15);

    for (int i = 0; i < 3; ++i) {
        REQUIRE(f.world.set_feud_level(f.person(36), candidate, FeudLevel::Rivalry, f.world.today()));
        REQUIRE(f.world.set_feud_level(f.person(36), candidate, FeudLevel::Feud, f.world.today()));
    }
    const auto truced = f.person(36);
    REQUIRE(f.world.set_feud_level(truced, candidate, FeudLevel::Feud, f.world.today()));
    REQUIRE(f.world.begin_truce(truced, candidate, f.world.today() + 30));
    REQUIRE(f.world.set_feud_level(f.person(10), candidate, FeudLevel::Feud, f.world.today()));
    CHECK(score_of_candidate().terms.back() == -45);

    auto rules = f.world.cooperation_rules();
    rules.council = {.rival_penalty = 3, .rival_cap = 100, .enemy_penalty = 7, .enemy_cap = 100};
    f.world.set_cooperation_rules(rules);
    const auto score = score_of_candidate();
    CHECK(score.terms.back() == -40);
    CHECK(score.total == -40);
    CHECK(score.support == 0);
    const auto result = f.resolve(predecessor);
    const auto row = std::ranges::find(result.order, candidate, &SuccessionCandidate::character);
    REQUIRE(row != result.order.end());
    CHECK(row->council == score);

    economy::Breakdown explain;
    explain_council_score(score, explain);
    const auto feud = explain.find(succession_term::kFeudPenalty);
    REQUIRE(feud != economy::kNoNode);
    CHECK(explain.node(feud).value == -40 * std::int64_t{pat::core::Fixed32::one_raw});
    CHECK(explain.is_consistent());
    CHECK(succession_term_key(succession_term::kFeudPenalty) == "succession.council.feud_penalty");
}

TEST_CASE("succession laws: a candidate does not vote for themselves and a minor feud is not a vote") {
    Family f;
    const auto candidate = f.person(27);
    const auto minor = f.person(10);
    REQUIRE(f.world.set_feud_level(minor, candidate, FeudLevel::Feud, f.world.today()));
    const auto score = council_score(f.world, f.rules, f.dynasty, {}, candidate);
    CHECK(score.opinion_mean == 0);
    CHECK(score.terms.back() == 0);
}

TEST_CASE("succession laws: direct kinship council bonuses and female status penalty are distinct") {
    Family f;
    const auto father = f.person(95);
    const auto head = f.person(70, Sex::Male, father);
    const auto brother = f.person(60, Sex::Male, father);
    const auto nephew = f.person(35, Sex::Male, brother);
    const auto daughter = f.person(40, Sex::Female, head);
    f.world.set_character_legitimacy(daughter, Legitimacy::Legitimized);
    f.retire(head);
    CHECK(council_score(f.world, f.rules, f.dynasty, head, brother).terms[2] == 20);
    CHECK(council_score(f.world, f.rules, f.dynasty, head, nephew).terms[2] == 10);
    const auto score = council_score(f.world, f.rules, f.dynasty, head, daughter);
    CHECK(score.terms[2] == 15);
    CHECK(score.terms[6] == -25);
}

TEST_CASE("succession laws: council requires a clear margin and breaks ties by birth then id") {
    Family f;
    f.rules = neutral_council_rules();
    f.law(SuccessionLaw::FamilyCouncil);
    const auto head = f.person(65);
    const auto elder = f.person(40, Sex::Male, head);
    const auto younger = f.person(30, Sex::Male, head);
    const auto twin = f.person(30, Sex::Male, head);
    f.retire(head);
    f.skill_points(younger, 15);
    auto result = f.resolve(head);
    CHECK(result.winner == younger);
    CHECK(result.order.front().reason == HeirReason::CouncilChoice);
    CHECK(result.lawful_heir == elder);
    f.skill_points(younger, 14);
    result = f.resolve(head);
    CHECK(result.kind == SuccessionKind::Dispute);
    REQUIRE(result.dispute.has_value());
    CHECK(result.dispute->reason == family::DisputeReason::CloseScores);
    f.skill_points(younger, 0);
    result = f.resolve(head);
    CHECK(order_ids(result) == std::vector<CharacterId>{elder, younger, twin});
    f.retire(elder);
    f.retire(twin);
    CHECK(f.resolve(head).winner == younger);  // no runner-up means no close-score dispute
}

TEST_CASE("succession laws: unpopular heirs use a strict support boundary and the next adult rival") {
    Family f;
    f.rules = neutral_council_rules();
    const auto head = f.person(70);
    const auto heir = f.person(40, Sex::Male, head);
    const auto represented_child = f.person(10, Sex::Male, heir);
    const auto rival = f.person(30, Sex::Male, head);
    f.retire(head);
    f.world.set_character_loyalty_head(heir, pat::core::Fixed32::from_int(-40));
    CHECK(f.resolve(head).winner == heir);
    f.world.set_character_loyalty_head(heir, pat::core::Fixed32::from_int(-42));
    const auto result = f.resolve(head);
    CHECK(result.kind == SuccessionKind::Dispute);
    REQUIRE(result.dispute.has_value());
    CHECK(result.dispute->reason == family::DisputeReason::UnpopularHeir);
    CHECK(order_ids(result) == std::vector<CharacterId>{heir, represented_child, rival});
    f.rules.unpopular_dispute_enabled = false;
    CHECK(f.resolve(head).winner == heir);
    f.rules.unpopular_dispute_enabled = true;
    f.retire(rival);
    CHECK(f.resolve(head).winner == heir);  // a minor alone is not an adult rival
}

TEST_CASE("succession laws: dispute candidates are capped and retain a distant lawful heir") {
    Family f;
    f.rules = neutral_council_rules();
    f.law(SuccessionLaw::Appointment);
    const auto head = f.person(75);
    const auto lawful = f.person(50, Sex::Male, head);
    std::array<CharacterId, 5> rivals;
    for (std::size_t i = 0; i < rivals.size(); ++i) {
        rivals[i] = f.person(45 - static_cast<int>(i), Sex::Male, head);
        // Five skills let the total exceed the per-skill maximum of twenty.
        for (std::size_t s = 0; s < kSkillCount; ++s) {
            f.world.set_character_skill(
                rivals[i], static_cast<Skill>(s), pat::core::Fixed32::from_int(20 - static_cast<int>(i)));
        }
    }
    f.retire(head);
    const auto result = f.resolve(head);
    REQUIRE(result.dispute.has_value());
    const auto& claimants = result.dispute->claimants;
    REQUIRE(claimants.size() == family::kMaxDisputeClaimants);
    CHECK(claimants[0].character == rivals[0]);
    CHECK(claimants[1].character == rivals[1]);
    CHECK(claimants[2].character == rivals[2]);
    CHECK(claimants[3].character == lawful);
    CHECK(claimants[3].lawful_bonus == 10);
    for (const auto& claimant : claimants) {
        economy::Breakdown explain;
        explain_claimant_score(claimant, explain);
        CHECK(explain.is_consistent());
        CHECK(explain.total() == claimant.score * std::int64_t{pat::core::Fixed32::one_raw});
        CHECK(claimant.score == claimant.council_score + claimant.lawful_bonus + claimant.appointment_bonus);
    }
}

TEST_CASE("succession laws: dispute margin includes its boundary and designation adds claimant points") {
    Family f;
    f.rules = neutral_council_rules();
    const auto head = f.person(70);
    const auto lawful = f.person(45, Sex::Male, head);
    const auto top = f.person(40, Sex::Male, head);
    const auto boundary = f.person(35, Sex::Male, head);
    const auto outside = f.person(30, Sex::Male, head);
    f.retire(head);
    f.skill_points(top, 20);
    f.skill_points(boundary, 0);
    f.skill_points(outside, 0);
    f.rules.dispute_margin = 10;
    f.skill_points(boundary, 10);
    f.skill_points(outside, 9);
    f.designate(boundary);
    f.world.set_character_loyalty_head(lawful, pat::core::Fixed32::from_int(-100));
    const auto result = f.resolve(head);
    REQUIRE(result.dispute.has_value());
    const auto& rows = result.dispute->claimants;
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].character == boundary);
    CHECK(rows[0].appointment_bonus == 20);
    CHECK(rows[0].score == 30);
    CHECK(rows[1].character == top);
    CHECK(rows[2].character == lawful);
    CHECK(std::ranges::none_of(rows, [&](const auto& row) { return row.character == outside; }));
}

TEST_CASE("succession laws: partition ranks like majorat and queries preserve the World and RNG") {
    Family f;
    const auto head = f.person(65);
    const auto elder = f.person(35, Sex::Male, head);
    static_cast<void>(f.person(30, Sex::Male, head));
    f.retire(head);
    const auto majorat = f.resolve(head);
    f.law(SuccessionLaw::Partition);
    const auto hash = f.world.compute_hash();
    const LawSuccessionPolicy policy(f.rules);
    const SuccessionPolicy& interface = policy;
    const auto partition = interface.resolve(f.world, f.dynasty, head);
    CHECK(partition == majorat);
    CHECK(partition.winner == elder);
    CHECK(f.world.compute_hash() == hash);
    CHECK(interface.resolve(f.world, f.dynasty, head) == partition);
    CHECK(f.world.compute_hash() == hash);
    CHECK(f.world.family().land_grants.empty());
}

TEST_CASE("succession laws: a vacant house uses its last dead head or council scores without history") {
    Family f;
    const auto head = f.person(60);
    const auto son = f.person(20, Sex::Male, head);
    const auto elder = f.person(70);
    REQUIRE(f.world.set_dynasty_head(f.dynasty, head));
    f.retire(head);
    REQUIRE(f.world.set_dynasty_head(f.dynasty, {}));
    const auto anchored = f.resolve();
    CHECK(anchored.predecessor == head);
    CHECK(anchored.winner == son);
    CHECK(anchored.order.back().character == elder);

    Family headless;
    headless.rules = neutral_council_rules();
    const auto older = headless.person(40);
    const auto first_twin = headless.person(25);
    const auto second_twin = headless.person(25);
    headless.skill_points(first_twin, 10);
    headless.skill_points(second_twin, 10);
    const auto unanchored = headless.resolve();
    CHECK_FALSE(unanchored.predecessor.valid());
    CHECK(unanchored.winner == first_twin);
    CHECK(order_ids(unanchored) == std::vector<CharacterId>{first_twin, second_twin, older});
    CHECK(unanchored.order.front().reason == HeirReason::Kin);
}

TEST_CASE("succession laws: no eligible candidate and invalid query inputs give no successor") {
    Family f;
    const auto head = f.person(60);
    const auto member = f.person(30, Sex::Male, head);
    f.retire(head);
    f.status(member, family::kPersonDisowned);
    const auto result = f.resolve(head);
    CHECK(result.kind == SuccessionKind::NoCandidate);
    CHECK(result.order.empty());
    CHECK_FALSE(result.winner.valid());
    CHECK_FALSE(result.dispute.has_value());
    CHECK(resolve_successor(f.world, f.rules, DynastyId(999), head).order.empty());
    CHECK(f.resolve(CharacterId(999)).order.empty());
    CHECK(council_score(f.world, f.rules, f.dynasty, head, head).total == 0);
    World legacy(kStart, kSeed);
    CHECK(resolve_successor(legacy, f.rules, {}, {}).order.empty());
}
