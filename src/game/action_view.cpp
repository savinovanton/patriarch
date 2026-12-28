#include "pat/game/action_view.hpp"

#include "pat/game/marriage_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/court_text.hpp"
#include "pat/sim/marriage_check.hpp"
#include "pat/sim/relations_commands.hpp"
#include "pat/sim/religion/text.hpp"
#include "pat/sim/succession_commands.hpp"

#include <utility>

namespace pat::game {
namespace {

std::string_view rejection_key(sim::Rejection reason) {
    switch (reason) {
        case sim::Rejection::UnknownEntity:
            return "ui.reason.unknown_entity";
        case sim::Rejection::NotAuthorized:
            return "ui.reason.not_authorized";
        case sim::Rejection::InvalidArgument:
            return "ui.reason.invalid_argument";
        case sim::Rejection::InvalidState:
            return "ui.reason.invalid_state";
        case sim::Rejection::None:
            break;
    }
    return "ui.reason.unavailable";
}

std::string_view domain_key(sim::CommandType command, std::uint16_t code) {
    if (code == 0) {
        return {};
    }
    using Type = sim::CommandType;
    switch (command) {
        case Type::SendMarriageEnvoy:
        case Type::WithdrawMarriageEnvoy:
        case Type::RespondMarriage:
            return sim::marriage_denial_key(static_cast<sim::MarriageDenial>(code));
        case Type::SetHeir:
        case Type::ChangeSuccessionLaw:
            return sim::succession_denial_key(static_cast<sim::SuccessionDenial>(code));
        case Type::AssignOffice:
        case Type::ResignOffice:
        case Type::DismissOffice:
        case Type::HireServant:
        case Type::FireServant:
        case Type::PetitionForOffice:
        case Type::WithdrawPetition:
        case Type::GiftToEmperor:
            return sim::court_denial_key(static_cast<sim::CourtDenial>(code));
        case Type::MediateFeud:
        case Type::GiftToMember:
            return std::in_range<std::uint8_t>(code)
                       ? sim::feud_denial_key(static_cast<sim::FeudDenial>(code))
                       : std::string_view{};
        case Type::SetFaithStance:
        case Type::DonateToChurch:
            return sim::religion::text_key(sim::religion::kDenialTexts, code);
        default:
            return {};
    }
}

}  // namespace

ui::Explanation command_rejection_explanation(const loc::Localizer& loc,
                                              sim::CommandType command,
                                              const sim::CommandError& error,
                                              const ui::Explanation* shortage) {
    ui::Explanation reason;
    const auto key = domain_key(command, error.code);
    if (shortage && command == sim::CommandType::SendMarriageEnvoy &&
        error.code == static_cast<std::uint16_t>(sim::MarriageDenial::InsufficientFunds)) {
        reason = *shortage;
    } else {
        // A delayed rejection carries a code but no template arguments. Only the live
        // preview can populate thresholds, ages or remaining days from the matching snapshot.
        if (key.empty() || !loc.resolves(key) || !loc.format_to(reason.label, key).ok())
            reason.label = loc.format(rejection_key(error.reason));
    }
    reason.tone = ui::TipTone::Warning;
    if (error.retry_on != sim::kNoDate) {
        reason.lines.push_back(
            loc.format("ui.reason.retry_on", {loc::Arg("date", format_date(loc, error.retry_on))}));
    }
    return reason;
}

std::optional<ui::ActionReceipt> marriage_envoy_receipt(const loc::Localizer& loc,
                                                        const sim::World& world,
                                                        const sim::Command& command,
                                                        sim::family::NegotiationId expected_id,
                                                        const sim::CandidateDisplayNames* display_names) {
    const auto* envoy = std::get_if<sim::cmd::SendMarriageEnvoy>(&command.payload);
    const auto* row = world.find_family_negotiation(expected_id);
    if (!envoy || !row || row->state != sim::family::NegotiationState::Pending || !command.actor.valid() ||
        row->initiator != command.actor || envoy->groom == envoy->bride ||
        world.family_negotiation_of(envoy->groom) != row ||
        world.family_negotiation_of(envoy->bride) != row || row->dispensation != envoy->dispensation) {
        return std::nullopt;
    }

    const auto account = sim::economy::AccountRef::of(row->initiator);
    const MarriageDisplayNames defaults(loc, world);
    const auto& names = display_names ? *display_names : defaults;
    return ui::ActionReceipt{
        loc.format("ui.action.envoy.sent"),
        loc.format("ui.action.envoy.couple",
                   {loc::Arg("groom", names.person_name(row->groom)),
                    loc::Arg("bride", names.person_name(row->bride))}),
        world.economy_present()
            ? loc.format("ui.action.envoy.payment",
                         {loc::Arg("paid", format_money(loc, row->cost_kop)),
                          loc::Arg("remaining", format_money(loc, world.treasury(account)))})
            : loc.format("ui.marriage_inbox.no_payment"),
        loc.format("marriage.negotiation.pending")};
}

}  // namespace pat::game
