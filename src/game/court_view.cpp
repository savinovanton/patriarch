#include "pat/game/court_view.hpp"

#include "pat/content/scenario_content.hpp"
#include "pat/game/campaign_labels.hpp"
#include "pat/game/court_favor_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/court/office_effects.hpp"
#include "pat/sim/court/petition.hpp"
#include "pat/sim/traits.hpp"
#include "pat/sim/world.hpp"
#include "pat/ui/character_snapshot.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

#include "court_detail.hpp"

namespace pat::game {
namespace court_detail {

ui::CourtPerson person(const CourtContext& ctx, sim::CharacterId id, sim::DynastyId at_decision) {
    auto name = character_display_name(ctx.loc, ctx.world, id, ctx.names.names, ctx.names.campaign);
    if (name.empty())
        name = ctx.loc.format("chronicle.unknown_person");
    if (!at_decision.valid() && ctx.world.exists(id))
        at_decision = ctx.world.characters().dynasty[id.index()];
    std::string portrait;
    if (ctx.world.exists(id) && ctx.names.campaign && ctx.names.campaign->people_rules) {
        portrait = detail::portrait_file(ctx.names.campaign->people_rules->names,
                                         ctx.world.characters().portrait[id.index()]);
    }
    return {family_id(ctx.world, id),
            std::move(name),
            campaign_house_display_name(ctx.loc, ctx.world, at_decision, ctx.names),
            std::move(portrait)};
}

ui::CourtScoreView score(const CourtContext& ctx, const sim::court::Contender& contender) {
    return {person(ctx, contender.candidate, contender.dynasty),
            contender.score,
            court_explanation(ctx.loc, sim::court::office_score_breakdown(contender))};
}
}  // namespace court_detail

namespace {
using State = ui::CourtSeatState;
using loc::Arg;

std::vector<std::string> requirements(const CourtContext& ctx, const sim::OfficeDef& office) {
    const auto& rules = office.requirements;
    const auto& loc = ctx.loc;
    std::vector<std::string> rows;
    const auto age = std::max(rules.min_age, static_cast<int>(sim::kComingOfAgeYears));
    rows.push_back(loc.format("ui.court_view.age", {Arg("age", age)}));
    if (rules.sex_allowed != sim::SexRule::Any)
        rows.push_back(loc.format(rules.sex_allowed == sim::SexRule::Male ? "ui.court_view.male"
                                                                          : "ui.court_view.female"));
    if (rules.min_honor > 0)
        rows.push_back(loc.format("ui.court_view.honor", {Arg("honor", rules.min_honor)}));
    for (std::size_t i = 0; i < rules.min_skill.size(); ++i) {
        if (rules.min_skill[i])
            rows.push_back(loc.format("ui.court_view.skill_required",
                                      {Arg("skill", loc.format(ui::kSkillKeys[i])),
                                       Arg("level", static_cast<int>(rules.min_skill[i]))}));
    }
    for (const auto id : rules.not_traits) {
        const auto* trait = ctx.rules.traits ? ctx.rules.traits->find(id) : nullptr;
        if (trait)
            rows.push_back(
                loc.format("ui.court_view.without_trait", {Arg("trait", loc.format(trait->name_key))}));
    }
    if (office.faith_required)
        rows.push_back(loc.format("ui.court_view.faith"));
    return rows;
}

std::string date(const CourtContext& ctx, sim::Date on) {
    return on == sim::kNoDate ? std::string{} : format_date(ctx.loc, on);
}

ui::VacancyView open_seat(const CourtContext& ctx, const sim::court::Vacancy& vacancy) {
    ui::VacancyView result;
    result.id = vacancy.id;
    result.locus = vacancy.locus;
    result.decide_by = date(ctx, vacancy.decide_by);
    if (vacancy.decide_by != sim::kNoDate)
        result.days_left = std::max(0, vacancy.decide_by - ctx.world.today());
    for (const auto& entry : ctx.world.court().petitions) {
        if (entry.petitioner == ctx.viewer && entry.vacancy == vacancy.id) {
            result.my_petition = entry.id;
            break;
        }
    }
    return result;
}

ui::OfficeRowView office_row(const CourtContext& ctx, const sim::OfficeDef& office) {
    static constexpr std::array groups{"ui.court_view.group.court",
                                       "ui.court_view.group.regional",
                                       "ui.court_view.group.military",
                                       "ui.court_view.group.chancery",
                                       "ui.court_view.group.council",
                                       "ui.court_view.group.favourite"};
    static_assert(groups.size() == sim::kOfficeGroupCount);
    const auto& world = ctx.world;
    const auto& loc = ctx.loc;
    ui::OfficeRowView row;
    row.type = office.slot;
    row.name = loc.format(office.name_key);
    row.description = loc.format(office.desc_key);
    row.group = loc.format(groups[static_cast<std::size_t>(office.group)]);
    const auto window = sim::office_date_denial(office, world.today());
    if (window.code != sim::CourtDenial::None) {
        if (window.a > 0) {
            row.available_from = date(ctx, office.from_date);
            row.state_label = loc.format("ui.court_view.from", {Arg("date", row.available_from)});
        } else {
            row.state_label = loc.format("ui.court_view.retired");
        }
        return row;
    }
    for (const auto& entry : world.court().offices) {
        if (entry.type != office.slot || !sim::court::active_office(world, office, entry))
            continue;
        row.holders.push_back({court_detail::person(ctx, entry.holder),
                               entry.locus,
                               date(ctx, entry.since),
                               (entry.flags & sim::court::kOfficeExceptional) != 0,
                               world.characters().dynasty[entry.holder.index()] == ctx.viewer});
    }
    row.seats_filled = row.holders.size();
    for (const auto& vacancy : world.court().vacancies) {
        if (vacancy.type != office.slot || vacancy.opened > world.today() ||
            !sim::court_seat_open(world, office, vacancy.locus))
            continue;
        auto seat = open_seat(ctx, vacancy);
        if (!row.my_petition)
            row.my_petition = seat.my_petition;
        row.vacancies.push_back(std::move(seat));
    }
    // A cap on regional appointments is not a count of the provinces that actually exist.
    row.seats_total = row.seats_filled + row.vacancies.size();
    if (office.seats.rule == sim::SeatRule::Fixed) {
        row.seats_total = static_cast<std::size_t>(office.seats.slots);
    } else if (office.seats.rule == sim::SeatRule::PerCrownProvince) {
        row.seats_total = 0;
        for (std::size_t i = 0;
             i < world.provinces().size() && row.seats_total < static_cast<std::size_t>(office.seats.max);
             ++i) {
            if (sim::court_seat_open(world, office, static_cast<std::uint32_t>(i)))
                ++row.seats_total;
        }
    }
    if (row.my_petition) {
        row.state = State::PetitionPending;
        row.state_label = loc.format("ui.court_view.waiting");
    } else if (!row.vacancies.empty()) {
        row.state = State::Vacant;
        row.state_label = loc.format("ui.court_view.vacant");
    } else if (!row.holders.empty()) {
        row.state = State::Held;
        row.state_label = loc.format("ui.court_view.held");
    } else {
        row.state_label = loc.format("ui.court_view.no_open_seats");
    }
    return row;
}

ui::OfficeView office_details(const CourtContext& ctx,
                              const sim::OfficeDef& office,
                              ui::OfficeRowView row,
                              ui::CourtSelection selection) {
    ui::OfficeView detail;
    detail.row = std::move(row);
    detail.requirements = requirements(ctx, office);
    detail.state_note = detail.row.state_label;
    const auto& seats = detail.row.vacancies;
    if (!selection.vacancy && !seats.empty()) {
        const auto free = std::ranges::find(seats, 0U, &ui::VacancyView::my_petition);
        selection.vacancy = free != seats.end() ? free->id : seats.front().id;
    }
    detail.candidates.selection = selection;
    const auto window = sim::office_date_denial(office, ctx.world.today());
    if (window.code != sim::CourtDenial::None)
        detail.denials = court_denials(ctx, {window});
    else if (office.appointer != sim::OfficeAppointer::Emperor)
        detail.denials = court_denials(ctx, {{sim::CourtDenial::WrongAppointerKind}});
    else if (std::ranges::find(seats, selection.vacancy, &ui::VacancyView::id) == seats.end())
        detail.denials = court_denials(ctx, {{sim::CourtDenial::SeatNotVacant}});
    if (!detail.denials.empty()) {
        detail.candidates.submit_denials = detail.denials;
        detail.candidates.refusal = detail.denials.front().text;
        return detail;
    }
    detail.candidates = court_detail::candidates(ctx, office, selection);
    // The chooser may be opened if any relative can submit a bare petition today.
    for (const auto& relative : detail.candidates.rows) {
        if (!relative.eligible)
            continue;
        auto test = ui::CourtSelection{};
        test.office = office.slot;
        test.vacancy = selection.vacancy;
        test.candidate = relative.character.id;
        if (court_petition_order(ctx, test)) {
            detail.can_petition = true;
            break;
        }
        if (detail.denials.empty())
            detail.denials = court_denials(
                ctx,
                sim::court::petition_denials(
                    ctx.world,
                    ctx.viewer,
                    {selection.vacancy, sim::CharacterId{relative.character.id.value()}, 0, 0, 0},
                    ctx.rules));
    }
    if (detail.can_petition)
        detail.denials.clear();
    else
        detail.state_note = detail.denials.empty() ? ctx.loc.format("ui.court_view.none_eligible")
                                                   : detail.denials.front().text;
    return detail;
}

void petitions(const CourtContext& ctx, ui::CourtView& view) {
    for (const auto& entry : ctx.world.court().petitions) {
        if (entry.petitioner != ctx.viewer)
            continue;
        const auto* vacancy = ctx.world.find_court_vacancy(entry.vacancy);
        const auto* office = vacancy ? ctx.rules.court->find_office(vacancy->type) : nullptr;
        if (!office)
            continue;
        const auto seat = open_seat(ctx, *vacancy);
        ui::PetitionStateView row;
        row.id = entry.id;
        row.office = office->slot;
        row.office_name = ctx.loc.format(office->name_key);
        row.vacancy = vacancy->id;
        row.candidate = court_detail::person(ctx, entry.candidate);
        row.submitted = date(ctx, entry.submitted);
        row.decide_by = seat.decide_by;
        row.days_left = seat.days_left;
        row.gift_kop = entry.gift_kop;
        row.flags = entry.flags;
        row.paid_weight = entry.push_points;
        const sim::Command withdraw{
            ctx.viewer, sim::cmd::WithdrawPetition{entry.id, sim::cmd::WithdrawPetition::kVoluntary}};
        const auto verdict = sim::validate(ctx.world, withdraw, ctx.rules);
        row.can_withdraw = verdict.has_value();
        if (!verdict)
            row.refusal = court_refusal(ctx.loc, verdict.error());
        view.my_petitions.push_back(std::move(row));
    }
}

void receipts(const CourtContext& ctx, ui::CourtView& view) {
    using Result = sim::court::DecisionResult;
    const auto& history = ctx.world.court().decisions;
    for (auto it = history.rbegin(); it != history.rend(); ++it) {
        const auto& verdict = *it;
        const auto* office = ctx.rules.court->find_office(verdict.type);
        if (!office)
            continue;
        for (std::size_t i = 0; i < verdict.n; ++i) {
            const auto& own = verdict.contenders[i];
            if (own.dynasty != ctx.viewer || !own.petition)
                continue;
            ui::PetitionOutcomeView row;
            row.sequence = verdict.seq;
            row.vacancy = verdict.vacancy;
            row.petition = own.petition;
            row.office = verdict.type;
            row.office_name = ctx.loc.format(office->name_key);
            row.decided = date(ctx, verdict.decided);
            row.mine = court_detail::score(ctx, own);
            row.explanation = court_decision_explanation(ctx.loc, sim::court::office_score_breakdown(own));
            if (verdict.result == Result::Appointed) {
                row.winner = court_detail::score(ctx, verdict.contenders.front());
                row.result = ctx.loc.format("ui.court_view.appointed");
            } else {
                row.result =
                    ctx.loc.format(verdict.result == Result::Postponed ? "ui.court_view.postponed"
                                                                       : "ui.court_view.no_candidate");
            }
            view.last_outcomes.push_back(std::move(row));
        }
    }
}
}  // namespace

std::optional<ui::OfficeView> build_office_view(const CourtContext& ctx,
                                                const ui::CourtSelection& selection) {
    if (!court_available(ctx))
        return {};
    const auto* office = ctx.rules.court->find_office(selection.office);
    if (!office)
        return {};
    return office_details(ctx, *office, office_row(ctx, *office), selection);
}

ui::CourtView build_court_view(const CourtContext& ctx, const ui::CourtSelection& selection) {
    ui::CourtView view;
    if (!court_available(ctx))
        return view;
    view.available = true;
    view.date = date(ctx, ctx.world.today());
    view.dynasty = campaign_house_display_name(ctx.loc, ctx.world, ctx.viewer, ctx.names);
    view.servants_link = ctx.loc.format("ui.court_view.servants");
    view.favor = build_favor_view(ctx);
    for (const auto& office : ctx.rules.court->offices) {
        auto row = office_row(ctx, office);
        if (office.group == sim::OfficeGroup::Favourite) {
            view.favourite.state = row.state;
            if (!row.holders.empty())
                view.favourite.holder = row.holders.front();
        }
        if (selection.office == office.slot)
            view.selected = office_details(ctx, office, row, selection);
        if (row.holders.size() > 3)
            row.holders.resize(3);
        view.offices.push_back(std::move(row));
    }
    petitions(ctx, view);
    receipts(ctx, view);
    return view;
}

}  // namespace pat::game
