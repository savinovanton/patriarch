#include "pat/ui/action_feedback.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {

using pat::engine::PixelSize;
using pat::test::find_layer;
using pat::test::Layer;
using pat::ui::ActionFeedback;
using pat::ui::ActionRequest;
using pat::ui::ActionReview;
using Mode = ActionFeedback::Mode;
using ActionFixture = pat::test::UiWindowFixture<ActionFeedback>;

const auto action_icons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";

ActionReview dispatch_review() {
    ActionReview review;
    review.revision = 42;
    review.action_id = "dispatch";
    review.heading = "Send an envoy";
    review.confirm_label = "Send envoy";
    review.back_label = "Back to selection";
    review.cost.value = "120";
    review.cost.terms = {{"Gifts and letter", "80", {}, {}}, {"Envoy travel", "40", {}, {}}};
    review.treasury = "1 248";
    review.remaining = "1 128";
    return review;
}

Layer relative_to_panel(Layer layer, const Layer& panel) {
    layer.x -= panel.x;
    layer.y -= panel.y;
    return layer;
}

}  // namespace

TEST_CASE("action feedback: review and receipt geometry follows the Penpot boards") {
    constexpr const char* review_board = "board_05_marriage_terms.pd";
    constexpr const char* receipt_board = "board_06_map_envoy_sent.pd";
    constexpr const char* review_id = "action-review";
    constexpr const char* receipt_id = "action-receipt";
    const auto review_panel = find_layer(review_board, "Marriage negotiations / confirmation");
    const auto cost_panel = find_layer(review_board, "Treasury before and after");
    const auto back = find_layer(review_board, "Button / Вернуться к выбору");
    const auto confirm = find_layer(review_board, "Button / Отправить посредника · 120 ₽");
    const auto receipt_panel = find_layer(receipt_board, "Dispatch result / persistent feedback");
    const auto continue_button = find_layer(receipt_board, "Continue after feedback");

    for (const PixelSize size : {PixelSize{1920, 1080}, PixelSize{1280, 720}, PixelSize{2560, 1440}}) {
        CAPTURE(size.w);
        CAPTURE(size.h);
        std::optional<ActionRequest> submitted;
        ActionFixture f(size, "action_feedback.rml", action_icons);
        f.window->set_handler([&submitted](ActionRequest request) { submitted = std::move(request); });

        REQUIRE(f.window->show(dispatch_review()));
        f.settle();

        const double scale = pat::engine::design_ui_scale(size);
        const double center_x = (size.w - pat::engine::kDesignWidth * scale) / 2.0;
        const double center_y = (size.h - pat::engine::kDesignHeight * scale) / 2.0;
        const auto check_panel = [&](const char* id, const Layer& panel, double offset_y) {
            CAPTURE(id);
            REQUIRE(panel.found);
            auto* element = f.el(id);
            REQUIRE(element->IsVisible(true));
            CHECK(std::abs(element->GetAbsoluteLeft() - (center_x + panel.x * scale)) <= 1.0);
            CHECK(std::abs(element->GetAbsoluteTop() - (offset_y + panel.y * scale)) <= 1.0);
            CHECK(std::abs(element->GetOffsetWidth() - panel.w * scale) <= 1.0);
            CHECK(std::abs(element->GetOffsetHeight() - panel.h * scale) <= 1.0);
        };

        check_panel(review_id, review_panel, center_y);
        f.check_rect("action-cost-panel", relative_to_panel(cost_panel, review_panel), review_id, scale);
        f.check_rect("action-back", relative_to_panel(back, review_panel), review_id, scale);
        f.check_rect("action-confirm", relative_to_panel(confirm, review_panel), review_id, scale);

        f.click(f.el("action-confirm"));
        REQUIRE(submitted.has_value());
        REQUIRE(f.window->accept(*submitted, {"Envoy sent", "Your house", "120", "Recorded in the journal"}));
        f.settle();

        // The receipt is centered horizontally and offset from the top of the screen.
        check_panel(receipt_id, receipt_panel, 0.0);
        f.check_rect("action-continue", relative_to_panel(continue_button, receipt_panel), receipt_id, scale);
    }
}

TEST_CASE("action feedback: the confirmed cost is itemized and the receipt requires the matching reply") {
    std::vector<ActionRequest> requests;
    std::vector<bool> closed;
    ActionFixture f("action_feedback.rml", action_icons);
    f.window->set_handler([&](ActionRequest request) { requests.push_back(std::move(request)); });
    f.window->set_closed_handler([&](bool success) { closed.push_back(success); });
    CHECK(f.window->mode() == Mode::Hidden);
    auto review = dispatch_review();
    REQUIRE(f.window->show(review));
    f.settle();
    CHECK(f.window->mode() == Mode::Review);
    CHECK(requests.empty());
    CHECK(f.text("action-cost-total") == review.cost.value);
    CHECK(f.text("action-confirm").find(review.cost.value) != std::string::npos);
    CHECK(f.text("action-cost-part-one").find("80") != std::string::npos);
    CHECK(f.text("action-cost-part-two").find("40") != std::string::npos);
    CHECK_FALSE(f.has("action-cost-part-three"));
    CHECK(f.text("action-cost-before-amount") == review.treasury);
    CHECK(f.text("action-cost-after-amount") == review.remaining);
    REQUIRE(f.window->tooltip("action.confirm"));
    CHECK(*f.window->tooltip("action.confirm") == review.cost);
    CHECK(f.window->tooltip("action.reason") == nullptr);

    f.key(Rml::Input::KI_TAB);
    f.key(Rml::Input::KI_TAB);
    REQUIRE(f.ui->context()->GetFocusElement() == f.el("action-confirm"));
    f.key(Rml::Input::KI_RETURN);
    REQUIRE(requests.size() == 1);
    const auto request = requests.front();
    CHECK(request.revision == review.revision);
    CHECK(request.action_id == review.action_id);
    CHECK(f.window->mode() == Mode::Submitting);
    CHECK(f.window->tooltip("action.confirm") == nullptr);
    f.click(f.el("action-confirm"));
    f.click(f.el("action-back"));
    f.key(Rml::Input::KI_ESCAPE);
    f.window->close();
    CHECK_FALSE(f.window->show(review));
    CHECK(requests.size() == 1);
    CHECK(closed.empty());
    CHECK(f.window->mode() == Mode::Submitting);

    const pat::ui::ActionReceipt result{"Sent", "Invitation", "Treasury 1 124", "Awaiting a reply"};
    auto stale = request;
    ++stale.revision;
    CHECK_FALSE(f.window->accept(stale, result));
    stale = request;
    stale.action_id = "another";
    CHECK_FALSE(f.window->reject(stale, {}));
    CHECK_FALSE(f.window->accept(request, {}));
    REQUIRE(f.window->accept(request, result));
    CHECK_FALSE(f.window->accept(request, result));
    CHECK_FALSE(f.window->show(review));
    f.settle();
    REQUIRE(f.window->mode() == Mode::Receipt);
    CHECK(f.text("action-receipt-money") == result.money);
    CHECK(f.text("action-receipt-detail") == result.detail);
    CHECK(closed.empty());
    f.click(f.el("action-continue"));
    CHECK(f.window->mode() == Mode::Hidden);
    f.window->close();
    REQUIRE(closed.size() == 1);
    CHECK(closed.front());
}

TEST_CASE("action feedback: a failed command keeps its reason until the player reviews new terms") {
    std::vector<ActionRequest> requests;
    std::vector<bool> closed;
    ActionFixture f("action_feedback.rml", action_icons);
    f.window->set_closed_handler([&](bool success) { closed.push_back(success); });
    auto review = dispatch_review();
    REQUIRE(f.window->show(review));
    f.settle();
    REQUIRE(f.window->tooltip("action.reason"));
    CHECK_FALSE(f.window->tooltip("action.reason")->label.empty());
    f.window->set_handler([&](ActionRequest request) { requests.push_back(std::move(request)); });
    f.settle();
    f.click(f.el("action-confirm"));
    REQUIRE(requests.size() == 1);
    const auto original = requests.front();
    pat::ui::Explanation refusal{"Missing 40", "", "Check the treasury", {}};
    REQUIRE(f.window->reject(original, refusal));
    f.settle();
    CHECK(f.window->mode() == Mode::Review);
    CHECK(f.el("action-confirm")->IsClassSet("is-disabled"));
    CHECK(f.text("action-reason").find(refusal.label) != std::string::npos);
    auto* why = f.window->tooltip("action.confirm");
    REQUIRE(why);
    CHECK(why == f.window->tooltip("action.reason"));
    CHECK(why->tone == pat::ui::TipTone::Warning);
    CHECK(why->label == refusal.label);
    REQUIRE(f.window->tooltip("action.cost"));
    CHECK(*f.window->tooltip("action.cost") == review.cost);
    f.click(f.el("action-confirm"));
    CHECK(requests.size() == 1);
    f.click(f.el("action-back"));
    REQUIRE(closed.size() == 1);
    CHECK_FALSE(closed.front());
    CHECK(f.window->tooltip("action.reason") == nullptr);

    REQUIRE(f.window->show(review));
    f.settle();
    f.click(f.el("action-confirm"));
    REQUIRE(requests.size() == 2);
    CHECK(requests.back().serial != original.serial);
    CHECK_FALSE(f.window->reject(original, refusal));
    REQUIRE(f.window->reject(requests.back(), refusal));
    f.settle();
    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.window->mode() == Mode::Hidden);
    REQUIRE(closed.size() == 2);
    CHECK_FALSE(closed.back());
}

TEST_CASE("action feedback: an unavailable preview stays visible without dispatching") {
    int calls = 0;
    ActionFixture f("action_feedback.rml", action_icons);
    f.window->set_handler([&](const ActionRequest&) { ++calls; });
    auto review = dispatch_review();
    review.unavailable.emplace(
        "No permission", "", "Select another person", std::vector<pat::ui::Explanation>{});
    REQUIRE(f.window->show(review));
    f.settle();
    REQUIRE(f.has("action-confirm"));
    CHECK(f.text("action-reason").find("Select another person") != std::string::npos);
    f.click(f.el("action-confirm"));
    review.unavailable.reset();
    review.check_second = false;
    review.criterion_two = "Permission";
    REQUIRE(f.window->show(review));
    f.settle();
    CHECK(f.el("action-criterion-two")->IsClassSet("failed"));
    REQUIRE(f.window->tooltip("action.reason"));
    f.click(f.el("action-confirm"));
    CHECK(calls == 0);
}
