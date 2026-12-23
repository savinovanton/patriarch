#pragma once

#include "pat/sim/date.hpp"
#include "pat/sim/entity_ids.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>

// State of the feuds inside a house (docs/dev/house-relations-model.md section 3, E7-T26): a sparse table
// of pairs of members with the directed feud level of each side, the peak of the episode, the truce and the
// cooldown of mediation. The truth stays in the opinions (section 3.3): the table is a cache with memory
// (hysteresis, `from -> to` of a change, truce, cooldown). World owns every change; the rules that fill it
// (feud_level_for, dynasty.relations, MediateFeud, GiftToMember) are E7-T27...E7-T31. Saved as section 8
// `feud_pairs`, hashed as ExtPart 38 `Feud`.

namespace pat::sim {

/// Truce/cooldown persistence corridor (R-5): 1700-01-01 through today + five years.
/// kNoDate is preserved. Command previews cap configured durations using the same bound as World.
[[nodiscard]] Date clamp_feud_date(Date date, Date today) noexcept;

/// Directed level of a feud (section 3.1); the effective level of a pair is the larger of its two levels.
enum class FeudLevel : std::uint8_t { None = 0, Cooling = 1, Rivalry = 2, Feud = 3 };
inline constexpr std::uint8_t kFeudLevelCount = 4;

[[nodiscard]] constexpr bool is_known_feud_level(std::uint8_t value) noexcept {
    return value < kFeudLevelCount;
}

/// Why a mediation or a gift is refused (section 10); the keys of the tooltips are
/// `relations.denial.<code>`. Values are stable forever.
enum class FeudDenial : std::uint8_t {
    None = 0,
    NotDynastyMode = 1,
    NotMember = 2,
    SameCharacter = 3,
    NotAdult = 4,
    NoConflict = 5,
    OnCooldown = 6,
    FeudTooDeep = 7,
    NotEnoughMoney = 8,
    NotEnoughInfluence = 9,  ///< E7-T38: the shortfall is in hundredths of a point
    AmountTooSmall = 10,
    FeudRefusal = 11,  ///< from `cooperation` (E7-T32)
    RegencyForbids = 12,
};

/// Why SetFeudLevel changed a level (section 10); values are stable forever.
enum class FeudChange : std::uint8_t {
    Escalated = 1,
    Cooled = 2,
    TruceEnded = 3,
    TruceBroken = 4,
    PartnerDied = 5,
};

[[nodiscard]] constexpr bool is_known_feud_change(std::uint8_t value) noexcept {
    return value >= static_cast<std::uint8_t>(FeudChange::Escalated) &&
           value <= static_cast<std::uint8_t>(FeudChange::PartnerDied);
}

/// What a mediation of the head aims at (section 7.2).
enum class FeudMediationMode : std::uint8_t { Soften = 1, Reconcile = 2 };

/// How a mediation or a gift is paid (section 7.2, influence-model.md): kopecks or hundredths of influence.
enum class FeudPayment : std::uint8_t { Money = 0, Influence = 1 };

/// Ceiling of the table `[предл.]` (section 15); a full table evicts the row with the lowest effective level
/// (tie: the smallest pair), whose level is derived from the opinions again later.
inline constexpr std::size_t kMaxFeudRows = 4096;

/// Bit 0: recompute the pair tomorrow (pass A, section 5.2).
inline constexpr std::uint8_t kFeudFlagDirty = 1U << 0U;
/// Bit 1: the pair was formally reconciled (section 7.2; R-6 is checked when it is set, E7-T31).
inline constexpr std::uint8_t kFeudFlagReconciled = 1U << 1U;
inline constexpr std::uint8_t kFeudFlagsMask = kFeudFlagDirty | kFeudFlagReconciled;

/// One pair of members of the same house (24 bytes in the file), `lo < hi`.
struct FeudRow {
    CharacterId lo;
    CharacterId hi;
    FeudLevel level_lo_hi = FeudLevel::None;  ///< level of opinion(lo -> hi)
    FeudLevel level_hi_lo = FeudLevel::None;  ///< level of opinion(hi -> lo)
    FeudLevel peak = FeudLevel::None;         ///< the highest effective level of the episode
    std::uint8_t flags = 0;                   ///< kFeudFlag*
    Date since = kNoDate;                     ///< the day the effective level last rose
    Date truce_until = kNoDate;               ///< end of the truce; kNoDate: none
    Date mediation_ready = kNoDate;           ///< first day of the next mediation; kNoDate: allowed

    [[nodiscard]] std::pair<CharacterId, CharacterId> key() const noexcept { return {lo, hi}; }
    [[nodiscard]] FeudLevel effective_level() const noexcept { return std::max(level_lo_hi, level_hi_lo); }
    [[nodiscard]] bool has_truce(Date today) const noexcept {
        return truce_until != kNoDate && today < truce_until;
    }
    /// A truce suppresses the consequences of rivalry and feud, not the underlying directed levels.
    [[nodiscard]] FeudLevel consequence_level(Date today) const noexcept {
        const auto level = effective_level();
        return has_truce(today) ? std::min(level, FeudLevel::Cooling) : level;
    }
    /// A row is kept while one of these holds (section 3.2). The date-free form: an expired truce or cooldown
    /// still keeps its row until the pass that clears it (E7-T28), so that time alone never breaks R-4.
    [[nodiscard]] bool empty() const noexcept {
        return level_lo_hi == FeudLevel::None && level_hi_lo == FeudLevel::None && truce_until == kNoDate &&
               mediation_ready == kNoDate && (flags & kFeudFlagDirty) == 0;
    }
    [[nodiscard]] bool operator==(const FeudRow&) const = default;
};

}  // namespace pat::sim
