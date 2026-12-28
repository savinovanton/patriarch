#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/house_council_snapshot.hpp"
#include "pat/ui/relations_snapshot.hpp"

#include <filesystem>
#include <functional>
#include <memory>
#include <string_view>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

/// The family book is read-only. Legal changes open a separate review before submission.
class HouseCouncilWindow {
public:
    enum class Page { Council, Chronicle, Conflicts };

    [[nodiscard]] static core::Result<std::unique_ptr<HouseCouncilWindow>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);
    ~HouseCouncilWindow();

    /// Retain the active filters on a live update. Opening the book anew clears them.
    void set_snapshot(const HouseCouncilSnapshot& snapshot);
    void open(Page page = Page::Council);
    void hide();
    /// Return from the review without clearing the selected branch.
    void resume_council();
    void resume_conflicts();
    void set_conflicts(HouseConflictsView conflicts);
    void clear_conflicts();
    void set_mediation_handler(std::function<void(FamilyId, FamilyId)> handler);
    void set_mediation_preview_handler(std::function<MediationPreview(FamilyId, FamilyId)> handler);
    [[nodiscard]] bool visible() const;
    [[nodiscard]] Page page() const;

    void set_open_handler(std::function<void(FamilyId)> handler);
    void set_close_handler(std::function<void()> handler);
    void set_review_handler(std::function<void()> handler);
    void set_journal_handler(std::function<void()> handler);
    [[nodiscard]] const Explanation* tooltip(std::string_view key) const;
    [[nodiscard]] Rml::ElementDocument* document() const;

private:
    struct Impl;
    explicit HouseCouncilWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
