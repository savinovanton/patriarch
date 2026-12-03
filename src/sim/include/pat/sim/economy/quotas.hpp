#pragma once

#include "pat/sim/date.hpp"
#include "pat/sim/economy/tables.hpp"
#include "pat/sim/entity_ids.hpp"

#include <cstdint>

namespace pat::sim {
class World;
}

namespace pat::sim::economy {

enum class QuotaStatus : std::uint8_t { Ok, UnknownDynasty, InvalidTerms, Unavailable };

[[nodiscard]] QuotaStatus check_set_quota(const World& world,
                                          DynastyId dynasty,
                                          QuotaKind kind,
                                          std::int64_t amount,
                                          Date period_start,
                                          Date deadline) noexcept;

}  // namespace pat::sim::economy
