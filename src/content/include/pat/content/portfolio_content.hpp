#pragma once
#include "pat/content/court_content.hpp"
#include "pat/sim/court/portfolio_rules.hpp"
namespace pat::content {
using PortfolioRulesResult = core::Result<sim::PortfolioRules, std::vector<data::LoadError>>;
[[nodiscard]] PortfolioRulesResult build_portfolio_rules(const data::ContentRegistry& registry);
}  // namespace pat::content
