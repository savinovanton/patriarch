#include "pat/data/succession_schemas.hpp"

#include "pat/data/succession_fields.hpp"

#include <string>
#include <utility>
#include <vector>

namespace pat::data {

void add_succession_schemas(SchemaSet& set) {
    ObjectSchema reform("reform");
    ObjectSchema inheritance("inheritance");
    ObjectSchema council("council");
    ObjectSchema dispute("dispute");
    ObjectSchema regency("regency");
    reform.describe_kind("Стоимость смены закона, последствия для рода и передача уделов.");
    inheritance.describe_kind("Право наследования и возраст совершеннолетия.");
    council.describe_kind("Очки претендентов на семейном совете.");
    dispute.describe_kind("Поддержка наследника, длительность и последствия спора.");
    regency.describe_kind("Назначение и смещение регента, годовой риск узурпации.");

    reform
        .required("reform_selectable",
                  Type::list(Type::enumeration(
                      std::vector<std::string>(kSuccessionLaws.begin(), kSuccessionLaws.end()))))
        .describe("Непустой список законов без повторов.");
    reform.required("reform_money_kop", Type::integer(0))
        .describe("Цена реформы в копейках. Не выше предела одной проводки.");
    inheritance.required("female_succession", Type::enumeration({"never", "if_no_adult_male", "always"}))
        .required("illegitimate_inherit", Type::boolean());
    inheritance.required("adult_age", Type::integer())
        .describe("Должен совпадать с возрастом совершеннолетия в симуляции.");
    dispute.required("unpopular_dispute_enabled", Type::boolean());
    regency
        .required("regent_priority",
                  Type::list(Type::enumeration({"mother", "guardian", "uncle", "council", "imperial"})))
        .describe("Каждый вид регента указывается один раз. Опека короны завершает список.");
    regency.required("trait_mods", Type::map(Type::integer(-1000, 1000)))
        .describe("Вклад черт ambitious и loyal в риск узурпации, промилле.");

#define PAT_SUCCESSION_FIELD(group, field, lo, hi) group.required(#field, Type::integer(lo, hi));
    PAT_SUCCESSION_INTEGER_FIELDS(PAT_SUCCESSION_FIELD)
#undef PAT_SUCCESSION_FIELD

    ObjectSchema rules{std::string(kSuccessionRulesKind)};
    rules.intern_last().describe_kind("Наследование и регентство E8. Один объект с именем `main`.");
    rules.required("reform", Type::block(std::move(reform)))
        .required("inheritance", Type::block(std::move(inheritance)))
        .required("council", Type::block(std::move(council)))
        .required("dispute", Type::block(std::move(dispute)))
        .required("regency", Type::block(std::move(regency)));
    set.add(std::move(rules));
}

}  // namespace pat::data
