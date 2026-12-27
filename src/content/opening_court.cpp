#include "opening_court.hpp"

#include "pat/content/court_content.hpp"
#include "pat/data/court_schemas.hpp"
#include "pat/data/scenario_schemas.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/invariants.hpp"
#include "pat/sim/court_text.hpp"
#include "pat/sim/marriage_envoy.hpp"

#include <algorithm>
#include <format>
#include <limits>
#include <optional>
#include <utility>

#include "opening_economy.hpp"
#include "scenario_command.hpp"
#include "typed_accessors.hpp"

namespace pat::content::detail {
namespace {

class ScenarioEmperor final : public sim::EmperorSource {
public:
    ScenarioEmperor(sim::CharacterId emperor, sim::DynastyId crown) : emperor_(emperor), crown_(crown) {}

    sim::CharacterId current(const sim::World& world) const override {
        return world.is_alive(emperor_) ? emperor_ : sim::family_acting_head(world, crown_);
    }

private:
    sim::CharacterId emperor_;
    sim::DynastyId crown_;
};

bool court_record(const data::ContentObject* object) {
    return object->object.kind == data::kOfficeAssignKind || object->object.kind == data::kOfficeSeatKind;
}

const sim::OfficeDef& office_type(const data::ContentRegistry& registry,
                                  const sim::CourtRules& rules,
                                  const data::ContentObject& object) {
    const auto& id = value_of<data::RefValue>(object.object.body, "type")->id;
    const auto& office = *registry.find(data::kOfficeKind, id);
    return *rules.find_office(static_cast<sim::court::OfficeTypeId>(i32_of(office, "slot")));
}

std::optional<OpeningCourt::Seat> read_assignment_seat(OpeningCourt::Seat seat,
                                                       const sim::OfficeDef& office,
                                                       const data::ContentObject& object,
                                                       ErrorSink& errors) {
    const auto* field = value_of<data::RulesValue>(object.object.body, "locus");
    const auto* locus = field != nullptr ? &field->value : nullptr;
    if (office.seats.rule == sim::SeatRule::Fixed) {
        if (locus == nullptr) {
            return seat;
        }
        if (locus->kind == data::ValueKind::Int && locus->integer >= 0 &&
            locus->integer <= std::numeric_limits<std::uint32_t>::max()) {
            seat.locus = static_cast<std::uint32_t>(locus->integer);
            return seat;
        }
        errors.fail(object,
                    locus->pos,
                    data::ErrorCode::ScenarioOffice,
                    "a fixed office needs a nonnegative integer locus");
    } else if (locus != nullptr && locus->kind == data::ValueKind::Ref &&
               data::ref_prefix(*locus) == "province") {
        seat.locus = std::string(data::ref_name(*locus));
        return seat;
    } else {
        errors.fail(object,
                    seat.location.diagnostic.pos,
                    data::ErrorCode::ScenarioOffice,
                    "a regional office needs a province:key locus");
    }
    return std::nullopt;
}

void add_error(std::vector<data::LoadError>& errors,
               const OpeningCourt::Seat& seat,
               data::SourcePos pos,
               data::ErrorCode code,
               std::string message) {
    auto error = seat.location;
    error.diagnostic = {pos, code, std::move(message)};
    errors.push_back(std::move(error));
}

std::optional<std::uint32_t> resolve_locus(const OpeningCourt::Seat& seat,
                                           const OpeningProvinces& provinces,
                                           std::vector<data::LoadError>& errors) {
    if (const auto* fixed = std::get_if<std::uint32_t>(&seat.locus)) {
        return *fixed;
    }
    const auto& province = std::get<std::string>(seat.locus);
    const auto found = provinces.find(province);
    if (found != provinces.end()) {
        return found->second.value();
    }
    add_error(errors,
              seat,
              seat.location.diagnostic.pos,
              data::ErrorCode::ScenarioReference,
              std::format("unknown scenario province '{}'", province));
    return std::nullopt;
}

void issue(ScenarioPeopleSetup& setup,
           sim::Command command,
           const sim::CommandContent& content,
           const OpeningCourt::Seat& seat,
           data::SourcePos pos,
           std::vector<data::LoadError>& errors) {
    const auto type = sim::type_of(command);
    if (const auto result = issue_scenario_command(setup, std::move(command), content); !result) {
        const auto& error = result.error();
        const auto denial = static_cast<sim::CourtDenial>(error.code);
        if (denial == sim::CourtDenial::NoSuchSeat || denial == sim::CourtDenial::SeatOccupied ||
            denial == sim::CourtDenial::DateWindowClosed) {
            pos = seat.location.diagnostic.pos;
        }
        add_error(
            errors,
            seat,
            pos,
            data::ErrorCode::ScenarioOffice,
            std::format(
                "{} rejected ({}): {}", sim::to_string(type), sim::to_string(error.reason), error.detail));
    }
}

}  // namespace

std::shared_ptr<const sim::EmperorSource> opening_emperor(const ScenarioDefinition& definition,
                                                          const ScenarioPeopleSetup& setup) {
    const auto crown = setup.dynasties.find(definition.crown);
    const auto emperor = setup.people.find(definition.emperor);
    if (crown == setup.dynasties.end() || emperor == setup.people.end()) {
        return {};
    }
    return std::make_shared<const ScenarioEmperor>(emperor->second, crown->second);
}

void read_opening_court(const data::ContentRegistry& registry,
                        std::span<const data::ContentObject* const> domains,
                        const ScenarioDefinition& definition,
                        OpeningCourt& court,
                        ErrorSink& errors) {
    if (std::ranges::none_of(domains, court_record)) {
        return;
    }
    if (definition.legacy_demo) {
        for (const auto* object : domains) {
            if (court_record(object)) {
                errors.fail(*object,
                            object->object.pos,
                            data::ErrorCode::ScenarioOffice,
                            "opening court records require a dynasty scenario");
            }
        }
        return;
    }
    auto rules = build_court_rules(registry);
    if (!rules) {
        for (auto& error : rules.error()) {
            errors.add(std::move(error));
        }
        return;
    }
    court.rules = std::move(rules).value();

    for (const auto* object : domains) {
        if (!court_record(object)) {
            continue;
        }
        const bool vacant = object->object.kind == data::kOfficeSeatKind;
        const auto& body = object->object.body;
        const auto& office = office_type(registry, court.rules, *object);
        const auto locus_pos = field_pos(*object, vacant ? "province" : "locus");
        OpeningCourt::Seat seat{office.slot,
                                std::uint32_t{0},
                                {object->root,
                                 registry.root_name(object->root),
                                 object->file,
                                 {locus_pos, data::ErrorCode::ScenarioOffice, {}}}};
        if (vacant) {
            if (office.seats.rule != sim::SeatRule::Listed ||
                office.appointer != sim::OfficeAppointer::Emperor) {
                errors.fail(*object,
                            field_pos(*object, "type"),
                            data::ErrorCode::ScenarioOffice,
                            "office_seat requires a listed office filled by the emperor");
                continue;
            }
            seat.locus = value_of<data::RefValue>(body, "province")->id;
            court.vacancies.push_back(std::move(seat));
            continue;
        }

        const auto& holder = value_of<data::RulesValue>(body, "holder")->value;
        if (holder.kind != data::ValueKind::Ref || data::ref_prefix(holder) != "person") {
            errors.fail(*object,
                        holder.pos,
                        data::ErrorCode::ScenarioReference,
                        "holder must be a person:house.key reference");
            continue;
        }
        auto assignment_seat = read_assignment_seat(std::move(seat), office, *object, errors);
        if (!assignment_seat) {
            continue;
        }
        const auto* exceptional = value_of<bool>(body, "exceptional");
        court.assignments.push_back({std::move(*assignment_seat),
                                     {std::string(data::ref_name(holder)), holder.pos},
                                     exceptional != nullptr && *exceptional});
    }
}

std::vector<data::LoadError> install_opening_court(const OpeningCourt& court,
                                                   ScenarioPeopleSetup& setup,
                                                   const OpeningProvinces& provinces,
                                                   const ScenarioDefinition& definition) {
    if (court.assignments.empty() && court.vacancies.empty()) {
        return {};
    }
    const auto emperor = opening_emperor(definition, setup);
    sim::CommandContent content;
    content.traits = definition.people_rules ? &definition.people_rules->traits : nullptr;
    content.court = &court.rules;
    content.emperor = emperor.get();
    std::vector<data::LoadError> errors;
    for (const auto& seat : court.vacancies) {
        if (const auto locus = resolve_locus(seat, provinces, errors)) {
            issue(setup,
                  {{}, sim::cmd::OpenVacancy{seat.type, *locus, sim::court::VacancyReason::NewSeat, {}}},
                  content,
                  seat,
                  seat.location.diagnostic.pos,
                  errors);
        }
    }
    for (const auto& assignment : court.assignments) {
        const auto& [seat, holder, exceptional] = assignment;
        const auto person = setup.people.find(holder.key);
        if (person == setup.people.end()) {
            add_error(errors,
                      seat,
                      holder.pos,
                      data::ErrorCode::ScenarioReference,
                      std::format("unknown scenario person '{}'", holder.key));
            continue;
        }
        if (const auto locus = resolve_locus(seat, provinces, errors)) {
            const auto flags = exceptional ? sim::court::kOfficeExceptional : std::uint8_t{0};
            issue(setup,
                  {{}, sim::cmd::AssignOffice{seat.type, *locus, person->second, flags, {}}},
                  content,
                  seat,
                  holder.pos,
                  errors);
        }
    }
    if (errors.empty()) {
        const auto& seat =
            court.assignments.empty() ? court.vacancies.front() : court.assignments.front().seat;
        for (auto& problem : sim::check_court_invariants(setup.world, court.rules)) {
            add_error(errors,
                      seat,
                      seat.location.diagnostic.pos,
                      data::ErrorCode::ScenarioOffice,
                      std::move(problem));
        }
    }
    return errors;
}

}  // namespace pat::content::detail
