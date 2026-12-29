#pragma once

#include "pat/game/campaign_views.hpp"
#include "pat/sim/command.hpp"
#include "pat/ui/ai_view.hpp"

#include <cstdint>
#include <optional>

namespace pat::game {

/// No projection, including the decision history, is made for a normal player.
[[nodiscard]] std::optional<ui::AiAgentListView> build_ai_view(bool developer_mode,
                                                               const loc::Localizer& loc,
                                                               const sim::World& world,
                                                               const sim::CommandContent& content,
                                                               std::optional<std::uint32_t> selected,
                                                               const CampaignViewNames& names = {});

/// Rebuild an edit against the latest snapshot. Use the same command validators as the CLI.
[[nodiscard]] std::optional<sim::Command> ai_edit(bool developer_mode,
                                                  const sim::World& world,
                                                  const sim::CommandContent& content,
                                                  const ui::AiRequest& request);

}  // namespace pat::game
