#include "pat/content/succession_content.hpp"

#include "pat/data/succession_fields.hpp"
#include "pat/data/succession_schemas.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <limits>
#include <string>
#include <string_view>
#include <tuple>

#include "typed_accessors.hpp"

namespace pat::content {
namespace {

using detail::value_of;
using sim::family::RegencyKind;

void read_reforms(const data::ContentObject& object,
                  const data::TypedBlock& reform,
                  sim::SuccessionRules& rules,
                  ErrorSink& errors) {
    const auto& laws = *detail::list_of(reform, "reform_selectable");
    static_assert(data::kSuccessionLaws.size() == std::tuple_size_v<decltype(rules.reform_selectable)>);
    if (laws.empty()) {
        errors.fail(object, reform.find("reform_selectable")->pos, "reform_selectable must not be empty");
    }
    rules.reform_selectable.fill(false);
    for (const auto& entry : laws) {
        const auto& law = *entry.get_if<data::EnumValue>();
        if (rules.reform_selectable[law.index]) {
            errors.fail(object, entry.pos, std::format("duplicate law '{}' in reform_selectable", law.name));
        }
        rules.reform_selectable[law.index] = true;
    }
    rules.reform_money_kop = detail::int_of(reform, "reform_money_kop");
    if (rules.reform_money_kop > sim::economy::kMaxPostingKop) {
        errors.fail(object,
                    reform.find("reform_money_kop")->pos,
                    "reform_money_kop exceeds the maximum single posting");
    }
}

void read_priority(const data::ContentObject& object,
                   const data::TypedBlock& regency,
                   sim::SuccessionRules& rules,
                   ErrorSink& errors) {
    const auto& priority = *detail::list_of(regency, "regent_priority");
    auto& order = rules.regent_priority;
    if (priority.size() != order.size()) {
        errors.fail(object,
                    regency.find("regent_priority")->pos,
                    "regent_priority must include every regent kind once");
        return;
    }
    std::array<bool, std::tuple_size_v<decltype(rules.regent_priority)>> seen{};
    for (std::size_t i = 0; i < order.size(); ++i) {
        const auto& value = *priority[i].get_if<data::EnumValue>();
        if (seen[value.index]) {
            errors.fail(object, priority[i].pos, std::format("duplicate regent kind '{}'", value.name));
        }
        seen[value.index] = true;
        // The wire ids start at one, in the same order as the schema.
        order[i] = static_cast<RegencyKind>(value.index + 1);
        if (order[i] == RegencyKind::Imperial && i + 1 != order.size()) {
            errors.fail(object, priority[i].pos, "imperial must be last in regent_priority");
        }
    }
}

void read_trait_mods(const data::ContentObject& object,
                     const data::TypedBlock& regency,
                     sim::SuccessionRules& rules,
                     ErrorSink& errors) {
    const auto& map = *value_of<data::TypedMap>(regency, "trait_mods");
    // Match the fixed risk slots by key. Keep their static name views, never borrow registry strings.
    auto& traits = rules.regency_trait_risk;
    for (const auto& entry : map.entries) {
        if (std::ranges::find(traits, std::string_view(entry.name), &sim::RegentTraitRisk::trait) ==
            traits.end()) {
            errors.fail(object, entry.pos, std::format("unknown regency trait '{}'", entry.name));
        }
    }
    for (auto& modifier : traits) {
        if (const auto* field = map.find(modifier.trait)) {
            modifier.permille = static_cast<std::int32_t>(*field->get_if<std::int64_t>());
        } else {
            errors.fail(object,
                        regency.find("trait_mods")->pos,
                        std::format("missing trait_mods.{}", modifier.trait));
        }
    }
}

}  // namespace

SuccessionRulesResult build_succession_rules(const data::ContentRegistry& registry) {
    ErrorSink errors(registry);
    const auto* object = errors.single_object(data::kSuccessionRulesKind);
    if (!object) {
        return SuccessionRulesResult::err(errors.take());
    }
    if (object->object.id != "main") {
        errors.fail(*object, object->object.pos, "succession_rules must have the name 'main'");
    }
    auto rules = sim::SuccessionRules::defaults();
    const auto& body = object->object.body;
    const auto& reform = *detail::block_of(body, "reform");
    const auto& inheritance = *detail::block_of(body, "inheritance");
    const auto& council = *detail::block_of(body, "council");
    const auto& dispute = *detail::block_of(body, "dispute");
    const auto& regency = *detail::block_of(body, "regency");

#define PAT_SUCCESSION_READ(group, field, lo, hi)                                                            \
    static_assert((lo) >= std::numeric_limits<decltype(rules.field)>::min() &&                               \
                  (hi) <= std::numeric_limits<decltype(rules.field)>::max());                                \
    rules.field = static_cast<decltype(rules.field)>(detail::int_of(group, #field));
    PAT_SUCCESSION_INTEGER_FIELDS(PAT_SUCCESSION_READ)
#undef PAT_SUCCESSION_READ

    read_reforms(*object, reform, rules, errors);
    rules.illegitimate_inherit = *value_of<bool>(inheritance, "illegitimate_inherit");
    rules.female_succession = static_cast<sim::FemaleSuccession>(
        value_of<data::EnumValue>(inheritance, "female_succession")->index);
    rules.unpopular_dispute_enabled = *value_of<bool>(dispute, "unpopular_dispute_enabled");
    // The family table and coming-of-age queue must agree about the day a ward comes of age.
    if (detail::int_of(inheritance, "adult_age") != sim::kComingOfAgeYears) {
        errors.fail(*object,
                    inheritance.find("adult_age")->pos,
                    std::format("adult_age must match the world's coming-of-age threshold ({})",
                                sim::kComingOfAgeYears));
    }
    rules.adult_age = sim::kComingOfAgeYears;
    read_priority(*object, regency, rules, errors);
    read_trait_mods(*object, regency, rules, errors);
    if (!errors.empty()) {
        return SuccessionRulesResult::err(errors.take());
    }
    return SuccessionRulesResult::ok(rules);
}

}  // namespace pat::content
