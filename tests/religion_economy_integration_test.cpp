#include "pat/sim/economy/forecast.hpp"
#include "pat/sim/economy/hooks.hpp"
#include "pat/sim/economy/mood.hpp"
#include "pat/sim/economy/taxes.hpp"
#include "pat/sim/religion/economy.hpp"
#include "pat/sim/religion/systems.hpp"

#include <doctest/doctest.h>

#include <cstddef>
#include <memory>

#include "economy_fixture.hpp"

namespace {

using namespace pat::sim;
using namespace pat::sim::economy;
using pat::core::Fixed32;
using pat::core::StringId;

constexpr auto kStart = Date::from_ymd(1704, 1, 31);
constexpr auto kSlot = Date::from_ymd(1704, 2, 1);
constexpr ProvinceId kProvince(0);
constexpr DynastyId kOwner(0);
constexpr std::size_t kPeasants = index_of(Group::Peasants);

struct Scene {
    EconomyRules economy = pat::test::frozen_admin_rules();
    std::shared_ptr<const religion::ReligionRules> religion_rules =
        std::make_shared<const religion::ReligionRules>(religion::ReligionRules::defaults());
    World world{kStart, 731};

    Scene() {
        // Keep the inputs of F6 and F8 stable through the previous steps of the province slot.
        economy.population.birth_ppm_year.fill(0);
        economy.population.death_ppm_year.fill(0);
        economy.population.capacity_per_development = 1000;
        economy.population.wealth_growth_ppm_per_point = 0;
        economy.consumption.wealth_inertia_permille = 0;
        economy.mood.inertia_permille = 250;

        REQUIRE(world.enable_dynasty_mode());
        REQUIRE(world.create_dynasty(StringId(1)) == kOwner);
        CharacterInit member;
        member.dynasty = kOwner;
        member.birth_date = Date::from_ymd(1663, 1, 1);
        const auto head = world.create_character(member);
        REQUIRE(head.valid());
        REQUIRE(world.set_dynasty_head(kOwner, head));
        REQUIRE(world.create_province(StringId(2), kOwner, Fixed32::from_int(100)) == kProvince);
        REQUIRE(world.enable_economy());
        REQUIRE(world.set_group_size(kProvince, Group::Peasants, 240));
        REQUIRE(world.set_group_size(kProvince, Group::Townsfolk, 120));
        auto columns = world.economy_columns_mut();
        columns.control[kProvince.index()] = Fixed32::from_int(80);
        columns.tax_policy[kProvince.index()] = static_cast<std::uint8_t>(economy.tax.default_level);

        REQUIRE(world.enable_religion(*religion_rules));
        religion::ProvinceFaithRow row;
        row.province = kProvince;
        row.faith = {1, 2, religion::kEmptyFaith, religion::kEmptyFaith};
        row.share_pm = {600, 400, 0, 0};
        REQUIRE(world.set_province_faith(row));
        auto church = world.religion().church;
        church.policy = religion::ChurchPolicy::Persecution;
        REQUIRE(world.set_church_state(church));
    }
};

Kopecks forecast_line(const TreasuryForecast& forecast, LedgerCode code) {
    const auto index = ledger_index(code);
    REQUIRE(index.has_value());
    return forecast.monthly_lines[*index];
}

}  // namespace

TEST_CASE("religion economy integration: the monthly slot matches the tax forecast and group mood") {
    const Scene scene;
    const auto account = AccountRef::of(kOwner);
    const StaticPriceSource prices(scene.economy.production);

    auto neutral = pat::test::economy_sim(scene.world, scene.economy);
    auto active = pat::test::economy_sim(scene.world, scene.economy);
    install_religion_systems(active, scene.religion_rules);
    REQUIRE(active.world().economy_hooks().religion != nullptr);
    REQUIRE(neutral.world().religion_enabled());
    REQUIRE(neutral.world().economy_hooks().religion == nullptr);

    const auto neutral_faith = province_religion_effects(neutral.world(), kProvince);
    for (std::size_t g = 0; g < kGroupCount; ++g) {
        CHECK(neutral_faith.tax_pm[g] == kPermilleOne);
        CHECK(neutral_faith.conflict[g] == Fixed32{});
    }
    const auto active_faith = province_religion_effects(active.world(), kProvince);
    REQUIRE(active_faith.tax_pm[kPeasants] == 1400);
    REQUIRE(active_faith.conflict[kPeasants] > Fixed32{});

    const auto neutral_forecast = forecast_treasury(neutral.world(), scene.economy, prices, {}, account);
    const auto active_forecast = forecast_treasury(active.world(), scene.economy, prices, {}, account);
    const auto neutral_mood =
        compute_province_mood(scene.economy, mood_input(neutral.world(), scene.economy, kProvince));
    const auto active_mood =
        compute_province_mood(scene.economy, mood_input(active.world(), scene.economy, kProvince));
    CHECK(forecast_line(active_forecast, LedgerCode::TaxPeasants) >
          forecast_line(neutral_forecast, LedgerCode::TaxPeasants));
    CHECK(active_mood.group[kPeasants].mood < neutral_mood.group[kPeasants].mood);

    const auto check_slot =
        [&](Simulation& simulation, const TreasuryForecast& forecast, const ProvinceMood& mood) {
            (void)simulation.tick();
            const auto& world = simulation.world();
            REQUIRE(world.today() == kSlot);
            REQUIRE(world.economy().provinces.last_slot_date[kProvince.index()] == kSlot);
            const auto row = world.resolve_account(account);
            REQUIRE(row.has_value());
            const auto lines = world.economy().accounts.open_lines(*row);
            for (std::size_t i = 0; i < lines.size(); ++i) {
                CAPTURE(i);
                CHECK(lines[i] == forecast.monthly_lines[i]);
            }
            CHECK(world.economy().provinces.income_last_month[kProvince.index()] == forecast.monthly_net);
            CHECK(world.treasury(account) - forecast.treasury == forecast.monthly_net);
            for (std::size_t g = 0; g < kGroupCount; ++g) {
                CAPTURE(g);
                CHECK(world.economy().groups.mood[kProvince.index() * kGroupCount + g] == mood.group[g].mood);
            }
        };
    check_slot(neutral, neutral_forecast, neutral_mood);
    check_slot(active, active_forecast, active_mood);
}

TEST_CASE(
    "religion economy integration: restore replaces a carried source with the receiving configuration") {
    const Scene scene;
    Simulation origin(scene.world);
    install_religion_systems(origin, scene.religion_rules);
    const auto carried = origin.world().economy_hooks().religion;
    REQUIRE(carried != nullptr);

    SimulationConfig config;
    config.economy_hooks.religion = religion::make_religion_effect_source(scene.religion_rules);
    REQUIRE(config.economy_hooks.religion != nullptr);
    REQUIRE(config.economy_hooks.religion != carried);
    Simulation configured(scene.world, config);
    configured.restore_state(origin.world(), {});
    REQUIRE(configured.world().economy_hooks().religion == config.economy_hooks.religion);
    const auto rebound = province_religion_effects(configured.world(), kProvince);
    CHECK(rebound.tax_pm[kPeasants] == 1400);
    CHECK(rebound.conflict[kPeasants] > Fixed32{});

    Simulation plain(scene.world);
    plain.restore_state(origin.world(), {});
    REQUIRE(plain.world().religion_enabled());
    CHECK(plain.world().economy_hooks().religion == nullptr);
    const auto none = province_religion_effects(plain.world(), kProvince);
    CHECK(none.tax_pm[kPeasants] == kPermilleOne);
    CHECK(none.conflict[kPeasants] == Fixed32{});
}
