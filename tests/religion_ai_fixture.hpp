#pragma once

#include "pat/sim/ai/faith_view.hpp"
#include "pat/sim/ai/view.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/religion/stance.hpp"
#include "pat/sim/system.hpp"
#include "pat/sim/traits.hpp"

#include <doctest/doctest.h>

#include <array>
#include <memory>
#include <vector>

namespace pat::test::religion_ai {
using namespace sim;
namespace rel = sim::religion;
inline constexpr Date kStart = Date::from_ymd(1704, 1, 1);

struct Scene {
    World world{kStart, 7};
    rel::ReligionRules religion = rel::ReligionRules::defaults();
    ai::AiRules policies = ai::AiRules::defaults();
    CourtRules court_rules = CourtRules::defaults();
    TraitCatalog traits;
    std::array<DynastyId, 3> houses{};
    std::array<CharacterId, 3> heads{};
    std::array<ProvinceId, 3> provinces{};

    Scene() {
        REQUIRE(world.enable_dynasty_mode());
        // The documented +80 trait is a future E7 entry. Supply that contract in the fixture
        // without changing the shipped catalogue or any balance values.
        TraitDef schismatic;
        schismatic.id = 1;
        schismatic.key = "schismatic";
        schismatic.category = TraitCategory::Religious;
        schismatic.ai_hint = {{"faith_schism", 80}};
        traits.definitions.push_back(schismatic);
        for (std::size_t i = 0; i < houses.size(); ++i) {
            houses[i] = world.create_dynasty(core::StringId(static_cast<std::uint32_t>(i + 1)));
            CharacterInit init;
            init.dynasty = houses[i];
            init.birth_date = Date::from_ymd(1670, 1, 1);
            init.piety = core::Fixed32::from_int(80);
            if (i == 1)
                init.traits[0] = 1;
            heads[i] = world.create_character(init);
            REQUIRE(world.set_dynasty_head(houses[i], heads[i]));
            provinces[i] = world.create_province(
                core::StringId(static_cast<std::uint32_t>(10 + i)), houses[i], core::Fixed32::from_int(1));
            world.add_honor(houses[i], 120);
            world.set_dynasty_unity(houses[i], core::Fixed32::from_int(60));
        }
        // Keep the crown account separate: a dynasty used as the economy crown always has
        // court favour 100, while this fixture needs the documented 50/20/50 inputs.
        REQUIRE(world.enable_economy());
        for (const auto house : houses)
            REQUIRE(world.set_initial_treasury(economy::AccountRef::of(house), 1000000));
        REQUIRE(world.enable_religion(religion));
        for (std::size_t i = 0; i < houses.size(); ++i) {
            court::Favor favor;
            favor.dynasty = houses[i];
            favor.favor_x100 = i == 1 ? 2000 : 5000;
            REQUIRE(world.set_court_favor(favor));
            REQUIRE(world.court_favor_x100(houses[i]) == favor.favor_x100);
            auto position = world.dynasty_faith(houses[i]);
            position.favor_x100 = i == 1 ? 2000 : 5000;
            REQUIRE(world.set_dynasty_faith(position));
            auto shares = world.province_faith(provinces[i]);
            shares.faith = {1, 2, rel::kEmptyFaith, rel::kEmptyFaith};
            shares.share_pm = {600, 400, 0, 0};
            REQUIRE(world.set_province_faith(shares));
        }
        REQUIRE(world.set_court_disgrace(
            {heads[1], date_plus_months(kStart, 240), court::DisgraceReason::Sovereign}));
        crisis::Realm realm;
        realm.enabled = 1;
        realm.throne_house = realm.line_house = houses[0];
        realm.emperor = heads[0];
        realm.reign_start = kStart - 365;
        realm.authority_x100 = 7000;
        realm.stability_x100 = 5000;
        REQUIRE(world.set_crisis_realm(realm));
        for (auto& level : policies.difficulty)
            level.noise_pm = 0;
    }

    [[nodiscard]] CommandContent content() const {
        return {.traits = &traits, .court = &court_rules, .ai = &policies, .religion = &religion};
    }
    void manage(std::size_t index, ai::Archetype archetype = ai::Archetype::Ambitious) {
        if (!world.ai_enabled())
            REQUIRE(world.enable_ai(ai::Difficulty::Realistic, 0));
        ai::Agent agent;
        agent.dynasty = houses[index];
        agent.mode = HouseAiMode::Agent;
        agent.base_tier = agent.tier = 1;
        agent.due = world.today();
        agent.archetype = archetype;
        REQUIRE(world.set_ai_agent(agent));
    }
    void advance_to(Date date) {
        while (world.today() < date)
            (void)world.advance_day();
    }
    [[nodiscard]] std::vector<Command> autonomous() {
        core::Arena scratch;
        WorkBudget budget;
        budget.reset(100000);
        SerialExecutor executor;
        std::vector<Command> emitted;
        const auto rules = content();
        TickContext context{world.today(), {}, 0, scratch, budget, executor, emitted};
        context.content = &rules;
        rel::ai_stance(world, context, religion);
        return emitted;
    }
};
}  // namespace pat::test::religion_ai
