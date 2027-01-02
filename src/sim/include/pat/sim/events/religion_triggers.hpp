#pragma once

#include "pat/sim/events/character_triggers.hpp"

#include <array>
#include <string_view>

namespace pat::sim::events {

inline constexpr std::uint16_t kValFaithStance = 1400;
inline constexpr std::uint16_t kTrigHasFaith = 1401;
inline constexpr std::uint16_t kValChurchFavor = 1402;
inline constexpr std::uint16_t kTrigInFaithTransition = 1403;
inline constexpr std::uint16_t kValFaithCooldownMonths = 1404;
inline constexpr std::uint16_t kValFaithShare = 1405;
inline constexpr std::uint16_t kTrigDominantFaith = 1406;
inline constexpr std::uint16_t kValPersecutedShare = 1407;
inline constexpr std::uint16_t kValReligiousConflict = 1408;
inline constexpr std::uint16_t kValChurchAuthority = 1409;
inline constexpr std::uint16_t kValChurchUnity = 1410;
inline constexpr std::uint16_t kValChurchDependence = 1411;
inline constexpr std::uint16_t kValChurchPolicy = 1412;
inline constexpr std::uint16_t kValChurchAgenda = 1413;
inline constexpr std::uint16_t kValChurchHeadForm = 1414;
inline constexpr std::uint16_t kValChurchCouncilStage = 1415;
inline constexpr std::uint16_t kValChurchBlessing = 1416;
inline constexpr std::uint16_t kValChurchConflict = 1417;
inline constexpr std::uint16_t kValEmperorChurchConsent = 1418;
inline constexpr std::uint16_t kTrigIsOldBeliever = 1419;

/// The M1 script keys; enum indices are translated through the installed world's keys, never IDs.
inline constexpr std::array<std::string_view, 2> kEventFaithKeys{"orthodox", "old_believers"};
[[nodiscard]] ArgSpec event_faith_argument();
/// Uses religion::kHeadNames order: locum, patriarch, synod (HeadForm = enum index + 1).
[[nodiscard]] ArgSpec event_church_form_argument();
/// Unknown, fractional or missing installed keys have no value. Shared by triggers and effects.
[[nodiscard]] std::optional<std::uint8_t> event_faith_id(const World& world, Word argument);

void register_religion_triggers(Catalog& catalog);

/// Disabled religion, invalid scopes/arguments and missing required rules return no data.
/// faith_cooldown_months rounds a partial calendar month upward, with zero after expiry.
[[nodiscard]] std::optional<TriggerResult>
eval_religion(const TriggerEnv& env, Scope scope, std::uint16_t code, std::span<const Word> args);

}  // namespace pat::sim::events
