#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/traits.hpp"

namespace pat::sim::roster {

// Typed family setup operations share the ordinary command rules without its variant dispatcher.
// External player/game-status gates remain in command.cpp; setup worlds have no active player.
[[nodiscard]] inline bool unknown_actor(const World& world, DynastyId actor) noexcept {
    return actor.valid() && actor != kDeveloperActor && !world.exists(actor);
}
[[nodiscard]] bool may_act_for(DynastyId, DynastyId) noexcept;
[[nodiscard]] core::Result<void, CommandError> trait_verdict(TraitStatus);
[[nodiscard]] core::Result<void, CommandError> check_parents(const World&, CharacterId, CharacterId, Date);
[[nodiscard]] core::Result<void, CommandError>
check_person(const World&, const TraitCatalog*, const CharacterInit&, bool dynasty_may_be_none = false);

inline constexpr std::string_view kCreatePersonName = "CreatePerson";
[[nodiscard]] inline constexpr std::string_view name(const cmd::CreatePerson&) noexcept {
    return kCreatePersonName;
}
[[nodiscard]] core::Result<void, CommandError>
validate(const World&, DynastyId, const cmd::CreatePerson&, const CommandContent&);
void apply(World&, DynastyId, const cmd::CreatePerson&, const CommandContent&);

inline constexpr std::string_view kMarryName = "Marry";
[[nodiscard]] inline constexpr std::string_view name(const cmd::Marry&) noexcept {
    return kMarryName;
}
[[nodiscard]] core::Result<void, CommandError>
validate(const World&, DynastyId, const cmd::Marry&, const CommandContent&);
[[nodiscard]] bool apply(World&, DynastyId, const cmd::Marry&, const CommandContent&);

inline constexpr std::string_view kSetDynastyHeadName = "SetDynastyHead";
[[nodiscard]] inline constexpr std::string_view name(const cmd::SetDynastyHead&) noexcept {
    return kSetDynastyHeadName;
}
[[nodiscard]] core::Result<void, CommandError>
validate(const World&, DynastyId, const cmd::SetDynastyHead&, const CommandContent&);
void apply(World&, DynastyId, const cmd::SetDynastyHead&, const CommandContent&);

inline constexpr std::string_view kSetHeirName = "SetHeir";
[[nodiscard]] inline constexpr std::string_view name(const cmd::SetHeir&) noexcept {
    return kSetHeirName;
}
[[nodiscard]] core::Result<void, CommandError>
validate(const World&, DynastyId, const cmd::SetHeir&, const CommandContent&);
void apply(World&, DynastyId, const cmd::SetHeir&, const CommandContent&);

}  // namespace pat::sim::roster
