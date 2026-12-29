#include "pat/sim/events/dev_console.hpp"

#include <charconv>
#include <format>
#include <limits>
#include <vector>

namespace pat::sim::events {
namespace {
template <typename T>
std::optional<T> number(std::string_view text) {
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

std::optional<Scope> scope_from(std::string_view text) {
    const auto colon = text.find(':');
    if (colon == text.npos) {
        return std::nullopt;
    }
    const auto id = number<std::uint32_t>(text.substr(colon + 1));
    if (!id) {
        return std::nullopt;
    }
    const auto kind = text.substr(0, colon);
    if (kind == "character")
        return Scope{ScopeKind::Character, *id};
    if (kind == "dynasty")
        return Scope{ScopeKind::Dynasty, *id};
    if (kind == "province")
        return Scope{ScopeKind::Province, *id};
    if (kind == "realm" && *id == 0)
        return Scope{ScopeKind::Realm, 0};
    return std::nullopt;
}

std::string scope_text(Scope scope) {
    switch (scope.kind) {
        case ScopeKind::Character:
            return std::format("character:{}", scope.id);
        case ScopeKind::Dynasty:
            return std::format("dynasty:{}", scope.id);
        case ScopeKind::Province:
            return std::format("province:{}", scope.id);
        default:
            return std::format("realm:{}", scope.id);
    }
}

std::string key_text(const EventSet& set, EventKey key) {
    const auto name = set.name_of_key(key);
    if (!name.empty())
        return std::string(name);
    if (const auto* event = set.find(key))
        return event->id;
    return std::format("{:016x}", key);
}

std::optional<core::Fixed64> fixed_from(std::string_view text) {
    // Decimal tools input, converted with integer arithmetic; never round-trip through binary floats.
    const bool negative = text.starts_with('-');
    if (negative)
        text.remove_prefix(1);
    const auto dot = text.find('.');
    const auto whole = number<std::uint32_t>(text.substr(0, dot));
    if (!whole || *whole > 2'147'483'647U)
        return std::nullopt;
    std::int64_t raw = static_cast<std::int64_t>(*whole) << 32;
    if (dot != text.npos) {
        const auto fraction = text.substr(dot + 1);
        const auto digits = number<std::uint32_t>(fraction);
        if (!digits || fraction.size() > 9)
            return std::nullopt;
        std::int64_t scale = 1;
        for (std::size_t i = 0; i < fraction.size(); ++i)
            scale *= 10;
        raw += (static_cast<std::int64_t>(*digits) << 32) / scale;
    }
    return core::Fixed64::from_raw(negative ? -raw : raw);
}
}  // namespace

std::optional<Date> console_date(std::string_view text) {
    if (text.size() != 10 || text[4] != '-' || text[7] != '-')
        return std::nullopt;
    const auto year = number<unsigned>(text.substr(0, 4));
    const auto month = number<unsigned>(text.substr(5, 2));
    const auto day = number<unsigned>(text.substr(8, 2));
    if (!year || !month || !day)
        return std::nullopt;
    const auto y = static_cast<int>(*year);
    const auto m = static_cast<int>(*month);
    const auto d = static_cast<int>(*day);
    if (!Date::is_valid_ymd(y, m, d))
        return std::nullopt;
    return Date::from_ymd(y, m, d);
}

ConsoleRequest
console_request(std::string_view text, const World& world, const EventSet& set, bool developer_mode) {
    ConsoleRequest result;
    if (!developer_mode) {
        result.error = "Event console requires --dev";
        return result;
    }
    std::vector<std::string_view> args;
    while (!text.empty()) {
        const auto begin = text.find_first_not_of(" \t\r\n");
        if (begin == text.npos)
            break;
        text.remove_prefix(begin);
        const auto end = text.find_first_of(" \t\r\n");
        args.push_back(text.substr(0, end));
        if (end == text.npos)
            break;
        text.remove_prefix(end);
    }
    if (args.empty())
        return result;
    const auto& state = world.event_state();
    const auto command = [&](CommandPayload payload) {
        result.command = Command{kDeveloperActor, std::move(payload)};
    };
    const auto bad = [&](std::string usage) { result.error = std::move(usage); };
    if (args[0] == "fire_event" && args.size() >= 2 && args.size() <= 3) {
        const auto* event = set.find(args[1]);
        const auto scope = args.size() == 3 ? scope_from(args[2])
                           : event          ? std::optional(Scope{event->scope, 0})
                                            : std::nullopt;
        if (!event || !scope)
            bad("Unknown event or scope; use fire_event <id> [kind:id]");
        else
            command(cmd::FireEvent{event->key, *scope, false});
    } else if ((args[0] == "set_flag" && (args.size() == 3 || args.size() == 4)) ||
               (args[0] == "clear_flag" && args.size() == 3)) {
        const auto scope = scope_from(args[2]);
        const auto days = args[0] == "clear_flag" ? std::optional(0)
                          : args.size() == 4      ? number<int>(args[3])
                                                  : std::optional(-1);
        if (!scope || !days || *days < -1)
            bad("Usage: set_flag <name> <kind:id> [days]; clear_flag <name> <kind:id>");
        else
            command(cmd::SetEventFlag{*scope, event_key(args[1]), *days});
    } else if (args[0] == "set_var" && args.size() == 4) {
        const auto scope = scope_from(args[2]);
        const auto value = fixed_from(args[3]);
        if (!scope || !value)
            bad("Usage: set_var <name> <kind:id> <decimal>");
        else
            command(cmd::SetEventVariable{*scope, event_key(args[1]), *value});
    } else if (args[0] == "give_trait" && args.size() == 3) {
        const auto id = number<std::uint32_t>(args[1]);
        const auto trait = number<std::uint16_t>(args[2]);
        if (!id || !trait)
            bad("Usage: give_trait <character-id> <trait-id>");
        else
            command(cmd::GrantTrait{CharacterId(*id), *trait});
    } else if (args[0] == "jump_to_date" && args.size() == 2) {
        const auto target = console_date(args[1]);
        if (!target)
            bad("Usage: jump_to_date YYYY-MM-DD (Julian)");
        else if (*target < world.calendar().today())
            bad("Cannot jump backwards");
        else
            result.ticks = *target - world.calendar().today();
    } else if (args[0] == "reload_events" && args.size() == 1) {
        result.reload = true;
    } else if (args[0] == "dump_queue" && args.size() == 1) {
        for (const auto& row : state.queue)
            result.output += std::format("{} {} {} state={}\n",
                                         row.instance,
                                         key_text(set, row.event_key),
                                         scope_text(row.scope),
                                         static_cast<unsigned>(row.state));
        if (result.output.empty())
            result.output = "Queue empty\n";
    } else if (args[0] == "dump_chains" && args.size() == 1) {
        for (const auto& row : state.chains)
            result.output +=
                std::format("{} {} step={}\n", scope_text(row.scope), key_text(set, row.key), row.step);
        if (result.output.empty())
            result.output = "No active chains\n";
    } else if (args[0] == "dump_scope" && args.size() == 2) {
        const auto scope = scope_from(args[1]);
        if (!scope)
            bad("Usage: dump_scope <kind:id>");
        else {
            result.output = std::format("{}\n", scope_text(*scope));
            for (const auto& row : state.flags)
                if (row.scope == *scope)
                    result.output +=
                        std::format("flag {} expires={}\n", key_text(set, row.key), row.expires.days());
            for (const auto& row : state.vars)
                if (row.scope == *scope)
                    result.output += std::format("var {} raw={}\n", key_text(set, row.key), row.value.raw());
            for (const auto& row : state.chains)
                if (row.scope == *scope)
                    result.output += std::format("chain {} step={}\n", key_text(set, row.key), row.step);
        }
    } else if (args[0] == "events_stats" && args.size() == 1) {
        result.output =
            std::format("events={} hash={:016x} history={} queue={} timers={} chains={} flags={} vars={}\n",
                        set.events.size(),
                        state.meta.events_hash,
                        state.history.size(),
                        state.queue.size(),
                        state.timers.size(),
                        state.chains.size(),
                        state.flags.size(),
                        state.vars.size());
        for (const auto& event : set.events) {
            std::size_t count = 0;
            for (const auto& entry : state.history)
                if (entry.event_key == event.key)
                    ++count;
            result.output += std::format("{} history={}\n", event.id, count);
        }
    } else {
        bad("Commands: fire_event <id> [kind:id], set_flag <name> <scope> [days], clear_flag <name> <scope>, "
            "set_var <name> <scope> <value>, give_trait <character-id> <trait-id>, jump_to_date YYYY-MM-DD, "
            "dump_scope <scope>, dump_queue, dump_chains, events_stats, reload_events");
    }
    return result;
}
}  // namespace pat::sim::events
