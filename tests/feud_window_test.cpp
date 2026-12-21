#include "pat/engine/dpi.hpp"
#include "pat/engine/renderer.hpp"
#include "pat/ui/feud_window.hpp"

#include <doctest/doctest.h>

#include <RmlUi/Core.h>

#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "test_fonts.hpp"
#include "ui_layout_fixture.hpp"
#include "ui_loc_fixture.hpp"
#include "ui_theme_fixture.hpp"

namespace {
using namespace pat::engine;
using namespace pat::ui;

constexpr const char* kLayout = "review_relations.pd";

struct FeudFixture {
    std::unique_ptr<IRenderer> renderer;
    std::unique_ptr<UiContext> ui;
    std::unique_ptr<FeudWindow> window;
    std::vector<std::pair<std::string, FeudChoice>> commands;
    FeudEventView event{"e-90", RelationLevel::Feud, "Голицыных", "Иван и Пётр", "Спор\nОбида"};

    FeudFixture() {
        RendererDesc rd;
        rd.size = {1920, 1080};
        rd.software = true;
        auto created = create_renderer(rd);
        REQUIRE(created.has_value());
        renderer = std::move(created).value();
        UiDesc ud;
        ud.size = rd.size;
        ud.ui_scale = design_ui_scale(rd.size);
        ud.font_files = pat::test::game_font_files();
        auto context = UiContext::create(*renderer, nullptr, ud);
        REQUIRE(context.has_value());
        ui = std::move(context).value();
        pat::test::install_game_theme(*ui);
        auto loaded = FeudWindow::create(*ui,
                                         std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "feud_window.rml",
                                         pat::test::ui_localizer());
        REQUIRE(loaded.has_value());
        window = std::move(loaded).value();
        window->set_choice_handler(
            [this](std::string id, FeudChoice choice) { commands.emplace_back(std::move(id), choice); });
    }

    void settle() {
        ui->update();
        ui->update();
    }
    Rml::Element* element(const char* id) {
        auto* e = window->document()->GetElementById(id);
        REQUIRE_MESSAGE(e, id);
        return e;
    }
    void check(const char* id, const char* board, const char* name, const char* origin = nullptr) {
        INFO(id);
        INFO(board);
        const auto layer = pat::test::find_layer(kLayout, name, false, board);
        REQUIRE(layer.found);
        auto* e = element(id);
        const float x = origin ? element(origin)->GetAbsoluteLeft() : 0;
        const float y = origin ? element(origin)->GetAbsoluteTop() : 0;
        CHECK(std::abs(e->GetAbsoluteLeft() - x - layer.x) <= 1);
        CHECK(std::abs(e->GetAbsoluteTop() - y - layer.y) <= 1);
        CHECK(std::abs(e->GetOffsetWidth() - layer.w) <= 1);
        CHECK(std::abs(e->GetOffsetHeight() - layer.h) <= 1);
    }
    void click(const char* id) {
        auto* e = element(id);
        const float x = e->GetAbsoluteLeft() + e->GetOffsetWidth() / 2;
        const float y = e->GetAbsoluteTop() + e->GetOffsetHeight() / 2;
        ui->handle_event(pat::engine::event::MouseMove{x, y, 0, 0});
        settle();
        ui->handle_event(pat::engine::event::MouseButton{1, true, 1, x, y});
        ui->handle_event(pat::engine::event::MouseButton{1, false, 1, x, y});
        settle();
    }
    void escape() {
        ui->context()->ProcessKeyDown(Rml::Input::KI_ESCAPE, 0);
        ui->context()->ProcessKeyUp(Rml::Input::KI_ESCAPE, 0);
        settle();
    }
};
}  // namespace

TEST_CASE_FIXTURE(FeudFixture, "feud window: event and answer geometry, command identity and retry") {
    bool feud = false;
    SUBCASE("feud") {
        feud = true;
    }
    SUBCASE("rivalry") {
        feud = false;
    }
    const char* board = feud ? "90 / Событие · Вражда" : "91 / Событие · Соперничество";
    if (!feud) {
        event.level = RelationLevel::Rivalry;
        event.id = "e-91";
    }
    REQUIRE(window->show_event(event));
    settle();
    check("story", board, "Карточка события");
    check("effect", board, "Последствие");
    check("options", board, "Вариант события");
    check("event-mark", board, "Значок отношения / Уровень");
    check("upper", board, feud ? "Ответ · Отложить разбирательство" : "Ответ · Поговорить с обоими");
    check("lower", board, feud ? "Кнопка / Потребовать сдержанности" : "Кнопка / Оставить без решения");
    CHECK(element("badge")->GetInnerRML() == (feud ? "ВРАЖДА" : "СОПЕРНИЧЕСТВО"));
    // A direct text node inside a flex button may exist in the DOM but paint no caption.
    REQUIRE(renderer->begin_frame({0, 0, 0, 1}));
    ui->render();
    const auto pixels = renderer->capture();
    renderer->end_frame();
    REQUIRE(pixels.size() == 1920u * 1080u * 4u);
    const auto primary = pat::test::find_layer(
        kLayout, feud ? "Кнопка / Потребовать сдержанности" : "Кнопка / Оставить без решения", false, board);
    REQUIRE(primary.found);
    std::size_t letters = 0;
    for (auto y = static_cast<std::size_t>(primary.y) + 6;
         y < static_cast<std::size_t>(primary.y + primary.h) - 6;
         ++y) {
        for (auto x = static_cast<std::size_t>(primary.x) + 6;
             x < static_cast<std::size_t>(primary.x + primary.w) - 6;
             ++x) {
            const auto offset = (1920 * y + x) * 4;
            if (pixels[offset] > 170 && pixels[offset + 1] > 170 && pixels[offset + 2] > 170) {
                ++letters;
            }
        }
    }
    CHECK(letters > 50);
    CHECK_FALSE(window->show_toast(RelationLevel::Cooling, "A", "B"));
    escape();
    CHECK(window->mode() == FeudWindow::Mode::Event);

    const auto first = feud ? FeudChoice::Postpone : FeudChoice::Talk;
    const auto second = feud ? FeudChoice::Restrain : FeudChoice::LeaveOpen;
    for (const auto choice : {first, second}) {
        REQUIRE(window->show_event(event));
        settle();
        commands.clear();
        const char* button = choice == first ? "upper" : "lower";
        click(button);
        REQUIRE(commands.size() == 1);
        CHECK(commands.front().first == event.id);
        CHECK(commands.front().second == choice);
        CHECK_FALSE(window->resolve("old", choice, true));
        CHECK_FALSE(window->resolve(event.id, choice == first ? second : first, true));
        REQUIRE(window->show_event(event));
        settle();
        click(button);
        CHECK(commands.size() == 1);
        REQUIRE(window->resolve(event.id, choice, false));
        settle();
        click(button);
        REQUIRE(commands.size() == 2);
        REQUIRE(window->resolve(event.id, choice, true));
        settle();
        CHECK(window->mode() == FeudWindow::Mode::Answer);
        const char* result = choice == first ? (feud ? "Разбирательство отложено" : "Спор услышан")
                                             : (feud ? "Требование услышано" : "Спор продолжается");
        CHECK(element("answer-title")->GetInnerRML() == result);
        check("dismiss", ("Ответ / " + std::string(result)).c_str(), "Закрыть", "answer");
        click("dismiss");
        CHECK(window->mode() == FeudWindow::Mode::Hidden);
    }
}

TEST_CASE_FIXTURE(FeudFixture, "feud window: passive toasts, levels, restrictions and disabled options") {
    constexpr auto unknown = static_cast<RelationLevel>(255);
    CHECK_FALSE(window->show_toast(RelationLevel::None, "Иван", "Пётр"));
    CHECK_FALSE(window->show_toast(unknown, "Иван", "Пётр"));
    CHECK(window->mode() == FeudWindow::Mode::Hidden);

    for (const auto level : {RelationLevel::Cooling, RelationLevel::Rivalry, RelationLevel::Feud}) {
        REQUIRE(window->show_toast(level, "Иван", "Пётр"));
        settle();
        const std::string board = "Тост · " + element("toast-name")->GetInnerRML();
        check("toast", board.c_str(), "Предпросмотр уведомления");
        check("indicator", board.c_str(), "Индикатор уровня");
        check("toast-mark", board.c_str(), "Значок отношения / Уровень");
        const auto text = element("toast-text")->GetInnerRML();
        CHECK(text.starts_with("Иван и Пётр"));
        if (level == RelationLevel::Cooling) {
            CHECK(text == "Иван и Пётр заметно отдалились друг от друга.");
        }
    }
    window->show_levels(event.house, {{-19, -36, -65}, "1704"});
    settle();
    const char* components = "Компоненты · Уровни отношений";
    check("mark-0", components, "Значок отношения / Patriarch / Отношения / Охлаждение");
    check("mark-1", components, "Значок отношения / Patriarch / Отношения / Соперничество");
    check("mark-2", components, "Значок отношения / Patriarch / Отношения / Вражда");
    check("truce", "Компоненты · Уровни отношений", "Перемирие");
    CHECK(element("sample-1")->GetInnerRML().find("36") != std::string::npos);
    window->show_levels(event.house, {});
    settle();
    CHECK(element("truce")->GetComputedValues().display() == Rml::Style::Display::None);
    window->show_restrictions(event.house);
    settle();
    const char* blocked = "Состояния · Действия недоступны из-за вражды";
    check("action-0", blocked, "Пример действия / Назначить");
    check("action-1", blocked, "Пример действия / Сватовство");
    check("action-2", blocked, "Пример действия / Приказать");
    check("inactive-0", blocked, "Недоступно / Назначить");
    check("inactive-1", blocked, "Недоступно / Сватовство");
    check("inactive-2", blocked, "Недоступно / Приказать");
    for (const char* id : {"blocked-0", "blocked-1", "blocked-2"}) {
        auto* button = element(id)->QuerySelector("button");
        REQUIRE(button);
        CHECK(button->IsClassSet("is-disabled"));
        CHECK(element(id)->GetInnerRML().find("Недоступно из-за вражды") != std::string::npos);
    }
    escape();
    CHECK(window->mode() == FeudWindow::Mode::Hidden);
    for (const auto level : {RelationLevel::None, RelationLevel::Cooling, unknown}) {
        event.level = level;
        CHECK_FALSE(window->show_event(event));
        CHECK(window->mode() == FeudWindow::Mode::Hidden);
    }
    event.level = RelationLevel::Feud;
    event.unavailable[0] = "Недоступно";
    REQUIRE(window->show_event(event));
    settle();
    click("upper");
    CHECK(commands.empty());
    click("lower");
    REQUIRE(commands.size() == 1);
    window->close();
    CHECK_FALSE(window->resolve(event.id, FeudChoice::Restrain, true));
}
