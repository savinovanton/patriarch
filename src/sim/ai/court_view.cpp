#include "pat/sim/ai/view.hpp"
#include "pat/sim/court/ai.hpp"
#include "pat/sim/court/favor.hpp"
#include "pat/sim/court/payroll.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/court/servants.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/economy/loans.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <tuple>

namespace pat::sim::ai {
std::int32_t AiView::gift_share() const {
    const auto row = agent();
    return row ? rules_.archetypes[static_cast<std::size_t>(row->archetype) - 1].gift_share_pm : 0;
}

economy::Kopecks AiView::emperor_gift() const {
    if (!content_ || !content_->court || !is_ai_managed(world_, viewer_)) {
        return 0;
    }
    const auto& court_rules = *content_->court;
    const auto amount = court::gift_amount(world_, viewer_, court_rules, gift_share());
    if (amount <= 0 ||
        !validate(
            world_, {viewer_, cmd::GiftToEmperor{viewer_, amount}}, *content_, CommandSource::Internal)) {
        return 0;
    }
    // A legal payment can be worthless once the monthly favor allowance is exhausted.
    return court::gift_preview(world_, court_rules, viewer_, amount).total() > 0 ? amount : 0;
}

std::optional<court::PetitionPlan> AiView::office_bid(court::VacancyId vacancy) const {
    if (!content_ || !content_->court || !is_ai_managed(world_, viewer_)) {
        return std::nullopt;
    }
    auto bid = court::suggest_petition(world_, viewer_, *content_, vacancy, gift_share());
    if (!bid || bid->remaining > 0) {
        return std::nullopt;
    }
    return bid;
}

std::uint64_t AiView::office_work() const {
    if (!content_ || !content_->court || !world_.exists(viewer_)) {
        return 0;
    }
    // The E10 shortlist is one atomic quote. Reserve every pair before entering the court.
    const std::uint64_t rows = world_.members_of(viewer_).size();
    const auto& fees = rules_.budget;
    const auto block = static_cast<std::uint64_t>(fees.filter_rows);
    return static_cast<std::uint64_t>(fees.object_wu) +
           ((rows + block - 1) / block) * static_cast<std::uint64_t>(fees.filter_wu) +
           rows * static_cast<std::uint64_t>(fees.office_wu);
}

std::uint64_t AiView::staff_work() const {
    if (!content_ || !content_->court || !world_.exists(viewer_))
        return 0;
    const auto& fees = rules_.budget;
    const std::uint64_t rows =
        world_.court().servants.size() + world_.economy().loans.size() + world_.court().offices.size();
    const auto block = static_cast<std::uint64_t>(fees.filter_rows);
    return ((rows + block - 1) / block) * static_cast<std::uint64_t>(fees.filter_wu) +
           static_cast<std::uint64_t>(fees.object_wu) * content_->court->servants.size() *
               kServantMarketCandidates;
}

std::vector<StaffOrder> AiView::staff_orders() const {
    std::vector<StaffOrder> orders;
    if (!content_ || !content_->court || !is_ai_managed(world_, viewer_) || !world_.economy_present() ||
        world_.dynasty_extinct(viewer_))
        return orders;
    const auto& court_rules = *content_->court;
    if (economy::dynasty_debt(world_, viewer_) > 0)
        return orders;
    const auto& staff = world_.court().servants;
    for (std::size_t i = 0; i < staff.size(); ++i) {
        if (staff.dynasty[i] == viewer_ && staff.arrears[i] > 0)
            return orders;
    }
    const auto wages = court::court_monthly_forecast(world_, court_rules, viewer_).servant_wages_kop;
    const auto funds = world_.treasury(economy::AccountRef::of(viewer_));
    for (const auto& definition : court_rules.servants) {
        const auto role = static_cast<court::ServantRole>(definition.slot);
        const auto current = court::servant_in_role(world_, viewer_, role);
        const auto full =
            world_.court_servants_of(viewer_, role).size() >= static_cast<std::size_t>(definition.slots);
        if (full && (!current || !court::unreliable_servant(court_rules, *current)))
            continue;
        std::optional<MarketCandidate> best;
        std::uint8_t best_index = 0;
        for (std::uint8_t i = 0; i < kServantMarketCandidates; ++i) {
            const auto checked =
                full ? check_servant_replacement(
                           world_, court_rules, content_->servant_names, viewer_, current->id, i)
                     : check_hire(world_, court_rules, content_->servant_names, viewer_, role, i);
            if (!checked.candidate || !checked.denials.empty())
                continue;
            const auto& candidate = *checked.candidate;
            court::Servant prospect;
            prospect.loyalty = candidate.loyalty;
            if (court::unreliable_servant(court_rules, prospect) ||
                court::servant_retired(court_rules, candidate.birth_year, today().year()))
                continue;
            const auto payroll =
                economy::saturating_add(wages - (full ? current->wage_kop : 0), candidate.wage_kop);
            if (funds < economy::saturating_add(candidate.fee_kop, payroll))
                continue;
            if (!best ||
                std::tuple(candidate.skill, candidate.loyalty) > std::tuple(best->skill, best->loyalty)) {
                best = candidate;
                best_index = i;
            }
        }
        if (!best)
            continue;
        const auto payroll = economy::saturating_add(wages - (full ? current->wage_kop : 0), best->wage_kop);
        if (full) {
            if (!validate(
                    world_, {viewer_, cmd::FireServant{current->id}}, *content_, CommandSource::Internal))
                continue;
            orders.push_back(
                {role, best_index, current->id, 0, economy::saturating_add(best->fee_kop, payroll)});
        } else {
            if (!validate(world_,
                          {viewer_, cmd::HireServant{role, best_index}},
                          *content_,
                          CommandSource::Internal))
                continue;
            orders.push_back({role, best_index, 0, best->fee_kop, payroll});
        }
    }
    std::stable_partition(orders.begin(), orders.end(), [](const auto& order) { return order.servant == 0; });
    return orders;
}
}  // namespace pat::sim::ai
