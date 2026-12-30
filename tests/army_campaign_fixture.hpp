#pragma once

#include "pat/content/campaign.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/sim/army/tables.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <string_view>

namespace pat::test::army_opening {
using namespace pat::sim;

inline ProvinceId province(const content::PreparedCampaign& campaign, std::string_view key) {
    const auto* object = campaign.definition->registry->find("province", key);
    REQUIRE(object);
    const auto& names = campaign.world.provinces().name;
    const auto found = std::ranges::find(names, object->id);
    REQUIRE(found != names.end());
    return ProvinceId(static_cast<std::uint32_t>(found - names.begin()));
}

inline auto put_regiment(World& world, ProvinceId home) {
    const auto house = world.provinces().owner[home.index()];
    REQUIRE(house.valid());
    army::Army regiment;
    regiment.owner_kind = army::OwnerKind::Dynasty;
    regiment.owner = house;
    regiment.tag = army::ArmyTag::Regular;
    regiment.pos_kind = army::PosKind::InProvince;
    regiment.home = regiment.province = home;
    regiment.comp = {2000, 0, 0, 0};
    regiment.quality = 55;
    regiment.morale_x100 = 8000;
    regiment.supply_x100 = 10000;
    regiment.raised_on = world.today();
    return world.create_army(regiment);
}

inline void set_uprising_population(World& world, ProvinceId home) {
    CHECK(world.set_group_size(home, economy::Group::Peasants, 12000) == 12000);
    CHECK(world.set_group_size(home, economy::Group::Townsfolk, 800) == 800);
    CHECK(world.set_group_size(home, economy::Group::Cossacks, 1600) == 1600);
    world.economy_columns_mut().unrest[home.index()] = core::Fixed32::from_int(82);
}

}  // namespace pat::test::army_opening
