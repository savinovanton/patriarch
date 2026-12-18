#include "pat/content/religion_content.hpp"
#include "pat/data/religion_schemas.hpp"

#include <algorithm>
#include <format>
#include <set>
#include <utility>

#include "typed_accessors.hpp"

namespace pat::content {
namespace {

using namespace sim::religion;

const FaithDef* resolve_faith(const ReligionRules& rules,
                              ErrorSink& errors,
                              const data::ContentObject& object,
                              const data::TypedValue& value) {
    const auto& key = value.get_if<data::RefValue>()->id;
    const auto* faith = rules.find_faith(key);
    if (faith == nullptr)
        errors.fail(object, value.pos, std::format("unknown faith '{}' in religion rules", key));
    return faith;
}

ChurchState read_church(const data::TypedBlock& block) {
    ChurchState church;
    church.head_key = static_cast<std::uint16_t>(detail::int_of(block, "head_key"));
    church.authority_x100 = detail::i32_of(block, "authority") * 100;
    church.unity_x100 = detail::i32_of(block, "unity") * 100;
    church.dependence_x100 = detail::i32_of(block, "dependence") * 100;
    church.policy = static_cast<ChurchPolicy>(detail::int_of(block, "policy"));
    return church;
}

std::vector<ReligionHouse> read_houses(const ReligionRules& rules,
                                       const FaithDef& official,
                                       ErrorSink& errors,
                                       const data::ContentObject& object) {
    const auto& entries = *detail::list_of(object.object.body, "dynasties");
    std::set<std::string_view> seen;
    std::vector<ReligionHouse> houses;
    houses.reserve(entries.size());
    for (const auto& entry : entries) {
        const auto& block = *entry.get_if<data::TypedBlock>();
        const auto& dynasty = *block.find("dynasty");
        const auto& key = dynasty.get_if<data::RefValue>()->id;
        if (!seen.insert(key).second)
            errors.fail(object, dynasty.pos, std::format("duplicate religion dynasty '{}'", key));

        DynastyFaithRow row;
        const auto* stance = detail::value_of<data::EnumValue>(block, "stance");
        const bool schism = stance != nullptr && stance->index == 1;
        row.stance = schism ? FaithStance::Schism : FaithStance::Support;
        const auto* faith_value = block.find("faith");
        const auto* faith =
            faith_value == nullptr ? &official : resolve_faith(rules, errors, object, *faith_value);
        if (faith != nullptr) {
            row.faith = faith->id;
            const bool compatible =
                schism ? faith->status == FaithStatus::Persecuted && faith->family == official.family
                       : faith->id == official.id;
            if (!compatible)
                errors.fail(object,
                            faith_value == nullptr ? entry.pos : faith_value->pos,
                            std::format("faith '{}' is incompatible with {} stance for dynasty '{}'",
                                        faith->key,
                                        schism ? "schism" : "support",
                                        key));
        }

        const auto* favor_value = block.find("favor");
        const auto baseline = schism ? rules.favor_baseline_schism : rules.favor_baseline_support;
        const auto favor = favor_value == nullptr ? baseline : detail::i32_of(block, "favor");
        if (schism && favor > rules.favor_schism_cap)
            errors.fail(
                object,
                favor_value == nullptr ? entry.pos : favor_value->pos,
                std::format("schism favour for dynasty '{}' exceeds {}", key, rules.favor_schism_cap));
        row.favor_x100 = favor * 100;
        houses.push_back({key, row});
    }
    return houses;
}

ProvinceFaithRow read_shares(const ReligionRules& rules,
                             ErrorSink& errors,
                             const data::ContentObject& object,
                             const data::TypedValue& shares) {
    ProvinceFaithRow row;
    const auto& entries = *shares.get_if<data::TypedList>();
    if (entries.empty() || entries.size() > row.faith.size() ||
        std::cmp_greater(entries.size(), rules.limits_share_slots)) {
        errors.fail(
            object, shares.pos, std::format("province needs 1...{} faith shares", rules.limits_share_slots));
        return row;
    }

    using FaithShare = std::pair<std::uint8_t, std::uint16_t>;
    std::vector<FaithShare> slots;
    slots.reserve(entries.size());
    std::int32_t sum = 0;
    for (const auto& entry : entries) {
        const auto& block = *entry.get_if<data::TypedBlock>();
        const auto& value = *block.find("faith");
        const auto* faith = resolve_faith(rules, errors, object, value);
        const auto pm = static_cast<std::uint16_t>(detail::int_of(block, "pm"));
        sum += pm;
        if (faith == nullptr)
            continue;
        if (std::ranges::find(slots, faith->id, &FaithShare::first) != slots.end()) {
            errors.fail(object, value.pos, std::format("duplicate province faith '{}'", faith->key));
            continue;
        }
        slots.emplace_back(faith->id, pm);
    }
    if (sum != 1000)
        errors.fail(object, shares.pos, std::format("faith shares must sum to 1000, found {}", sum));

    std::ranges::sort(slots, {}, &FaithShare::first);
    constexpr std::uint8_t no_dominant = 0x0F;
    auto dominant = no_dominant;
    auto largest = rules.shares_dominance_pm;
    std::uint8_t minor = 0;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const auto [faith, pm] = slots[i];
        row.faith[i] = faith;
        row.share_pm[i] = pm;
        if (pm > largest) {
            largest = pm;
            dominant = std::min(faith, no_dominant);
        }
        if (pm < rules.shares_minority_pm)
            minor = static_cast<std::uint8_t>(minor | (1U << (i + 4)));
    }
    row.band = static_cast<std::uint8_t>(minor | dominant);
    return row;
}

std::vector<ReligionProvince>
read_provinces(const ReligionRules& rules, ErrorSink& errors, const data::ContentObject& object) {
    const auto& entries = *detail::list_of(object.object.body, "provinces");
    std::set<std::string_view> seen;
    std::vector<ReligionProvince> provinces;
    provinces.reserve(entries.size());
    for (const auto& entry : entries) {
        const auto& block = *entry.get_if<data::TypedBlock>();
        const auto& province = *block.find("province");
        const auto& key = province.get_if<data::RefValue>()->id;
        if (!seen.insert(key).second)
            errors.fail(object, province.pos, std::format("duplicate religion province '{}'", key));
        provinces.push_back({key, read_shares(rules, errors, object, *block.find("shares"))});
    }
    return provinces;
}

}  // namespace

ReligionSetupResult build_religion_setup(const data::ContentRegistry& registry, const ReligionRules& rules) {
    const auto* table = registry.table(data::kReligionSetupKind);
    if (table == nullptr || table->empty())
        return ReligionSetupResult::ok(std::nullopt);

    ErrorSink errors(registry);
    const auto& object = *errors.single_object(data::kReligionSetupKind);
    if (object.object.id != "m1")
        errors.fail(object, object.object.pos, "religion_setup must have the ID 'm1'");
    const auto official = std::ranges::find(rules.faiths, FaithStatus::Official, &FaithDef::status);
    if (official == rules.faiths.end()) {
        errors.fail(object, object.object.pos, "religion setup requires an official faith in the rules");
        return ReligionSetupResult::err(errors.take());
    }

    const auto& body = object.object.body;
    ReligionSetup setup;
    if (const auto* faith = resolve_faith(rules, errors, object, *body.find("default_faith")))
        setup.default_faith = faith->id;
    setup.church = read_church(*detail::block_of(body, "church"));
    setup.dynasties = read_houses(rules, *official, errors, object);
    setup.provinces = read_provinces(rules, errors, object);
    if (!errors.empty())
        return ReligionSetupResult::err(errors.take());
    return ReligionSetupResult::ok(std::move(setup));
}

}  // namespace pat::content
