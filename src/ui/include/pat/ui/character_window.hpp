#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/character_snapshot.hpp"
#include "pat/ui/relations_snapshot.hpp"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

/// The "character" window (boards 10-13 of the mockup, UI-D13c): a 1764 x 866 sheet over the map with the
/// header (eyebrow, name, one-line summary, "К древу рода"), two tabs (overview, family and connections),
/// the identity column (portrait placeholder, title, badge, marital status), the tab body (five skill cards,
/// traits, condition, office and claims; or the relatives and the court connections) and the column of the
/// position in the house with the actions. While marriage negotiations are on (`envoy_sent`) the marry button
/// is replaced by a dimmed "envoy already sent" one (boards 12-13).
///
/// The window is bound to a CharacterSnapshot through an RmlUi data model: set_snapshot() replaces the
/// data and the document updates itself. Every caption comes from the string table (`ui.*` keys,
/// docs/dev/localization.md); a missing key shows as [[key]]. The window only reads the snapshot: the buttons
/// pass a command id to the handler, the host turns it into a command.
class CharacterWindow {
public:
    /// Creates the data model and loads `document` into `ui`. `icons` is the directory with the SVG icons
    /// (`assets/ui/patriarch/icons`). `loc` supplies the texts and must outlive the window. Destroy before
    /// the UiContext.
    [[nodiscard]] static core::Result<std::unique_ptr<CharacterWindow>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);
    ~CharacterWindow();
    CharacterWindow(const CharacterWindow&) = delete;
    CharacterWindow& operator=(const CharacterWindow&) = delete;

    void set_snapshot(const CharacterSnapshot& snapshot);
    [[nodiscard]] const CharacterSnapshot& snapshot() const;

    /// Re-reads every caption from the Localizer (after a language change). Texts the snapshot carries as
    /// ready lines (office, claims, kinship, breakdowns) keep the language they were built in: rebuild it.
    void relocalize();

    /// Explanation behind a tooltip key of this window ("skill:0" ...); null for unknown keys. Meant as
    /// the provider of a TooltipManager.
    [[nodiscard]] const Explanation* explanation(std::string_view key) const;

    /// "overview", "family", or "relations" when relation data is available.
    void set_tab(std::string_view tab);
    [[nodiscard]] std::string_view tab() const;

    /// Called with the command id when a button is pressed: "marry", "tree" (both tree buttons), "educate",
    /// "heir". Dimmed buttons do not call it.
    void set_command_handler(std::function<void(const std::string&)> handler);

    /// Associates the relation list and gift preview with snapshot().character_id.
    void set_relations(std::vector<RelationRowView> rows, GiftPreview gift);
    void clear_relations();
    void set_mediation_handler(std::function<void(FamilyId, FamilyId)> handler);
    void set_gift_handler(std::function<void(FamilyId)> handler);
    void
    set_relation_tip_handler(std::function<std::optional<RelationTooltipView>(FamilyId, FamilyId)> handler);

    /// Called only on confirmation. The host revalidates the child and tutor in the current world
    /// and returns true only after enqueuing the command.
    using EducationHandler = std::function<bool(FamilyId, std::uint8_t, FamilyId)>;
    void set_education_handler(EducationHandler handler);
    bool cancel_education();

    /// Kept for the host loop (nothing to do per frame any more).
    void update() {}

    [[nodiscard]] Rml::ElementDocument* document() const;
    void show(bool visible);

private:
    struct Impl;
    explicit CharacterWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
