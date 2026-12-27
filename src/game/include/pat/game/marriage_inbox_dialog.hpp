#pragma once

#include "pat/game/negotiation_view.hpp"
#include "pat/ui/family_id.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace pat::content {
struct ScenarioDefinition;
}

namespace pat::game {

/// Review and answer the incoming offer for the selected member of the player's house.
class MarriageInboxDialog {
public:
    enum class Exit { Back, Answered };
    using Submit = std::function<bool(const sim::Command&, const ui::DiplomacyRequest&)>;
    using Closed = std::function<void(Exit, ui::FamilyId)>;
    struct Outcome {
        ui::DiplomacyRequest request;
        bool applied = false;
        std::string rejection;  ///< Optional localized explanation from the host.
    };

    MarriageInboxDialog(ui::DiplomacyWindow& window,
                        const loc::Localizer& loc,
                        const sim::MarriageRules& rules,
                        Submit submit,
                        const sim::FaithPolicy* faith = nullptr,
                        const content::ScenarioDefinition* campaign = nullptr);
    ~MarriageInboxDialog();
    MarriageInboxDialog(const MarriageInboxDialog&) = delete;
    MarriageInboxDialog& operator=(const MarriageInboxDialog&) = delete;

    [[nodiscard]] bool open(std::shared_ptr<const sim::World> world, ui::FamilyId member);
    /// Dismiss the interaction and its pending request without invoking the closed handler.
    /// When supplied, use the new session's rules for subsequent interactions.
    void reset(const sim::MarriageRules* rules = nullptr);
    /// Pass an outcome only once the exact queued command has run and its snapshot is published.
    void publish(std::shared_ptr<const sim::World> world, const Outcome* outcome = nullptr);
    [[nodiscard]] bool visible() const;
    void set_closed_handler(Closed closed);

private:
    struct Pending {
        ui::DiplomacyRequest request;
        sim::cmd::RespondMarriage response;
    };

    void respond(ui::DiplomacyRequest request);
    bool refresh(const std::string& message = {});
    void finish(Exit reason);

    ui::DiplomacyWindow& window_;
    const loc::Localizer& loc_;
    sim::MarriageRules rules_;
    Submit submit_;
    const sim::FaithPolicy* faith_;
    const content::ScenarioDefinition* campaign_;
    Closed closed_;
    std::shared_ptr<const sim::World> world_;
    ui::FamilyId member_;
    sim::DynastyId actor_;
    sim::family::NegotiationId negotiation_ = 0;
    ui::DiplomacySnapshot shown_;
    std::uint64_t revision_ = 0;
    std::optional<Pending> pending_;
    bool answered_ = false;
};

}  // namespace pat::game
