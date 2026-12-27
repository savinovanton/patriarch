#include "pat/ui/crisis_notice_window.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <filesystem>
#include <utility>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {
using namespace pat;
using Fixture = test::UiWindowFixture<ui::CrisisNoticeWindow>;
const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";

ui::RealmStateView bulletin_realm() {
    ui::RealmStateView state;
    state.available = true;
    state.emperor.name = "Пётр I";
    state.health = "Государь тяжело болен";
    state.phase_name = "Окно переворота";
    state.phase_hint = "На престол претендуют несколько родов.";
    state.window_open = true;
    return state;
}
}  // namespace

TEST_CASE("Court bulletin keeps health, phase and each unread row separate on the paused board") {
    Fixture f("crisis_notice.rml", kIcons);
    const auto& loc = test::ui_localizer();
    const auto state = bulletin_realm();
    ui::CrisisBulletin view;
    view.rows.push_back({"3 января 1703", loc.format("journal.emperor_grave"), true});
    view.rows.push_back({"3 января 1703", loc.format("chronicle.crisis.window"), true});
    for (int i = 0; i < 10; ++i)
        view.rows.push_back({"2 января 1703", loc.format("chronicle.crisis.unrest"), false});
    view.through = 36;
    int closed = 0;
    f.window->set_close_handler([&] { ++closed; });
    f.window->update(view, state);
    f.window->show(true);
    f.settle();
    REQUIRE(f.window->visible());
    CHECK(f.text("bulletin-emperor") == state.emperor.name);
    CHECK(f.text("bulletin-health") == state.health);
    CHECK(f.text("bulletin-phase") == state.phase_name);
    CHECK(f.text("bulletin-text-0") == view.rows[0].text);
    CHECK(f.text("bulletin-text-1") == view.rows[1].text);
    CHECK(f.text("bulletin-text-11") == view.rows.back().text);
    CHECK(std::abs(f.el("bulletin-sheet")->GetAbsoluteLeft() - 132.f) <= 1.f);
    CHECK(std::abs(f.el("bulletin-sheet")->GetAbsoluteTop() - 161.f) <= 1.f);
    CHECK(f.el("bulletin-resume-label")->GetOffsetWidth() > 0);
    CHECK(f.el("bulletin-close-label")->GetOffsetWidth() > 0);
    CHECK(f.text("bulletin-resume-label") == loc.format("ui.bulletin.resume_label"));
    CHECK(f.el("bulletin-list")->GetScrollTop() == 0.f);
    f.key(Rml::Input::KI_NEXT);
    CHECK(f.el("bulletin-list")->GetScrollTop() > 0.f);
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(closed == 1);
    CHECK_FALSE(f.window->visible());
    f.window->update({}, state);
    f.window->show(true);
    CHECK_FALSE(f.window->visible());
}

TEST_CASE("Court bulletin retries a refused acknowledgement without dropping a pending receipt") {
    Fixture f("crisis_notice.rml", kIcons);
    const auto state = bulletin_realm();
    ui::CrisisBulletin view;
    view.rows.push_back({"1 января 1703", state.health, true});
    std::vector<ui::CrisisRequest> requests;
    f.window->set_resume_handler([&](const ui::CrisisRequest& request) {
        requests.push_back(request);
        return requests.size() > 1;
    });
    f.window->update(view, state);
    f.window->show(true);
    f.settle();
    f.click(f.el("bulletin-resume"));
    REQUIRE(requests.size() == 1);
    CHECK(requests.front().action == ui::CrisisAction::Acknowledge);
    CHECK(requests.front().sequence == 0);
    CHECK(f.text("bulletin-error") == test::ui_localizer().format("ui.bulletin.failed"));
    view.through = 5;
    f.window->update(view, state);
    f.settle();
    f.click(f.el("bulletin-resume"));
    REQUIRE(requests.size() == 2);
    CHECK(requests.back().sequence == 5);
    f.click(f.el("bulletin-resume"));
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(requests.size() == 2);
    CHECK(f.window->visible());
    f.window->resume_rejected();
    f.settle();
    f.click(f.el("bulletin-close"));
    CHECK_FALSE(f.window->visible());
}
