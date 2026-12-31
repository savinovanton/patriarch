#include "pat/sim/economy/policy.hpp"

#include "pat/sim/crisis/agenda_economy.hpp"
#include "pat/sim/economy/hooks.hpp"
#include "pat/sim/economy/mood.hpp"
#include "pat/sim/economy/tables.hpp"
#include "pat/sim/economy/taxes.hpp"
#include "pat/sim/economy/unrest.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <span>

namespace pat::sim::economy {

namespace {

std::uint8_t dynasty_level(const World& world,
                           DynastyId dynasty,
                           std::int32_t default_level,
                           std::span<const std::uint8_t> column,
                           std::uint8_t proposed = kPolicyDefault) noexcept {
    if (world.economy_present() && world.exists(dynasty)) {
        const auto level = proposed != kPolicyDefault ? proposed : column[dynasty.index()];
        if (level != kPolicyDefault) {
            return level;
        }
    }
    return static_cast<std::uint8_t>(default_level);
}

std::uint8_t resolve(const World& world,
                     ProvinceId province,
                     std::int32_t default_level,
                     std::span<const std::uint8_t> province_column,
                     std::span<const std::uint8_t> dynasty_column,
                     std::uint8_t proposed = kPolicyDefault) noexcept {
    const auto fallback = static_cast<std::uint8_t>(default_level);
    if (!world.economy_present() || !world.exists(province)) {
        return fallback;
    }
    const std::size_t p = province.index();
    if (province_column[p] != kPolicyDefault) {
        return province_column[p];
    }
    const DynastyId owner = world.provinces().owner[p];
    if (world.economy().provinces.owner_kind[p] == static_cast<std::uint8_t>(OwnerKind::Dynasty) &&
        owner.valid() && world.exists(owner)) {
        return dynasty_level(world, owner, default_level, dynasty_column, proposed);
    }
    return fallback;
}

std::uint8_t tax_level(const World& world,
                       const EconomyRules& rules,
                       ProvinceId province,
                       std::uint8_t proposed = kPolicyDefault) noexcept {
    const EconomyState& e = world.economy();
    const auto base = resolve(
        world, province, rules.tax.default_level, e.provinces.tax_policy, e.dynasties.tax_policy, proposed);
    if (!world.economy_present() || !world.exists(province) ||
        e.provinces.owner_kind[province.index()] != static_cast<std::uint8_t>(OwnerKind::Crown)) {
        return base;
    }
    const auto shift = crisis::agenda_crown_tax_shift(world);
    if (shift == 0 || rules.tax.level_count <= 0) {
        return base;
    }
    return static_cast<std::uint8_t>(std::clamp(base + shift, 0, rules.tax.level_count - 1));
}

std::uint8_t recruit_level(const World& world,
                           const EconomyRules& rules,
                           ProvinceId province,
                           std::uint8_t proposed = kPolicyDefault) noexcept {
    const EconomyState& e = world.economy();
    return resolve(world,
                   province,
                   rules.recruit.default_level,
                   e.provinces.recruit_policy,
                   e.dynasties.recruit_policy,
                   proposed);
}

}  // namespace

void bind_policy_levels(World& world, const EconomyRules& rules) noexcept {
    (void)world.set_economy_policy_levels(static_cast<std::uint8_t>(rules.tax.level_count),
                                          static_cast<std::uint8_t>(rules.recruit.level_count));
}

void inherit_province_policies(World& world, ProvinceId province) noexcept {
    if (!world.economy_present() || !world.exists(province) ||
        world.economy().provinces.owner_kind[province.index()] !=
            static_cast<std::uint8_t>(OwnerKind::Dynasty)) {
        return;
    }
    auto columns = world.economy_columns_mut();
    columns.tax_policy[province.index()] = kPolicyDefault;
    columns.recruit_policy[province.index()] = kPolicyDefault;
    world.invalidate_province_modifiers(province);
}

std::uint8_t dynasty_tax_level(const World& world, const EconomyRules& rules, DynastyId dynasty) noexcept {
    return dynasty_level(world, dynasty, rules.tax.default_level, world.economy().dynasties.tax_policy);
}

std::uint8_t
dynasty_recruit_level(const World& world, const EconomyRules& rules, DynastyId dynasty) noexcept {
    return dynasty_level(
        world, dynasty, rules.recruit.default_level, world.economy().dynasties.recruit_policy);
}

std::uint8_t
effective_tax_level(const World& world, const EconomyRules& rules, ProvinceId province) noexcept {
    return tax_level(world, rules, province);
}

std::uint8_t
effective_recruit_level(const World& world, const EconomyRules& rules, ProvinceId province) noexcept {
    return recruit_level(world, rules, province);
}

PolicyForecast forecast_policy(const World& world,
                               const EconomyRules& rules,
                               ProvinceId province,
                               std::uint8_t tax,
                               std::uint8_t recruit,
                               const ProvinceReligionEffects* faith) {
    PolicyForecast out;
    if (!world.economy_present() || !world.exists(province) || tax >= rules.tax.level_count ||
        recruit >= rules.recruit.level_count) {
        return out;
    }
    const auto p = province.index();
    const DynastyId owner = world.provinces().owner[p];
    if (world.economy().provinces.owner_kind[p] != static_cast<std::uint8_t>(OwnerKind::Dynasty) ||
        !owner.valid() || !world.exists(owner)) {
        return out;
    }

    out.tax = tax_level(world, rules, province, tax);
    out.recruit = recruit_level(world, rules, province, recruit);
    const ProvinceReligionEffects effects =
        faith != nullptr ? *faith : province_religion_effects(world, province);
    TaxInput taxes = tax_input(world, rules, province, &effects);
    taxes.tax_level = out.tax;
    out.owner_tax_kop = compute_province_income(rules, taxes, 0).owner_total();

    MoodInput mood = mood_input(world, rules, province, &effects);
    mood.tax_level = out.tax;
    mood.recruit_level = out.recruit;
    const ProvinceMood next_mood = compute_province_mood(rules, mood);
    UnrestInput unrest = unrest_input(world, province);
    for (std::size_t g = 0; g < kGroupCount; ++g) {
        unrest.mood[g] = next_mood.group[g].mood;
    }
    const UnrestResult next_unrest = compute_unrest(rules, unrest);
    out.unrest = next_unrest.unrest;
    out.target = next_unrest.target;
    out.applies = true;
    return out;
}

}  // namespace pat::sim::economy
