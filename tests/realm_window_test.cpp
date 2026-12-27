#include "pat/game/crisis_view.hpp"
#include "pat/ui/realm_window.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "../src/content/campaign_rules.hpp"
#include "ui_window_fixture.hpp"

namespace {

using namespace pat;
using Fixture = test::UiWindowFixture<ui::RealmWindow>;

const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";

ui::RealmStateView realm() {
    ui::RealmStateView view;
    view.available = true;
    view.stability_x100 = 3900;
    view.base_x100 = 5000;
    view.legacy_x100 = -300;
    view.clamp_x100 = 100;
    view.delta_month_x100 = -300;
    view.band = 2;
    view.band_name = "Кризис";
    view.band_hint = "Проверьте согласие при дворе.";
    view.phase = 2;
    view.max_phase = 3;
    view.phase_name = "Заговоры";
    view.phase_hint = "Против государя составляются заговоры.";
    view.days_in_phase = 18;
    view.next_recalc = "1 февраля 1708";
    view.can_open_throne = true;
    view.can_open_plots = true;
    view.components = {{{"Фискальное давление", "Повышенные налоги", -800, 200, -1000, -5000, {}},
                        {"Военная усталость", "Потери", -300, 150, -300, {}, {}},
                        {"Рекрутская тяжесть", "Наборы", -300, 150, -300, {}, {}},
                        {"Настроения сословий", "Лояльность", 400, 100, 400, {}, {}},
                        {"Сплочённость двора", "Заговор", -1300, 100, -1300, {}, {}},
                        {"Церковный конфликт", "Разногласия", 200, 100, 200, {}, {}},
                        {"Ясность престолонаследия", "Наследник объявлен", 700, 100, 700, {}, {}},
                        {"Авторитет императора", "Служба", 500, 100, 500, {}, {}}}};
    view.components[0].input.note = "Расчёт до учёта инерции.";
    view.components[0].input.terms = {{"Налоговая тяжесть", "-50", {}, {{"Средний налог", "2,4", {}, {}}}}};
    view.conditions = {{{"Стабильность ниже порога", false, "39 ≥ 35"},
                        {"Государь тяжело болен", false, "Нет"},
                        {"Престол вакантен", false, "Нет"},
                        {"Государь в отъезде", false, "Нет"},
                        {"Раскол при дворе", true, "20 ≤ 25"}}};
    view.emperor = {ui::FamilyId(0), ui::CrisisHouseId(0), "Пётр I", "Дом Романовых"};
    view.authority_x100 = 6000;
    view.health = "Государь здоров";
    view.protected_now = true;
    view.protected_until = "12 декабря 1708";

    auto& reform = view.agenda[0];
    reform.name = "Реформы";
    reform.description = "Изменения государственного устройства.";
    reform.assigned = true;
    reform.level = 2;
    reform.months = 3;
    reform.upkeep_kop = 15000;
    reform.factors.note = "Текущая оценка без случайных обстоятельств.";
    reform.factors.terms = {{"Воля государя", "+15", {}, {}}};
    reform.upkeep.terms = {{"Расходы на приказ", "150 ₽", {}, {}}};
    auto& purges = view.agenda[1];
    purges.name = "Розыск";
    purges.factors.terms = {{"Необходимость розыска", {}, "Подозрения государя и известные заговоры", {}}};
    view.agenda[2].name = "Военная кампания";
    view.warnings = {{"Государь нездоров", false}, {"Раскол при дворе", true}};
    auto& suspicion = view.my_suspicion.emplace();
    suspicion.value_x100 = 4700;
    suspicion.band_name = "Под подозрением";
    suspicion.monthly_delta_x100 = 500;
    suspicion.monthly.terms = {{"Активная претензия рода", "+5", {}, {}}};
    return view;
}

test::Layer relative_layer(const char* name, const char* board) {
    const auto frame = test::find_layer("empire_state.pd", "Window / Состояние империи", false, board);
    REQUIRE(frame.found);
    auto layer = test::find_layer("empire_state.pd", name, false, board);
    layer.x -= frame.x;
    layer.y -= frame.y;
    return layer;
}

}  // namespace

TEST_CASE(
    "Realm renders the Penpot stability overview and opens genuine component calculations by keyboard") {
    Fixture f("realm.rml", kIcons);
    const auto view = realm();
    f.window->update(view);
    f.window->show(true);
    f.settle();

    const char* board = "28 / Состояние империи";
    const auto frame = test::find_layer("empire_state.pd", "Window / Состояние империи", false, board);
    REQUIRE(frame.found);
    auto* sheet = f.el("realm-sheet");
    CHECK(std::abs(sheet->GetAbsoluteLeft() - frame.x) <= 1.0);
    CHECK(std::abs(sheet->GetAbsoluteTop() - frame.y) <= 1.0);
    CHECK(std::abs(sheet->GetOffsetWidth() - frame.w) <= 1.0);
    CHECK(std::abs(sheet->GetOffsetHeight() - frame.h) <= 1.0);
    f.check_rect("realm-stability", relative_layer("Stability summary", board), "realm-sheet");
    f.check_rect("realm-component-0",
                 relative_layer("Stability component / Фискальное давление", board),
                 "realm-sheet");
    f.check_rect("realm-component-7",
                 relative_layer("Stability component / Авторитет императора", board),
                 "realm-sheet");
    CHECK(f.text("realm-stability-score") == "39");
    CHECK(f.text("realm-delta") == "−3 за последний месяц");
    CHECK(f.text("realm-math").find("Основа 50") != std::string::npos);
    CHECK(f.text("realm-math").find("наследие −3") != std::string::npos);
    CHECK(f.text("realm-math").find("поправка границ +1") != std::string::npos);
    CHECK_FALSE(f.has("realm-throne"));
    CHECK_FALSE(f.has("realm-plots"));

    REQUIRE(f.el("realm-component-1")->Focus());
    f.key(Rml::Input::KI_UP);
    CHECK(f.ui->context()->GetFocusElement() == f.el("realm-component-0"));
    f.key(Rml::Input::KI_RETURN);
    CHECK(f.text("realm-heading") == view.components[0].label);
    CHECK(f.text("realm-component-actual") == "−8");
    CHECK(f.text("realm-factors").find("Средний налог") != std::string::npos);
    CHECK(f.text("realm-component-math").find("наследие −3") != std::string::npos);
    CHECK(f.text("realm-component-metrics").find("20 %") != std::string::npos);
    CHECK(f.text("realm-component-metrics").find("−50") != std::string::npos);
    CHECK(f.text("realm-component-metrics").find("−10") != std::string::npos);

    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.window->visible());
    CHECK(f.has("realm-components"));
    f.key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(f.window->visible());
}

TEST_CASE("Realm shows all window conditions and routes only a current ready plot") {
    Fixture f("realm.rml", kIcons);
    auto view = realm();
    std::uint32_t chosen = 0;
    int throne = 0;
    f.window->set_throne_handler([&] { ++throne; });
    f.window->set_coup_handler([&](std::uint32_t plot) { chosen = plot; });
    f.window->update(view);
    f.window->show(true);
    f.settle();

    CHECK_FALSE(f.has("realm-coup"));
    f.click(f.el("realm-phase"));
    CHECK(f.text("realm-current-phase") == "2 · Заговоры");
    for (const auto& condition : view.conditions) {
        CHECK(f.text("realm-conditions").find(condition.label) != std::string::npos);
    }
    CHECK(f.text("realm-emperor-name") == view.emperor.name);
    CHECK(f.text("realm-emperor").find(view.protected_until) != std::string::npos);
    CHECK_FALSE(f.has("realm-coup"));

    view.window_open = true;
    view.ready_coup = 42;
    view.emperor = {};
    view.protected_now = false;
    f.window->update(view);
    f.settle();
    CHECK(f.text("realm-emperor-name") == "Престол вакантен");
    CHECK(f.has("realm-coup"));
    f.window->set_coup_handler({});
    f.settle();
    CHECK_FALSE(f.has("realm-coup"));
    f.window->set_coup_handler([&](std::uint32_t plot) { chosen = plot; });
    f.settle();
    f.click(f.el("realm-coup"));
    CHECK(chosen == 42);
    CHECK_FALSE(f.window->visible());

    f.window->show(true);
    view.ready_coup = 0;
    f.window->update(view);
    f.settle();
    CHECK_FALSE(f.has("realm-coup"));
    f.click(f.el("realm-throne"));
    CHECK(throne == 1);
    CHECK_FALSE(f.window->visible());
}

TEST_CASE("Realm reviews monthly agenda factors, warnings and only the player's suspicion") {
    Fixture f("realm.rml", kIcons);
    auto view = realm();
    int closed = 0;
    f.window->set_close_handler([&] { ++closed; });
    f.window->update(view);
    f.window->show(true);
    f.settle();

    f.click(f.el("realm-agenda"));
    CHECK(f.text("realm-project-name") == view.agenda[0].name);
    CHECK(f.text("realm-project-metrics").find("3 месяца") != std::string::npos);
    CHECK(f.text("realm-project-factors").find("Воля государя") != std::string::npos);
    CHECK(f.text("realm-project-terms").find("Расходы на приказ") != std::string::npos);
    REQUIRE(f.el("realm-project-0")->Focus());
    f.key(Rml::Input::KI_DOWN);
    f.key(Rml::Input::KI_RETURN);
    CHECK(f.text("realm-project-name") == view.agenda[1].name);
    CHECK_FALSE(f.has("realm-project-metrics"));
    CHECK(f.text("realm-project-factors").find("Подозрения государя и известные заговоры") !=
          std::string::npos);
    f.click(f.el("realm-back"));

    f.click(f.el("realm-warnings"));
    CHECK(f.text("realm-warning-list").find(view.warnings[1].text) != std::string::npos);
    CHECK(f.text("realm-own-suspicion").find("47 · Под подозрением") != std::string::npos);
    CHECK(f.text("realm-own-suspicion").find("Активная претензия рода") != std::string::npos);
    view.my_suspicion.reset();
    f.window->update(view);
    f.settle();
    CHECK_FALSE(f.has("realm-own-suspicion"));
    f.click(f.el("realm-close"));
    CHECK_FALSE(f.window->visible());
    CHECK(closed == 1);
}

TEST_CASE("Realm detail metrics and explanation columns retain full width without overlap") {
    Fixture f("realm.rml", kIcons);
    auto view = realm();
    f.window->update(view);
    f.window->show(true);
    f.settle();
    view.agenda[2].assigned = true;
    view.agenda[2].level = 0;
    f.window->update(view);
    f.settle();
    const auto columns = [&](const char* id) {
        auto* container = f.el(id);
        Rml::ElementList rows;
        container->QuerySelectorAll(rows, ".realm-metric, .realm-explanation");
        // A data-for template stays in the DOM without rendered cells.
        std::erase_if(rows, [](const auto* row) { return !row->IsVisible(true); });
        REQUIRE_FALSE(rows.empty());
        for (auto* row : rows) {
            REQUIRE(row->GetOffsetWidth() >= 450.0f);
            auto* label = row->GetChild(0);
            auto* value = row->GetChild(1);
            REQUIRE(label != nullptr);
            REQUIRE(value != nullptr);
            CHECK(label->GetOffsetWidth() >= 300.0f);
            CHECK(value->GetOffsetWidth() >= 100.0f);
            CHECK(label->GetAbsoluteLeft() + label->GetOffsetWidth() <= value->GetAbsoluteLeft() + 1.0f);
            CHECK(value->GetAbsoluteLeft() + value->GetOffsetWidth() <=
                  row->GetAbsoluteLeft() + row->GetOffsetWidth() + 1.0f);
        }
    };
    f.click(f.el("realm-component-0"));
    columns("realm-component-metrics");
    columns("realm-factors");
    f.click(f.el("realm-back"));
    f.click(f.el("realm-phase"));
    columns("realm-phase-metrics");
    columns("realm-conditions");
    f.click(f.el("realm-back"));
    f.click(f.el("realm-agenda"));
    columns("realm-project-terms");
    CHECK(f.text("realm-project-metrics").find("Текущий уровень") != std::string::npos);
    CHECK(f.text("realm-project-metrics").find("На этом уровне") != std::string::npos);
    CHECK(f.text("realm-project-metrics").find("3 месяца") != std::string::npos);
    CHECK(f.text("realm-project-metrics").find("Осталось") == std::string::npos);
    CHECK(f.text("realm-project-0").find("Действует") != std::string::npos);
    CHECK(f.text("realm-project-1").find("Не действует") != std::string::npos);
    CHECK(f.text("realm-project-2").find("Не действует") != std::string::npos);
    f.click(f.el("realm-project-1"));
    columns("realm-project-factors");
    CHECK_FALSE(f.has("realm-project-metrics"));
    f.click(f.el("realm-back"));
    f.click(f.el("realm-warnings"));
    columns("realm-own-suspicion");
}

TEST_CASE("Realm agenda opens at full width from the starting M1 state before the first score") {
    Fixture f(engine::PixelSize{1920, 1080}, "realm.rml", kIcons);
    f.window->set_throne_handler([] {});
    f.window->set_plots_handler([] {});
    f.window->set_coup_handler([](std::uint32_t) {});
    const auto prepared =
        content::prepare_campaign(std::filesystem::path(PATRIARCH_DATA_DIR), 7, std::nullopt, nullptr);
    REQUIRE(prepared.has_value());
    const auto& opening = prepared.value();
    REQUIRE(opening.definition != nullptr);
    const auto& session = opening.session;
    REQUIRE(session.campaign != nullptr);
    const auto& registry = *opening.definition->registry;
    const auto* row = registry.find("dynasty", "sheremetev");
    REQUIRE(row != nullptr);
    const auto& ids = opening.world.dynasties().name;
    const auto selected = std::ranges::find(ids, row->id);
    REQUIRE(selected != ids.end());
    const sim::DynastyId viewer(static_cast<sim::DynastyId::value_type>(selected - ids.begin()));
    sim::CommandContent rules;
    rules.crisis = session.campaign->crisis.get();
    rules.court = session.court_rules.get();
    rules.economy = session.economy_rules.get();
    rules.succession = &session.succession;
    pat::game::CrisisContext context{test::ui_localizer(), opening.world, viewer, rules};
    context.portfolios = session.campaign_portfolios();
    context.names.campaign = opening.definition.get();
    context.names.names = &registry.ids();
    context.capital = "Москва";
    const auto view = pat::game::build_realm_state_view(context);
    REQUIRE(view.available);
    f.window->update(view);
    f.window->show(true);
    f.settle();
    REQUIRE(f.text("realm-stability-score") == "58");
    f.click(f.el("realm-agenda"));
    REQUIRE(f.text("realm-project-name") == view.agenda[0].name);
    CHECK(f.text("realm-project-metrics").find("Меньше месяца") != std::string::npos);
    auto* metrics = f.el("realm-project-metrics");
    REQUIRE(metrics->GetOffsetWidth() >= 990.0f);
    Rml::ElementList rows;
    metrics->QuerySelectorAll(rows, ".realm-metric");
    std::erase_if(rows, [](const auto* row) { return !row->IsVisible(true); });
    REQUIRE(rows.size() == 3);
    for (auto* metric : rows) {
        auto* label = metric->GetChild(0);
        auto* amount = metric->GetChild(1);
        REQUIRE(label);
        REQUIRE(amount);
        CHECK(label->GetOffsetWidth() >= 600.0f);
        CHECK(amount->GetOffsetWidth() >= 300.0f);
        CHECK(label->GetAbsoluteLeft() + label->GetOffsetWidth() <= amount->GetAbsoluteLeft() + 1.0f);
        CHECK(amount->GetAbsoluteLeft() + amount->GetOffsetWidth() <=
              metrics->GetAbsoluteLeft() + metrics->GetOffsetWidth() + 1.0f);
    }
}
