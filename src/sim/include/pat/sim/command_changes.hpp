#pragma once

#include "pat/sim/army/tables.hpp"
#include "pat/sim/court/tables.hpp"
#include "pat/sim/feud.hpp"
#include "pat/sim/game/tables.hpp"
#include "pat/sim/religion/tables.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace pat::sim {

/// Metadata of an applied office command that E11 needs even after the seat has changed again.
/// The index is relative to the beginning of the tick's command journal.
struct OfficeChange {
    std::size_t command_index = 0;
    CharacterId holder;
    DynastyId house;
    CharacterId appointer;
    ProvinceId province;
    DynastyId petitioner;
    court::OfficeTypeId type = 0;
    /// 0 = appointment, 1..5 = resignation, 11..14 = dismissal (court-model section 10.1).
    std::uint8_t end_reason = 0;
};

/// Metadata of an applied hire or release that E11 needs even after the row is gone.
struct ServantChange {
    std::size_t command_index = 0;
    DynastyId dynasty;
    court::ServantRole role;
    /// 0 = hire, 1..5 = release (cmd::ServantFireReason).
    std::uint8_t end_reason = 0;
};

struct FavorChange {
    std::size_t command_index = 0;
    DynastyId dynasty;
    std::int8_t crossed = 0;
};

/// E31 needs the supporting house at the wedding boundary, before later commands can change faith.
struct MixedMarriageChange {
    std::size_t command_index = 0;
    DynastyId recipient;
};

/// The log contains the new directed level or mediation mode, but not the previous state.
struct FeudEventChange {
    std::size_t command_index = 0;
    DynastyId house;
    FeudLevel previous = FeudLevel::None;
    CharacterId mediator{};
};

/// Captured on acceptance while the plot and both participants still exist.
struct PlotChange {
    std::size_t command_index = 0;
    DynastyId organizer;
    CharacterId member;
    CharacterId candidate;
    CharacterId emperor;
    std::uint32_t plot = 0;
};

/// Filing parties disappear when a report is closed. Thresholds carry the signed crossed band.
struct InvestigationChange {
    std::size_t command_index = 0;
    DynastyId house{};
    DynastyId accused{};
    CharacterId informer{};
    std::uint32_t plot = 0;
    std::int32_t threshold = 0;
};

/// Real AI transitions at their command boundary; the command identifies the changed property.
struct AiChange {
    std::size_t command_index = 0;
    DynastyId dynasty;
    /// The dynasty head at an archetype transition; unused for goal and tier transitions.
    CharacterId head;
    std::uint8_t previous = 0;
    std::uint8_t current = 0;
};

/// For accepted player orders only. The target of a marriage response can vanish on apply.
struct DecisionChange {
    std::size_t command_index = 0;
    game::KeyDecision row;
};

/// Landing removes the old edge. Keep its origin only for the day's battles and retreat choices.
struct ArmyArrival {
    std::size_t command_index = 0;
    army::ArmyId army = 0;
    ProvinceId from;
};

/// A siege actually removed at an accepted command boundary, before its participants disappear.
struct SiegeEndChange {
    std::size_t command_index = 0;
    ProvinceId province;
    DynastyId besieger;
    DynastyId holder;
    std::uint8_t end_kind = 0;
};

/// Immediate changes of the capital garrison. Routine moves and merges are not defeats.
struct GuardChange {
    std::size_t command_index = 0;
    enum class Kind : std::uint8_t { Unreliable, Defeated } kind = Kind::Unreliable;
};

/// Home and victor are captured before an accepted order removes the last row of an insurgent force.
struct RebelEndChange {
    std::size_t command_index = 0;
    ProvinceId province;
    DynastyId by_house;
    std::uint16_t lost_pm = 0;
    bool suppressed = false;
};

/// Army identities before inline removal or after the assignment of a real muster site.
/// Persisted commands reconstruct these transient rows, including casualties inside another order.
struct ArmyChange {
    std::size_t command_index = 0;
    enum class Kind : std::uint8_t { Raised, Disbanded, Unreliable } kind = Kind::Raised;
    ProvinceId province;
    DynastyId owner;
    CharacterId commander;
    std::uint8_t value = 0;
};

/// Actual transitions only. The new state is part of the accepted command itself.
struct FrontStateChange {
    std::size_t command_index = 0;
    std::uint8_t previous = 0;
};

/// Sparse scratch data for the current tick. Reconstructed on replay along with the command journal.
struct CommandChanges {
    std::size_t begin = 0;
    std::vector<OfficeChange> offices = {};
    std::vector<ServantChange> servants = {};
    std::vector<FavorChange> favor = {};
    std::vector<MixedMarriageChange> mixed_marriages = {};
    std::vector<FeudEventChange> feuds = {};
    std::vector<DecisionChange> decisions = {};
    std::vector<PlotChange> plots = {};
    std::vector<InvestigationChange> investigations = {};
    std::vector<AiChange> ai = {};
    std::vector<ArmyArrival> arrivals = {};
    std::vector<SiegeEndChange> siege_ends = {};
    std::vector<GuardChange> guard_changes = {};
    std::vector<RebelEndChange> rebel_ends = {};
    std::vector<FrontStateChange> front_state_changes = {};
    std::vector<ArmyChange> army_changes = {};
    std::vector<religion::LogEntry> religion_changes = {};
};

}  // namespace pat::sim
