#pragma once

#include "pat/core/fixed.hpp"
#include "pat/sim/court/tables.hpp"
#include "pat/sim/economy/money.hpp"

#include <cstdint>
#include <optional>

namespace pat::sim {
class World;
struct CourtRules;

namespace court {

/// One servant per role in M1. Old or imported rows resolve in stable ID order.
[[nodiscard]] std::optional<Servant> servant_in_role(const World& world, DynastyId house, ServantRole role);
[[nodiscard]] bool unreliable_servant(const CourtRules& rules, const Servant& servant) noexcept;
[[nodiscard]] bool servant_retired(const CourtRules& rules, int birth_year, int year) noexcept;

/// Preview only. Schemes decide whether to test this chance, with no E14 rolls during M1.
[[nodiscard]] std::int32_t betrayal_permille(const CourtRules& rules,
                                             const Servant& servant,
                                             economy::Kopecks bribe,
                                             std::uint8_t secrecy) noexcept;

struct StewardEffect {
    core::Fixed32 control;
    std::int32_t corruption_permille = 0;
    [[nodiscard]] bool operator==(const StewardEffect&) const = default;
};

/// The steward supports the owner's provinces. An active local administrator halves both terms.
[[nodiscard]] StewardEffect
steward_effect(const World& world, const CourtRules& rules, DynastyId house, bool has_administrator);

}  // namespace court
}  // namespace pat::sim
