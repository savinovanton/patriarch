#include "event.hpp"

#include "pat/core/fixed.hpp"

#include <doctest/doctest.h>

#include "../save_corruption_fixture.hpp"
#include "../world_fixture.hpp"

namespace pat::test::event_fixture {

using namespace sim;
using namespace sim::events;
using core::Fixed32;
using core::Fixed64;
using core::StringId;

Date today() {
    return Date::from_ymd(1703, 5, 20);
}

Scope character(CharacterId id) {
    return Scope::make(ScopeKind::Character, id.value());
}
Scope dynasty(std::uint32_t id) {
    return Scope::make(ScopeKind::Dynasty, id);
}
Scope province(std::uint32_t id) {
    return Scope::make(ScopeKind::Province, id);
}
Scope realm() {
    return Scope::make(ScopeKind::Realm, 0);
}

World make_plain_world() {
    World world(today(), 323);
    REQUIRE(world.enable_dynasty_mode());
    for (std::uint32_t i = 0; i < 3; ++i) {
        REQUIRE(world.create_dynasty(StringId(100 + i)) == DynastyId(i));
        REQUIRE(world.create_province(StringId(200 + i), DynastyId(i), Fixed32::from_int(100)) ==
                ProvinceId(i));
    }
    return world;
}

namespace {

CharacterId person(World& world, std::uint32_t house) {
    CharacterInit init;
    init.dynasty = DynastyId(house);
    init.sex = Sex::Male;
    init.birth_date = Date::from_ymd(1670, 1, 1);
    const CharacterId id = world.create_character(init);
    REQUIRE(id.valid());
    return id;
}

}  // namespace

/// Every table non-empty: a timer with two saved scopes, a pending, a deferred and a chosen-but-unapplied
/// window, a once-cooldown and a group cooldown, a chain, a modifier, both rings and the meta record.
Fixture make_event_world() {
    Fixture f{make_plain_world(), {}};
    World& w = f.world;
    for (std::uint32_t i = 0; i < f.people.size(); ++i) {
        f.people[i] = person(w, i);
    }
    const CharacterId a = f.people[0];
    const CharacterId b = f.people[1];

    Meta meta;
    meta.started = 1;
    meta.events_hash = 0xFEEDFACE12345678ULL;
    meta.frequency_permille = 2000;
    meta.anchors_enabled = 0;  // no players: since E30-T03 GameSetup names them (the list stays empty)
    meta.modal_month = 1703 * 12 + 4;
    meta.modal_count = 3;
    REQUIRE(w.set_event_meta(meta));

    REQUIRE(w.set_event_flag(character(a), kA));
    REQUIRE(w.set_event_flag(dynasty(1), kB, today() + 40));
    REQUIRE(w.set_event_flag(realm(), kC));
    REQUIRE(w.set_event_var(character(b), kA, Fixed64::from_int(-7)));
    REQUIRE(w.set_event_var(province(2), kB, Fixed64::from_raw(123456789)));

    Timer timer;
    timer.due = today() + 20;
    timer.event_key = kB;
    timer.scope = dynasty(0);
    timer.depth = 3;
    timer.saved_count = 2;
    timer.saved[0] = {7, character(b)};
    timer.saved[1] = {9, province(1)};
    REQUIRE(w.add_event_timer(timer).has_value());
    timer.due = today() + 5;
    timer.event_key = kC;
    timer.scope = character(a);
    timer.depth = 0;
    timer.saved_count = 0;
    timer.saved = {};
    REQUIRE(w.add_event_timer(timer).has_value());

    REQUIRE(w.set_event_cooldown({character(a), kA, today() + 100}));
    REQUIRE(w.set_event_cooldown({dynasty(0), kB, kForever}));
    REQUIRE(w.set_event_cooldown({dynasty(0), kGroup, today() + 10}));
    REQUIRE(w.set_event_chain({dynasty(2), kC, 2, today() - 30, today() - 2}));
    REQUIRE(w.set_event_modifier({province(0), kA, today() - 5, today() + 60}));
    REQUIRE(w.set_event_modifier({realm(), kB, today(), kNoDate}));

    Instance pending;
    pending.event_key = kA;
    pending.recipient = DynastyId(0);
    pending.scope = character(a);
    pending.fired_on = today();
    pending.avail_mask = 3;
    pending.urgency = 2;
    pending.priority = 60;
    pending.flags = kInstanceAutopause | kInstanceCounted;
    pending.saved_count = 1;
    pending.saved[0] = {5, character(b)};
    REQUIRE(w.enqueue_event_instance(pending).has_value());
    Instance deferred = pending;
    deferred.event_key = kB;
    deferred.state = InstanceState::Deferred;
    deferred.defer_until = today() + 14;
    deferred.defer_count = 1;
    deferred.saved_count = 0;
    deferred.saved = {};
    REQUIRE(w.enqueue_event_instance(deferred).has_value());
    Instance chosen = pending;
    chosen.event_key = kC;
    chosen.recipient = DynastyId(2);
    chosen.state = InstanceState::Chosen;
    chosen.option = 1;
    chosen.depth = 4;
    REQUIRE(w.enqueue_event_instance(chosen).has_value());

    HistoryEntry history;
    history.date = today() - 3;
    history.event_key = kA;
    history.scope = character(a);
    history.option = 1;
    history.detail = 9;
    REQUIRE(w.append_event_history(history).has_value());
    history.outcome = HistoryOutcome::Cancelled;
    history.scope = Scope{};
    history.option = kNoOption;
    REQUIRE(w.append_event_history(history).has_value());
    JournalEntry journal;
    journal.date = today() - 1;
    journal.recipient = DynastyId(1);
    journal.kind = JournalKind::Rumor;
    journal.urgency = 1;
    journal.key = kB;
    journal.a = -5;
    journal.b = 100000;
    journal.param = 7;
    journal.flags = 1;
    REQUIRE(w.append_event_journal(journal).has_value());
    pat::test::require_valid(w);
    return f;
}

}  // namespace pat::test::event_fixture

pat::sim::World pat::test::event_save_world() {
    return event_fixture::make_event_world().world;
}
