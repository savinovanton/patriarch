#include "pat/game/crisis_actions.hpp"

#include "pat/game/action_view.hpp"
#include "pat/game/campaign_labels.hpp"
#include "pat/game/event_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/crisis_text.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/world.hpp"

#include <utility>

namespace pat::game {
namespace {
using Action = ui::CrisisAction;
using Order = std::optional<sim::Command>;

Order from_request(const CrisisContext& context, const ui::CrisisRequest& request) {
    const auto& world = context.world;
    const auto actor = context.viewer;
    if (!crisis_player_active(context))
        return {};
    const auto order = [&](sim::CommandPayload payload) -> Order {
        return sim::Command{actor, std::move(payload)};
    };
    const sim::CharacterId person{request.person.value()};
    const sim::DynastyId house{request.house.value()};
    switch (request.action) {
        case Action::PressClaim:
            return order(sim::cmd::PressClaim{person, static_cast<sim::crisis::ClaimBasis>(request.kind), 0});
        case Action::WithdrawClaim:
            return order(sim::cmd::WithdrawClaim{person, 1});
        case Action::SupportClaim: {
            const auto* claim = world.find_crisis_claim(person);
            if (!claim || !sim::crisis::active_claim(world, *claim))
                return {};
            return order(sim::cmd::SupportClaim{person, 1});
        }
        case Action::RemoveSupport:
            return order(sim::cmd::SupportClaim{person, 0});
        case Action::StartPlot: {
            const sim::CharacterId organizer{request.organizer.value()};
            if (!organizer.valid() || organizer != sim::family_acting_head(world, actor))
                return {};
            return order(sim::cmd::StartPlot{sim::crisis::PlotKind::ChangeSovereign,
                                             person,
                                             sim::CharacterId{request.expected_sovereign.value()},
                                             organizer});
        }
        case Action::JoinPlot:
            return order(sim::cmd::JoinPlot{request.plot, actor, person, 0});
        case Action::Invite:
            return order(sim::cmd::JoinPlot{request.plot, house, person, sim::cmd::JoinPlot::kInvite});
        case Action::LeavePlot:
            return order(sim::cmd::LeavePlot{request.plot, person, sim::cmd::LeavePlot::kVoluntary});
        case Action::Contribute:
            return order(sim::cmd::ContributeToPlot{request.plot,
                                                    person,
                                                    static_cast<sim::crisis::Contribution>(request.kind),
                                                    request.points,
                                                    request.cost});
        case Action::Denounce:
            return order(sim::cmd::Denounce{request.plot, house});
        case Action::ExecuteCoup:
            return order(sim::cmd::ExecuteCoup{request.plot});
        case Action::Acknowledge:
            return acknowledge_command(actor, request.sequence);
        case Action::None:
            return {};
    }
    return {};
}
}  // namespace

bool crisis_available(const CrisisContext& context) {
    if (!context.rules.crisis || !context.world.crisis().realm.enabled)
        return false;
    const auto player = sim::game::player_dynasty(context.world);
    return !context.viewer.valid() ||
           (context.world.exists(context.viewer) && (!player.valid() || player == context.viewer));
}

bool crisis_player_active(const CrisisContext& context) {
    return crisis_available(context) && context.viewer.valid();
}

std::string crisis_house(const CrisisContext& ctx, sim::DynastyId id) {
    if (!ctx.world.exists(id))
        return {};
    if (ctx.names.house) {
        auto result = ctx.names.house(id);
        if (!result.empty())
            return result;
    }
    if (ctx.names.campaign) {
        auto result = campaign_house_name(*ctx.names.campaign, ctx.world, id, ctx.loc);
        if (!result.empty())
            return result;
    }
    return house_display_name(ctx.loc, ctx.world, id);
}

ui::CrisisPerson crisis_person(const CrisisContext& ctx, sim::CharacterId id) {
    if (!ctx.world.exists(id))
        return {};
    const auto dynasty = ctx.world.characters().dynasty[id.index()];
    auto name = character_display_name(ctx.loc, ctx.world, id, ctx.names.names, ctx.names.campaign);
    if (name.empty())
        name = ctx.loc.format("chronicle.unknown_person");
    return {family_id(ctx.world, id),
            ui::CrisisHouseId{dynasty.value()},
            std::move(name),
            crisis_house(ctx, dynasty)};
}

ui::Explanation crisis_explanation(const loc::Localizer& loc, const sim::economy::Breakdown& tree) {
    if (tree.empty())
        return {};
    BreakdownTooltip options;
    options.label = [&](const sim::economy::BreakdownNode& node) {
        const auto key = sim::crisis::term_key(node.code);
        return loc.format(key.empty() ? std::string_view{"ui.explain.unknown_term"} : key);
    };
    return breakdown_explanation(loc, tree, options);
}

ui::CrisisControl crisis_control(const CrisisContext& context, ui::CrisisRequest request) {
    ui::CrisisControl result;
    result.request = request;
    const auto command = from_request(context, request);
    if (!command) {
        result.reason = context.loc.format("ui.crisis.unavailable");
        return result;
    }
    if (const auto check = sim::validate(context.world, *command, context.rules); !check) {
        const auto& error = check.error();
        result.reason_code = error.code;
        const auto key = std::string("ui.crisis.refusal.") + 'r' + std::to_string(error.code);
        if (error.code && context.loc.resolves(key))
            result.reason = context.loc.format(key);
        else
            result.reason = command_rejection_explanation(context.loc, sim::type_of(*command), error).label;
        if (result.reason.empty())
            result.reason = context.loc.format("ui.crisis.unavailable");
        if (error.retry_on != sim::kNoDate)
            result.retry_on = format_date(context.loc, error.retry_on);
        return result;
    }
    result.enabled = true;
    return result;
}

std::optional<sim::Command> crisis_order(const CrisisContext& context, const ui::CrisisRequest& request) {
    auto command = from_request(context, request);
    if (command && sim::validate(context.world, *command, context.rules))
        return command;
    return {};
}

}  // namespace pat::game
