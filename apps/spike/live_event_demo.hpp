#pragma once

#include "pat/game/event_view.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/runner.hpp"

#include <filesystem>
#include <optional>

namespace pat::spike {

// Opt-in demonstrator on the generated map. The two initial launches are staged; the offers,
// tooltips, commands and resulting effects all use the regular player-event path.
class LiveEventDemo {
public:
    [[nodiscard]] core::Result<std::unique_ptr<sim::SimulationRunner>>
    start(const std::filesystem::path& data,
          const loc::Localizer& loc,
          std::uint64_t seed,
          std::uint32_t provinces,
          sim::Speed after_demo);

    // Reconcile after each newly published tick. True when the window needs to be updated.
    [[nodiscard]] bool
    refresh(sim::SimulationRunner& runner, const sim::World& snapshot, const loc::Localizer& loc);
    [[nodiscard]] bool choose(sim::SimulationRunner& runner, std::size_t position);
    [[nodiscard]] const std::optional<game::EventView>& shown() const { return shown_; }
    [[nodiscard]] bool waiting() const { return settle_at_.has_value(); }
    [[nodiscard]] sim::CharacterId head() const { return head_; }

private:
    sim::events::Catalog catalog_ = sim::events::Catalog::standard();
    std::shared_ptr<const sim::events::EventSet> set_;
    sim::DynastyId player_{0};
    sim::CharacterId head_;
    std::optional<game::EventView> shown_;
    std::optional<std::int64_t> settle_at_;
    std::int64_t observed_tick_ = -1;
    sim::Speed after_demo_ = sim::Speed::Paused;
};

}  // namespace pat::spike
