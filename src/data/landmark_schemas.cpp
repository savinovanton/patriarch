#include "pat/data/landmark_schemas.hpp"

#include <string>
#include <utility>

namespace pat::data {
namespace {

Type number(int minimum, int maximum) {
    return Type::fixed32(core::Fixed64::from_int(minimum), core::Fixed64::from_int(maximum));
}

ObjectSchema coordinates() {
    ObjectSchema s;
    s.required("x", number(-16, 16)).describe("Смещение на восток в текселях.");
    s.required("y", number(-16, 16)).describe("Смещение на юг в текселях.");
    return s;
}

}  // namespace

void add_landmark_schemas(SchemaSet& set) {
    ObjectSchema site{std::string(kCityLandmarkKind)};
    site.describe_kind("Процедурный силуэт исторического центра для карты (E36-T12).");
    site.required("note", Type::string()).describe("Описание реконструкции и деталей [проверить].");
    site.optional("limewashed", Type::boolean()).describe("Светлая кладка стен и башен.");

    ObjectSchema position;
    position.required("longitude", number(-180, 180)).describe("Долгота WGS84.");
    position.required("latitude", number(-90, 90)).describe("Широта WGS84.");
    position.required("visible_from", Type::date()).describe("Дата появления по юлианскому календарю.");
    site.optional("position", Type::block(std::move(position)))
        .describe("Отдельное место. Без этого блока id записи — ключ центра из seats.geojson.");

    ObjectSchema part = coordinates();
    part.required("kind",
                  Type::enumeration({"church",
                                     "cathedral",
                                     "bell_tower",
                                     "tent_church",
                                     "wood_chapel",
                                     "hall",
                                     "stone_tower",
                                     "wood_tower"}))
        .describe("Часть процедурного силуэта.");
    part.optional("turn", number(-180, 180)).describe("Поворот в градусах от востока к югу.");
    part.optional("size", Type::fixed32(core::Fixed64::from_ratio(1, 4), core::Fixed64::from_int(3)))
        .describe("Масштаб, по умолчанию 1.");
    part.optional("length", Type::fixed32(core::Fixed64::from_ratio(1, 2), core::Fixed64::from_int(4)))
        .describe("Растяжение вдоль продольной оси, по умолчанию 1.");
    site.repeatable("part", Type::block(std::move(part))).describe("Отдельная постройка.");

    ObjectSchema enclosure;
    enclosure.required("wall", Type::enumeration({"stone", "palisade"})).describe("Материал ограды.");
    enclosure
        .optional("wall_size", Type::fixed32(core::Fixed64::from_ratio(1, 4), core::Fixed64::from_int(3)))
        .describe("Масштаб поперечного сечения стены, по умолчанию 1.");
    enclosure.optional("tower_size", number(0, 3)).describe("Масштаб башен, 0 — без башен.");
    enclosure.repeatable("corner", Type::block(coordinates())).describe("Вершина контура по порядку.");
    site.repeatable("enclosure", Type::block(std::move(enclosure)))
        .describe("Замкнутая ограда, от трёх до двенадцати вершин.");
    set.add(std::move(site));
}

}  // namespace pat::data
