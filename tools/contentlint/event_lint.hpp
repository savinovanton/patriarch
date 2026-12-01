#pragma once

#include "pat/data/content_loader.hpp"
#include "pat/data/content_registry.hpp"
#include "pat/loc/localizer.hpp"

#include <set>

#include "lint.hpp"

namespace pat::contentlint {

// Reuses the runtime compiler before checking the static event graph and editorial rules.
void lint_events(const data::ContentRegistry& registry,
                 const loc::Localizer& localizer,
                 const Options& options,
                 std::vector<Finding>& findings,
                 std::vector<data::LoadError>& errors,
                 std::set<std::string>& used_keys);

}  // namespace pat::contentlint
