#include "pat/ui/council_review_window.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::ui;

using Fixture = test::UiWindowFixture<CouncilReviewWindow>;
const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";
constexpr auto kDocument = "council_review.rml";
constexpr auto kSheet = "council-review-sheet";
constexpr FamilyId kFirst(7);
constexpr FamilyId kSecond(9);

CouncilReview review() {
    CouncilReview state;
    state.laws = {{SuccessionLaw::Majorat, "Majorat", "Eldest child"},
                  {SuccessionLaw::Partition, "Partition", "Split the estate"},
                  {SuccessionLaw::Appointment, "Appointment", "Choose an heir"}};
    state.members = {{kFirst, "First family member", "Senior branch"},
                     {kSecond, "Second family member", "Junior branch"}};
    state.subject = "Preview subject";
    state.money = "Treasury delta";
    state.honor = "Honor delta";
    state.unity = "Unity delta";
    state.reason = "Preview reason";
    state.consequence = "Preview consequence";
    return state;
}

void check_button_labels(const Fixture& f) {
    for (const auto* id : {"council-review-reform-text",
                           "council-review-appoint-text",
                           "council-review-disown-text",
                           "council-review-cancel-text"}) {
        CAPTURE(id);
        auto* label = f.el(id);
        auto* button = label->GetParentNode();
        REQUIRE(button);
        CHECK_FALSE(f.text(id).empty());
        CHECK(f.text(id).find("[[") == std::string::npos);
        CHECK(label->GetOffsetWidth() > 5);
        CHECK(label->GetOffsetHeight() > 5);
        CHECK(label->GetAbsoluteLeft() >= button->GetAbsoluteLeft() - 1);
        CHECK(label->GetAbsoluteTop() >= button->GetAbsoluteTop() - 1);
        CHECK(label->GetAbsoluteLeft() + label->GetOffsetWidth() <=
              button->GetAbsoluteLeft() + button->GetOffsetWidth() + 1);
        CHECK(label->GetAbsoluteTop() + label->GetOffsetHeight() <=
              button->GetAbsoluteTop() + button->GetOffsetHeight() + 1);
    }
}

}  // namespace

TEST_CASE("council review: board 71 geometry and scrollable choices and consequences") {
    const auto layer = [](const char* name) {
        return test::find_layer("house_council.pd", name, false, "71 / Реформа наследования");
    };
    const auto sheet = layer("Window / Реформа наследования");
    REQUIRE(sheet.found);
    const auto relative = [&](const char* name) {
        auto result = layer(name);
        result.x -= sheet.x;
        result.y -= sheet.y;
        return result;
    };

    auto state = review();
    Fixture f(engine::PixelSize{1280, 720}, kDocument, kIcons);
    f.window->set_snapshot(state);
    f.window->show();
    f.settle();
    check_button_labels(f);
    const auto scale = engine::design_ui_scale(f.pixel_size);
    f.check_rect("council-review-law-0", relative("Succession law / Майорат"), kSheet, scale);
    f.check_rect("council-review-law-1", relative("Succession law / Раздел"), kSheet, scale);
    f.check_rect("council-review-law-2", relative("Succession law / Назначение"), kSheet, scale);
    f.check_rect("council-review-preview", relative("Reform consequences"), kSheet, scale);
    f.check_rect("council-review-confirm", relative("Button / Принять новый закон"), kSheet, scale);
    CHECK(f.text("council-review-money") == state.money);
    CHECK(f.text("council-review-reason") == state.reason);
    CHECK(f.text("council-review-consequence") == state.consequence);

    state.laws.push_back({SuccessionLaw::Minorat, "Minorat", {}});
    state.laws.push_back({SuccessionLaw::FamilyCouncil, "Family council", {}});
    for (int i = 0; i < 50; ++i) {
        state.consequence += "\nA relative and the consequences of changing the law.";
    }
    f.window->set_snapshot(state);
    f.settle();
    auto* choices = f.el("council-review-choices");
    auto* effects = f.el("council-review-consequence");
    CHECK(choices->GetScrollHeight() > choices->GetClientHeight());
    CHECK(effects->GetScrollHeight() > effects->GetClientHeight());
    choices->SetScrollTop(choices->GetScrollHeight());
    effects->SetScrollTop(effects->GetScrollHeight());
    f.settle();
    CHECK(choices->GetScrollTop() > 0);
    CHECK(effects->GetScrollTop() > 0);
    f.check_rect("council-review-confirm", relative("Button / Принять новый закон"), kSheet, scale);
}

TEST_CASE("council review: choices request a preview and an explicit confirmation submits once") {
    auto state = review();
    state.members = {{kFirst, "Михаил Борисович Шереметев", "35 лет"},
                     {kSecond, "Василий Борисович Шереметев", "28 лет"}};
    state.subject = "«Майорат» сменится на «Назначение»";
    state.reason = "Род может принять этот закон.";
    state.consequence = "Назначенным наследником станет Василий Борисович Шереметев.\n"
                        "Старший сын Михаил Борисович Шереметев уступит место новому наследнику.\n"
                        "Михаил Борисович Шереметев уступит место в порядке наследования.";
    Fixture f(kDocument, kIcons);
    std::vector<CouncilChoice> selected;
    int confirmations = 0;
    int closes = 0;
    f.window->set_select_handler([&](CouncilChoice choice) {
        selected.push_back(choice);
        state.choice = choice;
        state.available =
            (choice.action == CouncilAction::Reform && choice.law == SuccessionLaw::Partition) ||
            choice.member.valid();
        f.window->set_snapshot(state);
    });
    f.window->set_confirm_handler([&] { ++confirmations; });
    f.window->set_close_handler([&] { ++closes; });
    f.window->set_snapshot(state);
    f.window->show();
    f.settle();
    check_button_labels(f);

    f.click(f.el("council-review-confirm"));
    CHECK(confirmations == 0);
    f.click(f.el("council-review-law-2"));
    REQUIRE(selected.size() == 1);
    CHECK(selected.back() == CouncilChoice{CouncilAction::Reform, SuccessionLaw::Appointment, {}});
    f.click(f.el("council-review-confirm"));
    CHECK(confirmations == 0);
    auto* second = f.el("council-review-heir-1");
    auto* preview = f.el("council-review-preview");
    auto* heirs = f.el("council-review-heirs");
    const auto bottom = second->GetAbsoluteTop() + second->GetOffsetHeight();
    CHECK(bottom <= preview->GetAbsoluteTop() + preview->GetClientHeight() + 1.0f);
    CHECK(bottom <= heirs->GetAbsoluteTop() + heirs->GetClientHeight() + 1.0f);
    f.click(second);
    REQUIRE(selected.size() == 2);
    CHECK(selected.back() == CouncilChoice{CouncilAction::Reform, SuccessionLaw::Appointment, kSecond});
    auto* effect = f.el("council-review-consequence");
    CHECK(effect->GetAbsoluteTop() >= heirs->GetAbsoluteTop() + heirs->GetClientHeight());
    CHECK(effect->GetScrollHeight() <= effect->GetClientHeight() + 1.0f);
    CHECK(heirs->GetScrollHeight() <= heirs->GetClientHeight() + 1.0f);
    CHECK(effect->GetAbsoluteTop() + effect->GetOffsetHeight() <=
          preview->GetAbsoluteTop() + preview->GetClientHeight() + 1.0f);
    CHECK(f.el("council-review-heir-1")->IsClassSet("selected"));
    CHECK(confirmations == 0);

    f.click(f.el("council-review-law-1"));
    CHECK(selected.back() == CouncilChoice{CouncilAction::Reform, SuccessionLaw::Partition, {}});
    f.click(f.el("council-review-confirm"));
    CHECK(confirmations == 1);
    f.click(f.el("council-review-confirm"));
    CHECK(confirmations == 1);

    state.pending = true;
    f.window->set_snapshot(state);
    f.settle();
    const auto previous_choices = selected.size();
    f.click(f.el("council-review-disown"));
    f.click(f.el("council-review-confirm"));
    CHECK(selected.size() == previous_choices);
    CHECK(confirmations == 1);

    state.pending = false;
    f.window->set_snapshot(state);
    f.settle();
    REQUIRE(f.el("council-review-appoint")->Focus());
    f.key(Rml::Input::KI_RETURN);
    CHECK(selected.back() == CouncilChoice{CouncilAction::Appoint, SuccessionLaw::Partition, {}});
    REQUIRE(f.el("council-review-member-0")->Focus());
    f.key(Rml::Input::KI_RETURN);
    CHECK(selected.back().member == kFirst);
    CHECK(confirmations == 1);
    f.click(f.el("council-review-confirm"));
    CHECK(confirmations == 2);
    f.window->set_snapshot(state);
    f.settle();

    f.click(f.el("council-review-disown"));
    CHECK(selected.back() == CouncilChoice{CouncilAction::Disown, SuccessionLaw::Partition, {}});
    f.click(f.el("council-review-member-1"));
    CHECK(selected.back().member == kSecond);
    CHECK(confirmations == 2);
    REQUIRE(f.el("council-review-confirm")->Focus());
    f.key(Rml::Input::KI_RETURN);
    CHECK(confirmations == 3);

    f.window->set_snapshot(state);
    f.settle();
    f.key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(f.window->visible());
    CHECK(closes == 1);
    CHECK(confirmations == 3);
}
