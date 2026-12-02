#include "pat/content/relations_content.hpp"

#include "pat/data/relations_schemas.hpp"
#include "pat/sim/economy/money.hpp"

#include <algorithm>
#include <format>
#include <set>
#include <string_view>
#include <utility>

#include "typed_accessors.hpp"

namespace pat::content {

namespace {

using detail::block_of;
using detail::i32_of;
using detail::int_of;
using detail::value_of;

core::Fixed32 fixed_of(const data::TypedBlock& block, std::string_view field) {
    return *value_of<core::Fixed32>(block, field);
}

std::uint16_t resolve_trait(const data::ContentRegistry& registry,
                            const data::ContentObject& object,
                            std::string_view key,
                            data::SourcePos pos,
                            ErrorSink& errors) {
    if (const auto* trait = registry.find("trait", key))
        return static_cast<std::uint16_t>(i32_of(*trait, "slot"));
    errors.fail(object, pos, std::format("unknown relations trait '{}'", key));
    return 0;
}

void read_mediation_traits(const data::ContentRegistry& registry,
                           const data::ContentObject& object,
                           const data::TypedBlock& mediation,
                           sim::RelationMediationRules& rules,
                           ErrorSink& errors) {
    std::set<std::uint16_t> seen;
    const auto& bonuses = *value_of<data::TypedMap>(mediation, "trait_bonuses");
    for (const auto& entry : bonuses.entries) {
        const auto slot = resolve_trait(registry, object, entry.name, entry.pos, errors);
        if (slot == 0)
            continue;
        if (!seen.insert(slot).second) {
            errors.fail(
                object, entry.pos, std::format("mediation.trait_bonuses repeats trait slot {}", slot));
            continue;
        }
        rules.trait_bonuses.push_back({slot, static_cast<std::int32_t>(*entry.value.get_if<std::int64_t>())});
    }
    std::ranges::sort(rules.trait_bonuses, {}, &sim::MediationTraitBonus::slot);
}

void read_trait_pairs(const data::ContentRegistry& registry,
                      const data::ContentObject& object,
                      sim::RelationsRules& rules,
                      ErrorSink& errors) {
    std::set<std::pair<std::uint16_t, std::uint16_t>> seen;
    for (const auto& row : block_of(object.object.body, "trait_pairs")->fields) {
        const auto& fields = *row.value.get_if<data::TypedBlock>();
        const auto* a = fields.find("a");
        const auto* b = fields.find("b");
        auto a_slot = resolve_trait(registry, object, *a->get_if<std::string>(), a->pos, errors);
        auto b_slot = resolve_trait(registry, object, *b->get_if<std::string>(), b->pos, errors);
        if (a_slot == 0 || b_slot == 0)
            continue;
        auto ab = fixed_of(fields, "ab");
        auto ba = fixed_of(fields, "ba");
        const auto cap = fixed_of(fields, "cap");
        if ((ab > core::Fixed32{} || ba > core::Fixed32{}) && a_slot != b_slot)
            errors.fail(object, row.pos, "positive pressure needs a shared trait");
        if (a_slot == b_slot && ab != ba)
            errors.fail(object, row.pos, "a shared trait needs equal pressure in both directions");
        if (a_slot > b_slot) {
            std::swap(a_slot, b_slot);
            std::swap(ab, ba);
        }
        if (!seen.emplace(a_slot, b_slot).second) {
            errors.fail(object, row.pos, "duplicate trait pair");
            continue;
        }
        rules.trait_pairs.push_back({a_slot, b_slot, ab, ba, cap});
    }
    std::ranges::sort(
        rules.trait_pairs, {}, [](const sim::RelationTraitPair& row) { return std::pair{row.a, row.b}; });
}

void validate_rules(const data::ContentObject& object, const sim::RelationsRules& rules, ErrorSink& errors) {
    const auto fail = [&](std::string_view field, const char* message) {
        errors.fail(object, detail::path_position(object, field), message);
    };
    if (rules.enter[1] >= rules.enter[0])
        fail("thresholds.rivalry", "rivalry threshold must be lower than cooling threshold");
    if (rules.enter[2] >= rules.enter[1])
        fail("thresholds.feud", "feud threshold must be lower than rivalry threshold");
    if (rules.enter[0] + rules.hysteresis > core::Fixed32{})
        fail("hysteresis", "cooling exit threshold must not exceed zero");
    if (rules.mediation.mediate_min > rules.mediation.mediate_max)
        fail("mediation.mediate_min", "minimum mediation delta must not exceed maximum");
    if (rules.mediation.cost_kop > sim::economy::kMaxPostingKop)
        fail("mediation.cost_kop", "mediation cost exceeds the maximum money posting");
    if (rules.mediation.reconcile_cost_kop > sim::economy::kMaxPostingKop)
        fail("mediation.reconcile_cost_kop", "reconciliation cost exceeds the maximum money posting");
    if (rules.gift.min_kop > sim::economy::kMaxPostingKop)
        fail("gift.min_kop", "minimum gift exceeds the maximum money posting");
}

}  // namespace

RelationsRulesResult build_relations_rules(const data::ContentRegistry& registry) {
    ErrorSink errors(registry);
    const auto* object = errors.single_object(data::kRelationsRulesKind);
    if (object == nullptr)
        return RelationsRulesResult::err(errors.take());
    if (object->object.id != "main")
        errors.fail(*object, object->object.pos, "relations_rules must have the name 'main'");

    const auto& root = object->object.body;
    const auto& thresholds = *block_of(root, "thresholds");
    const auto& unity_per_month = *block_of(root, "unity_per_month");
    const auto& cooperation = *block_of(root, "cooperation");
    const auto& council = *block_of(root, "council");
    const auto& mediation = *block_of(root, "mediation");
    const auto& gift = *block_of(root, "gift");
    const auto& causes = *block_of(root, "causes");

    sim::RelationsRules rules;
    rules.enter = {
        fixed_of(thresholds, "cooling"), fixed_of(thresholds, "rivalry"), fixed_of(thresholds, "feud")};
    rules.hysteresis = fixed_of(root, "hysteresis");
    rules.unity_per_month = {
        .cooling = fixed_of(unity_per_month, "cooling"),
        .rivalry = fixed_of(unity_per_month, "rivalry"),
        .feud = fixed_of(unity_per_month, "feud"),
        .feud_mutual = fixed_of(unity_per_month, "feud_mutual"),
        .cap = fixed_of(unity_per_month, "cap"),
    };
    rules.rivalry_permille = i32_of(cooperation, "rivalry_permille");
    rules.council = {
        .rival_penalty = i32_of(council, "rival_penalty"),
        .rival_cap = i32_of(council, "rival_cap"),
        .enemy_penalty = i32_of(council, "enemy_penalty"),
        .enemy_cap = i32_of(council, "enemy_cap"),
    };
    rules.mediation = {
        .base = i32_of(mediation, "base"),
        .mediate_min = i32_of(mediation, "mediate_min"),
        .mediate_max = i32_of(mediation, "mediate_max"),
        .fresh_days = i32_of(mediation, "fresh_days"),
        .fresh_penalty = i32_of(mediation, "fresh_penalty"),
        .depth_penalty = i32_of(mediation, "depth_penalty"),
        .cooldown_days = i32_of(mediation, "cooldown_days"),
        .reconcile_cooldown_days = i32_of(mediation, "reconcile_cooldown_days"),
        .cost_kop = int_of(mediation, "cost_kop"),
        .reconcile_cost_kop = int_of(mediation, "reconcile_cost_kop"),
        .reconcile_floor = i32_of(mediation, "reconcile_floor"),
        .head_party_power_permille = i32_of(mediation, "head_party_power_permille"),
        .head_party_cost_permille = i32_of(mediation, "head_party_cost_permille"),
        .trait_bonuses = {},
    };
    rules.truce_months = i32_of(root, "truce_months");
    rules.reconcile_unity = i32_of(root, "reconcile_unity");
    rules.gift = {
        .min_kop = int_of(gift, "min_kop"),
        .points_per_1000_kop = i32_of(gift, "points_per_1000_kop"),
        .max_per_gift = i32_of(gift, "max_per_gift"),
        .reason_cap = i32_of(gift, "reason_cap"),
    };
    rules.causes = {
        .heir_passed_over = i32_of(causes, "heir_passed_over"),
        .heir_passed_over_cap = i32_of(causes, "heir_passed_over_cap"),
        .heir_rivalry_close = i32_of(causes, "heir_rivalry_close"),
        .heir_rivalry_close_cap = i32_of(causes, "heir_rivalry_close_cap"),
        .heir_rivalry_dispute = i32_of(causes, "heir_rivalry_dispute"),
        .heir_rivalry_dispute_cap = i32_of(causes, "heir_rivalry_dispute_cap"),
        .office_passed_over = i32_of(causes, "office_passed_over"),
        .office_passed_over_head = i32_of(causes, "office_passed_over_head"),
        .office_passed_over_cap = i32_of(causes, "office_passed_over_cap"),
        .favouritism_head = i32_of(causes, "favouritism_head"),
        .favouritism_member = i32_of(causes, "favouritism_member"),
        .favouritism_head_cap = i32_of(causes, "favouritism_head_cap"),
        .favouritism_member_cap = i32_of(causes, "favouritism_member_cap"),
        .favouritism_max_members = i32_of(causes, "favouritism_max_members"),
        .favouritism_full_gift_kop = int_of(causes, "favouritism_full_gift_kop"),
        .favouritism_small_gift_permille = i32_of(causes, "favouritism_small_gift_permille"),
        .unwanted_match_per_sign = i32_of(causes, "unwanted_match_per_sign"),
        .unwanted_match_cap = i32_of(causes, "unwanted_match_cap"),
        .defied_head = i32_of(causes, "defied_head"),
        .defied_head_cap = i32_of(causes, "defied_head_cap"),
        .shamed_house_head = i32_of(causes, "shamed_house_head"),
        .shamed_house_member = i32_of(causes, "shamed_house_member"),
        .shamed_house_cap = i32_of(causes, "shamed_house_cap"),
        .shamed_house_max_members = i32_of(causes, "shamed_house_max_members"),
        .compensated_head = i32_of(causes, "compensated_head"),
        .compensated_enemy = i32_of(causes, "compensated_enemy"),
        .compensated_cap = i32_of(causes, "compensated_cap"),
        .event_grievance_cap = i32_of(causes, "event_grievance_cap"),
        .event_amends_cap = i32_of(causes, "event_amends_cap"),
    };
    rules.kindred_enabled = *value_of<bool>(root, "kindred_enabled");
    read_mediation_traits(registry, *object, mediation, rules.mediation, errors);
    read_trait_pairs(registry, *object, rules, errors);
    validate_rules(*object, rules, errors);
    if (!errors.empty())
        return RelationsRulesResult::err(errors.take());
    return RelationsRulesResult::ok(std::move(rules));
}

}  // namespace pat::content
