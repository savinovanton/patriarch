#include "pat/data/relations_schemas.hpp"

#include <string>
#include <utility>

namespace pat::data {

namespace {

Type fixed_points(int min, int max) {
    return Type::fixed32(core::Fixed64::from_int(min), core::Fixed64::from_int(max));
}

Type points() {
    return fixed_points(0, 100);
}

Type points_int() {
    return Type::integer(0, 100);
}

Type permille() {
    return Type::integer(0, 1000);
}

Type days() {
    return Type::integer(0, 36'525);
}

ObjectSchema thresholds_schema() {
    ObjectSchema schema("thresholds");
    schema.describe_kind("Пороги входа в направленные уровни вражды, в очках мнения.");
    schema.required("cooling", fixed_points(-100, -1)).describe("Вход в охлаждение.");
    schema.required("rivalry", fixed_points(-100, -1)).describe("Вход в соперничество.");
    schema.required("feud", fixed_points(-100, -1)).describe("Вход во вражду.");
    return schema;
}

ObjectSchema unity_per_month_schema() {
    ObjectSchema schema("unity_per_month");
    schema.describe_kind("Месячное давление на единство рода, в очках.");
    schema.required("cooling", points()).describe("Давление охлаждения.");
    schema.required("rivalry", points()).describe("Давление соперничества.");
    schema.required("feud", points()).describe("Давление односторонней вражды.");
    schema.required("feud_mutual", points()).describe("Давление взаимной вражды.");
    schema.required("cap", points()).describe("Предел общего давления на единство рода.");
    return schema;
}

ObjectSchema cooperation_schema() {
    ObjectSchema schema("cooperation");
    schema.describe_kind("Влияние соперничества на силу сотрудничества.");
    schema.required("rivalry_permille", permille()).describe("Сохраняемая доля силы, в промилле.");
    return schema;
}

ObjectSchema council_schema() {
    ObjectSchema schema("council");
    schema.describe_kind("Штрафы совета рода из-за ссор, в очках.");
    schema.required("rival_penalty", points_int()).describe("Штраф за соперника.");
    schema.required("rival_cap", points_int()).describe("Предел штрафов за соперников.");
    schema.required("enemy_penalty", points_int()).describe("Штраф за врага.");
    schema.required("enemy_cap", points_int()).describe("Предел штрафов за врагов.");
    return schema;
}

ObjectSchema mediation_schema() {
    ObjectSchema schema("mediation");
    schema.describe_kind("Мощность, цена и сроки посредничества главы рода.");
    schema.required("base", points_int()).describe("Основная мощность, в очках.");
    schema.required("mediate_min", points_int()).describe("Минимальный прирост мнения от смягчения.");
    schema.required("mediate_max", points_int()).describe("Максимальный прирост мнения от смягчения.");
    schema.required("fresh_days", days()).describe("Сколько дней действует штраф за недавнее обострение.");
    schema.required("fresh_penalty", points_int()).describe("Штраф за недавнее обострение, в очках.");
    schema.required("depth_penalty", points_int()).describe("Штраф за каждый уровень выше охлаждения.");
    schema.required("cooldown_days", days()).describe("Дни ожидания после смягчения.");
    schema.required("reconcile_cooldown_days", days()).describe("Дни ожидания после примирения.");
    schema.required("cost_kop", Type::integer(0)).describe("Цена смягчения за уровень, в копейках.");
    schema.required("reconcile_cost_kop", Type::integer(0))
        .describe("Цена примирения за уровень, в копейках.");
    schema.required("reconcile_floor", Type::integer(-100, 0))
        .describe("До какого мнения поднимает примирение.");
    schema.required("head_party_power_permille", permille())
        .describe("Множитель мощности, если глава участвует в ссоре.");
    schema.required("head_party_cost_permille", Type::integer(1000, 10000))
        .describe("Множитель цены, если глава участвует в ссоре.");
    schema.required("trait_bonuses", Type::map(Type::integer(-20, 20)))
        .describe("Бонусы черт главы к мощности, по ID определения trait.");
    return schema;
}

ObjectSchema gift_schema() {
    ObjectSchema schema("gift");
    schema.describe_kind("Денежный дар члену рода.");
    schema.required("min_kop", Type::integer(1)).describe("Минимальная сумма дара, в копейках.");
    schema.required("points_per_1000_kop", points_int()).describe("Прирост мнения за 1 000 копеек.");
    schema.required("max_per_gift", points_int()).describe("Предел прироста мнения от одного дара.");
    schema.required("reason_cap", points_int()).describe("Предел накопленного вклада причины «Дар».");
    return schema;
}

ObjectSchema causes_schema() {
    ObjectSchema schema("causes");
    schema.describe_kind("Магнитуды разовых причин, месячных давлений и потолков вкладов (§4.2).");
    schema.required("heir_passed_over", points_int()).describe("Обида пропущенного наследника.");
    schema.required("heir_passed_over_cap", points_int()).describe("Потолок обиды пропущенного наследника.");
    schema.required("heir_rivalry_close", points_int())
        .describe("Месячное давление близкого претендента на наследство.");
    schema.required("heir_rivalry_close_cap", points_int())
        .describe("Потолок соперничества за наследство без спора.");
    schema.required("heir_rivalry_dispute", points_int())
        .describe("Месячное давление во время спора за наследство.");
    schema.required("heir_rivalry_dispute_cap", points_int())
        .describe("Потолок соперничества во время спора.");
    schema.required("office_passed_over", points_int()).describe("Обида на получившего должность.");
    schema.required("office_passed_over_head", points_int()).describe("Обида на главу из-за должности.");
    schema.required("office_passed_over_cap", points_int()).describe("Потолок обиды из-за должности.");
    schema.required("favouritism_head", points_int()).describe("Обида на главу за предпочтение другого.");
    schema.required("favouritism_member", points_int()).describe("Обида на получившего предпочтение.");
    schema.required("favouritism_head_cap", points_int())
        .describe("Потолок обиды на главу за предпочтение другого.");
    schema.required("favouritism_member_cap", points_int())
        .describe("Потолок обиды на получившего предпочтение.");
    schema.required("favouritism_max_members", Type::integer(0, 40))
        .describe("Сколько ближайших равных могут обидеться.");
    schema.required("favouritism_full_gift_kop", Type::integer(1))
        .describe("Сумма дара, с которой применяется полный вес причины.");
    schema.required("favouritism_small_gift_permille", permille())
        .describe("Доля веса причины для дара ниже этой суммы.");
    schema.required("unwanted_match_per_sign", points_int())
        .describe("Обида на главу за каждый признак нежеланного брака.");
    schema.required("unwanted_match_cap", points_int()).describe("Потолок обиды за нежеланный брак.");
    schema.required("defied_head", points_int()).describe("Обида главы за неповиновение.");
    schema.required("defied_head_cap", points_int()).describe("Потолок обиды главы за неповиновение.");
    schema.required("shamed_house_head", points_int()).describe("Обида главы за опозоренный род.");
    schema.required("shamed_house_member", points_int())
        .describe("Обида ближайшего родственника за опозоренный род.");
    schema.required("shamed_house_cap", points_int()).describe("Потолок обиды за опозоренный род.");
    schema.required("shamed_house_max_members", Type::integer(0, 40))
        .describe("Сколько ближайших взрослых родственников могут обидеться.");
    schema.required("compensated_head", points_int())
        .describe("Прирост мнения о главе за компенсирующий брак.");
    schema.required("compensated_enemy", points_int())
        .describe("Прирост мнения о сильнейшем враге за компенсирующий брак.");
    schema.required("compensated_cap", points_int()).describe("Потолок вклада компенсирующего брака.");
    schema.required("event_grievance_cap", points_int()).describe("Потолок обиды из событий.");
    schema.required("event_amends_cap", points_int()).describe("Потолок примиряющих вкладов из событий.");
    return schema;
}

ObjectSchema trait_pairs_schema() {
    ObjectSchema pair("trait_pair");
    pair.describe_kind("Давление двух черт в обоих направлениях (§4.3).");
    // The standalone balance loader has no trait definitions. The relations builder resolves these keys.
    pair.required("a", Type::identifier()).describe("Ключ определения первой черты.");
    pair.required("b", Type::identifier()).describe("Ключ определения второй черты.");
    pair.required("ab", fixed_points(-100, 100)).describe("Давление от A к B, в очках за месяц.");
    pair.required("ba", fixed_points(-100, 100)).describe("Давление от B к A, в очках за месяц.");
    pair.required("cap", points()).describe("Потолок по модулю для вклада каждого направления.");

    ObjectSchema table("trait_pairs");
    table.repeatable("trait_pair", Type::block(std::move(pair)))
        .describe("Строка давления; каждая неупорядоченная пара черт задаётся один раз.");
    return table;
}

}  // namespace

void add_relations_schemas(SchemaSet& set) {
    ObjectSchema schema{std::string(kRelationsRulesKind)};
    schema.intern_last().describe_kind("Баланс отношений внутри рода. Один объект с именем `main`.");
    schema.required("thresholds", Type::block(thresholds_schema())).describe("Пороги входа.");
    schema.required("hysteresis", points()).describe("Сколько очков прибавляется к порогу выхода.");
    schema.required("unity_per_month", Type::block(unity_per_month_schema()))
        .describe("Помесячное давление ссор на единство.");
    schema.required("cooperation", Type::block(cooperation_schema())).describe("Сила сотрудничества.");
    schema.required("council", Type::block(council_schema())).describe("Штрафы совета.");
    schema.required("mediation", Type::block(mediation_schema())).describe("Посредничество.");
    schema.required("truce_months", Type::integer(0, 1200)).describe("Длительность перемирия в месяцах.");
    schema.required("reconcile_unity", points_int()).describe("Прирост единства от примирения, в очках.");
    schema.required("gift", Type::block(gift_schema())).describe("Денежный дар.");
    schema.required("causes", Type::block(causes_schema())).describe("Веса и потолки причин.");
    schema.required("kindred_enabled", Type::boolean()).describe("Включено ли давление родственных черт.");
    schema.required("trait_pairs", Type::block(trait_pairs_schema())).describe("Таблица давления черт.");
    set.add(std::move(schema));
}

}  // namespace pat::data
