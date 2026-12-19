#pragma once

#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <string_view>

namespace pat::test {

inline sim::ChronicleEntry require_decision_note(const sim::World& world,
                                                 sim::DynastyId dynasty,
                                                 sim::Date from,
                                                 std::string_view key,
                                                 sim::CharacterId subject,
                                                 sim::CharacterId other = {}) {
    const auto notes = world.query_chronicle(dynasty, from, world.today(), sim::ChronicleKind::Note);
    REQUIRE(notes.size() == 1);
    const auto note = notes.front();
    CHECK(note.param == sim::events::chronicle_event_param(sim::events::event_key(key)));
    CHECK(note.a == subject);
    CHECK(note.b == other);
    return note;
}

}  // namespace pat::test
