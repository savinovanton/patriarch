#pragma once

#include "pat/content/campaign.hpp"
#include "pat/sim/simulation.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace pat::loc {
class Localizer;
}

namespace pat::ui {
struct MenuStart;
}

namespace pat::game {

struct StartOptions {
    std::filesystem::path data_root;
    std::optional<std::filesystem::path> map = std::nullopt;
    std::optional<std::filesystem::path> save_dir = std::nullopt;
    content::StartCallbacks callbacks = {};
    content::CampaignMapView loaded_map = {};
    std::optional<std::uint64_t> expected_replay_id = std::nullopt;
    // Borrowed for formatting the autosave preview. Keep the locale and its fallback chain stable
    // until start_new_game returns, or until its MenuCampaign worker has joined after cancellation.
    const loc::Localizer* localizer = nullptr;
};

struct StartedGame {
    content::SessionContent session;
    sim::Simulation simulation;
    std::vector<sim::ProvinceId> map_to_world;
    std::string autosave_error;
};

using StartResult = core::Result<StartedGame, content::StartError>;

/// Builds the requested campaign and returns its simulation at the end of the opening day.
[[nodiscard]] StartResult
start_new_game(const ui::MenuStart& start, std::uint64_t seed, const StartOptions& options);

}  // namespace pat::game
