#pragma once

#include "pat/sim/date.hpp"
#include "pat/sim/entity_ids.hpp"
#include "pat/sim/religion/rules.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace pat::sim::religion {

// Stable codes from religion-model.md section 3. M2 stance codes are reserved, not writable in M1.
enum class FaithStance : std::uint8_t { Support = 1, Schism = 2, Convert = 3, Found = 4 };
enum class HeadForm : std::uint8_t { Locum = 1, Patriarch = 2, Synod = 3 };
enum class ChurchAgenda : std::uint8_t { RestorePatriarchate = 1, ResistControl = 2, SuppressSchism = 3 };
enum class ChurchPolicy : std::uint8_t { Tolerance = 0, Normal = 1, Persecution = 2 };
enum class CouncilStage : std::uint8_t { None = 0, Convened = 1 };
enum class CouncilOutcome : std::uint8_t {
    Elected = 1,
    SynodEstablished = 2,
    Vetoed = 3,
    Lapsed = 4,
    EventSet = 5
};
enum class DonationPurpose : std::uint8_t { General = 0, Council = 1 };
enum class ReligionReason : std::uint16_t {
    Drift = 1,
    Donation = 2,
    StanceStart = 3,
    StanceApplied = 4,
    MixedMarriage = 5,
    Council = 6,
    Veto = 7,
    Scenario = 8
};
enum class LogKind : std::uint8_t {
    StanceStarted = 1,
    StanceCancelled = 2,
    StanceApplied = 3,
    Donation = 4,
    PolicyChanged = 5,
    AgendaChanged = 6,
    HeadChanged = 7,
    CouncilConvened = 8,
    CouncilResolved = 9,
    ShareBand = 10,
    FavorBand = 11,
    Metric = 12,
    AiStance = 13  ///< Three ordered rows: subject house, a term code, b signed contribution.
};
inline constexpr std::uint8_t kEmptyFaith = 0xFF;

struct ReligionMeta {
    std::uint8_t enabled = 0;
    std::uint8_t official_faith = 0;
    std::uint32_t log_seq = 0;  // Last issued sequence, not the next one.
    std::uint32_t stance_changes = 0, councils = 0, vetoes = 0;
    std::uint16_t ob_avg_pm = 0;
    std::uint8_t default_faith = 0;  // A sparse province inherits this scenario choice.
    bool operator==(const ReligionMeta&) const = default;
};
struct ChurchState {
    HeadForm head_form = HeadForm::Locum;
    std::uint16_t head_key = 0;
    Date head_since = kNoDate;
    std::int32_t authority_x100 = 0, unity_x100 = 0, dependence_x100 = 0;
    std::int64_t wealth_kop = 0;
    ChurchAgenda agenda = ChurchAgenda::RestorePatriarchate;
    Date agenda_since = kNoDate;
    ChurchPolicy policy = ChurchPolicy::Normal;
    Date policy_locked_until = kNoDate;
    std::int32_t veto_heat_x100 = 0, conflict_sent_x100 = 0;
    CouncilStage council_stage = CouncilStage::None;
    HeadForm council_form = HeadForm::Patriarch;
    Date council_opened = kNoDate, council_due = kNoDate, council_ready = kNoDate;
    std::int32_t council_pressure_x100 = 0, council_support_x100 = 0;
    bool operator==(const ChurchState&) const = default;
};
struct DynastyFaithRow {
    DynastyId dynasty;
    std::uint8_t faith = 0;
    FaithStance stance = FaithStance::Support;
    std::int32_t favor_x100 = 0, month_gain_x100 = 0;
    Date since = kNoDate, cooldown_until = kNoDate;
    std::uint8_t pending_target = 0;
    Date pending_since = kNoDate, pending_due = kNoDate, donate_ready = kNoDate;
    std::uint8_t council_donated = 0, sub = 0, hidden = 0;
    Date locked_until = kNoDate;
    bool operator==(const DynastyFaithRow&) const = default;
};
inline void clear_pending_stance(DynastyFaithRow& row) noexcept {
    row.pending_target = 0;
    row.pending_since = row.pending_due = kNoDate;
}

struct ProvinceFaithRow {
    ProvinceId province;
    std::array<std::uint8_t, kMaxShareSlots> faith{kEmptyFaith, kEmptyFaith, kEmptyFaith, kEmptyFaith};
    std::array<std::uint16_t, kMaxShareSlots> share_pm{};
    std::array<std::int16_t, kMaxShareSlots> carry{};
    std::uint8_t band = 0x0F, flags = 0;
    bool operator==(const ProvinceFaithRow&) const = default;
};
struct LogEntry {
    std::uint32_t seq = 0;
    Date date = kNoDate;
    LogKind kind = LogKind::Metric;
    std::uint32_t subject = 0;
    std::int32_t a = 0, b = 0;
    bool operator==(const LogEntry&) const = default;
};
struct State {
    ReligionMeta meta;
    ChurchState church;
    std::vector<DynastyFaithRow> dynasties;
    std::vector<ProvinceFaithRow> provinces;
    std::vector<LogEntry> log;
    bool operator==(const State&) const = default;
};

// Derived from the rules on installation or load. Never part of the world payload.
struct ValidationContext {
    std::array<std::uint8_t, kMaxFaiths + 1> status{}, family{};
    std::array<bool, kMaxFaiths + 1> mixed_marriage{};
    std::vector<std::string> keys;  ///< Owned by the snapshot, indexed by stable faith id. Zero is empty.
    std::int32_t marriage_mixed_penalty = 0;
    std::uint64_t rules_hash = 0;
    std::int32_t favor_baseline_x100 = 0, schism_cap_x100 = 0;
    std::uint8_t default_band = 0x0F;
    bool operator==(const ValidationContext&) const = default;
};

}  // namespace pat::sim::religion
