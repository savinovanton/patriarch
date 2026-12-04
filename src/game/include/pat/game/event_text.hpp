#pragma once

#include "pat/core/static_vec.hpp"
#include "pat/data/content_registry.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/events/option_preview.hpp"
#include "pat/sim/names.hpp"

#include <functional>

namespace pat::game {

/// Views point into the immutable registry and pools. Neither this bridge nor formatting allocates.
[[nodiscard]] loc::Entity event_entity(const sim::World& world,
                                       const data::ContentRegistry& registry,
                                       const sim::NamePools& pools,
                                       sim::events::Scope scope);

using EventEntityResolver = std::function<loc::Entity(sim::events::Scope)>;
using EventTextArgs = core::StaticVec<loc::Arg, sim::events::limits::kMaxSavedScopes + 3>;

/// Binds root (also actor), speaker and saved scopes under the event's authored names.
/// The speaker scope is supplied by the UI after evaluating the speaker expression, if any.
[[nodiscard]] EventTextArgs event_text_args(const sim::events::EventDef& event,
                                            const sim::events::Instance& instance,
                                            const EventEntityResolver& resolve,
                                            sim::events::Scope speaker = {});

/// UI convenience evaluation. Pass reusable VM scratch when refreshing the same event.
[[nodiscard]] sim::events::Scope event_speaker(const sim::events::TriggerEnv& env,
                                               const sim::events::Catalog& catalog,
                                               const sim::events::EventDef& event,
                                               const sim::events::Instance& instance,
                                               sim::events::Vm& vm);

}  // namespace pat::game
