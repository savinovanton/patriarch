#include "pat/data/scenario_schemas.hpp"

#include "pat/data/court_schemas.hpp"

#include <cstdint>
#include <limits>
#include <string>
#include <utility>

namespace pat::data {

void add_scenario_schemas(SchemaSet& schemas) {
    ObjectSchema scenario{std::string(kScenarioKind)};
    scenario.intern_last().describe_kind(
        "Конверт сценария E30: состав родов, список файлов, доступные цели и провинции своего рода. "
        "Родство, браки, главы, стартовое хозяйство и назначения проверяются при загрузке.");
    scenario.required("name_key", Type::string());
    scenario.required("desc_key", Type::string());
    scenario.required("start_date", Type::date());
    scenario.optional("crown", Type::reference("dynasty"));
    scenario.optional("emperor", Type::rules())
        .describe("Ссылка person:род.ключ на человека из включённого файла рода.");
    scenario.optional("legacy_demo", Type::boolean())
        .describe("Временный профиль только для m1_demo, у которого нет персонажей.");
    scenario.required("playable", Type::list(Type::reference("dynasty")));
    scenario.required("custom_house", Type::boolean());
    scenario.required("foundable_provinces", Type::list(Type::reference("province")));
    scenario.required("goal_presets", Type::list(Type::reference("goal")));
    scenario.required("default_goal", Type::reference("goal"));
    scenario.required("scored", Type::list(Type::reference("dynasty")));
    scenario.required("includes", Type::list(Type::string()));
    scenario.optional("flags", Type::map(Type::integer()));
    scenario.optional("start_events", Type::list(Type::reference("event")));
    schemas.add(std::move(scenario));

    ObjectSchema house{std::string(kScenarioHouseKind)};
    house.intern_last().describe_kind(
        "Род сценария: ссылка на определение династии, стартовые шкалы и живые люди.");
    house.required("dynasty", Type::reference("dynasty"));
    house.optional("honor", Type::integer(-1000, 10000));
    house.optional("prestige", Type::integer());
    house.optional("unity", Type::integer(0, 100));
    house.optional("influence", Type::integer());
    house.optional("succession_law", Type::identifier());
    house.optional("treasury_rub", Type::integer(0, std::numeric_limits<std::int64_t>::max()));
    house.optional("party", Type::reference(std::string(kCourtPartyKind)))
        .describe("Стартовая придворная партия. Ссылка court_party:идентификатор.");
    ObjectSchema card("card");
    card.required("blurb_key", Type::string());
    card.optional("badge_key", Type::string());
    card.optional("region_key", Type::string());
    house.optional("card", Type::block(std::move(card)));
    house.optional("people", Type::rules())
        .describe("Блок записей p \"ключ\" { ... }. Люди, связи, даты, имена и наследование описаны "
                  "в docs/dev/game-start-model.md §4.3.");
    schemas.add(std::move(house));

    ObjectSchema branch{std::string(kScenarioBranchKind)};
    branch.intern_last();
    branch.required("people", Type::rules());
    schemas.add(std::move(branch));

    ObjectSchema assignment{std::string(kOfficeAssignKind)};
    assignment.intern_last().describe_kind("Стартовое назначение на должность в приложенном файле сценария.");
    assignment.required("type", Type::reference(std::string(kOfficeKind)));
    assignment.required("holder", Type::rules()).describe("Ссылка person:род.ключ.");
    assignment.optional("locus", Type::rules())
        .describe("Номер места (0 по умолчанию) или ссылка province:идентификатор для регионального места.");
    assignment.optional("exceptional", Type::boolean())
        .describe("Разрешает отклонение от мягких требований к чести и навыкам.");
    schemas.add(std::move(assignment));

    ObjectSchema seat{std::string(kOfficeSeatKind)};
    seat.intern_last().describe_kind(
        "Место региональной должности с правилом listed, открытое на старте сценария.");
    seat.required("type", Type::reference(std::string(kOfficeKind)));
    seat.required("province", Type::reference("province"));
    schemas.add(std::move(seat));

    ObjectSchema goal{std::string(kScenarioGoalPresetKind)};
    goal.intern_last().describe_kind(
        "Пресет цели сценария: тип и ключи текста. Параметры выполнения целей вводит E30-T11.");
    goal.required("type", Type::enumeration({"survive", "office", "score", "throne", "sandbox"}));
    goal.required("name_key", Type::string());
    goal.required("desc_key", Type::string());
    schemas.add(std::move(goal));

    ObjectSchema crisis{std::string(kScenarioCrisisKind)};
    crisis.intern_last().describe_kind("Начальное состояние престола и позиции родов в сценарии.");
    crisis.required("stability_x100", Type::integer(0, 10000));
    crisis.required("authority_x100", Type::integer(0, 10000));
    crisis.required("protect_years", Type::integer(0));
    crisis.required("band", Type::integer(0, 3));
    crisis.required("phase", Type::integer(0, 3));
    crisis.required("at_war", Type::boolean());

    ObjectSchema components("components_x100");
    for (const auto key : kOpeningCrisisComponentKeys) {
        components.required(std::string(key), Type::integer(-10000, key == "legacy" ? 0 : 10000));
    }
    crisis.required("components_x100", Type::block(std::move(components)));

    ObjectSchema projects("projects");
    for (const auto key : kOpeningCrisisProjectKeys) {
        projects.required(
            std::string(key),
            Type::integer(std::numeric_limits<std::int8_t>::min(), std::numeric_limits<std::int8_t>::max()));
    }
    crisis.required("projects", Type::block(std::move(projects)));

    ObjectSchema stance("stance");
    stance.required("house", Type::reference("dynasty"));
    stance.required("loyalty_x100", Type::integer(-10000, 10000));
    stance.optional("suspicion_x100", Type::integer(0, 10000));
    crisis.optional("stances", Type::list(Type::block(std::move(stance))));
    schemas.add(std::move(crisis));

    ObjectSchema revenue{std::string(kScenarioRevenueKind)};
    revenue.intern_last().describe_kind(
        "Доля стоимости выпуска, которую получает владелец уезда в полной партии M1.");
    revenue.required("owner_share_permille", Type::integer(0, 1000))
        .describe("Доля для всех типов уездов, включая казённые, в тысячных долях стоимости выпуска.");
    schemas.add(std::move(revenue));

    ObjectSchema war{std::string(kScenarioWarKind)};
    war.intern_last().describe_kind("Начальная война для полной партии M1 с армиями.");
    war.required("front", Type::enumeration({"war"}));
    schemas.add(std::move(war));
}

}  // namespace pat::data
