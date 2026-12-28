// E11-T19: the bridge "snapshot -> UI" of the event engine: the window of a queued event, the queue, the
// notification list, the autopause signal and the commands back (ChooseEventOption, DeferEvent,
// AcknowledgeJournal), checked on snapshots before and after the choice.

#include "pat/game/event_view.hpp"
#include "pat/game/journal_view.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/economy/ledger.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>
#include <utility>

#include "event_compile_fixture.hpp"
#include "journal_session.hpp"
#include "ui_loc_fixture.hpp"
#include "ui_window_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat::sim;
namespace ev = pat::sim::events;
using economy::AccountRef;

constexpr auto kStart = Date::from_ymd(1703, 1, 1);

constexpr const char* kEvents = R"(
event "v.ask" {
    scope = character
    type = family
    category = house
    on = monthly_pulse
    option "pay" {
        effect = { dynasty = { pay = 100  change_honor = 3 } }
    }
    option "secret" {
        show_if = { age < 5 }
        effect = { set_flag = secret }
    }
    option "free" {
        default = yes
        effect = { set_flag = free }
    }
    option "rich" {
        trigger = { has_flag = never }
        effect = { set_flag = rich }
    }
}

event "v.news" {
    scope = realm
    type = imperial
    category = crisis
    display = notification
    urgency = critical
    on = on_game_start
    option "ok" { }
}
)";

const pat::loc::Localizer& texts() {
    static const pat::loc::Localizer localizer = [] {
        pat::data::DirectorySource base(PATRIARCH_DATA_DIR);
        pat::data::MemorySource extra("view");
        extra.add("loc/ru/view.pd", R"(
format_version = 1
evt.v.ask.title = "Вопрос для {speaker}"
evt.v.ask.desc = "Решает {actor}."
evt.v.ask.opt.pay = "Заплатить"
evt.v.ask.opt.secret = "Тайный"
evt.v.ask.opt.free = "Бесплатно"
evt.v.ask.opt.rich = "Недоступно"
evt.v.news.title = "Весть"
evt.v.news.desc = "Весть из столицы."
evt.v.news.opt.ok = "Принять"
)");
        const pat::data::ContentSource* roots[] = {&base, &extra};
        auto loaded = pat::loc::load_localization(roots);
        REQUIRE(loaded.ok());
        return std::move(loaded.localizer);
    }();
    return localizer;
}

struct Fixture {
    World world{kStart - 1, 7};
    DynastyId house;
    CharacterId head;
    ev::Catalog catalog = ev::Catalog::standard();
    std::shared_ptr<const ev::EventSet> set;

    Fixture() {
        REQUIRE(world.enable_dynasty_mode());
        house = world.create_dynasty(pat::core::StringId(1));
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = Date::from_ymd(1663, 1, 1);
        head = world.create_character(init);
        REQUIRE(world.set_dynasty_head(house, head));
        REQUIRE(world.enable_economy(DynastyId{}));
        REQUIRE(world.set_initial_treasury(AccountRef::of(house), 20'000));
        pat::test::start_game(world, house);
        auto c = pat::event_fixture::compile_event_files({{"events/v.pd", kEvents}}, {}, catalog);
        INFO(c.all_errors());
        REQUIRE(c.ok());
        set = std::make_shared<const ev::EventSet>(std::move(*c.set));
    }
};

pat::game::EventOptionNames names() {
    static const std::string who = "Иван";
    pat::game::EventOptionNames out;
    out.entity = [](ev::Scope scope) {
        pat::loc::Entity entity;
        if (!scope.empty()) {
            entity.fallback = who;
        }
        return entity;
    };
    return out;
}

}  // namespace

TEST_CASE("event view: the window of a queued event before and after the choice") {
    Fixture f;
    Simulation sim(std::move(f.world));
    REQUIRE(install_event_systems(sim, f.set, f.catalog));
    const auto& loc = texts();
    const auto config = ev::DispatchConfig{};

    {
        const auto env = config.trigger_env(sim.world());
        const auto empty = pat::game::build_event_queue(loc, env, f.catalog, *f.set, f.house, {}, names());
        CHECK(empty.modal.empty());
        CHECK_FALSE(empty.autopause_pending);
    }
    (void)sim.tick();
    const World& world = sim.world();
    const auto env = config.trigger_env(world);
    const auto before_hash = world.compute_hash().total;
    const auto queue = pat::game::build_event_queue(loc, env, f.catalog, *f.set, f.house, {}, names());
    REQUIRE(queue.modal.size() == 1);
    CHECK(queue.autopause_pending);
    CHECK(queue.modal_limit == 6);
    CHECK(queue.modal_this_month == 1);
    CHECK(queue.deferred == 0);
    const auto& view = queue.modal.front();
    CHECK(view.window.title == "Вопрос для Иван");
    CHECK(view.window.text == "Решает Иван.");
    CHECK(view.window.kind == "family");
    CHECK(view.window.category == "house");
    CHECK(view.window.date == "1 января 1703");
    CHECK(view.window.autopause);
    CHECK(view.defer_left == 2);
    // "secret" is hidden by show_if, so the rows are pay, free, rich; the map points at the program.
    REQUIRE(view.window.options.size() == 3);
    CHECK(view.option_map == std::vector<std::uint8_t>{0, 2, 3});
    CHECK(view.window.options[0].title == "Заплатить");
    CHECK(view.window.options[2].title == "Недоступно");
    INFO(view.window.options[0].unavailable_reason);
    CHECK(view.window.options[0].available);
    CHECK_FALSE(view.window.options[2].available);
    CHECK_FALSE(view.window.options[2].unavailable_reason.empty());
    CHECK(view.window.default_option == 1);
    CHECK(world.compute_hash().total == before_hash);

    // The tooltip shows what is applied: the payment and the honor.
    CHECK(view.window.options[0].detail == "−100 ₽");
    REQUIRE(view.window.options[0].consequences.terms.size() == 2);
    CHECK(view.window.options[0].consequences.terms[0].label == "Казна рода: −100 ₽");

    // The notification of the critical event waits unread.
    REQUIRE(queue.notifications.rows.size() == 1);
    CHECK(queue.notifications.unread == 1);
    CHECK(queue.notifications.unread_critical == 1);
    CHECK(queue.notifications.rows.front().urgency == ev::Urgency::Critical);
    CHECK(queue.notifications.rows.front().unread);

    CHECK_FALSE(pat::game::choose_command(view, 2));  // unavailable
    CHECK_FALSE(pat::game::choose_command(view, 3));  // missing
    const auto choice = pat::game::choose_command(view, 0);
    REQUIRE(choice);
    CHECK(choice->payload == CommandPayload{cmd::ChooseEventOption{view.instance, 0}});
    REQUIRE(sim.submit(*choice));
    (void)sim.tick();
    (void)sim.tick();
    CHECK(sim.world().treasury(AccountRef::of(f.house)) == 10'000);

    const auto after_env = config.trigger_env(sim.world());
    const auto after = pat::game::build_event_queue(loc, after_env, f.catalog, *f.set, f.house, {}, names());
    CHECK(after.modal.empty());
    CHECK(after.autopause_pending);  // the critical notification is still unread
    REQUIRE(after.notifications.rows.size() == 1);
    REQUIRE(sim.submit(pat::game::acknowledge_command(f.house, after.notifications.rows.front().seq)));
    (void)sim.tick();
    const auto done = pat::game::build_event_queue(
        loc, config.trigger_env(sim.world()), f.catalog, *f.set, f.house, {.unread_only = true}, names());
    CHECK_FALSE(done.autopause_pending);
    CHECK(done.notifications.rows.empty());
    CHECK(done.notifications.unread == 0);
    CHECK(done.notifications.total == 0);
}

TEST_CASE("event view: filters, order, the limit and houses that are not the player") {
    Fixture f;
    Simulation sim(std::move(f.world));
    REQUIRE(install_event_systems(sim, f.set, f.catalog));
    (void)sim.tick();
    const auto& loc = texts();
    const auto env = ev::DispatchConfig{}.trigger_env(sim.world());
    const auto world_hash = sim.world().compute_hash().total;

    pat::game::NotificationFilter filter;
    filter.urgency = ev::Urgency::Info;
    CHECK(pat::game::build_notification_list(loc, sim.world(), *f.set, f.house, filter).rows.empty());
    filter.urgency = ev::Urgency::Critical;
    filter.limit = 1;
    const auto critical = pat::game::build_notification_list(loc, sim.world(), *f.set, f.house, filter);
    CHECK(critical.rows.size() == 1);
    CHECK(critical.unread == 1);

    const DynastyId stranger{7};
    const auto other = pat::game::build_event_queue(loc, env, f.catalog, *f.set, stranger, {}, names());
    CHECK(other.modal.empty());
    CHECK(other.notifications.rows.empty());
    CHECK_FALSE(other.autopause_pending);
    CHECK(sim.world().compute_hash().total == world_hash);
}

TEST_CASE("event view: a deferred event leaves the modal list and DeferEvent runs out") {
    Fixture f;
    Simulation sim(std::move(f.world));
    REQUIRE(install_event_systems(sim, f.set, f.catalog));
    (void)sim.tick();
    const auto& loc = texts();
    const auto config = ev::DispatchConfig{};
    const auto first = pat::game::build_event_queue(
        loc, config.trigger_env(sim.world()), f.catalog, *f.set, f.house, {}, names());
    REQUIRE(first.modal.size() == 1);
    const auto defer = pat::game::defer_command(first.modal.front());
    REQUIRE(defer);
    REQUIRE(sim.submit(*defer));
    (void)sim.tick();
    const auto later = pat::game::build_event_queue(
        loc, config.trigger_env(sim.world()), f.catalog, *f.set, f.house, {}, names());
    CHECK(later.modal.empty());
    CHECK(later.deferred == 1);

    auto exhausted = first.modal.front();
    exhausted.defer_left = 0;
    CHECK_FALSE(pat::game::defer_command(exhausted));
}

TEST_CASE("event journal: live offers and rules come from the player world, stale changes are refused") {
    Fixture f;
    Simulation sim(std::move(f.world));
    REQUIRE(install_event_systems(sim, f.set, f.catalog));
    (void)sim.tick();
    const auto& world = sim.world();
    const auto before_hash = world.compute_hash().total;
    const auto inbox = pat::game::journal_snapshot(texts(), world, *f.set, names());
    CHECK(inbox.pending == 1);
    CHECK(inbox.unread == 1);
    REQUIRE(inbox.items.size() == 2);
    CHECK(inbox.items.front().kind == pat::ui::JournalKind::Decision);
    CHECK(inbox.items.front().title.find("Иван") != std::string::npos);
    CHECK(inbox.items.back().topic == pat::ui::JournalTopic::Crisis);
    CHECK(inbox.items.back().priority == pat::ui::JournalPriority::Critical);
    CHECK(inbox.items.back().age_days == 0);
    REQUIRE(inbox.frequencies.size() == 3);
    auto content = sim.installed_rules();
    content.events = &f.set->settings;
    const pat::ui::JournalRules desired{inbox.frequencies.back(), !inbox.rules.anchors};
    CHECK_FALSE(pat::game::journal_settings_order(world, content, inbox.rules, inbox.rules));
    CHECK_FALSE(pat::game::journal_settings_order(world, content, inbox.rules, {333, true}));
    const auto order = pat::game::journal_settings_order(world, content, inbox.rules, desired);
    REQUIRE(order);
    CHECK(world.compute_hash().total == before_hash);
    REQUIRE(sim.submit(*order));
    (void)sim.tick();
    CHECK(pat::game::journal_snapshot(texts(), sim.world(), *f.set, names()).rules == desired);
    CHECK_FALSE(pat::game::journal_settings_order(sim.world(), content, inbox.rules, desired));
}

TEST_CASE("event journal: only newly issued notices of the current house can interrupt play") {
    Fixture old;
    Fixture next;
    const auto foreign = next.world.create_dynasty(pat::core::StringId(2));
    ev::JournalEntry message;
    message.date = next.world.today();
    message.key = ev::event_key("v.news");
    message.urgency = static_cast<std::uint8_t>(ev::Urgency::Important);
    message.recipient = foreign;
    REQUIRE(next.world.append_event_journal(message));
    const auto delivery = [&](int mode, bool pause) {
        return pat::game::journal_delivery(old.world, next.world, *next.set, {mode, 1, 0}, pause);
    };
    CHECK_FALSE(delivery(2, true));
    message.recipient = next.house;
    message.urgency = static_cast<std::uint8_t>(ev::Urgency::Critical);
    REQUIRE(next.world.append_event_journal(message));
    CHECK_FALSE(delivery(2, true));
    message.urgency = static_cast<std::uint8_t>(ev::Urgency::Important);
    const auto seq = next.world.event_state().meta.next_journal_seq;
    REQUIRE(next.world.append_event_journal(message));
    CHECK_FALSE(delivery(0, true));
    REQUIRE(delivery(1, true));
    CHECK_FALSE(delivery(1, true)->pause);
    REQUIRE(delivery(2, false));
    CHECK_FALSE(delivery(2, false)->pause);
    REQUIRE(delivery(2, true));
    CHECK(delivery(2, true)->pause);
    CHECK(delivery(2, true)->seq == seq);
    CHECK_FALSE(pat::game::journal_delivery(next.world, next.world, *next.set, {}, true));
    CHECK_FALSE(pat::game::journal_delivery(next.world, old.world, *next.set, {}, true));
    const auto inbox = pat::game::journal_snapshot(texts(), next.world, *next.set, names());
    REQUIRE(inbox.items.size() == 2);
    CHECK(inbox.unread == 2);
}

TEST_CASE("event journal: in-session preferences wait for the applicable command receipt") {
    Fixture f;
    Simulation sim(std::move(f.world));
    REQUIRE(install_event_systems(sim, f.set, f.catalog));
    (void)sim.tick();
    const auto icons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";
    pat::test::UiWindowFixture<pat::ui::JournalWindow> screen("journal.rml", icons);
    auto* window = screen.window.get();
    pat::ui::SettingsModel local;
    int submitted = 0;
    int saved = 0;
    pat::spike::DecisionComplete pending;
    pat::spike::JournalSession session(std::move(screen.window),
                                       texts(),
                                       local,
                                       nullptr,
                                       {[&] { return sim.snapshot(); },
                                        [&] { return f.set.get(); },
                                        [&] { return sim.installed_rules(); },
                                        [] { return true; },
                                        [] {},
                                        [](std::uint32_t) { return false; },
                                        [&](const Command& command, pat::spike::DecisionComplete complete) {
                                            if (!sim.submit(command))
                                                return false;
                                            ++submitted;
                                            pending = std::move(complete);
                                            return true;
                                        },
                                        [&](const pat::ui::JournalPreferences& edited) {
                                            ++saved;
                                            local.pause_on_events = edited.pause;
                                            return true;
                                        }});
    REQUIRE(session.open());
    screen.settle();
    const auto press = [&](const char* id) {
        auto* button = window->document()->GetElementById(id);
        REQUIRE(button);
        screen.click(button);
    };
    press("journal-settings");
    press("journal-pause");
    press("journal-frequency");
    press("journal-apply");
    REQUIRE(submitted == 1);
    REQUIRE(pending);
    CHECK(saved == 0);
    CHECK(local.pause_on_events);
    (void)sim.tick();
    pending({sim.snapshot(), Rejection::None});
    screen.settle();
    CHECK(saved == 1);
    CHECK_FALSE(local.pause_on_events);
    CHECK(sim.world().event_state().meta.frequency_permille == 2000);
    press("journal-mark");
    REQUIRE(submitted == 2);
    (void)sim.tick();
    pending({sim.snapshot(), Rejection::None});
    screen.settle();
    CHECK(pat::game::journal_snapshot(texts(), sim.world(), *f.set).unread == 0);
    CHECK(saved == 1);
    session.reset();
    CHECK_FALSE(window->visible());
}
