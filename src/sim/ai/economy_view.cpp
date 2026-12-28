#include "pat/sim/ai/economy_view.hpp"

#include "pat/sim/ai/budget.hpp"
#include "pat/sim/ai/dynasty_agent.hpp"
#include "pat/sim/ai/tier_period.hpp"
#include "pat/sim/ai/view.hpp"
#include "pat/sim/economy/construction.hpp"
#include "pat/sim/economy/forecast.hpp"
#include "pat/sim/economy/loans.hpp"
#include "pat/sim/economy/policy.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <optional>
#include <tuple>

namespace pat::sim::ai {
namespace {
using economy::Kopecks;
constexpr auto kWealth = GoalKind::GrowWealth;
constexpr auto kOrder = GoalKind::KeepOrder;

struct Study {
    std::uint64_t work = 0;
    bool policy = false;
    bool appointment = false;
    std::size_t projects = 0;
};

// Charge a deterministic upper bound before touching any detailed forecast. A policy affects
// the whole house, so a subset of its provinces must never authorize a higher tax. Only independent
// construction projects rotate when a complete catalogue cannot fit in a normal day's allocation.
Study study(const World& world,
            DynastyId house,
            const AiRules& ai,
            const CommandContent* content,
            const AiView& view) {
    if (!content || !content->economy || !world.exists(house) || !world.economy_present() ||
        !is_ai_managed(world, house) || !world.resolve_account(economy::AccountRef::of(house)))
        return {};

    const auto& fees = ai.budget;
    const auto per_object = static_cast<std::uint64_t>(fees.object_wu);
    const auto filter = [&](std::uint64_t rows) {
        const auto block = static_cast<std::uint64_t>(fees.filter_rows);
        return (rows + block - 1) / block * static_cast<std::uint64_t>(fees.filter_wu);
    };
    const auto& state = world.economy();
    const auto provinces = world.provinces().size();
    const auto holdings = world.provinces_of(house).size();
    const auto people = world.members_of(house).size();
    const auto quota = static_cast<std::uint64_t>(fees.quota_wu);
    auto fixed = pass_overhead(fees) + static_cast<std::uint64_t>(fees.emit_wu) +
                 static_cast<std::uint64_t>(fees.log_wu) * 2;
    // The court reconstructs its staff proposals and optional vacancy before a resumed
    // survey reaches this atomic study. Leave room even when carry is disabled.
    if (const auto* frame = world.find_ai_frame(house);
        frame && frame->planner == PlannerId::Economy && (frame->step & runtime::kSurveyStep) != 0) {
        fixed += view.staff_work();
        if (object_kind(frame->cursor) == ObjKind::Vacancy)
            fixed += view.office_work();
    }
    const auto capacity = quota > fixed ? quota - fixed : 0;
    Study out;
    // The treasury projection inspects all owners. Loans are sparse and include other borrowers.
    out.work = filter(provinces + state.loans.size() + state.quotas.size()) + (holdings + 1U) * per_object +
               static_cast<std::uint64_t>(fees.loan_wu);
    if (out.work > capacity || !holdings)
        return out.work > capacity ? Study{} : out;
    // Each holding gets one baseline, at most one tax change, and every recruit level from
    // normal to the maximum if a quota is outstanding. Do not start a partial dynasty review.
    const auto& recruit = content->economy->recruit;
    const auto forecasts =
        2U + static_cast<std::uint64_t>(std::max(0, recruit.level_count - recruit.default_level));
    const auto policy = holdings * static_cast<std::uint64_t>(fees.tax_wu) * forecasts;
    if (policy <= capacity - out.work) {
        out.policy = true;
        out.work += policy;
    }
    const auto appointment = filter(holdings + provinces + people) + people * per_object;
    if (appointment <= capacity - out.work) {
        out.appointment = true;
        out.work += appointment;
    }
    const auto project = static_cast<std::uint64_t>(fees.construction_wu);
    const auto types = static_cast<std::size_t>(content->economy->buildings.count);
    const auto total = holdings * types;
    out.projects = static_cast<std::size_t>(std::min<std::uint64_t>(total, (capacity - out.work) / project));
    out.work += out.projects * project;
    return out;
}

}  // namespace

EstateChoice estimate_estate(const AiRules& rules,
                             GoalKind goal,
                             CommandPayload command,
                             std::uint64_t key,
                             std::int32_t months,
                             Kopecks gain,
                             Kopecks payment,
                             Kopecks reserve) {
    const auto type = type_of(Command{DynastyId{}, command});
    const auto domain =
        goal == kOrder ? rules.goals.tax_opportunity : payback_opportunity(rules.goals, months);
    Candidate assessment{key,
                         static_cast<std::uint16_t>(type),
                         domain,
                         false,
                         false,
                         {attention_cost(rules.command_costs, type), 0}};
    return {goal, std::move(command), assessment, months, gain, payment, reserve};
}

namespace {

void funding(std::vector<EstateChoice>& out,
             const World& world,
             const economy::LoanRules& loans,
             const AiRules& ai,
             DynastyId house,
             const GoalFacts& facts,
             const economy::TreasuryForecast& forecast) {
    const auto key = object_key(ObjKind::Dynasty, house.value());
    // A projected shortage is not permission to refinance an existing debt or borrow into bankruptcy.
    if (forecast.balance.front() < 0) {
        if (economy::dynasty_debt(world, house) != 0 || loans.bankruptcy_threshold_kop <= 1)
            return;
        const auto amount = std::min({-forecast.balance.front(),
                                      economy::loan_limit(world, loans, house),
                                      loans.bankruptcy_threshold_kop - 1,
                                      economy::kMaxPostingKop});
        if (amount > 0 && economy::check_take_loan(world, loans, house, amount) == economy::LoanStatus::Ok)
            out.push_back(estimate_estate(ai, kWealth, cmd::TakeLoan{amount}, key, 1));
        return;
    }
    if (facts.treasury <= facts.monthly_cost)
        return;
    const auto& debt = world.economy().loans;
    std::optional<std::size_t> first;
    for (std::size_t i = 0; i < debt.size(); ++i) {
        if (debt.borrower[i] != house || debt.principal[i] <= 0)
            continue;
        if (!first ||
            std::tie(debt.due[i], debt.loan_id[i]) < std::tie(debt.due[*first], debt.loan_id[*first]))
            first = i;
    }
    if (!first)
        return;
    const auto id = debt.loan_id[*first];
    const auto amount =
        std::min({debt.principal[*first], facts.treasury - facts.monthly_cost, economy::kMaxPostingKop});
    if (economy::check_repay_loan(world, id, amount) == economy::LoanStatus::Ok)
        out.push_back(
            estimate_estate(ai, kWealth, cmd::RepayLoan{id, amount}, key, 1, 0, amount, facts.monthly_cost));
}

void projects(std::vector<EstateChoice>& out,
              const World& world,
              const economy::EconomyRules& rules,
              const AiRules& ai,
              DynastyId house,
              std::size_t count,
              std::uint32_t turn,
              Kopecks treasury,
              Kopecks reserve) {
    if (!count || treasury < reserve)
        return;
    const auto owned = world.provinces_of(house);
    const auto types = static_cast<std::size_t>(rules.buildings.count);
    const auto total = owned.size() * types;
    // A project is identified by its province. Keep only the best permitted building there.
    // Page boundaries follow whole provinces when at least one full catalogue fits.
    if (count < total && count >= types)
        count -= count % types;
    const auto first = (static_cast<std::uint64_t>(turn) * count) % total;
    std::optional<EstateChoice> best;
    const auto rank = [](const EstateChoice& item) {
        return std::tuple{item.months,
                          -item.monthly_gain,
                          item.payment,
                          std::get<cmd::StartConstruction>(item.order).building};
    };
    for (std::size_t i = 0; i < count; ++i) {
        const auto index = static_cast<std::size_t>((first + i) % total);
        const auto province = owned[index / types];
        const auto building = rules.buildings.defs[index % types].slot;
        const auto check = economy::check_start_construction(world, rules, house, province, building);
        if (check.ok() && check.payer == house && check.cost_kop <= treasury - reserve) {
            const auto income = economy::construction_payback(world, rules, province, building);
            if (income.months > 0) {
                auto item = estimate_estate(ai,
                                            kWealth,
                                            cmd::StartConstruction{province, building},
                                            object_key(ObjKind::Province, province.value()),
                                            income.months,
                                            income.monthly_gain_kop,
                                            check.cost_kop,
                                            reserve);
                if (!best || rank(item) < rank(*best))
                    best = std::move(item);
            }
        }
        if (best && ((index + 1) % types == 0 || i + 1 == count)) {
            out.push_back(std::move(*best));
            best.reset();
        }
    }
}

}  // namespace

std::uint64_t AiView::estate_work() const {
    return study(world_, viewer_, rules_, content_, *this).work;
}

std::vector<EstateChoice> AiView::estate_choices(const GoalFacts& facts) const {
    auto snapshot = facts;
    return survey_estates(snapshot);
}

std::vector<EstateChoice> AiView::survey_estates(GoalFacts& facts) const {
    const auto plan = study(world_, viewer_, rules_, content_, *this);
    if (!plan.work)
        return {};
    std::vector<EstateChoice> out;
    const auto& economy = *content_->economy;
    const economy::StaticPriceSource prices(economy.production);
    const auto forecast = economy::forecast_treasury(
        world_, economy, prices, {}, economy::AccountRef::of(viewer_), content_->court);
    // A new game can have a payroll before its first ledger close.
    facts.monthly_cost = std::max(facts.monthly_cost, monthly_outflow(forecast.monthly_lines));
    funding(out, world_, economy.loans, rules_, viewer_, facts, forecast);
    if (plan.policy)
        append_estate_policies(out, facts);
    if (plan.appointment) {
        if (const auto order = administrator_order()) {
            out.push_back(estimate_estate(
                rules_, kWealth, *order, object_key(ObjKind::Province, order->province.value()), 1));
        }
    }
    const auto row = agent();
    const auto period = row ? tier_period_days(rules_, row->tier) : 1;
    const auto turn = static_cast<std::uint32_t>(today().days() / std::max(period, 1));
    projects(out, world_, economy, rules_, viewer_, plan.projects, turn, facts.treasury, facts.monthly_cost);
    return out;
}
}  // namespace pat::sim::ai
