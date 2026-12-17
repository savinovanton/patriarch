#pragma once

#include "pat/sim/world.hpp"

namespace pat::sim::crisis {

/// A non-head sovereign cannot be recovered from E8 alone. The ring must retain the
/// very same entry that a reload will read, including while that entry is being added.
[[nodiscard]] inline const ChronicleEntry* vacancy_note(const World& world,
                                                        const ChronicleEntry* incoming = nullptr) {
    const auto& realm = world.crisis().realm;
    if (!realm.enabled || realm.emperor.valid())
        return nullptr;
    const auto matches = [&](const ChronicleEntry& item) {
        return item.date == realm.interregnum_since && item.kind == ChronicleKind::Note &&
               item.param == throne_note(kVacancy) && world.exists(item.a);
    };
    if (incoming && matches(*incoming))
        return incoming;
    const auto entries = world.chronicle(realm.throne_house);
    for (auto it = entries.rbegin(); it != entries.rend() && it->date >= realm.interregnum_since; ++it) {
        if (matches(*it))
            return &*it;
    }
    return nullptr;
}

}  // namespace pat::sim::crisis
