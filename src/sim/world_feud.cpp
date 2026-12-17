#include "pat/sim/world.hpp"

#include <algorithm>
#include <format>
#include <tuple>
#include <utility>

#include "sorted_rows.hpp"

// E7-T26: the table of feuds inside a house (docs/dev/house-relations-model.md sections 3.2 and 18.1). Rows
// are kept ascending by (lo, hi); every writer checks the pair and drops a row that became empty. The save,
// the migration and hash part 38 are in world_feud_io.cpp.

namespace pat::sim {
namespace {

using Pair = std::pair<CharacterId, CharacterId>;

Pair ordered(CharacterId a, CharacterId b) noexcept {
    return a < b ? Pair{a, b} : Pair{b, a};
}

/// The earliest date a truce or a cooldown may carry (R-5).
Date earliest_feud_date() noexcept {
    return Date::from_ymd(1700, 1, 1);
}

/// The latest one: five years after `today` (R-5).
Date latest_feud_date(Date today) noexcept {
    return anniversary_in_year(today, today.year() + 5);
}

bool feud_date_ok(Date date, Date today) noexcept {
    return date == clamp_feud_date(date, today);
}

/// Eviction order: the weakest row is the smallest (effective level, lo, hi).
auto eviction_key(const FeudRow& row) noexcept {
    return std::tuple{row.effective_level(), row.lo, row.hi};
}

}  // namespace

Date clamp_feud_date(Date date, Date today) noexcept {
    const auto latest = latest_feud_date(today);
    return date == kNoDate || latest < earliest_feud_date() ? kNoDate
                                                            : std::clamp(date, earliest_feud_date(), latest);
}

bool World::feud_pair_ok(CharacterId a, CharacterId b) const {
    if (!dynasty_mode() || a == b || !is_alive(a) || !is_alive(b)) {
        return false;
    }
    const DynastyId house = characters_.dynasty[a.index()];
    return house.valid() && characters_.dynasty[b.index()] == house;
}

const FeudRow* World::feud_pair(CharacterId a, CharacterId b) const {
    return detail::find_row(feuds_, ordered(a, b), &FeudRow::key);
}

FeudLevel World::feud_level(CharacterId holder, CharacterId target) const {
    const FeudRow* row = feud_pair(holder, target);
    if (row == nullptr) {
        return FeudLevel::None;
    }
    return holder == row->lo ? row->level_lo_hi : row->level_hi_lo;
}

FeudLevel World::feud_effective_level(CharacterId a, CharacterId b) const {
    const FeudRow* row = feud_pair(a, b);
    return row == nullptr ? FeudLevel::None : row->effective_level();
}

FeudRow* World::feud_row_for_write(CharacterId a, CharacterId b, FeudLevel level) {
    const auto [lo, hi] = ordered(a, b);
    auto position = detail::row_position(feuds_, Pair{lo, hi}, &FeudRow::key);
    if (position != feuds_.end() && position->key() == Pair{lo, hi}) {
        return &*position;
    }
    FeudRow row;
    row.lo = lo;
    row.hi = hi;
    if (feuds_.size() >= kMaxFeudRows) {
        const auto victim = std::ranges::min_element(feuds_, {}, eviction_key);
        if (std::tuple{level, lo, hi} < eviction_key(*victim)) {
            return nullptr;  // the new row would be the weakest itself
        }
        feuds_.erase(victim);
        position = detail::row_position(feuds_, Pair{lo, hi}, &FeudRow::key);
    }
    return &*feuds_.insert(position, row);
}

void World::drop_feud_row_if_empty(const FeudRow* row) {
    if (row != nullptr && row->empty()) {
        (void)detail::erase_row(feuds_, row->key(), &FeudRow::key);
    }
}

bool World::set_feud_level(CharacterId holder, CharacterId target, FeudLevel level, Date today) {
    if (!feud_pair_ok(holder, target) || !is_known_feud_level(static_cast<std::uint8_t>(level)) ||
        today == kNoDate) {
        return false;
    }
    if (level == FeudLevel::None && feud_pair(holder, target) == nullptr) {
        return true;  // nothing to lower
    }
    FeudRow* row = feud_row_for_write(holder, target, level);
    if (row == nullptr) {
        return false;
    }
    const FeudLevel before = row->effective_level();
    (holder == row->lo ? row->level_lo_hi : row->level_hi_lo) = level;
    const FeudLevel after = row->effective_level();
    if (after > before) {
        row->since = today;
    }
    row->peak = std::max(row->peak, after);
    if (after == FeudLevel::None && (row->flags & kFeudFlagReconciled) != 0 && row->has_truce(today)) {
        row->peak = FeudLevel::None;
    }
    drop_feud_row_if_empty(row);
    return true;
}

bool World::begin_truce(CharacterId a, CharacterId b, Date until) {
    if (!feud_pair_ok(a, b) || !feud_date_ok(until, today())) {
        return false;
    }
    if (until == kNoDate && feud_pair(a, b) == nullptr) {
        return true;
    }
    FeudRow* row = feud_row_for_write(a, b, FeudLevel::None);
    if (row == nullptr) {
        return false;
    }
    row->truce_until = until;
    drop_feud_row_if_empty(row);
    return true;
}

bool World::set_mediation_ready(CharacterId a, CharacterId b, Date ready) {
    if (!feud_pair_ok(a, b) || !feud_date_ok(ready, today())) {
        return false;
    }
    if (ready == kNoDate && feud_pair(a, b) == nullptr) {
        return true;
    }
    FeudRow* row = feud_row_for_write(a, b, FeudLevel::None);
    if (row == nullptr) {
        return false;
    }
    row->mediation_ready = ready;
    drop_feud_row_if_empty(row);
    return true;
}

bool World::reconcile_feud(CharacterId a, CharacterId b) {
    const auto* current = feud_pair(a, b);
    if (current == nullptr || current->effective_level() >= FeudLevel::Feud) {
        return false;
    }
    auto* row = feud_row_for_write(a, b, FeudLevel::None);
    PAT_ASSERT(row != nullptr, "the reconciled pair already exists");
    if (row->effective_level() == FeudLevel::None) {
        row->peak = FeudLevel::None;
    }
    row->flags |= kFeudFlagReconciled | kFeudFlagDirty;
    return true;
}

bool World::mark_feud_dirty(CharacterId a, CharacterId b) {
    if (!feud_pair_ok(a, b)) {
        return false;
    }
    FeudRow* row = feud_row_for_write(a, b, FeudLevel::None);
    if (row == nullptr) {
        return false;
    }
    row->flags |= kFeudFlagDirty;
    return true;
}

bool World::clear_feud_dirty(CharacterId a, CharacterId b) {
    if (!feud_pair_ok(a, b)) {
        return false;
    }
    const auto [lo, hi] = ordered(a, b);
    const auto position = detail::row_position(feuds_, Pair{lo, hi}, &FeudRow::key);
    if (position == feuds_.end() || position->key() != Pair{lo, hi}) {
        return true;
    }
    position->flags = static_cast<std::uint8_t>(position->flags & ~kFeudFlagDirty);
    drop_feud_row_if_empty(&*position);
    return true;
}

void World::erase_feud_pairs_of(CharacterId character) {
    std::erase_if(feuds_,
                  [character](const FeudRow& row) { return row.lo == character || row.hi == character; });
}

void World::check_feud_invariants(std::vector<std::string>& bad) const {
    if (feuds_.empty()) {
        return;
    }
    const auto fail = [&bad](std::string message) { bad.push_back(std::move(message)); };
    // R-1: ascending pairs without repeats, lo < hi, within the ceiling.
    if (feuds_.size() > kMaxFeudRows) {
        fail(std::format("feud table has {} rows, more than {}", feuds_.size(), kMaxFeudRows));
    }
    if (!detail::ordered_unique(feuds_, &FeudRow::key)) {
        fail("feud rows are not strictly ascending by pair");
    }
    const Date now = today();
    for (const FeudRow& row : feuds_) {
        const auto pair = std::format("feud pair ({}, {})", row.lo.value(), row.hi.value());
        if (!(row.lo < row.hi)) {
            fail(pair + ": lo is not below hi");
        }
        // R-2: known levels; the peak covers both levels.
        const auto lo_hi = static_cast<std::uint8_t>(row.level_lo_hi);
        const auto hi_lo = static_cast<std::uint8_t>(row.level_hi_lo);
        const auto peak = static_cast<std::uint8_t>(row.peak);
        if (!is_known_feud_level(lo_hi) || !is_known_feud_level(hi_lo) || !is_known_feud_level(peak) ||
            row.peak < row.effective_level()) {
            fail(pair + ": invalid level or peak");
        }
        if ((row.flags & ~kFeudFlagsMask) != 0) {
            fail(pair + ": unknown flags");
        }
        // R-3: two living members of one house.
        if (!feud_pair_ok(row.lo, row.hi)) {
            fail(pair + ": the sides are not two living members of one house");
        }
        // R-4: the row keeps something.
        if (row.empty()) {
            fail(pair + ": empty row");
        }
        // R-5: dates of the truce and the cooldown; `since` is not in the future.
        if (!feud_date_ok(row.truce_until, now) || !feud_date_ok(row.mediation_ready, now) ||
            (row.since != kNoDate && row.since > now)) {
            fail(pair + ": invalid date");
        }
    }
}

}  // namespace pat::sim
