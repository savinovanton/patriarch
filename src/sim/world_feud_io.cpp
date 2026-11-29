#include "pat/core/hash_stream.hpp"
#include "pat/sim/feud.hpp"
#include "pat/sim/world.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "state_sections.hpp"

// E7-T26. Version-1 section 8 `feud_pairs` (docs/dev/house-relations-model.md section 16) and the extended
// hash part 38 `Feud`. An empty table is not written and its hash part is 0 (ADR-0006 D6/D7), so a world
// without feuds saves and hashes exactly as before schema 15. One emitter defines both the little-endian
// file fields and the FNV byte representation (the pattern of world_court_io.cpp).
// The reader checks the shape of a row, lo < hi, known levels and flags, a non-empty row and the strict
// order of the pairs; that both sides are living members of one house and the dates (R-3, R-5) are checked
// by World::check_invariants() once every section has been read.
//
// Layout: `u32 rows | rows x {u32 lo, u32 hi, u8 level_lo_hi, u8 level_hi_lo, u8 peak, u8 flags, i32 since,
// i32 truce_until, i32 mediation_ready}` (24 bytes per row), pairs strictly ascending.

namespace pat::sim {
namespace {

constexpr std::size_t kFeudRowBytes = 4 + 4 + 1 + 1 + 1 + 1 + 4 + 4 + 4;
static_assert(kFeudRowBytes == 24, "house-relations-model.md section 3.2: 24 bytes per pair");

template <class Sink>
void write_feud_rows(Sink& out, const std::vector<FeudRow>& rows) {
    out.u32(static_cast<std::uint32_t>(rows.size()));
    for (const FeudRow& row : rows) {
        out.u32(row.lo.value());
        out.u32(row.hi.value());
        out.u8(static_cast<std::uint8_t>(row.level_lo_hi));
        out.u8(static_cast<std::uint8_t>(row.level_hi_lo));
        out.u8(static_cast<std::uint8_t>(row.peak));
        out.u8(row.flags);
        out.i32(row.since.days());
        out.i32(row.truce_until.days());
        out.i32(row.mediation_ready.days());
    }
}

bool read_feud_row(core::ByteReader& in, FeudRow& row) {
    row.lo = CharacterId(in.u32());
    row.hi = CharacterId(in.u32());
    const std::uint8_t lo_hi = in.u8();
    const std::uint8_t hi_lo = in.u8();
    const std::uint8_t peak = in.u8();
    row.flags = in.u8();
    row.since = Date::from_days(in.i32());
    row.truce_until = Date::from_days(in.i32());
    row.mediation_ready = Date::from_days(in.i32());
    if (!in.ok() || !is_known_feud_level(lo_hi) || !is_known_feud_level(hi_lo) ||
        !is_known_feud_level(peak) || (row.flags & ~kFeudFlagsMask) != 0) {
        return false;
    }
    row.level_lo_hi = static_cast<FeudLevel>(lo_hi);
    row.level_hi_lo = static_cast<FeudLevel>(hi_lo);
    row.peak = static_cast<FeudLevel>(peak);
    return row.lo.valid() && row.lo < row.hi && !row.empty();
}

}  // namespace

void World::feud_write_section(std::vector<StateSection>& sections) const {
    if (feuds_.empty()) {
        return;
    }
    StateSection section{detail::kSectionFeudPairs, 1, {}};
    write_feud_rows(section.body, feuds_);
    sections.push_back(std::move(section));
}

const char* World::feud_read_section(core::ByteReader& in) {
    std::vector<FeudRow> rows;
    if (!detail::read_ordered_rows(in, rows, kMaxFeudRows, kFeudRowBytes, &FeudRow::key, read_feud_row)) {
        return "invalid feud pairs section";
    }
    feuds_ = std::move(rows);
    return in.ok() && in.at_end() ? nullptr : "the feud pairs section is truncated or has extra bytes";
}

std::uint64_t World::feud_hash_part() const {
    if (feuds_.empty()) {
        return 0;
    }
    core::HashStream hash;
    write_feud_rows(hash, feuds_);
    return detail::nonzero(hash.value());
}

}  // namespace pat::sim
