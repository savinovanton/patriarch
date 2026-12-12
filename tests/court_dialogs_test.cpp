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
                            "ui.court.sent.title",
                            "ui.court.sent.text",
                            "ui.court.sent.to_court",
                            "ui.court.petition.title",
                            "ui.court.petition.rate",
                            "ui.court.petition.value",
                            "ui.court.petition.rest",
                            "ui.court.petition.note"}) {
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
#include "ui_theme_fixture.hpp"

namespace {

using namespace pat::engine;
using pat::test::find_layer;
using pat::test::Layer;
using pat::ui::CourtDialogs;
using pat::ui::GiftSnapshot;
using pat::ui::GiftStepView;
using pat::ui::PetitionSnapshot;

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

struct Fixture {
    std::unique_ptr<IRenderer> renderer;
    std::unique_ptr<UiContext> ui;
    std::unique_ptr<CourtDialogs> window;
    std::vector<std::int64_t> gifts;
    std::vector<std::int32_t> spent;
    int closed = 0;

    Fixture() {
        const PixelSize size{1920, 1080};
        RendererDesc rd;
        rd.size = size;
        rd.software = true;
        auto created = create_renderer(rd);
        REQUIRE(created.has_value());
        renderer = std::move(created).value();
        UiDesc ud;
        ud.size = size;
        ud.ui_scale = design_ui_scale(size);
        ud.font_files = pat::test::game_font_files();
        auto ui_created = UiContext::create(*renderer, nullptr, ud);
        REQUIRE(ui_created.has_value());
        ui = std::move(ui_created).value();
        pat::test::install_game_theme(*ui);
        auto w = CourtDialogs::create(*ui,
                                      std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "court_dialogs.rml",
                                      pat::test::ui_localizer());
        REQUIRE(w.has_value());
        window = std::move(w).value();
        window->set_gift_handler([this](std::int64_t rubles) { gifts.push_back(rubles); });
        window->set_petition_handler([this](std::int32_t influence) { spent.push_back(influence); });
        window->set_closed_handler([this] { ++closed; });
    }
    ~Fixture() {
        window.reset();
        ui.reset();
        renderer.reset();
    }

    void settle() {
        ui->update();
        ui->update();
    }
    Rml::Element* el(const char* id) const {
        Rml::Element* e = window->document()->GetElementById(id);
        REQUIRE_MESSAGE(e != nullptr, "no element #" << id);
        return e;
    }
    [[nodiscard]] bool has(const char* id) const {
        Rml::Element* e = window->document()->GetElementById(id);
        return e != nullptr && e->GetComputedValues().display() != Rml::Style::Display::None &&
               e->GetOffsetWidth() > 0;
    }
    void click(Rml::Element* e) {
        const float x = e->GetAbsoluteLeft() + e->GetOffsetWidth() * 0.5f;
        const float y = e->GetAbsoluteTop() + e->GetOffsetHeight() * 0.5f;
        ui->handle_event(event::MouseMove{x, y, 0, 0});
        settle();
        ui->handle_event(event::MouseButton{1, true, 1, x, y});
        ui->handle_event(event::MouseButton{1, false, 1, x, y});
        settle();
    }
    void key(Rml::Input::KeyIdentifier k) {
        ui->context()->ProcessKeyDown(k, 0);
        ui->context()->ProcessKeyUp(k, 0);
        settle();
    }
    // A layer of the board is measured from the corner of its sheet.
    void check_rect(const char* id, const Layer& board, const char* sheet) const {
        REQUIRE(board.found);
        Rml::Element* e = el(id);
        Rml::Element* s = el(sheet);
        CHECK(std::abs(e->GetAbsoluteLeft() - s->GetAbsoluteLeft() - board.x) <= 1.0);
        CHECK(std::abs(e->GetAbsoluteTop() - s->GetAbsoluteTop() - board.y) <= 1.0);
        CHECK(std::abs(e->GetOffsetWidth() - board.w) <= 1.0);
        CHECK(std::abs(e->GetOffsetHeight() - board.h) <= 1.0);
    }
    // A text layer: the box of Penpot is the line box of its font, RmlUi's differs by a few pixels in height.
    void check_text(const char* id, const Layer& board, const char* sheet) const {
        REQUIRE(board.found);
        Rml::Element* e = el(id);
        Rml::Element* s = el(sheet);
        CHECK(std::abs(e->GetAbsoluteLeft() - s->GetAbsoluteLeft() - board.x) <= 1.0);
        CHECK(std::abs(e->GetAbsoluteTop() - s->GetAbsoluteTop() - board.y) <= 1.0);
        CHECK(std::abs(e->GetOffsetWidth() - board.w) <= 1.0);
        CHECK(std::abs(e->GetOffsetHeight() - board.h) <= 6.0);
    }
    [[nodiscard]] std::vector<std::uint8_t> frame() {
        REQUIRE(renderer->begin_frame({0, 0, 0, 1}));
        ui->update();
        ui->render();
        auto pixels = renderer->capture();
        renderer->end_frame();
        REQUIRE(pixels.size() == 1920u * 1080u * 4u);
        return pixels;
    }
    [[nodiscard]] std::string text(const char* id) const { return el(id)->GetInnerRML(); }
};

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
        PetitionSnapshot s;
        s.influence = 64;
        s.selected = index++;
        f.window->show_petition(s);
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
}

TEST_CASE("court dialogs: a click or the arrow keys choose the amount and Esc and the cross close") {
    if (!fonts_ok()) {
        return;
    }
    Fixture f;
    PetitionSnapshot s;
    s.influence = 64;
    f.window->show_petition(s);
    f.settle();
    f.click(f.el("court-step-2"));
    CHECK(f.window->petition_selected() == 2);
    REQUIRE(f.spent.size() == 1);
    CHECK(f.spent[0] == 4);
    CHECK(f.text("court-pet-rest") == "Остаток после подачи 60");
    CHECK_FALSE(f.window->choose_petition(9));
    CHECK(f.window->choose_petition(3));
    CHECK(f.spent.back() == 30);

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

#endif  // _WIN32
