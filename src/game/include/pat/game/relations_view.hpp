#pragma once

#include "pat/loc/localizer.hpp"
#include "pat/sim/command.hpp"
#include "pat/ui/relations_snapshot.hpp"

namespace pat::game {

/// Read-only views of family relations in one immutable world snapshot.
/// The actor is explicit so availability uses the same house as the command validator.
[[nodiscard]] std::vector<ui::RelationRowView>
relation_rows_view(const loc::Localizer& loc,
                   const sim::World& world,
                   sim::DynastyId actor,
                   sim::CharacterId holder,
                   const sim::CommandContent& content = {},
                   const core::StringInterner* names = nullptr,
                   std::optional<ui::RelationPayment> payment = std::nullopt);

/// Projects the directed pair and its sources without evaluating any mediation choice.
[[nodiscard]] std::optional<ui::RelationRowView>
relation_pair_view(const loc::Localizer& loc,
                   const sim::World& world,
                   sim::CharacterId holder,
                   sim::CharacterId target,
                   const core::StringInterner* names = nullptr);

[[nodiscard]] std::optional<ui::RelationTooltipView>
relation_tooltip_view(const loc::Localizer& loc,
                      const sim::World& world,
                      sim::DynastyId actor,
                      sim::CharacterId holder,
                      sim::CharacterId target,
                      const sim::CommandContent& content = {},
                      const core::StringInterner* names = nullptr);

[[nodiscard]] ui::HouseConflictsView house_conflicts_view(const loc::Localizer& loc,
                                                          const sim::World& world,
                                                          sim::DynastyId dynasty,
                                                          const sim::CommandContent& content = {},
                                                          const core::StringInterner* names = nullptr);

[[nodiscard]] ui::MediationPreview mediation_preview(const loc::Localizer& loc,
                                                     const sim::World& world,
                                                     sim::DynastyId actor,
                                                     const sim::cmd::MediateFeud& command,
                                                     const sim::CommandContent& content = {});

[[nodiscard]] ui::GiftPreview gift_preview(const loc::Localizer& loc,
                                           const sim::World& world,
                                           sim::DynastyId actor,
                                           const sim::cmd::GiftToMember& command,
                                           const sim::CommandContent& content = {});

}  // namespace pat::game
