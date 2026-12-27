#include "marriage_windows.hpp"

#include "pat/content/dynasty_scenario.hpp"

#include <optional>
#include <utility>
#include <variant>

namespace pat::spike {

core::Result<std::unique_ptr<MarriageWindows>>
MarriageWindows::create(engine::UiContext& ui,
                        const std::filesystem::path& directory,
                        const std::filesystem::path& icons,
                        const loc::Localizer& loc,
                        const sim::MarriageRules& rules,
                        Submit submit,
                        Closed closed,
                        const content::ScenarioDefinition* campaign) {
    using Result = core::Result<std::unique_ptr<MarriageWindows>>;
    auto search = ui::MarriageSearch::create(ui, directory / "marriage_search.rml", icons, loc);
    if (!search)
        return Result::err(search.error());
    auto feedback = ui::ActionFeedback::create(ui, directory / "action_feedback.rml", icons, loc);
    if (!feedback)
        return Result::err(feedback.error());
    auto offers = ui::DiplomacyWindow::create(ui, directory / "diplomacy_window.rml", loc);
    if (!offers)
        return Result::err(offers.error());
    return Result::ok(std::unique_ptr<MarriageWindows>(new MarriageWindows(std::move(search).value(),
                                                                           std::move(feedback).value(),
                                                                           std::move(offers).value(),
                                                                           loc,
                                                                           rules,
                                                                           std::move(submit),
                                                                           std::move(closed),
                                                                           campaign)));
}

MarriageWindows::MarriageWindows(std::unique_ptr<ui::MarriageSearch> search,
                                 std::unique_ptr<ui::ActionFeedback> feedback,
                                 std::unique_ptr<ui::DiplomacyWindow> offers,
                                 const loc::Localizer& loc,
                                 const sim::MarriageRules& rules,
                                 Submit submit,
                                 Closed closed,
                                 const content::ScenarioDefinition* campaign)
    : search_(std::move(search)), feedback_(std::move(feedback)), offers_(std::move(offers)),
      submit_(std::move(submit)), closed_(std::move(closed)),
      outgoing_(
          *search_,
          *feedback_,
          loc,
          rules,
          [this](const sim::Command& order, const ui::ActionRequest& request) {
              const auto& envoy = std::get<sim::cmd::SendMarriageEnvoy>(order.payload);
              return submit_(order,
                             [this, request, member = envoy.groom, generation = generation_](
                                 const sim::RunnerDecision& result) {
                                 if (generation != generation_)
                                     return;
                                 if (!result.world) {
                                     reset();
                                     return;
                                 }
                                 game::MarriageDialog::Outcome answer{request, std::nullopt};
                                 if (result.outcome == sim::Rejection::None) {
                                     // A concurrent proposal can consume an id. The dialog also checks
                                     // both people and the exact terms before it will issue a receipt.
                                     if (const auto* row = result.world->family_negotiation_of(member))
                                         answer.applied = row->id;
                                 }
                                 published_ = result.world;
                                 outgoing_.publish(result.world, &answer);
                             });
          },
          nullptr,
          campaign),
      incoming_(
          *offers_,
          loc,
          rules,
          [this](const sim::Command& order, const ui::DiplomacyRequest& request) {
              return submit_(order,
                             [this, request, generation = generation_](const sim::RunnerDecision& result) {
                                 if (generation != generation_)
                                     return;
                                 if (!result.world) {
                                     reset();
                                     return;
                                 }
                                 const game::MarriageInboxDialog::Outcome answer{
                                     request, result.outcome == sim::Rejection::None, {}};
                                 published_ = result.world;
                                 incoming_.publish(result.world, &answer);
                             });
          },
          nullptr,
          campaign) {
    outgoing_.set_closed_handler([this](game::MarriageDialog::Exit reason, ui::FamilyId member) {
        using Exit = game::MarriageDialog::Exit;
        const auto page = reason == Exit::Sent ? Page::Agenda : reason == Exit::Tree ? Page::Tree : origin_;
        closed_(page, member);
    });
    incoming_.set_closed_handler(
        [this](game::MarriageInboxDialog::Exit, ui::FamilyId member) { closed_(Page::Agenda, member); });
}

bool MarriageWindows::open(std::shared_ptr<const sim::World> world, ui::FamilyId member, Page origin) {
    if (!world || visible() || !content::has_manual_marriages(world->game().setup.scenario_key))
        return false;
    origin_ = origin;
    published_ = world;
    if (origin == Page::Agenda)
        return incoming_.open(std::move(world), member);
    return outgoing_.open(std::move(world), member);
}

void MarriageWindows::reset(const sim::MarriageRules* rules) {
    ++generation_;
    outgoing_.reset(rules);
    incoming_.reset(rules);
    published_.reset();
    origin_ = Page::Character;
}

bool MarriageWindows::visible() const {
    return outgoing_.visible() || incoming_.visible();
}

const ui::Explanation* MarriageWindows::tooltip(std::string_view key) const {
    return outgoing_.visible() ? outgoing_.tooltip(key) : nullptr;
}

void MarriageWindows::publish(const std::shared_ptr<const sim::World>& world) {
    if (!visible() || published_.lock() == world)
        return;
    published_ = world;
    if (outgoing_.visible())
        outgoing_.publish(world);
    else
        incoming_.publish(world);
}

}  // namespace pat::spike
