#include "pat/game/world_view.hpp"

#include "pat/content/dynasty_scenario.hpp"
#include "pat/game/campaign_labels.hpp"
#include "pat/game/character_education.hpp"
#include "pat/game/house_succession.hpp"
#include "pat/game/marriage_search.hpp"
#include "pat/game/succession_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/crisis_text.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/kinship.hpp"
#include "pat/sim/marriage_candidates.hpp"
#include "pat/sim/marriage_check.hpp"
#include "pat/sim/relations_causes.hpp"
#include "pat/sim/religion/text.hpp"
#include "pat/sim/succession.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace pat::game {

namespace {

ui::Explanation claim_explanation(const loc::Localizer& loc,
                                  const sim::World& world,
                                  sim::CharacterId character,
                                  const sim::CommandContent& content) {
    sim::economy::Breakdown explanation, blessing;
    (void)sim::crisis::claim_strength(
        world, character, sim::crisis::throne_predecessor(world), content, &explanation, &blessing);
    BreakdownTooltip options;
    options.label = [&](const sim::economy::BreakdownNode& node) {
        auto key = sim::religion::text_key(sim::religion::kBreakdownTexts, node.code);
        if (key.empty())
            key = sim::crisis::term_key(node.code);
        return loc.format(key.empty() ? std::string_view("ui.explain.unknown_term") : key);
    };
    auto tooltip = breakdown_explanation(loc, explanation, options);
    if (!blessing.empty()) {
        if (auto* term = explanation_term(tooltip, explanation, explanation.find(blessing.root().code))) {
            // The simulation tree stops at three levels. Show the separate breakdown under its value.
            term->terms = breakdown_explanation(loc, blessing, options).terms;
        }
    }
    return tooltip;
}

// The month names themselves live in the string table as ui.month.<name>.
constexpr std::array<const char*, 12> kMonthKeys = {"january",
                                                    "february",
                                                    "march",
                                                    "april",
                                                    "may",
                                                    "june",
                                                    "july",
                                                    "august",
                                                    "september",
                                                    "october",
                                                    "november",
                                                    "december"};

// Clan names (real Russian families of the period; the people are fictional).
constexpr std::array<const char*, 24> kClans = {
    "Шереметевы", "Голицыны",     "Долгоруковы",   "Апраксины",    "Салтыковы",  "Нарышкины",
    "Репнины",    "Стрешневы",    "Матвеевы",      "Бутурлины",    "Троекуровы", "Одоевские",
    "Воронцовы",  "Головины",     "Ромодановские", "Трубецкие",    "Черкасские", "Хованские",
    "Куракины",   "Прозоровские", "Шеины",         "Милославские", "Лопухины",   "Стрешневы"};
constexpr std::array<const char*, 24> kSurnames = {
    "Шереметев", "Голицын",      "Долгоруков",    "Апраксин",     "Салтыков",   "Нарышкин",
    "Репнин",    "Стрешнев",     "Матвеев",       "Бутурлин",     "Троекуров",  "Одоевский",
    "Воронцов",  "Головин",      "Ромодановский", "Трубецкой",    "Черкасский", "Хованский",
    "Куракин",   "Прозоровский", "Шеин",          "Милославский", "Лопухин",    "Стрешнев"};

constexpr std::array<const char*, 12> kGivenMale = {"Иван",
                                                    "Пётр",
                                                    "Фёдор",
                                                    "Алексей",
                                                    "Михаил",
                                                    "Борис",
                                                    "Никита",
                                                    "Андрей",
                                                    "Дмитрий",
                                                    "Василий",
                                                    "Григорий",
                                                    "Семён"};
constexpr std::array<const char*, 12> kGivenFemale = {"Анна",
                                                      "Мария",
                                                      "Евдокия",
                                                      "Прасковья",
                                                      "Наталья",
                                                      "Софья",
                                                      "Ирина",
                                                      "Ксения",
                                                      "Татьяна",
                                                      "Елена",
                                                      "Аграфена",
                                                      "Феодосия"};
constexpr std::array<const char*, 12> kPatronymicMale = {"Иванович",
                                                         "Петрович",
                                                         "Фёдорович",
                                                         "Алексеевич",
                                                         "Михайлович",
                                                         "Борисович",
                                                         "Никитич",
                                                         "Андреевич",
                                                         "Дмитриевич",
                                                         "Васильевич",
                                                         "Григорьевич",
                                                         "Семёнович"};
constexpr std::array<const char*, 12> kPatronymicFemale = {"Ивановна",
                                                           "Петровна",
                                                           "Фёдоровна",
                                                           "Алексеевна",
                                                           "Михайловна",
                                                           "Борисовна",
                                                           "Никитична",
                                                           "Андреевна",
                                                           "Дмитриевна",
                                                           "Васильевна",
                                                           "Григорьевна",
                                                           "Семёновна"};

std::uint32_t hash32(std::uint32_t x) {
    x ^= x >> 16U;
    x *= 0x7FEB352DU;
    x ^= x >> 15U;
    x *= 0x846CA68BU;
    x ^= x >> 16U;
    return x;
}

std::uint32_t rgba(float r, float g, float b) {
    const auto q = [](float c) {
        return static_cast<std::uint32_t>(std::lround(std::clamp(c, 0.0f, 1.0f) * 255.0f));
    };
    return q(r) | (q(g) << 8U) | (q(b) << 16U) | (255U << 24U);
}

std::string person_name(const sim::World& world, sim::CharacterId id) {
    const std::size_t i = id.index();
    const bool female = world.characters().sex[i] == sim::Sex::Female;
    const auto name_key = [](sim::CharacterId person) { return hash32(person.value() + 17U); };
    const auto h = name_key(id);
    const sim::DynastyId dynasty = world.characters().dynasty[i];
    std::string surname = dynasty.valid() ? dynasty_surname(dynasty) : "Безродный";
    if (female && dynasty.valid()) {
        surname = detail::feminine_surname(surname);
    }
    const auto& given = female ? kGivenFemale : kGivenMale;
    const auto& patronymic = female ? kPatronymicFemale : kPatronymicMale;
    // Both patronymic arrays have the same order as the display names of fathers.
    static_assert(kGivenMale.size() == kPatronymicMale.size() &&
                  kGivenMale.size() == kPatronymicFemale.size());
    const auto father = world.characters().father[i];
    const auto parent_key = world.exists(father) ? name_key(father) : (h >> 8U);
    return std::string(given[h % given.size()]) + " " + patronymic[parent_key % patronymic.size()] + " " +
           surname;
}

void set_name(ui::CharacterSnapshot& card, std::string_view name, std::string_view founded_surname) {
    if (!founded_surname.empty() && name.ends_with(founded_surname)) {
        const auto start = name.size() - founded_surname.size();
        if (start == 0 || name[start - 1] == ' ') {
            card.surname = founded_surname;
            name = name.substr(0, start == 0 ? 0 : start - 1);
        }
    }

    const auto first_space = name.find(' ');
    card.given_name = name.substr(0, first_space);
    if (first_space == std::string_view::npos) {
        return;
    }
    const auto rest = name.substr(first_space + 1);
    if (!card.surname.empty()) {
        card.patronymic = rest;
        return;
    }
    const auto second_space = rest.find(' ');
    if (second_space == std::string_view::npos) {
        card.surname = rest;
        return;
    }
    card.patronymic = rest.substr(0, second_space);
    card.surname = rest.substr(second_space + 1);
}

// String-table key of the health word for a health value.
const char* health_key(core::Fixed32 health) {
    const int v = health.to_int();
    if (v >= 80) {
        return "ui.health.strong";
    }
    if (v >= 55) {
        return "ui.health.good";
    }
    if (v >= 30) {
        return "ui.health.weak";
    }
    return "ui.health.sickly";
}

// The denominators used here (Fixed32::one_raw and 1000) both have finite decimal expansions.
// Keeping them exact makes the displayed additive terms agree with the displayed root.
std::string decimal_value(std::int64_t numerator, std::int64_t denominator, bool signed_value) {
    std::string text;
    if (numerator < 0) {
        text = "-";
        numerator = -numerator;
    } else if (signed_value && numerator > 0) {
        text = "+";
    }
    text += std::to_string(numerator / denominator);
    std::int64_t remainder = numerator % denominator;
    if (remainder != 0) {
        text += '.';
        while (remainder != 0) {
            remainder *= 10;
            text += static_cast<char>('0' + remainder / denominator);
            remainder %= denominator;
        }
    }
    return text;
}

std::string point_value(core::Fixed32 value, bool signed_value = false) {
    return decimal_value(value.raw(), core::Fixed32::one_raw, signed_value);
}

void explain_rounding(const loc::Localizer& loc,
                      core::Fixed32 value,
                      int displayed,
                      ui::Explanation& explanation,
                      bool signed_total = false) {
    const auto rounded = core::Fixed32::from_int(displayed);
    explanation.value = point_value(rounded, signed_total);
    const auto rounding = rounded - value;
    if (rounding != core::Fixed32::zero()) {
        explanation.terms.push_back({loc.format("ui.explain.rounding"), point_value(rounding, true), {}, {}});
    }
}

std::string_view death_cause_key(sim::CauseOfDeath cause) {
    using enum sim::CauseOfDeath;
    switch (cause) {
        case OldAge:
            return "tooltip.event.enum.old_age";
        case Illness:
            return "tooltip.event.enum.illness";
        case Childbirth:
            return "tooltip.event.enum.childbirth";
        case War:
            return "tooltip.event.enum.war";
        case Execution:
            return "tooltip.event.enum.execution";
        case Murder:
            return "tooltip.event.enum.murder";
        case Accident:
            return "tooltip.event.enum.accident";
        case Wounds:
            return "tooltip.event.enum.wounds";
        case Grief:
            return "tooltip.event.enum.grief";
        case None:
            break;
    }
    return {};
}

sim::ProvinceId
world_province(const sim::World& world, std::size_t map_id, std::span<const sim::ProvinceId> map_to_world) {
    if (map_id == 0) {
        return {};
    }
    if (map_to_world.empty()) {
        return map_id <= world.provinces().size() ? sim::ProvinceId(static_cast<std::uint32_t>(map_id - 1))
                                                  : sim::ProvinceId{};
    }
    if (map_id < map_to_world.size() && world.exists(map_to_world[map_id])) {
        return map_to_world[map_id];
    }
    return {};
}

template <class ColorForProvince>
std::vector<std::uint32_t> province_palette(const sim::World& world,
                                            std::size_t map_province_count,
                                            std::span<const sim::ProvinceId> map_to_world,
                                            ColorForProvince color_for_province) {
    std::vector<std::uint32_t> palette(map_province_count + 1, kUnownedColor);
    const sim::ProvinceTable& provinces = world.provinces();
    for (std::size_t map_id = 1; map_id < palette.size(); ++map_id) {
        const sim::ProvinceId province = world_province(world, map_id, map_to_world);
        if (province.valid()) {
            palette[map_id] = color_for_province(provinces, province.index());
        }
    }
    return palette;
}

/// Integer interpolation keeps each channel monotone after quantization to RGBA8.
std::uint32_t economy_color(std::int64_t good, std::int64_t range) {
    good = std::clamp<std::int64_t>(good, 0, range);
    const auto red = static_cast<std::uint32_t>(217 - 166 * good / range);
    const auto green = static_cast<std::uint32_t>(64 + 140 * good / range);
    return red | (green << 8U) | (56U << 16U) | 0xFF000000U;
}

sim::SuccessionResult
dynasty_succession(const sim::World& world, sim::DynastyId dynasty, const sim::SuccessionRules* rules) {
    if (!world.dynasty_mode() || !world.exists(dynasty)) {
        return {};
    }
    const auto head = world.dynasties().head[dynasty.index()];
    if (!world.is_alive(head)) {
        return {};
    }
    static const auto defaults = sim::SuccessionRules::defaults();
    return sim::resolve_successor(world, rules ? *rules : defaults, dynasty, head);
}

std::string
court_office_names(const loc::Localizer& loc, const sim::World& world, sim::CharacterId character) {
    static const sim::CourtRules rules = sim::CourtRules::defaults();
    std::string names;
    for (const sim::court::OfficeId id : world.court_offices_of(character)) {
        const auto* office = world.find_court_office(id);
        const auto* def = office != nullptr ? rules.find_office(office->type) : nullptr;
        if (def != nullptr) {
            if (!names.empty()) {
                names += " · ";
            }
            names += loc.format(def->name_key);
        }
    }
    return names;
}

void project_marriage_status(const loc::Localizer& loc,
                             const sim::World& world,
                             sim::CharacterId character,
                             const sim::MarriageRules* rules,
                             ui::CharacterSnapshot& out) {
    using namespace ui::marriage_status;
    const auto partner = [character](const auto& row) {
        return row.groom == character ? row.bride : row.groom;
    };
    const auto set_status = [&](const char* key, auto status) {
        out.marital = key;
        out.marriage_status = std::move(status);
    };

    if (const auto* row = world.family_negotiation_of(character)) {
        out.envoy_sent = true;
        if (content::has_manual_marriages(world.game().setup.scenario_key)) {
            const auto responder = sim::family::negotiation_responder(*row);
            out.envoy_incoming = responder == world.game().setup.player &&
                                 world.characters().dynasty[character.index()] == responder;
        }
        set_status("marriage.negotiation.pending",
                   Negotiating{family_id(world, partner(*row)),
                               format_date(loc, row->sent),
                               format_date(loc, row->answer_due),
                               std::max<std::int32_t>(0, row->answer_due - world.today()),
                               row->cost_kop});
        return;
    }
    const auto* status = world.family_status(character);
    if (status != nullptr && (status->flags & sim::family::kPersonTonsured) != 0) {
        set_status("marriage.end.tonsure", Tonsured{format_date(loc, status->tonsured_on)});
        return;
    }
    if (const auto* row = world.family_betrothal_of(character)) {
        set_status("marriage.betrothal.active",
                   Betrothed{family_id(world, partner(*row)),
                             format_date(loc, row->wedding_not_before),
                             format_date(loc, row->wedding_deadline),
                             row->dowry_kop});
        return;
    }

    const auto& people = world.characters();
    const auto spouse = people.spouse[character.index()];
    if (world.exists(spouse)) {
        Married married{family_id(world, spouse), {}, std::nullopt};
        const auto* row = world.family_marriage_of(character);
        if (row != nullptr && row->state == sim::family::MarriageState::Active && partner(*row) == spouse) {
            married.since = format_date(loc, row->wedding);
            married.dowry_kop = row->dowry_kop;
        }
        set_status("marriage.state.active", std::move(married));
        return;
    }
    if (status != nullptr && status->widowed_on != sim::kNoDate) {
        Widowed widowed{{}, format_date(loc, status->widowed_on), {}, std::nullopt};
        if (rules != nullptr) {
            widowed.mourning_until = format_date(
                loc, sim::mourning_until(*rules, people.sex[character.index()], status->widowed_on));
        }
        if (const auto* row = world.family_marriage_of(character)) {
            const auto former = partner(*row);
            if (row->state == sim::family::MarriageState::Widowed && row->ended == status->widowed_on) {
                widowed.spouse = family_id(world, former);
                widowed.claim_kop = row->claim_kop;
            } else if (row->state == sim::family::MarriageState::Active && world.is_archived(former) &&
                       people.death_date[former.index()] == status->widowed_on) {
                // Death records the widowhood date immediately; settlement records the claim later.
                widowed.spouse = family_id(world, former);
            }
        }
        set_status("marriage.state.widowed", std::move(widowed));
        return;
    }
    set_status("marriage.state.single", Single{});
}

}  // namespace

std::string opinion_reason_label(const loc::Localizer& loc, sim::OpinionReason reason) {
    switch (reason) {
        case sim::kOtherOpinionReason:
            return loc.format("ui.character.opinion.reason.other");
        case sim::kOpinionReasonTraitClash:
            return loc.format("ui.character.opinion.reason.trait_clash");
        case sim::kOpinionReasonKindred:
            return loc.format("ui.character.opinion.reason.kindred");
    }
    const auto key = sim::relations::reason_key(reason);
    return key.empty() ? loc.format("ui.character.opinion.reason.recorded", {loc::Arg("reason", reason)})
                       : loc.format(key);
}

ui::FamilyId family_id(const sim::World& world, sim::CharacterId character) {
    return world.exists(character) ? ui::FamilyId(character.value()) : ui::FamilyId{};
}

std::string character_display_name(const sim::World& world,
                                   sim::CharacterId character,
                                   const core::StringInterner* names) {
    if (!world.exists(character)) {
        return {};
    }
    if (names != nullptr) {
        const auto name = sim::candidate_name(*names, world.characters().name[character.index()]);
        if (!name.empty()) {
            return std::string(name);
        }
    }
    return person_name(world, character);
}

sim::CharacterId
dynasty_heir(const sim::World& world, sim::DynastyId dynasty, const sim::SuccessionRules* rules) {
    return dynasty_succession(world, dynasty, rules).winner;
}

std::string month_localization_key(sim::Date date) {
    return "ui.month." + std::string(kMonthKeys[static_cast<std::size_t>(date.ymd().month - 1)]);
}

std::string format_date(const loc::Localizer& loc, sim::Date date) {
    const sim::YearMonthDay v = date.ymd();
    const std::string month = loc.format(month_localization_key(date));
    return loc.format("ui.date.long",
                      {loc::Arg("day", v.day), loc::Arg("month", month), loc::Arg("year", v.year)});
}

std::string dynasty_name(sim::DynastyId dynasty) {
    if (!dynasty.valid()) {
        return "Без рода";
    }
    const std::size_t i = dynasty.index();
    std::string name = kClans[i % kClans.size()];
    if (i >= kClans.size()) {
        name += " " + std::to_string(i / kClans.size() + 1);
    }
    return name;
}

std::string house_display_name(const loc::Localizer& loc, const sim::World& world, sim::DynastyId dynasty) {
    return content::is_succession_scenario(world.game().setup.scenario_key)
               ? succession_house_name(loc, dynasty)
               : dynasty_name(dynasty);
}

std::string dynasty_surname(sim::DynastyId dynasty) {
    return dynasty.valid() ? kSurnames[dynasty.index() % kSurnames.size()] : "Безродный";
}

std::uint32_t dynasty_color(sim::DynastyId dynasty) {
    if (!dynasty.valid()) {
        return kUnownedColor;
    }
    // Golden-ratio hue steps keep neighbouring dynasties visually distinct.
    const float hue = std::fmod(static_cast<float>(dynasty.index()) * 0.61803398875f + 0.08f, 1.0f);
    const float sat = 0.55f;
    const float val = 0.82f;
    const float h6 = hue * 6.0f;
    const int sector = static_cast<int>(h6) % 6;
    const float f = h6 - std::floor(h6);
    const float p = val * (1.0f - sat);
    const float q = val * (1.0f - sat * f);
    const float t = val * (1.0f - sat * (1.0f - f));
    switch (sector) {
        case 0:
            return rgba(val, t, p);
        case 1:
            return rgba(q, val, p);
        case 2:
            return rgba(p, val, t);
        case 3:
            return rgba(p, q, val);
        case 4:
            return rgba(t, p, val);
        default:
            return rgba(val, p, q);
    }
}

std::vector<std::uint32_t> owner_palette(const sim::World& world,
                                         std::size_t map_province_count,
                                         std::span<const sim::ProvinceId> map_to_world) {
    return province_palette(
        world, map_province_count, map_to_world, [](const sim::ProvinceTable& provinces, std::size_t index) {
            return dynasty_color(provinces.owner[index]);
        });
}

std::vector<std::uint32_t> development_palette(const sim::World& world,
                                               std::size_t map_province_count,
                                               std::span<const sim::ProvinceId> map_to_world) {
    return province_palette(
        world, map_province_count, map_to_world, [](const sim::ProvinceTable& provinces, std::size_t index) {
            const float v = std::clamp(static_cast<float>(provinces.development[index]) / 10.0f, 0.0f, 1.0f);
            return rgba(0.85f - 0.65f * v, 0.25f + 0.55f * v, 0.22f);
        });
}

std::vector<std::uint32_t> unrest_palette(const sim::World& world,
                                          std::size_t map_province_count,
                                          std::span<const sim::ProvinceId> map_to_world) {
    if (!world.economy_present()) {
        return std::vector<std::uint32_t>(map_province_count + 1, kUnownedColor);
    }
    constexpr std::int64_t kRange = 100LL * core::Fixed32::one_raw;
    return province_palette(
        world, map_province_count, map_to_world, [&world](const sim::ProvinceTable&, std::size_t index) {
            if (world.population_persons(sim::ProvinceId(static_cast<std::uint32_t>(index))) == 0) {
                return kUnownedColor;
            }
            const std::int64_t unrest = world.economy().provinces.unrest[index].raw();
            return economy_color(kRange - unrest, kRange);
        });
}

std::vector<std::uint32_t> mood_palette(const sim::World& world,
                                        std::size_t map_province_count,
                                        std::span<const sim::ProvinceId> map_to_world) {
    if (!world.economy_present()) {
        return std::vector<std::uint32_t>(map_province_count + 1, kUnownedColor);
    }
    constexpr std::int64_t kHalfRange = 100LL * core::Fixed32::one_raw;
    return province_palette(
        world, map_province_count, map_to_world, [&world](const sim::ProvinceTable&, std::size_t index) {
            const auto& groups = world.economy().groups;
            const std::size_t first = index * sim::economy::kGroupCount;
            std::int64_t weighted = 0;
            std::uint64_t people = 0;
            for (std::size_t group = 0; group < sim::economy::kGroupCount; ++group) {
                const std::uint32_t size = groups.size[first + group];
                weighted += static_cast<std::int64_t>(size) * groups.mood[first + group].raw();
                people += size;
            }
            if (people == 0) {
                return kUnownedColor;
            }
            // Even at kMaxProvincePersons the full weighted numerator fits int64.
            const std::int64_t mood = weighted / static_cast<std::int64_t>(people);
            return economy_color(mood + kHalfRange, 2 * kHalfRange);
        });
}

int age_in_years(sim::Date born, sim::Date today) {
    return std::max(0, sim::age_years(born, today));
}

ui::Explanation character_explanation(const loc::Localizer& loc,
                                      const sim::TraitCatalog& catalog,
                                      const sim::CharacterBreakdown& breakdown,
                                      std::string_view label_key) {
    ui::Explanation root;
    root.label = loc.format(label_key);
    root.value = point_value(breakdown.total);
    for (const sim::CharacterTerm& source : breakdown.terms) {
        ui::Explanation term;
        term.value = point_value(source.value, true);
        switch (source.kind) {
            case sim::CharacterTermKind::Base:
                term.label = loc.format("ui.explain.base");
                break;
            case sim::CharacterTermKind::Trait:
            case sim::CharacterTermKind::Multiplier:
                if (const sim::TraitDef* trait = catalog.find(source.trait)) {
                    term.label =
                        loc.format("ui.explain.trait_named", {loc::Arg("name", loc.format(trait->name_key))});
                } else {
                    term.label = loc.format("ui.explain.traits");
                }
                if (source.kind == sim::CharacterTermKind::Multiplier) {
                    term.note =
                        loc.format("ui.explain.multiplier",
                                   {loc::Arg("factor", decimal_value(source.factor_permille, 1000, false))});
                }
                break;
            case sim::CharacterTermKind::Clamp:
                term.label = loc.format("ui.explain.clamp");
                break;
        }
        root.terms.push_back(std::move(term));
    }
    return root;
}

ui::CharacterSnapshot character_snapshot(const loc::Localizer& loc,
                                         const sim::World& world,
                                         sim::CharacterId character,
                                         const sim::TraitCatalog* traits,
                                         const sim::DemographyRules& demography,
                                         const sim::MarriageRules* marriage,
                                         const sim::SuccessionRules* succession_rules,
                                         const sim::CommandContent* claim_content,
                                         const content::ScenarioDefinition* campaign) {
    const sim::CharacterTable& t = world.characters();
    const std::size_t i = character.index();
    const sim::Date today = world.today();

    const bool live_dynasty = world.dynasty_mode() && world.is_alive(character);
    ui::CharacterSnapshot s;
    s.character_id = family_id(world, character);
    project_marriage_status(loc, world, character, marriage, s);
    const auto& scenario_key = world.game().setup.scenario_key;
    if (content::is_succession_scenario(scenario_key) || content::has_manual_marriages(scenario_key)) {
        s.can_search_marriage = false;
        if (marriage) {
            s.can_search_marriage = can_search_marriage(world, *marriage, character);
        } else if (content::is_succession_scenario(scenario_key)) {
            const auto rules = content::succession_marriage_rules(scenario_key);
            s.can_search_marriage = can_search_marriage(world, *rules, character);
        }
    }
    // The spike has no dynasty attributes. Only its previews retain the generated skills.
    if (!world.dynasty_mode()) {
        auto preview = ui::make_test_character(loc, hash32(character.value() + 101U), 0);
        s.skills = preview.skills;
        s.skill_explanations = std::move(preview.skill_explanations);
        s.traits = std::move(preview.traits);
    }
    s.faith = "ui.faith.orthodox";

    const auto display_name = [&](sim::CharacterId person) {
        return campaign ? campaign_person_name(*campaign, world, person, loc)
                        : character_display_name(world, person);
    };
    const sim::DynastyId dynasty = t.dynasty[i];
    const auto* founded =
        campaign && sim::game::is_player(world, dynasty) ? sim::game::custom_texts(world) : nullptr;
    set_name(s,
             display_name(character),
             founded ? detail::founded_surname(*founded, t.sex[i] == sim::Sex::Female) : std::string{});

    s.archived = world.is_archived(character);
    const auto born = t.birth_date[i];
    const auto age_on = s.archived ? t.death_date[i] : today;
    s.age = age_in_years(born, age_on);
    if (world.dynasty_mode() && t.portrait[i] != 0) {
        // The prototype pool has art for three roles. Keep the monogram when the age or sex has no match.
        const auto stage = sim::life_stage(demography, s.age);
        const bool male = t.sex[i] == sim::Sex::Male;
        if (stage == sim::LifeStage::Prime) {
            s.portrait = male ? ui::CharacterPortrait::YoungMan : ui::CharacterPortrait::YoungWoman;
        } else if (male && (stage == sim::LifeStage::Mature || stage == sim::LifeStage::Elder)) {
            s.portrait = ui::CharacterPortrait::OlderMan;
        }
    }
    if (live_dynasty || s.archived) {
        s.born_on = format_date(loc, born);
        const auto age_date_key = s.archived ? "ui.character.died" : "ui.character.age.as_of";
        const std::string age_date = format_date(loc, age_on);
        s.age_explanation = {loc.format("ui.character.age"),
                             loc.format("ui.age.years", {loc::Arg("n", s.age)}),
                             {},
                             {{loc.format("ui.character.born"), s.born_on, {}, {}},
                              {loc.format(age_date_key), age_date, {}, {}}}};
        if (s.archived) {
            s.died_on = age_date;
            const auto key = death_cause_key(static_cast<sim::CauseOfDeath>(t.cause_of_death[i]));
            if (!key.empty()) {
                s.death_cause = loc.format(key);
            }
        }
    }

    if (world.is_alive(character) && !live_dynasty) {
        const auto health = sim::effective_health(world, character, nullptr);
        s.health = health_key(health);
        s.health_value = health.round_int();
    }
    if (live_dynasty) {
        s.education = character_education(loc, world, character);
        s.education_done = !s.education.available;
        // With no catalogue an empty one still projects the stored base values, without modifiers.
        static const sim::TraitCatalog empty_traits;
        const auto& catalog = traits != nullptr ? *traits : empty_traits;
        core::StaticVec<const sim::TraitDef*, sim::kTraitSlots> active_traits;
        for (std::uint16_t id : t.traits[i]) {
            if (const sim::TraitDef* trait = catalog.find(id)) {
                active_traits.push_back(trait);
                s.traits.push_back(loc.format(trait->name_key));
                s.trait_explanations.emplace_back(
                    s.traits.back(), "", loc.format(trait->desc_key), std::vector<ui::Explanation>{});
            }
        }

        const auto explain_value =
            [&](const sim::CharacterBreakdown& breakdown, std::string_view label, int displayed) {
                auto explanation = character_explanation(loc, catalog, breakdown, label);
                for (std::size_t n = 0; n < breakdown.terms.size(); ++n) {
                    const auto& source = breakdown.terms[n];
                    if (source.kind != sim::CharacterTermKind::Trait &&
                        source.kind != sim::CharacterTermKind::Multiplier) {
                        continue;
                    }
                    const auto trait = std::ranges::find(active_traits, source.trait, &sim::TraitDef::id);
                    if (trait != active_traits.end()) {
                        auto term = explanation.terms[n];
                        term.label = explanation.label;
                        s.trait_explanations[static_cast<std::size_t>(trait - active_traits.begin())]
                            .terms.push_back(std::move(term));
                    }
                }
                explain_rounding(loc, breakdown.total, displayed, explanation);
                return explanation;
            };

        static_assert(ui::kSkillCount == sim::kSkillCount);
        for (std::size_t skill = 0; skill < sim::kSkillCount; ++skill) {
            const auto breakdown =
                sim::skill_breakdown(world, catalog, character, static_cast<sim::Skill>(skill));
            s.skills[skill] = breakdown.total.round_int();
            auto& explanation = s.skill_explanations[skill];
            explanation = explain_value(breakdown, ui::kSkillKeys[skill], s.skills[skill]);
            explanation.note =
                loc.format("ui.skill.note", {loc::Arg("min", 0), loc::Arg("max", ui::kSkillMax)});
        }
        const auto attribute = [&](sim::CharacterAttribute which,
                                   std::string_view label,
                                   int& displayed,
                                   ui::Explanation& explanation) {
            const auto breakdown = sim::attribute_breakdown(world, catalog, character, which);
            displayed = breakdown.total.round_int();
            explanation = explain_value(breakdown, label, displayed);
            return breakdown.total;
        };
        s.health = health_key(attribute(sim::CharacterAttribute::Health,
                                        "ui.character.condition.health",
                                        s.health_value,
                                        s.health_explanation));
        attribute(
            sim::CharacterAttribute::LoyaltyHead, "ui.character.loyalty", s.loyalty, s.loyalty_explanation);
        attribute(
            sim::CharacterAttribute::Piety, "ui.character.condition.piety", s.piety, s.piety_explanation);
        s.piety_label = "ui.character.piety.personal";
        attribute(sim::CharacterAttribute::Fertility,
                  "ui.character.condition.fertility",
                  s.fertility,
                  s.fertility_explanation);
        const auto stress = attribute(
            sim::CharacterAttribute::Stress, "ui.character.condition.stress", s.stress, s.stress_explanation);
        switch (sim::stress_level(demography, stress)) {
            case sim::StressLevel::Calm:
                s.stress_label = "ui.character.level.low";
                break;
            case sim::StressLevel::Strained:
                s.stress_label = "ui.character.level.high";
                break;
            case sim::StressLevel::Breaking:
                s.stress_label = "ui.character.level.critical";
                break;
        }
    }
    const bool is_head = dynasty.valid() && world.dynasties().head[dynasty.index()] == character;
    if (is_head) {
        s.role = "ui.character.role.head";
    } else if (s.age < 16) {
        s.role = t.sex[i] == sim::Sex::Female ? "ui.character.role.youth_f" : "ui.character.role.youth_m";
    } else {
        s.role = t.sex[i] == sim::Sex::Female ? "ui.character.role.noblewoman" : "ui.character.role.stolnik";
    }

    // Family cards share the recorded links and names of the tree, including archived parents.
    const auto card = [&](const char* kin_key, sim::CharacterId other) {
        ui::RelativeCard c;
        c.name = display_name(other);
        if (live_dynasty && world.is_alive(other)) {
            const auto opinion = world.get_opinion(other, character);
            c.set_opinion(opinion.round_int());
            c.opinion_explanation.label = loc.format("ui.character.opinion.title");
            c.opinion_explanation.note = loc.format(c.opinion_key);
            for (const auto& source : world.opinion_sources(other, character)) {
                c.opinion_explanation.terms.push_back(
                    {opinion_reason_label(loc, source.reason), point_value(source.value, true), {}, {}});
            }
            explain_rounding(loc, opinion, c.opinion, c.opinion_explanation, true);
        }
        c.kinship = loc.format(
            "ui.character.kin_age",
            {loc::Arg("kin", loc.format(kin_key)),
             loc::Arg("age",
                      age_in_years(t.birth_date[other.index()],
                                   world.is_archived(other) ? t.death_date[other.index()] : today))});
        return c;
    };
    if (world.exists(t.father[i])) {
        s.family.push_back(card("ui.character.kin.father", t.father[i]));
    }
    if (world.exists(t.mother[i])) {
        s.family.push_back(card("ui.character.kin.mother", t.mother[i]));
    }
    if (world.exists(t.spouse[i])) {
        const auto spouse = t.spouse[i];
        s.family.push_back(card(t.sex[spouse.index()] == sim::Sex::Female ? "ui.character.kin.wife"
                                                                          : "ui.character.kin.husband",
                                spouse));
    }
    if (world.dynasty_mode()) {
        for (const auto child : sim::kin::children_of(world, character)) {
            s.family.push_back(card(t.sex[child.index()] == sim::Sex::Female ? "ui.character.kin.daughter"
                                                                             : "ui.character.kin.son",
                                    child));
        }
    } else if (dynasty.valid()) {
        for (const sim::CharacterId member : world.members_of(dynasty)) {
            if (member == character) {
                continue;
            }
            const std::size_t m = member.index();
            if (t.father[m] == character || t.mother[m] == character) {
                s.family.push_back(
                    card(t.sex[m] == sim::Sex::Female ? "ui.character.kin.daughter" : "ui.character.kin.son",
                         member));
            }
        }
    }
    s.female = t.sex[i] == sim::Sex::Female;
    const auto house =
        campaign ? campaign_house_name(*campaign, world, dynasty, loc, true) : dynasty_name(dynasty);
    if (!house.empty()) {
        s.dynasty_name = loc.format("ui.character.dynasty_name", {loc::Arg("name", house)});
    }
    if (live_dynasty) {
        s.office = court_office_names(loc, world, character);
        if (world.find_crisis_claim(character) != nullptr) {
            s.claims = loc.format("ui.character.claims.throne");
            if (claim_content != nullptr && claim_content->crisis != nullptr &&
                world.crisis().realm.enabled) {
                s.claims_explanation = claim_explanation(loc, world, character, *claim_content);
            }
        }
        if (world.exists(dynasty)) {
            if (!is_head && world.is_alive(world.dynasties().head[dynasty.index()])) {
                s.standing = "ui.character.standing.member";
            }
            const auto law = world.dynasties().succession_law[dynasty.index()];
            const auto succession = dynasty_succession(world, dynasty, succession_rules);
            s.succession_note = succession_note_key(law);
            const auto candidate =
                std::ranges::find(succession.order, character, &sim::SuccessionCandidate::character);
            if (!is_head) {
                s.succession_explanation.label = loc.format("ui.character.succession.title");
                s.succession_explanation.note = loc.format(s.succession_note);
                if (candidate != succession.order.end()) {
                    s.succession_rank = static_cast<int>(candidate - succession.order.begin()) + 1;
                    s.succession_explanation.value = std::to_string(s.succession_rank);
                    s.succession_explanation.lines.push_back(
                        loc.format(succession_reason_key(candidate->reason)));
                } else {
                    s.succession_explanation.lines.push_back(loc.format("ui.character.succession.unranked"));
                }
            }
            s.heir = succession.winner == character;
            if (s.heir) {
                s.role_title = "ui.character.title.heir";
                s.standing = law == sim::SuccessionLaw::Appointment ? "ui.character.standing.appointed"
                                                                    : "ui.character.standing.first_heir";
                if (s.succession_rank == 1) {
                    s.badge = "ui.character.badge.first_in_line";
                }
                if (law == sim::SuccessionLaw::Majorat && !succession.order.empty() &&
                    succession.order.front().reason == sim::HeirReason::EldestSon) {
                    s.standing_note = "ui.character.standing.majorat_eldest";
                }
            }
        }
    }

    // Relations: kin first, then everybody else alive (capped to keep the list a reasonable size).
    s.relations.clear();
    int number = 0;
    const auto add_relation = [&](sim::CharacterId other, const char* kind_key) {
        const std::string kind = loc.format(kind_key);
        s.relations.push_back(loc.format(
            "ui.character.relation.row",
            {loc::Arg("n", ++number), loc::Arg("name", display_name(other)), loc::Arg("kind", kind)}));
    };
    if (dynasty.valid()) {
        for (const sim::CharacterId member : world.members_of(dynasty)) {
            if (member != character) {
                add_relation(member, "ui.character.relation.kin");
            }
        }
    }
    const std::span<const std::uint8_t> alive = t.ids.alive_flags();
    for (std::size_t other = 0; other < alive.size() && s.relations.size() < 400; ++other) {
        const sim::CharacterId id(static_cast<std::uint32_t>(other));
        if (alive[other] != 1 || id == character || (dynasty.valid() && t.dynasty[other] == dynasty)) {
            continue;
        }
        add_relation(id, "ui.character.relation.acquaintance");
    }
    return s;
}

sim::CharacterId head_for_province(const sim::World& world,
                                   std::size_t map_province,
                                   std::span<const sim::ProvinceId> map_to_world) {
    const sim::ProvinceId province = world_province(world, map_province, map_to_world);
    if (!province.valid()) {
        return sim::CharacterId{};
    }
    const sim::DynastyId owner = world.provinces().owner[province.index()];
    if (!owner.valid() || !world.exists(owner)) {
        return sim::CharacterId{};
    }
    const sim::CharacterId head = world.dynasties().head[owner.index()];
    return (head.valid() && world.is_alive(head)) ? head : sim::CharacterId{};
}

sim::CharacterId pick_character(const sim::World& world, std::uint32_t seed) {
    const std::span<const std::uint8_t> alive = world.characters().ids.alive_flags();
    std::size_t count = 0;
    for (const std::uint8_t a : alive) {
        count += a == 1 ? 1U : 0U;
    }
    if (count == 0) {
        return sim::CharacterId{};
    }
    std::size_t target = hash32(seed) % count;
    for (std::size_t i = 0; i < alive.size(); ++i) {
        if (alive[i] == 1 && target-- == 0) {
            return sim::CharacterId(static_cast<std::uint32_t>(i));
        }
    }
    return sim::CharacterId{};
}

}  // namespace pat::game
