#include "pat/game/event_log_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/marriage_check.hpp"
#include "pat/sim/succession_regency.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <string>

#include "marriage_test_fixture.hpp"
#include "ui_loc_fixture.hpp"
#include "world_fixture.hpp"

using namespace pat;
using namespace pat::sim;

namespace {

using pat::game::build_chronicle;
using pat::game::build_journal;
namespace ev = sim::events;
using test::marriage::Scene;

void execute(World& world, const Command& command, const CommandContent& content = {}) {
    REQUIRE(validate(world, command, content).has_value());
    apply(world, command, content);
}

}  // namespace

TEST_CASE("event log view: journal uses the current language and preserves the filtered sequence") {
    Scene s;
    pat::test::start_game(s.world, s.groom_house);  // E30-T03: GameSetup names the player
    ev::EventSet events;
    ev::EventDef event;
    event.key = ev::event_key("test.wedding");
    event.scope = ev::ScopeKind::Character;
    event.title_key = "evt.test.wedding.title";
    events.events.push_back(event);

    ev::JournalEntry entry;
    entry.date = s.world.today();
    entry.recipient = s.groom_house;
    entry.key = event.key;
    entry.kind = ev::JournalKind::Notify;
    entry.a = static_cast<std::int32_t>(s.groom.value());
    REQUIRE(s.world.append_event_journal(entry));
    entry.key = ev::event_key("test_group");
    entry.param = 2;
    REQUIRE(s.world.append_event_journal(entry));
    entry.recipient = s.bride_house;
    REQUIRE(s.world.append_event_journal(entry));

    data::DirectorySource base(PATRIARCH_DATA_DIR);
    data::MemorySource extra("test");
    extra.add("loc/ru/test.pd", R"(
format_version = 1
evt.test.wedding.title = "Весть от {root}"
journal.test_group = "Сводка. Известий {n}."
)");
    extra.add("loc/en/test.pd", R"(
format_version = 1
journal.test_group = "Notices received: {n}."
)");
    const data::ContentSource* sources[] = {&base, &extra};
    auto loaded = loc::load_localization(sources);
    REQUIRE(loaded.ok());
    const auto& localizer = loaded.localizer;
    const auto before = s.world.compute_hash();
    const auto journal = build_journal(localizer, s.world, events, s.groom_house, {ev::JournalKind::Notify});
    REQUIRE(journal.size() == 2);
    CHECK(journal[0].text == "Весть от " + pat::game::character_display_name(s.world, s.groom));
    CHECK(journal[1].entry.seq == 1);
    CHECK(journal[1].text == "Сводка. Известий 2.");
    CHECK_FALSE(journal[1].date.empty());
    CHECK(s.world.compute_hash() == before);

    const std::string_view languages[] = {"en", "ru"};
    CHECK(loaded.localizer.set_chain(languages) == 2);
    execute(s.world, Command{s.groom_house, cmd::AcknowledgeJournal{journal[0].entry.seq}});
    const auto unread = build_journal(localizer, s.world, events, s.groom_house, {.unread_only = true});
    REQUIRE(unread.size() == 1);
    CHECK(unread[0].entry.seq == journal[1].entry.seq);
    CHECK(unread[0].text == "Notices received: 2.");
    CHECK(build_journal(localizer, s.world, events, s.bride_house).empty());
}

TEST_CASE("event log view: one chronicle contains each E7 and E8 fact and editorial notes") {
    Scene s;
    const CharacterId head = s.person(s.groom_house, Sex::Male);
    REQUIRE(s.world.set_dynasty_head(s.groom_house, head));
    const auto child = s.person(s.groom_house, Sex::Female, s.world.today());
    const auto marriage = MarriageRules::defaults();
    const ev::EventSettings events;
    const CommandContent content{.marriage = &marriage, .events = &events};
    const Command marry{{}, cmd::Marry{s.bride, s.groom}};

    World legacy = s.world;
    execute(legacy, marry);
    CHECK(legacy.chronicle(s.groom_house).size() == 2);
    execute(s.world, marry, content);
    execute(s.world, Command{s.groom_house, cmd::Tonsure{s.bride}}, content);
    (void)s.world.advance_day();
    REQUIRE(s.world.die(head, CauseOfDeath::Illness));
    REQUIRE(s.world.set_dynasty_head(s.groom_house, s.groom));
    const auto editorial = ev::chronicle_event_param(ev::event_key("chronicle.duel"));
    execute(s.world,
            Command{{}, cmd::RecordChronicle{s.groom_house, ChronicleKind::Note, head, child, editorial}},
            content);

    const auto& localizer = test::ui_localizer();
    const auto before = s.world.compute_hash();
    const auto history = build_chronicle(localizer, s.world, s.groom_house);
    REQUIRE(history.size() == 7);
    CHECK(history[0].text.find("возглавляет род") != std::string::npos);
    CHECK(history[1].text.find("родился ребёнок") != std::string::npos);
    CHECK(history[2].text.find("вступили в брак") != std::string::npos);
    CHECK(history[3].text.find("монашеский постриг") != std::string::npos);
    CHECK(history[4].text.find("больше нет в живых") != std::string::npos);
    CHECK(history[5].text.find("возглавляет род") != std::string::npos);
    CHECK(history[6].text.find("поединок") != std::string::npos);
    const auto archived_name = pat::game::character_display_name(s.world, head);
    REQUIRE_FALSE(archived_name.empty());
    CHECK(history[4].text.find(archived_name) != std::string::npos);
    CHECK(history[6].text.find(archived_name) != std::string::npos);
    const auto filtered = build_chronicle(
        localizer, s.world, s.groom_house, {.from = s.world.today(), .kind = ChronicleKind::Note});
    REQUIRE(filtered.size() == 1);
    CHECK(filtered[0].text == history[6].text);
    CHECK(s.world.compute_hash() == before);

    REQUIRE(s.world.set_dynasty_head(s.groom_house, {}));
    const auto heads =
        build_chronicle(localizer, s.world, s.groom_house, {.kind = ChronicleKind::HeadChanged});
    REQUIRE(heads.size() == 3);
    CHECK(heads.back().text ==
          pat::game::character_display_name(s.world, s.groom) + " больше не возглавляет род.");
}

TEST_CASE("event log view: the regency chronicle handles a named or imperial regent") {
    for (const bool imperial : {false, true}) {
        CAPTURE(imperial);
        Scene s;
        const auto ward = s.person(s.groom_house, Sex::Male, s.world.today());
        REQUIRE(s.world.set_dynasty_head(s.groom_house, ward));
        execute(
            s.world,
            Command{{},
                    cmd::AssignRegent{s.groom_house,
                                      ward,
                                      imperial ? CharacterId{} : s.groom,
                                      imperial ? family::RegencyKind::Imperial : family::RegencyKind::Council,
                                      {}}});
        REQUIRE(s.world.die(ward, CauseOfDeath::Illness));
        const auto notes =
            build_chronicle(test::ui_localizer(), s.world, s.groom_house, {.kind = ChronicleKind::Note});
        REQUIRE(notes.size() == 2);
        CHECK(notes.front().entry.param == kNoteRegencyStarted);
        CHECK(notes.back().entry.param == kNoteRegencyWardDied);
        const auto name = pat::game::character_display_name(s.world, ward);
        REQUIRE_FALSE(name.empty());
        CHECK(notes.front().text.find(name) != std::string::npos);
        CHECK(notes.back().text.find(name) != std::string::npos);
        if (imperial) {
            CHECK(notes.front().text.find("имперское регентство") != std::string::npos);
            CHECK(notes.back().text.find("Имперское регентство") != std::string::npos);
            CHECK(notes.front().text.find("неизвестный участник") == std::string::npos);
            CHECK(notes.back().text.find("неизвестный участник") == std::string::npos);
        } else {
            const auto regent = pat::game::character_display_name(s.world, s.groom);
            REQUIRE_FALSE(regent.empty());
            CHECK(notes.front().text.find(regent) != std::string::npos);
            CHECK(notes.back().text.find(regent) != std::string::npos);
        }
    }
}
