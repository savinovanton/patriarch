#pragma once

#include "pat/game/save_catalog.hpp"
#include "pat/game/save_service.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/runner.hpp"
#include "pat/ui/menu.hpp"

#include <filesystem>
#include <future>
#include <optional>
#include <string>
#include <string_view>

namespace pat::content {
struct ScenarioDefinition;
}

namespace pat::data {
class ContentRegistry;
}

namespace pat::game {

/// An active game has a player. Observer scenarios use the same viewpoint as the map and HUD.
[[nodiscard]] sim::DynastyId viewpoint_dynasty(const sim::World& world);

/// Load may offer multiple short-scenario versions. Manual save names are scoped to one version.
[[nodiscard]] bool matches_manual_save_scenario(const SaveEntry& entry, const sim::World& world);

/// Projects the display fields used by opening autosaves, manual saves and the pause screen.
/// SaveService computes the authoritative hashes from the checkpoint it writes.
[[nodiscard]] sim::SaveSummary menu_save_summary(const sim::World& world,
                                                 const data::ContentRegistry* registry = nullptr,
                                                 const content::ScenarioDefinition* campaign = nullptr,
                                                 const loc::Localizer* loc = nullptr);

/// Formats the pause screen using the same house, head, date and balance as a manual save.
[[nodiscard]] ui::MenuSave current_menu_save(const sim::World& world,
                                             const loc::Localizer& loc,
                                             const data::ContentRegistry* registry = nullptr,
                                             const content::ScenarioDefinition* campaign = nullptr);

enum class MenuSaveResult { Started, Busy, InvalidName, ConfirmOverwrite, Unavailable, Failed };

/// Driven by the host thread. The runner captures a tick boundary and SaveService writes it off-thread.
class MenuSave {
public:
    explicit MenuSave(SaveServiceOptions options = {});

    /// A nonempty overwrite_id confirms one manual catalogue row with this exact display name.
    /// Pass the row shown by the confirmation dialog to reject replacement since opening it.
    /// Supplied registry, campaign and locale must remain available until poll() consumes the checkpoint.
    [[nodiscard]] MenuSaveResult begin_menu_save(sim::SimulationRunner* runner,
                                                 const std::filesystem::path& directory,
                                                 std::string_view name,
                                                 std::string_view overwrite_id = {},
                                                 const data::ContentRegistry* registry = nullptr,
                                                 const SaveEntry* confirmed = nullptr,
                                                 const content::ScenarioDefinition* campaign = nullptr,
                                                 const loc::Localizer* loc = nullptr);

    /// Poll each frame through Done or Failed. Only Done permits an exit after saving.
    [[nodiscard]] SaveStatus poll();
    [[nodiscard]] bool busy() const;

private:
    SaveService service_;
    SaveStatus status_;
    std::future<sim::RunnerCheckpoint> checkpoint_;
    const data::ContentRegistry* registry_ = nullptr;
    const content::ScenarioDefinition* campaign_ = nullptr;
    const loc::Localizer* loc_ = nullptr;
    std::string name_;
    std::optional<SaveEntry> expected_;  // the specific revision the user agreed to replace
};

}  // namespace pat::game
