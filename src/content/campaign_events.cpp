#include "campaign_events.hpp"

#include "pat/content/scenario_content.hpp"
#include "pat/data/scenario_schemas.hpp"
#include "pat/sim/events/catalog.hpp"
#include "pat/sim/events/event_set.hpp"

#include <cstddef>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include "typed_accessors.hpp"

namespace pat::content::detail {

core::Result<std::vector<sim::Command>>
opening_events(const ScenarioDefinition& definition, sim::World& world, const sim::events::EventSet& set) {
    using Result = core::Result<std::vector<sim::Command>>;
    if (definition.flags.empty() && definition.start_events.empty()) {
        return Result::ok({});
    }

    const auto* manifest =
        definition.registry ? definition.registry->find(data::kScenarioKind, definition.key) : nullptr;
    const auto invalid = [&](std::string_view field, const data::TypedValue* value, std::string message) {
        auto pos = manifest ? field_pos(*manifest, field) : data::SourcePos{1, 1};
        if (value) {
            pos = value->pos;
        }
        return Result::err(
            {1, std::format("{}:{}:{}: {}: {}", definition.file, pos.line, pos.column, field, message)});
    };
    constexpr sim::events::Scope realm{sim::events::ScopeKind::Realm, 0};
    const sim::CommandContent content{.event_set = &set};
    std::vector<sim::Command> pending;
    pending.reserve(definition.start_events.size());
    const auto* references = manifest ? list_of(manifest->object.body, "start_events") : nullptr;
    for (std::size_t i = 0; i < definition.start_events.size(); ++i) {
        const auto& id = definition.start_events[i];
        const auto* position = references && i < references->size() ? &(*references)[i] : nullptr;
        const auto* event = set.find(id);
        if (event == nullptr) {
            return invalid("start_events", position, std::format("unknown event '{}'", id));
        }
        if (event->scope != realm.kind) {
            return invalid("start_events",
                           position,
                           std::format("event '{}' requires a {} target; start_events supports realm events",
                                       id,
                                       sim::events::scope_kind_name(event->scope)));
        }
        const sim::Command fire{{}, sim::cmd::FireEvent{event->key, realm}};
        if (const auto verdict = sim::validate(world, fire, content, sim::CommandSource::Internal);
            !verdict) {
            return invalid(
                "start_events", position, std::format("event '{}': {}", id, verdict.error().detail));
        }
        pending.push_back(fire);
    }

    const auto* flags = manifest ? value_of<data::TypedMap>(manifest->object.body, "flags") : nullptr;
    for (const auto& [name, value] : definition.flags) {
        const auto* position = flags ? flags->find(name) : nullptr;
        if (value != 0 && value != 1) {
            return invalid("flags", position, std::format("flag '{}' must be 0 or 1", name));
        }
        const sim::Command flag{
            {}, sim::cmd::SetEventFlag{realm, sim::events::event_key(name), value == 1 ? -1 : 0}};
        if (const auto verdict = sim::validate(world, flag, content, sim::CommandSource::Internal);
            !verdict) {
            return invalid("flags", position, std::format("flag '{}': {}", name, verdict.error().detail));
        }
        sim::apply(world, flag, content);
    }
    return Result::ok(std::move(pending));
}

}  // namespace pat::content::detail
