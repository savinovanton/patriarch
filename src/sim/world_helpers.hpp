#pragma once

#include "pat/sim/world.hpp"

namespace pat::sim::detail {

/// Due date of the birthday entry in a state at a tick boundary: everything up to today has been
/// processed, so the next entry is the first anniversary after today.
[[nodiscard]] inline Date rebuilt_birthday_due(Date birth, Date today) noexcept {
    return next_anniversary_after(birth, today);
}

/// Order of the child lists: eldest first, ties by id.
[[nodiscard]] inline bool born_before(const CharacterTable& c, CharacterId a, CharacterId b) noexcept {
    const Date da = c.birth_date[a.index()];
    const Date db = c.birth_date[b.index()];
    return da < db || (da == db && a < b);
}

}  // namespace pat::sim::detail
