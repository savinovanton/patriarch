#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/relation_review.hpp"

#include <filesystem>
#include <functional>
#include <memory>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

class RelationReviewWindow {
public:
    [[nodiscard]] static core::Result<std::unique_ptr<RelationReviewWindow>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);
    ~RelationReviewWindow();

    void set_snapshot(const RelationReview& snapshot);
    void show();
    void hide();
    [[nodiscard]] bool visible() const;
    [[nodiscard]] Rml::ElementDocument* document() const;

    void set_select_handler(std::function<void(RelationChoice)> handler);
    void set_confirm_handler(std::function<void()> handler);
    void set_close_handler(std::function<void()> handler);

private:
    struct Impl;
    explicit RelationReviewWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
