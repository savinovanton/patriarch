#include "pat/ui/throne_window.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {

using namespace pat;
using Fixture = test::UiWindowFixture<ui::ThroneWindow>;
using Action = ui::CrisisAction;

const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";
const ui::CrisisPerson kPeter{ui::FamilyId(0), ui::CrisisHouseId(0), "Пётр I", "Дом Романовых"};
const ui::CrisisPerson kAlexei{ui::FamilyId(1), ui::CrisisHouseId(0), "Царевич Алексей", "Романовы"};
const ui::CrisisPerson kIvan{ui::FamilyId(2), ui::CrisisHouseId(1), "Иван Голицын", "Голицыны"};
const ui::CrisisPerson kAndrei{ui::FamilyId(3), ui::CrisisHouseId(2), "Андрей Меншиков", "Меншиковы"};

ui::CrisisControl control(Action action, ui::FamilyId target, std::uint8_t basis = 0) {
    ui::CrisisControl result;
    result.request = {.action = action, .person = target, .kind = basis};
    result.enabled = true;
    return result;
}

ui::ThroneClaimant claimant(const ui::CrisisPerson& person, const char* basis, int score) {
    ui::ThroneClaimant result;
    result.character = person;
    result.basis_key = basis;
    result.strength_x100 = score * 100;
    result.strength = std::to_string(score);
    result.groups = {{{"Основание", (score - 40) * 100, std::to_string(score - 40)},
                      {"Признание", 1800, "+18"},
                      {"Поддержка", 1200, "+12"},
                      {"Вера и законность", 1000, "+10"}}};
    result.explanation.terms = {{"Вклад Церкви", "+10", {}, {{"Благословение", "+10", {}, {}}}}};
    result.support = control(Action::SupportClaim, person.id);
    return result;
}

ui::ThroneView throne() {
    ui::ThroneView view;
    view.available = true;
    view.state = ui::ThroneReigning{kPeter, "Москва", "12 января 1703", 7800, 6000};
    view.heir = ui::ThroneHeir{kAlexei, "Назначенная линия", true};
    view.law = "Единонаследие";
    view.claimants = {claimant(kAlexei, "ui.crisis.throne.basis.appointed", 92),
                      claimant(kIvan, "ui.crisis.throne.basis.blood", 72),
                      claimant(kAndrei, "ui.crisis.throne.basis.force", 54)};
    view.claimants[0].is_designated = true;
    view.claimants[1].supporters = {{kAndrei.house, kAndrei.house_name}};
    view.claimants[1].withdraw = control(Action::WithdrawClaim, kIvan.id);
    view.detail_hint = "Контроль столицы учитывается при перевороте.";
    view.press_label = "Заявить претензию";
    view.withdraw_label = "Отозвать претензию";
    view.support_label = "Поддержать претендента";
    view.remove_support_label = "Отозвать поддержку";

    ui::ThronePressClaim press;
    press.character = kIvan;
    press.options = {{{"ui.crisis.throne.basis.blood", control(Action::PressClaim, kIvan.id, 0)},
                      {"ui.crisis.throne.basis.marriage", control(Action::PressClaim, kIvan.id, 2)},
                      {"ui.crisis.throne.basis.force", control(Action::PressClaim, kIvan.id, 3)}}};
    view.press_claims.push_back(std::move(press));
    return view;
}

std::string tr(const char* key) {
    return test::ui_localizer().format(std::string("ui.throne_window.") + key);
}

test::Layer relative_layer(const char* name, const char* board) {
    const auto frame = test::find_layer("throne.pd", "Window / Престол", false, board);
    REQUIRE(frame.found);
    auto layer = test::find_layer("throne.pd", name, false, board);
    layer.x -= frame.x;
    layer.y -= frame.y;
    return layer;
}

}  // namespace

TEST_CASE("Throne geometry follows the reigning and vacant boards and keeps the claimant list scrollable") {
    Fixture f("throne.rml", kIcons);
    auto view = throne();
    int realm_opened = 0;
    f.window->set_realm_handler([&] { ++realm_opened; });
    f.window->update(view);
    f.window->show(true);
    f.settle();

    const char* board = "33 / Престол";
    const auto frame = test::find_layer("throne.pd", "Window / Престол", false, board);
    REQUIRE(frame.found);
    auto* sheet = f.el("throne-sheet");
    CHECK(std::abs(sheet->GetAbsoluteLeft() - frame.x) <= 1.0);
    CHECK(std::abs(sheet->GetAbsoluteTop() - frame.y) <= 1.0);
    CHECK(std::abs(sheet->GetOffsetWidth() - frame.w) <= 1.0);
    CHECK(std::abs(sheet->GetOffsetHeight() - frame.h) <= 1.0);
    f.check_rect("throne-sovereign", relative_layer("Sovereign", board), "throne-sheet");
    f.check_rect("throne-claimant-1", relative_layer("Claim / Царевич Алексей", board), "throne-sheet");
    f.check_rect("throne-claimant-2", relative_layer("Claim / Иван Голицын", board), "throne-sheet");
    f.check_rect(
        "throne-notice", relative_layer("Notice / Из чего складывается право", board), "throne-sheet");
    CHECK(f.text("throne-state-name") == kPeter.name);
    CHECK(f.text("throne-heir-name") == kAlexei.name);
    CHECK(f.text("throne-health") == "78 / 100");
    CHECK(f.text("throne-authority") == "60 / 100");
    CHECK(f.text("throne-law").find(view.law) != std::string::npos);
    CHECK_FALSE(f.has("throne-plots"));

    board = "34 / Престол";
    view.state = ui::ThroneVacant{
        "8 марта 1703", "6 июня 1703", 28, 62, "Претенденты оспаривают право наследника", "Наследие смуты"};
    f.window->update(view);
    f.settle();
    f.check_rect("throne-sovereign", relative_layer("Sovereign", board), "throne-sheet");
    CHECK(f.text("throne-state-name") == tr("interregnum"));
    CHECK(f.text("throne-elapsed") == "28 дней");
    CHECK(f.text("throne-remaining") == "62 дня");
    CHECK(f.text("throne-deadline").find("6 июня 1703") != std::string::npos);
    CHECK_FALSE(f.has("throne-heir"));
    for (std::uint32_t i = 4; i < 10; ++i) {
        auto extra = view.claimants.back();
        extra.character.id = ui::FamilyId(i);
        view.claimants.push_back(std::move(extra));
    }
    f.window->update(view);
    f.settle();
    CHECK(f.el("throne-list")->GetScrollHeight() > f.el("throne-list")->GetClientHeight());
    f.click(f.el("throne-realm"));
    CHECK(realm_opened == 1);
    CHECK_FALSE(f.window->visible());
}

TEST_CASE("Throne switches claimant breakdown tabs by keyboard and Escape restores the overview") {
    Fixture f("throne.rml", kIcons);
    auto view = throne();
    int closed = 0;
    f.window->set_close_handler([&] { ++closed; });
    f.window->update(view);
    f.window->show(true);
    f.settle();

    REQUIRE(f.el("throne-claimant-1")->Focus());
    f.key(Rml::Input::KI_DOWN);
    CHECK(f.ui->context()->GetFocusElement() == f.el("throne-claimant-2"));
    f.key(Rml::Input::KI_RETURN);
    CHECK(f.text("throne-detail-score") == "72 / 100");
    CHECK(f.text("throne-lines").find("+18") != std::string::npos);
    CHECK(f.text("throne-detail-notice").find(view.detail_hint) != std::string::npos);

    REQUIRE(f.el("throne-tab-groups")->Focus());
    f.key(Rml::Input::KI_RIGHT);
    CHECK(f.text("throne-lines").find("Благословение") != std::string::npos);
    f.key(Rml::Input::KI_RIGHT);
    CHECK(f.text("throne-lines").find(kAndrei.house_name) != std::string::npos);
    f.click(f.el("throne-tab-groups"));
    CHECK(f.text("throne-lines").find("Вера и законность") != std::string::npos);

    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.window->visible());
    CHECK(f.has("throne-list"));
    CHECK(closed == 0);
    f.key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(f.window->visible());
    CHECK(closed == 1);
}

TEST_CASE("Throne confirms support only against the live proposal and waits for the host outcome") {
    Fixture f("throne.rml", kIcons);
    auto view = throne();
    std::vector<ui::CrisisRequest> submitted;
    bool queue = false;
    f.window->set_action_handler([&](const ui::CrisisRequest& request) {
        submitted.push_back(request);
        return queue;
    });
    f.window->update(view);
    f.window->show(true);
    f.settle();

    f.click(f.el("throne-quick"));
    REQUIRE(f.has("throne-confirm"));
    CHECK(f.text("throne-heading") == tr("confirm_support"));
    CHECK(submitted.empty());
    f.click(f.el("throne-confirm"));
    REQUIRE(submitted.size() == 1);
    CHECK(submitted.back().action == Action::SupportClaim);
    CHECK(submitted.back().person == kAlexei.id);
    CHECK(f.text("throne-alert") == tr("queue_failed"));

    auto& support = *view.claimants[0].support;
    support.enabled = false;
    support.reason = "Претензия временно недоступна.";
    f.window->update(view);
    f.settle();
    CHECK(f.text("throne-confirm-error") == support.reason);
    f.click(f.el("throne-confirm"));
    CHECK(submitted.size() == 1);

    support.enabled = true;
    support.reason.clear();
    support.request.sequence = 4;
    f.window->update(view);
    f.settle();
    CHECK(f.text("throne-confirm-error") == tr("stale"));
    f.click(f.el("throne-confirm"));
    CHECK(submitted.size() == 1);
    f.key(Rml::Input::KI_ESCAPE);
    f.click(f.el("throne-quick"));

    queue = true;
    f.click(f.el("throne-confirm"));
    CHECK(f.text("throne-confirm-error") == tr("queued"));
    f.click(f.el("throne-close"));
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.window->visible());
    CHECK(f.has("throne-confirm"));
    f.click(f.el("throne-confirm"));
    REQUIRE(submitted.size() == 2);
    CHECK(submitted.back().sequence == 4);
    // RmlUi keeps the notice's last width when its whole overview page is hidden.
    CHECK(f.el("throne-confirm")->IsVisible(true));
    CHECK_FALSE(f.el("throne-notice")->IsVisible(true));
    f.window->update(view);
    f.window->action_finished(false);
    f.settle();
    CHECK(f.text("throne-alert") == tr("rejected"));

    f.click(f.el("throne-confirm"));
    REQUIRE(submitted.size() == 3);
    view.claimants[0].is_my_support = true;
    view.claimants[0].support_note = "Решение записано в летопись.";
    view.claimants[0].remove_support = control(Action::RemoveSupport, kAlexei.id);
    f.window->update(view);
    f.settle();
    CHECK(f.has("throne-confirm"));
    f.window->action_finished(true);
    f.settle();
    CHECK(f.el("throne-notice")->IsVisible(true));
    CHECK(f.text("throne-notice-title") == tr("support_announced"));
    CHECK(f.text("throne-notice-body").find(view.claimants[0].support_note) != std::string::npos);

    f.click(f.el("throne-quick"));
    CHECK(f.text("throne-heading") == tr("confirm_remove"));
    f.click(f.el("throne-cancel"));
    CHECK(f.has("throne-list"));
    CHECK(submitted.size() == 3);
}

TEST_CASE("Throne explains disabled claim bases and sends press and withdrawal requests after confirmation") {
    Fixture f("throne.rml", kIcons);
    auto view = throne();
    auto& denied = view.press_claims[0].options[1].control;
    denied.enabled = false;
    denied.reason = "Нет родства по браку.";
    denied.retry_on = "15 мая 1703";
    std::vector<ui::CrisisRequest> submitted;
    f.window->set_action_handler([&](const ui::CrisisRequest& request) {
        submitted.push_back(request);
        return true;
    });
    f.window->update(view);
    f.window->show(true);
    f.settle();

    f.click(f.el("throne-claims"));
    REQUIRE(f.has("throne-basis-1"));
    REQUIRE(f.el("throne-basis-0")->Focus());
    f.key(Rml::Input::KI_DOWN);
    CHECK(f.text("throne-press-reason").find(denied.reason) != std::string::npos);
    CHECK(f.text("throne-press-reason").find(denied.retry_on) != std::string::npos);
    f.click(f.el("throne-press"));
    CHECK_FALSE(f.has("throne-confirm"));
    CHECK(submitted.empty());

    f.click(f.el("throne-basis-2"));
    f.click(f.el("throne-press"));
    CHECK(f.text("throne-heading") == tr("confirm_press"));
    CHECK(f.text("throne-plan-basis") == "Право силы");
    REQUIRE(f.el("throne-confirm")->Focus());
    f.key(Rml::Input::KI_RETURN);
    REQUIRE(submitted.size() == 1);
    CHECK(submitted.back().action == Action::PressClaim);
    CHECK(submitted.back().person == kIvan.id);
    CHECK(submitted.back().kind == 3);
    view.press_claims.clear();
    f.window->update(view);
    f.window->action_finished(true);
    f.settle();
    CHECK(f.text("throne-notice-body") == tr("pressed"));

    f.click(f.el("throne-claimant-2"));
    f.click(f.el("throne-withdraw"));
    CHECK(f.text("throne-heading") == tr("confirm_withdraw"));
    f.click(f.el("throne-confirm"));
    REQUIRE(submitted.size() == 2);
    CHECK(submitted.back().action == Action::WithdrawClaim);
    CHECK(submitted.back().person == kIvan.id);
    view.claimants.erase(view.claimants.begin() + 1);
    f.window->update(view);
    f.window->action_finished(true);
    f.settle();
    CHECK(f.has("throne-list"));
    CHECK(f.text("throne-notice-body") == tr("withdrawn"));
}

TEST_CASE("Throne claim detail columns retain full width and do not overlap across tabs") {
    Fixture f("throne.rml", kIcons);
    f.window->update(throne());
    f.window->show(true);
    f.settle();
    f.click(f.el("throne-claimant-2"));
    for (const auto* tab : {"throne-tab-groups", "throne-tab-terms", "throne-tab-supporters"}) {
        f.click(f.el(tab));
        auto* container = f.el("throne-lines");
        Rml::ElementList rows;
        container->QuerySelectorAll(rows, ".throne-detail-line");
        // A data-for template stays in the DOM without rendered cells.
        std::erase_if(rows, [](const auto* row) { return !row->IsVisible(true); });
        REQUIRE_FALSE(rows.empty());
        for (auto* row : rows) {
            CHECK(row->GetOffsetWidth() >= 850.0f);
            auto* label = row->GetChild(0);
            auto* value = row->GetChild(1);
            REQUIRE(label != nullptr);
            REQUIRE(value != nullptr);
            CHECK(label->GetOffsetWidth() >= 470.0f);
            CHECK(value->GetOffsetWidth() >= 180.0f);
            CHECK(label->GetAbsoluteLeft() + label->GetOffsetWidth() <= value->GetAbsoluteLeft() + 1.0f);
            CHECK(value->GetAbsoluteLeft() + value->GetOffsetWidth() <=
                  row->GetAbsoluteLeft() + row->GetOffsetWidth() + 1.0f);
        }
    }
}
