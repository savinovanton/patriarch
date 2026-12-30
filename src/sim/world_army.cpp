// World-owned army tables (E16-T02, docs/dev/army-model.md sections 4, 6.2 and 13): the storage API, the
// derived indexes and the structural invariants A-1...A-12 and A-14. No rules here: the limits of the
// balance (per-owner counts, the largest army, the length of a levy) are check_army_invariants()
// (army/invariants.cpp). The parts of A-3 and A-8 that need the province graph (an edge exists, a path is a
// chain of edges) belong to the movement of E16-T07, which binds the graph to the provinces; A-11 to the
// battles (T09); A-13 to the property tests of T06/T10. Persistence and hashing are E16-T03.
//
// Due dates (arrive_on, ready_on) may be one day overdue: a daily system sees the due row on its day and
// its command is applied at the start of the next tick (army-model.md section 7.2), like the one-day
// tolerance of a dead commander (living_or_just_dead).

#include "pat/sim/army/tables.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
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
using detail::erase_row;
using detail::erase_sorted;
using detail::find_row;
using detail::insert_sorted;
using detail::kMaxCounter;
using detail::ordered_unique;
using detail::replace_row;

bool points_ok(std::int32_t value) {
    return value >= 0 && value <= army::kMaxMoraleX100;
}

/// The owner field matches the kind: a house for Dynasty, nothing otherwise.
bool owner_ok(const World& world, army::OwnerKind kind, DynastyId owner) {
    return kind == army::OwnerKind::Dynasty ? world.exists(owner) : !owner.valid();
}

const army::Army* army_led_by(const army::State& s, CharacterId commander, army::ArmyId except) {
    if (!commander.valid()) {
        return nullptr;
    }
    const auto it = std::ranges::find_if(
        s.armies, [&](const army::Army& a) { return a.commander == commander && a.id != except; });
    return it == s.armies.end() ? nullptr : &*it;
}

const army::Siege* siege_led_by(const army::State& s, army::ArmyId id) {
    const auto it = std::ranges::find(s.sieges, id, &army::Siege::lead_army);
    return it == s.sieges.end() ? nullptr : &*it;
}

/// Same place and same side: the derived indexes do not change.
bool same_place(const army::Army& a, const army::Army& b) {
    return a.pos_kind == b.pos_kind && a.province == b.province && a.side() == b.side();
}

/// Refresh only the changed province after its membership and the army row have been updated.
void refresh_contested(army::Indexes& index, const army::State& state, ProvinceId province) {
    auto it = std::ranges::lower_bound(index.by_province, std::pair{province, army::ArmyId{0}});
    bool contested = false;
    if (it != index.by_province.end() && it->first == province) {
        const auto side = find_row(state.armies, it->second, &army::Army::id)->side();
        for (++it; it != index.by_province.end() && it->first == province; ++it) {
            if (army::hostile(side, find_row(state.armies, it->second, &army::Army::id)->side())) {
                contested = true;
                break;
            }
        }
    }
    // Replace rather than append so a province with several arrivals is never duplicated.
    if (contested) {
        replace_row(index.contested, province, std::identity{});
    } else {
        erase_sorted(index.contested, province);
    }
}

army::Indexes build_indexes(const army::State& s) {
    army::Indexes index;
    std::vector<std::pair<ProvinceId, bool>> rebels;  // (province, the army is a rebel one), sorted
    for (const army::Army& a : s.armies) {            // ascending id
        if (a.pos_kind == army::PosKind::InProvince) {
            index.by_province.emplace_back(a.province, a.id);
            rebels.emplace_back(a.province, a.owner_kind == army::OwnerKind::Rebels);
        } else if (a.pos_kind == army::PosKind::OnEdge) {
            index.moving.push_back(a.id);
        }
    }
    std::ranges::sort(index.by_province);
    std::ranges::sort(rebels);
    for (std::size_t i = 0; i < rebels.size();) {
        std::size_t j = i;
        bool any_rebels = false;
        bool any_loyal = false;
        for (; j < rebels.size() && rebels[j].first == rebels[i].first; ++j) {
            (rebels[j].second ? any_rebels : any_loyal) = true;
        }
        if (any_rebels && any_loyal) {  // army::hostile() in M1
            index.contested.push_back(rebels[i].first);
        }
        i = j;
    }
    return index;
}

Date later(Date a, Date b) {
    return a == kNoDate ? b : (b == kNoDate ? a : std::max(a, b));
}

std::uint8_t weighted(std::uint8_t a, std::uint64_t wa, std::uint8_t b, std::uint64_t wb) {
    return static_cast<std::uint8_t>((a * wa + b * wb) / (wa + wb));
}

std::int32_t weighted(std::int32_t a, std::uint64_t wa, std::int32_t b, std::uint64_t wb) {
    // a, b are 0...10 000 (checked) and the weights at most 40 000: the products fit easily.
    const auto sum = static_cast<std::int64_t>(a) * static_cast<std::int64_t>(wa) +
                     static_cast<std::int64_t>(b) * static_cast<std::int64_t>(wb);
    return static_cast<std::int32_t>(sum / static_cast<std::int64_t>(wa + wb));
}

std::uint16_t add_u16(std::uint16_t a, std::uint16_t b) {
    const std::uint32_t sum = std::uint32_t{a} + b;
    return static_cast<std::uint16_t>(
        std::min<std::uint32_t>(sum, std::numeric_limits<std::uint16_t>::max()));
}

}  // namespace

// ---- shapes shared by the writers and the invariants
// -------------------------------------------------------

bool World::army_tables_writable() const noexcept {
    return dynasty_mode() && army_.meta.enabled == 1 && is_sane_date(today());
}

const char* World::army_problem(const army::Army& r) const {
    using army::OwnerKind;
    using army::PosKind;
    if (r.id == 0) {
        return "A-12: army id 0";
    }
    if (!enum_in(r.owner_kind, 1, army::kLastOwnerKindM1) || !owner_ok(*this, r.owner_kind, r.owner)) {
        return "A-5: unknown or forbidden owner";
    }
    if (!enum_in(r.tag, 1, army::kLastArmyTag) ||
        (r.tag == army::ArmyTag::Insurgents) != (r.owner_kind == OwnerKind::Rebels)) {
        return "A-5: the tag does not fit the owner";
    }
    if (r.tag == army::ArmyTag::Guard && r.owner_kind != OwnerKind::Crown) {
        return "A-7: the guard belongs to the crown";
    }
    if (r.size() == 0 || r.size() > army::kMaxArmySize) {
        return "A-1: army size out of range";
    }
    if (r.quality > army::kMaxQuality || r.experience > army::kMaxQuality || !points_ok(r.morale_x100) ||
        !points_ok(r.supply_x100)) {
        return "A-2: quality, experience, morale or supply out of range";
    }
    const Date overdue = today() - 1;
    bool placed = false;
    switch (r.pos_kind) {
        case PosKind::InProvince:
            placed = exists(r.province) && !r.to.valid() && r.arrive_on == kNoDate && r.front == 0;
            break;
        case PosKind::OnEdge:
            placed = exists(r.province) && exists(r.to) && r.province != r.to && is_sane_date(r.arrive_on) &&
                     r.arrive_on >= overdue && r.front == 0;
            break;
        case PosKind::OnFront:
            placed = exists(r.province) && !r.to.valid() && r.arrive_on == kNoDate &&
                     find_front(r.front) != nullptr;
            break;
        default:
            break;
    }
    if (!placed) {
        return "A-3: the army is not in one province, on one edge or on one front";
    }
    if (!exists(r.home)) {
        return "A-3: unknown home province";
    }
    if (!is_sane_date(r.raised_on) || r.raised_on > today()) {
        return "A-7: bad raising date";
    }
    if ((r.flags & ~army::kArmyFlagMask) != 0) {
        return "A-7: unknown army flags";
    }
    const bool timed = (r.flags & (army::kArmyTraining | army::kArmyResting)) != 0;
    if (timed ? !(is_sane_date(r.ready_on) && r.ready_on >= overdue) : r.ready_on != kNoDate) {
        return "A-7: training or rest without a due date in the future";
    }
    if (r.tag == army::ArmyTag::Levy ? !(is_sane_date(r.levy_until) && r.levy_until >= r.raised_on)
                                     : r.levy_until != kNoDate) {
        return "A-7: bad levy term";
    }
    if (r.wins > r.battles) {
        return "A-2: more wins than battles";
    }
    if (r.commander.valid()) {
        if (!living_or_just_dead(r.commander)) {
            return "A-4: the commander is not alive";
        }
        if (r.owner_kind == OwnerKind::Dynasty && characters_.dynasty[r.commander.index()] != r.owner) {
            return "A-4: the commander of a house army is not a member of the house";
        }
    }
    return nullptr;
}

const char* World::army_orders_problem(const army::Orders& r) const {
    if (find_army(r.army) == nullptr) {
        return "A-8: orders of an unknown army";
    }
    if (r.count < 1 || r.count > army::kMaxQueuedOrders) {
        return "A-8: bad number of queued orders";
    }
    for (std::size_t i = 0; i < army::kMaxQueuedOrders; ++i) {
        const army::OrderItem& item = r.items[i];
        if (i < r.count ? !(enum_in(item.kind, 1, army::kLastOrderKind) && exists(item.target))
                        : !(item == army::OrderItem{})) {
            return "A-8: bad queued order";
        }
    }
    if (r.path_len > army::kMaxPathSteps || r.path_pos > r.path_len) {
        return "A-8: bad path length or position";
    }
    for (std::size_t i = 0; i < army::kMaxPathSteps; ++i) {
        const std::uint16_t step = r.path[i];
        if (i < r.path_len ? !(step < provinces_.size() && (i == 0 || step != r.path[i - 1])) : step != 0) {
            return "A-8: bad path step";
        }
    }
    return nullptr;
}

const char* World::fortress_problem(const army::Fortress& r) const {
    if (!exists(r.province)) {
        return "A-9: fortress in an unknown province";
    }
    if (r.level > army::kMaxFortressLevel || !enum_in(r.holder, 1, army::kLastFortHolder) ||
        r.garrison > r.garrison_max || r.wall_pm > army::kMaxWallPm) {
        return "A-9: bad fortress level, holder, garrison or walls";
    }
    if (!is_sane_date_or_none(r.rebel_cooldown_until) || !is_sane_date_or_none(r.levy_cooldown_until)) {
        return "A-9: bad fortress cooldown";
    }
    return nullptr;
}

const char* World::siege_problem(const army::Siege& r) const {
    if (r.id == 0 || !exists(r.province)) {
        return "A-9: bad siege id or province";
    }
    if ((r.besieger_kind != army::OwnerKind::Crown && r.besieger_kind != army::OwnerKind::Dynasty) ||
        !owner_ok(*this, r.besieger_kind, r.besieger)) {
        return "A-9: the besiegers are neither the crown nor a house";
    }
    if (!is_sane_date(r.started) || r.started > today() ||
        (r.last_week != kNoDate &&
         (!is_sane_date(r.last_week) || r.last_week < r.started || r.last_week > today()))) {
        return "A-9: bad siege dates";
    }
    if (!enum_in(r.stage, 1, army::kLastSiegeStage) || r.assault_ordered > army::Siege::kAssaultRepulsed ||
        (r.assault_ordered == army::Siege::kAssaultRepulsed && r.last_week == kNoDate)) {
        return "A-9: bad siege stage";
    }
    const army::Fortress* fortress = find_fortress(r.province);
    if (fortress == nullptr || fortress->holder != army::FortHolder::Rebels) {
        return "A-9: the besieged fortress is not held by the rebels";
    }
    const army::Army* lead = find_army(r.lead_army);
    if (lead == nullptr || lead->pos_kind != army::PosKind::InProvince || lead->province != r.province ||
        lead->side() != r.side()) {
        return "A-9: no army of the besiegers stands at the siege";
    }
    return nullptr;
}

const char* World::front_problem(const army::Front& r) const {
    if (r.front < 1 || r.front > army::kFrontCount || !enum_in(r.state, 1, army::kLastFrontState)) {
        return "A-10: bad front slot or state";
    }
    if (!is_sane_date(r.state_since) || r.state_since > today() || !is_sane_date_or_none(r.call_since)) {
        return "A-10: bad front dates";
    }
    if (!points_ok(r.pressure_x100) || !points_ok(r.enemy_x100) || !points_ok(r.fatigue_x100) ||
        r.band < -1 || r.band > 1) {
        return "A-10: front pressure, enemy, fatigue or band out of range";
    }
    return nullptr;
}

const char* World::front_contribution_problem(const army::FrontContribution& r) const {
    if (find_front(r.front) == nullptr || !exists(r.dynasty)) {
        return "A-10: contribution to an unknown front or of an unknown house";
    }
    if (r.points_x100 < 0 || !is_sane_date(r.since) || (r.call_flags & ~army::kCallFlagMask) != 0) {
        return "A-10: bad contribution";
    }
    return nullptr;
}

const char* World::battle_report_problem(const army::BattleReport& r) const {
    if (!is_sane_date(r.date) || r.date > today() || !exists(r.province)) {
        return "A-12: bad battle date or province";
    }
    if (!enum_in(r.kind, 1, army::kLastBattleKind) || r.winner_side > 1 || r.p_win_pm > army::kPermille ||
        r.roll >= army::kPermille) {
        return "A-12: bad battle kind, winner or roll";
    }
    if ((r.retreat_to.valid() && !exists(r.retreat_to)) || r.siege >= army_.meta.next_siege_id) {
        return "A-12: bad retreat or siege of a battle";
    }
    for (const army::BattleSide& side : r.sides) {
        if (side.army >= army_.meta.next_army_id || !enum_in(side.owner_kind, 1, army::kLastOwnerKindM1) ||
            !owner_ok(*this, side.owner_kind, side.owner)) {
            return "A-12: bad side of a battle";
        }
        if (side.commander.valid()
                ? !(exists(side.commander) && enum_in(side.fate, 0, army::kLastCommanderFate))
                : side.fate != army::CommanderFate::Unharmed) {
            return "A-12: bad commander of a battle side";
        }
        for (std::size_t k = 0; k < army::kBranchCount; ++k) {
            if (side.losses[k] > side.comp_before[k]) {
                return "A-1: losses above the strength";
            }
        }
        if (!points_ok(side.morale_before) || !points_ok(side.morale_after)) {
            return "A-2: battle morale out of range";
        }
    }
    return nullptr;
}

// ---- meta, manpower --------------------------------------------------------------------------------------

bool World::enable_army(ProvinceId capital) {
    if (!dynasty_mode() || army_.meta.enabled != 0 || !is_sane_date(today()) ||
        (capital.valid() && !exists(capital))) {
        return false;
    }
    army_.meta.enabled = 1;
    army_.meta.capital = capital;
    return true;
}

std::uint32_t World::manpower(const army::Owner& owner) const {
    switch (owner.kind) {
        case army::OwnerKind::Crown:
            return army_.meta.crown_manpower;
        case army::OwnerKind::Dynasty:
            return economy_present() && exists(owner.dynasty)
                       ? economy_.dynasties.manpower_reserve[owner.dynasty.index()]
                       : 0;
        default:
            return 0;
    }
}

std::uint32_t World::spend_manpower(const army::Owner& owner, std::uint32_t count) {
    if (owner.kind == army::OwnerKind::Dynasty) {
        return spend_manpower(owner.dynasty, count);
    }
    if (owner.kind != army::OwnerKind::Crown || !army_tables_writable()) {
        return 0;
    }
    const std::uint32_t spent = std::min(army_.meta.crown_manpower, count);
    army_.meta.crown_manpower -= spent;
    return spent;
}

std::uint32_t World::add_manpower(const army::Owner& owner, std::uint32_t count) {
    std::uint32_t* reserve = nullptr;
    if (owner.kind == army::OwnerKind::Crown && army_tables_writable()) {
        reserve = &army_.meta.crown_manpower;
    } else if (owner.kind == army::OwnerKind::Dynasty && economy_present() && exists(owner.dynasty)) {
        reserve = &economy_.dynasties.manpower_reserve[owner.dynasty.index()];
    }
    if (reserve == nullptr) {
        return 0;
    }
    const std::uint32_t added = std::min(count, std::numeric_limits<std::uint32_t>::max() - *reserve);
    *reserve += added;
    return added;
}

bool World::receive_army_recruit_quotas() {
    if (!army_enabled() || !economy_present())
        return false;
    const auto& outcomes = economy_.outcomes;
    for (std::size_t row = 0; row < outcomes.size(); ++row) {
        if (outcomes.seq[row] < army_.meta.quota_cursor)
            continue;
        if (outcomes.kind[row] == static_cast<std::uint8_t>(economy::QuotaKind::Recruits)) {
            const auto delivered = static_cast<std::uint64_t>(outcomes.delivered[row]);
            if (delivered > std::numeric_limits<std::uint32_t>::max() - army_.meta.crown_manpower)
                return false;
            army_.meta.crown_manpower += static_cast<std::uint32_t>(delivered);
        }
        army_.meta.quota_cursor = outcomes.seq[row] + 1;
    }
    return true;
}

bool World::set_army_cursors(std::uint32_t incident_cursor, std::uint32_t quota_cursor) {
    const std::uint32_t incidents = economy_present() ? economy_.meta.next_incident_seq : 0;
    const std::uint32_t outcomes = economy_present() ? economy_.meta.next_outcome_seq : 0;
    army::Meta& meta = army_.meta;
    if (!army_tables_writable() || incident_cursor < meta.incident_cursor ||
        quota_cursor < meta.quota_cursor || incident_cursor > incidents || quota_cursor > outcomes) {
        return false;
    }
    meta.incident_cursor = incident_cursor;
    meta.quota_cursor = quota_cursor;
    return true;
}

bool World::set_army_monthly_dates(Date last_upkeep, Date last_front) {
    army::Meta& meta = army_.meta;
    const auto ok = [&](Date value, Date previous) {
        return value == kNoDate ||
               (is_sane_date(value) && value <= today() && later(value, previous) == value);
    };
    if (!army_tables_writable() || !ok(last_upkeep, meta.last_upkeep) || !ok(last_front, meta.last_front)) {
        return false;
    }
    meta.last_upkeep = later(meta.last_upkeep, last_upkeep);
    meta.last_front = later(meta.last_front, last_front);
    return true;
}

// ---- armies ----------------------------------------------------------------------------------------------

const army::Army* World::find_army(army::ArmyId id) const {
    return find_row(army_.armies, id, &army::Army::id);
}

void World::store_army(const army::Army& row) {
    const army::Army* old = find_army(row.id);
    if (old != nullptr && same_place(*old, row)) {
        replace_row(army_.armies, row, &army::Army::id);
        return;
    }
    ProvinceId departed;
    if (old != nullptr) {
        if (old->pos_kind == army::PosKind::InProvince) {
            departed = old->province;
            erase_sorted(army_index_.by_province, std::pair{old->province, old->id});
        } else if (old->pos_kind == army::PosKind::OnEdge) {
            erase_sorted(army_index_.moving, old->id);
        }
    }
    replace_row(army_.armies, row, &army::Army::id);
    if (row.pos_kind == army::PosKind::InProvince) {
        insert_sorted(army_index_.by_province, std::pair{row.province, row.id});
    } else if (row.pos_kind == army::PosKind::OnEdge) {
        insert_sorted(army_index_.moving, row.id);
    }
    if (departed.valid()) {
        refresh_contested(army_index_, army_, departed);
    }
    if (row.pos_kind == army::PosKind::InProvince && row.province != departed) {
        refresh_contested(army_index_, army_, row.province);
    }
}

std::optional<army::ArmyId> World::create_army(army::Army row) {
    if (!army_tables_writable() || army_.armies.size() >= army::kMaxArmies ||
        army_.meta.next_army_id == kMaxCounter) {
        return std::nullopt;
    }
    if (row.owner_kind == army::OwnerKind::Rebels && !can_reserve_fortresses(std::span(&row.home, 1)))
        return std::nullopt;
    row.id = army_.meta.next_army_id;
    if ((row.commander.valid() && !is_alive(row.commander)) || army_problem(row) != nullptr ||
        army_led_by(army_, row.commander, row.id) != nullptr) {
        return std::nullopt;
    }
    store_army(row);
    ++army_.meta.next_army_id;
    return row.id;
}

bool World::update_army(const army::Army& row) {
    const army::Army* old = find_army(row.id);
    if (!army_tables_writable() || old == nullptr || old->owner_kind != row.owner_kind ||
        old->owner != row.owner || old->tag != row.tag || old->home != row.home ||
        old->raised_on != row.raised_on || army_problem(row) != nullptr ||
        army_led_by(army_, row.commander, row.id) != nullptr) {
        return false;
    }
    const army::Siege* led = siege_led_by(army_, row.id);
    if (led != nullptr && (row.pos_kind != army::PosKind::InProvince || row.province != led->province)) {
        return false;
    }
    store_army(row);
    return true;
}

bool World::remove_army(army::ArmyId id) {
    if (!army_tables_writable() || find_army(id) == nullptr || siege_led_by(army_, id) != nullptr) {
        return false;
    }
    erase_row(army_.armies, id, &army::Army::id);
    erase_row(army_.orders, id, &army::Orders::army);
    rebuild_army_indexes();
    return true;
}

bool World::move_army(army::ArmyId id, ProvinceId province) {
    const army::Army* old = find_army(id);
    if (old == nullptr) {
        return false;
    }
    army::Army row = *old;
    row.pos_kind = army::PosKind::InProvince;
    row.province = province;
    row.to = ProvinceId::invalid();
    row.arrive_on = kNoDate;
    row.front = 0;
    return update_army(row);
}

bool World::march_army(army::ArmyId id, ProvinceId to, Date arrive_on) {
    const army::Army* old = find_army(id);
    if (old == nullptr || old->pos_kind != army::PosKind::InProvince || arrive_on < today()) {
        return false;
    }
    army::Army row = *old;
    row.pos_kind = army::PosKind::OnEdge;
    row.to = to;
    row.arrive_on = arrive_on;
    return update_army(row);
}

bool World::merge_armies(army::ArmyId into, army::ArmyId from) {
    const army::Army* a = find_army(into);
    const army::Army* b = find_army(from);
    if (!army_tables_writable() || a == nullptr || b == nullptr || into == from || a->side() != b->side() ||
        a->tag != b->tag || a->pos_kind != army::PosKind::InProvince ||
        b->pos_kind != army::PosKind::InProvince || a->province != b->province) {
        return false;
    }
    army::Army merged = *a;
    const std::uint64_t wa = a->size();  // both at most army::kMaxArmySize: no overflow below
    const std::uint64_t wb = b->size();
    if (wa + wb > army::kMaxArmySize) {
        return false;
    }
    for (std::size_t k = 0; k < army::kBranchCount; ++k) {
        merged.comp[k] = a->comp[k] + b->comp[k];
    }
    merged.quality = weighted(a->quality, wa, b->quality, wb);
    merged.experience = weighted(a->experience, wa, b->experience, wb);
    merged.morale_x100 = weighted(a->morale_x100, wa, b->morale_x100, wb);
    merged.supply_x100 = weighted(a->supply_x100, wa, b->supply_x100, wb);
    merged.pay_arrears_months = std::max(a->pay_arrears_months, b->pay_arrears_months);
    merged.flags = static_cast<std::uint8_t>(a->flags | b->flags);
    merged.ready_on = later(a->ready_on, b->ready_on);
    merged.levy_until = later(a->levy_until, b->levy_until);
    merged.battles = add_u16(a->battles, b->battles);
    merged.wins = add_u16(a->wins, b->wins);
    if (!merged.commander.valid()) {
        merged.commander = b->commander;
    }
    if (army_problem(merged) != nullptr) {
        return false;
    }
    erase_row(army_.armies, from, &army::Army::id);
    erase_row(army_.orders, from, &army::Orders::army);
    for (army::Siege& siege : army_.sieges) {
        if (siege.lead_army == from) {
            siege.lead_army = into;
        }
    }
    replace_row(army_.armies, merged, &army::Army::id);
    rebuild_army_indexes();
    return true;
}

bool World::assign_army_commander(army::ArmyId id, CharacterId commander) {
    const army::Army* old = find_army(id);
    if (old == nullptr || (commander.valid() && !is_alive(commander))) {
        return false;  // a new commander is alive (a dead one is tolerated for a day only where he was)
    }
    army::Army row = *old;
    row.commander = commander;
    return update_army(row);
}

std::size_t World::army_count(const army::Owner& owner) const {
    return static_cast<std::size_t>(
        std::ranges::count_if(army_.armies, [&](const army::Army& a) { return a.side() == owner; }));
}

std::vector<army::ArmyId> World::armies_in(ProvinceId province) const {
    std::vector<army::ArmyId> ids;
    const auto& index = army_index_.by_province;
    for (auto it = std::ranges::lower_bound(index, std::pair{province, army::ArmyId{0}});
         it != index.end() && it->first == province;
         ++it) {
        ids.push_back(it->second);
    }
    return ids;
}

// ---- orders ----------------------------------------------------------------------------------------------

bool World::set_army_orders(const army::Orders& row) {
    if (!army_tables_writable() || army_orders_problem(row) != nullptr) {
        return false;
    }
    replace_row(army_.orders, row, &army::Orders::army);
    return true;
}

bool World::clear_army_orders(army::ArmyId id) {
    return army_tables_writable() && erase_row(army_.orders, id, &army::Orders::army);
}

const army::Orders* World::find_army_orders(army::ArmyId id) const {
    return find_row(army_.orders, id, &army::Orders::army);
}

// ---- fortresses and sieges -------------------------------------------------------------------------------

bool World::can_reserve_fortresses(std::span<const ProvinceId> provinces, std::size_t pending) const {
    // The obvious upper bound avoids any scan in a small world.
    if (pending > army::kMaxFortresses || army_.fortresses.size() > army::kMaxFortresses - pending)
        return false;
    const auto remaining = army::kMaxFortresses - pending - army_.fortresses.size();
    if (army_.armies.size() + provinces.size() <= remaining)
        return true;
    std::array<ProvinceId, army::kMaxFortresses> missing{};
    std::size_t count = 0;
    const auto reserve = [&](ProvinceId province) {
        const auto used = std::span(missing).first(count);
        if (find_fortress(province) || std::ranges::find(used, province) != used.end())
            return true;
        if (count == remaining)
            return false;
        missing[count++] = province;
        return true;
    };
    for (const auto& unit : army_.armies)
        if (unit.owner_kind == army::OwnerKind::Rebels && !reserve(unit.home))
            return false;
    return std::ranges::all_of(provinces, reserve);
}

bool World::set_fortress(const army::Fortress& row) {
    if (!army_tables_writable() || fortress_problem(row) != nullptr) {
        return false;
    }
    if (!find_fortress(row.province) && !can_reserve_fortresses(std::span(&row.province, 1))) {
        return false;
    }
    if (find_siege_at(row.province) != nullptr && row.holder != army::FortHolder::Rebels) {
        return false;  // end the siege first
    }
    replace_row(army_.fortresses, row, &army::Fortress::province);
    return true;
}

bool World::remove_fortress(ProvinceId province) {
    return army_tables_writable() && find_siege_at(province) == nullptr &&
           erase_row(army_.fortresses, province, &army::Fortress::province);
}

const army::Fortress* World::find_fortress(ProvinceId province) const {
    return find_row(army_.fortresses, province, &army::Fortress::province);
}

std::optional<army::SiegeId> World::add_siege(army::Siege row) {
    if (!army_tables_writable() || army_.sieges.size() >= army::kMaxSieges ||
        army_.meta.next_siege_id == kMaxCounter || find_siege_at(row.province) != nullptr) {
        return std::nullopt;
    }
    row.id = army_.meta.next_siege_id;
    if (siege_problem(row) != nullptr) {
        return std::nullopt;
    }
    army_.sieges.push_back(row);  // ids ascend
    ++army_.meta.next_siege_id;
    return row.id;
}

bool World::update_siege(const army::Siege& row) {
    const army::Siege* old = find_siege(row.id);
    if (!army_tables_writable() || old == nullptr || old->province != row.province ||
        old->side() != row.side() || old->started != row.started || siege_problem(row) != nullptr) {
        return false;
    }
    replace_row(army_.sieges, row, &army::Siege::id);
    return true;
}

bool World::remove_siege(army::SiegeId id) {
    const auto* siege = find_siege(id);
    if (!army_tables_writable() || !siege)
        return false;
    const auto province = siege->province;
    // A relief battle, dissolution or the expiry of a levy can end an investment before its
    // weekly slot. Release every participant, including supporting units that did not fight.
    std::erase_if(army_.orders, [province](const army::Orders& row) {
        return row.count && row.items[0].kind == army::OrderKind::Siege && row.items[0].target == province;
    });
    return erase_row(army_.sieges, id, &army::Siege::id);
}

const army::Siege* World::find_siege(army::SiegeId id) const {
    return find_row(army_.sieges, id, &army::Siege::id);
}

const army::Siege* World::find_siege_at(ProvinceId province) const {
    const auto it = std::ranges::find(army_.sieges, province, &army::Siege::province);
    return it == army_.sieges.end() ? nullptr : &*it;
}

// ---- fronts ----------------------------------------------------------------------------------------------

bool World::set_front(const army::Front& row) {
    if (!army_tables_writable() || front_problem(row) != nullptr) {
        return false;
    }
    replace_row(army_.fronts, row, &army::Front::front);
    return true;
}

const army::Front* World::find_front(std::uint8_t front) const {
    return find_row(army_.fronts, front, &army::Front::front);
}

bool World::set_front_contribution(const army::FrontContribution& row) {
    if (!army_tables_writable() || front_contribution_problem(row) != nullptr) {
        return false;
    }
    if (find_front_contribution(row.front, row.dynasty) == nullptr &&
        army_.contributions.size() >= army::kMaxFrontContributions) {
        return false;
    }
    replace_row(army_.contributions, row, &army::FrontContribution::key);
    return true;
}

bool World::remove_front_contribution(std::uint8_t front, DynastyId dynasty) {
    return army_tables_writable() &&
           erase_row(army_.contributions, std::pair{front, dynasty}, &army::FrontContribution::key);
}

const army::FrontContribution* World::find_front_contribution(std::uint8_t front, DynastyId dynasty) const {
    return find_row(army_.contributions, std::pair{front, dynasty}, &army::FrontContribution::key);
}

// ---- battle log ------------------------------------------------------------------------------------------

std::optional<army::ReportSeq> World::append_battle_report(army::BattleReport row) {
    if (!army_tables_writable() || battle_report_problem(row) != nullptr) {
        return std::nullopt;
    }
    const auto seq = append_ring(army_.battle_log, army::kBattleLogRing, army_.meta.next_report_seq, row);
    if (seq)
        record_commander_wounds(row);
    return seq;
}

namespace {
Date recovery_date(const army::BattleReport& report) {
    // Migrations see untrusted rows before the structural invariant pass.
    return is_sane_date(report.date) ? report.date + army::kCommanderRecoveryDays : kNoDate;
}
}  // namespace

void World::record_commander_wounds(const army::BattleReport& report) {
    const auto until = recovery_date(report);
    if (until <= today())
        return;
    auto& rows = army_.wounds;
    for (const auto& side : report.sides) {
        if (side.fate != army::CommanderFate::Wounded || !side.commander.valid())
            continue;
        const auto at = std::ranges::lower_bound(rows, side.commander, {}, &army::CommanderWound::commander);
        if (at == rows.end() || at->commander != side.commander)
            rows.insert(at, army::CommanderWound{side.commander, until});
        else
            at->until = std::max(at->until, until);
    }
}

void World::expire_commander_wounds() noexcept {
    const auto date = today();
    std::erase_if(army_.wounds, [date](const auto& row) { return row.until <= date; });
}

bool World::commander_recovering(CharacterId person) const {
    const auto* wound = find_row(army_.wounds, person, &army::CommanderWound::commander);
    return wound && wound->until > today();
}

bool World::wounds_require_hash() const {
    // The old battle log hash already covers any deadline reproducible from its rows.
    // Once a decisive report leaves the ring, include the independent list as well.
    for (const auto& wound : army_.wounds) {
        if (std::ranges::none_of(army_.battle_log, [&](const auto& report) {
                return recovery_date(report) == wound.until &&
                       std::ranges::any_of(report.sides, [&](const auto& side) {
                           return side.commander == wound.commander &&
                                  side.fate == army::CommanderFate::Wounded;
                       });
            }))
            return true;
    }
    return false;
}

void World::rebuild_army_indexes() {
    army_index_ = build_indexes(army_);
}

// ---- structural invariants -------------------------------------------------------------------------------

void World::check_army_tables(std::vector<std::string>& bad) const {
    const auto fail = [&bad](std::string message) { bad.push_back(std::move(message)); };
    const army::State& s = army_;
    const army::Meta& meta = s.meta;

    // A disabled army is the default state (nothing saved or hashed).
    if (s == army::State{}) {
        if (!(army_index_ == army::Indexes{})) {
            fail("A-14: the army indexes differ from a rebuild");
        }
        return;
    }
    if (!dynasty_mode()) {
        fail("A-5: army tables outside dynasty mode");
    }
    if (meta.enabled != 1) {
        fail("A-5: disabled armies have state");
    }
    if (meta.capital.valid() && !exists(meta.capital)) {
        fail("A-3: unknown capital");
    }

    // A-6 and the bounds of the tables; the order of the keys.
    if (s.armies.size() > army::kMaxArmies || s.fortresses.size() > army::kMaxFortresses ||
        s.sieges.size() > army::kMaxSieges || s.fronts.size() > army::kFrontCount ||
        s.contributions.size() > army::kMaxFrontContributions || s.battle_log.size() > army::kBattleLogRing) {
        fail("A-6: an army table exceeds its bound");
    }
    if (!ordered_unique(s.armies, &army::Army::id) || !ordered_unique(s.orders, &army::Orders::army) ||
        !ordered_unique(s.fortresses, &army::Fortress::province) ||
        !ordered_unique(s.sieges, &army::Siege::id) || !ordered_unique(s.fronts, &army::Front::front) ||
        !ordered_unique(s.contributions, &army::FrontContribution::key) ||
        !ordered_unique(s.battle_log, &army::BattleReport::seq) ||
        !ordered_unique(s.wounds, &army::CommanderWound::commander)) {
        fail("A-12: army table keys are not unique and ordered");
        return;  // the lookups below require ordered tables
    }

    // A-12: counters above every id handed out, cursors not ahead of the journals.
    if (meta.next_army_id == 0 || meta.next_siege_id == 0 || meta.next_report_seq == 0 ||
        (!s.armies.empty() && s.armies.back().id >= meta.next_army_id) ||
        (!s.sieges.empty() && s.sieges.back().id >= meta.next_siege_id) ||
        (!s.battle_log.empty() && s.battle_log.back().seq >= meta.next_report_seq)) {
        fail("A-12: bad army counters");
    }
    const std::uint32_t incidents = economy_present() ? economy_.meta.next_incident_seq : 0;
    const std::uint32_t outcomes = economy_present() ? economy_.meta.next_outcome_seq : 0;
    if (meta.incident_cursor > incidents || meta.quota_cursor > outcomes) {
        fail("A-12: an army cursor is ahead of its journal");
    }
    if (!is_sane_date_or_none(meta.last_upkeep) || !is_sane_date_or_none(meta.last_front) ||
        (meta.last_upkeep != kNoDate && meta.last_upkeep > today()) ||
        (meta.last_front != kNoDate && meta.last_front > today())) {
        fail("A-12: bad dates of the monthly passes");
    }

    // A-1...A-5, A-7: rows; A-4: one army per commander; A-10: armies on a front only in a war.
    std::vector<CharacterId> commanders;
    for (const army::Army& a : s.armies) {
        if (const char* problem = army_problem(a)) {
            fail(problem);
        }
        if (a.commander.valid()) {
            commanders.push_back(a.commander);
        }
        if (a.pos_kind == army::PosKind::OnFront) {
            const army::Front* front = find_front(a.front);
            if (front == nullptr ||
                (front->state != army::FrontState::War && front->state_since < today() - 1)) {
                fail("A-10: an army stands on a front that is not at war");
            }
        }
    }
    std::ranges::sort(commanders);
    if (std::ranges::adjacent_find(commanders) != commanders.end()) {
        fail("A-4: a commander leads more than one army");
    }

    // A-8: orders.
    for (const army::Orders& o : s.orders) {
        if (const char* problem = army_orders_problem(o)) {
            fail(problem);
        }
    }

    // A-9: fortresses and sieges (one siege per province).
    for (const army::Fortress& f : s.fortresses) {
        if (const char* problem = fortress_problem(f)) {
            fail(problem);
        }
    }
    std::vector<ProvinceId> besieged;
    for (const army::Siege& siege : s.sieges) {
        if (const char* problem = siege_problem(siege)) {
            fail(problem);
        }
        besieged.push_back(siege.province);
    }
    std::ranges::sort(besieged);
    if (std::ranges::adjacent_find(besieged) != besieged.end()) {
        fail("A-9: two sieges of one province");
    }

    // A-10: fronts and the contributions of the houses.
    for (const army::Front& f : s.fronts) {
        if (const char* problem = front_problem(f)) {
            fail(problem);
        }
    }
    for (const army::FrontContribution& c : s.contributions) {
        if (const char* problem = front_contribution_problem(c)) {
            fail(problem);
        }
    }

    // The recovery table can outlive a report, but cannot contradict a visible wound.
    for (const auto& wound : s.wounds) {
        if (!exists(wound.commander) || wound.until <= today() ||
            wound.until > today() + army::kCommanderRecoveryDays)
            fail("A-12: invalid commander recovery date or person");
    }
    // The ring of battle reports.
    for (const army::BattleReport& r : s.battle_log) {
        if (const char* problem = battle_report_problem(r)) {
            fail(problem);
            continue;
        }
        const auto until = recovery_date(r);
        if (until > today()) {
            for (const auto& side : r.sides) {
                if (side.fate == army::CommanderFate::Wounded) {
                    const auto* row = find_row(s.wounds, side.commander, &army::CommanderWound::commander);
                    if (!row || row->until < until)
                        fail("A-12: missing recovery for a wounded commander");
                }
            }
        }
    }

    // A-14: the derived indexes.
    if (!(army_index_ == build_indexes(s))) {
        fail("A-14: the army indexes differ from a rebuild");
    }
}

}  // namespace pat::sim
