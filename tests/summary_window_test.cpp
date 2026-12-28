#include "pat/ui/summary_window.hpp"

#ifdef _WIN32

#include "ui_window_fixture.hpp"

namespace {

using namespace pat;

constexpr const char* kScoreBoard = "24 / Имя останется в истории";
constexpr const char* kChronicleBoard = "25 / Имя останется в истории";
constexpr const char* kDecisionsBoard = "26 / Имя останется в истории";
constexpr const char* kDefeatBoard = "27 / Род угас";
constexpr const char* kDefeatChronicle = "73 / Род угас";
constexpr const char* kDefeatDecisions = "74 / Род угас";

ui::FinalScreenView victory() {
    ui::FinalScreenView view;
    view.outcome = ui::FinalOutcome::Victory;
    view.house = "Голицыны";
    view.start_date = "1 января 1703";
    view.end_date = "1 января 1723";
    view.years_played = "20 лет";
    view.can_continue = true;
    view.score = {"Счёт династии", "2 040", "", {{"Богатство", "520", "", {}}}};
    view.rank = 1;
    view.ranking_date = view.end_date;
    view.scored_houses = 2;
    view.graph = {{"Голицыны", 0, true, {{1703, 120}, {1706, 260}, {1723, 2040}}},
                  {"Шереметевы", 0xFF3B579C, false, {{1703, 140}, {1706, 210}, {1723, 1300}}}};
    ui::GoalCardView goal;
    goal.title = "Пережить кризис";
    goal.status_label = "Выполнена";
    view.goals.push_back(goal);
    view.heads = {{ui::FamilyId(1), "Матвей Голицын", "1 января 1703", "Первое поколение"},
                  {ui::FamilyId(2), "Андрей Голицын", "1 января 1708", "Второе поколение"}};
    view.chronicle = {{"1703", "Начало службы при дворе."}, {"1708", "Новый глава рода."}};
    view.decisions = {{1,
                       "1 января 1703",
                       "Поддержать законного наследника",
                       "Объявить о поддержке",
                       "1 января 1704",
                       {{"Честь", "310", "340", "+30"}, {"Милость", "48", "63", "+15"}}}};
    return view;
}

struct Fixture : test::UiWindowFixture<ui::SummaryWindow> {
    std::vector<ui::SummaryAction> actions;

    explicit Fixture(engine::PixelSize size = {1920, 1080})
        : UiWindowFixture(size,
                          "summary.rml",
                          std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons") {
        window->set_action_handler([this](ui::SummaryAction action) { actions.push_back(action); });
    }

    void sync() {
        ui->update();
        window->update();
        ui->update();
    }

    void show(const ui::FinalScreenView& snapshot) {
        window->set_snapshot(snapshot);
        window->show(true);
        sync();
    }

    void hit(const char* id) {
        click(el(id));
        sync();
    }

    void press(Rml::Input::KeyIdentifier key_id) {
        key(key_id);
        sync();
    }

    void board(const char* id, const char* board_name, const char* layer, double scale = 1.0) const {
        check_rect(id, test::find_layer("game_summary.pd", layer, false, board_name), "canvas", scale);
    }
};

}  // namespace

TEST_CASE("summary window: score, year and house selection follow the victory board") {
    if (!test::game_fonts_present()) {
        return;
    }
    Fixture f;
    f.show(victory());
    REQUIRE(f.window->visible());
    CHECK(f.window->document()->IsModal());
    CHECK(f.text("summary-title") == "Имя останется в истории");
    CHECK(f.text("summary-total") == "2 040");
    CHECK(f.text("summary-rank") == "1 МЕСТО СРЕДИ РОДОВ");
    CHECK(f.text("summary-breakdown").find("Богатство") != std::string::npos);
    f.board("summary-frame", kScoreBoard, "Window / Имя останется в истории");
    f.board("summary-chapter", kScoreBoard, "Art / Chapter illustration / archive");
    f.board("summary-panorama", kScoreBoard, "Art / Dynasty legacy panorama");
    f.board("summary-content", kScoreBoard, "Results content");
    f.board("summary-main", kScoreBoard, "Button / В главное меню");
    f.board("summary-sandbox", kScoreBoard, "Button / Продолжить в песочнице");

    f.hit("year-0");
    CHECK(f.text("summary-plot-detail") == "1703 · 120");
    f.press(Rml::Input::KI_RIGHT);
    CHECK(f.ui->context()->GetFocusElement() == f.el("year-1"));
    CHECK(f.text("summary-plot-detail") == "1706 · 260");
    f.hit("legend-1");
    CHECK(f.el("legend-1")->IsClassSet("highlighted"));
    CHECK(f.text("summary-plot-detail") == "1706 · 210");
    CHECK(f.actions.empty());
    f.hit("summary-sandbox");
    CHECK(f.actions == std::vector<ui::SummaryAction>{ui::SummaryAction::Sandbox});
}

TEST_CASE("summary window: chronicle and decision details support pointer and keyboard navigation") {
    if (!test::game_fonts_present()) {
        return;
    }
    Fixture f;
    f.show(victory());
    CHECK(f.ui->context()->GetFocusElement() == f.el("tab-score"));
    f.press(Rml::Input::KI_RIGHT);
    CHECK(f.el("tab-chronicle")->IsClassSet("btn-primary"));
    f.board("tab-chronicle", kChronicleBoard, "Button / Летопись");
    f.board("summary-content", kChronicleBoard, "Results content");
    f.hit("chronicle-0");
    CHECK(f.text("record-heading") == "1703");
    CHECK(f.text("record-copy").find("Начало службы при дворе.") != std::string::npos);
    f.press(Rml::Input::KI_ESCAPE);
    CHECK(f.ui->context()->GetFocusElement() == f.el("chronicle-0"));
    f.press(Rml::Input::KI_DOWN);
    CHECK(f.ui->context()->GetFocusElement() == f.el("chronicle-1"));
    f.press(Rml::Input::KI_RETURN);
    CHECK(f.text("record-heading") == "1708");
    f.hit("record-back");

    f.hit("tab-decisions");
    f.board("tab-decisions", kDecisionsBoard, "Button / Ключевые решения");
    f.hit("decision-0");
    CHECK(f.text("record-heading") == "Поддержать законного наследника");
    const auto detail = f.text("record-copy");
    CHECK(detail.find("Объявить о поддержке") != std::string::npos);
    CHECK(detail.find("Милость: 48 → 63") != std::string::npos);
    CHECK(detail.find("+15") != std::string::npos);
    CHECK(f.actions.empty());
}

TEST_CASE("summary window: defeat blocks sandbox and other endings retain their actions") {
    if (!test::game_fonts_present()) {
        return;
    }
    Fixture f({2560, 1440});
    const double scale = engine::design_ui_scale(f.pixel_size);
    auto snapshot = victory();
    snapshot.outcome = ui::FinalOutcome::Defeat;
    snapshot.can_continue = false;
    f.show(snapshot);
    CHECK(f.text("summary-title") == "Род угас");
    CHECK(f.text("summary-unavailable") == "Нет живого рода для продолжения.");
    CHECK(f.el("summary-sandbox")->IsClassSet("is-disabled"));
    f.board("summary-frame", kDefeatBoard, "Window / Род угас", scale);
    f.board("summary-chapter", kDefeatBoard, "Art / Chapter illustration / defeat", scale);
    f.hit("summary-sandbox");
    CHECK(f.actions.empty());
    f.hit("tab-chronicle");
    f.board("summary-content", kDefeatChronicle, "Results content", scale);
    f.hit("tab-decisions");
    f.board("summary-content", kDefeatDecisions, "Results content", scale);
    f.hit("summary-new");
    REQUIRE(f.actions.size() == 1);
    CHECK(f.actions.back() == ui::SummaryAction::NewGame);

    snapshot.outcome = ui::FinalOutcome::TimeLimit;
    snapshot.can_continue = true;
    f.show(snapshot);
    CHECK(f.text("summary-title") == "Время партии истекло");
    CHECK_FALSE(f.el("summary-sandbox")->IsClassSet("is-disabled"));
    snapshot.outcome = ui::FinalOutcome::Sandbox;
    f.show(snapshot);
    CHECK(f.text("summary-title") == "Итоги свободной игры");
    f.hit("summary-main");
    REQUIRE(f.actions.size() == 2);
    CHECK(f.actions.back() == ui::SummaryAction::MainMenu);
    f.window->show(false);
    CHECK_FALSE(f.window->visible());
}

#endif
