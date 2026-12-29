#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/world.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace pat::sim::events {

/// A parsed request; the caller submits commands or advances ordinary ticks, never edits a snapshot.
struct ConsoleRequest {
    std::optional<Command> command;
    int ticks = 0;
    bool reload = false;
    std::string output;
    std::string error;
};

/// Strict Julian YYYY-MM-DD accepted by the developer console and headless report filters.
[[nodiscard]] std::optional<Date> console_date(std::string_view text);

/// Shared console grammar for the graphical developer console and headless tools.
/// Scopes are character:N, dynasty:N, province:N or realm:0. Fire defaults to id 0 of its event's kind.
[[nodiscard]] ConsoleRequest
console_request(std::string_view text, const World& world, const EventSet& set, bool developer_mode);

}  // namespace pat::sim::events
