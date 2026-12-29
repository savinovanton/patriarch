#pragma once

#include "pat/core/assert.hpp"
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

/// A designated heir must belong to this house and remain eligible. Only the designation
/// lapses on transfer or tonsure. The guardian and the reform date belong to the house.
inline void revoke_heir_designation(World& world, CharacterId person) {
    const auto house = world.characters().dynasty[person.index()];
    const auto* state = world.family_succession(house);
    if (state == nullptr || state->designated_heir != person) {
        return;
    }
    auto updated = *state;
    updated.designated_heir = {};
    PAT_VERIFY(world.set_family_succession(updated));
}

}  // namespace pat::sim::detail
