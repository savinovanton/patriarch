#pragma once

#include "pat/content/session_assembly.hpp"
#include "pat/core/result.hpp"
#include "pat/sim/game/tables.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace pat::content {

/// Stable keys from the scenario, independent of the order or language of the menu.
struct CampaignFounder {
    sim::game::CustomTexts custom;
    std::string name;
    std::string father;
    std::string province;
    std::uint8_t family = 1;
    std::uint8_t faith = 1;
};

struct CampaignChoice {
    std::string house;
    std::string goal;
    std::string secondary;
    std::optional<CampaignFounder> founder = {};
    std::uint8_t ai_difficulty = 2;
};

[[nodiscard]] core::Result<CampaignFounder> read_campaign_founder(const std::filesystem::path& path);

/// Active M1 counties in world order: opening house estates, the capital and foundable counties.
/// Pass the opening world, before ownership changes; other scenario profiles return an empty region.
[[nodiscard]] std::vector<sim::ProvinceId> campaign_start_region(const ScenarioDefinition& definition,
                                                                 const sim::World& opening_world);

enum class StartStage : std::uint8_t { Content, Map, Scenario, World, Session, Orders, OpeningDay, Autosave };

struct StartProgress {
    StartStage stage = StartStage::Content;
    int percent = 0;
};

struct StartCallbacks {
    std::function<void(const StartProgress&)> on_progress;
    std::function<bool()> cancelled;

    /// Called only at a safe boundary, before the next stage can touch the candidate.
    [[nodiscard]] bool enter(StartStage stage, int percent) const;
};

struct StartError {
    StartStage stage = StartStage::Content;
    std::string message;
    sim::game::GameDenial denial = sim::game::GameDenial::None;
    bool cancelled = false;
};

struct PreparedCampaign {
    SessionContent session;
    sim::World world;
    std::vector<sim::Command> commands;
    /// PMD2 cells outside the scenario stay unbound. Index zero is water.
    std::vector<sim::ProvinceId> map_to_world;
    std::vector<std::string> province_names;
    std::shared_ptr<const ScenarioDefinition> definition;
};

/// The host keeps both views alive and immutable throughout preparation, including a background request.
struct CampaignMapView {
    const mapdata::MapData* geometry = nullptr;
    std::span<const std::string> keys = {};
};

using PreparedResult = core::Result<PreparedCampaign, StartError>;

/// Only a recorded save/replay identity may select an older campaign start.
struct CampaignRecord {
    std::uint64_t id = 0;
    std::uint64_t SessionContent::* identity = &SessionContent::content_hash;
};

/// No choice means a pre-tick world for loading or replay, never an implicit player.
/// The preview uses the same validators as the live simulation and consumes no live RNG.
[[nodiscard]] PreparedResult prepare_campaign(const std::filesystem::path& data_root,
                                              std::uint64_t seed,
                                              const std::optional<std::filesystem::path>& map,
                                              const CampaignChoice* choice,
                                              const StartCallbacks& callbacks = {},
                                              CampaignMapView loaded_map = {},
                                              CampaignRecord record = {});

/// Apply exactly the validated external orders of a prepared campaign on its opening date.
/// A save restores world and pending commands via assemble_session instead.
[[nodiscard]] sim::Simulation
launch_campaign(const SessionContent& session, sim::World world, std::span<const sim::Command> commands);

}  // namespace pat::content
