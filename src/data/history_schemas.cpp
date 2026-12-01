#include "pat/data/history_schemas.hpp"

#include <string>
#include <utility>
#include <vector>

namespace pat::data {

namespace {

template <std::size_t N>
std::vector<std::string> names(const std::array<std::string_view, N>& values) {
    return {values.begin(), values.end()};
}

/// `period { from = 1667.01.30 to = 1708.12.18 }`: Julian dates; `to` absent = still valid.
ObjectSchema period_schema() {
    ObjectSchema s;
    s.describe_kind("Период действия: юлианские даты начала и (необязательно) конца, включительно.");
    s.required("from", Type::date())
        .describe("Первый день, когда факт верен (юлианский календарь).")
        .optional("to", Type::date())
        .describe("Последний день; нет — действует и после даты старта.");
    return s;
}

/// Fields shared by polities, units and borders: period, sources, confidence, disputed, note.
void add_fact_fields(ObjectSchema& s) {
    s.required("period", Type::block(period_schema()))
        .describe("Период действия.")
        .required("sources", Type::list(Type::reference(std::string(kHistSourceKind))))
        .describe("Источники факта (хотя бы один; у `documented` — хотя бы один не `own`).")
        .required("confidence", Type::enumeration(names(kHistConfidence)))
        .describe("Достоверность: `documented` — по документам, `reconstructed` — восстановлено по "
                  "косвенным данным, `approximate` — приблизительно (схема).")
        .optional("disputed", Type::boolean(), TypedValue::of(false))
        .describe("Спорный факт или граница: владелец проверяет такие места (ADR-0004).")
        .optional("note", Type::string())
        .describe("Пояснение для разработчиков (не показывается игроку): что спорно, что сверить.");
}

ObjectSchema source_schema() {
    ObjectSchema s{std::string(kHistSourceKind)};
    s.intern_last().describe_kind(
        "Источник исторических данных (Geo-7, `docs/dev/history-1703.md` §2): набор данных, карта, "
        "монография, договор. Набор геоданных ссылается на запись манифеста `data-sources/"
        "geodata.manifest.json`; `own` — собственная реконструкция проекта.");
    s.required("kind", Type::enumeration(names(kHistSourceKinds)))
        .describe("Вид источника.")
        .required("title", Type::string())
        .describe("Библиографическое название как есть (не переводится).")
        .optional("edition", Type::string())
        .describe("Издание, место и год, лист или том.")
        .optional("url", Type::string())
        .describe("Где источник открыт (страница каталога, не скачанный файл).")
        .optional("manifest", Type::string())
        .describe("Id источника в манифесте геоданных (для `dataset`).")
        .optional("note", Type::string())
        .describe("Условия использования, оговорки.");
    return s;
}

ObjectSchema polity_schema() {
    ObjectSchema s{std::string(kHistPolityKind)};
    s.intern_last().describe_kind(
        "Держава или автономная земля на дату старта (Geo-7): играбельная Россия, автономии в её составе "
        "(Гетманщина, Войско Запорожское) и неигровой фон соседей (ADR-0004 §4). Названия — исторические "
        "на 1703 год.");
    s.required("name_key", Type::string())
        .describe("Ключ строки с названием.")
        .required("role", Type::enumeration(names(kHistPolityRoles)))
        .describe("`playable` — провинции игры; `autonomous` — в составе или под верховенством другой "
                  "державы; `background` — неигровой фон.")
        .optional("overlord", Type::reference(std::string(kHistPolityKind)))
        .describe("Сюзерен (для вассалов и автономий).")
        .optional("zone", Type::string())
        .describe(
            "Ключ зоны в рецепте `data/history/<год>/zones.json` (геометрия); нет — геометрии пока нет.");
    add_fact_fields(s);
    return s;
}

ObjectSchema unit_schema() {
    ObjectSchema s{std::string(kHistUnitKind)};
    s.intern_last().describe_kind(
        "Административная единица на дату старта (Geo-7, `docs/dev/history-1703.md` §3): разряд, край, "
        "уезд, полк, сотня, воеводство. Ссылается на ключи провинций карты (решение #201), не на пиксели.");
    s.required("name_key", Type::string())
        .describe("Ключ строки с названием.")
        .required("level", Type::enumeration(names(kHistUnitLevels)))
        .describe("Уровень деления.")
        .required("polity", Type::reference(std::string(kHistPolityKind)))
        .describe("Держава или автономия, к которой относится единица.")
        .optional("parent", Type::reference(std::string(kHistUnitKind)))
        .describe("Вышестоящая единица (уезд → разряд, сотня → полк).")
        .optional("seat", Type::string())
        .describe("Ключ провинции с центром единицы.")
        .optional("provinces", Type::list(Type::string()))
        .describe("Ключи провинций карты (`[a-z0-9-]`, до 32 знаков), из которых состоит единица.");
    add_fact_fields(s);
    return s;
}

ObjectSchema border_schema() {
    ObjectSchema s{std::string(kHistBorderKind)};
    s.intern_last().describe_kind(
        "Участок границы между двумя державами на дату старта (Geo-7): чем установлен, насколько "
        "точно известен и спорен ли. Геометрия — общий край их зон.");
    s.required("between", Type::list(Type::reference(std::string(kHistPolityKind))))
        .describe("Ровно две разные державы.")
        .optional("by", Type::reference(std::string(kHistSourceKind)))
        .describe("Договор или акт, установивший границу.");
    add_fact_fields(s);
    return s;
}

}  // namespace

void add_history_schemas(SchemaSet& set) {
    set.add(source_schema());
    set.add(polity_schema());
    set.add(unit_schema());
    set.add(border_schema());
}

}  // namespace pat::data
