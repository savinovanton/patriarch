#include "pat/content/religion_content.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/sim/conception.hpp"
#include "pat/sim/religion/church.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <format>
#include <string_view>
#include <utility>

namespace pat::content {
namespace {

// The setup can come from a different ContentRegistry. Resolve its symbolic keys in this world's
// registry before looking up rows, independent of raster order and of any extra custom dynasty.
template <class Id>
Id world_id(const data::ContentRegistry& registry,
            std::string_view kind,
            std::string_view key,
            const std::vector<core::StringId>& names) {
    const auto* definition = registry.find(kind, key);
    if (definition == nullptr)
        return {};
    const auto found = std::ranges::find(names, definition->id);
    if (found == names.end())
        return {};
    return Id(static_cast<std::uint32_t>(found - names.begin()));
}

template <class KeyMap>
typename KeyMap::mapped_type scenario_id(const KeyMap& ids, std::string_view key) {
    const auto found = ids.find(key);
    return found == ids.end() ? typename KeyMap::mapped_type{} : found->second;
}

template <class ResolveDynasty, class ResolveProvince>
core::Result<void> seed_religion(sim::World& world,
                                 const ReligionContent& content,
                                 ResolveDynasty resolve_dynasty,
                                 ResolveProvince resolve_province) {
    using Result = core::Result<void>;
    if (world.religion_enabled())
        return Result::err({1, "religion already initialized"});
    // A cold scenario inherits the official faith everywhere. No Church effects or overrides.
    if (!content.setup) {
        if (!world.enable_religion(content.rules))
            return Result::err({1, "cannot initialize default religion"});
        return Result::ok();
    }

    // Only publish the new state after every reference and every World writer has succeeded.
    const auto& setup = *content.setup;
    sim::World next = world;
    if (!next.enable_religion(content.rules, setup.default_faith))
        return Result::err({1, "cannot initialize scenario religion"});

    auto church = setup.church;
    church.head_since = church.agenda_since = next.today();
    church.policy_locked_until = sim::date_plus_months(next.today(), content.rules.policy_lock_months);
    church.council_ready = sim::date_plus_months(next.today(), content.rules.council_grace_months);
    if (!next.set_church_state(church))
        return Result::err({1, "invalid initial Church state"});

    // Only explicit scenario rows have a known start date. Other houses retain the sparse
    // official-faith defaults, including houses created by the player.
    for (const auto& entry : setup.dynasties) {
        auto row = entry.row;
        row.dynasty = resolve_dynasty(entry.dynasty);
        row.since = next.today();
        if (!next.exists(row.dynasty) || next.find_dynasty_faith(row.dynasty) != nullptr ||
            !next.set_dynasty_faith(row))
            return Result::err({1, std::format("invalid initial faith for dynasty '{}'", entry.dynasty)});
    }
    std::vector<bool> assigned(next.provinces().size());
    for (const auto& entry : setup.provinces) {
        auto row = entry.row;
        row.province = resolve_province(entry.province);
        if (!next.exists(row.province) || assigned[row.province.index()] || !next.set_province_faith(row))
            return Result::err(
                {1, std::format("unknown province or invalid shares for '{}'", entry.province)});
        assigned[row.province.index()] = true;
    }
    auto meta = next.religion().meta;
    meta.ob_avg_pm = sim::religion::persecuted_share_pm(next, content.rules);
    if (!next.set_religion_meta(meta))
        return Result::err({1, "invalid initial religion metadata"});
    world = std::move(next);
    return Result::ok();
}

}  // namespace

core::Result<void>
seed_m1_religion(sim::World& world, const data::ContentRegistry& registry, const ReligionContent& content) {
    return seed_religion(
        world,
        content,
        [&](std::string_view key) {
            return world_id<sim::DynastyId>(registry, "dynasty", key, world.dynasties().name);
        },
        [&](std::string_view key) {
            return world_id<sim::ProvinceId>(registry, "province", key, world.provinces().name);
        });
}

core::Result<void> seed_m1_religion(ScenarioPeopleSetup& setup, const ReligionContent& content) {
    return seed_religion(
        setup.world,
        content,
        [&](std::string_view key) { return scenario_id(setup.dynasties, key); },
        [&](std::string_view key) { return scenario_id(setup.provinces, key); });
}

}  // namespace pat::content
