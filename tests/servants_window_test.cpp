#include "pat/ui/servants_window.hpp"
#include "pat/ui/text.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {
using namespace pat;
const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";

struct Fixture : test::UiWindowFixture<ui::ServantsWindow> {
    ui::ServantsView staff;
    std::vector<ui::ServantCandidateView> candidates;
    std::vector<ui::HireView> hired;
    std::vector<ui::FireView> fired;
    std::int32_t market = 20441;
    std::uint8_t quoted_role = 0;
    std::uint8_t quoted_index = 0;
    std::uint32_t quoted_servant = 0;
    bool poor = false;
    bool wrong_house = false;
    bool submission_ok = true;
    int hire_attempts = 0;
    int fire_attempts = 0;
    int closed = 0;
    int court_opened = 0;

    Fixture() : UiWindowFixture("servants.rml", kIcons) {
        staff.available = true;
        staff.dynasty = 17;
        staff.dynasty_name = "Соколины";
        staff.total = 4;
        staff.filled = 2;
        staff.monthly_wage_kop = 5207;
        staff.loyalty_note = "Жалованье и отношение хозяина влияют на лояльность.";
        const char* keys[] = {"steward", "spy", "secretary", "guard"};
        const char* titles[] = {"Управляющий", "Шпион", "Секретарь", "Телохранитель"};
        for (std::uint8_t i = 0; i < 4; ++i) {
            ui::ServantRoleView role;
            role.role = static_cast<std::uint8_t>(i + 1);
            role.name_key = "servant.role." + std::string(keys[i]) + ".name";
            role.name = titles[i];
            role.effect = "Помогает хозяйству рода.";
            role.can_hire = i >= 2;
            if (i < 2) {
                ui::ServantCardView person;
                person.id = 71 + i;
                person.name = i == 0 ? "Семён Андреев" : "Филипп Осипов";
                person.age = 35;
                person.skill = 13;
                person.loyalty = i == 0 ? 20 : 80;
                person.loyalty_band =
                    i == 0 ? ui::ServantLoyaltyBand::Unreliable : ui::ServantLoyaltyBand::Reliable;
                person.wage_kop = i == 0 ? 1807 : 3400;
                person.arrears = i == 0 ? 2 : 0;
                person.loyalty_breakdown.value = i == 0 ? "+5" : "−1";
                person.loyalty_if_late.value = i == 0 ? "−4" : "−10";
                role.servant = person;
                role.state = ui::ServantRoleState::Hired;
                role.can_fire = true;
            }
            staff.roles.push_back(role);
        }
        for (std::uint8_t i = 0; i < 3; ++i) {
            ui::ServantCandidateView person;
            person.index = i == 0 ? 0 : static_cast<std::uint8_t>(i * 4);
            person.name = "Кандидат " + std::to_string(i + 1);
            person.age = 30 + i;
            person.skill = static_cast<std::uint8_t>(12 + i);
            person.loyalty = static_cast<std::uint8_t>(60 + i);
            person.wage_kop = 1807 + i * 123;
            person.fee_kop = 3609 + i * 789;
            person.can_hire = true;
            candidates.push_back(person);
        }
        window->set_close_handler([this] {
            ++closed;
            window->show(false);
        });
        window->set_court_handler([this] {
            ++court_opened;
            window->show(false);
        });
        window->set_hire_handlers(
            [this](std::uint8_t role, std::uint8_t index) {
                quoted_role = role;
                quoted_index = index;
                ui::HireView result;
                result.available = true;
                result.dynasty = wrong_house ? 99 : staff.dynasty;
                result.market_month = market;
                result.role = role;
                result.selected = index;
                result.candidates = candidates;
                result.treasury_kop = poor ? 1000 : 100037;
                result.effect = "Ускоряет работу канцелярии рода.";
                if (const auto* person = result.choice()) {
                    result.wage_kop = person->wage_kop;
                    result.fee_kop = person->fee_kop;
                    result.remaining_kop = result.treasury_kop - result.fee_kop;
                    result.can_hire = person->can_hire && !poor;
                    if (poor) {
                        result.shortage.tone = ui::TipTone::Warning;
                        result.shortage.label = "Разовая плата выше остатка казны";
                        result.shortage.lines = {"В казне только 10 рублей."};
                    }
                }
                return result;
            },
            [this](const ui::HireView& quote) {
                ++hire_attempts;
                if (!submission_ok)
                    return false;
                hired.push_back(quote);
                return true;
            });
        window->set_fire_handlers(
            [this](std::uint32_t id) {
                quoted_servant = id;
                ui::FireView result;
                for (const auto& role : staff.roles) {
                    if (!role.servant || role.servant->id != id)
                        continue;
                    result.available = true;
                    result.dynasty = staff.dynasty;
                    result.role = role.role;
                    result.servant = role.servant;
                    result.wage_now_kop = staff.monthly_wage_kop;
                    result.wage_after_kop = staff.monthly_wage_kop - role.servant->wage_kop;
                    result.consequence = "Владения останутся без управляющего";
                    result.can_fire = role.can_fire;
                }
                return result;
            },
            [this](const ui::FireView& quote) {
                ++fire_attempts;
                if (!submission_ok)
                    return false;
                fired.push_back(quote);
                return true;
            });
    }

    void open() {
        window->update(staff);
        window->show(true);
        settle();
    }
    void hiring() {
        open();
        click(el("staff-choose"));
    }
    void dismiss() {
        open();
        click(el("staff-fire"));
    }
    std::string value(const char* id) const {
        Rml::ElementList values;
        el(id)->GetElementsByClassName(values, "staff-value");
        REQUIRE(values.size() == 1);
        return values.front()->GetInnerRML();
    }
    std::string cash(std::int64_t amount) const {
        return ui::format_hundredths(test::ui_localizer(), amount, ui::HundredthsStyle::Roubles);
    }
    std::string monthly(std::int64_t amount) const {
        return test::ui_localizer().format("ui.staff.per_month", {loc::Arg("wage", cash(amount))});
    }
};

void geometry(Rml::Element* element, const test::Layer& layer) {
    REQUIRE(layer.found);
    CHECK(std::abs(element->GetAbsoluteLeft() - layer.x) <= 1.0);
    CHECK(std::abs(element->GetAbsoluteTop() - layer.y) <= 1.0);
    CHECK(std::abs(element->GetOffsetWidth() - layer.w) <= 1.0);
    CHECK(std::abs(element->GetOffsetHeight() - layer.h) <= 1.0);
}
}  // namespace

TEST_CASE("Servants roster preserves occupied and empty roles and explains unreliable staff") {
    Fixture f;
    f.open();
    geometry(f.el("staff-role-0"),
             test::find_layer("servants.pd", "Servant role / Управляющий", false, "56 / Слуги рода"));
    geometry(f.el("staff-summary"),
             test::find_layer("servants.pd", "Staff summary", false, "56 / Слуги рода"));
    CHECK(f.text("staff-role-0").find("Семён Андреев") != std::string::npos);
    CHECK(f.text("staff-role-0").find("20 / 100") != std::string::npos);
    CHECK(f.text("staff-role-0").find("Задержка") != std::string::npos);
    CHECK(f.el("staff-notice")->IsClassSet("staff-alert"));
    CHECK(f.text("staff-hint").find("+5") != std::string::npos);
    CHECK(f.text("staff-hint").find("−4") != std::string::npos);
    CHECK(f.value("staff-count") == "2 / 4");
    CHECK(f.value("staff-wage") == f.cash(5207));
    f.click(f.el("staff-role-1"));
    CHECK_FALSE(f.el("staff-notice")->IsClassSet("staff-alert"));
    CHECK(f.text("staff-hint").find("−1,") != std::string::npos);
    CHECK(f.text("staff-hint").find("−10") != std::string::npos);
    CHECK(f.text("staff-hint").find("+5") == std::string::npos);
    f.click(f.el("staff-role-2"));
    CHECK_FALSE(f.has("staff-fire"));
    CHECK(f.text("staff-role-2").find("Роль свободна") != std::string::npos);
    CHECK(f.hired.empty());
    CHECK(f.fired.empty());
    f.click(f.el("staff-back"));
    CHECK(f.court_opened == 1);
}

TEST_CASE("Servants empty household keeps all four roles and opens a manual hiring quote") {
    Fixture f;
    for (auto& role : f.staff.roles) {
        role.servant.reset();
        role.state = ui::ServantRoleState::Free;
        role.can_hire = true;
        role.can_fire = false;
    }
    f.staff.filled = 0;
    f.staff.monthly_wage_kop = 0;
    f.open();
    CHECK(f.value("staff-count") == "0 / 4");
    CHECK(f.value("staff-wage") == f.cash(0));
    CHECK(f.text("staff-summary").find("Штат пока пуст") != std::string::npos);
    CHECK(f.has("staff-role-3"));
    CHECK_FALSE(f.has("staff-fire"));
    f.click(f.el("staff-choose"));
    CHECK(f.quoted_role == 1);
    CHECK(f.hired.empty());
}

TEST_CASE("Servants hiring displays exact terms and only submits the selected offered index once") {
    Fixture f;
    f.hiring();
    CHECK(f.quoted_role == 3);
    CHECK(f.quoted_index == 0);
    geometry(
        f.el("staff-candidate-0"),
        test::find_layer("servants.pd", "Servant candidate / Семён Андреев", false, "58 / Нанять слугу"));
    CHECK(std::abs(f.el("staff-candidate-1")->GetAbsoluteTop() - 488.f) <= 1.f);
    CHECK(std::abs(f.el("staff-candidate-1")->GetOffsetHeight() - 148.f) <= 1.f);
    geometry(f.el("staff-confirm"),
             test::find_layer("servants.pd", "Button / Нанять управляющего", false, "58 / Нанять слугу"));
    REQUIRE(f.el("staff-candidate-1")->Focus());
    f.key(Rml::Input::KI_RETURN);
    CHECK(f.quoted_index == 4);
    CHECK(f.text("staff-person") == "Кандидат 2");
    CHECK(f.value("staff-upkeep") == f.monthly(1930));
    CHECK(f.value("staff-fee") == f.cash(4398));
    CHECK(f.value("staff-funds") == f.cash(100037));
    CHECK(f.value("staff-after") == f.cash(95639));
    CHECK(f.text("staff-effect").find("Ускоряет работу канцелярии рода.") != std::string::npos);
    CHECK(f.hired.empty());
    REQUIRE(f.el("staff-confirm")->Focus());
    f.key(Rml::Input::KI_RETURN);
    REQUIRE(f.hired.size() == 1);
    CHECK(f.hired.front().dynasty == 17);
    CHECK(f.hired.front().role == 3);
    CHECK(f.hired.front().market_month == 20441);
    CHECK(f.hired.front().selected == 4);
    CHECK(f.hired.front().wage_kop == 1930);
    CHECK(f.hired.front().fee_kop == 4398);
    f.click(f.el("staff-confirm"));
    f.click(f.el("staff-close"));
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.hire_attempts == 1);
    CHECK(f.closed == 0);
    CHECK(f.window->visible());
    CHECK(f.text("staff-status") == test::ui_localizer().format("ui.staff.pending"));
    f.window->action_finished(true);
    f.settle();
    CHECK(f.has("staff-role-0"));
    CHECK(f.text("staff-status") == test::ui_localizer().format("ui.staff.hired"));
}

TEST_CASE("Servants unaffordable hiring remains readable and cannot dispatch") {
    Fixture f;
    f.poor = true;
    f.hiring();
    CHECK(f.value("staff-funds") == f.cash(1000));
    CHECK(f.value("staff-after") == test::ui_localizer().format("ui.staff.insufficient"));
    CHECK(f.text("staff-status").find("В казне только 10 рублей.") != std::string::npos);
    CHECK(f.el("staff-confirm")->HasAttribute("disabled"));
    f.click(f.el("staff-confirm"));
    CHECK(f.hire_attempts == 0);
    f.click(f.el("staff-candidate-1"));
    CHECK(f.quoted_index == 4);
    CHECK(f.value("staff-fee") == f.cash(4398));
    CHECK(f.hired.empty());
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.has("staff-role-0"));
    CHECK(f.closed == 0);
}

TEST_CASE("Servants stale hiring quotes require a new review and rejected submission stays uncommitted") {
    Fixture f;
    f.hiring();
    SUBCASE("market changed during a published update") {
        ++f.market;
        f.window->update(f.staff);
        f.settle();
        CHECK(f.has("staff-role-0"));
        CHECK_FALSE(f.has("staff-confirm"));
        CHECK(f.text("staff-status") == test::ui_localizer().format("ui.staff.changed"));
        CHECK(f.hire_attempts == 0);
    }
    SUBCASE("the host rejects a quote that became stale before submission") {
        f.submission_ok = false;
        f.click(f.el("staff-confirm"));
        CHECK(f.hire_attempts == 1);
        CHECK(f.has("staff-role-0"));
        CHECK(f.text("staff-status") == test::ui_localizer().format("ui.staff.changed"));
    }
    CHECK(f.hired.empty());
    CHECK(f.fired.empty());
}

TEST_CASE("Servants dismissal is reviewed and cancellable then guarded until the receipt") {
    Fixture f;
    f.dismiss();
    CHECK(f.quoted_servant == 71);
    CHECK(f.text("staff-heading") == "Уволить управляющего?");
    CHECK(f.value("staff-before") == f.monthly(5207));
    CHECK(f.value("staff-remaining") == f.monthly(3400));
    CHECK(f.text("staff-loss").find("Владения останутся без управляющего") != std::string::npos);
    CHECK(f.fired.empty());
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.has("staff-role-0"));
    CHECK(f.closed == 0);
    f.click(f.el("staff-fire"));
    f.click(f.el("staff-confirm"));
    REQUIRE(f.fired.size() == 1);
    REQUIRE(f.fired.front().servant.has_value());
    CHECK(f.fired.front().servant->id == 71);
    CHECK(f.fired.front().role == 1);
    CHECK(f.fired.front().dynasty == 17);
    f.click(f.el("staff-confirm"));
    f.click(f.el("staff-back"));
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.fire_attempts == 1);
    CHECK(f.closed == 0);
    f.staff.roles.front().servant.reset();
    f.staff.roles.front().state = ui::ServantRoleState::Free;
    f.staff.roles.front().can_hire = true;
    f.staff.roles.front().can_fire = false;
    f.staff.filled = 1;
    f.staff.monthly_wage_kop = 3400;
    f.window->update(f.staff);
    f.window->action_finished(true);
    f.settle();
    CHECK(f.value("staff-wage") == f.cash(3400));
    CHECK_FALSE(f.has("staff-fire"));
    CHECK(f.text("staff-status") == test::ui_localizer().format("ui.staff.dismissed"));
}

TEST_CASE("Servants reopen and absent quotes never reuse an old reviewed choice") {
    Fixture f;
    f.hiring();
    f.window->show(false);
    SUBCASE("an unavailable household has no actionable records") {
        f.staff = {};
        f.open();
        CHECK(f.has("staff-unavailable"));
        CHECK_FALSE(f.has("staff-role-0"));
        // The roster is hidden as a group. Its children can retain their last layout width.
        auto* choose = f.window->document()->GetElementById("staff-choose");
        if (choose != nullptr) {
            CHECK_FALSE(choose->IsVisible(true));
            CHECK(choose->HasAttribute("disabled"));
        }
        CHECK(f.hired.empty());
        CHECK(f.fired.empty());
    }
    SUBCASE("an empty market returns to the roster") {
        f.candidates.clear();
        f.open();
        f.click(f.el("staff-choose"));
        CHECK(f.has("staff-role-0"));
        CHECK_FALSE(f.has("staff-confirm"));
        CHECK(f.text("staff-status") == test::ui_localizer().format("ui.staff.no_candidates"));
    }
    SUBCASE("a different dynasty's quote cannot become an order") {
        f.wrong_house = true;
        f.open();
        f.click(f.el("staff-choose"));
        CHECK(f.has("staff-role-0"));
        CHECK_FALSE(f.has("staff-confirm"));
    }
    SUBCASE("a stale dismissal is cancelled by loss of the selected servant") {
        f.open();
        f.click(f.el("staff-fire"));
        f.staff.roles.front().servant.reset();
        f.window->update(f.staff);
        f.settle();
        CHECK(f.has("staff-role-0"));
        CHECK_FALSE(f.has("staff-confirm"));
        CHECK(f.text("staff-status") == test::ui_localizer().format("ui.staff.changed"));
    }
    CHECK(f.hired.empty());
    CHECK(f.fired.empty());
    f.key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(f.window->visible());
    CHECK(f.closed == 1);
}
