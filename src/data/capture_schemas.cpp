#include "pat/data/capture_schemas.hpp"

#include <string>
#include <vector>

namespace pat::data {

namespace {

std::vector<std::string> names_of(const std::string_view* first, const std::string_view* last) {
    std::vector<std::string> out;
    for (; first != last; ++first) {
        out.emplace_back(*first);
    }
    return out;
}

template <std::size_t N>
std::vector<std::string> names_of(const std::string_view (&values)[N]) {
    return names_of(values, values + N);
}

core::Fixed64 whole(std::int64_t value) {
    return core::Fixed64::from_int(value);
}

ObjectSchema preset_schema() {
    ObjectSchema s{std::string(kCapturePresetKind)};
    s.intern_last().describe_kind(
        "Именованный кадр режима съёмки (E5-A14, `docs/dev/capture-howto.md`): поза камеры, дата или сезон, "
        "свет и режим карты. Запускается флагом `--shot-preset ИМЯ` спайка; на любой карте (процедурной и "
        "реальной) координаты те же, потому что положение и дальность заданы долями ширины карты.");
    s.optional("title", Type::string())
        .describe("Название кадра для журнала и подписи в галерее (необязательно).");
    s.optional("focus_x", Type::fixed32(core::Fixed64::from_int(0), whole(1)))
        .describe("Точка, на которую смотрит камера: доля ширины карты слева направо (по умолчанию 0.5).");
    s.optional("focus_y", Type::fixed32(core::Fixed64::from_int(0), whole(1)))
        .describe("То же, доля высоты карты сверху вниз (по умолчанию 0.5).");
    s.optional("distance", Type::fixed32(core::Fixed64::from_ratio(1, 1000), whole(2)))
        .describe("Расстояние от камеры до точки в долях ширины карты (0.62 — вся карта, 0.02 — крупный "
                  "план); ограничено пределами камеры. По умолчанию 0.62.");
    s.optional("yaw", Type::fixed32(whole(-720), whole(720)))
        .describe("Поворот камеры вокруг точки в градусах (0 — смотрит на север; по умолчанию 0).");
    s.optional("tilt", Type::fixed32(whole(-60), whole(60)))
        .describe("Наклон камеры в градусах поверх автоматического (отрицательный — к горизонту, для кадров "
                  "с небом; по умолчанию 0).");
    s.optional("date", Type::date())
        .describe("Юлианская дата кадра `Г.ММ.ДД` (сезон и день года для солнца). Побеждает `season`.");
    s.optional("season", Type::enumeration(names_of(kCaptureSeasons)))
        .describe("Сезон кадра, если даты нет: `auto` — дата симуляции или `--season`.");
    s.optional("lighting", Type::enumeration(names_of(kCaptureLightings)))
        .describe("Освещение: `golden` — золотой час, `default` — дневное, `auto` — по сезону.");
    s.optional("time", Type::fixed32(whole(0), whole(24)))
        .describe("Солнечное время суток (0…24 ч) вместо положения солнца пресета освещения.");
    s.optional("haze", Type::fixed32(whole(0)))
        .describe("Сила дальнего тумана: 0 — прозрачный воздух. Явный `--haze` имеет приоритет.");
    s.optional("capture_dof", Type::fixed32(whole(0), whole(1)))
        .describe(
            "Сила размытия дальних деталей рельефа в режиме съёмки. Явный `--capture-dof` имеет приоритет.");
    s.optional("mode", Type::enumeration(names_of(kCaptureModes)))
        .describe("Режим карты: `terrain` — чистый рельеф, `owners` — владельцы, `mood`, `random`.");
    s.optional("select", Type::integer(0, 65535))
        .describe("Номер выбранной провинции карты (подсветка и табличка); 0 или без поля — без выбора.");
    s.optional("labels", Type::boolean()).describe("Подписи карты: по умолчанию включены.");
    s.optional("borders", Type::boolean()).describe("Границы провинций: по умолчанию как в стиле карты.");
    return s;
}

ObjectSchema flythrough_schema() {
    ObjectSchema s{std::string(kCaptureFlythroughKind)};
    s.intern_last().describe_kind(
        "Пролёт камеры (E5-A14): плавная кривая (Catmull-Rom) через позы пресетов по порядку. Дата, "
        "освещение, режим и подписи берутся у первого пресета. Запускается `--flythrough ИМЯ --fps N "
        "--seconds N`; кадры шагают по детерминированному времени кадр-в-кадр.");
    s.optional("title", Type::string()).describe("Название пролёта (необязательно).");
    s.required("poses", Type::list(Type::reference(std::string(kCapturePresetKind))))
        .describe("Пресеты, через которые проходит камера, по порядку (не меньше двух).");
    s.optional("seconds", Type::fixed32(core::Fixed64::from_int(1), whole(600)))
        .describe("Длительность пролёта по умолчанию (10 с); флаг `--seconds` её заменяет.");
    s.optional("loop", Type::boolean())
        .describe("Замкнуть кривую: после последней позы камера возвращается к первой (для зацикленных "
                  "фонов; по умолчанию нет).");
    s.optional("times", Type::list(Type::fixed32(core::Fixed64::from_int(0), whole(600))))
        .describe("Время прихода камеры в каждую позу, секунды (столько же значений, сколько поз, строго по "
                  "возрастанию, первое 0). Пролёт становится «временным»: монотонная кубическая кривая "
                  "(без перелётов) с гладкой скоростью, длительность — последнее значение; `--seconds` её "
                  "масштабирует. Без поля — равные интервалы и мягкие концы.");
    s.optional("blend_dates", Type::boolean())
        .describe("Плавно менять дату между позами (у пресетов должна быть `date`), чтобы сезон менялся "
                  "непрерывно; только для пролётов с `times`.");
    s.optional("ground_smooth", Type::fixed32(core::Fixed64::from_int(0), whole(60)))
        .describe("Окно сглаживания высоты земли под точкой взгляда, секунды (0 — сырая высота каждого "
                  "кадра): высота камеры над землёй не прыгает вместе с рельефом.");
    return s;
}

ObjectSchema ui_scene_schema() {
    ObjectSchema s{std::string(kCaptureUiSceneKind)};
    s.intern_last().describe_kind(
        "Сцена тизера (E5-A14, `docs/dev/capture-howto.md` §7): настоящие окна игры поверх карты и сценарий "
        "их "
        "движения, существующий только для видео. Камера стоит в позе пресета `preset` (он же задаёт дату, "
        "свет, "
        "режим карты и выбранную провинцию) и медленно дрейфует к `preset_to`, если он указан. Запускается "
        "`--ui-scene ИМЯ --fps N` (кадры шагают по номеру кадра, без реальных часов).");
    s.optional("title", Type::string()).describe("Название сцены для журнала (необязательно).");
    s.required("preset", Type::reference(std::string(kCapturePresetKind)))
        .describe("Пресет начальной позы камеры и вида карты (дата, свет, режим, выбор провинции, подписи).");
    s.optional("preset_to", Type::reference(std::string(kCapturePresetKind)))
        .describe(
            "Пресет, к позе которого камера плавно уходит за всю сцену (дрейф); без поля камера стоит.");
    s.optional("seconds", Type::fixed32(core::Fixed64::from_int(1), whole(120)))
        .describe("Длительность сцены в секундах (по умолчанию 6); флаг `--seconds` её заменяет.");
    s.required("cues", Type::list(Type::string()))
        .describe(
            "Сценарий: список строк-реплик `<секунда> <действие> [цель] [ключ=значение …]`. Действия: "
            "`show`/`hide ОКНО[/селектор]` (`anim=fade|slide_left|slide_right|slide_up|slide_down|rise`, "
            "`dur=С`, `variant=ИМЯ`), `pointer x,y | ОКНО:селектор | off` (`dur=С`), `click` (`hold=С`), "
            "`count РЕСУРС from=N to=N` (`dur=С`), `date start=Г.ММ.ДД days=N` (`dur=С`), `select N|КЛЮЧ`. "
            "Окна: hud, time, agenda, overlays, province, character, event, court.");
    return s;
}

}  // namespace

void add_capture_schemas(SchemaSet& set) {
    set.add(preset_schema());
    set.add(flythrough_schema());
    set.add(ui_scene_schema());
}

}  // namespace pat::data
