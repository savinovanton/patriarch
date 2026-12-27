#pragma once

#include "pat/content/load_errors.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/sim/court_rules.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace pat::content::detail {

struct OpeningCourt {
    struct Seat {
        sim::court::OfficeTypeId type = 0;
        std::variant<std::uint32_t, std::string> locus{std::uint32_t{0}};
        data::LoadError location;
    };

    struct Assignment {
        Seat seat;
        ScenarioPersonLink holder;
        bool exceptional = false;
    };

    sim::CourtRules rules;
    std::vector<Seat> vacancies;
    std::vector<Assignment> assignments;
};

/// Resolve the crown independently of the accounting mode until the realm takes over succession.
std::shared_ptr<const sim::EmperorSource> opening_emperor(const ScenarioDefinition& definition,
                                                          const ScenarioPeopleSetup& setup);

void read_opening_court(const data::ContentRegistry& registry,
                        std::span<const data::ContentObject* const> domains,
                        const ScenarioDefinition& definition,
                        OpeningCourt& court,
                        ErrorSink& errors);

[[nodiscard]] std::vector<data::LoadError>
install_opening_court(const OpeningCourt& court,
                      ScenarioPeopleSetup& setup,
                      const std::map<std::string, sim::ProvinceId, std::less<>>& provinces,
                      const ScenarioDefinition& definition);

}  // namespace pat::content::detail
