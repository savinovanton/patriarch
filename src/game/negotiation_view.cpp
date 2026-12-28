#include "pat/game/negotiation_view.hpp"

#include "pat/game/marriage_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/marriage_score.hpp"
#include "pat/sim/marriage_text.hpp"

#include <algorithm>
#include <format>
#include <iterator>
#include <ranges>
#include <string_view>
#include <utility>

namespace pat::game {
namespace {

using loc::Arg;
using sim::family::Negotiation;
using sim::family::NegotiationResult;

std::string offer_id(const Negotiation& row) {
    return std::format("marriage:{}", row.id);
}

std::string command_terms(const Negotiation& row) {
    return std::format("{}:{}:{}:{}:{}:{}:{}:{}:{}:{}:{}",
                       row.initiator.value(),
                       row.groom.value(),
                       row.bride.value(),
                       row.groom_house.value(),
                       row.bride_house.value(),
                       row.sent.days(),
                       row.answer_due.days(),
                       row.cost_kop,
                       row.dowry_kop,
                       row.dowry_source.value(),
                       row.dispensation);
}

ui::NegotiationHouse house(const sim::CandidateDisplayNames& names, sim::DynastyId id) {
    return {std::to_string(id.value()), names.house_name(id)};
}

ui::NegotiationPerson
person(const sim::World& world, const sim::CandidateDisplayNames& names, sim::CharacterId id) {
    return {family_id(world, id), names.person_name(id)};
}

bool player_receives(const sim::World& world, const Negotiation& row, sim::DynastyId actor) {
    return actor == sim::family::negotiation_responder(row) && sim::game::is_player(world, actor);
}

std::int64_t days_left(const sim::World& world, const Negotiation& row) {
    return std::max<std::int64_t>(0, static_cast<std::int64_t>(row.answer_due.days()) - world.today().days());
}

std::string reason_text(const loc::Localizer& loc, std::uint16_t reason) {
    auto key = sim::marriage_term_key(reason);
    if (key.empty()) {
        key = sim::marriage_denial_key(static_cast<sim::MarriageDenial>(reason));
    }
    return key.empty() ? std::string{} : loc.format(key);
}

ui::NegotiationReplyOptions reply_options(const loc::Localizer& loc,
                                          const sim::World& world,
                                          const sim::MarriageRules& rules,
                                          const Negotiation& row,
                                          sim::DynastyId actor,
                                          const sim::FaithPolicy* faith) {
    // Queued commands run on the next day. A pending row visible on the due day is too late.
    if (world.today() >= row.answer_due) {
        const auto expired = loc.format("marriage.inbox.expired");
        return {expired, expired};
    }
    const auto disabled_reason = [&](NegotiationResult result) {
        const auto check = sim::validate_marriage_response(world, rules, actor, {row.id, result}, faith);
        if (check.has_value()) {
            return std::string{};
        }
        auto reason = reason_text(loc, check.error().code);
        return reason.empty() ? loc.format("marriage.inbox.unavailable") : std::move(reason);
    };
    return {disabled_reason(NegotiationResult::Accepted), disabled_reason(NegotiationResult::Refused)};
}

ui::NegotiationResult result_view(NegotiationResult result) {
    switch (result) {
        case NegotiationResult::Accepted:
            return ui::NegotiationResult::Accepted;
        case NegotiationResult::Refused:
            return ui::NegotiationResult::Refused;
        case NegotiationResult::Withdrawn:
            return ui::NegotiationResult::Withdrawn;
        case NegotiationResult::Void:
            return ui::NegotiationResult::Void;
    }
    return ui::NegotiationResult::Void;
}

bool scored(const sim::World& world, const sim::family::NegotiationOutcome& row) {
    if (row.result == NegotiationResult::Accepted) {
        // A genuine NPC acceptance can have a zero score and threshold, including all-zero terms.
        return row.score != 0 || row.threshold != 0 ||
               std::ranges::any_of(row.terms, [](std::int32_t points) { return points != 0; }) ||
               !sim::game::is_player(world, row.responder);
    }
    return row.result == NegotiationResult::Refused && row.reason >= sim::marriage_term::kHonorGap &&
           row.reason <= sim::marriage_term::kExternal;
}

ui::Explanation
answer_explanation(const loc::Localizer& loc, const sim::family::NegotiationOutcome& row, bool has_score) {
    const auto label = loc.format(sim::marriage_negotiation_result_key(row.result));
    if (!has_score) {
        ui::Explanation explanation;
        explanation.label = label;
        return explanation;  // A manual or eligibility refusal has no scored reasons.
    }
    sim::economy::Breakdown public_terms;
    constexpr auto scale = core::Fixed32::one_raw;
    public_terms.begin(sim::marriage_term::kAcceptScore,
                       sim::economy::Unit::Points,
                       static_cast<std::int64_t>(row.score) * scale);
    for (std::size_t i = 0; i < row.terms.size(); ++i) {
        const auto term = static_cast<sim::ScoreTerm>(i);
        if (sim::is_public_term(term)) {
            (void)public_terms.add_term(sim::economy::kRootNode,
                                        sim::score_term_code(term),
                                        static_cast<std::int64_t>(row.terms[i]) * scale);
        }
    }
    // Keep the accepted score as the total, without exposing private terms or inventing a remainder.
    BreakdownTooltip options;
    options.label = [&](const auto& node) { return loc.format(sim::marriage_term_key(node.code)); };
    auto explanation = decision_explanation(loc, public_terms, options);
    explanation.label = label;
    return explanation;
}

std::string focused_terms(const loc::Localizer& loc,
                          const sim::World& world,
                          const Negotiation& row,
                          const sim::CandidateDisplayNames& names) {
    auto terms = loc.format("ui.marriage_inbox.betrothal");
    if (world.economy_present()) {
        terms += '\n';
        if (row.dowry_kop > 0) {
            terms += loc.format("ui.marriage_inbox.dowry",
                                {Arg("amount", format_money(loc, row.dowry_kop)),
                                 Arg("house", names.house_name(row.dowry_source))});
        } else {
            terms += loc.format("ui.marriage_inbox.no_dowry");
        }
    }
    if (row.dispensation != 0) {
        terms += '\n';
        terms += loc.format("ui.marriage_inbox.dispensation");
    }
    return terms;
}

ui::IncomingOffer incoming_offer(const loc::Localizer& loc,
                                 const sim::World& world,
                                 const sim::MarriageRules& rules,
                                 const Negotiation& row,
                                 sim::DynastyId actor,
                                 const sim::FaithPolicy* faith,
                                 bool focused,
                                 const sim::CandidateDisplayNames& names) {
    auto sender = house(names, row.initiator);
    ui::IncomingOffer offer;
    offer.id = offer_id(row);
    offer.house = std::move(sender.id);
    offer.name = std::move(sender.name);
    offer.kind = ui::OfferKind::Marriage;
    offer.title = loc.format("marriage.inbox.title");
    offer.summary =
        loc.format("marriage.inbox.pair",
                   {Arg("groom", names.person_name(row.groom)), Arg("bride", names.person_name(row.bride))});
    if (focused) {
        offer.title = offer.summary;
        offer.terms = focused_terms(loc, world, row, names);
        offer.deadline = loc.format(
            "ui.marriage_inbox.deadline",
            {Arg("date", format_date(loc, row.answer_due)),
             Arg("days", loc.format("marriage.inbox.days_left", {Arg("n", days_left(world, row))}))});
    } else {
        const auto dowry = format_money(loc, row.dowry_kop);
        const Arg terms[] = {Arg("pair", offer.summary), Arg("dowry", dowry)};
        offer.terms = loc.format(
            row.dispensation ? "marriage.inbox.terms_with_dispensation" : "marriage.inbox.terms", terms);
        offer.deadline = loc.format("marriage.inbox.days_left", {Arg("n", days_left(world, row))});
    }
    auto replies = reply_options(loc, world, rules, row, actor, faith);
    if (replies.accept_disabled_reason == replies.refuse_disabled_reason) {
        offer.disabled_reason = std::move(replies.accept_disabled_reason);
    } else {
        offer.accept_disabled_reason = std::move(replies.accept_disabled_reason);
        offer.refuse_disabled_reason = std::move(replies.refuse_disabled_reason);
    }
    offer.command_terms = command_terms(row);
    return offer;
}

}  // namespace

ui::NegotiationStateView negotiation_state_view(const loc::Localizer& loc,
                                                const sim::World& world,
                                                const sim::MarriageRules& rules,
                                                sim::DynastyId dynasty,
                                                const sim::FaithPolicy* faith,
                                                const sim::CandidateDisplayNames* display_names) {
    const MarriageDisplayNames defaults(loc, world);
    const auto& names = display_names ? *display_names : defaults;
    ui::NegotiationStateView view;
    view.denials = marriage_denials(loc, sim::can_start_marriage_envoy(world, rules, dynasty));
    view.can_start_new = view.denials.empty();
    for (const auto& row : world.family().negotiations) {
        const auto responder = sim::family::negotiation_responder(row);
        if (row.initiator != dynasty && responder != dynasty) {
            continue;
        }
        auto& pending = view.pending.emplace_back();
        pending.negotiation = row.id;
        pending.groom = person(world, names, row.groom);
        pending.bride = person(world, names, row.bride);
        pending.groom_house = house(names, row.groom_house);
        pending.bride_house = house(names, row.bride_house);
        pending.initiator = row.initiator == row.groom_house ? pending.groom_house : pending.bride_house;
        pending.responder = responder == row.groom_house ? pending.groom_house : pending.bride_house;
        pending.state = loc.format(sim::kMarriageNegotiationPendingKey);
        pending.sent = format_date(loc, row.sent);
        pending.answer_due = format_date(loc, row.answer_due);
        pending.days_left = days_left(world, row);
        pending.cost_kop = row.cost_kop;
        pending.cost = format_money(loc, row.cost_kop);
        if (player_receives(world, row, dynasty)) {
            pending.reply = reply_options(loc, world, rules, row, dynasty, faith);
        }
    }
    for (const auto& row : std::views::reverse(world.family().outcomes)) {
        if (row.initiator != dynasty && row.responder != dynasty) {
            continue;
        }
        auto& outcome = view.last_outcomes.emplace_back();
        outcome.sequence = row.seq;
        outcome.negotiation = row.negotiation;
        outcome.groom = person(world, names, row.groom);
        outcome.bride = person(world, names, row.bride);
        outcome.initiator = house(names, row.initiator);
        outcome.responder = house(names, row.responder);
        outcome.sent = format_date(loc, row.sent);
        outcome.answered = format_date(loc, row.answered);
        outcome.result = result_view(row.result);
        outcome.label = loc.format(sim::marriage_negotiation_result_key(row.result));
        outcome.reason_code = row.reason;
        outcome.reason = reason_text(loc, row.reason);
        const bool has_score = scored(world, row);
        if (has_score) {
            outcome.score = row.score;
            outcome.threshold = row.threshold;
            for (std::size_t i = 0; i < row.terms.size(); ++i) {
                const auto code = sim::score_term_code(static_cast<sim::ScoreTerm>(i));
                outcome.terms.push_back({code, loc.format(sim::marriage_term_key(code)), row.terms[i]});
            }
        }
        if (row.initiator == dynasty && sim::game::is_player(world, dynasty) &&
            !sim::game::is_player(world, row.responder) &&
            (row.result == NegotiationResult::Accepted || row.result == NegotiationResult::Refused)) {
            outcome.answer_explanation = answer_explanation(loc, row, has_score);
        }
    }
    return view;
}

bool refresh_marriage_inbox(ui::DiplomacySnapshot& snapshot,
                            const loc::Localizer& loc,
                            const sim::World& world,
                            const sim::MarriageRules& rules,
                            sim::DynastyId active_house,
                            const sim::FaithPolicy* faith,
                            std::optional<sim::family::NegotiationId> selected,
                            const sim::CandidateDisplayNames* display_names) {
    const MarriageDisplayNames defaults(loc, world);
    const auto& names = display_names ? *display_names : defaults;
    auto inbox = snapshot.inbox;
    std::erase_if(inbox, [](const auto& offer) { return offer.kind == ui::OfferKind::Marriage; });
    for (const auto& row : world.family().negotiations) {
        if ((!selected || row.id == *selected) && player_receives(world, row, active_house)) {
            inbox.push_back(
                incoming_offer(loc, world, rules, row, active_house, faith, selected.has_value(), names));
        }
    }
    if (snapshot.inbox == inbox) {
        return false;
    }
    snapshot.inbox = std::move(inbox);
    return true;
}

std::optional<sim::cmd::RespondMarriage> marriage_inbox_response(const sim::World& world,
                                                                 const sim::MarriageRules& rules,
                                                                 sim::DynastyId active_house,
                                                                 const ui::DiplomacySnapshot& shown,
                                                                 const ui::DiplomacyRequest& request,
                                                                 const sim::FaithPolicy* faith) {
    using ui::DiplomacyAction;
    if (request.revision != shown.revision ||
        (request.action != DiplomacyAction::Accept && request.action != DiplomacyAction::Refuse)) {
        return std::nullopt;
    }
    const auto matches_request = [&](const ui::IncomingOffer& offer) {
        return offer.id == request.offer && offer.house == request.house;
    };
    const auto entry = std::ranges::find_if(shown.inbox, matches_request);
    if (entry == shown.inbox.end() || entry->kind != ui::OfferKind::Marriage ||
        std::find_if(std::next(entry), shown.inbox.end(), matches_request) != shown.inbox.end()) {
        return std::nullopt;
    }
    const bool accepting = request.action == DiplomacyAction::Accept;
    if (!entry->disabled_reason.empty() ||
        !(accepting ? entry->accept_disabled_reason : entry->refuse_disabled_reason).empty()) {
        return std::nullopt;
    }
    const auto row = std::ranges::find_if(world.family().negotiations, [&](const Negotiation& pending) {
        return player_receives(world, pending, active_house) && offer_id(pending) == request.offer;
    });
    if (row == world.family().negotiations.end() || world.today() >= row->answer_due ||
        std::to_string(row->initiator.value()) != request.house ||
        command_terms(*row) != entry->command_terms) {
        return std::nullopt;
    }
    const sim::cmd::RespondMarriage response{
        row->id, accepting ? NegotiationResult::Accepted : NegotiationResult::Refused};
    if (!sim::validate_marriage_response(world, rules, active_house, response, faith).has_value()) {
        return std::nullopt;
    }
    return response;
}

}  // namespace pat::game
