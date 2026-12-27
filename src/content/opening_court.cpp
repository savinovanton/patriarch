#include "opening_court.hpp"

#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/invariants.hpp"
#include "pat/sim/court_text.hpp"
#include "pat/sim/marriage_envoy.hpp"

#include <format>
#include <optional>
#include <utility>

#include "opening_economy.hpp"
#include "scenario_command.hpp"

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
