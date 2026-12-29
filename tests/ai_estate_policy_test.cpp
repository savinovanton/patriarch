#include "pat/sim/ai/economy_view.hpp"
#include "pat/sim/ai/view.hpp"
#include "pat/sim/economy/policy.hpp"
#include "pat/sim/economy/recruits.hpp"

#include <algorithm>
#include <variant>

#include "ai_fixture.hpp"

namespace {
using namespace pat::sim;
using pat::core::Fixed32;
constexpr DynastyId kHouse(1);
constexpr ProvinceId kProvince(1);

struct Scene : pat::test::dynasty_ai::Fixture {
    economy::EconomyRules economy = economy::EconomyRules::defaults();
    ai::GoalFacts facts;

    Scene() {
        economy.mood.inertia_permille = 1000;
        economy.unrest.inertia_permille = 1000;
        economy::bind_policy_levels(world, economy);
        prepare(kProvince);
        REQUIRE(world.enable_ai(ai::Difficulty::Realistic, 0));
        ai::Agent agent;
        agent.dynasty = kHouse;
        agent.mode = HouseAiMode::Agent;
        agent.base_tier = agent.tier = 1;
        agent.due = world.today();
        REQUIRE(world.set_ai_agent(agent));
        facts.monthly_cost = 100;
        facts.treasury = 0;
    }

    void prepare(ProvinceId province) {
        REQUIRE(world.set_group_size(province, economy::Group::Peasants, 8000));
        world.economy_columns_mut().control[province.index()] = Fixed32::from_int(100);
    }

    CommandContent content() const { return {.economy = &economy, .ai = &rules}; }

    std::vector<ai::EstateChoice> choices() const {
        const auto data = content();
        const auto hash = world.compute_hash();
        auto out = ai::AiView(world, kHouse, rules, nullptr, nullptr, &data).estate_choices(facts);
        CHECK(world.compute_hash() == hash);
        for (const auto& choice : out) {
            CHECK_FALSE(std::holds_alternative<cmd::ConscriptRecruits>(choice.order));
            CHECK(validate(world, Command{kHouse, choice.order}, data, CommandSource::Internal));
        }
        return out;
    }

    template <class Policy>
    std::vector<ai::EstateChoice> policies() const {
        auto out = choices();
        std::erase_if(out, [](const auto& choice) { return !std::holds_alternative<Policy>(choice.order); });
        return out;
    }

    void quota(std::int64_t amount,
               Date start = Date::from_ymd(1703, 1, 1),
               Date deadline = Date::from_ymd(1703, 2, 1),
               DynastyId house = kHouse,
               economy::QuotaKind kind = economy::QuotaKind::Recruits) {
        REQUIRE(world.set_quota(house, kind, amount, start, deadline));
    }
};

TEST_CASE("ai estate policy: a poor calm house raises one step through the shared forecast") {
    Scene s;
    const auto choices = s.policies<cmd::SetTaxPolicy>();
    REQUIRE(choices.size() == 1);
    const auto& choice = choices.front();
    CHECK(choice.order == CommandPayload(cmd::SetTaxPolicy{kHouse, 2}));
    CHECK(choice.goal == ai::GoalKind::GrowWealth);
    CHECK(choice.assessment.object == ai::object_key(ai::ObjKind::Dynasty, kHouse.value()));
    CHECK(choice.months == 1);
    const auto before = economy::forecast_policy(s.world, s.economy, kProvince, 1, 1);
    const auto after = economy::forecast_policy(s.world, s.economy, kProvince, 2, 1);
    CHECK(choice.monthly_gain == after.owner_tax_kop - before.owner_tax_kop);
    CHECK(choice.monthly_gain > 0);
    CHECK(s.policies<cmd::SetTaxPolicy>()[0].order == choice.order);
}

TEST_CASE("ai estate policy: reserve, unrest, zero gain and policy bounds suppress tax raises") {
    Scene s;
    SUBCASE("six months of reserve") {
        s.facts.treasury = s.facts.monthly_cost * s.rules.goals.reserve_months;
    }
    SUBCASE("no monthly costs") {
        s.facts.monthly_cost = 0;
    }
    SUBCASE("agitation is the hysteresis band") {
        s.world.economy_columns_mut().unrest[kProvince.index()] =
            Fixed32::from_int(s.economy.unrest.calm_below);
    }
    SUBCASE("upper policy bound") {
        REQUIRE(s.world.set_dynasty_tax_policy(kHouse, 3));
    }
    SUBCASE("no taxable residents") {
        REQUIRE(s.world.set_group_size(kProvince, economy::Group::Peasants, 0) == 0);
    }
    SUBCASE("a tax decree prevents any gain") {
        s.world.economy_columns_mut().tax_policy[kProvince.index()] = 0;
    }
    SUBCASE("the proposed tax would cause riots") {
        s.economy.tax.levels[2].mood_pressure[economy::index_of(economy::Group::Peasants)] =
            Fixed32::from_int(50);
    }
    CHECK(s.policies<cmd::SetTaxPolicy>().empty());
}

TEST_CASE("ai estate policy: every holding participates and decrees retain their policy") {
    Scene s;
    const auto second = s.world.create_province({}, kHouse, Fixed32::from_int(100));
    s.prepare(second);
    SUBCASE("one agitated holding vetoes the whole-house increase") {
        s.world.economy_columns_mut().unrest[second.index()] = Fixed32::from_int(30);
        CHECK(s.policies<cmd::SetTaxPolicy>().empty());
    }
    SUBCASE("decree excludes one holding from the forecast gain") {
        s.world.economy_columns_mut().tax_policy[second.index()] = 0;
        const auto choices = s.policies<cmd::SetTaxPolicy>();
        REQUIRE(choices.size() == 1);
        const auto before = economy::forecast_policy(s.world, s.economy, kProvince, 1, 1);
        const auto after = economy::forecast_policy(s.world, s.economy, kProvince, 2, 1);
        CHECK(choices[0].monthly_gain == after.owner_tax_kop - before.owner_tax_kop);
        CHECK(economy::effective_tax_level(s.world, s.economy, second) == 0);
    }
    SUBCASE("foreign unrest is irrelevant") {
        s.world.economy_columns_mut().unrest[0] = Fixed32::from_int(100);
        CHECK(s.policies<cmd::SetTaxPolicy>().size() == 1);
    }
}

TEST_CASE("ai estate policy: riot threat lowers a useful tax step for KeepOrder") {
    Scene s;
    REQUIRE(s.world.set_dynasty_tax_policy(kHouse, 3));
    s.world.economy_columns_mut().control[kProvince.index()] = Fixed32::from_int(70);
    s.facts.treasury = 1'000'000;
    const auto choices = s.policies<cmd::SetTaxPolicy>();
    REQUIRE(choices.size() == 1);
    CHECK(choices[0].order == CommandPayload(cmd::SetTaxPolicy{kHouse, 2}));
    CHECK(choices[0].goal == ai::GoalKind::KeepOrder);
    CHECK(choices[0].monthly_gain < 0);
    s.world.economy_columns_mut().tax_policy[kProvince.index()] = 3;
    CHECK(s.policies<cmd::SetTaxPolicy>().empty());
}

TEST_CASE("ai estate policy: only an active own recruit quota justifies a recruit change") {
    Scene s;
    s.facts.treasury = 1'000'000;
    SUBCASE("no quota") {}
    SUBCASE("money quota") {
        s.quota(300, s.world.today(), Date::from_ymd(1703, 2, 1), kHouse, economy::QuotaKind::Money);
    }
    SUBCASE("foreign quota") {
        s.quota(300, s.world.today(), Date::from_ymd(1703, 2, 1), DynastyId(2));
    }
    SUBCASE("future quota") {
        s.quota(300, Date::from_ymd(1703, 2, 1), Date::from_ymd(1703, 3, 1));
    }
    SUBCASE("expired quota") {
        s.quota(300, Date::from_ymd(1702, 12, 1), s.world.today());
    }
    SUBCASE("default capacity already covers quota") {
        s.quota(100);
    }
    SUBCASE("voluntary capacity already covers quota") {
        REQUIRE(s.world.set_dynasty_recruit_policy(kHouse, 0));
        s.quota(100);
    }
    SUBCASE("active deficit raises to a sufficient level") {
        s.quota(300);
        const auto quotas = economy::active_recruit_quotas(s.world);
        CHECK(quotas.at(kHouse) == 300);
        const auto choices = s.policies<cmd::SetRecruitPolicy>();
        REQUIRE(choices.size() == 1);
        CHECK(choices[0].order == CommandPayload(cmd::SetRecruitPolicy{kHouse, 2}));
        CHECK(choices[0].goal == ai::GoalKind::KeepOrder);
        return;
    }
    CHECK(s.policies<cmd::SetRecruitPolicy>().empty());
}

TEST_CASE("ai estate policy: recruit decrees, bounds, reserve and rebellion constrain recruitment") {
    Scene s;
    s.facts.treasury = 1'000'000;
    s.quota(300);
    SUBCASE("decree prevents a capacity improvement") {
        s.world.economy_columns_mut().recruit_policy[kProvince.index()] = 1;
    }
    SUBCASE("already sufficient high policy") {
        REQUIRE(s.world.set_dynasty_recruit_policy(kHouse, 2));
    }
    SUBCASE("manpower reserve already pays the quota") {
        s.world.economy_columns_mut().manpower_reserve[kHouse.index()] = 300;
    }
    SUBCASE("current riot risk") {
        s.world.economy_columns_mut().unrest[kProvince.index()] = Fixed32::from_int(50);
    }
    SUBCASE("forecast riot risk") {
        s.economy.recruit.levels[2].mood_pressure[economy::index_of(economy::Group::Peasants)] =
            Fixed32::from_int(50);
    }
    CHECK(s.policies<cmd::SetRecruitPolicy>().empty());
}

TEST_CASE("ai estate policy: an active quota covered at default restores the default choice") {
    Scene s;
    REQUIRE(s.world.set_dynasty_recruit_policy(kHouse, 2));
    s.quota(100);
    const auto choices = s.policies<cmd::SetRecruitPolicy>();
    REQUIRE(choices.size() == 1);
    CHECK(choices[0].order == CommandPayload(cmd::SetRecruitPolicy{kHouse, 1}));
}
}  // namespace
