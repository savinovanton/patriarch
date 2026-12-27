// World-owned throne crisis tables (E12-T02, docs/dev/throne-crisis-model.md sections 4 and 12): the
// storage API, the derived indexes and the structural invariants C-1...C-3, C-6...C-11 and C-13...C-15.
// No rules here: the invariants that need CrisisRules are check_crisis_invariants() (crisis_invariants.cpp);
// C-4 and C-5 are properties of the recalculation sequence (E12-T05, T06) and C-12 of the money (E12-T12,
// T15). The commands and systems are E12-T05 and later; persistence and hashing are E12-T03.

#include "pat/sim/crisis/agenda_economy.hpp"
#include "pat/sim/crisis/tables.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "sorted_rows.hpp"

namespace pat::sim {
namespace {

using detail::append_ring;
using detail::enum_in;
using detail::erase_sorted;
using detail::find_row;
using detail::insert_sorted;
using detail::kMaxCounter;
using detail::ordered_unique;
using detail::replace_row;

bool points_ok(std::int32_t value) {
    return value >= 0 && value <= crisis::kMaxPointsX100;
}

bool signed_points_ok(std::int32_t value) {
    return value >= -crisis::kMaxPointsX100 && value <= crisis::kMaxPointsX100;
}

std::pair<crisis::PlotId, CharacterId> member_key(const crisis::PlotMember& row) {
    return {row.plot, row.character};
}

std::pair<DynastyId, DynastyId> denunciation_pair(const crisis::Denunciation& row) {
    return {row.denouncer, row.accused};
}

bool agenda_shape(const std::array<crisis::AgendaItem, crisis::kProjectCount>& agenda) {
    std::uint8_t seen = 0;
    for (const crisis::AgendaItem& item : agenda) {
        if (item.project == 0) {
            if (!(item == crisis::AgendaItem{})) {
                return false;  // hidden state in an empty slot
            }
            continue;
        }
        if (item.project > crisis::kProjectCount || (seen & (1U << item.project)) != 0 ||
            item.level < crisis::kMinAgendaLevel || item.level > crisis::kMaxAgendaLevel ||
            !is_sane_date(item.since) || !points_ok(item.progress_x100)) {
            return false;
        }
        seen = static_cast<std::uint8_t>(seen | (1U << item.project));
    }
    return true;
}

bool coup_log_shape(const crisis::CoupLogEntry& row) {
    if (row.plot == 0 || !is_sane_date(row.date) || !enum_in(row.outcome, 1, crisis::kLastCoupOutcome) ||
        !std::ranges::all_of(row.terms, points_ok)) {
        return false;
    }
    if (row.outcome == crisis::CoupOutcome::PlotExposed) {
        return row.roll == 0 && row.p_success == 0 && row.p_partial == 0 && row.severity == 0;
    }
    const bool failed = row.outcome == crisis::CoupOutcome::Failed;
    if (failed ? (row.severity < 1 || row.severity > crisis::kMaxCoupSeverity) : row.severity != 0) {
        return false;
    }
    return row.roll < crisis::kPermille && row.p_success + row.p_partial <= crisis::kPermille;
}

crisis::Indexes build_indexes(const crisis::State& state) {
    crisis::Indexes index;
    for (const crisis::PlotMember& row : state.members) {
        index.plot_by_member.emplace_back(row.character, row.plot);
    }
    for (const crisis::Claim& row : state.claims) {
        index.claim_by_house.emplace_back(row.house, row.claimant);
    }
    std::ranges::sort(index.plot_by_member);
    std::ranges::sort(index.claim_by_house);
    return index;
}

bool tables_empty(const crisis::State& state) {
    return state.suspicion.empty() && state.claims.empty() && state.support.empty() && state.plots.empty() &&
           state.members.empty() && state.denunciations.empty() && state.stances.empty() &&
           state.coup_log.empty();
}

}  // namespace

// ---- shapes shared by the writers and the invariants
// -------------------------------------------------------

bool World::crisis_tables_writable() const noexcept {
    return dynasty_mode() && crisis_.realm.enabled == 1 && is_sane_date(today());
}

const char* World::crisis_realm_problem(const crisis::Realm& r) const {
    if (r.enabled > 1) {
        return "C-13: enabled is neither 0 nor 1";
    }
    if (r.enabled == 0) {
        crisis::Realm blank;
        blank.next_plot_id = r.next_plot_id;
        blank.next_denunciation_id = r.next_denunciation_id;
        blank.next_log_seq = r.next_log_seq;
        return r == blank ? nullptr : "C-13: a disabled realm is not default";
    }
    if (!exists(r.throne_house) || !exists(r.line_house)) {
        return "C-2: unknown throne or line house";
    }
    if (r.emperor.valid()) {
        if (!living_or_just_dead(r.emperor) || characters_.dynasty[r.emperor.index()] != r.throne_house) {
            return "C-2: the emperor is not a living member of the throne house";
        }
        if (r.interregnum_since != kNoDate || r.interregnum_until != kNoDate ||
            r.interregnum_reason != crisis::InterregnumReason::None || !is_sane_date(r.reign_start)) {
            return "C-2: an occupied throne has an interregnum or no reign start";
        }
    } else {
        if (!is_sane_date(r.interregnum_since) || !is_sane_date(r.interregnum_until) ||
            r.interregnum_until < r.interregnum_since ||
            !enum_in(r.interregnum_reason, 1, crisis::kLastInterregnumReason)) {
            return "C-2: a vacant throne has a bad interregnum";
        }
        if (r.phase != crisis::kCoupWindowPhase) {
            return "C-2: a vacant throne outside phase 3";
        }
    }
    if (!is_sane_date_or_none(r.reign_start) || !is_sane_date_or_none(r.last_calc) ||
        !is_sane_date_or_none(r.phase_since) || !is_sane_date_or_none(r.illness_since) ||
        !is_sane_date_or_none(r.protect_until) || !is_sane_date_or_none(r.agenda_date)) {
        return "C-2: a realm date is not sane";
    }
    if (!points_ok(r.stability_x100) || !points_ok(r.authority_x100) || !points_ok(r.guard_control_x100) ||
        !points_ok(r.war_fatigue_x100) || !points_ok(r.church_conflict_x100) ||
        !points_ok(r.external_pressure_x100) || !points_ok(r.purge_heat_x100) ||
        !signed_points_ok(r.stability_delta_x100) || !signed_points_ok(r.guard_shift_x100) ||
        !std::ranges::all_of(r.contrib_x100, signed_points_ok) ||
        !std::ranges::all_of(r.target_x100, signed_points_ok)) {
        return "C-3: a realm value is out of range";
    }
    if (r.band > crisis::kMaxStabilityBand || r.phase > crisis::kMaxPhase ||
        r.max_phase > crisis::kMaxPhase || r.max_phase < r.phase ||
        (r.flags & ~crisis::kRealmFlagMask) != 0 ||
        static_cast<std::uint8_t>(r.illness) > crisis::kLastIllness) {
        return "C-2: a realm band, phase, flag or illness is unknown";
    }
    if (!agenda_shape(r.agenda) || r.agenda_noise_pm < -crisis::kMaxAgendaNoisePm ||
        r.agenda_noise_pm > crisis::kMaxAgendaNoisePm) {
        return "C-2: a malformed agenda";
    }
    if (r.purge_target.valid() && !exists(r.purge_target)) {
        return "C-2: the purge targets an unknown dynasty";
    }
    return nullptr;
}

bool World::crisis_plot_ok(const crisis::Plot& row) const {
    if (!enum_in(row.kind, 1, crisis::kLastPlotKind) || !enum_in(row.state, 1, crisis::kLastPlotState) ||
        !exists(row.organizer) || !living_or_just_dead(row.organizer_char) ||
        !living_or_just_dead(row.candidate) || (row.target.valid() && !exists(row.target)) ||
        !is_sane_date(row.created) || row.created > today() || (row.known & ~crisis::kPlotKnownMask) != 0) {
        return false;
    }
    if (!points_ok(row.readiness_x100) || !points_ok(row.secrecy_x100) || !points_ok(row.exposure_x100)) {
        return false;
    }
    if (row.state == crisis::PlotState::Ready && row.readiness_x100 < crisis::kMaxPointsX100) {
        return false;  // C-8: a ready plot has finished its preparation
    }
    if (row.state == crisis::PlotState::Executing) {
        return is_sane_date(row.decision) && row.decision >= row.created && row.decision <= today();  // C-8
    }
    return row.decision == kNoDate;
}

bool World::crisis_member_ok(const crisis::PlotMember& row) const {
    return row.plot != 0 && living_or_just_dead(row.character) && exists(row.dynasty) &&
           enum_in(row.role, 1, crisis::kLastPlotRole) && is_sane_date(row.joined) && row.joined <= today() &&
           std::ranges::all_of(row.contrib, [](std::int16_t points) { return points >= 0; });
}

// ---- realm
// -------------------------------------------------------------------------------------------------

bool World::mortality_shielded(CharacterId id, Date date) const noexcept {
    const auto& realm = crisis_.realm;
    return realm.enabled == 1 && realm.emperor == id && realm.protect_until != kNoDate &&
           date < realm.protect_until && is_alive(id);
}

bool World::can_set_crisis_realm(const crisis::Realm& row) const {
    return dynasty_mode() && is_sane_date(today()) && crisis_realm_problem(row) == nullptr &&
           (row.enabled != 0 || tables_empty(crisis_));
}

bool World::set_crisis_realm(const crisis::Realm& row) {
    if (!can_set_crisis_realm(row)) {
        return false;
    }
    const auto prior_shift = crisis::agenda_crown_tax_shift(*this);
    if (row.enabled == 0) {
        crisis_ = crisis::State{};
        crisis_index_ = crisis::Indexes{};
    } else {
        crisis::Realm next = row;
        next.next_plot_id = crisis_.realm.next_plot_id;
        next.next_denunciation_id = crisis_.realm.next_denunciation_id;
        next.next_log_seq = crisis_.realm.next_log_seq;
        crisis_.realm = next;
    }
    // The agenda changes effective tax levels only on Crown lands. Cached and freshly loaded
    // provinces must apply the same tax rate, including when a scenario disables the agenda.
    if (prior_shift != crisis::agenda_crown_tax_shift(*this)) {
        const auto& owners = economy_.provinces.owner_kind;
        for (std::size_t p = 0; p < owners.size(); ++p) {
            if (owners[p] == static_cast<std::uint8_t>(economy::OwnerKind::Crown))
                modifier_cache_.mark(p);
        }
    }
    return true;
}

// ---- suspicion
// ---------------------------------------------------------------------------------------------

bool World::set_crisis_suspicion(const crisis::Suspicion& row) {
    if (!crisis_tables_writable() || !exists(row.dynasty) || !points_ok(row.value_x100) ||
        row.band > crisis::kMaxSuspicionBand) {
        return false;
    }
    if (row.value_x100 == 0 && row.band == 0) {
        detail::erase_row(crisis_.suspicion, row.dynasty, &crisis::Suspicion::dynasty);
        return true;
    }
    if (!is_sane_date(row.since) || row.since > today() ||
        (crisis_suspicion_row(row.dynasty) == nullptr &&
         crisis_.suspicion.size() >= crisis::kMaxSuspicionRows)) {
        return false;
    }
    replace_row(crisis_.suspicion, row, &crisis::Suspicion::dynasty);
    return true;
}

const crisis::Suspicion* World::crisis_suspicion_row(DynastyId dynasty) const {
    return find_row(crisis_.suspicion, dynasty, &crisis::Suspicion::dynasty);
}

std::int32_t World::crisis_suspicion_x100(DynastyId dynasty) const {
    const crisis::Suspicion* row = crisis_suspicion_row(dynasty);
    return row == nullptr ? 0 : row->value_x100;
}

// ---- claims and support
// ------------------------------------------------------------------------------------

bool World::set_crisis_claim(const crisis::Claim& row) {
    if (!crisis_tables_writable() || !is_alive(row.claimant) || !exists(row.house) ||
        characters_.dynasty[row.claimant.index()] != row.house ||
        !enum_in(row.basis, 1, crisis::kLastClaimBasis) || !is_sane_date(row.pressed) ||
        row.pressed > today() || (row.flags & ~crisis::kClaimFlagMask) != 0) {
        return false;
    }
    const crisis::Claim* existing = find_crisis_claim(row.claimant);
    if (existing == nullptr && crisis_.claims.size() >= crisis::kMaxClaims) {
        return false;
    }
    if (existing != nullptr) {
        erase_sorted(crisis_index_.claim_by_house, std::pair{existing->house, row.claimant});
    }
    replace_row(crisis_.claims, row, &crisis::Claim::claimant);
    insert_sorted(crisis_index_.claim_by_house, std::pair{row.house, row.claimant});
    return true;
}

bool World::remove_crisis_claim(CharacterId claimant) {
    const crisis::Claim* existing = find_crisis_claim(claimant);
    if (existing == nullptr) {
        return false;
    }
    erase_sorted(crisis_index_.claim_by_house, std::pair{existing->house, claimant});
    return detail::erase_row(crisis_.claims, claimant, &crisis::Claim::claimant);
}

const crisis::Claim* World::find_crisis_claim(CharacterId claimant) const {
    return find_row(crisis_.claims, claimant, &crisis::Claim::claimant);
}

std::vector<CharacterId> World::crisis_claims_of(DynastyId house) const {
    std::vector<CharacterId> claimants;
    const auto& pairs = crisis_index_.claim_by_house;
    auto position = std::ranges::lower_bound(pairs, house, {}, [](const auto& pair) { return pair.first; });
    for (; position != pairs.end() && position->first == house; ++position) {
        claimants.push_back(position->second);
    }
    return claimants;
}

bool World::set_crisis_claim_support(const crisis::ClaimSupport& row, bool allow_nominee) {
    if (!crisis_tables_writable() || !exists(row.house) ||
        (allow_nominee ? !is_alive(row.claimant) : find_crisis_claim(row.claimant) == nullptr) ||
        !is_sane_date(row.since) || row.since > today()) {
        return false;
    }
    if (find_crisis_claim_support(row.house) == nullptr &&
        crisis_.support.size() >= crisis::kMaxClaimSupport) {
        return false;
    }
    replace_row(crisis_.support, row, &crisis::ClaimSupport::house);
    return true;
}

bool World::remove_crisis_claim_support(DynastyId house) {
    return detail::erase_row(crisis_.support, house, &crisis::ClaimSupport::house);
}

const crisis::ClaimSupport* World::find_crisis_claim_support(DynastyId house) const {
    return find_row(crisis_.support, house, &crisis::ClaimSupport::house);
}

// ---- plots and members
// -------------------------------------------------------------------------------------

std::optional<crisis::PlotId> World::add_crisis_plot(crisis::Plot row) {
    crisis::Realm& realm = crisis_.realm;
    if (!crisis_tables_writable() || crisis_.plots.size() >= crisis::kMaxPlots ||
        crisis_.members.size() >= crisis::kMaxPlotMembers || realm.next_plot_id == kMaxCounter) {
        return std::nullopt;
    }
    if (row.state != crisis::PlotState::Forming || !is_alive(row.organizer_char) ||
        !is_alive(row.candidate) || characters_.dynasty[row.organizer_char.index()] != row.organizer ||
        crisis_plot_of(row.organizer_char) != 0 ||
        std::ranges::any_of(crisis_.plots,
                            [&](const crisis::Plot& plot) { return plot.organizer == row.organizer; })) {
        return std::nullopt;
    }
    row.id = realm.next_plot_id;
    if (!crisis_plot_ok(row)) {
        return std::nullopt;
    }
    ++realm.next_plot_id;
    crisis_.plots.push_back(row);  // ids ascend
    crisis::PlotMember organizer;
    organizer.plot = row.id;
    organizer.character = row.organizer_char;
    organizer.dynasty = row.organizer;
    organizer.role = crisis::PlotRole::Organizer;
    organizer.joined = row.created;
    replace_row(crisis_.members, organizer, member_key);
    insert_sorted(crisis_index_.plot_by_member, std::pair{organizer.character, row.id});
    return row.id;
}

bool World::update_crisis_plot(const crisis::Plot& row) {
    const crisis::Plot* existing = find_crisis_plot(row.id);
    if (existing == nullptr || !crisis_tables_writable() || row.kind != existing->kind ||
        row.organizer != existing->organizer || row.organizer_char != existing->organizer_char ||
        row.created != existing->created || !crisis_plot_ok(row)) {
        return false;
    }
    *detail::row_position(crisis_.plots, row.id, &crisis::Plot::id) = row;
    return true;
}

bool World::remove_crisis_plot(crisis::PlotId id) {
    if (find_crisis_plot(id) == nullptr) {
        return false;
    }
    const auto [first, last] = std::ranges::equal_range(crisis_.members, id, {}, &crisis::PlotMember::plot);
    for (auto position = first; position != last; ++position) {
        erase_sorted(crisis_index_.plot_by_member, std::pair{position->character, id});
    }
    crisis_.members.erase(first, last);
    return detail::erase_row(crisis_.plots, id, &crisis::Plot::id);
}

const crisis::Plot* World::find_crisis_plot(crisis::PlotId id) const {
    return find_row(crisis_.plots, id, &crisis::Plot::id);
}

bool World::add_crisis_plot_member(const crisis::PlotMember& row) {
    const crisis::Plot* plot = find_crisis_plot(row.plot);
    if (plot == nullptr || !crisis_tables_writable() || row.role != crisis::PlotRole::Member ||
        !is_alive(row.character) || characters_.dynasty[row.character.index()] != row.dynasty ||
        crisis_plot_of(row.character) != 0 || row.joined < plot->created || !crisis_member_ok(row) ||
        crisis_.members.size() >= crisis::kMaxPlotMembers ||
        crisis_plot_members(row.plot).size() >= crisis::kMaxMembersPerPlot) {
        return false;
    }
    replace_row(crisis_.members, row, member_key);
    insert_sorted(crisis_index_.plot_by_member, std::pair{row.character, row.plot});
    return true;
}

bool World::update_crisis_plot_member(const crisis::PlotMember& row) {
    const crisis::PlotMember* existing = find_crisis_plot_member(row.plot, row.character);
    if (existing == nullptr || !crisis_tables_writable() || row.dynasty != existing->dynasty ||
        row.role != existing->role || row.joined != existing->joined || !crisis_member_ok(row)) {
        return false;
    }
    replace_row(crisis_.members, row, member_key);
    return true;
}

bool World::remove_crisis_plot_member(crisis::PlotId plot, CharacterId character) {
    const crisis::PlotMember* existing = find_crisis_plot_member(plot, character);
    if (existing == nullptr || existing->role == crisis::PlotRole::Organizer) {
        return false;
    }
    erase_sorted(crisis_index_.plot_by_member, std::pair{character, plot});
    return detail::erase_row(crisis_.members, std::pair{plot, character}, member_key);
}

const crisis::PlotMember* World::find_crisis_plot_member(crisis::PlotId plot, CharacterId character) const {
    return find_row(crisis_.members, std::pair{plot, character}, member_key);
}

std::span<const crisis::PlotMember> World::crisis_plot_members(crisis::PlotId plot) const {
    const auto range = std::ranges::equal_range(crisis_.members, plot, {}, &crisis::PlotMember::plot);
    return {range.begin(), range.end()};
}

crisis::PlotId World::crisis_plot_of(CharacterId character) const {
    const auto& pairs = crisis_index_.plot_by_member;
    const auto position =
        std::ranges::lower_bound(pairs, character, {}, [](const auto& pair) { return pair.first; });
    return position != pairs.end() && position->first == character ? position->second : 0;
}

// ---- denunciations
// -----------------------------------------------------------------------------------------

bool World::can_add_crisis_denunciation(const crisis::Denunciation& row) const {
    const crisis::Realm& realm = crisis_.realm;
    if (!crisis_tables_writable() || crisis_.denunciations.size() >= crisis::kMaxDenunciations ||
        realm.next_denunciation_id == kMaxCounter) {
        return false;
    }
    if (!exists(row.denouncer) || !exists(row.accused) || row.denouncer == row.accused ||
        row.plot >= realm.next_plot_id || !is_sane_date(row.filed) || row.filed > today() ||
        !is_sane_date(row.resolve_on) || row.resolve_on < row.filed ||
        std::ranges::any_of(
            crisis_.denunciations,
            [&](const crisis::Denunciation& other) {
                return denunciation_pair(other) == denunciation_pair(row);
            })) {
        return false;
    }
    return true;
}

std::optional<crisis::DenunciationId> World::add_crisis_denunciation(crisis::Denunciation row) {
    if (!can_add_crisis_denunciation(row))
        return std::nullopt;
    row.id = crisis_.realm.next_denunciation_id++;
    crisis_.denunciations.push_back(row);  // ids ascend
    return row.id;
}

bool World::remove_crisis_denunciation(crisis::DenunciationId id) {
    return detail::erase_row(crisis_.denunciations, id, &crisis::Denunciation::id);
}

const crisis::Denunciation* World::find_crisis_denunciation(crisis::DenunciationId id) const {
    return find_row(crisis_.denunciations, id, &crisis::Denunciation::id);
}

// ---- stances
// -----------------------------------------------------------------------------------------------

bool World::set_crisis_stance(const crisis::StanceRow& row) {
    if (!crisis_tables_writable() || !exists(row.dynasty) || !crisis::is_assignable_stance(row.stance) ||
        !signed_points_ok(row.loyalty_x100) || !is_sane_date(row.since) || row.since > today() ||
        !is_sane_date_or_none(row.last_review)) {
        return false;
    }
    if (find_crisis_stance(row.dynasty) == nullptr && crisis_.stances.size() >= crisis::kMaxStances) {
        return false;
    }
    replace_row(crisis_.stances, row, &crisis::StanceRow::dynasty);
    return true;
}

bool World::remove_crisis_stance(DynastyId dynasty) {
    return detail::erase_row(crisis_.stances, dynasty, &crisis::StanceRow::dynasty);
}

const crisis::StanceRow* World::find_crisis_stance(DynastyId dynasty) const {
    return find_row(crisis_.stances, dynasty, &crisis::StanceRow::dynasty);
}

// ---- the ring of coup outcomes
// -----------------------------------------------------------------------------

std::optional<crisis::CoupLogSeq> World::append_crisis_coup_log(crisis::CoupLogEntry row) {
    if (!crisis_tables_writable() || !coup_log_shape(row) || row.plot >= crisis_.realm.next_plot_id ||
        row.date > today() || !exists(row.organizer) || !exists(row.candidate) ||
        (row.target.valid() && !exists(row.target)) ||
        std::ranges::any_of(crisis_.coup_log,
                            [&](const crisis::CoupLogEntry& other) { return other.plot == row.plot; })) {
        return std::nullopt;
    }
    return append_ring(crisis_.coup_log, crisis::kCoupLogRing, crisis_.realm.next_log_seq, row);
}

void World::rebuild_crisis_indexes() {
    crisis_index_ = build_indexes(crisis_);
}

// ---- structural invariants
// ---------------------------------------------------------------------------------

void World::check_crisis_tables(std::vector<std::string>& bad) const {
    const auto fail = [&bad](std::string message) { bad.push_back(std::move(message)); };
    const crisis::State& s = crisis_;
    const crisis::Realm& realm = s.realm;

    // C-13: no crisis outside dynasty mode; a disabled crisis is the default state.
    if (s == crisis::State{}) {
        if (!(crisis_index_ == crisis::Indexes{})) {
            fail("C-14: the crisis indexes differ from a rebuild");
        }
        return;
    }
    if (!dynasty_mode()) {
        fail("C-13: crisis tables outside dynasty mode");
    }
    if (realm.enabled == 0) {
        fail("C-13: a disabled crisis has state");
    }

    // C-1: sizes, order, counters.
    if (s.suspicion.size() > crisis::kMaxSuspicionRows || s.claims.size() > crisis::kMaxClaims ||
        s.support.size() > crisis::kMaxClaimSupport || s.plots.size() > crisis::kMaxPlots ||
        s.members.size() > crisis::kMaxPlotMembers || s.denunciations.size() > crisis::kMaxDenunciations ||
        s.stances.size() > crisis::kMaxStances || s.coup_log.size() > crisis::kCoupLogRing) {
        fail("C-1: a crisis table exceeds its bound");
    }
    if (!ordered_unique(s.suspicion, &crisis::Suspicion::dynasty) ||
        !ordered_unique(s.claims, &crisis::Claim::claimant) ||
        !ordered_unique(s.support, &crisis::ClaimSupport::house) ||
        !ordered_unique(s.plots, &crisis::Plot::id) || !ordered_unique(s.members, member_key) ||
        !ordered_unique(s.denunciations, &crisis::Denunciation::id) ||
        !ordered_unique(s.stances, &crisis::StanceRow::dynasty) ||
        !ordered_unique(s.coup_log, &crisis::CoupLogEntry::seq)) {
        fail("C-1: crisis table keys are not unique and ordered");
        return;  // the lookups below require ordered tables
    }
    if (realm.next_plot_id == 0 || realm.next_denunciation_id == 0 || realm.next_log_seq == 0) {
        fail("C-1: bad crisis counters");
    }
    if ((!s.plots.empty() && s.plots.back().id >= realm.next_plot_id) ||
        (!s.denunciations.empty() && s.denunciations.back().id >= realm.next_denunciation_id) ||
        (!s.coup_log.empty() && s.coup_log.back().seq >= realm.next_log_seq)) {
        fail("C-1: a crisis id is not below its counter");
    }

    // C-2, C-3: the realm row.
    if (const char* problem = crisis_realm_problem(realm)) {
        fail(problem);
    }

    // C-3: suspicion.
    for (const crisis::Suspicion& row : s.suspicion) {
        if (!exists(row.dynasty) || !points_ok(row.value_x100) || row.band > crisis::kMaxSuspicionBand ||
            (row.value_x100 == 0 && row.band == 0) || !is_sane_date(row.since)) {
            fail(std::format("C-3: bad suspicion of dynasty {}", row.dynasty.value()));
        }
    }

    // C-9: claims and support.
    for (const crisis::Claim& row : s.claims) {
        if (!living_or_just_dead(row.claimant) || !exists(row.house) ||
            !enum_in(row.basis, 1, crisis::kLastClaimBasis) || !is_sane_date(row.pressed) ||
            (row.flags & ~crisis::kClaimFlagMask) != 0) {
            fail(std::format("C-9: bad claim of character {}", row.claimant.value()));
        }
    }
    for (const crisis::ClaimSupport& row : s.support) {
        if (!exists(row.house) || !exists(row.claimant) || !is_sane_date(row.since)) {
            fail(std::format("C-9: bad support of house {}", row.house.value()));
        }
    }

    // C-6, C-7, C-8: plots.
    std::vector<DynastyId> organizers;
    for (const crisis::Plot& row : s.plots) {
        if (!crisis_plot_ok(row)) {
            fail(std::format("C-6: plot {} is malformed", row.id));
        }
        organizers.push_back(row.organizer);
        const std::span<const crisis::PlotMember> members = crisis_plot_members(row.id);
        if (members.empty() || members.size() > crisis::kMaxMembersPerPlot) {
            fail(std::format("C-6: plot {} has no members or too many", row.id));
        }
        const auto organizer_rows = std::ranges::count_if(
            members, [](const crisis::PlotMember& m) { return m.role == crisis::PlotRole::Organizer; });
        const crisis::PlotMember* organizer = find_crisis_plot_member(row.id, row.organizer_char);
        if (organizer_rows != 1 || organizer == nullptr || organizer->role != crisis::PlotRole::Organizer ||
            organizer->dynasty != row.organizer) {
            fail(std::format("C-6: plot {} has no single organizer member", row.id));
        }
    }
    std::ranges::sort(organizers);
    if (std::ranges::adjacent_find(organizers) != organizers.end()) {
        fail("C-7: a house organizes two plots");
    }
    std::vector<CharacterId> participants;
    for (const crisis::PlotMember& row : s.members) {
        const crisis::Plot* plot = find_crisis_plot(row.plot);
        if (plot == nullptr || !crisis_member_ok(row) || row.joined < plot->created) {
            fail(std::format("C-6: bad member {} of plot {}", row.character.value(), row.plot));
        }
        participants.push_back(row.character);
    }
    std::ranges::sort(participants);
    if (std::ranges::adjacent_find(participants) != participants.end()) {
        fail("C-6: a character is in two plots");
    }

    // C-10: denunciations.
    std::vector<std::pair<DynastyId, DynastyId>> pairs;
    for (const crisis::Denunciation& row : s.denunciations) {
        if (!exists(row.denouncer) || !exists(row.accused) || row.denouncer == row.accused ||
            row.plot >= realm.next_plot_id || !is_sane_date(row.filed) || !is_sane_date(row.resolve_on) ||
            row.resolve_on < row.filed) {
            fail(std::format("C-10: denunciation {} is malformed", row.id));
        }
        pairs.push_back(denunciation_pair(row));
    }
    std::ranges::sort(pairs);
    if (std::ranges::adjacent_find(pairs) != pairs.end()) {
        fail("C-10: two unresolved denunciations of one pair");
    }

    // C-11: stances.
    for (const crisis::StanceRow& row : s.stances) {
        if (!exists(row.dynasty) || !crisis::is_assignable_stance(row.stance) ||
            !signed_points_ok(row.loyalty_x100) || !is_sane_date(row.since) ||
            !is_sane_date_or_none(row.last_review)) {
            fail(std::format("C-11: bad stance of dynasty {}", row.dynasty.value()));
        }
    }

    // C-15: the ring of outcomes, at most one per plot.
    std::vector<crisis::PlotId> logged;
    for (const crisis::CoupLogEntry& row : s.coup_log) {
        if (!coup_log_shape(row) || row.plot >= realm.next_plot_id || !exists(row.organizer) ||
            !exists(row.candidate) || (row.target.valid() && !exists(row.target))) {
            fail(std::format("C-15: coup log entry {} is malformed", row.seq));
        }
        logged.push_back(row.plot);
    }
    std::ranges::sort(logged);
    if (std::ranges::adjacent_find(logged) != logged.end()) {
        fail("C-15: a plot has two outcomes");
    }

    // C-14: the derived indexes equal a rebuild.
    if (!(crisis_index_ == build_indexes(s))) {
        fail("C-14: the crisis indexes differ from a rebuild");
    }
}

}  // namespace pat::sim
