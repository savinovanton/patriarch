#include "pat/game/court_spending_view.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/court/parties.hpp"
#include "pat/sim/court/petition.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/influence_rules.hpp"
#include "pat/sim/world.hpp"
#include "pat/ui/character_snapshot.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>

#include "court_detail.hpp"

namespace pat::game {
namespace {

sim::cmd::PetitionForOffice draft(const ui::CourtSelection& selected) {
    return {selected.vacancy,
            sim::CharacterId{selected.candidate.value()},
            selected.gift_kop,
            selected.party ? sim::court::kPetitionParty : std::uint8_t{0},
            selected.influence_x100};
}

bool current_seat(const CourtContext& ctx, const ui::CourtSelection& selected) {
    const auto* vacancy = ctx.world.find_court_vacancy(selected.vacancy);
    return vacancy && vacancy->type == selected.office;
}

ui::CourtBackingView backing(const CourtContext& ctx, const ui::CourtSelection& selection) {
    const auto& world = ctx.world;
    const auto& rules = *ctx.rules.court;
    ui::CourtBackingView result;
    result.gift_kop = selection.gift_kop;
    result.max_gift_kop = rules.balance.gift_max_kop;
    result.gift_unit_kop = rules.balance.gift_unit_kop;
    result.treasury_kop = world.treasury(sim::economy::AccountRef::of(ctx.viewer));
    if (selection.gift_kop > 0) {
        result.shortage_kop =
            std::max<std::int64_t>(0, sim::economy::saturating_sub(selection.gift_kop, result.treasury_kop));
    }
    const auto code = sim::court::party_support_denial(world, rules, ctx.viewer);
    result.party_available = code == sim::CourtDenial::None;
    result.cooldown_days = sim::court::party_support_days_left(world, rules, ctx.viewer);
    if (!result.party_available)
        result.party_refusal = court_denials(ctx, {{code}}).front().text;
    result.influence_balance_x100 = world.influence_x100(ctx.viewer);
    result.influence_missing_x100 =
        sim::influence_shortfall(result.influence_balance_x100, selection.influence_x100);
    result.spending = petition_review(sim::influence_rules(ctx.rules), result.influence_balance_x100);
    for (std::size_t i = 0; i < result.spending.steps.size(); ++i) {
        auto& step = result.spending.steps[i];
        if (step.influence_x100 == selection.influence_x100)
            result.spending.selected = i;
        if (!step.available)
            step.denial = ctx.loc.format(sim::court_denial_key(sim::CourtDenial::InfluenceTooLow));
    }
    return result;
}

ui::CourtCandidateView candidate_row(const CourtContext& ctx,
                                     const sim::OfficeDef& office,
                                     const sim::court::Vacancy& vacancy,
                                     sim::CharacterId id,
                                     ui::FamilyId selected) {
    ui::CourtCandidateView row;
    const auto& people = ctx.world.characters();
    row.character = court_detail::person(ctx, id);
    row.selected = row.character.id == selected;
    row.age = sim::age_years(people.birth_date[id.index()], ctx.world.today());
    static_assert(ui::kSkillCount == sim::kCourtSkillCount);
    for (std::size_t i = 0; i < ui::kSkillCount; ++i) {
        const auto minimum = office.requirements.min_skill[i];
        if (minimum || office.skill_weights[i])
            row.skills.push_back(
                {ctx.loc.format(ui::kSkillKeys[i]), people.skills[id.index()][i].floor_int(), minimum});
    }
    sim::OfficeDenials reasons;
    row.eligible =
        sim::court::appointment_eligibility(ctx.world,
                                            *ctx.rules.court,
                                            office,
                                            vacancy.locus,
                                            id,
                                            false,
                                            ctx.rules.traits,
                                            ctx.viewer,
                                            &reasons) == sim::court::AppointmentEligibility::Regular;
    row.denials = court_denials(ctx, reasons);
    return row;
}

}  // namespace

std::optional<sim::Command> court_petition_order(const CourtContext& ctx,
                                                 const ui::CourtSelection& selection) {
    if (!court_available(ctx) || !current_seat(ctx, selection) || !selection.candidate.valid())
        return {};
    sim::Command command{ctx.viewer, draft(selection)};
    if (!sim::validate(ctx.world, command, ctx.rules))
        return {};
    return command;
}

std::optional<sim::Command> court_withdrawal_order(const CourtContext& ctx, std::uint32_t petition) {
    if (!court_available(ctx))
        return {};
    sim::Command command{ctx.viewer,
                         sim::cmd::WithdrawPetition{petition, sim::cmd::WithdrawPetition::kVoluntary}};
    if (!sim::validate(ctx.world, command, ctx.rules))
        return {};
    return command;
}

ui::CourtCandidateListView court_detail::candidates(const CourtContext& ctx,
                                                    const sim::OfficeDef& office,
                                                    const ui::CourtSelection& selection) {
    ui::CourtCandidateListView list;
    list.selection = selection;
    list.backing = backing(ctx, selection);
    const auto* vacancy = ctx.world.find_court_vacancy(selection.vacancy);
    if (!vacancy || vacancy->type != selection.office) {
        list.submit_denials = court_denials(ctx, {{sim::CourtDenial::SeatNotVacant}});
        list.refusal = list.submit_denials.front().text;
        return list;
    }

    for (const auto id : ctx.world.members_of(ctx.viewer))
        list.rows.push_back(candidate_row(ctx, office, *vacancy, id, selection.candidate));
    std::ranges::sort(list.rows, [](const auto& a, const auto& b) {
        if (a.eligible != b.eligible)
            return a.eligible;
        return a.character.id.value() < b.character.id.value();
    });
    if (!selection.candidate.valid()) {
        list.refusal = ctx.loc.format(std::ranges::any_of(list.rows, &ui::CourtCandidateView::eligible)
                                          ? "ui.court_view.choose_candidate"
                                          : "ui.court_view.none_eligible");
        return list;
    }

    const auto preview = sim::court::petition_preview(ctx.world, ctx.viewer, draft(selection), ctx.rules);
    list.submit_denials = court_denials(ctx, preview.eligibility);
    if (!list.submit_denials.empty()) {
        list.refusal = list.submit_denials.front().text;
        return list;
    }
    list.can_submit = court_petition_order(ctx, selection).has_value();
    list.weight = court_explanation(ctx.loc, preview.utility);
    list.rank = preview.rank;
    list.points_needed = preview.points_needed;
    list.additional_gift_kop = preview.additional_gift_kop;
    for (const auto& contender : preview.rank_among)
        list.rank_among.push_back(score(ctx, contender));
    for (const auto& difference : preview.shortfall) {
        if (difference.gap == 0)
            continue;
        const auto term = static_cast<std::uint16_t>(14001 + difference.term);
        list.shortfall.push_back({ctx.loc.format(sim::court_term_key(term)), difference.gap});
    }
    return list;
}

}  // namespace pat::game
