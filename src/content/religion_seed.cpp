#include "pat/content/religion_content.hpp"
#include "pat/sim/conception.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <format>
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

std::uint16_t initial_persecuted_share(const sim::World& world, const sim::religion::ReligionRules& rules) {
    std::array<bool, sim::religion::kMaxFaiths + 1> persecuted{};
    for (const auto& faith : rules.faiths)
        persecuted[faith.id] = faith.status == sim::religion::FaithStatus::Persecuted;

    std::uint64_t total = 0, weighted = 0;
    for (std::size_t i = 0; i < world.provinces().size(); ++i) {
        const sim::ProvinceId province(static_cast<std::uint32_t>(i));
        const auto weight = world.economy_present() ? world.population_persons(province) : 1;
        const auto row = world.province_faith(province);
        total += weight;
        for (std::size_t j = 0; j < row.faith.size(); ++j) {
            if (row.faith[j] != sim::religion::kEmptyFaith && persecuted[row.faith[j]])
                weighted += weight * row.share_pm[j];
        }
    }
    return total == 0 ? 0 : static_cast<std::uint16_t>(weighted / total);
}

}  // namespace

core::Result<void>
seed_m1_religion(sim::World& world, const data::ContentRegistry& registry, const ReligionContent& content) {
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
        row.dynasty = world_id<sim::DynastyId>(registry, "dynasty", entry.dynasty, next.dynasties().name);
        row.since = next.today();
        if (!row.dynasty.valid() || next.find_dynasty_faith(row.dynasty) != nullptr ||
            !next.set_dynasty_faith(row))
            return Result::err({1, std::format("invalid initial faith for dynasty '{}'", entry.dynasty)});
    }
    std::vector<bool> assigned(next.provinces().size());
    for (const auto& entry : setup.provinces) {
        auto row = entry.row;
        row.province = world_id<sim::ProvinceId>(registry, "province", entry.province, next.provinces().name);
        if (!row.province.valid() || assigned[row.province.index()] || !next.set_province_faith(row))
            return Result::err(
                {1, std::format("unknown province or invalid shares for '{}'", entry.province)});
        assigned[row.province.index()] = true;
    }
    auto meta = next.religion().meta;
    meta.ob_avg_pm = initial_persecuted_share(next, content.rules);
    if (!next.set_religion_meta(meta))
        return Result::err({1, "invalid initial religion metadata"});
    world = std::move(next);
    return Result::ok();
}

}  // namespace pat::content
