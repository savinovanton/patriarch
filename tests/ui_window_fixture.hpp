#pragma once

#include "pat/engine/dpi.hpp"
#include "pat/engine/renderer.hpp"
#include "pat/engine/ui.hpp"

#include <doctest/doctest.h>

#include <RmlUi/Core.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "test_fonts.hpp"
#include "ui_layout_fixture.hpp"
#include "ui_loc_fixture.hpp"
#include "ui_theme_fixture.hpp"

namespace pat::test {

/// Production fonts, theme and localization on the reference WARP target.
template <class Window>
struct UiWindowFixture {
    std::unique_ptr<engine::IRenderer> renderer;
    std::unique_ptr<engine::UiContext> ui;
    std::unique_ptr<Window> window;
    const engine::PixelSize pixel_size;

    template <class... Args>
    explicit UiWindowFixture(const char* document, Args&&... args)
        : UiWindowFixture(engine::PixelSize{1920, 1080}, document, std::forward<Args>(args)...) {}

    // Window hosts construct and register their own RmlUi model once in this context.
    explicit UiWindowFixture(engine::PixelSize size) : pixel_size(size) {
        engine::RendererDesc rd;
        rd.size = size;
        rd.software = true;
        auto created = engine::create_renderer(rd);
        REQUIRE(created.has_value());
        renderer = std::move(created).value();
        engine::UiDesc ud;
        ud.size = size;
        ud.ui_scale = engine::design_ui_scale(size);
        ud.font_files = game_font_files();
        auto ui_created = engine::UiContext::create(*renderer, nullptr, ud);
        REQUIRE(ui_created.has_value());
        ui = std::move(ui_created).value();
        install_game_theme(*ui);
    }

    template <class... Args>
    UiWindowFixture(engine::PixelSize size, const char* document, Args&&... args) : UiWindowFixture(size) {
        auto w = Window::create(*ui,
                                std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / document,
                                std::forward<Args>(args)...,
                                ui_localizer());
        REQUIRE(w.has_value());
        window = std::move(w).value();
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
        ui->handle_event(engine::event::MouseMove{x, y, 0, 0});
        settle();
        ui->handle_event(engine::event::MouseButton{1, true, 1, x, y});
        ui->handle_event(engine::event::MouseButton{1, false, 1, x, y});
        settle();
    }
    void key(Rml::Input::KeyIdentifier k) {
        ui->context()->ProcessKeyDown(k, 0);
        ui->context()->ProcessKeyUp(k, 0);
        settle();
    }
    // A layer of the board is measured from the corner of its sheet.
    void check_rect(const char* id, const Layer& board, const char* sheet, double scale = 1.0) const {
        REQUIRE(board.found);
        Rml::Element* e = el(id);
        Rml::Element* s = el(sheet);
        CHECK(std::abs(e->GetAbsoluteLeft() - s->GetAbsoluteLeft() - board.x * scale) <= 1.0);
        CHECK(std::abs(e->GetAbsoluteTop() - s->GetAbsoluteTop() - board.y * scale) <= 1.0);
        CHECK(std::abs(e->GetOffsetWidth() - board.w * scale) <= 1.0);
        CHECK(std::abs(e->GetOffsetHeight() - board.h * scale) <= 1.0);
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
        REQUIRE(pixels.size() == static_cast<std::size_t>(pixel_size.w) * pixel_size.h * 4u);
        return pixels;
    }
    [[nodiscard]] std::string text(const char* id) const { return el(id)->GetInnerRML(); }
};

}  // namespace pat::test
