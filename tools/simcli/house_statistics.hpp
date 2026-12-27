#pragma once

#include "pat/sim/game/query.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace pat::tools {

struct HouseYear {
    int day = 0;
    std::size_t members = 0;
    std::int32_t honor = 0;
    sim::economy::Kopecks treasury = 0;
};

/// One passive player house. The marriage receipt identifies the two original houses
/// even after a spouse moves, and remains independent of the visible chronicle limit.
struct HouseSample {
    sim::DynastyId house{};
    sim::Date start{};
    sim::family::MarriageId next_marriage = 0;
    int first_wedding = -1;
    int extinct = -1;
    std::vector<HouseYear> annual{};

    explicit HouseSample(const sim::World& world)
        : house(sim::game::player_dynasty(world)), start(world.today()),
          next_marriage(world.family().next_marriage_id) {}

    [[nodiscard]] bool observe(const sim::World& world) {
        if (!world.exists(house) || !world.economy_present() || sim::game::player_dynasty(world) != house)
            return false;
        const auto day = world.today() - start;
        if (extinct < 0 && world.dynasty_extinct(house))
            extinct = day;
        const auto end = world.family().next_marriage_id;
        if (next_marriage > end)
            return false;
        while (next_marriage < end) {
            const auto* receipt = world.find_family_marriage(next_marriage++);
            if (!receipt || receipt->wedding != world.today())
                return false;
            if (first_wedding < 0 && (receipt->groom_house == house || receipt->bride_house == house))
                first_wedding = day;
        }
        if (world.today() ==
            sim::anniversary_in_year(start, start.year() + static_cast<int>(annual.size()))) {
            annual.push_back({day,
                              world.members_of(house).size(),
                              world.dynasties().honor[house.index()],
                              world.treasury(sim::economy::AccountRef::of(house))});
        }
        return true;
    }
};

}  // namespace pat::tools
