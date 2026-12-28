#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis/denunciation.hpp"
#include "pat/sim/crisis/plot.hpp"
#include "pat/sim/crisis/plot_ai.hpp"
#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/system.hpp"
#include "pat/sim/visibility.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace pat::sim::crisis {
namespace {

[[nodiscard]] bool contribute(const World& world,
                              TickContext& context,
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
            context.emit({member.dynasty, order});
            pledged = true;
        }
    }
    return pledged;
}

}  // namespace

void consider_plot(World& world, TickContext& context, const cmd::SetStance& snapshot) {
    const auto house = snapshot.dynasty;
    const auto& state = world.crisis();
    const auto& realm = state.realm;
    const auto* installed = context.content;
    if (!realm.enabled || (realm.emperor.valid() && !world.is_alive(realm.emperor)) ||
        game::is_player(world, house) || !installed || !installed->crisis || !installed->court) {
        return;
    }
    const auto& content = *installed;
    const auto& rules = *content.crisis;
    if (snapshot.stance == Stance::Loyalist) {
        for (const auto& plot : state.plots) {
            if ((plot.state != PlotState::Forming && plot.state != PlotState::Ready) ||
                !rumour_due(world, plot) || !plot_visible(world, house, plot.id))
                continue;
            const cmd::Denounce report{plot.id, plot.organizer};
            if (validate_report(world, house, report, content)) {
                context.emit({house, report});
                break;
            }
        }
        return;
    }
    if (snapshot.stance != Stance::Plotter)
        return;
    // House capacity is shared. Spend the month's allocation on the first eligible forming plot.
    bool has_commitment = false;
    for (const auto& member : state.members) {
        if (member.dynasty != house)
            continue;
        has_commitment = true;
        const auto* plot = world.find_crisis_plot(member.plot);
        if (plot && plot->state == PlotState::Forming && contribute(world, context, member, content))
            return;
    }
    if (has_commitment)
        return;

    const auto organizer = family_acting_head(world, house);
    if (!world.is_alive(organizer)) {
        return;
    }
    const auto invite_threshold = rules.balance.plot_accept_threshold * 100;
    for (const Plot& plot : state.plots) {
        const cmd::JoinPlot order{plot.id, house, organizer};
        if (plot_visible(world, house, plot.id) && validate_plot_command(world, house, order, content) &&
            invite_score_x100(world, plot, snapshot, rules, *content.court) >= invite_threshold) {
            context.emit({house, order});
            return;
        }
    }

    if (realm.phase == 0) {
        return;
    }
    CharacterId candidate;
    auto best_score = rules.balance.stance_ai_candidate_min * 100;
    for (const Claim& claim : state.claims) {
        const cmd::StartPlot order{PlotKind::ChangeSovereign, claim.claimant, realm.emperor, organizer};
        if (!validate_plot_command(world, house, order, content)) {
            continue;
        }
        const auto score = claim_strength(world, claim.claimant, realm.emperor, content).strength_x100;
        // Claims are sorted by ID, which breaks strength ties consistently.
        if (score >= best_score && (!candidate.valid() || score > best_score)) {
            best_score = score;
            candidate = claim.claimant;
        }
    }
    if (candidate.valid()) {
        context.emit({house, cmd::StartPlot{PlotKind::ChangeSovereign, candidate, realm.emperor, organizer}});
    }
}

}  // namespace pat::sim::crisis
