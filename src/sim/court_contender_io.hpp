#pragma once

#include "pat/core/bytes.hpp"
#include "pat/sim/court/tables.hpp"

#include <cstddef>
#include <cstdint>

namespace pat::sim::detail {

inline constexpr std::size_t kContenderBytes = 4 + 4 + 4 + 4 * court::kDecisionTerms + 4;
static_assert(kContenderBytes == 48);

/// The contender row is shared by the decision ring and DecideAppointment.
template <class Sink>
void write_contender(Sink& out, const court::Contender& contender) {
    out.u32(contender.candidate.value());
    out.u32(contender.dynasty.value());
    out.i32(contender.score);
    for (const std::int32_t term : contender.terms) {
        out.i32(term);
    }
    out.u32(contender.petition);
}

inline court::Contender read_contender(core::ByteReader& in) {
    court::Contender contender;
    contender.candidate = CharacterId(in.u32());
    contender.dynasty = DynastyId(in.u32());
    contender.score = in.i32();
    for (std::int32_t& term : contender.terms) {
        term = in.i32();
    }
    contender.petition = in.u32();
    return contender;
}

}  // namespace pat::sim::detail
