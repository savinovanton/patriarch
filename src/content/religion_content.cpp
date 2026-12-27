#include "pat/content/religion_content.hpp"

#include "pat/data/content_schemas.hpp"
#include "pat/data/religion_schemas.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include "typed_accessors.hpp"

namespace pat::content {
namespace {

using namespace sim::religion;

/// The block at a dotted path such as `church.targets`; schema validation guarantees it exists.
const data::TypedBlock& block_at(const data::TypedBlock& body, std::string_view path) {
    const data::TypedBlock* block = &body;
    while (!path.empty()) {
        const auto dot = path.find('.');
        block = detail::block_of(*block, path.substr(0, dot));
        path = dot == std::string_view::npos ? std::string_view{} : path.substr(dot + 1);
    }
    return *block;
}

void read_balance(const data::ContentRegistry& registry,
                  const data::ContentObject& object,
                  ReligionRules& rules,
                  ErrorSink& errors) {
    if (object.object.id != "main")
        errors.fail(object, object.object.pos, "religion_balance must have the ID 'main'");

    // The required blocks and fields have already passed schema validation.
    const auto& body = object.object.body;
#define PAT_REL_READ(prefix, path, name, def, lo, hi)                                                        \
    rules.prefix##_##name = detail::i32_of(block_at(body, path), #name);
    PAT_RELIGION_BALANCE_FIELDS(PAT_REL_READ)
#undef PAT_REL_READ
    rules.policy_crisis_overrides_lock =
        *detail::value_of<bool>(block_at(body, "church.policy"), "crisis_overrides_lock");

    const auto& heads = block_at(body, "heads");
    for (std::size_t i = 0; i < kHeadNames.size(); ++i) {
        const auto& head = *detail::block_of(heads, kHeadNames[i]);
#define PAT_REL_READ(name, lo, hi) rules.heads[i].name = detail::i32_of(head, #name);
        PAT_RELIGION_HEAD_FIELDS(PAT_REL_READ)
#undef PAT_REL_READ
    }
    const auto& outcomes = block_at(body, "council.outcomes");
    for (std::size_t i = 0; i < kOutcomeNames.size(); ++i) {
        const auto& outcome = *detail::block_of(outcomes, kOutcomeNames[i]);
#define PAT_REL_READ(name, lo, hi) rules.outcomes[i].name = detail::i32_of(outcome, #name);
        PAT_RELIGION_OUTCOME_FIELDS(PAT_REL_READ)
#undef PAT_REL_READ
    }
    const auto& consent = block_at(body, "emperor_consent");
    for (std::size_t i = 0; i < kConsentNames.size(); ++i) {
        const auto& rule = *detail::block_of(consent, kConsentNames[i]);
#define PAT_REL_READ(name, lo, hi) rules.consent[i].name = detail::i32_of(rule, #name);
        PAT_RELIGION_CONSENT_FIELDS(PAT_REL_READ)
#undef PAT_REL_READ
        rules.consent[i].piety_one_sided = *detail::value_of<bool>(rule, "piety_one_sided");
    }
    const auto& costs = block_at(body, "stance.costs");
    for (std::size_t i = 0; i < kStanceCostNames.size(); ++i) {
        const auto& cost = *detail::block_of(costs, kStanceCostNames[i]);
#define PAT_REL_READ(name, lo, hi) rules.stance_costs[i].name = detail::i32_of(cost, #name);
        PAT_RELIGION_STANCE_COST_FIELDS(PAT_REL_READ)
#undef PAT_REL_READ
        // Plain identifier, so that data/balance/ loads on its own; checked against the faith registry here.
        const auto key = detail::value_of<std::string>(cost, "faith");
        const auto* faith = key != nullptr ? rules.find_faith(*key) : nullptr;
        if (faith == nullptr)
            errors.fail(
                object,
                detail::path_position(object, std::format("stance.costs.{}.faith", kStanceCostNames[i])),
                std::format("unknown faith '{}'", key != nullptr ? *key : std::string{}));
        rules.stance_costs[i].faith = faith != nullptr ? faith->id : 0;
    }
    const auto& effects = block_at(body, "effects");
    for (std::size_t i = 0; i < sim::economy::kGroupCount; ++i) {
        const auto group_name = sim::economy::kGroupNames[i];
        const auto& group = *detail::block_of(effects, group_name);
        auto& rule = rules.groups[i];
        rule.mismatch = detail::i32_of(group, "mismatch");
        rule.taxed = *detail::value_of<bool>(group, "taxed");
        detail::read_i32_array(errors,
                               object,
                               group,
                               "persecution",
                               rule.persecution,
                               std::format("effects.{}.persecution", group_name));
    }

    const auto& ai = block_at(body, "ai");
    const auto* hints = detail::value_of<data::TypedMap>(ai, "trait_hints");
    rules.trait_hints.clear();
    for (const auto& entry : hints->entries) {
        if (!registry.find("trait", entry.name))
            errors.fail(object, entry.pos, std::format("unknown religion trait '{}'", entry.name));
        const auto* value = entry.value.get_if<std::int64_t>();
        rules.trait_hints.push_back({entry.name, value != nullptr ? static_cast<std::int32_t>(*value) : 0});
    }
    std::ranges::sort(rules.trait_hints, {}, &TraitHint::trait);
}

using FaithObjects = std::vector<const data::ContentObject*>;

FaithObjects read_faiths(const data::ContentRegistry& registry, ReligionRules& rules, ErrorSink& errors) {
    FaithObjects objects;
    rules.faiths.clear();
    if (const auto* table = registry.table(data::kFaithKind)) {
        for (const auto& object : table->objects()) {
            FaithDef faith;
            faith.key = object.object.id;
            faith.id = static_cast<std::uint8_t>(detail::i32_of(object, "id"));
            faith.family = detail::text_of(object, "family");
            faith.status = static_cast<FaithStatus>(detail::enum_index_of(object, "status") + 1);
            faith.cohesion = detail::i32_of(object, "cohesion");
            detail::read_i32_array(errors, object, object.object.body, "tax_factor_pm", faith.tax_factor_pm);
            faith.mixed_marriage = *detail::value_of<bool>(object.object.body, "mixed_marriage");
            rules.faiths.push_back(std::move(faith));
            objects.push_back(&object);
        }
    }
    if (rules.faiths.empty())
        errors.fail_general("missing faiths (data/religion/faiths.pd)");
    // Canonical order by the stable ID, so declaration order does not change the rules or their hash.
    std::vector<std::size_t> order(rules.faiths.size());
    for (std::size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::ranges::stable_sort(order, {}, [&](std::size_t i) { return rules.faiths[i].id; });
    std::vector<FaithDef> sorted;
    FaithObjects sorted_objects;
    for (const auto i : order) {
        sorted.push_back(std::move(rules.faiths[i]));
        sorted_objects.push_back(objects[i]);
    }
    rules.faiths = std::move(sorted);
    return sorted_objects;
}

}  // namespace

ReligionRulesResult build_religion_rules(const data::ContentRegistry& registry) {
    ErrorSink errors(registry);
    ReligionRules rules;
    const auto faiths = read_faiths(registry, rules, errors);
    const auto* balance = errors.single_object(data::kReligionRulesKind);
    if (balance)
        read_balance(registry, *balance, rules, errors);
    if (!errors.empty())
        return ReligionRulesResult::err(errors.take());

    if (const auto checked = validate(rules); !checked) {
        auto path = std::string_view(checked.error().field);
        const auto* owner = balance;
        constexpr std::string_view faith_prefix = "faiths.";
        if (path.starts_with(faith_prefix)) {
            path.remove_prefix(faith_prefix.size());
            const auto dot = path.find('.');
            const auto* faith = rules.find_faith(path.substr(0, dot));
            owner = faiths[static_cast<std::size_t>(faith - rules.faiths.data())];
            path.remove_prefix(dot + 1);
        }
        errors.fail(*owner, detail::path_position(*owner, path), checked.error().message);
        return ReligionRulesResult::err(errors.take());
    }
    return ReligionRulesResult::ok(std::move(rules));
}

ReligionContentResult build_religion_content(const data::ContentRegistry& registry) {
    auto rules = build_religion_rules(registry);
    if (!rules)
        return ReligionContentResult::err(std::move(rules).error());

    auto setup = build_religion_setup(registry, rules.value());
    if (!setup)
        return ReligionContentResult::err(std::move(setup).error());
    const auto hash = rules.value().hash();
    return ReligionContentResult::ok({std::move(rules).value(), hash, std::move(setup).value()});
}

ReligionContentResult load_religion_content(std::span<const data::ContentSource* const> roots) {
    auto loaded = data::load_content(roots, data::content_schemas());
    if (!loaded.ok())
        return ReligionContentResult::err(std::move(loaded.errors));
    return build_religion_content(loaded.registry);
}

ReligionContentResult load_religion_content(const data::ContentSource& root) {
    const data::ContentSource* roots[] = {&root};
    return load_religion_content(roots);
}

}  // namespace pat::content
