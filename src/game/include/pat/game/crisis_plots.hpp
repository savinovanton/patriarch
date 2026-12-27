#pragma once

#include "pat/game/crisis_actions.hpp"
#include "pat/ui/crisis_plots.hpp"

namespace pat::game {

[[nodiscard]] ui::PlotListView build_plot_list_view(const CrisisContext& context);
[[nodiscard]] ui::CoupView build_coup_view(const CrisisContext& context, std::uint32_t plot);

/// Price and validate a contribution for the chosen amount on this snapshot.
[[nodiscard]] ui::CrisisControl quote_plot_contribution(const CrisisContext& context,
                                                        std::uint32_t plot,
                                                        ui::FamilyId character,
                                                        std::uint8_t kind,
                                                        std::int16_t points);

}  // namespace pat::game
