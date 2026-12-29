#include <doctest/doctest.h>

#include <array>
#include <limits>

#include "../src/sim/army/assault_force.hpp"

using namespace pat::sim;
using namespace pat::sim::army;

TEST_CASE("army assault force: combine all troops and weight attributes by manpower once") {
    std::array<Army, 3> units{};
    for (std::size_t i = 0; i < units.size(); ++i) {
        units[i].id = static_cast<ArmyId>(i + 1);
        units[i].comp[i] = static_cast<std::uint32_t>(i + 1);
        units[i].quality = static_cast<std::uint8_t>(10 * (i + 1));
        units[i].experience = static_cast<std::uint8_t>((i + 1) * (i + 1));
        units[i].morale_x100 = static_cast<std::int32_t>(1000 * (i + 1) * (i + 1));
    }
    units[0].supply_x100 = 9999;
    units[2].supply_x100 = 1;
    units[1].commander = CharacterId(17);
    units[1].owner_kind = OwnerKind::Crown;
    units[1].tag = ArmyTag::Guard;
    units[1].province = ProvinceId(3);
    const auto original = units;
    auto expected = units[1];
    expected.comp = {1, 2, 3, 0};
    expected.quality = 23;
    expected.experience = 6;
    expected.morale_x100 = 6000;
    expected.supply_x100 = 1667;
    CHECK(assault::combine(units, 2) == expected);
    CHECK(units == original);

    // Rounding at every pairwise merge would discard the middle soldier's contribution.
    for (std::size_t i = 0; i < units.size(); ++i) {
        units[i].comp = {1, 0, 0, 0};
        units[i].quality = static_cast<std::uint8_t>(i);
    }
    CHECK(assault::combine(units, 2).quality == 1);
    CHECK(assault::combine(std::span<const Army>(units).subspan(1, 1), 2) == units[1]);
    for (auto& unit : units)
        unit.comp = {};
    CHECK(assault::combine(units, 2) == units[1]);
}

TEST_CASE("army assault force: wide combined manpower preserves representable branches") {
    constexpr auto max = std::numeric_limits<std::uint32_t>::max();
    std::array<Army, 2> units{};
    units[0].id = 1;
    units[1].id = 2;
    units[0].comp = {max - 1, 0, 0, 1};
    units[1].comp = {1, max, 0, 0};
    units[0].quality = 100;
    units[1].experience = 100;
    units[0].morale_x100 = 10000;
    units[1].supply_x100 = 10000;
    const auto combined = assault::combine(units, 1);
    CHECK(combined.comp == Composition{max, max, 0, 1});
    CHECK(combined.size() == std::uint64_t{max} * 2 + 1);
    CHECK(combined.quality == 49);
    CHECK(combined.experience == 50);
    CHECK(combined.morale_x100 == 4999);
    CHECK(combined.supply_x100 == 5000);
}

TEST_CASE("army assault force: MIL-A4 garrison is an uncommanded synthetic rebel defender") {
    Fortress fortress;
    fortress.province = ProvinceId(7);
    fortress.garrison = 400;
    const auto defender = assault::garrison(fortress);
    CHECK(defender.id == 0);
    CHECK(defender.owner_kind == OwnerKind::Rebels);
    CHECK(defender.tag == ArmyTag::Insurgents);
    CHECK(defender.pos_kind == PosKind::InProvince);
    CHECK(defender.province == fortress.province);
    CHECK(defender.comp == Composition{100, 0, 0, 300});
    CHECK(defender.quality == 20);
    CHECK(defender.experience == 5);
    CHECK(defender.morale_x100 == 7000);
    CHECK(defender.supply_x100 == 10000);
    CHECK(defender.commander == CharacterId{});
    CHECK(defender.owner == DynastyId{});
    fortress.garrison = 403;
    CHECK(assault::garrison(fortress).comp == Composition{100, 0, 0, 303});
    fortress.garrison = 3;
    CHECK(assault::garrison(fortress).comp == Composition{0, 0, 0, 3});
    fortress.garrison = 0;
    CHECK(assault::garrison(fortress).size() == 0);
}

TEST_CASE("army assault force: split branches independently with smaller-id remainder ties") {
    std::array<Army, 4> units{};
    units[0].id = 2;
    units[1].id = 5;
    units[2].id = 7;
    units[3].id = 9;
    units[0].comp = {2, 0, 0, 0};
    units[1].comp = {3, 5, 0, 0};
    units[2].comp = {0, 1, 1, 0};
    const Composition requested{2, 3, 1, 0};
    const auto losses = assault::split(units, requested);
    REQUIRE(losses.size() == units.size());
    CHECK(losses[0] == cmd::SiegeLoss{2, {1, 0, 0, 0}});
    CHECK(losses[1] == cmd::SiegeLoss{5, {1, 3, 0, 0}});
    CHECK(losses[2] == cmd::SiegeLoss{7, {0, 0, 1, 0}});
    CHECK(losses[3] == cmd::SiegeLoss{9, {}});
    Composition total{};
    for (std::size_t i = 0; i < units.size(); ++i) {
        for (std::size_t k = 0; k < kBranchCount; ++k) {
            CHECK(losses[i].loss[k] <= units[i].comp[k]);
            total[k] += losses[i].loss[k];
        }
    }
    CHECK(total == requested);
    const auto zero = assault::split(units, {});
    REQUIRE(zero.size() == units.size());
    for (std::size_t i = 0; i < units.size(); ++i)
        CHECK(zero[i] == cmd::SiegeLoss{units[i].id, {}});
    CHECK(assault::split({}, {}).empty());
}

TEST_CASE("army assault force: wide split products preserve exact totals and complete losses") {
    constexpr auto max = std::numeric_limits<std::uint32_t>::max();
    std::array<Army, 2> units{};
    units[0].id = 3;
    units[1].id = 8;
    units[0].comp = {max, 0, 0, 0};
    units[1].comp = {max, 0, 0, 0};
    const auto losses = assault::split(units, Composition{max, 0, 0, 0});
    REQUIRE(losses.size() == 2);
    CHECK(losses[0].loss[0] == std::uint64_t{max} / 2 + 1);
    CHECK(losses[1].loss[0] == max / 2);
    CHECK(std::uint64_t{losses[0].loss[0]} + losses[1].loss[0] == max);
    units[0].comp = {1, 2, 3, 4};
    units[1].comp = {4, 3, 2, 1};
    const auto complete = assault::split(units, Composition{5, 5, 5, 5});
    REQUIRE(complete.size() == 2);
    CHECK(complete[0].loss == units[0].comp);
    CHECK(complete[1].loss == units[1].comp);
}
