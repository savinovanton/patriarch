#include "pat/game/marriage_dialog.hpp"

#include "pat/game/action_view.hpp"
#include "pat/game/marriage_view.hpp"
#include "pat/sim/world.hpp"

#include <utility>

namespace pat::game {

MarriageDialog::MarriageDialog(ui::MarriageSearch& search,
                               ui::ActionFeedback& feedback,
                               const loc::Localizer& loc,
                               const sim::MarriageRules& rules,
                               Submit submit,
                               const sim::FaithPolicy* faith,
                               const content::ScenarioDefinition* campaign)
    : search_(search), feedback_(feedback), loc_(loc), rules_(rules), submit_(std::move(submit)),
      faith_(faith), campaign_(campaign) {
    search_.set_query([this](ui::FamilyId member, const ui::MarriageFilters& filters) {
        if (!world_) {
            return ui::CandidateListView{};
        }
        const MarriageDisplayNames names(loc_, *world_, nullptr, campaign_);
        return marriage_search(loc_, *world_, rules_, member, filters, faith_, &names);
    });
    search_.set_handler([this](ui::MarriageSearchAction action, ui::FamilyId member, ui::FamilyId match) {
        if (world_ && member == member_) {
            search_action(action, match);
        }
    });
    feedback_.set_handler([this](ui::ActionRequest request) { confirm(std::move(request)); });
    feedback_.set_closed_handler([this](bool completed) {
        if (!world_)
            return;
        if (completed) {
            finish(Exit::Sent);
        } else {
            return_to_search();
        }
    });
}

MarriageDialog::~MarriageDialog() {
    feedback_.set_closed_handler({});
    feedback_.set_handler({});
    search_.set_handler({});
    search_.set_query({});
}

void MarriageDialog::set_closed_handler(Closed closed) {
    closed_ = std::move(closed);
}

bool MarriageDialog::open(std::shared_ptr<const sim::World> world, ui::FamilyId member) {
    if (!world || !member.valid() || visible() || feedback_.mode() != ui::ActionFeedback::Mode::Hidden) {
        return false;
    }
    world_ = std::move(world);
    member_ = member;
    ++revision_;
    if (search_.open(member)) {
        return true;
    }
    world_.reset();
    member_ = {};
    return false;
}

bool MarriageDialog::visible() const {
    return bool(world_);
}

const ui::Explanation* MarriageDialog::tooltip(std::string_view key) const {
    return search_.visible() ? search_.tooltip(key) : feedback_.tooltip(key);
}

void MarriageDialog::search_action(ui::MarriageSearchAction action, ui::FamilyId match) {
    if (action != ui::MarriageSearchAction::Discuss) {
        finish(action == ui::MarriageSearchAction::Tree ? Exit::Tree : Exit::Back);
        return;
    }
    match_ = match;
    const MarriageDisplayNames names(loc_, *world_, nullptr, campaign_);
    auto review = marriage_review(loc_, *world_, rules_, member_, match_, false, revision_, faith_, &names);
    if (!review || !feedback_.show(std::move(*review))) {
        return_to_search();
    }
}

void MarriageDialog::return_to_search() {
    match_ = {};
    if (!search_.refresh()) {
        finish(Exit::Back);
    }
}

void MarriageDialog::finish(Exit reason) {
    const auto member = member_;
    reset();
    if (closed_) {
        closed_(reason, member);
    }
}

void MarriageDialog::reset(const sim::MarriageRules* rules) {
    if (rules)
        rules_ = *rules;
    world_.reset();
    member_ = {};
    match_ = {};
    search_.hide();
    if (pending_) {
        // A submitting review only allows dismissal once its outstanding request is resolved.
        feedback_.reject(pending_->request, {});
        pending_.reset();
    }
    feedback_.close();
}

void MarriageDialog::reject(const ui::ActionRequest& request, std::string_view message) {
    ui::Explanation reason;
    reason.label = loc_.format(message);
    reason.tone = ui::TipTone::Warning;
    feedback_.reject(request, std::move(reason));
}

void MarriageDialog::confirm(ui::ActionRequest request) {
    if (!world_ || pending_) {
        return;
    }
    auto command =
        confirm_marriage_review(*world_, rules_, member_, match_, false, revision_, request, faith_);
    if (!command) {
        reject(request, "ui.marriage.search.step_unavailable");
        return;
    }
    const auto first_id = world_->family().next_negotiation_id;
    const auto today = world_->today();
    if (!submit_ || !submit_(*command, request)) {
        reject(request, "ui.marriage.search.failed");
        return;
    }
    pending_.emplace(Pending{std::move(request), std::move(*command), first_id, today});
}

void MarriageDialog::publish(std::shared_ptr<const sim::World> world, const Outcome* outcome) {
    if (!world_ || !world || world->today() < world_->today()) {
        return;
    }
    if (world_ != world) {
        world_ = std::move(world);
        ++revision_;
        if (search_.visible()) {
            return_to_search();
            return;
        }
        if (!pending_ && feedback_.mode() == ui::ActionFeedback::Mode::Review) {
            const MarriageDisplayNames names(loc_, *world_, nullptr, campaign_);
            auto review =
                marriage_review(loc_, *world_, rules_, member_, match_, false, revision_, faith_, &names);
            if (!review || !feedback_.show(std::move(*review))) {
                feedback_.close();
            }
            return;
        }
    }
    if (!pending_ || !outcome || pending_->request != outcome->request ||
        world_->today() <= pending_->submitted) {
        return;
    }
    auto sent = std::move(*pending_);
    pending_.reset();
    // Another house can consume the first free id. Check the actual result, the boundary and
    // the active row before matching the people, payer and terms in marriage_envoy_receipt.
    const auto* row = outcome->applied ? world_->find_family_negotiation(*outcome->applied) : nullptr;
    if (row && row->id >= sent.first_id && row->sent > sent.submitted && world_->today() < row->answer_due) {
        const MarriageDisplayNames names(loc_, *world_, nullptr, campaign_);
        if (const auto receipt = marriage_envoy_receipt(loc_, *world_, sent.command, row->id, &names)) {
            feedback_.accept(sent.request, *receipt);
            return;
        }
    }
    const auto verdict =
        sim::validate(*world_, sent.command, sim::CommandContent{.marriage = &rules_, .faith = faith_});
    if (!verdict) {
        feedback_.reject(sent.request,
                         command_rejection_explanation(loc_, sim::type_of(sent.command), verdict.error()));
    } else {
        reject(sent.request, "ui.marriage.search.failed");
    }
}

}  // namespace pat::game
