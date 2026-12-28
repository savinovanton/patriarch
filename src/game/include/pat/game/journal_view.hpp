#pragma once

#include "pat/game/event_view.hpp"
#include "pat/ui/journal_view.hpp"

namespace pat::game {

/// Only GameSetup's current player can read this inbox, even while viewing a relative in another house.
[[nodiscard]] ui::JournalSnapshot journal_snapshot(const loc::Localizer& loc,
                                                   const sim::World& world,
                                                   const sim::events::EventSet& events,
                                                   const EventOptionNames& names = {});

struct JournalDelivery {
    std::uint32_t seq = 0;
    bool pause = false;
};

/// One interruption per publication. Critical bulletins use their own acknowledgement flow.
[[nodiscard]] std::optional<JournalDelivery> journal_delivery(const sim::World& before,
                                                              const sim::World& after,
                                                              const sim::events::EventSet& events,
                                                              const ui::JournalChannels& channels,
                                                              bool allow_pause);

/// Validate against the same snapshot used for the preview. No change produces no command.
[[nodiscard]] std::optional<sim::Command> journal_settings_order(const sim::World& world,
                                                                 const sim::CommandContent& content,
                                                                 const ui::JournalRules& reviewed,
                                                                 const ui::JournalRules& desired);

}  // namespace pat::game
