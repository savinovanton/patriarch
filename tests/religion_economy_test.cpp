#include "pat/core/fixed.hpp"
#include "pat/sim/religion/economy.hpp"
#include "pat/sim/religion/rules.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

namespace {

using namespace pat::sim;
using pat::core::Fixed32;
using pat::core::StringId;
namespace rel = pat::sim::religion;
using economy::Group;
using economy::OwnerKind;

constexpr std::uint8_t kOrthodox = 1;
constexpr std::uint8_t kOldBelievers = 2;

struct Scene {
    rel::ReligionRules rules;
    World world{Date::from_ymd(1703, 5, 1), 731};
    DynastyId owner;
    ProvinceId province;

    explicit Scene(rel::ReligionRules balance = rel::ReligionRules::defaults(), bool enabled = true)
        : rules(std::move(balance)) {
        REQUIRE(world.enable_dynasty_mode());
        owner = world.create_dynasty(StringId(1));
        CharacterInit member;
        member.dynasty = owner;
        member.birth_date = Date::from_ymd(1663, 1, 1);
        REQUIRE(world.create_character(member).valid());
        province = world.create_province(StringId(2), owner, Fixed32::from_int(100));
        REQUIRE(province.valid());
        REQUIRE(world.enable_economy());
        if (enabled)
            REQUIRE(world.enable_religion(rules));
    }

    void shares(std::uint16_t old_pm, std::uint16_t other_pm = 0) {
        rel::ProvinceFaithRow row;
        row.province = province;
        row.faith = {
            kOrthodox, kOldBelievers, other_pm ? std::uint8_t{3} : rel::kEmptyFaith, rel::kEmptyFaith};
        row.share_pm = {static_cast<std::uint16_t>(1000 - old_pm - other_pm), old_pm, other_pm, 0};
        REQUIRE(world.set_province_faith(row));
    }

    void policy(rel::ChurchPolicy policy) {
        auto church = world.religion().church;
        church.policy = policy;
        REQUIRE(world.set_church_state(church));
    }

    void schism() {
        auto house = world.dynasty_faith(owner);
        house.faith = kOldBelievers;
        house.stance = rel::FaithStance::Schism;
        house.favor_x100 = 0;
        REQUIRE(world.set_dynasty_faith(house));
    }

    economy::GroupReligionEffects
    effects(Group group, economy::Breakdown* conflict = nullptr, economy::Breakdown* tax = nullptr) const {
        return rel::religion_effects(world, rules, province, group, conflict, tax);
    }
};

const economy::BreakdownNode& term(const economy::Breakdown& details, std::uint16_t code) {
    const auto index = details.find(code);
    REQUIRE(index != economy::kNoNode);
    return details.node(index);
}

}  // namespace

TEST_CASE("religion economy: REL-A6 effects follow policy and the faith of the current owner") {
    Scene s;
    s.shares(400);
    s.policy(rel::ChurchPolicy::Persecution);

    economy::Breakdown conflict, tax;
    const auto peasants = s.effects(Group::Peasants, &conflict, &tax);
    CHECK(peasants.conflict == Fixed32::from_ratio(64, 10));
    CHECK(peasants.tax_pm == 1400);
    CHECK(conflict.root().code == 21200);
    CHECK(conflict.root().unit == economy::Unit::Points);
    CHECK(conflict.total() == peasants.conflict.raw());
    CHECK(conflict.is_consistent());
    CHECK(term(conflict, 21201).value == Fixed32::from_ratio(24, 10).raw());
    CHECK(term(conflict, 21202).value == 0);
    CHECK(term(conflict, 21203).value == Fixed32::from_int(4).raw());
    CHECK(tax.root().code == 21300);
    CHECK(tax.root().unit == economy::Unit::Permille);
    CHECK(tax.total() == 1400);
    CHECK(tax.is_consistent());
    CHECK(term(tax, 21303).value == 600);
    CHECK(term(tax, 21301).value == 400);
    CHECK(term(tax, 21302).value == 400);
    CHECK(term(tax, 21302).factor_permille == 2000);
    CHECK(s.effects(Group::Townsfolk).conflict == Fixed32::from_ratio(52, 10));
    CHECK(s.effects(Group::Clergy).conflict == Fixed32::from_ratio(32, 10) - Fixed32::from_ratio(16, 10));
    CHECK(s.effects(Group::Clergy).tax_pm == 1000);
    CHECK(s.effects(Group::Nobility).tax_pm == 1000);

    s.policy(rel::ChurchPolicy::Normal);
    const auto normal = s.effects(Group::Peasants);
    CHECK(normal.conflict == Fixed32::from_ratio(24, 10) + Fixed32::from_ratio(8, 10));
    CHECK(normal.tax_pm == 1000);

    s.policy(rel::ChurchPolicy::Tolerance);
    const auto tolerated = s.effects(Group::Peasants);
    CHECK(tolerated.conflict == Fixed32::from_ratio(24, 10));
    CHECK(tolerated.tax_pm == 1000);

    s.schism();
    s.policy(rel::ChurchPolicy::Persecution);
    CHECK(s.effects(Group::Peasants).conflict == Fixed32::from_ratio(56, 10));
    REQUIRE(s.world.set_province_owner_kind(s.province, OwnerKind::Crown));
    CHECK(s.effects(Group::Peasants).conflict == peasants.conflict);
}

TEST_CASE("religion economy: empty and full communities respect the conflict floor and ceiling") {
    auto rules = rel::ReligionRules::defaults();
    rules.effects_conflict_min = -1;
    rules.effects_conflict_max = 2;
    Scene s(std::move(rules));
    s.policy(rel::ChurchPolicy::Persecution);
    REQUIRE(s.world.find_province_faith(s.province) == nullptr);
    CHECK(s.effects(Group::Peasants).conflict == Fixed32{});
    CHECK(s.effects(Group::Peasants).tax_pm == 1000);

    s.shares(1000);
    s.schism();
    economy::Breakdown conflict;
    const auto capped = s.effects(Group::Peasants, &conflict);
    CHECK(capped.conflict == Fixed32::from_int(2));
    CHECK(capped.tax_pm == 2000);
    CHECK(conflict.is_consistent());
    CHECK(term(conflict, 21204).value == Fixed32::from_int(-3).raw());

    s.policy(rel::ChurchPolicy::Tolerance);
    const auto floored = s.effects(Group::Peasants, &conflict);
    CHECK(floored.conflict == Fixed32::from_int(-1));
    CHECK(floored.tax_pm == 1000);
    CHECK(conflict.is_consistent());
    CHECK(term(conflict, 21204).value == Fixed32::from_int(4).raw());
}

TEST_CASE(
    "religion economy: province and group queries agree, and a disabled world returns neutral effects") {
    auto rules = rel::ReligionRules::defaults();
    rules.faiths.push_back({"third", 3, "orthodox", rel::FaithStatus::Persecuted, 0, {1000, 1000, 3000}});
    Scene s(std::move(rules));
    s.policy(rel::ChurchPolicy::Persecution);
    s.shares(100, 300);
    const auto source = rel::make_religion_effect_source(std::make_shared<const rel::ReligionRules>(s.rules));
    REQUIRE(source != nullptr);

    const auto before = s.world.compute_hash();
    economy::ProvinceReligionEffects province;
    economy::ReligionBreakdowns details;
    source->province_effects(s.world, s.province, province, &details);
    for (std::size_t i = 0; i < economy::kGroupCount; ++i) {
        economy::Breakdown conflict, tax;
        const auto group = s.effects(static_cast<Group>(i), &conflict, &tax);
        CHECK(province.conflict[i] == group.conflict);
        CHECK(province.tax_pm[i] == group.tax_pm);
        CHECK(details.conflict[i] == conflict);
        CHECK(details.tax[i] == tax);
    }
    const auto peasant = economy::index_of(Group::Peasants);
    CHECK(province.tax_pm[peasant] == 1700);
    CHECK(term(details.tax[peasant], 21302).factor_permille == 2750);
    CHECK(s.world.compute_hash() == before);

    Scene disabled(s.rules, false);
    source->province_effects(disabled.world, disabled.province, province, &details);
    for (std::size_t i = 0; i < economy::kGroupCount; ++i) {
        CHECK(province.conflict[i] == Fixed32{});
        CHECK(province.tax_pm[i] == 1000);
        CHECK(details.conflict[i].total() == 0);
        CHECK(details.tax[i].total() == 1000);
        CHECK(details.tax[i].is_consistent());
    }
    CHECK(disabled.effects(Group::Peasants).conflict == Fixed32{});
    CHECK(disabled.effects(Group::Peasants).tax_pm == 1000);
    CHECK(rel::religion_effects(s.world, s.rules, {}, Group::Peasants).tax_pm == 1000);
}