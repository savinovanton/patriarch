#pragma once

#include "pat/core/bytes.hpp"
#include "pat/sim/army/tables.hpp"

namespace pat::sim::detail {

// The command payload and the save battle log share one row codec.
void write_battle_report(core::ByteWriter&, const army::BattleReport&);
[[nodiscard]] bool read_battle_report(core::ByteReader&, army::BattleReport&);

}  // namespace pat::sim::detail
