#include "pat/sim/army/province_graph.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/religion/shares.hpp"
#include "pat/sim/religion/systems.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numeric>
#include <utility>
#include <vector>

#include "world_fixture.hpp"

using namespace pat::sim;
namespace rel = pat::sim::religion;
using pat::core::Fixed32;
using pat::core::StringId;

namespace {

constexpr std::uint8_t kOrthodox = 1;
constexpr std::uint8_t kOldBelievers = 2;
constexpr std::size_t kReligionPart = static_cast<std::size_t>(ExtPart::Religion);
static_assert(kReligionPart == 63);
constexpr Date kStart = Date::from_ymd(1702, 12, 31);

rel::ProvinceFaithRow orthodox_and_old_believers(ProvinceId province, std::uint16_t old_believer_share) {
    rel::ProvinceFaithRow row;
    row.province = province;
    row.faith = {kOrthodox, kOldBelievers, rel::kEmptyFaith, rel::kEmptyFaith};
    row.share_pm = {static_cast<std::uint16_t>(1000 - old_believer_share), old_believer_share, 0, 0};
    return row;
}

World shares_world(const rel::ReligionRules& rules, std::uint32_t count) {
    World world(kStart, 1703);
    REQUIRE(world.enable_dynasty_mode());
    const auto house = world.create_dynasty(StringId(10));
    REQUIRE(house.valid());
    CharacterInit head;
    head.dynasty = house;
    head.sex = Sex::Male;
    head.birth_date = Date::from_ymd(1670, 1, 1);
    REQUIRE(world.create_character(head).valid());
    for (std::uint32_t i = 0; i < count; ++i) {
        REQUIRE(world.create_province(StringId(100 + i), house, Fixed32::from_int(100)) == ProvinceId(i));
    }
    REQUIRE(world.enable_religion(rules));
    return world;
}

void set_policy(World& world, rel::ChurchPolicy policy) {
    auto church = world.religion().church;
    church.policy = policy;
    church.policy_locked_until = Date::from_ymd(1753, 1, 1);
    REQUIRE(world.set_church_state(church));
}

std::int64_t term_value(const economy::Breakdown& details, std::uint16_t code) {
    const auto index = details.find(code);
    REQUIRE(index != economy::kNoNode);
    return details.node(index).value;
}

}  // namespace

TEST_CASE("religion shares: REL-A8 default and original balance examples") {
    const auto row = orthodox_and_old_believers(ProvinceId(0), 400);
    auto rules = rel::ReligionRules::defaults();
    rel::ShareStepInput input;
    input.owner_faith = kOrthodox;
    input.official_faith = kOrthodox;
    input.policy = rel::ChurchPolicy::Persecution;
    input.neighbor_count = 1;
    input.neighbor_share_sum_pm[kOrthodox] = 900;
    input.neighbor_share_sum_pm[kOldBelievers] = 100;
    economy::Breakdown details;

    const auto standard = rel::step_faith_shares(row, rules, input, kOldBelievers, &details);
    CHECK(standard.share_pm == std::array<std::uint16_t, 4>{603, 397, 0, 0});
    CHECK(standard.carry == std::array<std::int16_t, 4>{500, -500, 0, 0});
    REQUIRE(details.is_consistent());
    CHECK(details.root().code == 21100);
    CHECK(details.root().unit == economy::Unit::Ppm);
    CHECK(details.total() == -3500);
    CHECK(term_value(details, 21101) == -1000);
    CHECK(term_value(details, 21102) == -1500);
    CHECK(term_value(details, 21103) == -1000);
    CHECK(rel::step_faith_shares(row, rules, input) == standard);

    input.policy = rel::ChurchPolicy::Normal;
    const auto unpersecuted = rel::step_faith_shares(row, rules, input);
    CHECK(unpersecuted.share_pm == std::array<std::uint16_t, 4>{602, 398, 0, 0});
    CHECK(unpersecuted.carry == std::array<std::int16_t, 4>{500, -500, 0, 0});

    // The issue's original arithmetic uses the earlier 2 per mille pull and 1% diffusion.
    rules.shares_owner_pull_micro = 2000;
    rules.shares_diffusion_pm = 10;
    input.policy = rel::ChurchPolicy::Persecution;
    const auto original = rel::step_faith_shares(row, rules, input, kOldBelievers, &details);
    CHECK(original.share_pm == std::array<std::uint16_t, 4>{606, 394, 0, 0});
    CHECK(original.carry == std::array<std::int16_t, 4>{});
    REQUIRE(details.is_consistent());
    CHECK(details.total() == -6000);
    CHECK(term_value(details, 21101) == -2000);
    CHECK(term_value(details, 21102) == -3000);
    CHECK(term_value(details, 21103) == -1000);
}

TEST_CASE("religion shares: daily scheduler uses the calendar slot and bound graph neighbors") {
    const auto rules = std::make_shared<const rel::ReligionRules>(rel::ReligionRules::defaults());
    auto world = shares_world(*rules, 29);
    set_policy(world, rel::ChurchPolicy::Persecution);
    REQUIRE(world.set_province_faith(orthodox_and_old_believers(ProvinceId(0), 400)));
    REQUIRE(world.set_province_faith(orthodox_and_old_believers(ProvinceId(1), 400)));
    REQUIRE(world.set_province_faith(orthodox_and_old_believers(ProvinceId(3), 200)));
    REQUIRE(world.set_province_faith(orthodox_and_old_believers(ProvinceId(28), 400)));

    auto graph = army::ProvinceGraph::build(std::vector<army::GraphNode>(4), {{0, 2, 10}, {1, 2, 10}});
    REQUIRE(graph.has_value());
    Simulation sim(std::move(world));
    install_religion_systems(sim,
                             rules,
                             std::make_shared<const army::ProvinceGraph>(std::move(graph.value())),
                             {ProvinceId(2), ProvinceId(3), ProvinceId(1), ProvinceId(0)});

    sim.tick();
    CHECK(sim.world().province_faith(ProvinceId(0)).share_pm[1] == 398);
    CHECK(sim.world().province_faith(ProvinceId(28)).share_pm[1] == 398);
    CHECK(sim.world().province_faith(ProvinceId(1)).share_pm[1] == 400);
    sim.tick();
    const auto after = sim.world().province_faith(ProvinceId(1));
    CHECK(after.share_pm[1] == 397);
    CHECK(after.carry[1] == -500);
    sim.run_days(29);  // January 31.
    CHECK(sim.world().province_faith(ProvinceId(1)) == after);
    CHECK(sim.world().rng().size() == 0);
    pat::test::require_valid(sim.world());
}

TEST_CASE("religion shares: an implicit row obeys the same custom dominance threshold as explicit rows") {
    auto rules = rel::ReligionRules::defaults();
    rules.shares_dominance_pm = 1000;
    const auto world = shares_world(rules, 1);
    const auto row = world.province_faith(ProvinceId(0));
    CHECK(row.band == 0x0f);
    CHECK(row.band == rel::faith_share_band(row, rules));
}

TEST_CASE("religion shares: neighbours can introduce a faith missing from an explicit row") {
    const auto rules = rel::ReligionRules::defaults();
    rel::ProvinceFaithRow row;
    row.faith[0] = kOldBelievers;
    row.share_pm[0] = 1000;
    rel::ShareStepInput input;
    input.owner_faith = kOldBelievers;
    input.official_faith = kOrthodox;
    input.neighbor_count = 1;
    input.neighbor_share_sum_pm[kOrthodox] = 1000;
    const auto after = rel::step_faith_shares(row, rules, input);
    CHECK(after.faith[0] == kOrthodox);
    CHECK(after.faith[1] == kOldBelievers);
    CHECK(after.share_pm == std::array<std::uint16_t, 4>{5, 995, 0, 0});
}

TEST_CASE("religion shares: largest-remainder ties use larger share and then lower faith id") {
    auto rules = rel::ReligionRules::defaults();
    auto third_faith = rules.faiths.back();
    third_faith.id = 3;
    third_faith.key = "third_faith";
    third_faith.status = rel::FaithStatus::Tolerated;
    rules.faiths.push_back(std::move(third_faith));
    rules.shares_diffusion_pm = 10;

    rel::ProvinceFaithRow row;
    row.faith = {kOrthodox, kOldBelievers, 3, rel::kEmptyFaith};
    row.share_pm = {600, 150, 250, 0};
    rel::ShareStepInput input;
    input.neighbor_count = 1;
    input.neighbor_share_sum_pm[kOrthodox] = 700;
    input.neighbor_share_sum_pm[kOldBelievers] = 100;
    input.neighbor_share_sum_pm[3] = 200;

    const auto by_share = rel::step_faith_shares(row, rules, input);
    CHECK(by_share.share_pm == std::array<std::uint16_t, 4>{601, 150, 249, 0});
    CHECK(by_share.carry == std::array<std::int16_t, 4>{0, -500, 500, 0});

    row.share_pm = {600, 200, 200, 0};
    input.neighbor_share_sum_pm[kOldBelievers] = 150;
    input.neighbor_share_sum_pm[3] = 150;
    const auto by_id = rel::step_faith_shares(row, rules, input);
    CHECK(by_id.share_pm == std::array<std::uint16_t, 4>{601, 199, 200, 0});
    CHECK(by_id.carry == std::array<std::int16_t, 4>{0, 500, -500, 0});
}

TEST_CASE("religion shares: 50 years of monthly ticks conserve shares and repeat hash 63") {
    const auto rules = std::make_shared<const rel::ReligionRules>(rel::ReligionRules::defaults());
    auto initial = shares_world(*rules, 3);
    set_policy(initial, rel::ChurchPolicy::Normal);
    const std::array<std::uint16_t, 3> starting_shares{400, 520, 21};
    for (std::uint32_t i = 0; i < starting_shares.size(); ++i) {
        REQUIRE(initial.set_province_faith(orthodox_and_old_believers(ProvinceId(i), starting_shares[i])));
    }
    const auto initial_hash = initial.compute_hash().ext[kReligionPart];

    auto run = [&] {
        Simulation sim(initial);
        install_religion_systems(sim, rules);
        for (int month = 0; month < 50 * 12; ++month) {
            const Date after_slots = Date::from_ymd(1703 + month / 12, month % 12 + 1, 3);
            sim.run_days(after_slots - sim.world().today());
            CAPTURE(month);
            for (std::uint32_t i = 0; i < starting_shares.size(); ++i) {
                CAPTURE(i);
                const auto row = sim.world().province_faith(ProvinceId(i));
                CHECK(std::accumulate(row.share_pm.begin(), row.share_pm.end(), 0) == 1000);
                CHECK(row.share_pm[1] >= 20);
                CHECK((row.share_pm[0] > 500) == (starting_shares[i] < 500));
                CHECK((row.share_pm[1] > 500) == (starting_shares[i] > 500));
            }
        }
        CHECK(sim.world().province_faith(ProvinceId(0)).share_pm[1] == 20);
        CHECK(sim.world().province_faith(ProvinceId(1)).share_pm[1] == 501);
        CHECK(sim.world().province_faith(ProvinceId(2)).share_pm[1] == 20);
        CHECK(sim.world().rng().size() == 0);
        pat::test::require_valid(sim.world());
        return sim.world().compute_hash().ext[kReligionPart];
    };

    const auto first = run();
    CHECK(first != initial_hash);
    CHECK(run() == first);
}

TEST_CASE("religion shares: drift stops at the dominance line while persecution crosses it") {
    const auto rules = rel::ReligionRules::defaults();
    auto row = orthodox_and_old_believers(ProvinceId(0), 501);
    rel::ShareStepInput input;
    input.owner_faith = kOrthodox;
    input.official_faith = kOrthodox;
    economy::Breakdown details;

    const auto normal = rel::step_faith_shares(row, rules, input, kOldBelievers, &details);
    CHECK(normal.share_pm == row.share_pm);
    REQUIRE(details.is_consistent());
    CHECK(term_value(details, 21105) == 1000);

    input.policy = rel::ChurchPolicy::Persecution;
    row = rel::step_faith_shares(normal, rules, input);
    CHECK(row.share_pm == std::array<std::uint16_t, 4>{500, 500, 0, 0});
    row = rel::step_faith_shares(row, rules, input);
    CHECK(row.share_pm[0] > 500);
}

TEST_CASE("religion shares: fractional persecution accumulates at the dominance line") {
    auto rules = rel::ReligionRules::defaults();
    rules.shares_persecution_micro = 500;
    auto row = orthodox_and_old_believers(ProvinceId(0), 501);
    rel::ShareStepInput input;
    input.owner_faith = kOrthodox;
    input.official_faith = kOrthodox;
    input.policy = rel::ChurchPolicy::Persecution;

    row = rel::step_faith_shares(row, rules, input);
    CHECK(row.share_pm[1] == 501);
    CHECK(row.carry[1] == -500);
    row = rel::step_faith_shares(row, rules, input);
    CHECK(row.share_pm[1] == 500);
    row = rel::step_faith_shares(row, rules, input);
    CHECK(row.carry[1] == -500);

    input.policy = rel::ChurchPolicy::Normal;
    const auto without_persecution = rel::step_faith_shares(row, rules, input);
    CHECK(without_persecution.share_pm[0] == 500);

    input.policy = rel::ChurchPolicy::Persecution;
    CHECK(rel::step_faith_shares(row, rules, input).share_pm[0] == 501);

    row = orthodox_and_old_believers(ProvinceId(0), 20);
    row.carry = {500, -500, 0, 0};
    CHECK(rel::step_faith_shares(row, rules, input).share_pm[1] == 20);
}

TEST_CASE("religion shares: events cross thresholds and can take communities below the floor") {
    const auto rules = rel::ReligionRules::defaults();
    auto world = shares_world(rules, 1);
    const auto province = ProvinceId(0);
    REQUIRE(world.set_province_faith(orthodox_and_old_believers(province, 101)));

    REQUIRE(rel::apply_faith_share_adjustment(world, rules, province, kOldBelievers, -1));
    CHECK(world.province_faith(province).share_pm[1] == 100);
    CHECK(world.religion().log.empty());

    REQUIRE(rel::apply_faith_share_adjustment(world, rules, province, kOldBelievers, -2));
    CHECK(world.province_faith(province).share_pm[1] == 98);
    REQUIRE(world.religion().log.size() == 1);
    const auto entry = world.religion().log.front();
    CHECK(entry.seq == 1);
    CHECK(entry.date == world.today());
    CHECK(entry.kind == rel::LogKind::ShareBand);
    CHECK(entry.subject == province.value());
    CHECK(entry.a == kOldBelievers);
    CHECK(entry.b == kOldBelievers + 256);

    REQUIRE(rel::apply_faith_share_adjustment(world, rules, province, kOldBelievers, -90));
    CHECK(world.province_faith(province).share_pm == std::array<std::uint16_t, 4>{992, 8, 0, 0});
    CHECK(world.religion().log.size() == 1);

    set_policy(world, rel::ChurchPolicy::Persecution);
    CHECK(world.advance_day().new_month);
    rel::tick_faith_shares(world, rules);
    CHECK(world.province_faith(province).share_pm == std::array<std::uint16_t, 4>{992, 8, 0, 0});
    CHECK(world.religion().log.size() == 1);
    pat::test::require_valid(world);
}

TEST_CASE("religion shares: sparse provinces activate for a different owner faith and crown pulls official") {
    const auto rules = std::make_shared<const rel::ReligionRules>(rel::ReligionRules::defaults());
    auto world = shares_world(*rules, 2);
    set_policy(world, rel::ChurchPolicy::Normal);
    REQUIRE(world.enable_economy());
    auto owner = world.dynasty_faith(DynastyId(0));
    owner.faith = kOldBelievers;
    owner.stance = rel::FaithStance::Schism;
    owner.favor_x100 = 0;
    REQUIRE(world.set_dynasty_faith(owner));

    const auto crown = ProvinceId(1);
    REQUIRE(world.set_province_owner_kind(crown, economy::OwnerKind::Crown));
    REQUIRE(world.set_province_faith(orthodox_and_old_believers(crown, 400)));
    REQUIRE(world.find_province_faith(ProvinceId(0)) == nullptr);

    Simulation sim(std::move(world));
    install_religion_systems(sim, rules);
    sim.run_days(2);
    const auto house_land = sim.world().province_faith(ProvinceId(0));
    CHECK(house_land.faith[1] == kOldBelievers);
    CHECK(house_land.share_pm == std::array<std::uint16_t, 4>{999, 1, 0, 0});
    CHECK(sim.world().province_faith(crown).share_pm == std::array<std::uint16_t, 4>{601, 399, 0, 0});
    pat::test::require_valid(sim.world());
}
