#pragma once

#include "pat/core/bytes.hpp"
#include "pat/sim/date.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <type_traits>
#include <utility>

// Ids of the sections of the extension block of the world state (ADR-0006 D6) and the helpers that
// the readers share. Internal to src/sim: the layout itself is documented at the top of world_io.cpp
// (sections 1..7), world_family_io.cpp (sections 16..23), world_economy_io.cpp (sections 32..40),
// world_events_io.cpp (sections 48..57), world_court_io.cpp (sections 10 and 64..71), world_feud_io.cpp
// (section 8), world_crisis_io.cpp (sections 72..78), world_game_io.cpp (sections 84..87) and
// world_army_io.cpp (sections 96..102), world_ai_io.cpp (sections 104..109) and world_diplomacy_io.cpp
// (sections 112..118).
//
// Ids are stable forever and are only ever added. Blocks: 1..15 E7 (8: feuds, E7-T26; 10: influence,
// E10-T03), 16..31 E8 (E8 uses 16..23), 32..47 E9, 48..63 E11 (event tables, 48..57 used by E11-T03), 64..71
// E10 (court), 72..83 E12 (throne crisis; 72..78 used by E12-T03), 84..91 E30 (the game; 84..87 used by
// E30-T03), 96..103 E16 (armies; 96..102 used by E16-T03), 104..111 E17 (the AI; 104..109 used by E17-T03),
// 112..119 E15 (diplomacy; 112..118 used by E15-T03).

namespace pat::sim::detail {

inline constexpr std::uint16_t kSectionPerson = 1;
inline constexpr std::uint16_t kSectionDynasty = 2;
inline constexpr std::uint16_t kSectionKin = 3;
inline constexpr std::uint16_t kSectionPregnancy = 4;
inline constexpr std::uint16_t kSectionChronicle = 5;
inline constexpr std::uint16_t kSectionOpinion = 6;
inline constexpr std::uint16_t kSectionStanding = 7;
/// E7-T26 (schema >= 15): pairs of the feud table (house-relations-model.md section 16); omitted when empty.
inline constexpr std::uint16_t kSectionFeudPairs = 8;
/// E10-T03 (schema >= 14): influence balances and log (influence-model.md section 17); omitted when empty.
inline constexpr std::uint16_t kSectionInfluence = 10;

// ---- E8-T03: the family (schema >= 12). Default sections are omitted. ----
inline constexpr std::uint16_t kSectionFamilyCounters = 16;
inline constexpr std::uint16_t kSectionNegotiations = 17;
inline constexpr std::uint16_t kSectionBetrothals = 18;
inline constexpr std::uint16_t kSectionMarriages = 19;
inline constexpr std::uint16_t kSectionPersonStatus = 20;
inline constexpr std::uint16_t kSectionSuccession = 21;
inline constexpr std::uint16_t kSectionRegency = 22;
inline constexpr std::uint16_t kSectionDispute = 23;
inline constexpr std::uint16_t kSectionMarriageRefusals =
    25;                                                      ///< schema >= 23, 24 reserved for counteroffers
inline constexpr std::uint16_t kSectionMarriageSearch = 26;  ///< schema >= 24

// ---- E9-T03: the economy (schema >= 5). Written only when the economy is on. ----
inline constexpr std::uint16_t kSectionEconomy = 32;              ///< scalars, rules hash
inline constexpr std::uint16_t kSectionEconomyDynasty = 33;       ///< manpower reserve, bankruptcy
inline constexpr std::uint16_t kSectionEconomyProvince = 34;      ///< policies, control, stock, buildings
inline constexpr std::uint16_t kSectionEconomyPopulation = 35;    ///< the six groups of every province
inline constexpr std::uint16_t kSectionEconomyAccounts = 36;      ///< balances and the ledger rings
inline constexpr std::uint16_t kSectionEconomyConstruction = 37;  ///< construction queue (when not empty)
inline constexpr std::uint16_t kSectionEconomyCredit = 38;        ///< loans, quotas, outcomes (if any)
inline constexpr std::uint16_t kSectionEconomyIncidents = 39;     ///< incident ring (when not empty)
inline constexpr std::uint16_t kSectionEconomyPolicy =
    40;  ///< policy levels, dynasty policies (E9-T12, schema >= 9)

// ---- E11-T03: the event tables (schema >= 13). Default (empty) sections are omitted. ----
inline constexpr std::uint16_t kSectionEventsMeta = 48;
inline constexpr std::uint16_t kSectionEventFlags = 49;
inline constexpr std::uint16_t kSectionEventVars = 50;
inline constexpr std::uint16_t kSectionEventTimers = 51;
inline constexpr std::uint16_t kSectionEventCooldowns = 52;
inline constexpr std::uint16_t kSectionEventChains = 53;
inline constexpr std::uint16_t kSectionEventModifiers = 54;
inline constexpr std::uint16_t kSectionEventQueue = 55;
inline constexpr std::uint16_t kSectionEventHistory = 56;
inline constexpr std::uint16_t kSectionEventJournal = 57;

// ---- E10-T03: the court tables (schema >= 14). Default (empty) sections are omitted. ----
inline constexpr std::uint16_t kSectionCourtMeta = 64;
inline constexpr std::uint16_t kSectionCourtOffices = 65;    ///< offices, then disgraces
inline constexpr std::uint16_t kSectionCourtVacancies = 66;  ///< vacancies, then the decision ring
inline constexpr std::uint16_t kSectionCourtPetitions = 67;
inline constexpr std::uint16_t kSectionCourtServants = 68;
inline constexpr std::uint16_t kSectionCourtFavor = 69;
inline constexpr std::uint16_t kSectionCourtPortfolio = 70;
inline constexpr std::uint16_t kSectionCourtOrders = 71;  ///< the ring of portfolio orders

// ---- E12-T03: the throne crisis (schema >= 16). Default (empty) sections are omitted. ----
inline constexpr std::uint16_t kSectionRealm = 72;
inline constexpr std::uint16_t kSectionSuspicion = 73;
inline constexpr std::uint16_t kSectionThrone = 74;  ///< claims, then their support
inline constexpr std::uint16_t kSectionPlots = 75;   ///< plots, then their members
inline constexpr std::uint16_t kSectionDenunciations = 76;
inline constexpr std::uint16_t kSectionStances = 77;
inline constexpr std::uint16_t kSectionCoupLog = 78;  ///< the ring of coup outcomes

// ---- E30-T03: the game (schema >= 17). Written only with a game; empty tables are omitted. ----
inline constexpr std::uint16_t kSectionGameSetup = 84;
inline constexpr std::uint16_t kSectionGoals = 85;
inline constexpr std::uint16_t kSectionKeyDecisions = 86;
inline constexpr std::uint16_t kSectionScoreHistory = 87;

// ---- E16-T03: armies and the war (schema >= 18). Default (empty) sections are omitted; 103 is reserved.
// ----
inline constexpr std::uint16_t kSectionArmyMeta = 96;
inline constexpr std::uint16_t kSectionArmies = 97;
inline constexpr std::uint16_t kSectionArmyOrders = 98;
inline constexpr std::uint16_t kSectionFortresses = 99;
inline constexpr std::uint16_t kSectionSieges = 100;
inline constexpr std::uint16_t kSectionFronts = 101;     ///< the fronts, then the contributions of the houses
inline constexpr std::uint16_t kSectionBattleLog = 102;  ///< the ring of battle reports

// ---- E17-T03: the dynasty AI (schema >= 19). Default (empty) sections are omitted; 110 and 111 are
// reserved.
// ----
inline constexpr std::uint16_t kSectionAiMeta = 104;
inline constexpr std::uint16_t kSectionAiAgents = 105;
inline constexpr std::uint16_t kSectionAiGoals = 106;
inline constexpr std::uint16_t kSectionAiFrames = 107;
inline constexpr std::uint16_t kSectionAiCooldowns = 108;
inline constexpr std::uint16_t kSectionAiLog = 109;  ///< the rings of the decision log, one group per agent

// ---- E15-T03: the diplomacy (schema >= 20). Default (empty) sections are omitted; 119 is reserved. ----
inline constexpr std::uint16_t kSectionDiplMeta = 112;
inline constexpr std::uint16_t kSectionDiplRelations = 113;
inline constexpr std::uint16_t kSectionDiplMods = 114;
inline constexpr std::uint16_t kSectionDiplTreaties = 115;
inline constexpr std::uint16_t kSectionDiplOffers = 116;
inline constexpr std::uint16_t kSectionDiplFavors = 117;
inline constexpr std::uint16_t kSectionDiplLog = 118;  ///< the ring of the journal

// E31-T03. Sections 124..127 remain reserved for M2.
inline constexpr std::uint16_t kSectionRelMeta = 120;
inline constexpr std::uint16_t kSectionRelDynasties = 121;
inline constexpr std::uint16_t kSectionRelProvinces = 122;
inline constexpr std::uint16_t kSectionRelLog = 123;

/// A part of the hash that has content is never 0 (0 means "absent" and stays out of `total`).
[[nodiscard]] constexpr std::uint64_t nonzero(std::uint64_t hash) noexcept {
    return hash == 0 ? 1 : hash;
}

// Fields without a primitive of core::ByteWriter / core::HashStream / core::ByteReader, shared by the
// section writers (the same emitter feeds the file and the hash) and readers.
template <class Sink>
void write_i8(Sink& out, std::int8_t value) {
    out.u8(static_cast<std::uint8_t>(value));
}

template <class Sink>
void write_i16(Sink& out, std::int16_t value) {
    out.u16(static_cast<std::uint16_t>(value));
}

template <class Sink>
void write_date(Sink& out, Date date) {
    out.i32(date.days());
}

/// Reads a one-byte enumeration into `value`; false for a raw value outside [first, last].
template <class Enum>
bool read_enum(core::ByteReader& in, Enum& value, std::uint8_t first, std::uint8_t last) {
    const std::uint8_t raw = in.u8();
    value = static_cast<Enum>(raw);
    return raw >= first && raw <= last;
}

inline std::int8_t read_i8(core::ByteReader& in) {
    return static_cast<std::int8_t>(in.u8());
}

inline std::int16_t read_i16(core::ByteReader& in) {
    return static_cast<std::int16_t>(in.u16());
}

inline Date read_date(core::ByteReader& in) {
    return Date::from_days(in.i32());
}

/// Reads `u32 count | count rows` into `rows`: the count is checked against `limit` and against what
/// the rest of the section can hold (`min_row_bytes` per row) before any memory is reserved, and the keys
/// of `projection` must strictly ascend. `read_row(in, row)` fills one row and returns false when the row is
/// malformed. Shared by the sections of the family (E8-T03), the events (E11-T03), the court (E10-T03) and
/// the feuds (E7-T26), the throne crisis (E12-T03) and the game (E30-T03).
template <class Rows, class Projection, class ReadRow>
bool read_ordered_rows(core::ByteReader& in,
                       Rows& rows,
                       std::size_t limit,
                       std::size_t min_row_bytes,
                       Projection projection,
                       ReadRow read_row) {
    const std::uint32_t count = in.u32();
    if (!in.ok() || count > limit || !in.can_hold(count, min_row_bytes)) {
        return false;
    }
    using Row = typename Rows::value_type;
    using Key = std::remove_cvref_t<std::invoke_result_t<Projection, Row>>;
    std::optional<Key> previous;
    rows.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        Row row;
        if (!read_row(in, row)) {
            return false;
        }
        const Key key = std::invoke(projection, row);
        if (previous && key <= *previous) {
            return false;
        }
        previous = key;
        rows.push_back(std::move(row));
    }
    return true;
}

}  // namespace pat::sim::detail
