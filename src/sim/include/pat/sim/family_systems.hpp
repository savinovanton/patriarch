#pragma once

#include "pat/sim/family/tables.hpp"
#include "pat/sim/system.hpp"

#include <memory>
#include <optional>
#include <string_view>

namespace pat::sim {

class FaithPolicy;
struct MarriageRules;
class Simulation;
struct SuccessionRules;

inline constexpr std::string_view kMarriageNegotiationsSystemName = "marriage.negotiations";
inline constexpr std::string_view kMarriageWeddingsSystemName = "marriage.weddings";
inline constexpr std::string_view kMarriageGodparentsSystemName = "marriage.godparents";
inline constexpr std::string_view kMarriageMatchmakerSystemName = "marriage.matchmaker";
inline constexpr std::string_view kMarriageAnsweredActionName = "on_marriage_answered";

/// E11 on_action input projected from the authoritative, applied negotiation outcome. Void and
/// withdrawn negotiations do not answer a proposal and therefore produce no action fact.
struct MarriageAnswered {
    DynastyId initiator;
    DynastyId responder;
    CharacterId groom;
    CharacterId bride;
    bool accepted = false;
    std::uint16_t reason = 0;
    [[nodiscard]] bool operator==(const MarriageAnswered&) const = default;
};

[[nodiscard]] std::optional<MarriageAnswered>
marriage_answered_action(const family::NegotiationOutcome& outcome) noexcept;

/// Daily, ascending-id scan of pending negotiations, including invalidated membership in legacy
/// snapshots. Due answers are emitted for the next tick boundary; their payload preserves today's
/// decision and explanation.
[[nodiscard]] std::unique_ptr<System>
make_marriage_negotiations_system(std::shared_ptr<const MarriageRules> rules,
                                  std::shared_ptr<const FaithPolicy> faith = {});

/// Daily, ascending-id scan of betrothals and marriage records. Emits due weddings, automatic
/// betrothal breaks and one widowhood settlement per deceased spouse, without persistent caches.
[[nodiscard]] std::unique_ptr<System>
make_marriage_weddings_system(std::shared_ptr<const MarriageRules> rules,
                              std::shared_ptr<const FaithPolicy> faith = {});

/// Processes append-only character rows from the saved cursor. Newborns are considered on their
/// birth day or the following day (World-only save recovery). All progress is queued as commands.
[[nodiscard]] std::unique_ptr<System> make_marriage_godparents_system();

/// Scheduled NPC envoys. Player and E17-managed houses never initiate via the background system.
[[nodiscard]] std::unique_ptr<System>
make_marriage_matchmaker_system(std::shared_ptr<const MarriageRules> rules,
                                std::shared_ptr<const FaithPolicy> faith = {});

/// Existing scenarios may have their own matchmaking system. Never register two of them.
enum class Matchmaking { Disabled, Monthly };

/// Registers E8 systems separately from dynasty.v1, after dynasty.* and before economy.*. The same
/// rules and faith owners are retained by the system and the simulation's command context.
/// Null marriage rules use defaults. Pass succession rules to enable the E8 law policy and disputes.
/// Call before the first tick.
void install_family_systems(Simulation& simulation,
                            std::shared_ptr<const MarriageRules> rules,
                            std::shared_ptr<const FaithPolicy> faith = {},
                            std::shared_ptr<const SuccessionRules> succession = {},
                            Matchmaking matchmaking = Matchmaking::Disabled);

}  // namespace pat::sim
