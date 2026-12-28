#include "pat/sim/ai/political_view.hpp"

#include "pat/sim/ai/budget.hpp"
#include "pat/sim/ai/view.hpp"
#include "pat/sim/crisis/plot.hpp"
#include "pat/sim/crisis/plot_ai.hpp"
#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <variant>

namespace pat::sim::ai {
namespace {
constexpr auto kPrepare = GoalKind::PreparePlot;
constexpr auto kProtect = GoalKind::ProtectSelf;
constexpr auto kFavor = GoalKind::GainFavor;

bool can_prepare_own_claim(const World& world, crisis::Stance stance) {
    return world.crisis().realm.phase >= 1 &&
           (stance == crisis::Stance::Plotter || stance == crisis::Stance::Opportunist);
}

struct ClaimProspect {
    cmd::PressClaim order;
    std::int32_t strength_x100 = 0;
};

std::optional<ClaimProspect> own_claim(const World& world,
                                       const cmd::SetStance& position,
                                       const CommandContent& content,
                                       std::int32_t minimum) {
    if (!can_prepare_own_claim(world, position.stance))
        return std::nullopt;
    const auto house = position.dynasty;
    std::optional<ClaimProspect> best;
    for (const auto candidate : world.members_of(house)) {
        if (!crisis::eligible_claimant(world, candidate) || world.find_crisis_claim(candidate))
            continue;
        const auto strength = crisis::claim_strength(
            world, candidate, crisis::throne_predecessor(world), content, nullptr, nullptr, house);
        if (strength.strength_x100 < minimum * 100)
            continue;
        // Check visible grounds before authoritative validation: hidden guard access cannot
        // nominate a force claimant. Ordinary blood and marriage grounds take precedence.
        const std::array grounds{std::pair{crisis::ClaimBasis::Blood, strength.blood},
                                 std::pair{crisis::ClaimBasis::Marriage, strength.marriage},
                                 std::pair{crisis::ClaimBasis::Force, strength.force}};
        for (const auto& [basis, available] : grounds) {
            const cmd::PressClaim order{candidate, basis};
            if (!available || !crisis::validate_claim(world, house, order, content))
                continue;
            if (!best || strength.strength_x100 > best->strength_x100 ||
                (strength.strength_x100 == best->strength_x100 &&
                 candidate.value() < best->order.claimant.value()))
                best = ClaimProspect{order, strength.strength_x100};
            break;
        }
    }
    return best;
}

std::optional<cmd::SetStance>
current_position(const World& world, DynastyId house, const CommandContent* content) {
    if (!content || !content->crisis || !world.crisis().realm.enabled || !is_ai_managed(world, house) ||
        game::is_player(world, house))
        return std::nullopt;
    const auto* row = world.find_crisis_stance(house);
    if (!row)
        return std::nullopt;
    return cmd::SetStance{house, row->stance, row->loyalty_x100};
}

std::optional<cmd::LeavePlot> withdrawal(const World& world, DynastyId house, const CommandContent& content) {
    for (const auto& member : world.crisis().members) {
        if (member.dynasty != house)
            continue;
        const cmd::LeavePlot leave{member.plot, member.character, cmd::LeavePlot::kVoluntary};
        if (crisis::validate_plot_command(world, house, leave, content))
            return leave;
    }
    return std::nullopt;
}

bool strongest_house(const World& world, DynastyId house) {
    if (!world.exists(house) || world.dynasty_extinct(house))
        return false;
    const auto& dynasties = world.dynasties();
    for (std::uint32_t i = 0; i < dynasties.size(); ++i) {
        if (!world.dynasty_extinct(DynastyId(i)) && dynasties.honor[i] > dynasties.honor[house.index()])
            return false;
    }
    return true;
}

}  // namespace

void AiView::political_opportunities(GoalFacts& facts) const {
    const auto position = current_position(world_, viewer_, content_);
    if (!position)
        return;
    if (withdrawal(world_, viewer_, *content_)) {
        facts.protection = true;
        facts.costs[goal_index(kProtect)].ap = attention_cost(rules_.command_costs, CommandType::LeavePlot);
    }
    if (position->stance == crisis::Stance::Loyalist &&
        !crisis::stance_actions(world_, *content_, *position).empty()) {
        facts.service = true;
        auto& price = facts.costs[goal_index(kFavor)];
        const auto report = attention_cost(rules_.command_costs, CommandType::Denounce);
        if (!facts.gift || price.loss > 0)
            price = {report, 0};
    }
    // Both an eligible plot prospect and a lawful own claim can prepare this goal before any plot.
    std::int32_t start_strength = 0;
    if (position->stance == crisis::Stance::Plotter) {
        // Use the ordinary action search, including its registered-claim and invitation priority.
        // Its returned strength was already priced with the same visibility and eligibility gates.
        (void)crisis::stance_actions(world_, *content_, *position, &start_strength);
    }
    if (start_strength > 0) {
        facts.best_claim = std::max(facts.best_claim, start_strength / 100);
    } else if (const auto claim = own_claim(world_, *position, *content_, rules_.goals.claim_strength_min)) {
        facts.best_claim = std::max(facts.best_claim, claim->strength_x100 / 100);
    }
    // A visible plot can still have a viable candidate after a public claim was withdrawn.
    if (position->stance == crisis::Stance::Plotter) {
        for (const auto& plot : world_.crisis().plots) {
            if (!plot_visible(world_, viewer_, plot.id))
                continue;
            const auto value = crisis::claim_strength(world_,
                                                      plot.candidate,
                                                      crisis::throne_predecessor(world_),
                                                      *content_,
                                                      nullptr,
                                                      nullptr,
                                                      viewer_);
            facts.best_claim = std::max(facts.best_claim, value.strength_x100 / 100);
        }
    }
}

std::uint64_t AiView::political_work(GoalKind goal) const {
    const auto position = current_position(world_, viewer_, content_);
    if (!position || (goal == kFavor && position->stance != crisis::Stance::Loyalist) ||
        (goal == kPrepare &&
         (position->stance == crisis::Stance::Loyalist ||
          (position->stance == crisis::Stance::Plotter && world_.crisis().realm.phase == 0))))
        return 0;
    const auto& budget = rules_.budget;
    const auto& state = world_.crisis();
    const auto visible = std::ranges::count_if(state.plots, [&](const auto& plot) {
        return goal == kProtect ? plot_insider(world_, viewer_, plot.id)
                                : plot_visible(world_, viewer_, plot.id);
    });
    const auto count = static_cast<std::uint64_t>(visible);
    // Hidden plots must not alter either the answer or the point at which the pass suspends.
    const auto claims = goal == kPrepare ? state.claims.size() : 0U;
    const auto prospects = goal == kPrepare && can_prepare_own_claim(world_, position->stance)
                               ? world_.members_of(viewer_).size()
                               : 0U;
    return (count + 1U) * static_cast<std::uint64_t>(budget.object_wu) +
           (count + claims + prospects) * static_cast<std::uint64_t>(budget.plot_wu);
}

std::vector<PoliticalChoice> AiView::political_actions(GoalKind goal) const {
    std::vector<PoliticalChoice> result;
    const auto position = current_position(world_, viewer_, content_);
    if (!position)
        return result;
    const auto add = [&](Command order,
                         std::uint64_t key,
                         std::int32_t value,
                         bool risk,
                         bool targets_player,
                         economy::Kopecks payment,
                         bool commitment) {
        const auto tag = type_of(order);
        const auto ap = attention_cost(rules_.command_costs, tag);
        result.push_back(
            {std::move(order.payload),
             Candidate{key, static_cast<std::uint16_t>(tag), value, risk, targets_player, {ap, payment}},
             commitment});
    };
    if (goal == kProtect) {
        if (const auto order = withdrawal(world_, viewer_, *content_)) {
            add({viewer_, *order},
                object_key(ObjKind::Plot, order->plot),
                rules_.goals.protection_available,
                false,
                false,
                0,
                false);
        }
        return result;
    }
    if ((goal != kPrepare && goal != kFavor) ||
        (goal == kFavor) != (position->stance == crisis::Stance::Loyalist) ||
        (goal == kPrepare && position->stance == crisis::Stance::Plotter && world_.crisis().realm.phase == 0))
        return result;
    std::int32_t start_strength = 0;
    auto choices = crisis::stance_actions(world_, *content_, *position, &start_strength);
    if (choices.empty()) {
        if (goal == kPrepare) {
            if (const auto claim = own_claim(world_, *position, *content_, rules_.goals.claim_strength_min)) {
                add({viewer_, claim->order},
                    object_key(ObjKind::Claim, claim->order.claimant.value()),
                    claim->strength_x100 / 10,
                    true,
                    game::is_player(world_, world_.crisis().realm.throne_house),
                    0,
                    true);
            }
        }
        return result;
    }

    const auto& level = rules_.difficulty[static_cast<std::size_t>(difficulty()) - 1];
    const auto& realm = world_.crisis().realm;
    const bool player_crown = game::is_player(world_, realm.throne_house);
    const auto& payload = choices.front().payload;
    if (const auto* report = std::get_if<cmd::Denounce>(&payload)) {
        const auto row = agent();
        if (!row)
            return result;
        const auto& kind = rules_.archetypes[static_cast<std::size_t>(row->archetype) - 1];
        const auto value = economy::mul_permille(rules_.goals.favor_service, kind.denounce_bias_pm);
        const bool against_player = game::is_player(world_, report->accused);
        const auto key = object_key(ObjKind::Plot, report->plot);
        add(std::move(choices.front()),
            key,
            static_cast<std::int32_t>(economy::mul_permille(value, level.aggression_pm)),
            false,
            against_player,
            0,
            false);
    } else if (const auto* support = std::get_if<cmd::SupportClaim>(&payload)) {
        const auto claimant = support->claimant;
        const auto& people = world_.characters();
        const auto house = people.dynasty[claimant.index()];
        bool coalition = false;
        bool against_player = false;
        for (const auto& claim : world_.crisis().claims) {
            if (claim.house != house && crisis::active_claim(world_, claim)) {
                coalition |= strongest_house(world_, claim.house);
                against_player |= game::is_player(world_, claim.house);
            }
        }
        const auto value = crisis::claim_strength(
            world_, claimant, crisis::throne_predecessor(world_), *content_, nullptr, nullptr, viewer_);
        const auto factor = coalition ? level.coalition_pm : economy::kPermilleOne;
        add(std::move(choices.front()),
            object_key(ObjKind::Claim, claimant.value()),
            static_cast<std::int32_t>(economy::mul_permille(value.strength_x100 / 10, factor)),
            false,
            against_player,
            0,
            false);
    } else if (const auto* start = std::get_if<cmd::StartPlot>(&payload)) {
        const auto claimant = start->candidate;
        // A prospect is a person, not a formal claim. Keep a resumed order and its commitment
        // attached to the existing person without relying on a claim that was never registered.
        const auto kind = world_.find_crisis_claim(claimant) ? ObjKind::Claim : ObjKind::Person;
        add(std::move(choices.front()),
            object_key(kind, claimant.value()),
            start_strength / 10,
            true,
            player_crown,
            0,
            true);
    } else if (const auto* invitation = std::get_if<cmd::JoinPlot>(&payload)) {
        const auto key = object_key(ObjKind::Plot, invitation->plot);
        add(std::move(choices.front()), key, economy::kPermilleOne, true, player_crown, 0, true);
    } else if (std::holds_alternative<cmd::ContributeToPlot>(payload) &&
               !cooling_down(kPrepare, object_key(ObjKind::Dynasty, viewer_.value()))) {
        // One goal authorizes one order. E12 has already capped each offer at the month's share.
        // Choose the largest contribution, preferring the lower cash cost for equal strength.
        auto* best = &choices.front();
        for (auto& choice : choices) {
            const auto& a = std::get<cmd::ContributeToPlot>(choice.payload);
            const auto& b = std::get<cmd::ContributeToPlot>(best->payload);
            if (a.points > b.points || (a.points == b.points && a.money_kop < b.money_kop))
                best = &choice;
        }
        const auto pledge = std::get<cmd::ContributeToPlot>(best->payload);
        add(std::move(*best),
            object_key(ObjKind::Plot, pledge.plot),
            economy::kPermilleOne,
            true,
            player_crown,
            pledge.money_kop,
            true);
    }
    return result;
}
}  // namespace pat::sim::ai
