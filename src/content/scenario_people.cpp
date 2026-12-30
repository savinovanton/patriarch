#include "scenario_people.hpp"

#include "pat/content/demography_content.hpp"
#include "pat/content/marriage_content.hpp"
#include "pat/content/names_content.hpp"
#include "pat/content/succession_content.hpp"
#include "pat/content/traits_content.hpp"
#include "pat/core/hash_stream.hpp"
#include "pat/data/demography_schemas.hpp"
#include "pat/data/marriage_schemas.hpp"
#include "pat/data/names_schemas.hpp"
#include "pat/data/succession_schemas.hpp"
#include "pat/sim/conception.hpp"
#include "pat/sim/marriage_check.hpp"
#include "pat/sim/marriage_negotiations.hpp"
#include "pat/sim/marriage_weddings.hpp"
#include "pat/sim/roster_commands.hpp"
#include "pat/sim/succession.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <initializer_list>
#include <set>
#include <tuple>
#include <utility>

#include "typed_accessors.hpp"

namespace pat::content {
namespace {

using data::ContentObject;
using data::ErrorCode;
using data::SourcePos;
using data::Value;
using data::ValueKind;
using sim::Date;

using detail::kFirstScenarioYear;
constexpr int kMinParentAge = 15;
constexpr int kMaxMotherAge = 50;

std::uint32_t person_hash(std::initializer_list<std::string_view> parts) {
    core::HashStream hash;
    for (const auto part : parts) {
        hash.u64(part.size());
        hash.bytes({reinterpret_cast<const unsigned char*>(part.data()), part.size()});
    }
    return static_cast<std::uint32_t>(hash.value());
}

std::optional<sim::Date> person_date(const Value& raw,
                                     sim::Date start,
                                     std::string_view scenario,
                                     std::string_view house,
                                     std::string_view person) {
    if (raw.kind == ValueKind::Date && raw.year >= kFirstScenarioYear &&
        data::is_valid_julian_date(raw.year, raw.month, raw.day)) {
        const auto date = sim::Date::from_ymd(raw.year, raw.month, raw.day);
        return date <= start ? std::optional(date) : std::nullopt;
    }
    if (raw.kind != ValueKind::Int || raw.integer < kFirstScenarioYear || raw.integer > start.year()) {
        return std::nullopt;
    }
    const auto day_offset = static_cast<std::int32_t>(person_hash({scenario, house, person}) % 365U);
    const auto date = sim::Date::from_ymd(static_cast<int>(raw.integer), 1, 1) + day_offset;
    return date <= start ? std::optional(date) : std::nullopt;
}

data::ObjectSchema person_schema() {
    using data::Type;
    data::ObjectSchema education("education");
    education.required("focus", Type::reference("skill"));
    education.required("level", Type::integer(0, sim::kMaxEducationLevel));
    data::ObjectSchema person("p");
    for (const auto* field : {"born",
                              "father",
                              "mother",
                              "spouse",
                              "married",
                              "name",
                              "father_name",
                              "skills",
                              "head",
                              "alive"}) {
        person.optional(field, Type::rules());
    }
    person.optional("age", Type::integer(0));
    person.optional("sex", Type::enumeration({"male", "female"}));
    person.optional("status", Type::enumeration({"legitimate", "illegitimate", "legitimized"}));
    person.optional("traits", Type::list(Type::reference("trait")));
    person.optional("education", Type::block(std::move(education)));
    person.optional("heir", Type::boolean());
    person.optional("historical", Type::boolean());
    person.optional("piety", Type::integer(0, 100));
    return person;
}

const Value* raw_of(const data::TypedBlock& block, std::string_view key) {
    const auto* raw = detail::value_of<data::RulesValue>(block, key);
    return raw == nullptr ? nullptr : &raw->value;
}

std::string qualified_key(const ScenarioHouse& house, const ScenarioPerson& person) {
    return house.key + "." + person.key;
}

class RosterParser {
public:
    RosterParser(const data::ContentRegistry& registry,
                 const ContentObject& manifest,
                 std::span<const ContentObject* const> houses,
                 std::span<const ContentObject* const> branches,
                 ScenarioDefinition& definition,
                 ErrorSink& errors)
        : registry_(registry), manifest_(manifest), houses_(houses), branches_(branches),
          definition_(definition), errors_(errors) {}

    void read() {
        for (std::size_t i = 0; i < houses_.size(); ++i) {
            read_house(*houses_[i], definition_.houses[i]);
        }
        for (const auto* branch : branches_) {
            read_branch(*branch);
        }
        if (definition_.legacy_demo) {
            return;
        }

        struct PersonSource {
            const ScenarioHouse* house;
            const ScenarioPerson* person;
        };
        std::map<std::string, PersonSource, std::less<>> people;
        for (const auto& house : definition_.houses) {
            for (const auto& person : house.people) {
                people.emplace(qualified_key(house, person), PersonSource{&house, &person});
            }
        }
        const auto emperor = people.find(definition_.emperor);
        if (emperor == people.end() || emperor->second.house->dynasty != definition_.crown) {
            errors_.fail(manifest_,
                         detail::field_pos(manifest_, "emperor"),
                         ErrorCode::ScenarioReference,
                         "emperor must refer to a person in the crown's house");
        }
        for (std::size_t i = 0; i < houses_.size(); ++i) {
            const auto& object = *houses_[i];
            for (const auto& person : definition_.houses[i].people) {
                const auto lookup = [&](const std::optional<ScenarioPersonLink>& link,
                                        std::string_view field) -> const ScenarioPerson* {
                    if (!link) {
                        return nullptr;
                    }
                    const auto target = people.find(link->key);
                    if (target == people.end()) {
                        errors_.fail(object,
                                     link->pos,
                                     ErrorCode::ScenarioReference,
                                     std::format("unknown person '{}' in {}", link->key, field));
                        return nullptr;
                    }
                    return target->second.person;
                };
                check_parent(object, person, person.father, lookup(person.father, "father"), sim::Sex::Male);
                check_parent(
                    object, person, person.mother, lookup(person.mother, "mother"), sim::Sex::Female);
                if (const auto* spouse = lookup(person.spouse, "spouse");
                    spouse != nullptr && person.married && spouse->born != sim::kNoDate &&
                    sim::age_years(spouse->born, *person.married) < kMinParentAge) {
                    errors_.fail(object,
                                 person.marriage_pos,
                                 ErrorCode::ScenarioDate,
                                 std::format("married must be at least 15 years after {} was born",
                                             person.spouse->key));
                }
            }
        }
    }

    void read_rules() {
        auto& rules = definition_.people_rules.emplace();
        auto names = build_name_pools(registry_);
        if (names) {
            rules.names = std::move(names).value();
            for (const auto& name : rules.names.given_names) {
                rules.name_ids.push_back(registry_.find(data::kGivenNameKind, name.id)->id);
            }
        } else {
            for (const auto& error : names.error()) {
                errors_.add(error);
            }
        }
        const auto take_rules = [&](auto loaded, auto& target) {
            if (loaded) {
                target = std::move(loaded).value();
            } else {
                for (const auto& error : loaded.error()) {
                    errors_.add(error);
                }
            }
        };
        take_rules(build_trait_catalog(registry_), rules.traits);
        if (const auto* table = registry_.table(data::kDemographyRulesKind);
            table != nullptr && !table->empty()) {
            take_rules(build_demography_rules(registry_), rules.demography);
        }
        if (const auto* table = registry_.table(data::kMarriageRulesKind);
            table != nullptr && !table->empty()) {
            take_rules(build_marriage_rules(registry_), rules.marriage);
        }
        if (const auto* table = registry_.table(data::kSuccessionRulesKind);
            table != nullptr && !table->empty()) {
            take_rules(build_succession_rules(registry_), rules.succession);
        }
        std::vector<std::string_view> dynasties;
        for (const auto& house : definition_.houses) {
            dynasties.push_back(house.dynasty);
        }
        const auto faith = build_marriage_faith(registry_);
        for (const auto key : bind_marriage_faith(faith, dynasties)) {
            rules.faith_by_house.emplace_back(key);
        }
    }

private:
    void read_house(const ContentObject& object, ScenarioHouse& house) {
        if (const auto* card = detail::block_of(house.fields, "card")) {
            const auto* badge = detail::value_of<std::string>(*card, "badge_key");
            const auto* region = detail::value_of<std::string>(*card, "region_key");
            house.card = ScenarioHouseCard{
                .blurb_key = *detail::value_of<std::string>(*card, "blurb_key"),
                .badge_key = badge != nullptr ? std::optional(*badge) : std::nullopt,
                .region_key = region != nullptr ? std::optional(*region) : std::nullopt,
            };
        }
        const auto* people = raw_of(house.fields, "people");
        if (definition_.legacy_demo) {
            if (people != nullptr) {
                errors_.fail(
                    object, people->pos, ErrorCode::ScenarioHead, "the legacy demo must have no people");
            }
            return;
        }
        read_law(object, house);
        if (people == nullptr || people->kind != ValueKind::Block || people->entries.empty()) {
            errors_.fail(object,
                         detail::field_pos(object, "people"),
                         ErrorCode::ScenarioHead,
                         "house must have at least one living member and exactly one adult head");
            return;
        }

        read_people(object, house, *people, false);
    }

    void read_branch(const ContentObject& object) {
        if (definition_.legacy_demo) {
            errors_.fail(object,
                         object.object.pos,
                         ErrorCode::ScenarioHead,
                         "the legacy demo must have no scenario branches");
            return;
        }
        const auto house = std::ranges::find_if(definition_.houses, [&](const ScenarioHouse& candidate) {
            return candidate.key == object.object.id && candidate.file == object.file &&
                   candidate.root == object.root;
        });
        if (house == definition_.houses.end()) {
            errors_.fail(object,
                         object.object.pos,
                         ErrorCode::ScenarioReference,
                         "scenario branch must match a house in the same file");
            return;
        }
        if (house->branch_offset) {
            errors_.fail(object,
                         object.object.pos,
                         ErrorCode::ScenarioReference,
                         "house must have at most one scenario branch");
            return;
        }
        const auto* people = raw_of(object.object.body, "people");
        if (people == nullptr || people->kind != ValueKind::Block || people->entries.empty()) {
            errors_.fail(object,
                         detail::field_pos(object, "people"),
                         ErrorCode::ScenarioHead,
                         "scenario branch must have at least one living member");
            return;
        }
        house->branch_offset = house->people.size();
        read_people(object, *house, *people, true);
    }

    void read_people(const ContentObject& object, ScenarioHouse& house, const Value& people, bool branch) {
        std::set<std::string> keys;
        for (const auto& person : house.people) {
            keys.insert(person.key);
        }
        int heads = 0;
        int heirs = 0;
        for (const auto& entry : people.entries) {
            if (entry.key_kind != ValueKind::Ident || entry.key != "p" || !entry.label ||
                entry.label->empty() || entry.label->find('.') != std::string::npos ||
                entry.op != data::Op::Eq || entry.value.kind != ValueKind::Block) {
                errors_.fail(object, entry.pos, ErrorCode::ScenarioReference, "expected p \"key\" { ... }");
                continue;
            }
            if (!keys.insert(*entry.label).second) {
                errors_.fail(object,
                             entry.pos,
                             ErrorCode::ScenarioReference,
                             std::format("duplicate person '{}.{}'", house.key, *entry.label));
                continue;
            }
            auto& person = house.people.emplace_back();
            read_person(object, house, entry, person);
            if (branch && (person.head || person.heir)) {
                errors_.fail(object,
                             person.pos,
                             ErrorCode::ScenarioHead,
                             "scenario branch cannot introduce a head or heir");
            }
            if (person.head) {
                ++heads;
            }
            if (person.heir && (++heirs > 1 || person.head)) {
                errors_.fail(object,
                             person.heir_pos,
                             ErrorCode::ScenarioHead,
                             person.head ? "the head cannot also be the heir"
                                         : "house has more than one heir");
            }
        }
        if (!branch && heads != 1) {
            errors_.fail(
                object, people.pos, ErrorCode::ScenarioHead, "house must have exactly one head = yes");
        }
    }

    void read_law(const ContentObject& object, ScenarioHouse& house) {
        if (const auto* key = detail::value_of<std::string>(house.fields, "succession_law")) {
            const std::string_view name = *key == "primogeniture" ? "majorat" : std::string_view(*key);
            const auto law = std::ranges::find(data::kSuccessionLaws, name);
            if (law == data::kSuccessionLaws.end()) {
                errors_.fail(object,
                             detail::field_pos(object, "succession_law"),
                             ErrorCode::ScenarioHead,
                             std::format("unknown succession law '{}'", *key));
            } else {
                house.succession_law = static_cast<sim::SuccessionLaw>(law - data::kSuccessionLaws.begin());
            }
        }
    }

    void read_person(const ContentObject& object,
                     const ScenarioHouse& house,
                     const data::Entry& entry,
                     ScenarioPerson& person) {
        const auto parsed = data::validate_object(schema_, entry);
        for (const auto& error : parsed.errors) {
            errors_.fail(object, error.pos, error.code, error.message);
        }
        const auto& fields = parsed.object.body;
        person.key = *entry.label;
        person.pos = entry.pos;
        if (const auto* sex = detail::value_of<data::EnumValue>(fields, "sex")) {
            person.sex = static_cast<sim::Sex>(sex->index);
        }
        if (const auto* status = detail::value_of<data::EnumValue>(fields, "status")) {
            person.status = static_cast<sim::Legitimacy>(status->index);
        }
        if (const auto* head = raw_of(fields, "head")) {
            if (head->kind != ValueKind::Bool) {
                errors_.fail(object, head->pos, ErrorCode::ScenarioHead, "head must be yes or no");
            } else {
                person.head = head->integer != 0;
            }
        }
        if (const auto* alive = raw_of(fields, "alive");
            alive != nullptr && (alive->kind != ValueKind::Bool || alive->integer == 0)) {
            errors_.fail(object,
                         alive->pos,
                         ErrorCode::ScenarioHead,
                         "scenario people must be alive at the start date");
        }
        if (const auto* heir = fields.find("heir")) {
            person.heir = *heir->get_if<bool>();
            person.heir_pos = heir->pos;
        }
        if (const auto* historical = detail::value_of<bool>(fields, "historical")) {
            person.historical = *historical;
        }
        if (const auto* piety = detail::value_of<std::int64_t>(fields, "piety")) {
            person.piety = core::Fixed32::from_int(static_cast<std::int32_t>(*piety));
        }

        person.father = read_link(object, house, fields, "father");
        person.mother = read_link(object, house, fields, "mother");
        person.spouse = read_link(object, house, fields, "spouse");
        read_dates(object, house, fields, person);

        read_name(object, raw_of(fields, "name"), person.sex, true, person.name);
        read_name(object, raw_of(fields, "father_name"), sim::Sex::Male, false, person.father_name);
        if (!person.father && person.father_name.empty() && raw_of(fields, "father_name") == nullptr) {
            errors_.fail(object,
                         person.pos,
                         ErrorCode::ScenarioName,
                         "a person without a living father needs father_name to derive the patronymic");
        }
        if (person.historical && (person.name.empty() || raw_of(fields, "born") == nullptr ||
                                  raw_of(fields, "born")->kind != ValueKind::Date)) {
            errors_.fail(object,
                         person.pos,
                         ErrorCode::ScenarioName,
                         "a historical person needs an explicit name and full birth date");
        }
        if (const auto* skills = raw_of(fields, "skills")) {
            read_skills(object, *skills, person);
        }
        if (const auto* traits = detail::list_of(fields, "traits")) {
            read_traits(object, *traits, fields.find("traits")->pos, person);
        }
        if (const auto* education = detail::block_of(fields, "education")) {
            if (const auto* focus = detail::value_of<data::RefValue>(*education, "focus")) {
                if (const auto slot = skill_slot(object, focus->id, education->find("focus")->pos)) {
                    person.education.focus = static_cast<std::uint8_t>(*slot + 1);
                }
            }
            person.education.level = static_cast<std::uint8_t>(detail::int_of(*education, "level"));
        }
    }

    std::optional<ScenarioPersonLink> read_link(const ContentObject& object,
                                                const ScenarioHouse& house,
                                                const data::TypedBlock& fields,
                                                std::string_view field) {
        const auto* raw = raw_of(fields, field);
        if (raw == nullptr) {
            return std::nullopt;
        }
        std::string_view key;
        if (raw->kind == ValueKind::Ident || raw->kind == ValueKind::String) {
            key = raw->text;
        } else if (raw->kind == ValueKind::Ref && data::ref_prefix(*raw) == "person") {
            key = data::ref_name(*raw);
        }
        if (key.empty()) {
            errors_.fail(object,
                         raw->pos,
                         ErrorCode::ScenarioReference,
                         std::format("{} must refer to a person", field));
            return std::nullopt;
        }
        return ScenarioPersonLink{key.find('.') == std::string_view::npos ? house.key + "." + std::string(key)
                                                                          : std::string(key),
                                  raw->pos};
    }

    void read_dates(const ContentObject& object,
                    const ScenarioHouse& house,
                    const data::TypedBlock& fields,
                    ScenarioPerson& person) {
        const auto* born = raw_of(fields, "born");
        const auto* age = detail::value_of<std::int64_t>(fields, "age");
        const auto start = definition_.start_date;
        std::optional<Date> birthday;
        if (born != nullptr) {
            birthday = person_date(*born, start, definition_.key, house.key, person.key);
            if (age != nullptr) {
                errors_.fail(object,
                             fields.find("age")->pos,
                             ErrorCode::ScenarioDate,
                             "use either born or age for the birth date");
            }
        } else if (age != nullptr && *age <= start.year() - kFirstScenarioYear) {
            const auto year = start.year() - static_cast<int>(*age);
            const auto day = std::min(start.day(), Date::days_in_month(year, start.month()));
            birthday = Date::from_ymd(year, start.month(), day);
        }
        if (birthday) {
            person.born = *birthday;
        } else {
            errors_.fail(object,
                         born != nullptr ? born->pos : person.pos,
                         ErrorCode::ScenarioDate,
                         "born must be a Julian date, year or age in [1600-01-01, start_date]");
        }
        if (person.head && birthday &&
            sim::age_years(*birthday, start) < sim::SuccessionRules::defaults().adult_age) {
            errors_.fail(object,
                         raw_of(fields, "head")->pos,
                         ErrorCode::ScenarioHead,
                         "head must be adult at the start date");
        }

        const auto* married = raw_of(fields, "married");
        if ((married != nullptr) != person.spouse.has_value()) {
            errors_.fail(object,
                         married != nullptr ? married->pos : person.spouse->pos,
                         ErrorCode::ScenarioMarriage,
                         "spouse and married must be specified together");
        }
        if (married == nullptr) {
            return;
        }
        person.marriage_pos = married->pos;
        // A reciprocal declaration with the same year resolves to the same Julian date.
        const auto own_key = qualified_key(house, person);
        const std::string_view key =
            person.spouse && person.spouse->key < own_key ? person.spouse->key : own_key;
        const auto dot = key.find('.');
        person.married =
            person_date(*married, start, definition_.key, key.substr(0, dot), key.substr(dot + 1));
        if (!person.married) {
            errors_.fail(object,
                         married->pos,
                         ErrorCode::ScenarioDate,
                         "married must be a Julian date or year in [1600-01-01, start_date]");
        } else if (birthday && sim::age_years(*birthday, *person.married) < kMinParentAge) {
            errors_.fail(object,
                         married->pos,
                         ErrorCode::ScenarioDate,
                         "married must be at least 15 years after born");
        }
    }

    void read_name(
        const ContentObject& object, const Value* raw, sim::Sex sex, bool allow_auto, std::string& output) {
        if (raw == nullptr || (allow_auto && raw->kind == ValueKind::Ident && raw->text == "auto")) {
            return;
        }
        std::string_view id;
        if (raw->kind == ValueKind::Ident || raw->kind == ValueKind::String) {
            id = raw->text;
        } else if (raw->kind == ValueKind::Ref &&
                   (data::ref_prefix(*raw) == "name" || data::ref_prefix(*raw) == data::kGivenNameKind)) {
            id = data::ref_name(*raw);
        }
        if (id.empty()) {
            errors_.fail(
                object, raw->pos, ErrorCode::ScenarioName, "expected an id from the given-name pool");
            return;
        }
        const auto* entry = registry_.find(data::kGivenNameKind, id);
        if (entry == nullptr) {
            errors_.fail(
                object, raw->pos, ErrorCode::ScenarioReference, std::format("unknown name '{}'", raw->text));
        } else if (detail::enum_index_of(*entry, "sex") != static_cast<std::size_t>(sex)) {
            errors_.fail(object,
                         raw->pos,
                         ErrorCode::ScenarioName,
                         std::format("name '{}' has the wrong sex", raw->text));
        } else {
            output = id;
        }
    }

    std::optional<std::size_t> skill_slot(const ContentObject& object, std::string_view key, SourcePos pos) {
        const auto* skill = registry_.find("skill", key);
        if (skill != nullptr) {
            const auto slot = detail::int_of(skill->object.body, "slot");
            if (slot >= 0 && static_cast<std::size_t>(slot) < sim::kSkillCount) {
                return static_cast<std::size_t>(slot);
            }
        }
        errors_.fail(object, pos, ErrorCode::ScenarioReference, std::format("unknown skill '{}'", key));
        return std::nullopt;
    }

    void read_skills(const ContentObject& object, const Value& raw, ScenarioPerson& person) {
        if (raw.kind == ValueKind::Ident && raw.text == "auto") {
            return;
        }
        data::ObjectSchema schema("skills");
        schema.required("skills",
                        data::Type::map(data::Type::fixed32(
                            core::Fixed64::zero(), core::Fixed64::from_int(sim::kSkillMax.to_int()))));
        data::Value container;
        container.kind = ValueKind::Block;
        container.pos = raw.pos;
        container.entries.push_back({ValueKind::Ident, "skills", std::nullopt, data::Op::Eq, raw.pos, raw});
        const auto decoded = data::validate_object(
            schema, {ValueKind::Ident, "skills", person.key, data::Op::Eq, raw.pos, std::move(container)});
        for (const auto& error : decoded.errors) {
            errors_.fail(object, error.pos, error.code, error.message);
        }
        auto& values = person.skills.emplace();
        if (const auto* fields = detail::value_of<data::TypedMap>(decoded.object.body, "skills")) {
            for (const auto& field : fields->entries) {
                if (const auto slot = skill_slot(object, field.name, field.pos)) {
                    values[*slot] = *field.value.get_if<core::Fixed32>();
                }
            }
        }
    }

    void read_traits(const ContentObject& object,
                     const data::TypedList& traits,
                     SourcePos pos,
                     ScenarioPerson& person) {
        if (traits.size() > sim::kTraitSlots) {
            errors_.fail(object, pos, ErrorCode::ValueOutOfRange, "too many traits");
            return;
        }
        auto& slots = person.traits.emplace();
        for (std::size_t i = 0; i < traits.size(); ++i) {
            const auto& id = traits[i].get_if<data::RefValue>()->id;
            const auto* trait = registry_.find("trait", id);
            if (trait == nullptr) {
                errors_.fail(object,
                             traits[i].pos,
                             ErrorCode::ScenarioReference,
                             std::format("unknown scenario reference 'trait:{}'", id));
            } else {
                slots[i] = static_cast<std::uint16_t>(detail::int_of(trait->object.body, "slot"));
            }
        }
        std::ranges::sort(slots.begin(), slots.begin() + static_cast<std::ptrdiff_t>(traits.size()));
    }

    void check_parent(const ContentObject& object,
                      const ScenarioPerson& child,
                      const std::optional<ScenarioPersonLink>& link,
                      const ScenarioPerson* parent,
                      sim::Sex sex) {
        if (parent == nullptr) {
            return;
        }
        const std::string_view role = sex == sim::Sex::Male ? "father" : "mother";
        if (parent->sex != sex) {
            errors_.fail(object,
                         link->pos,
                         ErrorCode::ScenarioParent,
                         std::format("{} '{}' has the wrong sex", role, link->key));
        }
        if (parent->born == sim::kNoDate || child.born == sim::kNoDate) {
            return;
        }
        const auto age = sim::age_years(parent->born, child.born);
        if (age < kMinParentAge) {
            errors_.fail(
                object,
                link->pos,
                ErrorCode::ScenarioParent,
                std::format(
                    "{} '{}' must be at least {} when the child is born", role, link->key, kMinParentAge));
        } else if (sex == sim::Sex::Female && age >= kMaxMotherAge) {
            errors_.fail(object,
                         link->pos,
                         ErrorCode::ScenarioParent,
                         std::format("mother '{}' must be younger than {} when the child is born",
                                     link->key,
                                     kMaxMotherAge));
        }
    }

    const data::ContentRegistry& registry_;
    const ContentObject& manifest_;
    std::span<const ContentObject* const> houses_;
    std::span<const ContentObject* const> branches_;
    ScenarioDefinition& definition_;
    ErrorSink& errors_;
    const data::ObjectSchema schema_ = person_schema();
};

class PeopleBuilder {
public:
    PeopleBuilder(const ScenarioDefinition& definition, std::uint64_t seed)
        : definition_(definition), rules_(*definition.people_rules),
          setup_{sim::World(definition.start_date, seed), {}, {}, {}} {
        command_content_.traits = &rules_.traits;
        command_content_.marriage = &rules_.marriage;
        command_content_.succession = &rules_.succession;
    }

    ScenarioPeopleResult build() {
        if (!setup_.world.enable_dynasty_mode()) {
            return ScenarioPeopleResult::err(
                {{0, {}, definition_.file, {{1, 1}, ErrorCode::ScenarioHead, "cannot enter dynasty mode"}}});
        }
        for (std::size_t i = 0; i < definition_.houses.size(); ++i) {
            const auto& house = definition_.houses[i];
            const auto dynasty = setup_.world.create_dynasty(house.dynasty_name);
            setup_.dynasties.emplace(house.dynasty, dynasty);
            setup_.world.set_dynasty_succession_law(dynasty, house.succession_law);
            for (const auto& person : house.people) {
                people_.push_back({i, &person, {}, 0, {}});
            }
        }
        std::ranges::sort(people_, [](const PersonRow& a, const PersonRow& b) {
            return std::tuple(a.house, a.person->born.year(), std::string_view(a.person->key)) <
                   std::tuple(b.house, b.person->born.year(), std::string_view(b.person->key));
        });
        for (std::size_t i = 0; i < people_.size(); ++i) {
            const auto& row = people_[i];
            by_key_.emplace(qualified_key(house_of(row), *row.person), i);
        }
        create_people();
        const auto weddings = marry_people();
        set_heads_and_heirs();
        if (!errors_.empty()) {
            return ScenarioPeopleResult::err(std::move(errors_));
        }

        for (const auto& wedding : weddings) {
            const auto& [a, b] = wedding;
            const auto first = setup_.world.dynasties().head[people_[a].house];
            const auto second = setup_.world.dynasties().head[people_[b].house];
            const auto points = rules_.marriage.consequences.married_into_opinion;
            sim::add_family_head_opinion(setup_.world, first, second, points, sim::kOpinionReasonMarriedInto);
            sim::add_family_head_opinion(setup_.world, second, first, points, sim::kOpinionReasonMarriedInto);
        }
        return ScenarioPeopleResult::ok(std::move(setup_));
    }

private:
    struct PersonRow {
        std::size_t house;
        const ScenarioPerson* person;
        sim::CharacterId id;
        std::size_t pending_parents;
        std::vector<std::size_t> children;
    };

    struct Wedding {
        Date date;
        std::size_t declared_by;
    };

    const ScenarioHouse& house_of(const PersonRow& row) const { return definition_.houses[row.house]; }

    void fail(const PersonRow& row, SourcePos pos, ErrorCode code, std::string message) {
        const auto& house = house_of(row);
        errors_.push_back({house.root, house.source, house.file, {pos, code, std::move(message)}});
    }

    template <class Payload>
    bool
    issue(const PersonRow& row, SourcePos pos, ErrorCode code, sim::DynastyId actor, const Payload& payload) {
        const auto verdict = sim::roster::validate(setup_.world, actor, payload, command_content_);
        if (!verdict) {
            const auto& error = verdict.error();
            fail(row,
                 pos,
                 code,
                 std::format("{} rejected ({}): {}",
                             sim::roster::name(payload),
                             sim::to_string(error.reason),
                             error.detail));
            return false;
        }
        (void)sim::roster::apply(setup_.world, actor, payload, command_content_);
        setup_.log.push_back({actor, payload});
        return true;
    }

    PersonRow* find(const std::optional<ScenarioPersonLink>& link) {
        if (!link) {
            return nullptr;
        }
        const auto found = by_key_.find(link->key);
        return found == by_key_.end() ? nullptr : &people_[found->second];
    }

    void create_people() {
        std::set<std::size_t> ready;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            auto& row = people_[i];
            for (const auto* link : {&row.person->father, &row.person->mother}) {
                if (auto* parent = find(*link)) {
                    parent->children.push_back(i);
                    ++row.pending_parents;
                }
            }
            if (row.pending_parents == 0) {
                ready.insert(i);
            }
        }
        while (!ready.empty()) {
            const auto next = *ready.begin();
            ready.erase(ready.begin());
            auto& row = people_[next];
            create_person(row);
            for (const auto child : row.children) {
                if (--people_[child].pending_parents == 0) {
                    ready.insert(child);
                }
            }
        }
        for (const auto& row : people_) {
            if (row.pending_parents != 0) {
                fail(row, row.person->pos, ErrorCode::ScenarioParent, "cyclic or unresolved parent order");
            }
        }
    }

    void create_person(PersonRow& row) {
        const auto& person = *row.person;
        const auto& house = house_of(row);
        const auto resolve_parent = [&](const std::optional<ScenarioPersonLink>& link) {
            const auto* parent = find(link);
            if (link && (parent == nullptr || !parent->id.valid())) {
                fail(row,
                     link->pos,
                     ErrorCode::ScenarioParent,
                     std::format("parent '{}' was not created", link->key));
            }
            return parent == nullptr ? sim::CharacterId{} : parent->id;
        };
        sim::CharacterInit init;
        init.dynasty = setup_.dynasties.at(house.dynasty);
        init.birth_date = person.born;
        init.sex = person.sex;
        init.father = resolve_parent(person.father);
        init.mother = resolve_parent(person.mother);
        init.legitimacy = person.status;
        init.education = person.education;
        init.piety = person.piety.value_or(core::Fixed32::zero());
        if ((person.father && !init.father.valid()) || (person.mother && !init.mother.valid())) {
            return;
        }

        auto& rng = setup_.world.rng().stream("scenario.people", person_hash({house.key, person.key}));
        const auto& characters = setup_.world.characters();
        const auto age = sim::age_years(person.born, definition_.start_date);
        const auto name_id_of = [&](sim::CharacterId id) -> std::string_view {
            if (!id.valid()) {
                return {};
            }
            const auto found = std::ranges::find(rules_.name_ids, characters.name[id.index()]);
            if (found == rules_.name_ids.end()) {
                return {};
            }
            return rules_.names.given_names[static_cast<std::size_t>(found - rules_.name_ids.begin())].id;
        };
        std::size_t name = sim::kNoName;
        if (person.name.empty()) {
            sim::NamingContext naming(person.sex);
            const bool male = person.sex == sim::Sex::Male;
            const auto parent = male ? init.father : init.mother;
            naming.parent_name = name_id_of(parent);
            if (parent.valid()) {
                naming.grandparent_name =
                    name_id_of(male ? characters.father[parent.index()] : characters.mother[parent.index()]);
                if (naming.grandparent_name.empty()) {
                    const auto* parent_def = find(male ? person.father : person.mother);
                    if (male && parent_def != nullptr) {
                        naming.grandparent_name = parent_def->person->father_name;
                    }
                }
            } else if (male) {
                naming.parent_name = person.father_name;
            }
            name = sim::choose_given_name(rules_.names, rng, naming);
        } else if (const auto* explicit_name = sim::find_given_name(rules_.names, person.name)) {
            name = static_cast<std::size_t>(explicit_name - rules_.names.given_names.data());
        }
        if (name >= rules_.name_ids.size()) {
            fail(row, person.pos, ErrorCode::ScenarioName, "no given name for the person");
            return;
        }
        init.name = rules_.name_ids[name];
        init.portrait =
            sim::choose_portrait(rules_.names, rng, person.sex, sim::life_stage(rules_.demography, age));
        init.skills = person.skills
                          ? *person.skills
                          : sim::inherit_skills(rules_.demography, characters, init.mother, init.father, rng);
        init.traits = person.traits
                          ? *person.traits
                          : sim::inherit_traits(&rules_.traits, characters, init.mother, init.father, rng);
        const auto next = characters.ids.capacity();
        if (issue(row, person.pos, ErrorCode::ScenarioParent, {}, sim::cmd::CreatePerson{init})) {
            row.id = sim::CharacterId(static_cast<std::uint32_t>(next));
            setup_.people.emplace(qualified_key(house, person), row.id);
        }
    }

    using Pair = std::pair<std::size_t, std::size_t>;

    std::vector<Pair> marry_people() {
        std::map<Pair, Wedding> by_pair;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            const auto& row = people_[i];
            const auto& person = *row.person;
            if (!person.spouse || !person.married) {
                continue;
            }
            const auto* spouse = find(person.spouse);
            if (spouse == nullptr || !row.id.valid() || !spouse->id.valid()) {
                fail(row, person.spouse->pos, ErrorCode::ScenarioMarriage, "one spouse was not created");
                continue;
            }
            const auto j = static_cast<std::size_t>(spouse - people_.data());
            const Pair pair = std::minmax(i, j);
            const auto [stored, inserted] = by_pair.try_emplace(pair, Wedding{*person.married, i});
            if (!inserted && *person.married != stored->second.date) {
                fail(row,
                     person.marriage_pos,
                     ErrorCode::ScenarioMarriage,
                     "reciprocal spouses must agree on the wedding date");
            }
        }

        std::vector<std::pair<Pair, Wedding>> ordered(by_pair.begin(), by_pair.end());
        std::ranges::sort(ordered, [](const auto& a, const auto& b) {
            return std::tie(a.second.date, a.first) < std::tie(b.second.date, b.first);
        });
        std::vector<std::string_view> house_faith(rules_.faith_by_house.begin(), rules_.faith_by_house.end());
        const sim::FaithPolicy faith(house_faith);

        std::vector<Pair> married;
        for (const auto& [pair, wedding] : ordered) {
            if (marry(pair, wedding, faith)) {
                married.push_back(pair);
            }
        }
        return married;
    }

    bool marry(Pair pair, const Wedding& wedding, const sim::FaithPolicy& faith) {
        const auto& first = people_[pair.first];
        const auto& second = people_[pair.second];
        const bool first_male = first.person->sex == sim::Sex::Male;
        const auto& groom = first_male ? first : second;
        const auto& bride = first_male ? second : first;
        const auto& declared = people_[wedding.declared_by];
        auto& world = setup_.world;
        sim::MarriageCheckOptions options;
        options.wedding_date = wedding.date;
        const auto denials = sim::check_marriage(world, rules_.marriage, groom.id, bride.id, options, &faith);
        for (const auto denial : denials) {
            fail(declared,
                 declared.person->spouse->pos,
                 ErrorCode::ScenarioMarriage,
                 std::format("wedding to '{}': {} ({})",
                             declared.person->spouse->key,
                             sim::marriage_denial_key(denial),
                             static_cast<std::uint16_t>(denial)));
        }
        if (!denials.empty() || !issue(declared,
                                       declared.person->spouse->pos,
                                       ErrorCode::ScenarioMarriage,
                                       {},
                                       sim::cmd::Marry{groom.id, bride.id})) {
            return false;
        }
        sim::family::Marriage marriage;
        marriage.groom = groom.id;
        marriage.bride = bride.id;
        marriage.groom_house = world.characters().dynasty[groom.id.index()];
        marriage.bride_house = world.characters().dynasty[bride.id.index()];
        marriage.wedding = wedding.date;
        if (!world.create_family_marriage(marriage)) {
            fail(declared,
                 declared.person->marriage_pos,
                 ErrorCode::ScenarioMarriage,
                 "cannot store the dated marriage record");
            return false;
        }
        return true;
    }

    void set_heads_and_heirs() {
        for (const auto& row : people_) {
            if (row.person->head && row.id.valid()) {
                issue(row,
                      row.person->pos,
                      ErrorCode::ScenarioHead,
                      {},
                      sim::cmd::SetDynastyHead{setup_.dynasties.at(house_of(row).dynasty), row.id});
            }
        }
        const auto& world = setup_.world;
        for (const auto& row : people_) {
            if (!row.person->heir || !row.id.valid()) {
                continue;
            }
            const auto dynasty = setup_.dynasties.at(house_of(row).dynasty);
            if (house_of(row).succession_law == sim::SuccessionLaw::Appointment) {
                // The existing succession command identifies the affected house through its actor.
                issue(row,
                      row.person->heir_pos,
                      ErrorCode::ScenarioHead,
                      dynasty,
                      sim::cmd::SetHeir{row.id, {}});
            } else {
                const auto head = world.dynasties().head[dynasty.index()];
                if (sim::resolve_successor(world, rules_.succession, dynasty, head).lawful_heir != row.id) {
                    fail(row,
                         row.person->heir_pos,
                         ErrorCode::ScenarioHead,
                         "declared heir is not the lawful heir under the house's succession law");
                }
            }
        }
    }

    const ScenarioDefinition& definition_;
    const ScenarioPeopleRules& rules_;
    ScenarioPeopleSetup setup_;
    sim::CommandContent command_content_;
    std::vector<PersonRow> people_;
    std::map<std::string, std::size_t, std::less<>> by_key_;
    std::vector<data::LoadError> errors_;
};

}  // namespace

void detail::read_scenario_people(const data::ContentRegistry& registry,
                                  const ContentObject& manifest,
                                  std::span<const ContentObject* const> houses,
                                  std::span<const ContentObject* const> branches,
                                  ScenarioDefinition& definition,
                                  ErrorSink& errors) {
    RosterParser parser(registry, manifest, houses, branches, definition, errors);
    parser.read();
    if (!definition.legacy_demo && errors.empty()) {
        parser.read_rules();
    }
}

ScenarioPeopleResult detail::build_population(const ScenarioDefinition& definition, std::uint64_t seed) {
    if (!definition.people_rules || definition.legacy_demo) {
        return ScenarioPeopleResult::err(
            {{0, {}, definition.file, {{1, 1}, ErrorCode::ScenarioHead, "no scenario people to build"}}});
    }
    return PeopleBuilder(definition, seed).build();
}

}  // namespace pat::content
