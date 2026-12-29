#pragma once

#include "pat/game/army_context.hpp"
#include "pat/ui/army_reports.hpp"

#include <optional>

namespace pat::game {

[[nodiscard]] std::optional<ui::BattleReportView> build_battle_report_view(const ArmyContext&,
                                                                           sim::army::ReportSeq);
[[nodiscard]] std::optional<ui::FrontView> build_front_view(const ArmyContext&);

}  // namespace pat::game
