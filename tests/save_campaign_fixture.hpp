#pragma once

#include "pat/content/campaign.hpp"

#include <doctest/doctest.h>

#include <optional>
#include <utility>

namespace pat::test {

/// Use the same player, opening orders and populated court as the M1 menu.
inline content::PreparedCampaign prepare_save_campaign() {
    content::CampaignChoice choice;
    choice.house = "golitsyn";
    choice.goal = "survive";
    auto result = content::prepare_campaign(PATRIARCH_DATA_DIR, 7, std::nullopt, &choice);
    REQUIRE_MESSAGE(result.has_value(), (result ? "" : result.error().message));
    return std::move(result).value();
}

}  // namespace pat::test
