// The small court windows (UI-D16, #897): "Gift to the sovereign", its answer and the petition influence
// "Khlopoty" on an offscreen WARP target at 1920x1080. Geometry is compared with
// data/ui/layout/court_gifts_petitions.pd (offsets from the top-left corner of each sheet, 1 px), texts come
// from the string table, and the handlers get the amounts the player chose.

#include "pat/ui/court_dialogs.hpp"

#include <doctest/doctest.h>

#include "ui_loc_fixture.hpp"

TEST_CASE("court dialogs: every text key of the windows resolves") {
    const pat::loc::Localizer& loc = pat::test::ui_localizer();
    for (const char* key : {"ui.court.gift.title",
                            "ui.court.gift.subtitle",
                            "ui.court.gift.amount",
                            "ui.court.gift.favor",
                            "ui.court.gift.treasury",
                            "ui.court.gift.send",
                            "ui.court.gift.short",
                            "ui.court.gift.treasury_short",
                            "ui.court.gift.unavailable",
                            "ui.court.gift.pending",
                            "ui.court.gift.treasury_exact",
                            "ui.court.gift.treasury_current",
                            "ui.court.gift.treasury_short_exact",
                            "ui.court.sent.title",
                            "ui.court.sent.text",
                            "ui.court.sent.to_court",
                            "ui.court.petition.title",
                            "ui.court.petition.rate",
                            "ui.court.petition.value",
                            "ui.court.petition.rest",
                            "ui.court.petition.note",
                            "ui.court.petition.shortfall",
                            "ui.court.petition.out_of_range",
                            "ui.court.petition.unavailable"}) {
        CHECK_MESSAGE(loc.resolves(key), key);
    }
}

#ifdef _WIN32

#include "pat/engine/dpi.hpp"
#include "pat/engine/renderer.hpp"
#include "pat/engine/ui.hpp"

#include <RmlUi/Core.h>

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "test_fonts.hpp"
#include "ui_layout_fixture.hpp"
#include "ui_window_fixture.hpp"

namespace {

using namespace pat::engine;
using pat::test::find_layer;
using pat::test::Layer;
using pat::ui::CourtDialogs;
using pat::ui::GiftSnapshot;
using pat::ui::GiftStepView;
using pat::ui::PetitionReview;

constexpr const char* kFile = "court_gifts_petitions.pd";

Layer layer(const char* board, const std::string& name, int occurrence = 0) {
    return find_layer(kFile, name, false, board, occurrence);
}
Layer text_layer(const char* board, const std::string& text, int occurrence = 0) {
    return find_layer(kFile, text, true, board, occurrence);
}

bool fonts_ok() {
    if (!pat::test::game_fonts_present()) {
        MESSAGE("Game fonts not found, skipping");
        return false;
    }
    return true;
}

GiftSnapshot gift_snapshot(std::size_t selected) {
    GiftSnapshot s;
    s.steps = {
        {100, 25, 1148, true}, {500, 125, 748, true}, {1000, 250, 248, true}, {1500, 375, -252, false}};
    s.selected = selected;
    return s;
}

struct Fixture : pat::test::UiWindowFixture<CourtDialogs> {
    std::vector<std::int64_t> gifts;
    std::vector<std::int32_t> petition_choices;
    int closed = 0;

    Fixture() : UiWindowFixture("court_dialogs.rml") {
        window->set_gift_handler([this](std::int64_t rubles) { gifts.push_back(rubles); });
        window->set_petition_handler(
            [this](std::int32_t influence_x100) { petition_choices.push_back(influence_x100); });
        window->set_closed_handler([this] { ++closed; });
    }
};

PetitionReview petition_review(std::size_t selected = 0) {
    return {200,
            3000,
            {{0, 0, 6400, 0, true, {}},
             {200, 1, 6200, 0, true, {}},
             {400, 2, 6000, 0, true, {}},
             {3000, 15, 3400, 0, true, {}}},
            selected};
}

}  // namespace

TEST_CASE("court dialogs: the gift button paints its caption") {
    if (!fonts_ok()) {
        return;
    }
    Fixture f;
    f.window->show_gift(gift_snapshot(0));
    f.settle();
    auto* button = f.el("court-gift-send");
    const auto left = static_cast<std::size_t>(button->GetAbsoluteLeft()) + 6u;
    const auto top = static_cast<std::size_t>(button->GetAbsoluteTop()) + 6u;
    const auto right = left + static_cast<std::size_t>(button->GetOffsetWidth()) - 12u;
    const auto bottom = top + static_cast<std::size_t>(button->GetOffsetHeight()) - 12u;
    REQUIRE(left < right);
    REQUIRE(top < bottom);
    REQUIRE(right <= 1920u);
    REQUIRE(bottom <= 1080u);
    const auto with_caption = f.frame();
    CHECK(f.frame() == with_caption);
    button->SetInnerRML("");
    f.settle();
    const auto without_caption = f.frame();
    std::size_t changed = 0;
    for (auto y = top; y < bottom; ++y) {
        for (auto x = left; x < right; ++x) {
            const auto idx = (y * 1920u + x) * 4u;
            if (with_caption[idx] != without_caption[idx] ||
                with_caption[idx + 1] != without_caption[idx + 1] ||
                with_caption[idx + 2] != without_caption[idx + 2]) {
                ++changed;
            }
        }
    }
    CHECK(changed > 24u);
}
TEST_CASE("court dialogs: the gift window sits where the boards put it for every amount") {
    if (!fonts_ok()) {
        return;
    }
    Fixture f;
    struct Case {
        const char* board;
        const char* amount;
        const char* favor;
        const char* treasury;
    };
    const Case cases[] = {
        {"Двор / Подарок государю · 100 ₽", "100 ₽", "Милость   +0.25", "В казне после дара 1148 ₽"},
        {"Двор / Подарок государю · 500 ₽", "500 ₽", "Милость   +1.25", "В казне после дара 748 ₽"},
        {"Двор / Подарок государю · 1000 ₽", "1000 ₽", "Милость   +2.5", "В казне после дара 248 ₽"},
    };
    std::size_t index = 0;
    for (const Case& c : cases) {
        INFO(c.board);
        f.window->show_gift(gift_snapshot(index++));
        f.settle();
        REQUIRE(f.window->mode() == CourtDialogs::Mode::Gift);
        const char* sheet = "court-gift";
        f.check_rect(sheet, layer(c.board, c.board), sheet);
        f.check_text("court-gift-title", text_layer(c.board, "Подарок государю"), sheet);
        f.check_rect("court-gift-close", layer(c.board, "×"), sheet);
        f.check_text("court-gift-sub", text_layer(c.board, "Дар Петру I от имени рода"), sheet);
        f.check_text("court-gift-amount", text_layer(c.board, c.amount), sheet);
        f.check_rect("court-gift-minus", layer(c.board, "−"), sheet);
        f.check_rect("court-gift-plus", layer(c.board, "+"), sheet);
        f.check_rect("court-gift-rule", layer(c.board, "Разделитель"), sheet);
        f.check_text("court-gift-favor", text_layer(c.board, c.favor), sheet);
        f.check_text("court-gift-treasury", text_layer(c.board, c.treasury), sheet);
        f.check_rect("court-gift-send", layer(c.board, "Отправить подарок"), sheet);
        CHECK(f.text("court-gift-amount") == c.amount);
        CHECK(f.text("court-gift-favor") == c.favor);
        CHECK(f.text("court-gift-treasury") == c.treasury);
    }
    // The treasury cannot pay 1500: the red reason, the shortage and the dead button of the last board.
    {
        const char* board = "Двор / Подарок государю · 1500 ₽";
        const char* sheet = "court-gift";
        f.window->show_gift(gift_snapshot(3));
        f.settle();
        f.check_text("court-gift-amount", text_layer(board, "1500 ₽"), sheet);
        f.check_text("court-gift-favor", text_layer(board, "Недостаточно денег"), sheet);
        f.check_text("court-gift-treasury", text_layer(board, "В казне 1 248 ₽ · Не хватает 252 ₽."), sheet);
        f.check_rect("court-gift-send", layer(board, "Подарок недоступен"), sheet);
        REQUIRE(f.el("court-gift-send")->GetChild(0) != nullptr);
        CHECK(f.el("court-gift-send")->GetChild(0)->GetInnerRML() == "Подарок недоступен");
        CHECK(f.el("court-gift-plus")->IsClassSet("limit"));
        CHECK_FALSE(f.el("court-gift-minus")->IsClassSet("limit"));
        CHECK(f.el("court-gift-favor")->IsClassSet("is-short"));
    }
    // The sheet is centred on the screen.
    Rml::Element* sheet = f.el("court-gift");
    CHECK(std::abs(sheet->GetAbsoluteLeft() + sheet->GetOffsetWidth() / 2 - 960) <= 1.0);
    CHECK(std::abs(sheet->GetAbsoluteTop() + sheet->GetOffsetHeight() / 2 - 540) <= 1.0);
}

TEST_CASE("court dialogs: minus and plus walk along the steps and send hands over the amount") {
    if (!fonts_ok()) {
        return;
    }
    Fixture f;
    f.window->show_gift(gift_snapshot(0));
    f.settle();
    f.click(f.el("court-gift-plus"));
    CHECK(f.window->gift_selected() == 1);
    CHECK(f.text("court-gift-amount") == "500 ₽");
    f.key(Rml::Input::KI_RIGHT);
    CHECK(f.window->gift_selected() == 2);
    f.click(f.el("court-gift-minus"));
    CHECK(f.window->gift_selected() == 1);
    f.click(f.el("court-gift-minus"));
    f.click(f.el("court-gift-minus"));
    CHECK(f.window->gift_selected() == 0);  // clamped at the first step
    f.click(f.el("court-gift-send"));
    REQUIRE(f.gifts.size() == 1);
    CHECK(f.gifts[0] == 100);
    CHECK(f.window->mode() == CourtDialogs::Mode::Gift);  // stays until the host answers

    // The treasury cannot pay the last step: the button is off and the handler is not called.
    f.window->step_gift(10);
    f.settle();
    CHECK(f.window->gift_selected() == 3);
    CHECK(f.el("court-gift-send")->IsClassSet("is-disabled"));
    CHECK_FALSE(f.window->send_gift());
    f.click(f.el("court-gift-send"));
    CHECK(f.gifts.size() == 1);
}

TEST_CASE("court dialogs: the gift sent confirmation sits where the board puts it") {
    if (!fonts_ok()) {
        return;
    }
    Fixture f;
    const char* board = "Двор / Подарок отправлен";
    f.window->show_gift(gift_snapshot(0));
    f.window->show_gift_sent();
    f.settle();
    REQUIRE(f.window->mode() == CourtDialogs::Mode::GiftSent);
    CHECK_FALSE(f.has("court-gift"));
    const char* sheet = "court-sent";
    f.check_rect(sheet, layer(board, board), sheet);
    f.check_text("court-sent-title", text_layer(board, "Подарок отправлен"), sheet);
    f.check_rect("court-sent-close", layer(board, "×"), sheet);
    f.check_text("court-sent-text", text_layer(board, "Сумма списана, милость государя обновлена."), sheet);
    f.check_rect("court-sent-court", layer(board, "Ко двору"), sheet);
    f.click(f.el("court-sent-court"));
    CHECK(f.window->mode() == CourtDialogs::Mode::None);
    CHECK(f.closed == 1);
}

TEST_CASE("court dialogs: the petition window sits where the boards put it for 0 and 2 and 4 and 30") {
    if (!fonts_ok()) {
        return;
    }
    Fixture f;
    struct Case {
        const char* board;
        const char* value;
        const char* rest;
    };
    const Case cases[] = {
        {"Челобитная / Хлопоты · 0", "0 влияния    +0 к весу", "Остаток после подачи 64"},
        {"Челобитная / Хлопоты · 2", "2 влияния    +1 к весу", "Остаток после подачи 62"},
        {"Челобитная / Хлопоты · 4", "4 влияния    +2 к весу", "Остаток после подачи 60"},
        {"Челобитная / Хлопоты · 30", "30 влияния    +15 к весу", "Остаток после подачи 34"},
    };
    std::size_t index = 0;
    for (const Case& c : cases) {
        INFO(c.board);
        f.window->show_petition(petition_review(index++));
        f.settle();
        REQUIRE(f.window->mode() == CourtDialogs::Mode::Petition);
        const char* sheet = "court-petition";
        f.check_rect(sheet, layer(c.board, c.board), sheet);
        f.check_text("court-pet-title", text_layer(c.board, "Хлопоты (влияние)"), sheet);
        f.check_rect("court-pet-close", layer(c.board, "×"), sheet);
        f.check_text("court-pet-rate", text_layer(c.board, "2 влияния за +1 к весу · Максимум 30"), sheet);
        f.check_text("court-pet-value", text_layer(c.board, c.value), sheet);
        f.check_text("court-pet-rest", text_layer(c.board, c.rest), sheet);
        f.check_text(
            "court-pet-note", text_layer(c.board, "Подкрепление учитывается при подаче челобитной."), sheet);
        const char* labels[] = {"0", "2", "4", "30"};
        for (int i = 0; i < 4; ++i) {
            const std::string id = "court-step-" + std::to_string(i);
            f.check_rect(id.c_str(), layer(c.board, labels[i]), sheet);
            // The chosen amount is the green button of the board.
            CHECK(f.el(id.c_str())->IsClassSet("btn-primary") == (i == static_cast<int>(index) - 1));
        }
        CHECK(f.text("court-pet-value") == c.value);
        CHECK(f.text("court-pet-rest") == c.rest);
    }
    CHECK(f.petition_choices.empty());
}

TEST_CASE("court dialogs: a click or the arrow keys choose the amount and Esc and the cross close") {
    if (!fonts_ok()) {
        return;
    }
    Fixture f;
    f.window->show_petition(petition_review());
    f.settle();
    f.key(Rml::Input::KI_RIGHT);
    CHECK(f.ui->context()->GetFocusElement() == f.el("court-step-1"));
    CHECK(f.window->petition_selected() == 0);
    CHECK(f.petition_choices.empty());
    f.key(Rml::Input::KI_RETURN);
    CHECK(f.window->petition_selected() == 1);
    REQUIRE(f.petition_choices.size() == 1);
    CHECK(f.petition_choices.back() == 200);
    CHECK(f.text("court-pet-rest") == "Остаток после подачи 62");

    CHECK_FALSE(f.window->choose_petition(9));
    f.click(f.el("court-step-3"));
    CHECK(f.window->petition_selected() == 3);
    REQUIRE(f.petition_choices.size() == 2);
    CHECK(f.petition_choices.back() == 3000);

    f.key(Rml::Input::KI_ESCAPE);
    CHECK(f.window->mode() == CourtDialogs::Mode::None);
    CHECK(f.closed == 1);

    f.window->show_gift(gift_snapshot(0));
    f.settle();
    f.click(f.el("court-gift-close"));
    CHECK_FALSE(f.window->visible());
    CHECK(f.closed == 2);
    f.window->close();  // closing a hidden window changes nothing
    CHECK(f.closed == 2);
}

TEST_CASE("court dialogs: a fractional petition choice reports the exact amount and shows shortfall") {
    if (!fonts_ok()) {
        return;
    }
    Fixture f;
    PetitionReview review{
        125, 375, {{0, 0, 152, 0, true, {}}, {125, 1, 27, 0, true, {}}, {375, 3, 0, 223, false, {}}}, 0};
    f.window->show_petition(review);
    f.settle();
    CHECK(f.text("court-pet-rate") == "1,25 влияния за +1 к весу · Максимум 3,75");
    CHECK(f.el("court-step-2")->IsClassSet("is-disabled"));
    f.click(f.el("court-step-2"));
    CHECK(f.window->petition_selected() == 0);
    CHECK(f.petition_choices.empty());
    CHECK(f.text("court-pet-value") == "3,75 влияния    +3 к весу");
    CHECK(f.text("court-pet-rest") == "Не хватает влияния · 2,23");
    CHECK(f.el("court-pet-rest")->IsClassSet("is-short"));

    f.click(f.el("court-step-1"));
    CHECK(f.window->petition_selected() == 1);
    REQUIRE(f.petition_choices.size() == 1);
    CHECK(f.petition_choices.back() == 125);
    CHECK(f.text("court-pet-value") == "1,25 влияния    +1 к весу");
    CHECK(f.text("court-pet-rest") == "Остаток после подачи 0,27");
    CHECK_FALSE(f.el("court-pet-rest")->IsClassSet("is-short"));

    review.selected = 1;
    review.steps[1].available = false;
    review.steps[1].denial = "Челобитная уже подана";
    f.window->show_petition(review);
    f.settle();
    CHECK(f.window->visible());
    CHECK(f.text("court-pet-rest") == review.steps[1].denial);
    CHECK_FALSE(f.window->choose_petition(1));
    CHECK(f.petition_choices.size() == 1);
}

TEST_CASE("court dialogs: queued gifts block duplicate sends, changes and player close until receipt") {
    if (!fonts_ok())
        return;
    Fixture f;
    f.window->show_gift(gift_snapshot(0));
    f.window->set_gift_handler([&](std::int64_t amount) {
        f.gifts.push_back(amount);
        f.window->set_gift_pending(true);  // the host has successfully queued this request
    });
    CHECK(f.window->send_gift());
    f.settle();
    CHECK_FALSE(f.window->send_gift());
    f.window->step_gift(1);
    f.key(Rml::Input::KI_RIGHT);
    f.key(Rml::Input::KI_ESCAPE);
    f.click(f.el("court-gift-close"));
    f.window->show_gift(gift_snapshot(2));
    CHECK(f.window->gift_selected() == 0);
    CHECK(f.window->mode() == CourtDialogs::Mode::Gift);
    CHECK(f.closed == 0);
    CHECK(f.gifts.size() == 1);
    CHECK(f.el("court-gift-send")->IsClassSet("is-disabled"));
    CHECK_FALSE(f.el("court-gift-favor")->IsClassSet("is-short"));
    REQUIRE(f.el("court-gift-send")->GetChild(0) != nullptr);
    CHECK(f.el("court-gift-send")->GetChild(0)->GetInnerRML() == "Подарок отправляется…");

    f.window->set_gift_pending(false);  // rejection receipt: stay in the gift dialog
    f.window->step_gift(1);
    CHECK(f.window->gift_selected() == 1);
    f.window->set_gift_pending(true);
    f.window->show_gift_sent();
    CHECK(f.window->mode() == CourtDialogs::Mode::GiftSent);
    f.window->show_gift(gift_snapshot(2));
    CHECK(f.window->gift_selected() == 2);
    f.window->set_gift_pending(true);
    f.window->close();  // host teardown also clears pending
    f.window->show_gift(gift_snapshot(0));
    CHECK(f.window->gift_selected() == 0);
}

TEST_CASE("court dialogs: live gifts retain kopecks and show non-money refusal") {
    if (!fonts_ok())
        return;
    Fixture f;
    auto snapshot = gift_snapshot(0);
    snapshot.steps[0].treasury_kop = 124'837;
    snapshot.steps[0].treasury_after_kop = 114'837;
    f.window->show_gift(snapshot);
    f.settle();
    CHECK(f.text("court-gift-treasury") == "В казне после дара 1\u00A0148,37 ₽");
    snapshot.steps[0].affordable = false;
    snapshot.steps[0].denial = "Государь не определён";
    f.window->show_gift(snapshot);
    f.settle();
    CHECK(f.text("court-gift-favor") == snapshot.steps[0].denial);
    CHECK(f.text("court-gift-treasury") == "В казне 1\u00A0248,37 ₽");
    CHECK_FALSE(f.window->send_gift());
    CHECK(f.gifts.empty());
    snapshot.steps[0].shortfall_kop = 51;
    snapshot.steps[0].denial = "Недостаточно денег";
    snapshot.steps[0].treasury_kop = 9'949;
    f.window->show_gift(snapshot);
    f.settle();
    CHECK(f.text("court-gift-treasury") == "В казне 99,49 ₽ · Не хватает 0,51 ₽.");
}

#endif  // _WIN32
