#include "pat/data/influence_schemas.hpp"

#include <cstdint>
#include <limits>
#include <string>
#include <utility>

namespace pat::data {

namespace {

Type i32() {
    return Type::integer(std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max());
}

ObjectSchema income_schema() {
    ObjectSchema schema("income");
    schema.describe_kind("Слагаемые и границы месячного дохода влияния.");
    schema.required("house", Type::hundredths()).describe("Базовый доход рода с живыми членами, очков.");
    schema.required("rank", Type::list(Type::hundredths()))
        .describe("Доход для пяти рангов чести, от захудалого до первейшего, очков.");
    schema.required("favor_permille", i32()).describe("Вес отклонения милости от 50 очков, промилле.");
    schema.required("unity_per_point", Type::hundredths())
        .describe("Доход за каждое очко отклонения единства от 50.");
    schema.required("disgrace", Type::hundredths()).describe("Штраф за одного члена рода в опале, очков.");
    schema.required("disgrace_cap", Type::hundredths()).describe("Предел штрафа за опалу, очков.");
    schema.required("arrears", Type::hundredths()).describe("Штраф за отрицательную казну, очков.");
    schema.required("monthly_min", Type::hundredths()).describe("Нижний предел месячного дохода, очков.");
    schema.required("monthly_max", Type::hundredths()).describe("Верхний предел месячного дохода, очков.");
    schema.required("office_cap", Type::hundredths()).describe("Предел дохода от держаний, очков.");
    schema.required("office", Type::map(Type::hundredths()))
        .describe("Доход за одно держание в очках по ID должности из `data/court/`; пропуск означает 0.");
    return schema;
}

ObjectSchema cap_schema() {
    ObjectSchema schema("cap");
    schema.describe_kind("Предел запаса влияния и месячное затухание сверх него.");
    schema.required("base", Type::hundredths()).describe("Базовый предел, очков.");
    schema.required("per_rank", Type::hundredths()).describe("Добавка к пределу за ранг чести, очков.");
    schema.required("per_office", Type::hundredths()).describe("Добавка к пределу за держание, очков.");
    schema.required("max", Type::hundredths()).describe("Верхняя граница предела, очков.");
    schema.required("over_cap_decay_permille", i32())
        .describe("Доля избытка, теряемая за месяц, промилле. 0 отключает затухание.");
    return schema;
}

ObjectSchema mediation_schema() {
    ObjectSchema schema("mediation");
    schema.describe_kind("Оплата посредничества влиянием.");
    schema.required("soften_per_level", Type::hundredths())
        .describe("Цена смягчения за уровень ссоры, очков.");
    schema.required("reconcile_per_level", Type::hundredths())
        .describe("Цена примирения за уровень ссоры, очков.");
    schema.required("head_party_permille", i32()).describe("Множитель цены, если глава участвует в ссоре.");
    return schema;
}

ObjectSchema gift_schema() {
    ObjectSchema schema("gift");
    schema.describe_kind("Покровительство как дар члену рода.");
    schema.required("min", Type::hundredths()).describe("Минимальная трата влияния, очков.");
    schema.required("points_per_point", i32()).describe("Прирост мнения за одно очко влияния.");
    schema.required("max_per_gift", i32()).describe("Предел прироста мнения от дара.");
    return schema;
}

ObjectSchema petition_schema() {
    ObjectSchema schema("petition");
    schema.describe_kind("Хлопоты при челобитной.");
    schema.required("points_per_utility", Type::hundredths())
        .describe("Цена одного очка полезности, в очках влияния.");
    schema.required("max_utility", i32()).describe("Предел полезности хлопот, очков.");
    return schema;
}

ObjectSchema ai_schema() {
    ObjectSchema schema("ai");
    schema.describe_kind("Параметры расходов влияния рода ИИ.");
    schema.required("reserve", Type::hundredths()).describe("Резерв влияния, очков.");
    return schema;
}

}  // namespace

void add_influence_schemas(SchemaSet& set) {
    ObjectSchema schema{std::string(kInfluenceRulesKind)};
    schema.intern_last().describe_kind("Правила запаса влияния рода. Один объект с именем `main`.");
    schema.required("start_x100", i32()).describe("Стартовый запас, в сотых очка.");
    schema.required("income", Type::block(income_schema())).describe("Расчёт месячного дохода.");
    schema.required("cap", Type::block(cap_schema())).describe("Предел запаса и затухание избытка.");
    schema.required("mediation", Type::block(mediation_schema())).describe("Цены посредничества.");
    schema.required("gift", Type::block(gift_schema())).describe("Цена покровительства.");
    schema.required("petition", Type::block(petition_schema())).describe("Хлопоты при челобитной.");
    schema.required("ai", Type::block(ai_schema())).describe("Резерв ИИ.");
    set.add(std::move(schema));
}

}  // namespace pat::data
