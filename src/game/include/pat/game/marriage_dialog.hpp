#pragma once

#include "pat/game/marriage_flow.hpp"
#include "pat/game/marriage_search.hpp"

#include <functional>
#include <memory>
#include <optional>

namespace pat::game {

/// One interaction across boards 04–06. Both windows and the localizer outlive the controller.
/// The host supplies immutable snapshots and enqueues the same typed commands as the rest of play.
class MarriageDialog {
public:
    enum class Exit { Back, Tree, Sent };
    /// On acceptance the host keeps the request until its batch has run. The controller is the
    /// only producer of player envoy commands. Queue acceptance is not an application result.
    using Submit = std::function<bool(const sim::Command&, const ui::ActionRequest&)>;
    struct Outcome {
        ui::ActionRequest request;
        std::optional<sim::family::NegotiationId> applied;  ///< Empty for a rejected command.
    };
    using Closed = std::function<void(Exit, ui::FamilyId)>;

    MarriageDialog(ui::MarriageSearch& search,
                   ui::ActionFeedback& feedback,
                   const loc::Localizer& loc,
                   const sim::MarriageRules& rules,
                   Submit submit,
                   const sim::FaithPolicy* faith = nullptr,
                   const content::ScenarioDefinition* campaign = nullptr);
    ~MarriageDialog();
    MarriageDialog(const MarriageDialog&) = delete;
    MarriageDialog& operator=(const MarriageDialog&) = delete;

    void set_closed_handler(Closed closed);
    [[nodiscard]] bool open(std::shared_ptr<const sim::World> world, ui::FamilyId member);
    /// Dismiss the interaction and its pending request without invoking the closed handler.
    /// When supplied, use the new session's rules for subsequent interactions.
    void reset(const sim::MarriageRules* rules = nullptr);
    /// An intervening day need not include a just-enqueued order. Supply the matching outcome
    /// only with or after its processed snapshot, also when the snapshot has already been published.
    void publish(std::shared_ptr<const sim::World> world, const Outcome* outcome = nullptr);
    [[nodiscard]] bool visible() const;
    [[nodiscard]] const ui::Explanation* tooltip(std::string_view key) const;

private:
    struct Pending {
        ui::ActionRequest request;
        sim::Command command;
        sim::family::NegotiationId first_id;
        sim::Date submitted;
    };

    void search_action(ui::MarriageSearchAction action, ui::FamilyId match);
    void confirm(ui::ActionRequest request);
    void return_to_search();
    void finish(Exit reason);
    void reject(const ui::ActionRequest& request, std::string_view message);

    ui::MarriageSearch& search_;
    ui::ActionFeedback& feedback_;
    const loc::Localizer& loc_;
    sim::MarriageRules rules_;
    Submit submit_;
    const sim::FaithPolicy* faith_;
    const content::ScenarioDefinition* campaign_;
    Closed closed_;
    std::shared_ptr<const sim::World> world_;
    ui::FamilyId member_, match_;
    std::uint64_t revision_ = 0;
    std::optional<Pending> pending_;
};

}  // namespace pat::game
