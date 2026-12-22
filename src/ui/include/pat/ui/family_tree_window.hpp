#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/family_tree_snapshot.hpp"

#include <filesystem>
#include <functional>
#include <memory>

namespace Rml {
class ElementDocument;
}
namespace pat::ui {

/// Interactive, virtualized genealogy. Destroy before the UI context and localizer.
class FamilyTreeWindow {
public:
    [[nodiscard]] static core::Result<std::unique_ptr<FamilyTreeWindow>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);
    ~FamilyTreeWindow();
    FamilyTreeWindow(const FamilyTreeWindow&) = delete;
    FamilyTreeWindow& operator=(const FamilyTreeWindow&) = delete;
    void set_snapshot(const FamilyTreeSnapshot& snapshot);
    void show(bool visible);
    [[nodiscard]] bool visible() const;
    void focus(FamilyId id);
    [[nodiscard]] FamilyId selected() const;
    /// Opt in only when the host can display a read-only memorial for archived people.
    void set_open_handler(std::function<void(FamilyId)> handler, bool include_archived = false);
    void set_marriage_handler(std::function<void(FamilyId)> handler);
    void set_book_handler(std::function<void(bool chronicle)> handler);
    void set_close_handler(std::function<void()> handler);
    [[nodiscard]] Rml::ElementDocument* document() const;

private:
    struct Impl;
    explicit FamilyTreeWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};
}  // namespace pat::ui
