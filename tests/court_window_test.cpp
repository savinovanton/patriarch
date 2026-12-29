#include "pat/ui/court_window.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {
using namespace pat;
const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";

struct Fixture : test::UiWindowFixture<ui::CourtWindow> {
    ui::CourtView view;
    std::vector<ui::CourtCandidateView> people;
    std::vector<ui::CourtRequest> submitted;
    ui::CourtSelection quoted;
    bool allowed = true;
    int closed = 0;

    Fixture() : UiWindowFixture("court.rml", kIcons) {
        view.available = true;
        view.date = "20 мая 1703 г.";
        view.dynasty = "Голицыны";
        ui::OfficeRowView held;
        held.type = 1;
        held.name = "Полковник";
        held.description = "Командует полком";
        held.state = ui::CourtSeatState::Held;
        held.state_label = "Занято";
        held.seats_total = held.seats_filled = 1;
        ui::OfficeRowView open;
        open.type = 2;
        open.name = "Воевода";
        open.description = "Управляет губернией";
        open.state = ui::CourtSeatState::Vacant;
        open.state_label = "Вакансия";
        open.seats_total = 1;
        open.vacancies.push_back({.id = 17, .decide_by = "1 июня 1703 г.", .days_left = 12});
        view.offices = {held, open};
        for (std::uint32_t i = 0; i < 4; ++i) {
            ui::CourtCandidateView person;
            person.character = {ui::FamilyId(10 + i), "Кандидат " + std::to_string(i + 1), "Голицыны"};
            person.age = 33;
            person.skills = {{"Военное дело", 12, 8}};
            person.eligible = i != 0;
            if (!person.eligible)
                person.denials.push_back({.text = "Кандидат уже занимает должность"});
            people.push_back(person);
        }
        view.my_petitions.push_back({.id = 7,
                                     .office = 2,
                                     .office_name = "Воевода",
                                     .vacancy = 17,
                                     .candidate = people[1].character,
                                     .submitted = "20 мая 1703 г.",
                                     .decide_by = "1 июня 1703 г.",
                                     .days_left = 12,
                                     .can_withdraw = true,
                                     .refusal = {}});
        window->set_close_handler([this] { ++closed; });
        window->set_action_handler([this](const ui::CourtRequest& request) {
            submitted.push_back(request);
            return true;
        });
        window->set_quote_handler([this](
                                      const ui::CourtSelection& selection) -> std::optional<ui::OfficeView> {
            quoted = selection;
            const auto row = std::find_if(view.offices.begin(), view.offices.end(), [&](const auto& office) {
                return office.type == selection.office;
            });
            if (row == view.offices.end())
                return std::nullopt;
            ui::OfficeView result;
            result.row = *row;
            result.requirements = {"Возраст от 21 года", "Военное дело от 8"};
            result.can_petition = !row->vacancies.empty();
            auto& list = result.candidates;
            list.selection = selection;
            list.rows = people;
            for (auto& person : list.rows)
                person.selected = person.character.id == selection.candidate;
            list.can_submit = allowed && selection.vacancy == 17 &&
                              std::any_of(people.begin(), people.end(), [&](const auto& person) {
                                  return person.eligible && person.character.id == selection.candidate;
                              });
            if (!allowed)
                list.refusal = "Вакансия уже закрыта";
            list.backing.gift_kop = selection.gift_kop;
            list.backing.gift_unit_kop = 10'000;
            list.backing.max_gift_kop = 30'000;
            list.backing.treasury_kop = 100'037;
            list.backing.party_available = true;
            list.backing.influence_balance_x100 = 6400;
            list.backing.spending = {
                200,
                3000,
                {{0, 0, 6400, 0, true, {}}, {200, 1, 6200, 0, true, {}}, {400, 2, 6000, 0, true, {}}},
                0};
            for (std::size_t i = 0; i < list.backing.spending.steps.size(); ++i)
                if (list.backing.spending.steps[i].influence_x100 == selection.influence_x100)
                    list.backing.spending.selected = i;
            list.weight = {"Полезность назначения",
                           "+12",
                           "",
                           {{"Способности", "+7", "", {}},
                            {"Расположение государя", "+3", "", {}},
                            {"Честь рода", "+4", "", {}},
                            {"Баланс партий", "−2", "", {}}}};
            list.rank = 1;
            if (list.can_submit) {
                const auto chosen = std::find_if(list.rows.begin(),
                                                 list.rows.end(),
                                                 [](const auto& candidate) { return candidate.selected; });
                REQUIRE(chosen != list.rows.end());
                list.rank_among.push_back({chosen->character, 12, list.weight});
                list.rank_among.push_back({{ui::FamilyId(27), "Семён Шереметев", "Шереметевы"}, 9, {}});
            }
            return result;
        });
    }

    void open() {
        window->update(view);
        window->show(true);
        settle();
    }

    void candidates() {
        open();
        click(el("court-candidates"));
    }

    Rml::ElementDocument* dialogs() const {
        for (int i = 0; i < ui->context()->GetNumDocuments(); ++i) {
            auto* doc = ui->context()->GetDocument(i);
            if (std::filesystem::path(doc->GetSourceURL()).filename() == "court_dialogs.rml")
                return doc;
        }
        return nullptr;
    }
};

void check_rectangle(Rml::Element* element, float x, float y, float width, float height) {
    CHECK(std::abs(element->GetAbsoluteLeft() - x) <= 1.f);
    CHECK(std::abs(element->GetAbsoluteTop() - y) <= 1.f);
    CHECK(std::abs(element->GetOffsetWidth() - width) <= 1.f);
    CHECK(std::abs(element->GetOffsetHeight() - height) <= 1.f);
}
}  // namespace

TEST_CASE("Court prefers the first vacancy and keeps browsing separate from submitting") {
    Fixture f;
    f.open();
    CHECK(f.quoted.office == 2);
    check_rectangle(f.el("court-office-0"), 154, 354, 1018, 40);
    CHECK(f.submitted.empty());
    f.click(f.el("court-candidates"));
    CHECK(f.quoted.candidate == f.people[1].character.id);
    CHECK(f.submitted.empty());
    CHECK(f.has("court-person-0"));
    check_rectangle(f.el("court-person-0"), 154, 446, 538, 382);
    CHECK(f.has("court-person-2"));
    CHECK(f.el("court-person-0")->HasAttribute("disabled"));
    CHECK_FALSE(f.el("court-person-1")->HasAttribute("disabled"));
    CHECK_FALSE(f.has("court-person-3"));
    f.click(f.el("court-person-0"));
    CHECK(f.quoted.candidate == f.people[1].character.id);
    f.click(f.el("court-next"));
    CHECK(f.has("court-person-3"));
    CHECK_FALSE(f.has("court-person-0"));
    f.click(f.el("court-previous"));
    CHECK(f.has("court-person-0"));
    f.click(f.el("court-back"));
    CHECK(f.has("court-candidates"));
    CHECK(f.submitted.empty());
    CHECK(f.closed == 0);
}

TEST_CASE("Court fits thirteen full seats above the footer and scrolls larger rosters") {
    Fixture f;
    for (std::uint8_t type = 3; type <= 13; ++type) {
        auto row = f.view.offices.front();
        row.type = type;
        f.view.offices.push_back(row);
    }
    f.open();
    auto* viewport = f.el("court-offices");
    const auto bottom = viewport->GetAbsoluteTop() + viewport->GetClientHeight();
    auto* last = f.el("court-office-12");
    CHECK(last->GetAbsoluteTop() + last->GetOffsetHeight() <= bottom + 1.f);
    auto extra = f.view.offices.front();
    extra.type = 14;
    f.view.offices.push_back(extra);
    f.window->update(f.view);
    f.settle();
    viewport = f.el("court-offices");
    CHECK(viewport->GetScrollHeight() > viewport->GetClientHeight());
}

TEST_CASE("Court reviews backing in quoted money units and waits for a receipt") {
    Fixture f;
    f.candidates();
    REQUIRE(f.el("court-review")->Focus());
    f.key(Rml::Input::KI_RETURN);
    CHECK(f.has("court-submit"));
    CHECK(f.text("court-weight-panel").find("Расположение государя") != std::string::npos);
    CHECK(f.text("court-ranking").find("Семён Шереметев") != std::string::npos);
    CHECK(f.submitted.empty());
    f.click(f.el("court-plus"));
    CHECK(f.quoted.gift_kop == 10'000);
    f.click(f.el("court-plus"));
    CHECK(f.quoted.gift_kop == 20'000);
    f.click(f.el("court-minus"));
    CHECK(f.quoted.gift_kop == 10'000);
    f.click(f.el("court-party"));
    CHECK(f.quoted.party);
    f.click(f.el("court-submit"));
    REQUIRE(f.submitted.size() == 1);
    CHECK(f.submitted[0].action == ui::CourtAction::Petition);
    CHECK(f.submitted[0].selection.vacancy == 17);
    CHECK(f.submitted[0].selection.candidate == f.people[1].character.id);
    CHECK(f.submitted[0].selection.gift_kop == 10'000);
    CHECK(f.submitted[0].selection.party);
    f.click(f.el("court-submit"));
    f.click(f.el("court-close"));
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.submitted.size() == 1);
    CHECK(f.closed == 0);
    f.window->action_finished(false);
    f.settle();
    f.click(f.el("court-submit"));
    CHECK(f.submitted.size() == 2);
}

TEST_CASE("Court influence backing updates the draft through the existing petition dialog") {
    Fixture f;
    f.candidates();
    f.click(f.el("court-review"));
    f.click(f.el("court-push"));
    auto* dialog = f.dialogs();
    REQUIRE(dialog);
    REQUIRE(dialog->IsVisible());
    auto* two_points = dialog->GetElementById("court-step-1");
    REQUIRE(two_points);
    f.click(two_points);
    CHECK(f.quoted.influence_x100 == 200);
    CHECK(f.submitted.empty());
    if (dialog->IsVisible())
        f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.window->visible());
    CHECK(f.closed == 0);
    f.click(f.el("court-submit"));
    REQUIRE(f.submitted.size() == 1);
    CHECK(f.submitted[0].selection.influence_x100 == 200);
}

TEST_CASE("Court revokes a stale review and allows an empty eligible-candidate page") {
    Fixture f;
    f.candidates();
    f.click(f.el("court-review"));
    f.allowed = false;
    f.window->update(f.view);
    f.settle();
    if (f.has("court-submit"))
        f.click(f.el("court-submit"));
    CHECK(f.submitted.empty());
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.window->visible());
    CHECK(f.closed == 0);
    f.window->show(false);
    f.people.clear();
    f.window->update(f.view);
    f.window->show(true);
    f.settle();
    f.click(f.el("court-candidates"));
    CHECK_FALSE(f.has("court-person-0"));
    if (f.has("court-review"))
        f.click(f.el("court-review"));
    if (f.has("court-submit"))
        f.click(f.el("court-submit"));
    CHECK(f.submitted.empty());
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.window->visible());
    CHECK(f.has("court-candidates"));
}

TEST_CASE("Court history confirms a withdrawal and prevents duplicate requests") {
    Fixture f;
    f.open();
    f.click(f.el("court-history"));
    f.click(f.el("court-recall-0"));
    CHECK(f.submitted.empty());
    f.click(f.el("court-withdraw"));
    REQUIRE(f.submitted.size() == 1);
    CHECK(f.submitted[0].action == ui::CourtAction::Withdraw);
    CHECK(f.submitted[0].petition == 7);
    f.click(f.el("court-withdraw"));
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.submitted.size() == 1);
    CHECK(f.closed == 0);
    f.window->action_finished(false);
    f.settle();
    if (!f.has("court-withdraw"))
        f.click(f.el("court-recall-0"));
    f.click(f.el("court-withdraw"));
    CHECK(f.submitted.size() == 2);
}

TEST_CASE("Court outcome tooltips belong to the visible history and expire with its snapshot") {
    Fixture f;
    ui::PetitionOutcomeView outcome;
    outcome.sequence = 4;
    outcome.petition = 7;
    outcome.office_name = "Воевода";
    outcome.decided = "20 мая 1703 г.";
    outcome.result = "Назначен другой кандидат";
    outcome.mine.candidate = f.people[1].character;
    outcome.mine.points = 24;
    outcome.mine.breakdown = {"Полный расчёт", "24", "", {{"Четвёртое слагаемое", "−5", "", {}}}};
    outcome.explanation = {
        "Полезность назначения",
        "24",
        "",
        {{"Поддержка", "+15", "", {}}, {"Честь", "+9", "", {}}, {"Способности", "+5", "", {}}}};
    outcome.winner = ui::CourtScoreView{
        {ui::FamilyId(27), "Соперник", "Другой род"}, 99, {"Чужой закрытый мотив", "99", "", {}}};
    f.view.last_outcomes.push_back(outcome);
    const std::string first_key = "court.outcome.4.7";
    CHECK(f.window->tooltip(first_key) == nullptr);
    f.open();
    CHECK(f.window->tooltip(first_key) == nullptr);
    f.click(f.el("court-history"));
    const auto* tooltip = f.window->tooltip(first_key);
    REQUIRE(tooltip != nullptr);
    CHECK(*tooltip == outcome.explanation);
    auto* entry = f.el("court-outcomes")->QuerySelector(".court-entry");
    REQUIRE(entry != nullptr);
    CHECK(entry->GetAttribute<Rml::String>("data-tip", "") == first_key);
    CHECK(f.window->tooltip("court.outcome.4.8") == nullptr);
    CHECK(f.window->tooltip("court.outcome.4.7/0") == nullptr);
    CHECK(f.window->tooltip("court.unknown.4.7") == nullptr);

    f.click(f.el("court-to-offices"));
    CHECK(f.window->tooltip(first_key) == nullptr);
    f.click(f.el("court-history"));
    REQUIRE(f.window->tooltip(first_key) != nullptr);
    f.view.last_outcomes.front().sequence = 5;
    f.window->update(f.view);
    f.settle();
    CHECK(f.window->tooltip(first_key) == nullptr);
    REQUIRE(f.window->tooltip("court.outcome.5.7") != nullptr);
    f.view.last_outcomes.clear();
    f.window->update(f.view);
    CHECK(f.window->tooltip("court.outcome.5.7") == nullptr);
    f.settle();
    f.view.last_outcomes.push_back(outcome);
    f.window->update(f.view);
    f.settle();
    REQUIRE(f.window->tooltip(first_key) != nullptr);
    f.window->show(false);
    CHECK(f.window->tooltip(first_key) == nullptr);
    f.window->show(true);
    f.settle();
    CHECK(f.window->tooltip(first_key) == nullptr);
    f.click(f.el("court-history"));
    REQUIRE(f.window->tooltip(first_key) != nullptr);
    f.view.available = false;
    f.window->update(f.view);
    CHECK(f.window->tooltip(first_key) == nullptr);
}
