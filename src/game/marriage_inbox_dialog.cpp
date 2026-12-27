#include "pat/game/marriage_inbox_dialog.hpp"

#include "pat/game/marriage_view.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <utility>

namespace pat::game {

MarriageInboxDialog::MarriageInboxDialog(ui::DiplomacyWindow& window,
                                         const loc::Localizer& loc,
                                         const sim::MarriageRules& rules,
                                         Submit submit,
                                         const sim::FaithPolicy* faith,
                                         const content::ScenarioDefinition* campaign)
    : window_(window), loc_(loc), rules_(rules), submit_(std::move(submit)), faith_(faith),
      campaign_(campaign) {
    window_.set_handler([this](ui::DiplomacyRequest request) { respond(std::move(request)); });
    window_.set_closed_handler([this](bool completed) { finish(completed ? Exit::Answered : Exit::Back); });
}

MarriageInboxDialog::~MarriageInboxDialog() {
    window_.set_closed_handler({});
    if (visible())
        window_.close();
    window_.set_handler({});
}

void MarriageInboxDialog::set_closed_handler(Closed closed) {
    closed_ = std::move(closed);
}

bool MarriageInboxDialog::visible() const {
    return bool(world_);
}

bool MarriageInboxDialog::open(std::shared_ptr<const sim::World> world, ui::FamilyId member) {
    if (!world || visible() || !member.valid())
        return false;
    const auto actor = sim::game::player_dynasty(*world);
    const sim::CharacterId character(member.value());
    if (!actor.valid() || !world->is_alive(character) ||
        world->characters().dynasty[character.index()] != actor)
        return false;
    const auto* offer = world->family_negotiation_of(character);
    if (!offer || sim::family::negotiation_responder(*offer) != actor)
        return false;

    world_ = std::move(world);
    member_ = member;
    actor_ = actor;
    negotiation_ = offer->id;
    if (refresh())
        return true;
    world_.reset();
    member_ = {};
    return false;
}

bool MarriageInboxDialog::refresh(const std::string& message) {
    ui::DiplomacySnapshot next;
    const MarriageDisplayNames names(loc_, *world_, nullptr, campaign_);
    refresh_marriage_inbox(next, loc_, *world_, rules_, actor_, faith_, negotiation_, &names);
    if (next.inbox.empty()) {
        if (shown_.inbox.empty())
            return false;
        next = shown_;
        // The original terms can still be read after another action removes the offer.
        next.inbox.front().disabled_reason = loc_.format("marriage.inbox.unavailable");
    } else {
        next.inbox_subtitle =
            loc_.format("ui.marriage_inbox.sender", {loc::Arg("house", next.inbox.front().name)});
    }

    if (next.inbox == shown_.inbox && next.inbox_subtitle == shown_.inbox_subtitle)
        return true;

    next.revision = ++revision_;
    if (!window_.show_marriage_offer(next, message))
        return false;
    shown_ = std::move(next);
    return true;
}

void MarriageInboxDialog::respond(ui::DiplomacyRequest request) {
    if (!world_ || answered_ || pending_)
        return;
    auto response = marriage_inbox_response(*world_, rules_, actor_, shown_, request, faith_);
    if (!response) {
        const auto message = loc_.format("marriage.inbox.unavailable");
        const auto rejected = window_.reject(request, message);
        if (rejected)
            refresh(message);
        return;
    }
    pending_ = Pending{request, *response};
    if ((!submit_ || !submit_({actor_, *response}, request)) && pending_ && pending_->request == request) {
        pending_.reset();
        window_.reject(request, loc_.format("ui.marriage_inbox.queue_failed"));
    }
}

void MarriageInboxDialog::publish(std::shared_ptr<const sim::World> world, const Outcome* outcome) {
    if (!visible())
        return;
    if (!world) {
        finish(Exit::Back);
        return;
    }
    world_ = std::move(world);
    if (answered_)
        return;
    if (!pending_) {
        refresh();
        return;
    }
    if (!outcome || outcome->request != pending_->request)
        return;

    const auto response = pending_->response;
    if (outcome->applied && world_->find_family_negotiation(response.negotiation))
        return;  // A receipt cannot precede the snapshot that closed the offer.
    const auto& history = world_->family().outcomes;
    const auto result =
        std::ranges::find(history, response.negotiation, &sim::family::NegotiationOutcome::negotiation);
    const bool matching_result =
        result == history.end() || (result->result == response.result && result->responder == actor_);
    if (outcome->applied && matching_result) {
        ui::DiplomacyReceipt receipt;
        receipt.subtitle = shown_.inbox_subtitle;
        receipt.title = loc_.format(response.result == sim::family::NegotiationResult::Accepted
                                        ? "ui.marriage_inbox.betrothed"
                                        : "ui.marriage_inbox.refused");
        receipt.detail = shown_.inbox.front().summary;
        if (window_.accept(pending_->request, receipt)) {
            answered_ = true;
            pending_.reset();
        }
    } else {
        const auto message =
            outcome->rejection.empty() ? loc_.format("ui.marriage_inbox.rejected") : outcome->rejection;
        if (window_.reject(pending_->request, message)) {
            pending_.reset();
            refresh(message);
        }
    }
}

void MarriageInboxDialog::finish(Exit reason) {
    if (!visible())
        return;
    const auto member = member_;
    reset();
    if (auto notify = closed_)
        notify(reason, member);
}

void MarriageInboxDialog::reset(const sim::MarriageRules* rules) {
    if (rules)
        rules_ = *rules;
    world_.reset();
    member_ = {};
    actor_ = {};
    negotiation_ = 0;
    shown_ = {};
    pending_.reset();
    answered_ = false;
    window_.close();
}

}  // namespace pat::game
