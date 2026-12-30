#pragma once

#include "pat/sim/army/siege.hpp"

#include <optional>
#include <span>

namespace pat::sim::army::assault {

inline constexpr std::uint8_t kOrdered = Siege::kAssaultOrdered;

[[nodiscard]] bool investing(const Siege&, ArmyId, const Orders*);
[[nodiscard]] bool ready(const Siege&, const Fortress&, const ArmyRules&, Date);
[[nodiscard]] BattleReport encounter(const World&,
                                     const ArmyRules&,
                                     const Routes*,
                                     const Siege&,
                                     const Fortress&,
                                     std::span<const Army>,
                                     Date,
                                     ReportSeq,
                                     std::optional<std::uint64_t> roll,
                                     economy::Breakdown* out = nullptr,
                                     std::span<const Command> earlier = {});
[[nodiscard]] bool matches(const World&, const ArmyRules&, const Routes*, const BattleReport&);
[[nodiscard]] Army aftermath(const ArmyRules&, Army, const Composition&, const BattleReport&);
[[nodiscard]] SiegeWeek
resolve(const ArmyRules&, const Siege&, const Fortress&, std::span<const Army>, const BattleReport&);

}  // namespace pat::sim::army::assault
