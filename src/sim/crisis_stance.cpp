#include "pat/core/assert.hpp"
#include "pat/sim/calendar.hpp"
#include "pat/sim/court/favor.hpp"
#include "pat/sim/court/parties.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/crisis/plot_ai.hpp"
#include "pat/sim/crisis/stance.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/system.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <numeric>
#include <utility>

#include "crisis_points.hpp"

namespace pat::sim::crisis {
namespace {

bool reviewed_this_month(const World& world, const StanceRow& row) {
    return row.last_review != kNoDate && court_month(row.last_review) == court_month(world.today());
}

Stance choose_stance(const World& world,
                     const CrisisBalance& balance,
                     const StanceRow& row,
                     std::int32_t loyalty_x100) {
    if (world.today() < date_plus_months(row.since, balance.stance_min_months)) {
        return row.stance;
    }
    if (row.stance == Stance::Loyalist && loyalty_x100 >= balance.stance_loyalist_exit * 100) {
        return Stance::Loyalist;
    }
    if (row.stance == Stance::Plotter && loyalty_x100 < balance.stance_plotter_exit * 100) {
        return Stance::Plotter;
    }
    return starting_stance(world, balance, row.dynasty, loyalty_x100);
}

std::int32_t party_term(const World& world,
                        DynastyId dynasty,
                        const CourtRules* court_rules,
                        const CrisisBalance& balance) {
    const auto party = court::party_of(world, dynasty);
    if (!court_rules || party == court::Party::None || !world.is_alive(world.crisis().realm.emperor)) {
        return 0;
    }
    const auto standings = court::party_standing(world, *court_rules, world.crisis().realm.emperor);
    const auto* row = standings.find(party);
    return row ? row->loyalty_term_x100(balance) : 0;
}

class StanceSystem final : public System {
public:
    explicit StanceSystem(std::shared_ptr<const CrisisRules> rules) : rules_(std::move(rules)) {}
    std::string_view name() const override { return "crisis.ai_stance"; }
    Cadence cadence() const override { return Cadence::Daily; }

    void run(World& world, TickContext& context) override {
        std::optional<CharacterId> leader;
        const auto& realm = world.crisis().realm;
        for (const auto& row : world.crisis().stances) {
            if (!is_monthly_slot(row.dynasty.value(), context.date) || reviewed_this_month(world, row)) {
                continue;
            }
            const auto* court_rules = context.content ? context.content->court : nullptr;
            if (const auto snapshot = calculate_stance(world, *rules_, row.dynasty, court_rules)) {
                context.emit(Command{{}, *snapshot});
                consider_plot(world, context, *snapshot);
                // A vote arriving on the handoff date cannot change yesterday's winning order.
                if (snapshot->stance != Stance::Opportunist || realm.emperor.valid() ||
                    context.date + 1 >= realm.interregnum_until || !context.content ||
                    !context.content->crisis || game::is_player(world, row.dynasty)) {
                    continue;
                }
                if (!leader) {
                    leader = leading_claimant(world, *context.content);
                }
                const cmd::SupportClaim vote{*leader, 1};
                if (leader->valid() && validate_claim(world, row.dynasty, vote, *context.content)) {
                    context.emit({row.dynasty, vote});
                }
            }
        }
    }

private:
    std::shared_ptr<const CrisisRules> rules_;
};

}  // namespace

std::optional<cmd::SetStance> calculate_stance(const World& world,
                                               const CrisisRules& rules,
                                               DynastyId dynasty,
                                               const CourtRules* court_rules,
                                               economy::Breakdown* explanation) {
    const auto* row = world.find_crisis_stance(dynasty);
    if (!row || !world.crisis().realm.enabled || !world.exists(dynasty) || world.dynasty_extinct(dynasty)) {
        return std::nullopt;
    }
    const auto& b = rules.balance;
    const auto house = court::household(world, dynasty);
    const auto* favor = world.court_favor_row(dynasty);
    const bool missed =
        favor && favor->short_in(court_month(world.today())) && !reviewed_this_month(world, *row);
    const auto seats = std::min<std::int64_t>(b.stance_offices_cap_x100,
                                              std::int64_t{house.offices} * b.stance_offices_k_x100);
    const std::array<std::int32_t, 8> terms{
        row->loyalty_x100 * (economy::kPermilleOne - b.stance_decay_pm) / economy::kPermilleOne,
        (world.court_favor_x100(dynasty) - court::kDefaultFavorX100) / b.stance_favor_div,
        static_cast<std::int32_t>(seats),
        -100 * b.stance_disgrace_loss * std::min(house.disgraced, b.stance_disgrace_cap),
        missed ? -100 * b.stance_quota_loss : 0,
        -world.crisis_suspicion_x100(dynasty) / b.stance_suspicion_div,
        party_term(world, dynasty, court_rules, b),
        (world.crisis().realm.authority_x100 - kMaxPointsX100 / 2) / b.stance_authority_div,
    };
    const auto total =
        std::clamp(std::accumulate(terms.begin(), terms.end(), 0), -kMaxPointsX100, kMaxPointsX100);
    if (explanation) {
        explanation->begin(16510, economy::Unit::Points, points_raw(total));
        for (std::size_t i = 0; i < terms.size(); ++i) {
            explanation->add_term(
                economy::kRootNode, static_cast<std::uint16_t>(16511 + i), points_raw(terms[i]));
        }
        explanation->add_remainder(economy::kRootNode, 16519);
    }
    return cmd::SetStance{dynasty, choose_stance(world, b, *row, total), total};
}

Stance starting_stance(const World& world,
                       const CrisisBalance& balance,
                       DynastyId dynasty,
                       std::int32_t loyalty_x100) {
    if (loyalty_x100 >= balance.stance_loyalist_enter * 100) {
        return Stance::Loyalist;
    }
    if (loyalty_x100 <= balance.stance_plotter_enter * 100) {
        const auto head = family_acting_head(world, dynasty);
        const bool ambitious =
            world.is_alive(head) && world.characters().ambition[head.index()] >=
                                        core::Fixed32::from_int(balance.stance_plotter_ambition);
        if (ambitious || !world.crisis_claims_of(dynasty).empty()) {
            return Stance::Plotter;
        }
    }
    return Stance::Opportunist;
}

std::unique_ptr<System> make_stance_system(std::shared_ptr<const CrisisRules> rules) {
    return std::make_unique<StanceSystem>(std::move(rules));
}

core::Result<void, CommandError>
validate_realm_command(const World& world, DynastyId actor, const cmd::SetStance& command) {
    using Result = core::Result<void, CommandError>;
    if (actor.valid()) {
        return Result::err({Rejection::NotAuthorized, "stance assignment is system only"});
    }
    if (!world.dynasty_mode() || !world.crisis().realm.enabled || !is_sane_date(world.today())) {
        return Result::err({Rejection::InvalidState, "realm disabled"});
    }
    if (!world.exists(command.dynasty)) {
        return Result::err({Rejection::UnknownEntity, "unknown stance house"});
    }
    if (!is_assignable_stance(command.stance) || command.loyalty_x100 < -kMaxPointsX100 ||
        command.loyalty_x100 > kMaxPointsX100) {
        return Result::err({Rejection::InvalidArgument, "invalid stance or loyalty"});
    }
    if (world.find_crisis_stance(command.dynasty) == nullptr &&
        world.crisis().stances.size() >= kMaxStances) {
        return Result::err({Rejection::InvalidState, "stance table is full"});
    }
    return Result::ok();
}

void apply_realm_command(World& world, const cmd::SetStance& command) {
    const auto* old = world.find_crisis_stance(command.dynasty);
    const auto since = old && old->stance == command.stance ? old->since : world.today();
    PAT_VERIFY(world.set_crisis_stance(
        {command.dynasty, command.stance, command.loyalty_x100, since, world.today()}));
}

}  // namespace pat::sim::crisis
