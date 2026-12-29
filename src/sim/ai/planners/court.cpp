#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/court_planner.hpp"
#include "pat/sim/court/ai.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace pat::sim::ai::runtime {
namespace {
constexpr auto kOffice = GoalKind::GainOffice;
constexpr auto kFavor = GoalKind::GainFavor;
constexpr auto kPetition = CommandType::PetitionForOffice;
constexpr auto kGift = CommandType::GiftToEmperor;
constexpr auto kSlot = static_cast<std::size_t>(PlannerId::Court) - 1;
// Court market offers occupy a separate namespace from diplomatic offer ids.
constexpr std::uint32_t kStaffOffer = 0x8000'0000U;

std::uint64_t staff_key(court::ServantRole role) {
    return object_key(ObjKind::Offer, kStaffOffer | static_cast<std::uint8_t>(role));
}

Plan quoted_staff(const AiRules& rules, const StaffOrder& order) {
    const auto tag = order.servant ? CommandType::FireServant : CommandType::HireServant;
    Candidate candidate{staff_key(order.role),
                        static_cast<std::uint16_t>(tag),
                        rules.goals.favor_service,
                        false,
                        false,
                        {attention_cost(rules.command_costs, tag), order.fee}};
    Plan plan{order.servant ? CommandPayload{cmd::FireServant{order.servant}}
                            : CommandPayload{cmd::HireServant{order.role, order.index}},
              false,
              candidate};
    plan.payment = order.fee;
    plan.reserve = order.reserve;
    return plan;
}

void seek_staff(PassContext& context, GoalFacts& facts) {
    if (!context.allows(kFavor))
        return;
    const auto cost = context.view.staff_work();
    // Staff is a bounded fallback. Preserve the completed family/office choices when this pass
    // has no room for its atomic quote, rather than borrowing their suspended-frame fields.
    if (!cost || !context.wu.try_spend(cost))
        return;
    bool first = true;
    for (const auto& order : context.view.staff_orders()) {
        auto plan = quoted_staff(context.rules, order);
        const auto& candidate = *plan.assessment;
        if (context.cooling_down(kFavor, candidate.object) || candidate.cost.ap > context.out.available())
            continue;
        facts.service = true;
        if (first && !facts.gift) {
            facts.costs[goal_index(kFavor)] = candidate.cost;
            first = false;
        }
        context.quotes.push_back(std::move(plan));
    }
}

Candidate petition(const AiRules& rules, const court::PetitionPlan& bid) {
    return {object_key(ObjKind::Vacancy, bid.order.vacancy),
            static_cast<std::uint16_t>(kPetition),
            office_opportunity(rules.goals, bid.score),
            false,
            false,
            {attention_cost(rules.command_costs, kPetition), bid.order.gift_kop}};
}

std::optional<Candidate> patronage(const AiView& view) {
    const auto amount = view.emperor_gift();
    if (amount <= 0)
        return std::nullopt;
    const auto& rules = view.ai_rules();
    return Candidate{object_key(ObjKind::Dynasty, view.viewer().value()),
                     static_cast<std::uint16_t>(kGift),
                     rules.goals.favor_gift,
                     false,
                     false,
                     {attention_cost(rules.command_costs, kGift), amount}};
}

LogEntry petition_detail(const court::PetitionPlan& bid) {
    // The primary receipt identifies the opening and explains the choice. This adjacent record
    // names the actual person and the quoted backing even after the vacancy disappears.
    LogEntry row;
    row.outcome = Outcome::Held;
    row.reason = 150;
    row.object = object_key(ObjKind::Person, bid.order.candidate.value());
    row.utility = std::clamp(bid.score, -kMaxUtility, kMaxUtility);
    const auto gift =
        std::min<economy::Kopecks>(bid.order.gift_kop, std::numeric_limits<std::int32_t>::max());
    row.top = {TopTerm{term::kPetitionGap, bid.gap},
               TopTerm{term::kPetitionGift, static_cast<std::int32_t>(gift)},
               TopTerm{term::kPetitionInfluence, bid.order.influence_x100}};
    std::ranges::sort(row.top, [](const auto& a, const auto& b) {
        return a.value != b.value ? a.value > b.value : a.code < b.code;
    });
    return row;
}

Plan quoted_bid(const AiRules& rules, const court::PetitionPlan& bid) {
    return Plan{bid.order, true, petition(rules, bid), petition_detail(bid)};
}

bool quote_seat(PassContext& context, GoalFacts& facts, court::VacancyId id) {
    const auto bid = context.view.office_bid(id);
    if (!bid)
        return false;

    // A legal petition may still have no utility. Only let a bid that can actually
    // enter the shortlist end the search, including on a resumed court survey.
    auto plan = quoted_bid(context.rules, *bid);
    const auto& candidate = *plan.assessment;
    auto proposed = facts;
    proposed.best_office = bid->score;
    proposed.costs[goal_index(kOffice)] = candidate.cost;
    const auto utility = rate_goal(context, kOffice, proposed);
    const bool committed = context.commitment.goal == static_cast<std::uint8_t>(kOffice);
    if (!admits_goal(context, kOffice, utility, committed) ||
        candidate_score(context.decision_rules(), utility.net, candidate) <= 0)
        return false;

    facts = proposed;
    context.shortlist[kSlot] = candidate;
    context.quotes.push_back(std::move(plan));
    return true;
}

StepResult seek_office(PassContext& context, PlanFrame& frame, GoalFacts& facts) {
    auto& choice = context.shortlist[kSlot];
    choice.reset();
    if (!context.allows(kOffice) ||
        context.out.available() < attention_cost(context.rules.command_costs, kPetition))
        return StepResult::Nothing;
    const auto cost = context.view.office_work();
    if (!cost)
        return StepResult::Nothing;
    const auto seats = context.view.vacancies();
    const auto limit = std::min(seats.size(), context.candidate_limit(court::kMaxVacancies));
    for (std::size_t i = 0; i < limit; ++i) {
        const auto& seat = seats[i];
        const auto key = object_key(ObjKind::Vacancy, seat.id);
        if (key <= frame.cursor || seat.opened > context.view.today() ||
            seat.decide_by <= context.view.today() || context.cooling_down(kOffice, key))
            continue;
        if (!context.wu.try_spend(cost))
            return StepResult::NeedMoreBudget;
        frame.cursor = key;
        if (quote_seat(context, facts, seat.id))
            return StepResult::Done;
    }
    return StepResult::Nothing;
}
}  // namespace

std::span<const GoalKind> CourtPlanner::goals() const {
    static constexpr std::array supported{kOffice, kFavor};
    return supported;
}

StepResult CourtPlanner::survey(PassContext& context, GoalFacts& facts, PlanFrame& frame) {
    const bool restoring = frame.planner > id();
    // A later survey owns the frame. Requote the saved vacancy, if any, then rebuild
    // service opportunities from today's market even if the seat was filled in the meantime.
    auto result = StepResult::Nothing;
    if (!restoring) {
        result = seek_office(context, frame, facts);
    } else if (object_kind(frame.cursor) == ObjKind::Vacancy &&
               !context.cooling_down(kOffice, frame.cursor)) {
        if (!context.wu.try_spend(context.view.office_work()))
            return StepResult::NeedMoreBudget;
        if (quote_seat(context, facts, object_id(frame.cursor)))
            result = StepResult::Done;
    }
    if (result == StepResult::NeedMoreBudget) {
        // The court accepts its first competitive opening. Until then the best-key slot is
        // free to retain the completed family choice across a suspended court query.
        frame.planner = id();
        frame.goals[0] = static_cast<std::uint8_t>(kOffice);
        frame.step = kSurveyStep;
        if (const auto& family = context.shortlist[static_cast<std::size_t>(PlannerId::Dynasty) - 1]) {
            frame.best_key = family->object;
            frame.best_tag = family->tag;
        } else {
            frame.best_key = 0;
            frame.best_tag = 0;
        }
    } else {
        const auto gift_key = object_key(ObjKind::Dynasty, context.view.viewer().value());
        if (context.cooling_down(kFavor, gift_key)) {
            facts.gift = false;
            facts.costs[goal_index(kFavor)] = {};
        }
        seek_staff(context, facts);
        if (!restoring)
            finish_survey(frame);
    }
    return result;
}

StepResult CourtPlanner::step(PassContext& context, GoalKind goal, PlanFrame& frame) {
    if (goal == kFavor) {
        const auto key = object_key(ObjKind::Dynasty, context.view.viewer().value());
        const auto cost = static_cast<std::uint32_t>(context.rules.budget.object_wu);
        if (!context.cooling_down(goal, key)) {
            if (!consider(context, goal, frame, key, cost, [&] { return patronage(context.view); }))
                return StepResult::NeedMoreBudget;
            if (frame.best_key == key)
                return StepResult::Done;
        }
        if (frame.started < context.view.today() &&
            std::ranges::none_of(
                context.quotes,
                [](const auto& quote) {
                    return quote.assessment && object_kind(quote.assessment->object) == ObjKind::Offer &&
                           (object_id(quote.assessment->object) & kStaffOffer) != 0;
                })) {
            if (!context.wu.try_spend(context.view.staff_work()))
                return StepResult::NeedMoreBudget;
            for (const auto& order : context.view.staff_orders())
                context.quotes.push_back(quoted_staff(context.rules, order));
        }
        for (const auto& quote : context.quotes) {
            if (!quote.assessment)
                continue;
            const auto candidate = *quote.assessment;
            if (object_kind(candidate.object) != ObjKind::Offer ||
                (object_id(candidate.object) & kStaffOffer) == 0)
                continue;
            if (!consider(
                    context, goal, frame, candidate.object, 0, [&] { return std::optional{candidate}; }))
                return StepResult::NeedMoreBudget;
            if (frame.best_key == candidate.object)
                return StepResult::Done;
        }
        return StepResult::Nothing;
    }
    if (goal != kOffice)
        return StepResult::Nothing;
    if (frame.best_key) {
        if (frame.best_tag != static_cast<std::uint16_t>(kPetition) ||
            context.quoted(frame.best_key, kPetition)) {
            return StepResult::Nothing;
        }
        // The previous tick ran out of budget before emission. No earlier quote is binding.
        if (!context.wu.try_spend(context.view.office_work()))
            return StepResult::NeedMoreBudget;
        if (auto plan = materialize(context.view, goal, frame.best_key, kPetition)) {
            context.quotes.push_back(std::move(*plan));
            return StepResult::Done;
        }
        frame.best_key = 0;
        frame.best_tag = 0;
        frame.best_score = 0;
        return StepResult::Nothing;
    }
    const auto& choice = context.shortlist[kSlot];
    if (!choice && frame.started < context.view.today()) {
        // The other goal could have used the last units of the previous day.
        auto facts = context.view.goal_facts();
        const auto result = seek_office(context, frame, facts);
        if (result != StepResult::Done)
            return result;
        context.ratings[goal_index(kOffice)] = rate_goal(context, kOffice, facts);
        frame.cursor = 0;
    }
    if (!choice)
        return StepResult::Nothing;
    return consider(context, goal, frame, choice->object, 0, [&] { return choice; })
               ? StepResult::Done
               : StepResult::NeedMoreBudget;
}

std::optional<Plan>
CourtPlanner::materialize(const AiView& view, GoalKind goal, std::uint64_t object, CommandType tag) const {
    if (goal == kOffice && tag == kPetition && object_kind(object) == ObjKind::Vacancy) {
        if (const auto bid = view.office_bid(object_id(object))) {
            return quoted_bid(view.ai_rules(), *bid);
        }
    }
    if (goal == kFavor && tag == kGift && object == object_key(ObjKind::Dynasty, view.viewer().value())) {
        if (const auto gift = patronage(view)) {
            return Plan{cmd::GiftToEmperor{view.viewer(), gift->cost.loss}, false, *gift};
        }
    }
    if (goal == kFavor && object_kind(object) == ObjKind::Offer &&
        (tag == CommandType::HireServant || tag == CommandType::FireServant)) {
        const auto slot = object_id(object) ^ kStaffOffer;
        if (slot >= 1 && slot <= court::kLastServantRole) {
            for (const auto& order : view.staff_orders()) {
                if (staff_key(order.role) == object) {
                    auto plan = quoted_staff(view.ai_rules(), order);
                    if (plan.assessment->tag == static_cast<std::uint16_t>(tag))
                        return plan;
                }
            }
        }
    }
    return std::nullopt;
}
}  // namespace pat::sim::ai::runtime
