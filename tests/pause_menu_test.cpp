#include "pat/ui/pause_menu.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

TEST_CASE("pause menu: a manual name has 1 to 64 UTF-8 code points and no control characters") {
    using pat::ui::valid_save_name;
    CHECK_FALSE(valid_save_name(""));
    CHECK_FALSE(valid_save_name(" "));
    CHECK_FALSE(valid_save_name(" Новая"));
    CHECK_FALSE(valid_save_name("Новая\u00a0"));
    CHECK_FALSE(valid_save_name("\u2003Новая"));
    CHECK_FALSE(valid_save_name("а\nб"));
    CHECK_FALSE(valid_save_name("а\x7f"));
    CHECK_FALSE(valid_save_name("\xc2\x80"));
    CHECK_FALSE(valid_save_name("\xe1\x80"));
    CHECK_FALSE(valid_save_name(std::string("a\0b", 3)));
    CHECK(valid_save_name("Перед заговором 1708"));
    std::string limit;
    for (int i = 0; i < 64; ++i) {
        limit += "Я";
    }
    CHECK(valid_save_name(limit));
    CHECK_FALSE(valid_save_name(limit + "Я"));
}

#ifdef _WIN32

#include "ui_window_fixture.hpp"

namespace {
using pat::ui::MenuSaveKind;
using pat::ui::PauseMenu;
using pat::ui::PauseScreen;
using pat::ui::PauseSnapshot;

PauseSnapshot paused_world() {
    PauseSnapshot state;
    auto& current = state.current;
    current.house = "Голицыны";
    current.house_gen = "Голицыных";
    current.date = "1 января 1708";
    current.head = "Михаил Голицын";
    current.treasury = "1 248 ₽";
    current.name = "Голицыны — январь 1708";
    state.goal = "Пережить кризис";
    auto manual = current;
    manual.id = "negotiations";
    manual.kind = MenuSaveKind::Manual;
    manual.name = "Перед челобитной";
    manual.date = "28 декабря 1707";
    auto automatic = current;
    automatic.id = "_auto1";
    automatic.name.clear();
    auto quick = automatic;
    quick.id = "_quick";
    quick.kind = MenuSaveKind::Quick;
    state.catalog.saves = {manual, automatic, quick};
    return state;
}

struct Fixture : pat::test::UiWindowFixture<PauseMenu> {
    PauseSnapshot state = paused_world();
    std::vector<std::string> log;

    Fixture()
        : UiWindowFixture("pause_menu.rml",
                          std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons") {
        pat::ui::PauseActions actions;
        actions.resume = [this] { log.emplace_back("resume"); };
        actions.settings = [this] { log.emplace_back("settings"); };
        actions.load_save = [this](const std::string& id) { log.push_back("load:" + id); };
        actions.save = [this](const std::string& name, const std::string& id) {
            CHECK(window->saving());
            log.push_back("save:" + name + ":" + id);
        };
        actions.main_menu = [this] { log.emplace_back("main"); };
        actions.quit = [this] { log.emplace_back("quit"); };
        window->set_actions(std::move(actions));
        window->set_snapshot(state);
        window->open();
        sync();
    }

    void sync() {
        ui->update();
        window->update();
        ui->update();
    }
    void hit(const char* id) {
        click(el(id));
        sync();
    }
    void board(const char* id, const char* sheet, const char* layer) const {
        check_rect(id, pat::test::find_layer("save_menu.pd", layer, false, sheet), "pause-sheet");
    }
};
}  // namespace

TEST_CASE("pause menu: the modal opens on resume, the keyboard reaches Save and Esc returns in order") {
    if (!pat::test::game_fonts_present()) {
        return;
    }
    Fixture f;
    REQUIRE(f.window->screen() == PauseScreen::Pause);
    CHECK(f.window->document()->IsModal());
    f.board("pause-frame", "14 / Партия приостановлена", "Window / Партия приостановлена");
    CHECK(f.el("pause-title")->GetComputedValues().color() ==
          f.el("pause-sheet")->GetComputedValues().color());
    f.board("pause-art", "14 / Партия приостановлена", "Art / Pause estate panorama");
    f.board("resume", "14 / Партия приостановлена", "Button / Продолжить");
    f.board("save", "14 / Партия приостановлена", "Button / Сохранить игру");
    f.board("last-save", "14 / Партия приостановлена", "Notice / Последнее сохранение");
    CHECK(f.text("pause-house") == "Род Голицыных");
    CHECK(f.text("last-save").find("Перед челобитной · 28 декабря 1707") != std::string::npos);
    f.state.catalog.saves.front().name = "Соколин · 28 декабря 1707";
    f.window->set_snapshot(f.state);
    f.sync();
    const auto latest = f.text("last-save");
    CHECK(latest.find("Соколин · 28 декабря 1707") != std::string::npos);
    CHECK(latest.find("28 декабря 1707") == latest.rfind("28 декабря 1707"));
    CHECK(f.text("monogram") == "Г");
    f.key(Rml::Input::KI_DOWN);
    f.sync();
    CHECK(f.ui->context()->GetFocusElement() == f.el("save"));
    f.key(Rml::Input::KI_RETURN);
    f.sync();
    REQUIRE(f.window->screen() == PauseScreen::Save);
    f.board("save-preview", "15 / Сохранить игру", "Save preview");
    f.board("save-name", "15 / Сохранить игру", "Field / Имя сохранения");
    f.board("submit", "15 / Сохранить игру", "Button / Сохранить");
    f.key(Rml::Input::KI_ESCAPE);
    f.sync();
    CHECK(f.window->screen() == PauseScreen::Pause);
    CHECK(f.log.empty());
    f.key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(f.window->visible());
    REQUIRE(f.log.size() == 1);
    CHECK(f.log.front() == "resume");
}

TEST_CASE(
    "pause menu: clicking or typing a manual slot needs confirmation, protected slots are never replaced") {
    if (!pat::test::game_fonts_present()) {
        return;
    }
    Fixture f;
    f.hit("save");
    f.hit("slot-0");
    f.board("submit", "16 / Сохранить игру — выбран слот", "Button / Перезаписать…");
    CHECK(f.el("slot-0")->IsClassSet("selected"));
    f.hit("submit");
    REQUIRE(f.window->screen() == PauseScreen::Overwrite);
    f.board("confirm", "22 / Перезаписать сохранение?", "Button / Перезаписать");
    CHECK(f.text("previous-name") == f.state.catalog.saves.front().name);
    CHECK(f.log.empty());
    f.hit("overwrite-back");
    f.window->pick(-1);
    f.window->pick(1);
    f.window->pick(2);
    f.sync();
    CHECK_FALSE(f.el("slot-1")->IsClassSet("selected"));
    CHECK_FALSE(f.el("slot-2")->IsClassSet("selected"));
    f.window->set_name(f.state.catalog.saves.front().name);
    f.window->press("submit");
    CHECK(f.window->screen() == PauseScreen::Overwrite);
    f.window->set_snapshot(f.state);
    f.window->press("confirm");  // stale after a catalogue refresh
    CHECK(f.log.empty());
    CHECK(f.window->screen() == PauseScreen::Save);
    f.window->press("submit");
    f.window->press("confirm");
    f.window->press("confirm");
    REQUIRE(f.log.size() == 1);
    CHECK(f.log.front() == "save:Перед челобитной:negotiations");
}

TEST_CASE("pause menu: a save from another scenario shares Load but does not reserve a manual name") {
    if (!pat::test::game_fonts_present()) {
        return;
    }
    Fixture f;
    f.state.catalog.saves.resize(1);
    f.state.same_save_scenario = {false};
    const auto name = f.state.catalog.saves.front().name;

    SUBCASE("a new file can take the name") {
        f.window->set_snapshot(f.state);
        f.hit("save");
        CHECK(f.has("save-empty"));
        CHECK_FALSE(f.has("slot-0"));
        f.window->pick(0);
        f.window->set_name(name);
        f.window->press("submit");
        REQUIRE(f.window->saving());
        REQUIRE(f.log.size() == 1);
        CHECK(f.log.front() == "save:" + name + ":");
    }
    SUBCASE("a same-scenario row still needs exact overwrite confirmation") {
        auto current = f.state.catalog.saves.front();
        current.id = "current-scenario";
        f.state.catalog.saves.push_back(std::move(current));
        f.state.same_save_scenario.push_back(true);
        f.window->set_snapshot(f.state);
        f.hit("save");
        CHECK_FALSE(f.has("slot-0"));
        CHECK(f.has("slot-1"));
        f.window->set_name(name);
        f.window->press("submit");
        REQUIRE(f.window->screen() == PauseScreen::Overwrite);
        CHECK(f.log.empty());
        f.window->press("confirm");
        REQUIRE(f.log.size() == 1);
        CHECK(f.log.front() == "save:" + name + ":current-scenario");
    }
    SUBCASE("the other scenario remains available in Load") {
        f.window->set_snapshot(f.state);
        f.hit("load");
        REQUIRE(f.window->screen() == PauseScreen::Load);
        CHECK(f.has("load-slot-0"));
        f.window->pick(0);
        f.window->press("restore");
        REQUIRE(f.log.size() == 1);
        CHECK(f.log.front() == "load:negotiations");
    }
}

TEST_CASE("pause menu: validation, first write, error, retry and explicit return after success") {
    if (!pat::test::game_fonts_present()) {
        return;
    }
    Fixture f;
    f.state.catalog.saves.clear();
    f.window->set_snapshot(f.state);
    f.hit("save");
    CHECK(f.has("save-empty"));
    f.board("submit", "17 / Сохранить игру — первый раз", "Button / Сохранить");
    f.window->set_name("");
    f.window->press("submit");
    f.sync();
    CHECK(f.has("name-error"));
    f.board("save-name", "18 / Сохранить игру — требуется имя", "Field / Имя сохранения");
    f.window->set_name(" ");
    f.window->press("submit");
    CHECK(f.log.empty());
    f.window->set_name("Новая запись");
    f.window->press("submit");
    f.sync();
    REQUIRE(f.window->saving());
    f.board("toast", "19 / Сохранить игру — запись", "Notice / Сохраняем партию");
    f.window->press("submit");
    f.window->press("back");
    f.window->request_exit(true);
    f.window->set_name("Другая запись");
    f.window->close();
    CHECK(f.window->screen() == PauseScreen::Save);
    REQUIRE(f.log.size() == 1);
    CHECK(f.log.front() == "save:Новая запись:");
    f.window->finish_save(false, "Недостаточно места");
    f.sync();
    CHECK(f.text("toast-body") == "Недостаточно места");
    f.board("toast", "20 / Сохранить игру — ошибка записи", "Notice / Не удалось сохранить");
    f.hit("submit");
    REQUIRE(f.log.size() == 2);
    CHECK(f.log.back() == f.log.front());
    f.window->set_snapshot(paused_world());
    f.window->finish_save(true);
    f.sync();
    CHECK(f.window->saved());
    f.board("toast", "21 / Сохранить игру — готово", "Notice / Партия сохранена");
    f.hit("submit");
    CHECK_FALSE(f.window->visible());
    CHECK(f.log.back() == "resume");
}

TEST_CASE("pause menu: failed exit saves keep the session, explicit discard does not queue a write") {
    if (!pat::test::game_fonts_present()) {
        return;
    }
    Fixture f;
    f.hit("main_menu");
    f.board("save_exit", "23 / Перед выходом", "Button / Сохранить и в меню");
    f.hit("save_exit");
    REQUIRE(f.window->saving());
    f.board("toast", "78 / Сохранение перед выходом", "Notice / Сохраняем партию");
    f.window->finish_save(false);
    CHECK(f.window->screen() == PauseScreen::Save);
    REQUIRE(f.log.size() == 1);
    f.window->press("submit");
    f.window->finish_save(true);
    f.window->finish_save(true);
    REQUIRE(f.log.size() == 3);
    CHECK(f.log.back() == "main");
    CHECK_FALSE(f.window->visible());
    f.window->request_exit(true);
    CHECK(f.window->screen() == PauseScreen::Exit);
    f.window->press("discard");
    REQUIRE(f.log.size() == 4);
    CHECK(f.log.back() == "quit");
}

TEST_CASE("pause menu: Load selects a compatible id and can show a failure without resuming") {
    if (!pat::test::game_fonts_present()) {
        return;
    }
    Fixture f;
    f.state.catalog.saves.front().compatible = false;
    f.state.catalog.saves.front().corrupt = true;
    f.window->set_snapshot(f.state);
    f.hit("load");
    REQUIRE(f.window->screen() == PauseScreen::Load);
    f.board("load-preview", "72 / Загрузить игру", "Load preview");
    f.board("restore", "72 / Загрузить игру", "Button / Загрузить выбранное");
    CHECK(f.el("load-slot-1")->IsClassSet("selected"));
    f.window->pick(0);
    f.hit("restore");
    REQUIRE(f.log.size() == 1);
    CHECK(f.log.front() == "load:_auto1");
    CHECK_FALSE(f.window->visible());
    f.state.catalog.saves.resize(1);
    f.window->set_snapshot(f.state);
    f.window->open_load("Нет доступа к файлу");
    f.sync();
    CHECK(f.text("toast-body") == "Нет доступа к файлу");
    f.window->press("restore");
    CHECK(f.log.size() == 1);
    f.window->press("back");
    f.window->press("settings");
    CHECK_FALSE(f.window->visible());
    CHECK(f.log.back() == "settings");
}

#endif  // _WIN32
