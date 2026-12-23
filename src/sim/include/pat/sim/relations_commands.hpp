#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <string_view>

namespace pat::sim {

/// Stable localization key, empty for an allowed action or an unknown code.
[[nodiscard]] std::string_view feud_denial_key(FeudDenial denial) noexcept;

/// Pure result shared by command validation, application and the snapshot bridge.
struct MediationPreview {
    bool allowed = false;
    std::vector<FeudDenial> denials;
    CharacterId head;
    std::int64_t cost_kop = 0;
    std::int32_t cost_influence_x100 = 0;
    std::int64_t money_shortfall = 0;
    std::int32_t influence_shortfall_x100 = 0;
    core::Fixed32 power;
    economy::Breakdown explanation;
    core::Fixed32 delta_ab;
    core::Fixed32 delta_ba;
    FeudLevel level_ab = FeudLevel::None;
    FeudLevel level_ba = FeudLevel::None;
    Date cooldown_until = kNoDate;
    Date truce_until = kNoDate;
    core::Fixed32 unity_delta;
};

struct GiftPreview {
    bool allowed = false;
    std::vector<FeudDenial> denials;
    CharacterId head;
    CharacterId enemy;
    std::int64_t cost_kop = 0;
    std::int32_t cost_influence_x100 = 0;
    std::int64_t money_shortfall = 0;
    std::int32_t influence_shortfall_x100 = 0;
    core::Fixed32 delta_head;
    core::Fixed32 delta_enemy;
    /// Ordered effects; final deltas above also account for sparse-list eviction between them.
    std::array<OpinionChange, 2> changes{};
};

[[nodiscard]] MediationPreview preview_mediation(const World& world,
                                                 DynastyId actor,
                                                 const cmd::MediateFeud& command,
                                                 const CommandContent& content = {});
[[nodiscard]] GiftPreview preview_gift(const World& world,
                                       DynastyId actor,
                                       const cmd::GiftToMember& command,
                                       const CommandContent& content = {});
[[nodiscard]] core::Result<void, CommandError> validate_relations_command(const World& world,
                                                                          DynastyId actor,
                                                                          const cmd::MediateFeud& command,
                                                                          const CommandContent& content);
[[nodiscard]] core::Result<void, CommandError> validate_relations_command(const World& world,
                                                                          DynastyId actor,
                                                                          const cmd::GiftToMember& command,
                                                                          const CommandContent& content);
CharacterId apply_relations_command(World& world,
                                    DynastyId actor,
                                    const cmd::MediateFeud& command,
                                    const CommandContent& content);
void apply_relations_command(World& world,
                             DynastyId actor,
                             const cmd::GiftToMember& command,
                             const CommandContent& content);

}  // namespace pat::sim
