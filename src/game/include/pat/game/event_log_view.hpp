#pragma once

#include "pat/loc/localizer.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/world.hpp"

#include <optional>
#include <string>
#include <vector>

namespace pat::core {
class StringInterner;
}

namespace pat::game {

struct JournalViewRow {
    sim::events::JournalEntry entry;
    std::string date;
    std::string text;
};

/// The player's inbox. Pass the last visible sequence to AcknowledgeJournal to acknowledge through it.
[[nodiscard]] std::vector<JournalViewRow> build_journal(const loc::Localizer& loc,
                                                        const sim::World& world,
                                                        const sim::events::EventSet& events,
                                                        sim::DynastyId recipient,
                                                        const sim::events::JournalFilter& filter = {});

struct ChronicleFilter {
    std::optional<sim::Date> from = std::nullopt;
    std::optional<sim::Date> through = std::nullopt;
    std::optional<sim::ChronicleKind> kind = std::nullopt;
};

struct ChronicleViewRow {
    sim::ChronicleEntry entry;
    std::string date;
    std::string text;
};

/// The shared read-only projection of the house chronicle for the chronicle window and final report.
[[nodiscard]] std::vector<ChronicleViewRow> build_chronicle(const loc::Localizer& loc,
                                                            const sim::World& world,
                                                            sim::DynastyId dynasty,
                                                            const ChronicleFilter& filter = {},
                                                            const core::StringInterner* names = nullptr);

}  // namespace pat::game
