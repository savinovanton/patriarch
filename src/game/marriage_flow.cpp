#include "pat/game/marriage_flow.hpp"

#include "pat/game/action_view.hpp"
#include "pat/game/marriage_view.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/marriage_envoy.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace pat::game {
namespace {

std::optional<sim::Command>
envoy_command(const sim::World& world, ui::FamilyId member, ui::FamilyId match, bool dispensation) {
    const auto actor = sim::game::player_dynasty(world);
    const sim::CharacterId first(member.value());
    const sim::CharacterId second(match.value());
    if (!world.exists(actor) || !world.is_alive(first) || !world.is_alive(second) || first == second ||
        world.characters().dynasty[first.index()] != actor) {
        return std::nullopt;
    }
    // SendMarriageEnvoy resolves the roles, including when the player's member is the bride.
    return sim::Command{actor,
                        sim::cmd::SendMarriageEnvoy{first, second, static_cast<std::uint8_t>(dispensation)}};
}

std::string envoy_action_id(const sim::Command& command, sim::economy::Kopecks cost) {
    const auto& envoy = std::get<sim::cmd::SendMarriageEnvoy>(command.payload);
    return "marriage-envoy:" + std::to_string(command.actor.value()) + "/" +
           std::to_string(envoy.groom.value()) + "/" + std::to_string(envoy.bride.value()) + "/" +
           std::to_string(envoy.dispensation) + "/" + std::to_string(cost);
}

bool needs_answer(const ui::PendingNegotiationView& row) {
    return row.reply &&
           (row.reply->accept_disabled_reason.empty() || row.reply->refuse_disabled_reason.empty());
}

std::optional<ui::FamilyId> player_member(const ui::PendingNegotiationView& row,
                                          const ui::NegotiationHouse& own_house) {
    if (!own_house.id.empty() && row.groom_house.id == own_house.id && row.groom.id.valid()) {
        return row.groom.id;
    }
    if (!own_house.id.empty() && row.bride_house.id == own_house.id && row.bride.id.valid()) {
        return row.bride.id;
    }
    return std::nullopt;
}

}  // namespace

std::optional<ui::ActionReview> marriage_review(const loc::Localizer& loc,
                                                const sim::World& world,
                                                const sim::MarriageRules& rules,
                                                ui::FamilyId member,
                                                ui::FamilyId match,
                                                bool dispensation,
                                                std::uint64_t revision,
                                                const sim::FaithPolicy* faith,
                                                const sim::CandidateDisplayNames* display_names) {
    const auto command = envoy_command(world, member, match, dispensation);
    if (!command) {
        return std::nullopt;
    }
    const auto& envoy = std::get<sim::cmd::SendMarriageEnvoy>(command->payload);
    auto proposal = marriage_proposal_view(loc,
                                           world,
                                           rules,
                                           command->actor,
                                           envoy.groom,
                                           envoy.bride,
                                           dispensation,
                                           faith,
                                           nullptr,
                                           display_names);
    const auto& selected = proposal.groom.id == match ? proposal.groom : proposal.bride;
    const auto& proposer = proposal.groom.id == member ? proposal.groom : proposal.bride;

    ui::ActionReview review;
    review.action_id = envoy_action_id(*command, proposal.cost_kop);
    review.revision = revision;
    review.caption = loc.format("ui.marriage.review.caption");
    review.step = loc.format("ui.marriage.review.step");
    review.heading = loc.format("ui.marriage.review.heading");
    review.subtitle = loc.format("ui.marriage.review.couple",
                                 {loc::Arg("member", proposer.name), loc::Arg("match", selected.name)});
    review.subject_label = loc.format("ui.marriage.review.subject");
    review.initials = selected.initials;
    review.subject = selected.name;
    review.subject_detail = loc.format("ui.age.years", {loc::Arg("n", selected.age)});
    review.subject_house = selected.house;
    review.criterion_one = std::move(proposal.availability_check);
    review.criterion_two = std::move(proposal.kinship_check);
    review.check_first = proposal.free_to_marry;
    review.check_second = proposal.kinship_clear;
    review.note =
        world.economy_present() ? std::move(proposal.dowry_note) : loc.format("ui.marriage_inbox.free");
    review.cost = std::move(proposal.cost);
    review.treasury = std::move(proposal.treasury);
    review.remaining = std::move(proposal.remaining);
    review.back_label = loc.format("ui.marriage.review.back");
    review.confirm_label = loc.format("ui.marriage.review.confirm");
    if (!proposal.can_send) {
        const auto verdict =
            sim::validate(world, *command, sim::CommandContent{.marriage = &rules, .faith = faith});
        const auto error = verdict ? sim::CommandError{sim::Rejection::InvalidState} : verdict.error();
        review.unavailable = command_rejection_explanation(
            loc, sim::type_of(*command), error, proposal.shortage ? &*proposal.shortage : nullptr);
        for (const auto& denial : proposal.denials) {
            if (denial.code != error.code) {
                const bool shortage =
                    proposal.shortage &&
                    denial.code == static_cast<std::uint16_t>(sim::MarriageDenial::InsufficientFunds);
                review.unavailable->lines.push_back(shortage ? proposal.shortage->label : denial.text);
            }
        }
    }
    return review;
}

std::optional<sim::Command> confirm_marriage_review(const sim::World& world,
                                                    const sim::MarriageRules& rules,
                                                    ui::FamilyId member,
                                                    ui::FamilyId match,
                                                    bool dispensation,
                                                    std::uint64_t revision,
                                                    const ui::ActionRequest& request,
                                                    const sim::FaithPolicy* faith) {
    if (request.revision != revision) {
        return std::nullopt;
    }
    auto command = envoy_command(world, member, match, dispensation);
    if (!command) {
        return std::nullopt;
    }
    const auto cost = world.economy_present() ? sim::envoy_cost(rules, dispensation) : 0;
    if (request.action_id != envoy_action_id(*command, cost) ||
        !sim::validate(world, *command, sim::CommandContent{.marriage = &rules, .faith = faith})) {
        return std::nullopt;
    }
    return command;
}

ui::AgendaSnapshot marriage_agenda(const ui::NegotiationStateView& view) {
    ui::AgendaSnapshot snapshot;
    snapshot.items.reserve(std::min(view.pending.size(), ui::kMaxAgendaCards));
    for (const bool attention : {true, false}) {
        for (const auto& pending : view.pending) {
            if (snapshot.items.size() == ui::kMaxAgendaCards) {
                return snapshot;
            }
            if (needs_answer(pending) != attention) {
                continue;
            }

            const bool incoming = pending.reply.has_value();
            const auto& own_house = incoming ? pending.responder : pending.initiator;
            const auto& other_house = incoming ? pending.initiator : pending.responder;
            ui::AgendaItem item;
            item.title_key = incoming ? "marriage.inbox.title" : "ui.marriage.agenda.negotiations";
            item.detail_key = incoming ? "ui.marriage.agenda.incoming" : "ui.marriage.agenda.outgoing";
            item.section = "dynasty";
            item.attention = attention;
            item.chip_key = incoming ? (attention ? "ui.marriage.agenda.answer" : "ui.marriage.agenda.closed")
                                     : "marriage.negotiation.pending";
            item.house = other_house.name;
            item.member = player_member(pending, own_house);
            snapshot.items.push_back(std::move(item));
        }
    }
    // Actual negotiations retain every slot they need. The latest completed NPC reply is quiet history.
    if (snapshot.items.size() < ui::kMaxAgendaCards) {
        const auto reply = std::ranges::find_if(
            view.last_outcomes, [](const auto& outcome) { return outcome.answer_explanation.has_value(); });
        if (reply != view.last_outcomes.end()) {
            ui::AgendaItem item;
            item.title_key = "ui.marriage.agenda.negotiations";
            item.detail_key = "ui.marriage.agenda.outcome";
            item.section = "dynasty";
            item.chip_key = reply->result == ui::NegotiationResult::Accepted ? "marriage.negotiation.accepted"
                                                                             : "marriage.negotiation.refused";
            item.house = reply->responder.name;
            item.tooltip_key = "agenda.marriage." + std::to_string(reply->sequence);
            item.explanation = reply->answer_explanation;
            snapshot.items.push_back(std::move(item));
        }
    }
    return snapshot;
}

}  // namespace pat::game
