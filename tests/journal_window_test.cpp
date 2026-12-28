#include "pat/ui/journal_window.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {
using namespace pat;
using ui::JournalKind;
using ui::JournalPriority;
using ui::JournalTopic;

const auto kJournalIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";
constexpr const char* kJournalDoc = "journal.rml";
using JournalFixture = test::UiWindowFixture<ui::JournalWindow>;

ui::JournalSnapshot journal_sample() {
    ui::JournalSnapshot view;
    view.items = {
        {JournalKind::Decision,
         JournalPriority::Critical,
         JournalTopic::Court,
         7,
         0,
         true,
         "1 января 1708",
         "Письмо из Москвы",
         "Государь ожидает вашего ответа. Вы приглашены ко двору."},
        {JournalKind::Rumour,
         JournalPriority::Important,
         JournalTopic::Crisis,
         7,
         1,
         true,
         "31 декабря 1707",
         "Признаки заговора",
         "Сведения о заговорщиках доступны для оценки."},
        {JournalKind::Notice,
         JournalPriority::Info,
         JournalTopic::Economy,
         0,
         7,
         false,
         "25 декабря 1707",
         "Сбор податей завершён",
         "Доход поступил в казну рода."},
    };
    view.unread = 1;
    view.pending = 1;
    view.month_limit = 6;
    view.frequencies = {500, 1000, 2000};
    return view;
}

void find_nothing(JournalFixture& f) {
    f.click(f.el("journal-search"));
    f.ui->context()->ProcessTextInput(Rml::String("Архангельск"));
    f.settle();
    CHECK(f.el("journal-search")->GetAttribute<Rml::String>("value", "") == "Архангельск");
    REQUIRE(f.has("journal-empty"));
    CHECK_FALSE(f.has("journal-detail"));
}

void journal_rect(JournalFixture& f, const char* control, const char* layer) {
    f.check_rect(control, test::find_layer("chronicle_journal.pd", layer), "house-canvas");
}
}  // namespace

TEST_CASE("journal: combine period, priority, type, topic and case-insensitive Russian search") {
    const auto sample = journal_sample();
    ui::JournalFilter filter;
    filter.search = "заверШЁН";
    CHECK(ui::filter_journal(sample, filter) == std::vector<std::size_t>{2});
    filter.days = 7;
    CHECK(ui::filter_journal(sample, filter).empty());
    filter.search = "ОЦЕНКИ";
    filter.kind = JournalKind::Rumour;
    filter.topic = JournalTopic::Crisis;
    filter.priority = JournalPriority::Important;
    CHECK(ui::filter_journal(sample, filter) == std::vector<std::size_t>{1});
    filter.topic = JournalTopic::Economy;
    CHECK(ui::filter_journal(sample, filter).empty());
    filter = {};
    filter.search = "1707";
    CHECK(ui::filter_journal(sample, filter).size() == 2);
}

TEST_CASE(
    "journal: boards 67 and 68, find a message, keep its identity and route only the pending decision") {
    JournalFixture f(kJournalDoc, kJournalIcons);
    std::optional<std::uint32_t> offered;
    f.window->set_event_handler([&](std::uint32_t id) {
        offered = id;
        return false;
    });
    f.window->show(journal_sample(), {});
    f.settle();
    journal_rect(f, "journal-by-type", "Button / Все типы · все приоритеты");
    journal_rect(f, "journal-by-topic", "Button / Экономика · за неделю");
    journal_rect(f, "journal-search", "Field / Поиск в журнале");
    journal_rect(f, "journal-entry-0", "Journal item / Письмо из Москвы");
    journal_rect(f, "journal-entry-2", "Journal item / Сбор податей завершён");
    journal_rect(f, "journal-detail", "Journal selected item");
    journal_rect(f, "journal-detail-kind", "Status / ТРЕБУЕТ РЕШЕНИЯ");
    CHECK(f.text("journal-detail-kind") == "ТРЕБУЕТ РЕШЕНИЯ");
    CHECK(f.el("journal-detail-kind")->GetAbsoluteLeft() + f.el("journal-detail-kind")->GetOffsetWidth() <
          f.el("journal-seal")->GetAbsoluteLeft());
    journal_rect(f, "journal-open", "Button / Открыть событие");
    f.click(f.el("journal-open"));
    REQUIRE(offered);
    CHECK(*offered == 7);
    CHECK(f.has("journal-error"));
    f.click(f.el("journal-entry-1"));
    CHECK_FALSE(f.has("journal-open"));
    CHECK(f.text("journal-detail-title") == "Признаки заговора");
    auto moved = journal_sample();
    std::swap(moved.items[0], moved.items[1]);
    f.window->update(std::move(moved));
    f.settle();
    CHECK(f.text("journal-detail-title") == "Признаки заговора");
    f.el("journal-entry-0")->Focus();
    f.key(Rml::Input::KI_DOWN);
    CHECK(f.has("journal-open"));
    find_nothing(f);
    f.click(f.el("journal-reset"));
    CHECK(f.el("journal-search")->GetAttribute<Rml::String>("value", "").empty());
    CHECK(f.has("journal-detail"));
    f.click(f.el("journal-period"));
    CHECK_FALSE(f.has("journal-entry-2"));
    f.key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(f.window->visible());
}

TEST_CASE("journal: board 69 commits only reviewed settings, escape and rejection keep the current rules") {
    JournalFixture f(kJournalDoc, kJournalIcons);
    const ui::JournalPreferences original;
    int submitted = 0;
    ui::JournalPreferences desired;
    f.window->set_apply_handler([&](const auto& seen, const auto& edited) {
        ++submitted;
        CHECK(seen == original);
        desired = edited;
        return true;
    });
    f.window->show(journal_sample(), original);
    f.settle();
    f.click(f.el("journal-settings"));
    journal_rect(f, "journal-option-crisis", "Event preference / Заговоры и переворот");
    journal_rect(f, "journal-option-anchors", "Event preference / Исторические якоря");
    journal_rect(f, "journal-apply", "Button / Применить");
    f.click(f.el("journal-frequency"));
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(submitted == 0);
    f.click(f.el("journal-settings"));
    for (const auto* id : {"journal-frequency",
                           "journal-anchors",
                           "journal-hints",
                           "journal-pause",
                           "journal-crisis",
                           "journal-court",
                           "journal-economy",
                           "journal-apply"})
        f.click(f.el(id));
    CHECK(submitted == 1);
    CHECK(desired.rules.frequency_permille == 2000);
    CHECK_FALSE(desired.rules.anchors);
    CHECK_FALSE(desired.pause);
    CHECK(desired.hints == 2);
    CHECK(desired.channels.crisis == 0);
    CHECK(desired.channels.court == 2);
    CHECK(desired.channels.economy == 1);
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.has("journal-apply"));
    f.window->finish_apply(false);
    f.settle();
    CHECK(f.has("journal-error"));
    f.click(f.el("journal-apply"));
    REQUIRE(submitted == 2);
    f.window->finish_apply(true);
    f.settle();
    CHECK(f.has("journal-settings"));
    f.click(f.el("journal-settings"));
    CHECK(f.text("journal-frequency").find("высокая") != std::string::npos);
    f.click(f.el("journal-apply"));
    CHECK(submitted == 2);
}

TEST_CASE("journal: an empty inbox and one allowed frequency still permit client preferences") {
    JournalFixture f(engine::PixelSize{1280, 720}, kJournalDoc, kJournalIcons);
    ui::JournalSnapshot snapshot;
    snapshot.frequencies = {1000};
    f.window->show(snapshot, {});
    f.settle();
    REQUIRE(f.has("journal-empty"));
    CHECK(f.text("journal-empty-title") == "Пока нет уведомлений");
    f.click(f.el("journal-settings"));
    CHECK(f.el("journal-frequency")->HasAttribute("disabled"));
    int saves = 0;
    f.window->set_apply_handler([&](const auto& seen, const auto& changed) {
        ++saves;
        CHECK(seen.rules == changed.rules);
        f.window->finish_apply(true);
        return true;
    });
    f.click(f.el("journal-hints"));
    f.click(f.el("journal-apply"));
    CHECK(saves == 1);
    f.click(f.el("journal-map"));
    CHECK_FALSE(f.window->visible());
}

TEST_CASE("journal: notification zero is distinct from an offer and prefix acknowledgement is explicit") {
    JournalFixture f(kJournalDoc, kJournalIcons);
    auto sample = journal_sample();
    sample.items[2].unread = true;
    sample.items[1].unread = false;
    std::optional<std::uint32_t> seen;
    f.window->set_notice_handler([&](auto seq) {
        seen = seq;
        return true;
    });
    f.window->show_notice(sample.items[2]);
    f.settle();
    CHECK_FALSE(f.window->visible());
    CHECK_FALSE(f.window->document()->IsModal());
    f.click(f.el("journal-notice"));
    REQUIRE(seen);
    CHECK(*seen == 0);
    std::optional<std::uint32_t> through;
    f.window->set_read_handler([&](auto seq) {
        through = seq;
        return true;
    });
    f.window->show(sample, {}, seen);
    f.settle();
    CHECK(f.window->document()->IsModal());
    CHECK(f.text("journal-detail-title") == "Сбор податей завершён");
    f.click(f.el("journal-kind"));
    CHECK_FALSE(f.has("journal-mark"));
    f.click(f.el("journal-reset"));
    CHECK_FALSE(through);
    f.click(f.el("journal-mark"));
    REQUIRE(through);
    CHECK(*through == 0);
    sample.unread = 0;
    sample.items[2].unread = false;
    f.window->finish_read(true, std::move(sample));
    f.settle();
    CHECK_FALSE(f.has("journal-mark"));
}
