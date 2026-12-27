#include "opening_economy.hpp"

#include "pat/content/economy_content.hpp"
#include "pat/sim/economy/invariants.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <utility>

#include "typed_accessors.hpp"

namespace pat::content::detail {

namespace {

using InstallationResult = core::Result<OpeningProvinces>;

InstallationResult fail(std::string message) {
    return InstallationResult::err({1, std::move(message)});
}

}  // namespace

core::Result<std::vector<ProvinceSeed>> opening_provinces(const data::ContentRegistry& registry) {
    using Result = core::Result<std::vector<ProvinceSeed>>;
    const auto* provinces = registry.table("province");
    if (provinces == nullptr) {
        return Result::err({1, "opening economy requires a province table"});
    }

    std::vector<ProvinceSeed> seeds;
    seeds.reserve(provinces->size());
    for (const auto& definition : provinces->objects()) {
        const auto& fields = definition.object.body;
        const auto* kind = value_of<data::RefValue>(fields, "kind");
        if (kind == nullptr) {
            return Result::err({1, std::format("province '{}' is missing its kind", definition.object.id)});
        }
        const auto province_kind = province_kind_from_key(kind->id);
        if (!province_kind) {
            return Result::err({1, std::format("unknown province kind '{}'", kind->id)});
        }
        const auto* owner = value_of<data::RefValue>(fields, "owner");
        seeds.push_back({definition.object.id, definition.id, *province_kind, owner ? owner->id : ""});
    }
    return Result::ok(std::move(seeds));
}

core::Result<OpeningProvinces> install_opening_provinces(sim::World& world,
                                                         const OpeningDynasties& dynasties,
                                                         std::span<const ProvinceSeed> provinces,
                                                         std::span<const HoldingDef> overrides) {
    OpeningProvinces province_ids;
    for (const ProvinceSeed& province : provinces) {
        sim::DynastyId owner;
        if (!province.owner.empty()) {
            const auto found = dynasties.find(province.owner);
            if (found != dynasties.end()) {
                owner = found->second;
            } else if (!std::ranges::binary_search(overrides, province.key, {}, &HoldingDef::province)) {
                return fail(std::format("unknown owner for province '{}'", province.key));
            }
        }
        const sim::ProvinceId id = world.create_province(province.name, owner, core::Fixed32::zero());
        if (world.economy_present()) {
            world.economy_columns_mut().kind[id.index()] = static_cast<std::uint8_t>(province.kind);
        }
        province_ids.emplace(province.key, id);
    }

    return InstallationResult::ok(std::move(province_ids));
}

core::Result<OpeningProvinces> install_opening_economy(sim::World& world,
                                                       const OpeningDynasties& dynasties,
                                                       std::span<const ProvinceSeed> provinces,
                                                       const sim::economy::EconomyRules& rules,
                                                       const M1EconomyContent& economy) {
    auto installed = install_opening_provinces(world, dynasties, provinces, economy.holdings);
    if (!installed) {
        return installed;
    }
    auto& province_ids = installed.value();
    if (!world.set_economy_policy_levels(static_cast<std::uint8_t>(rules.tax.level_count),
                                         static_cast<std::uint8_t>(rules.recruit.level_count))) {
        return fail("cannot initialize M1 policy levels");
    }
    for (const auto& [key, dynasty] : dynasties) {
        (void)key;
        if (!world.set_dynasty_tax_policy(dynasty, static_cast<std::uint8_t>(rules.tax.default_level)) ||
            !world.set_dynasty_recruit_policy(dynasty,
                                              static_cast<std::uint8_t>(rules.recruit.default_level))) {
            return fail("cannot initialize M1 dynasty policies");
        }
    }

    for (const HoldingDef& holding : economy.holdings) {
        const auto found = province_ids.find(holding.province);
        if (found == province_ids.end()) {
            return fail(std::format("unknown holding province '{}'", holding.province));
        }
        const sim::ProvinceId id = found->second;
        const std::size_t p = id.index();
        if (holding.owner_kind == sim::economy::OwnerKind::Dynasty) {
            const auto owner = dynasties.find(holding.owner);
            if (owner == dynasties.end()) {
                return fail(std::format("unknown holding owner '{}'", holding.owner));
            }
            world.set_province_owner(id, owner->second);
        } else if (!world.set_province_owner_kind(id, holding.owner_kind)) {
            return fail(std::format("cannot initialize owner of holding '{}'", holding.province));
        }
        world.set_province_development(id, holding.development);
        auto columns = world.economy_columns_mut();
        columns.kind[p] = static_cast<std::uint8_t>(holding.kind);
        columns.slots_total[p] = holding.slots_total;
        columns.trade_node[p] = holding.trade_node;
        columns.control[p] = holding.control;
        columns.corruption[p] = holding.corruption;
        columns.unrest[p] = holding.unrest;
        columns.grain_stock[p] = holding.grain_stock;
        columns.labour_base[p] = holding.population[sim::economy::index_of(sim::economy::Group::Peasants)] +
                                 holding.population[sim::economy::index_of(sim::economy::Group::Townsfolk)];
        for (std::size_t g = 0; g < sim::economy::kGroupCount; ++g) {
            world.set_group_size(id, static_cast<sim::economy::Group>(g), holding.population[g]);
            columns.mood[p * sim::economy::kGroupCount + g] = holding.mood[g];
            columns.wealth[p * sim::economy::kGroupCount + g] = holding.wealth[g];
        }
        for (std::size_t good = 0; good < sim::economy::kMaxGoods; ++good) {
            columns.capacity[p * sim::economy::kMaxGoods + good] = holding.capacity[good];
        }
        for (std::size_t slot = 0; slot < holding.buildings.size(); ++slot) {
            if (!world.set_slot_building(id, slot, holding.buildings[slot])) {
                return fail(std::format("cannot initialize building slot of holding '{}'", holding.province));
            }
        }
        world.invalidate_province_modifiers(id);
    }

    // Every owner kind starts at the loaded policy defaults. Dynasty setters above also establish
    // what newly acquired provinces will inherit, but crown, Church and free holdings have no house.
    auto policy_columns = world.economy_columns_mut();
    for (std::size_t p = 0; p < world.provinces().size(); ++p) {
        policy_columns.tax_policy[p] = static_cast<std::uint8_t>(rules.tax.default_level);
        policy_columns.recruit_policy[p] = static_cast<std::uint8_t>(rules.recruit.default_level);
    }
    world.invalidate_all_province_modifiers();

    const auto crown_dynasty = world.economy().meta.crown_dynasty;
    // In a shared account, a zero crown amount leaves the dynasty entry free to seed the balance.
    if ((!crown_dynasty.valid() || economy.crown_treasury_kop != 0) &&
        !world.set_initial_treasury(sim::economy::AccountRef::crown(), economy.crown_treasury_kop)) {
        return fail("cannot initialize M1 crown treasury");
    }
    for (const auto& [key, amount] : economy.dynasty_treasuries) {
        const auto dynasty = dynasties.find(key);
        if (dynasty == dynasties.end()) {
            return fail(std::format("cannot initialize treasury of dynasty '{}'", key));
        }
        if (dynasty->second == crown_dynasty && economy.crown_treasury_kop != 0) {
            return fail(std::format("crown treasury and dynasty '{}' seed the same account", key));
        }
        if (!world.set_initial_treasury(sim::economy::AccountRef::of(dynasty->second), amount)) {
            return fail(std::format("cannot initialize treasury of dynasty '{}'", key));
        }
    }

    auto problems = world.check_invariants();
    const auto rules_problems = sim::economy::check_rules_invariants(world, rules);
    problems.insert(problems.end(), rules_problems.begin(), rules_problems.end());
    if (!problems.empty()) {
        std::string message = "invalid M1 initial economy:";
        for (const auto& problem : problems) {
            message += '\n' + problem;
        }
        return fail(std::move(message));
    }
    return installed;
}

core::Result<std::vector<sim::ProvinceId>> opening_map_to_world(const data::ContentRegistry& registry,
                                                                std::span<const ProvinceBinding> bindings,
                                                                const OpeningProvinces& ids,
                                                                std::size_t map_provinces) {
    using Result = core::Result<std::vector<sim::ProvinceId>>;
    std::vector<sim::ProvinceId> result(map_provinces + 1);
    const auto* provinces = registry.table("province");
    for (const ProvinceBinding& binding : bindings) {
        const auto* entry = provinces ? provinces->find(binding.definition_id, registry.ids()) : nullptr;
        if (!entry || binding.map_id == 0 || binding.map_id >= result.size()) {
            return Result::err({1, std::format("invalid province binding {}", binding.map_id)});
        }
        const auto id = ids.find(entry->object.id);
        if (id == ids.end()) {
            return Result::err({1, std::format("missing world province '{}'", entry->object.id)});
        }
        result[binding.map_id] = id->second;
    }
    return Result::ok(std::move(result));
}

core::Result<std::vector<std::string>> opening_province_names(const data::ContentRegistry& registry,
                                                              std::span<const ProvinceBinding> bindings,
                                                              const loc::Localizer& localizer,
                                                              std::size_t map_provinces) {
    using Result = core::Result<std::vector<std::string>>;
    const auto* provinces = registry.table("province");
    std::vector<std::string> province_names(map_provinces + 1);
    for (const ProvinceBinding& binding : bindings) {
        const auto& definition = *provinces->find(binding.definition_id, registry.ids());
        const auto& name_key = *definition.object.body.find("name_key")->get_if<std::string>();
        auto& name = province_names[binding.map_id];
        if (!localizer.format_to(name, name_key).ok() || name.empty()) {
            return Result::err(
                {1, std::format("province name '{}' must be a nonempty text without arguments", name_key)});
        }
    }
    return Result::ok(std::move(province_names));
}

}  // namespace pat::content::detail
