#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis/denunciation.hpp"
#include "pat/sim/crisis/plot.hpp"
#include "pat/sim/crisis/plot_ai.hpp"
#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/system.hpp"
#include "pat/sim/visibility.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace pat::sim::crisis {
namespace {

[[nodiscard]] bool contribute(const World& world,
                              std::vector<Command>& orders,
                              const PlotMember& member,
                              const CommandContent& content) {
    const auto& rules = *content.crisis;
    bool pledged = false;
    for (std::size_t slot = 0; slot < kContributionKinds; ++slot) {
        const auto kind = static_cast<Contribution>(slot);
        const auto available = plot_capacity(world, member.dynasty, kind, rules, *content.court);
        const auto share = std::int64_t{available} * rules.balance.stance_ai_contrib_share / 100;
        const auto member_room = std::numeric_limits<std::int16_t>::max() - member.contrib[slot];
        auto points = std::min<std::int64_t>(share, member_room);
        if (kind == Contribution::Money) {
            const auto price = rules.balance.plot_money_per_point_kop;
            points = std::min(points, economy::kMaxPostingKop / price);
        }
        if (points <= 0) {
            continue;
        }
        const auto offered = static_cast<std::int16_t>(points);
        const cmd::ContributeToPlot order{
            member.plot, member.character, kind, offered, contribution_cost(kind, offered, rules.balance)};
        if (validate_plot_command(world, member.dynasty, order, content)) {
            orders.push_back({member.dynasty, order});
            pledged = true;
        }
    }
    return pledged;
}

}  // namespace

std::vector<Command> stance_actions(const World& world,
                                    const CommandContent& content,
                                    const cmd::SetStance& snapshot,
                                    std::int32_t* start_strength_x100) {
    if (start_strength_x100)
        *start_strength_x100 = 0;
    std::vector<Command> orders;
    const auto house = snapshot.dynasty;
    const auto& state = world.crisis();
    const auto& realm = state.realm;
    if (!realm.enabled || (realm.emperor.valid() && !world.is_alive(realm.emperor)) ||
        game::is_player(world, house) || !content.crisis) {
        return orders;
    }
    const auto viewer = is_ai_managed(world, house) ? house : DynastyId{};
    // A vote arriving on the handoff date cannot change yesterday's winning order.
    if (snapshot.stance == Stance::Opportunist) {
        if (!realm.emperor.valid() && world.today() + 1 < realm.interregnum_until) {
            const auto leader = leading_claimant(world, content, viewer);
            const cmd::SupportClaim vote{leader, 1};
            if (leader.valid() && validate_claim(world, house, vote, content)) {
                orders.push_back({house, vote});
            }
        }
        return orders;
    }
    if (!content.court) {
        return orders;
    }
    const auto& rules = *content.crisis;
    if (snapshot.stance == Stance::Loyalist) {
        for (const auto& plot : state.plots) {
            if ((plot.state != PlotState::Forming && plot.state != PlotState::Ready) ||
                !rumour_due(world, plot) || !plot_visible(world, house, plot.id))
                continue;
            const cmd::Denounce report{plot.id, plot.organizer};
            if (validate_report(world, house, report, content)) {
                orders.push_back({house, report});
                break;
            }
        }
        return orders;
    }
    if (snapshot.stance != Stance::Plotter)
        return orders;
    // House capacity is shared. Spend the month's allocation on the first eligible forming plot.
    bool has_commitment = false;
    for (const auto& member : state.members) {
        if (member.dynasty != house)
            continue;
        has_commitment = true;
        const auto* plot = world.find_crisis_plot(member.plot);
        if (plot && plot->state == PlotState::Forming && contribute(world, orders, member, content))
            return orders;
    }
    if (has_commitment)
        return orders;

    const auto organizer = family_acting_head(world, house);
    if (!world.is_alive(organizer)) {
        return orders;
    }
    const auto invite_threshold = rules.balance.plot_accept_threshold * 100;
    for (const Plot& plot : state.plots) {
        const cmd::JoinPlot order{plot.id, house, organizer};
        if (plot_visible(world, house, plot.id) && validate_plot_command(world, house, order, content) &&
            invite_score_x100(world, plot, snapshot, rules, *content.court) >= invite_threshold) {
            orders.push_back({house, order});
            return orders;
        }
    }

    if (realm.phase == 0) {
        return orders;
    }
    CharacterId candidate;
    auto best_score = rules.balance.stance_ai_candidate_min * 100;
    const auto predecessor = viewer.valid() ? throne_predecessor(world) : realm.emperor;
    const auto consider = [&](CharacterId person) {
        const cmd::StartPlot order{PlotKind::ChangeSovereign, person, realm.emperor, organizer};
        if (!validate_plot_command(world, house, order, content))
            return;
        const auto score =
            claim_strength(world, person, predecessor, content, nullptr, nullptr, viewer).strength_x100;
        if (score >= best_score && (!candidate.valid() || score > best_score || person < candidate)) {
            best_score = score;
            candidate = person;
        }
    };
    for (const Claim& claim : state.claims)
        consider(claim.claimant);
    // Only managed plotters can organize around their own adult without a formal claim.
    // The usual validation, public strength and ID tie break apply to both pools.
    if (!candidate.valid() && viewer.valid()) {
        for (const auto person : world.members_of(house)) {
            if (!world.find_crisis_claim(person))
                consider(person);
        }
    }
    if (candidate.valid()) {
        if (start_strength_x100)
            *start_strength_x100 = best_score;
        orders.push_back(
            {house, cmd::StartPlot{PlotKind::ChangeSovereign, candidate, realm.emperor, organizer}});
    }
    return orders;
}

void consider_plot(World& world, TickContext& context, const cmd::SetStance& snapshot) {
    if (!context.content || is_ai_managed(world, snapshot.dynasty)) {
        return;
    }
    for (auto& order : stance_actions(world, *context.content, snapshot)) {
        context.emit(std::move(order));
    }
}

}  // namespace pat::sim::crisis
