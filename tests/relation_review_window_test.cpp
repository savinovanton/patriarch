#include "pat/ui/relation_review_window.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <limits>
#include <string>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::ui;
using Fixture = test::UiWindowFixture<RelationReviewWindow>;
const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";
constexpr auto kDocument = "relation_review.rml";

RelationReview mediation_review() {
    RelationReview view;
    view.name_a = "Александр Михайлович Голицын";
    view.name_b = "Фёдор Михайлович Голицын";
    view.head_name = "Михаил Голицын";
    view.row.name = view.name_b;
    view.row.opinion = core::Fixed32::from_int(-66);
    view.row.reverse_opinion = core::Fixed32::from_int(-49);
    view.row.effective_level = RelationLevel::Feud;
    view.row.sources.push_back({1, {}, core::Fixed32::from_int(-25), "Спор за наследство"});
    view.mediation.allowed = true;
    view.mediation.cost_kop = 9000;
    view.mediation.delta_ab = core::Fixed32::from_int(12);
    view.mediation.delta_ba = core::Fixed32::from_int(12);
    view.mediation.level_ab = RelationLevel::Rivalry;
    view.mediation.level_ba = RelationLevel::Rivalry;
    view.mediation.explanation.value = "24";
    view.mediation.explanation.terms.push_back({"Основа", "+10", {}, {}});
    view.mediation.cooldown_until.label = "30 июня 1703";
    view.treasury_kop = 124800;
    return view;
}

void check_summary_layout(Fixture& f) {
    auto* subject = f.el("relation-review-subject");
    auto* subheading = f.el("relation-review-subheading");
    auto* sheet = f.el("relation-review-sheet");
    auto* scroll = f.el("relation-review-scroll");
    auto* forecast = f.el("relation-review-forecast");
    CHECK(subject->GetAbsoluteTop() + subject->GetOffsetHeight() <= subheading->GetAbsoluteTop() + 1);
    CHECK(scroll->GetClientWidth() >= 0.80f * sheet->GetOffsetWidth());
    CHECK(forecast->GetOffsetWidth() >= 0.78f * sheet->GetOffsetWidth());
    CHECK(forecast->GetScrollWidth() <= forecast->GetClientWidth() + 1);
    if (f.has("relation-review-denials")) {
        CHECK(f.el("relation-review-denials")->GetOffsetWidth() >= 0.78f * sheet->GetOffsetWidth());
    }
}

void check_button_label(Fixture& fixture, const char* id) {
    auto* label = fixture.el(id)->QuerySelector("span");
    REQUIRE(label != nullptr);
    CHECK(label->GetOffsetWidth() > 0);
    CHECK(label->GetOffsetHeight() > 0);
}

}  // namespace

TEST_CASE("relation review: mediation requests a fresh preview and only confirms a ready allowed choice") {
    Fixture f(kDocument, kIcons);
    auto view = mediation_review();
    std::vector<RelationChoice> choices;
    int confirmations = 0;
    f.window->set_select_handler([&](RelationChoice choice) {
        choices.push_back(choice);
        view.choice = choice;
        f.window->set_snapshot(view);
    });
    f.window->set_confirm_handler([&] { ++confirmations; });
    f.window->set_snapshot(view);
    f.window->show();
    f.settle();
    check_summary_layout(f);
    check_button_label(f, "relation-review-soften");
    check_button_label(f, "relation-review-reconcile");
    check_button_label(f, "relation-review-confirm");
    CHECK_FALSE(f.has("relation-review-payment"));
    CHECK(f.text("relation-review-subject").find(view.name_a) != std::string::npos);
    CHECK(f.text("relation-review-forecast").find("+12") != std::string::npos);
    CHECK(f.text("relation-review-power") == "24");
    CHECK(f.text("relation-review-details").find(view.mediation.cooldown_until.label) != std::string::npos);

    f.click(f.el("relation-review-confirm"));
    CHECK(confirmations == 0);
    REQUIRE(f.el("relation-review-reconcile")->Focus());
    f.key(Rml::Input::KI_RETURN);
    REQUIRE(choices.size() == 1);
    CHECK(choices.back() == RelationChoice{RelationAction::Reconcile, RelationPayment::Money, 0});

    view.ready = true;
    view.mediation.allowed = false;
    view.mediation.denials.push_back({1, {}, "Сначала смягчите вражду"});
    f.window->set_snapshot(view);
    f.settle();
    CHECK(f.text("relation-review-denials").find(view.mediation.denials.front().label) != std::string::npos);
    f.click(f.el("relation-review-confirm"));
    CHECK(confirmations == 0);

    view.mediation.allowed = true;
    view.mediation.denials.clear();
    f.window->set_snapshot(view);
    f.settle();
    f.click(f.el("relation-review-confirm"));
    f.click(f.el("relation-review-confirm"));
    CHECK(confirmations == 1);
    CHECK(choices.size() == 1);
}

TEST_CASE("relation review: gift steps use current units and respect INT64_MAX and the minimum") {
    Fixture f(kDocument, kIcons);
    RelationReview view;
    view.name_a = "Иван Голицын";
    view.head_name = "Михаил Голицын";
    view.choice.action = RelationAction::Gift;
    view.min_gift = 500;
    view.gift.allowed = true;
    view.gift.delta_head = core::Fixed32::from_int(2);
    std::vector<RelationChoice> choices;
    f.window->set_select_handler([&](RelationChoice choice) {
        choices.push_back(choice);
        view.choice = choice;
        f.window->set_snapshot(view);
    });
    f.window->set_snapshot(view);
    f.window->show();
    f.settle();
    CHECK_FALSE(f.has("relation-review-payment"));
    check_button_label(f, "relation-review-increase");
    check_button_label(f, "relation-review-decrease");
    REQUIRE(f.el("relation-review-increase")->Focus());
    f.key(Rml::Input::KI_RETURN);
    REQUIRE(choices.size() == 1);
    CHECK(choices.back().amount == 500);
    f.click(f.el("relation-review-decrease"));
    CHECK(choices.size() == 1);
    f.click(f.el("relation-review-increase"));
    REQUIRE(choices.size() == 2);
    CHECK(choices.back().amount == 1000);

    constexpr auto kMaxAmount = std::numeric_limits<std::int64_t>::max();
    view.choice.amount = kMaxAmount;
    view.payment_choice = true;
    f.window->set_snapshot(view);
    f.settle();
    f.click(f.el("relation-review-increase"));
    CHECK(choices.size() == 2);
    f.click(f.el("relation-review-decrease"));
    REQUIRE(choices.size() == 3);
    CHECK(choices.back().amount == kMaxAmount - 500);

    view.choice.amount = 1000;
    view.gift.cost_kop = 1000;
    view.gift.money_shortfall = 950;
    view.treasury_available = true;
    view.treasury_kop = 50;
    view.influence_x100 = 100;
    view.alternate_gift.emplace();
    view.alternate_gift->pay = RelationPayment::Influence;
    view.alternate_gift->amount = 300;
    view.alternate_gift->cost_influence_x100 = 300;
    view.alternate_gift->influence_shortfall_x100 = 200;
    f.window->set_snapshot(view);
    f.settle();
    check_button_label(f, "relation-review-influence");
    const auto& loc = test::ui_localizer();
    CHECK(f.text("relation-review-money-cost") == loc.format("ui.fmt.rouble", {pat::loc::Arg("n", 10)}));
    CHECK(f.text("relation-review-influence-cost").find("3") != std::string::npos);
    CHECK_FALSE(f.text("relation-review-money-shortfall").empty());
    CHECK_FALSE(f.text("relation-review-influence-shortfall").empty());
    f.click(f.el("relation-review-influence"));
    REQUIRE(choices.size() == 4);
    CHECK(choices.back() == RelationChoice{RelationAction::Gift, RelationPayment::Influence, 300});
    view.gift = *view.alternate_gift;
    view.alternate_gift.reset();
    view.min_gift = 150;
    f.window->set_snapshot(view);
    f.settle();
    f.click(f.el("relation-review-increase"));
    REQUIRE(choices.size() == 5);
    CHECK(choices.back().amount == 450);
    CHECK(f.text("relation-review-amount").find("4,50") != std::string::npos);
}

TEST_CASE("relation review: long reasons scroll and a committed result keeps only the exit") {
    Fixture f(engine::PixelSize{1280, 720}, kDocument, kIcons);
    auto view = mediation_review();
    view.ready = true;
    view.mediation.allowed = false;
    for (int i = 0; i < 50; ++i)
        view.mediation.denials.push_back({1, {}, "Подробная причина запрета на посредничество"});
    int closes = 0;
    int confirms = 0;
    f.window->set_close_handler([&] { ++closes; });
    f.window->set_confirm_handler([&] { ++confirms; });
    f.window->set_snapshot(view);
    f.window->show();
    f.settle();
    check_summary_layout(f);
    auto* scroll = f.el("relation-review-scroll");
    CHECK(scroll->GetScrollHeight() > scroll->GetClientHeight());
    REQUIRE(scroll->Focus());
    const auto footer = f.el("relation-review-confirm")->GetAbsoluteTop();
    f.key(Rml::Input::KI_NEXT);
    CHECK(scroll->GetScrollTop() > 0);
    CHECK(f.el("relation-review-confirm")->GetAbsoluteTop() == footer);

    view.busy = true;
    f.window->set_snapshot(view);
    f.settle();
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.window->visible());
    CHECK(closes == 0);

    view.busy = false;
    view.committed = true;
    view.result = "Стороны согласились на посредничество";
    f.window->set_snapshot(view);
    f.settle();
    CHECK_FALSE(f.has("relation-review-confirm"));
    CHECK_FALSE(f.has("relation-review-modes"));
    CHECK(f.text("relation-review-result") == view.result);
    REQUIRE(f.el("relation-review-cancel")->Focus());
    f.key(Rml::Input::KI_RETURN);
    CHECK_FALSE(f.window->visible());
    CHECK(closes == 1);
    CHECK(confirms == 0);
}
