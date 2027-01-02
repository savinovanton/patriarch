#include "pat/ui/plots_window.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {

using namespace pat;
using Fixture = test::UiWindowFixture<ui::PlotsWindow>;
using Action = ui::CrisisAction;

const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";
const ui::CrisisPerson kIvan{ui::FamilyId(1), ui::CrisisHouseId(1), "Иван Голицын", "Голицыны"};
const ui::CrisisPerson kYuri{ui::FamilyId(2), ui::CrisisHouseId(2), "Юрий Долгоруков", "Долгоруковы"};
const ui::CrisisPerson kAlexei{ui::FamilyId(3), ui::CrisisHouseId(3), "Алексей Романов", "Романовы"};

ui::CrisisControl
order(Action action, std::uint32_t plot = 0, ui::FamilyId person = {}, ui::CrisisHouseId house = {}) {
    ui::CrisisControl result;
    result.request = {.action = action, .person = person, .house = house, .plot = plot};
    result.enabled = true;
    return result;
}

ui::CrisisControl quote(
    std::uint32_t plot, ui::FamilyId person, std::uint8_t kind, std::int16_t points, std::int64_t unit_cost) {
    auto result = order(Action::Contribute, plot, person);
    result.request.kind = kind;
    result.request.points = points;
    result.request.cost = kind == 0 ? unit_cost * points : 0;
    return result;
}

ui::PlotListView scenario() {
    ui::PlotListView view;
    view.available = true;
    view.can_create = true;
    view.create = {{kYuri, order(Action::StartPlot, 0, kYuri.id), 7200},
                   {kAlexei, order(Action::StartPlot, 0, kAlexei.id), 4300}};
    view.empty_title = "Тишина при дворе";
    view.empty_note = "Вам не известно ни одного действующего заговора.";
    ui::PlotView plot;
    plot.id = 7;
    plot.kind = "Смена государя";
    plot.state_label = "Подготовка";
    plot.access = ui::PlotAccess::Organizer;
    plot.candidate = kYuri;
    plot.organizer = kIvan;
    plot.strength = 42;
    plot.secrecy_x100 = 6200;
    plot.readiness_x100 = 3300;
    plot.window.note = "Окно переворота закрыто.";
    plot.execute = order(Action::ExecuteCoup, plot.id);
    plot.execute->enabled = false;
    plot.execute->reason = "Подготовка не завершена.";

    auto& member = plot.members.emplace_back();
    member.character = kIvan;
    member.role = "Организатор";
    member.contributions = ui::PlotContributionView{{12, 0, 0, 0, 0}, 12};
    member.leave = order(Action::LeavePlot, plot.id, kIvan.id);
    constexpr std::array kinds{"Деньги", "Силы", "Влияние", "Доступ", "Сведения"};
    for (std::size_t i = 0; i < kinds.size(); ++i) {
        member.contribute.push_back(
            {kinds[i], quote(plot.id, kIvan.id, static_cast<std::uint8_t>(i), 1, 25'000)});
    }

    auto& invite = plot.invitations.emplace_back();
    invite.character = kAlexei;
    invite.score_x100 = 6000;
    invite.explanation.terms = {{"Связь с организатором", "+10", {}, {}}};
    invite.invite = order(Action::Invite, plot.id, kAlexei.id, kAlexei.house);
    plot.join.emplace_back(kYuri, order(Action::JoinPlot, plot.id, kYuri.id));
    plot.denounce = ui::DenounceView{.plot = plot.id,
                                     .accused = kIvan.house,
                                     .accused_name = kIvan.house_name,
                                     .confirmed = "Заговор раскроют.",
                                     .false_report = "Ваш род потеряет честь.",
                                     .participation_warning = "Ваш род участвует в заговоре.",
                                     .pending = {},
                                     .send = order(Action::Denounce, plot.id, {}, kIvan.house)};
    view.plots.push_back(plot);
    return view;
}

std::string tr(const char* key) {
    return test::ui_localizer().format(std::string("ui.plots_window.") + key);
}

test::Layer
relative_layer(const char* board, const char* name, const char* frame_name = "Window / Заговоры") {
    const auto frame = test::find_layer("plots_coup.pd", frame_name, false, board);
    REQUIRE(frame.found);
    auto layer = test::find_layer("plots_coup.pd", name, false, board);
    layer.x -= frame.x;
    layer.y -= frame.y;
    return layer;
}

}  // namespace

TEST_CASE("Plots invite tooltip is a public forecast tied to a visible current recipient") {
    Fixture f("plots.rml", kIcons);
    auto view = scenario();
    auto& invite = view.plots.front().invitations.front();
    invite.decision.label = "Оценка приглашения";
    invite.decision.value = "60";
    invite.decision.terms = {{"Обстоятельство", "+60", {}, {}}};
    invite.decision.footer = "Ответ рода может отличаться.";
    f.window->set_action_handler([](const ui::CrisisRequest&) { return true; });
    f.window->update(view);
    f.window->show(true);
    f.settle();
    const std::string key = "plots.invite.7.3";
    CHECK(f.window->tooltip(key) == nullptr);
    f.click(f.el("plots-invite"));
    REQUIRE(f.window->tooltip(key) != nullptr);
    CHECK(*f.window->tooltip(key) == invite.decision);
    CHECK(f.el("plots-choice-3")->GetAttribute<Rml::String>("data-tip", "") == key);
    CHECK(f.text("plots-choice-factors").find("Связь с организатором") != std::string::npos);
    CHECK(f.window->tooltip("plots.invite.8.3") == nullptr);
    CHECK(f.window->tooltip("plots.invite.7.999") == nullptr);
    CHECK(f.window->tooltip("plots.report.7.3") == nullptr);

    f.click(f.el("plots-prepare"));
    CHECK(f.window->tooltip(key) == nullptr);
    f.click(f.el("plots-cancel"));
    REQUIRE(f.window->tooltip(key) != nullptr);

    auto changed = view;
    changed.plots.front().invitations.front().invite.request.house = kYuri.house;
    f.window->update(changed);
    CHECK(f.window->tooltip(key) == nullptr);
    f.window->update(view);
    REQUIRE(f.window->tooltip(key) != nullptr);

    changed = view;
    changed.plots.front().invitations.clear();
    f.window->update(changed);
    CHECK(f.window->tooltip(key) == nullptr);
    f.window->update(view);
    REQUIRE(f.window->tooltip(key) != nullptr);

    changed = view;
    changed.plots.front().access = ui::PlotAccess::Known;
    f.window->update(changed);
    CHECK(f.window->tooltip(key) == nullptr);
    f.window->update(view);
    REQUIRE(f.window->tooltip(key) != nullptr);

    f.window->show(false);
    CHECK(f.window->tooltip(key) == nullptr);
    f.window->show(true);
    f.settle();
    f.click(f.el("plots-invite"));
    REQUIRE(f.window->tooltip(key) != nullptr);
    changed.available = false;
    f.window->update(changed);
    CHECK(f.window->tooltip(key) == nullptr);
}

TEST_CASE("Plots follows Penpot and switches from a known plot to a coup review without sending an order") {
    Fixture f("plots.rml", kIcons);
    auto view = scenario();
    auto& known = view.plots.front();
    known.access = ui::PlotAccess::Known;
    auto ready = scenario().plots.front();
    ready.id = 9;
    ready.window.open = true;
    ready.state = ui::PlotStage::Ready;
    ready.execute = order(Action::ExecuteCoup, ready.id);
    view.plots.push_back(ready);
    std::uint32_t reviewed = 0;
    int submitted = 0;
    f.window->set_coup_handler([&](std::uint32_t plot) { reviewed = plot; });
    f.window->set_action_handler([&](const ui::CrisisRequest&) {
        ++submitted;
        return true;
    });
    f.window->update(view);
    f.window->show(true);
    f.settle();

    f.check_rect("plots-summary", relative_layer("37 / Заговоры", "Plot / boyar"), "plots-sheet");
    f.check_rect("plots-member-1", relative_layer("37 / Заговоры", "Plot member / Голицыны"), "plots-sheet");
    CHECK(f.text("plots-member-1").find(kIvan.name) != std::string::npos);
    CHECK(f.text("plots-metrics").find(tr("secrecy")) == std::string::npos);
    CHECK(f.text("plots-member-1").find("Деньги") == std::string::npos);
    CHECK_FALSE(f.has("plots-contribute"));
    CHECK_FALSE(f.has("plots-invite"));
    CHECK_FALSE(f.has("plots-review"));

    f.click(f.el("plots-list"));
    REQUIRE(f.el("plots-entry-7")->Focus());
    f.key(Rml::Input::KI_DOWN);
    CHECK(f.ui->context()->GetFocusElement() == f.el("plots-entry-9"));
    f.key(Rml::Input::KI_RETURN);
    CHECK(f.text("plots-metrics").find(tr("secrecy")) != std::string::npos);
    CHECK(f.text("plots-member-1").find("Деньги") != std::string::npos);
    Rml::ElementList metrics;
    f.el("plots-metrics")->QuerySelectorAll(metrics, ".plots-spread");
    std::size_t visible = 0;
    for (auto* metric : metrics) {
        if (!metric->IsVisible(true))
            continue;
        ++visible;
        auto* label = metric->GetChild(0);
        auto* value = metric->GetChild(1);
        REQUIRE(label != nullptr);
        REQUIRE(value != nullptr);
        CHECK(label->GetOffsetWidth() > 300.0f);
        CHECK(value->GetOffsetWidth() > 100.0f);
        CHECK(label->GetAbsoluteLeft() + label->GetOffsetWidth() <= value->GetAbsoluteLeft() + 1.0f);
    }
    CHECK(visible >= 3);
    f.click(f.el("plots-review"));
    CHECK(reviewed == 9);
    CHECK(submitted == 0);
    CHECK_FALSE(f.window->visible());
}

TEST_CASE("Plots keeps full names and selection inside a scrollable list of claimants") {
    Fixture f("plots.rml", kIcons);
    auto view = scenario();
    view.plots.clear();
    view.create.clear();
    for (std::uint32_t i = 1; i <= 12; ++i) {
        const auto id = ui::FamilyId(i);
        ui::CrisisPerson person{id,
                                ui::CrisisHouseId(1),
                                i == 2 ? "Ксения Андреевна Голицына" : "Матвей Иванович Голицын",
                                "Голицыны"};
        view.create.push_back({person, order(Action::StartPlot, 0, id), std::nullopt});
    }
    f.window->update(view);
    f.window->show(true);
    f.settle();
    f.click(f.el("plots-empty-create"));
    auto* list = f.el("plots-choices");
    REQUIRE(list->GetClientWidth() > 350.0f);
    CHECK(list->GetScrollHeight() > list->GetClientHeight());
    for (auto* row : {f.el("plots-choice-1"), f.el("plots-choice-2"), f.el("plots-choice-12")}) {
        CHECK(row->GetOffsetWidth() >= list->GetClientWidth() - 2.0f);
        CHECK(row->GetAbsoluteLeft() + row->GetOffsetWidth() <=
              list->GetAbsoluteLeft() + list->GetClientWidth() + 2.0f);
        CHECK(row->GetScrollWidth() <= row->GetClientWidth() + 1.0f);
        CHECK(row->GetOffsetHeight() < 116.0f);
    }
    f.click(f.el("plots-choice-2"));
    CHECK(f.text("plots-choice-name").find("Ксения Андреевна Голицына") != std::string::npos);
    CHECK(f.el("plots-choice-2")->IsClassSet("plots-selected"));
}

TEST_CASE("Plots explains denied creation choices and rejects a confirmation when the sovereign changes") {
    Fixture f("plots.rml", kIcons);
    auto view = scenario();
    view.plots.clear();
    view.create[0].create.enabled = false;
    view.create[0].create.reason = "Ваш род уже поддерживает другой замысел.";
    view.create[1].create.request.organizer = kIvan.id;
    view.create[1].create.request.expected_sovereign = kYuri.id;
    view.creation_warning = test::ui_localizer().format("ui.crisis.plots.creation_warning");
    view.coup_warning = test::ui_localizer().format("ui.crisis.coup.warning.execution");
    std::vector<ui::CrisisRequest> submitted;
    f.window->set_action_handler([&](const ui::CrisisRequest& request) {
        submitted.push_back(request);
        return false;
    });
    f.window->update(view);
    f.window->show(true);
    f.settle();
    f.check_rect(
        "plots-empty-create", relative_layer("36 / Заговоры", "Button / Создать заговор"), "plots-sheet");

    f.click(f.el("plots-empty-create"));
    f.click(f.el("plots-choice-2"));
    CHECK(f.text("plots-choice-reason") == view.create[0].create.reason);
    f.click(f.el("plots-prepare"));
    CHECK_FALSE(f.has("plots-confirm"));
    f.click(f.el("plots-choice-3"));
    CHECK(f.text("plots-choice-score").find("43") != std::string::npos);
    CHECK(f.text("plots-creation-warning") == view.creation_warning);
    f.click(f.el("plots-prepare"));
    CHECK(f.text("plots-plan-warning") == view.creation_warning);
    REQUIRE(f.has("plots-plan-risk"));
    CHECK(f.text("plots-plan-risk") == view.coup_warning);
    auto* risk = f.el("plots-plan-risk");
    CHECK(risk->GetAbsoluteTop() + risk->GetOffsetHeight() <= f.el("plots-confirm")->GetAbsoluteTop());
    CHECK(submitted.empty());

    view.create[1].create.request.expected_sovereign = kIvan.id;
    f.window->update(view);
    f.settle();
    CHECK(f.text("plots-confirm-reason") == tr("stale"));
    f.click(f.el("plots-confirm"));
    CHECK(submitted.empty());
    f.key(Rml::Input::KI_ESCAPE);
    f.click(f.el("plots-prepare"));
    f.click(f.el("plots-confirm"));
    REQUIRE(submitted.size() == 1);
    CHECK(submitted.back().expected_sovereign == kIvan.id);
    CHECK(f.text("plots-alert") == tr("queue_failed"));
}

TEST_CASE("Plots requires a fresh confirmed contribution quote and respects the eventual receipt") {
    Fixture f("plots.rml", kIcons);
    auto view = scenario();
    std::int64_t unit_cost = 25'000;
    f.window->set_quote_handler(
        [&](std::uint32_t plot, ui::FamilyId person, std::uint8_t kind, std::int16_t points) {
            return quote(plot, person, kind, points, unit_cost);
        });
    std::vector<ui::CrisisRequest> submitted;
    f.window->set_action_handler([&](const ui::CrisisRequest& request) {
        submitted.push_back(request);
        return true;
    });
    f.window->update(view);
    f.window->show(true);
    f.settle();

    f.click(f.el("plots-contribute"));
    CHECK(f.has("plots-kind-4"));
    REQUIRE(f.el("plots-kind-0")->Focus());
    f.key(Rml::Input::KI_RIGHT);
    CHECK(f.text("plots-quote-cost").find(tr("no_cost")) != std::string::npos);
    f.key(Rml::Input::KI_LEFT);
    f.click(f.el("plots-more"));
    CHECK(f.text("plots-quote-cost").find("500 ₽") != std::string::npos);
    f.click(f.el("plots-contribution-next"));
    CHECK(f.text("plots-plan-price") == "500 ₽");

    unit_cost = 30'000;
    f.click(f.el("plots-confirm"));
    CHECK(submitted.empty());
    CHECK(f.text("plots-plan-price") == "500 ₽");
    CHECK(f.text("plots-confirm-reason") == tr("stale_quote"));
    f.click(f.el("plots-cancel"));
    CHECK(f.text("plots-quote-cost").find("600 ₽") != std::string::npos);
    f.click(f.el("plots-contribution-next"));
    REQUIRE(f.el("plots-confirm")->Focus());
    f.key(Rml::Input::KI_RETURN);
    REQUIRE(submitted.size() == 1);
    CHECK(submitted.back().action == Action::Contribute);
    CHECK(submitted.back().person == kIvan.id);
    CHECK(submitted.back().plot == 7);
    CHECK(submitted.back().points == 2);
    CHECK(submitted.back().cost == 60'000);
    CHECK(f.text("plots-confirm-reason") == tr("queued"));

    f.key(Rml::Input::KI_ESCAPE);
    f.click(f.el("plots-close"));
    f.click(f.el("plots-confirm"));
    CHECK(f.has("plots-confirm"));
    CHECK(submitted.size() == 1);
    f.window->action_finished(false);
    f.settle();
    CHECK(f.text("plots-alert") == tr("rejected"));
    f.click(f.el("plots-confirm"));
    REQUIRE(submitted.size() == 2);

    view.plots[0].members[0].contributions = ui::PlotContributionView{{14, 0, 0, 0, 0}, 14};
    f.window->update(view);
    f.window->action_finished(true);
    f.settle();
    CHECK(f.text("plots-result") == tr("applied_contribution"));
    CHECK(f.text("plots-member-1").find("14") != std::string::npos);
}

TEST_CASE(
    "Plots confirms a report with consequences and shows pending and completed records after receipts") {
    Fixture f("plots.rml", kIcons);
    auto view = scenario();
    std::vector<ui::CrisisRequest> submitted;
    std::uint32_t reviewed = 0;
    f.window->set_action_handler([&](const ui::CrisisRequest& request) {
        submitted.push_back(request);
        return true;
    });
    f.window->set_coup_handler([&](std::uint32_t plot) { reviewed = plot; });
    f.window->update(view);
    f.window->show(true);
    f.settle();

    f.click(f.el("plots-denounce"));
    f.check_rect("plots-report-confirmed",
                 relative_layer("39 / Донос о заговоре",
                                "Notice / Если сведения подтвердятся",
                                "Window / Донос о заговоре"),
                 "plots-sheet");
    const auto& report = *view.plots.front().denounce;
    CHECK(f.text("plots-report-confirmed").find(report.confirmed) != std::string::npos);
    CHECK(f.text("plots-report-false").find(report.false_report) != std::string::npos);
    CHECK(f.text("plots-report-warning") == report.participation_warning);
    CHECK(submitted.empty());
    f.click(f.el("plots-confirm"));
    REQUIRE(submitted.size() == 1);
    CHECK(submitted.front().action == Action::Denounce);
    CHECK(submitted.front().house == kIvan.house);
    CHECK_FALSE(f.has("plots-pending"));

    view.plots.front().denounce->pending = ui::DenunciationPending{1, "Донесение рассматривается.", 3};
    view.pending_reports = {*view.plots.front().denounce};
    view.verdicts.push_back({"4 июня", "Долгоруковы", "Донос подтверждён", "Вынесено решение."});
    ui::CoupResultView receipt;
    receipt.plot = 18;
    receipt.sequence = 4;
    receipt.title = "Власть переменилась";
    view.outcomes.push_back(receipt);
    f.window->update(view);
    f.window->action_finished(true);
    f.settle();

    CHECK(f.text("plots-heading") == tr("report_sent"));
    CHECK(f.text("plots-pending").find("Донесение рассматривается.") != std::string::npos);
    CHECK(f.text("plots-verdicts").find("Донос подтверждён") != std::string::npos);
    f.click(f.el("plots-outcome-4"));
    CHECK(reviewed == 18);
    CHECK(submitted.size() == 1);
}

TEST_CASE("Plots uses separate confirmations for invitations, joining and voluntary exit") {
    Fixture f("plots.rml", kIcons);
    const auto view = scenario();
    std::vector<ui::CrisisRequest> submitted;
    f.window->set_action_handler([&](const ui::CrisisRequest& request) {
        submitted.push_back(request);
        return true;
    });
    f.window->update(view);
    f.window->show(true);
    f.settle();

    f.click(f.el("plots-invite"));
    CHECK(f.text("plots-choice-factors").find("Связь с организатором") != std::string::npos);
    f.click(f.el("plots-prepare"));
    f.click(f.el("plots-confirm"));
    REQUIRE(submitted.size() == 1);
    CHECK(submitted.back().action == Action::Invite);
    CHECK(submitted.back().house == kAlexei.house);
    f.window->action_finished(true);
    f.settle();

    f.click(f.el("plots-join"));
    f.click(f.el("plots-prepare"));
    f.click(f.el("plots-confirm"));
    REQUIRE(submitted.size() == 2);
    CHECK(submitted.back().action == Action::JoinPlot);
    CHECK(submitted.back().person == kYuri.id);
    f.window->action_finished(true);
    f.settle();

    f.click(f.el("plots-leave"));
    f.click(f.el("plots-prepare"));
    CHECK(f.text("plots-heading") == tr("confirm_leave"));
    f.click(f.el("plots-confirm"));
    REQUIRE(submitted.size() == 3);
    CHECK(submitted.back().action == Action::LeavePlot);
    CHECK(submitted.back().person == kIvan.id);
}
