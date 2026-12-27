#pragma once

#include "pat/content/scenario_content.hpp"

#include <utility>

namespace pat::content::detail {

/// Opening orders pass ordinary validation. Only applied orders enter the setup log.
[[nodiscard]] inline core::Result<void, sim::CommandError>
issue_scenario_command(ScenarioPeopleSetup& setup,
                       sim::Command command,
                       const sim::CommandContent& content,
                       sim::CommandSource source = sim::CommandSource::External) {
    auto verdict = sim::validate(setup.world, command, content, source);
    if (verdict) {
        sim::apply(setup.world, command, content);
        setup.log.push_back(std::move(command));
    }
    return verdict;
}

}  // namespace pat::content::detail
