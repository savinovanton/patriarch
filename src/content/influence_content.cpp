#include "pat/content/influence_content.hpp"

#include "pat/data/court_schemas.hpp"
#include "pat/data/influence_schemas.hpp"

#include <array>
#include <format>
#include <string_view>

#include "typed_accessors.hpp"

namespace pat::content {

namespace {

using detail::block_of;
using detail::i32_of;

void read_offices(const data::ContentRegistry& registry,
                  const data::ContentObject& object,
                  const data::TypedBlock& income,
                  sim::InfluenceRules& rules,
                  ErrorSink& errors) {
    const auto* office_weights = detail::value_of<data::TypedMap>(income, "office");
    if (office_weights == nullptr)
        return;
    std::array<bool, sim::court::kMaxOfficeTypeSlot + 1> seen{};
    for (const auto& entry : office_weights->entries) {
        const auto* office = registry.find(data::kOfficeKind, entry.name);
        if (office == nullptr) {
            errors.fail(object, entry.pos, std::format("unknown office '{}' in income.office", entry.name));
            continue;
        }
        const auto slot = i32_of(*office, "slot");
        if (slot < 1 || slot > sim::court::kMaxOfficeTypeSlot) {
            errors.fail(
                object, entry.pos, std::format("office '{}' has an invalid slot {}", entry.name, slot));
            continue;
        }
        const auto index = static_cast<std::size_t>(slot);
        if (seen[index]) {
            errors.fail(
                object, entry.pos, std::format("income.office already defines a weight for slot {}", slot));
            continue;
        }
        seen[index] = true;
        rules.office_x100[index] = static_cast<std::int32_t>(*entry.value.get_if<std::int64_t>());
    }
}

}  // namespace

InfluenceRulesResult build_influence_rules(const data::ContentRegistry& registry) {
    ErrorSink errors(registry);
    const auto* object = errors.single_object(data::kInfluenceRulesKind);
    if (object == nullptr)
        return InfluenceRulesResult::err(errors.take());
    if (object->object.id != "main")
        errors.fail(*object, object->object.pos, "influence_rules must have the name 'main'");

    sim::InfluenceRules rules;
    const auto& root = object->object.body;
    const auto& income = *block_of(root, "income");
    const auto& cap = *block_of(root, "cap");
    const auto& mediation = *block_of(root, "mediation");
    const auto& gift = *block_of(root, "gift");
    const auto& petition = *block_of(root, "petition");
    const auto& ai = *block_of(root, "ai");
#define PAT_INFLUENCE_LOAD(group, key, name, type, def, lo, hi) rules.name = i32_of(group, #key);
    PAT_INFLUENCE_SCALARS(PAT_INFLUENCE_LOAD)
#undef PAT_INFLUENCE_LOAD
    detail::read_i32_array(errors, *object, income, "rank", rules.rank_x100, "income.rank");
    read_offices(registry, *object, income, rules, errors);
    if (errors.empty()) {
        if (auto checked = validate(rules); !checked) {
            std::string_view field = checked.error().field;
            if (field.starts_with("root."))
                field.remove_prefix(5);
            errors.fail(*object, detail::path_position(*object, field), checked.error().message);
        }
    }
    if (!errors.empty())
        return InfluenceRulesResult::err(errors.take());
    return InfluenceRulesResult::ok(rules);
}

}  // namespace pat::content
