#include "pat/data/religion_schemas.hpp"

#include <cstdint>
#include <initializer_list>
#include <limits>
#include <string>
#include <utility>

namespace pat::data {
namespace {

// Semantic ranges belong to sim::religion::validate; the schema guarantees the representation.
Type number() {
    return Type::integer(std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max());
}

ObjectSchema numbers(std::initializer_list<std::string_view> keys) {
    ObjectSchema block;
    for (const auto key : keys)
        block.required(std::string(key), number());
    return block;
}

Type numeric_block(std::initializer_list<std::string_view> keys) {
    return Type::block(numbers(keys));
}

Type church_block() {
    auto church = numbers({"inertia_pm", "crisis_phase"});
    church
        .required("targets",
                  numeric_block({"authority_base",
                                 "authority_unity_pm",
                                 "authority_dependence_pm",
                                 "unity_base",
                                 "unity_ob_k",
                                 "dependence_base",
                                 "dependence_emperor_pm",
                                 "dependence_emperor_pivot",
                                 "dependence_crisis"}))
        .describe("Цели показателей Церкви (§5.1); слагаемые формы главы — в блоке heads.");
    church.required("agenda",
                    numeric_block({"hold_bonus",
                                   "min_months",
                                   "authority_pivot",
                                   "unity_pivot",
                                   "dependence_pivot",
                                   "restore_base",
                                   "restore_authority_pm",
                                   "restore_unity_pm",
                                   "restore_dependence_pm",
                                   "resist_dependence_pm",
                                   "resist_pivot",
                                   "resist_synod",
                                   "suppress_ob_pm",
                                   "suppress_per_house",
                                   "suppress_house_cap",
                                   "suppress_authority_pm",
                                   "suppress_dependence_pm"}));
    auto policy = numbers({"lock_months",
                           "tolerance_authority_below",
                           "persecution_authority_min",
                           "persecution_dependence_min"});
    policy.required("crisis_overrides_lock", Type::boolean())
        .describe("Снимает ли кризис замок политики (по умолчанию нет).");
    church.required("policy", Type::block(std::move(policy)));
    church.required(
        "conflict",
        numeric_block({"dependence_pm", "dependence_pivot", "persecution", "ob_divisor", "veto_decay"}));
    return Type::block(std::move(church));
}

Type council_block() {
    auto council = numbers({"threshold",
                            "grace_months",
                            "duration_days",
                            "vacancy_delay_days",
                            "lapse_days",
                            "cooldown_months",
                            "lapse_cooldown_months",
                            "pressure_decay_pm",
                            "patriarch_favor_cost",
                            "support_x100_per_rub",
                            "ai_donation_rub",
                            "ai_piety_min",
                            "ai_reserve_mult"});
    council.required("pressure",
                     numeric_block({"patriarch_authority_pivot",
                                    "patriarch_unity_pm",
                                    "patriarch_unity_pivot",
                                    "patriarch_dependence_pm",
                                    "patriarch_dependence_pivot",
                                    "patriarch_agenda",
                                    "synod_dependence_pivot",
                                    "synod_authority_pm",
                                    "synod_authority_pivot",
                                    "synod_emperor_pm",
                                    "synod_emperor_pivot"}));
    ObjectSchema outcomes;
    for (const auto* outcome : {"elected", "synod_established", "veto_patriarch", "veto_synod"})
        outcomes.required(outcome, numeric_block({"authority", "unity", "dependence", "veto_heat"}));
    council.required("outcomes", Type::block(std::move(outcomes)))
        .describe("Сдвиги показателей Церкви при исходах Собора (§6.4), пункты.");
    return Type::block(std::move(council));
}

Type consent_block() {
    ObjectSchema consent;
    for (const auto* form : {"patriarch", "synod"}) {
        auto rule = numbers({"base",
                             "emperor_k",
                             "emperor_pivot",
                             "piety_k",
                             "piety_pivot",
                             "crisis",
                             "authority_k",
                             "authority_pivot",
                             "support_k",
                             "support_cap",
                             "min_pm",
                             "max_pm"});
        rule.required("piety_one_sided", Type::boolean())
            .describe("Благочестие государя учитывается только выше опорного значения.");
        consent.required(form, Type::block(std::move(rule)));
    }
    return Type::block(std::move(consent));
}

Type stance_block() {
    auto stance =
        numbers({"transition_months", "cooldown_years", "cancel_cooldown_months", "schism_start_favor"});
    ObjectSchema costs;
    for (const auto* target : {"schism", "support"}) {
        auto cost = numbers({"favor", "emperor_favor", "honor", "unity"});
        cost.required("faith", Type::identifier())
            .describe("Вера рода после перехода: идентификатор веры из data/religion/faiths.pd.");
        costs.required(target, Type::block(std::move(cost)));
    }
    stance.required("costs", Type::block(std::move(costs)))
        .describe("Цена завершённого перехода (§7.2): favor — новое значение, прочее — сдвиги.");
    return Type::block(std::move(stance));
}

Type effects_block() {
    auto effects = numbers({"conflict_min", "conflict_max"});
    for (const auto* group : {"nobility", "clergy", "townsfolk", "peasants", "cossacks", "natives"}) {
        auto rule = numbers({"mismatch"});
        rule.required("persecution", Type::list(number()))
            .describe("Вес гонимой веры по уровням политики 0, 1, 2.");
        rule.required("taxed", Type::boolean()).describe("Множитель подати по вере применяется к группе.");
        effects.required(group, Type::block(std::move(rule)));
    }
    return Type::block(std::move(effects));
}

ObjectSchema setup_schema() {
    ObjectSchema setup{std::string(kReligionSetupKind)};
    setup.intern_last().describe_kind("Начальное состояние религии в сценарии M1.");
    const auto faith_ref = Type::reference(std::string(kFaithKind));
    setup.required("default_faith", faith_ref).describe("Вера провинций без явных долей.");

    ObjectSchema church;
    church.required("head_key", Type::integer(0, std::numeric_limits<std::uint16_t>::max()));
    for (const auto* metric : {"authority", "unity", "dependence"})
        church.required(metric, Type::integer(0, 100));
    church.required("policy", Type::integer(0, 2));
    setup.required("church", Type::block(std::move(church)));

    ObjectSchema dynasty;
    dynasty.required("dynasty", Type::reference("dynasty"))
        .optional("faith", faith_ref)
        .optional("stance", Type::enumeration({"support", "schism"}))
        .optional("favor", Type::integer(0, 100));
    setup.required("dynasties", Type::list(Type::block(std::move(dynasty))));

    ObjectSchema share;
    share.required("faith", faith_ref).required("pm", Type::integer(0, 1000));
    ObjectSchema province;
    province.required("province", Type::reference("province"))
        .required("shares", Type::list(Type::block(std::move(share))));
    setup.required("provinces", Type::list(Type::block(std::move(province))));
    return setup;
}

}  // namespace

void add_religion_schemas(SchemaSet& set) {
    ObjectSchema balance{std::string(kReligionRulesKind)};
    balance.intern_last().describe_kind(
        "Правила религии и Церкви M1 (religion-model.md §17); отдельная загрузка до E31-T17. Числа "
        "предварительные.");
    balance.required("church", church_block());
    ObjectSchema heads;
    for (const auto* head : {"locum", "patriarch", "synod"})
        heads.required(head, numeric_block({"authority", "unity", "dependence", "blessing_pm"}));
    balance.required("heads", Type::block(std::move(heads)))
        .describe("Форма главы Церкви: слагаемые целей показателей и множитель благословения ‰.");
    balance.required("council", council_block());
    balance.required("emperor_consent", consent_block()).describe("Согласие государя на Собор, ‰ (§6.3).");
    balance.required("stance", stance_block());
    auto favor = numbers({"baseline_support",
                          "baseline_schism",
                          "schism_cap",
                          "inertia_pm",
                          "piety_k_pm",
                          "piety_pivot",
                          "band_low",
                          "band_high"});
    favor.required("donation", numeric_block({"min_rub", "per_rub_pm", "cap", "cooldown_days"}));
    balance.required("favor", Type::block(std::move(favor)));
    balance.required("shares",
                     numeric_block({"owner_pull_micro",
                                    "diffusion_pm",
                                    "persecution_micro",
                                    "floor_pm",
                                    "minority_pm",
                                    "dominance_pm"}));
    balance.required("effects", effects_block())
        .describe("Настроения и подать по вере для групп населения E9 (§10).");
    auto ai = numbers({"period_months",
                       "threshold",
                       "cost",
                       "grievance_pm",
                       "grievance_pivot",
                       "disgrace",
                       "estates_divisor",
                       "pressure_emperor_pm",
                       "pressure_persecution"});
    ai.required("trait_hints", Type::map(number()))
        .describe("Подсказка faith_schism по идентификаторам черт E7 (−100…100).");
    balance.required("ai", Type::block(std::move(ai)));
    balance.required("marriage", numeric_block({"mixed_penalty", "mixed_favor"}));
    balance.required("blessing", numeric_block({"soften_min"}));
    balance.required("limits", numeric_block({"faiths_max", "share_slots", "log_entries"}));
    set.add(std::move(balance));

    ObjectSchema faith{std::string(kFaithKind)};
    faith.intern_last().describe_kind(
        "Вера M1 (religion-model.md §17); идентификатор — стабильный код 1…16.");
    faith.required("id", Type::integer(1, 16));
    faith.required("family", Type::identifier())
        .describe("Семья вер: смешанные браки внутри семьи разрешены.");
    faith.required("status", Type::enumeration({"official", "tolerated", "persecuted", "forbidden"}));
    faith.required("cohesion", number()).describe("Верность общины: пункты настроения верующих.");
    faith.required("tax_factor_pm", Type::list(number()))
        .describe("Множитель подати ‰ по уровням политики 0, 1, 2.");
    faith.required("mixed_marriage", Type::boolean());
    set.add(std::move(faith));
    set.add(setup_schema());
}

}  // namespace pat::data
