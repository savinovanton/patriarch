#pragma once

#include "pat/core/result.hpp"
#include "pat/game/marriage_dialog.hpp"
#include "pat/game/marriage_inbox_dialog.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>

#include "decision_submit.hpp"

namespace pat::spike {

/// The short scenario shares a single command boundary with the council and the character card.
/// A completion receives the exact tick that processed the order, even during a speed change.
class MarriageWindows {
public:
    enum class Page { Character, Tree, Agenda };
    using Complete = DecisionComplete;
    using Submit = SubmitDecision;
    using Closed = std::function<void(Page, ui::FamilyId)>;

    [[nodiscard]] static core::Result<std::unique_ptr<MarriageWindows>>
    create(engine::UiContext& ui,
           const std::filesystem::path& directory,
           const std::filesystem::path& icons,
           const loc::Localizer& loc,
           const sim::MarriageRules& rules,
           Submit submit,
           Closed closed,
           const content::ScenarioDefinition* campaign = nullptr);

    [[nodiscard]] bool open(std::shared_ptr<const sim::World> world, ui::FamilyId member, Page origin);
    /// Discard the current world's windows and completions without navigating to another page.
    /// When supplied, use the new session's rules for subsequent interactions.
    void reset(const sim::MarriageRules* rules = nullptr);
    [[nodiscard]] bool visible() const;
    [[nodiscard]] const ui::Explanation* tooltip(std::string_view key) const;
    void publish(const std::shared_ptr<const sim::World>& world);

private:
    MarriageWindows(std::unique_ptr<ui::MarriageSearch> search,
                    std::unique_ptr<ui::ActionFeedback> feedback,
                    std::unique_ptr<ui::DiplomacyWindow> offers,
                    const loc::Localizer& loc,
                    const sim::MarriageRules& rules,
                    Submit submit,
                    Closed closed,
                    const content::ScenarioDefinition* campaign);

    std::unique_ptr<ui::MarriageSearch> search_;
    std::unique_ptr<ui::ActionFeedback> feedback_;
    std::unique_ptr<ui::DiplomacyWindow> offers_;
    Submit submit_;
    Closed closed_;
    Page origin_ = Page::Character;
    std::uint64_t generation_ = 0;
    std::weak_ptr<const sim::World> published_;
    game::MarriageDialog outgoing_;
    game::MarriageInboxDialog incoming_;
};

}  // namespace pat::spike
