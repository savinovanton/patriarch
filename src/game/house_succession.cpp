#include "pat/game/house_succession.hpp"

#include "pat/game/campaign_labels.hpp"
#include "pat/game/house_standing.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace pat::game {

const char* succession_note_key(sim::SuccessionLaw law) {
    switch (law) {
        case sim::SuccessionLaw::Majorat:
            return "ui.character.succession.majorat";
        case sim::SuccessionLaw::Minorat:
            return "ui.character.succession.minorat";
        case sim::SuccessionLaw::Partition:
            return "ui.character.succession.partition";
        case sim::SuccessionLaw::FamilyCouncil:
            return "ui.character.succession.council";
        case sim::SuccessionLaw::Appointment:
            return "ui.character.succession.appointment";
    }
    return "";
}

std::string_view succession_reason_key(sim::HeirReason reason) {
    using enum sim::HeirReason;
    switch (reason) {
        case EldestSon:
            return "ui.character.succession.reason.eldest_son";
        case YoungestSon:
            return "ui.character.succession.reason.youngest_son";
        case Appointed:
            return "ui.character.succession.reason.appointed";
        case CouncilChoice:
            return "ui.character.succession.reason.council_choice";
        case SonLine:
            return "ui.character.succession.reason.son_line";
        case Daughter:
            return "ui.character.succession.reason.daughter";
        case DaughterLine:
            return "ui.character.succession.reason.daughter_line";
        case Brother:
            return "ui.character.succession.reason.brother";
        case Nephew:
            return "ui.character.succession.reason.nephew";
        case Kin:
            return "ui.character.succession.reason.kin";
    }
    return {};
}

ui::Explanation succession_explanation(const loc::Localizer& loc,
                                       const sim::economy::Breakdown& breakdown,
                                       bool signed_total) {
    BreakdownTooltip options;
    options.signed_total = signed_total;
    options.label = [&](const auto& node) { return loc.format(sim::succession_term_key(node.code)); };
    return breakdown_explanation(loc, breakdown, options);
}

namespace {

using Law = sim::SuccessionLaw;
using Denial = sim::SuccessionDenial;

constexpr std::array law_keys{"succession.law.majorat",
                              "succession.law.minorat",
                              "succession.law.partition",
                              "succession.law.council",
                              "succession.law.appointment"};
static_assert(law_keys.size() == sim::kSuccessionLawCount);
static_assert(static_cast<int>(ui::SuccessionLaw::Majorat) == static_cast<int>(Law::Majorat) &&
              static_cast<int>(ui::SuccessionLaw::Minorat) == static_cast<int>(Law::Minorat) &&
              static_cast<int>(ui::SuccessionLaw::Partition) == static_cast<int>(Law::Partition) &&
              static_cast<int>(ui::SuccessionLaw::FamilyCouncil) == static_cast<int>(Law::FamilyCouncil) &&
              static_cast<int>(ui::SuccessionLaw::Appointment) == static_cast<int>(Law::Appointment));

std::vector<ui::FamilyReason> reasons(const loc::Localizer& loc, const sim::SuccessionDenials& denials) {
    std::vector<ui::FamilyReason> result;
    result.reserve(denials.size());
    for (const auto reason : denials) {
        result.push_back(
            {static_cast<std::uint16_t>(reason), loc.format(sim::succession_denial_key(reason))});
    }
    return result;
}

ui::ReformPreviewView reform_option(const loc::Localizer& loc,
                                    const sim::World& world,
                                    const sim::SuccessionRules& rules,
                                    sim::DynastyId dynasty,
                                    Law law,
                                    const SuccessionSelection& selection) {
    sim::economy::Breakdown points, money;
    const auto heir = law == Law::Appointment ? selection.heir : sim::CharacterId{};
    const auto preview = sim::preview_law_change(world, rules, dynasty, law, heir, &points, &money);
    ui::ReformPreviewView option;
    option.from = static_cast<ui::SuccessionLaw>(preview.from);
    option.to = static_cast<ui::SuccessionLaw>(preview.to);
    option.label = loc.format(succession_law_key(law));
    option.heir = family_id(world, heir);
    option.winner = family_id(world, preview.after.winner);
    option.available = preview.denials.empty();
    option.needs_heir = preview.needs_heir;
    option.denials = reasons(loc, preview.denials);
    option.honor_delta = preview.cost.honor_delta;
    option.unity_delta = preview.cost.unity_delta;
    option.cost_kop = preview.cost.money_kop;
    option.points = succession_explanation(loc, points, true);
    option.money = succession_explanation(loc, money, true);
    for (const auto& loser : preview.losers) {
        option.losers.push_back(
            {family_id(world, loser.character),
             character_display_name(loc, world, loser.character, selection.names, selection.campaign),
             loser.opinion_delta});
    }
    return option;
}

ui::ReformView reforms(const loc::Localizer& loc,
                       const sim::World& world,
                       const sim::SuccessionRules& rules,
                       sim::DynastyId dynasty,
                       const SuccessionSelection& selection) {
    ui::ReformView view;
    for (std::size_t i = 0; i < rules.reform_selectable.size(); ++i) {
        if (!rules.reform_selectable[i]) {
            continue;
        }
        auto& option = view.options.emplace_back(
            reform_option(loc, world, rules, dynasty, static_cast<Law>(i), selection));
        // A missing choice should not lock the very window in which the user supplies it.
        const bool can_choose_heir =
            option.needs_heir && option.denials.size() == 1 &&
            option.denials.front().code == static_cast<std::uint16_t>(Denial::HeirRequired);
        if (option.available || can_choose_heir) {
            view.available = true;
        }
        if (option.from == option.to || view.available) {
            continue;
        }
        for (const auto& denial : option.denials) {
            if (std::ranges::find(view.denials, denial.code, &ui::FamilyReason::code) == view.denials.end()) {
                view.denials.push_back(denial);
            }
        }
    }
    if (view.available) {
        view.denials.clear();
    } else if (view.denials.empty()) {
        view.denials =
            view.options.empty() ? reasons(loc, {Denial::LawNotSelectable}) : view.options.front().denials;
    }
    return view;
}

std::string_view dispute_reason_key(sim::family::DisputeReason reason) {
    using enum sim::family::DisputeReason;
    switch (reason) {
        case CloseScores:
            return "succession.dispute.close";
        case UnpopularHeir:
            return "succession.dispute.unpopular";
        case NoAppointment:
            return "succession.dispute.no_appointment";
    }
    return "ui.explain.unknown_term";
}

ui::DisputeView dispute_view(const loc::Localizer& loc,
                             const sim::World& world,
                             const sim::SuccessionRules& rules,
                             const sim::family::Dispute* active,
                             const sim::SuccessionResult& result,
                             const SuccessionSelection& selection) {
    ui::DisputeView view;
    if (active == nullptr && !result.dispute) {
        return view;
    }
    const auto reason = active ? active->reason : result.dispute->reason;
    view.open = active != nullptr;
    view.projected = !view.open;
    view.reason_code = static_cast<std::uint8_t>(reason);
    view.reason = loc.format(dispute_reason_key(reason));
    view.unity_per_month = -rules.dispute_monthly_unity;
    view.intervention_permille = rules.imperial_intervention_permille;
    if (active) {
        view.opened = format_date(loc, active->opened);
        view.resolve_by = format_date(loc, active->resolve_by);
    }
    const auto add =
        [&](sim::CharacterId character, std::int32_t score, const sim::SuccessionClaimant* calculation) {
            auto& row = view.claimants.emplace_back();
            row.character = family_id(world, character);
            row.name = character_display_name(loc, world, character, selection.names, selection.campaign);
            row.score = score;
            row.alive = world.is_alive(character);
            if (calculation != nullptr) {
                sim::economy::Breakdown explain;
                sim::explain_claimant_score(*calculation, explain);
                row.explanation = succession_explanation(loc, explain);
                if (active) {
                    row.explanation.note = loc.format("succession.dispute.reproduced");
                }
            } else {
                // Save files contain the frozen total but do not retain its components. A late snapshot
                // can have different candidates or opinions. Never attribute a new score to an old vote.
                row.frozen_total_only = true;
                auto& tip = row.explanation;
                tip.label = loc.format(sim::succession_term_key(sim::succession_term::kClaimantScore));
                tip.value = format_decimal(loc, score, 0);
                tip.total_label = loc.format("ui.explain.total");
                tip.terms.push_back(
                    {loc.format("succession.dispute.frozen"), format_decimal(loc, score, 0, true), {}, {}});
            }
        };
    if (!active) {
        for (const auto& row : result.dispute->claimants) {
            add(row.character, row.score, &row);
        }
    } else {
        for (std::size_t i = 0; i < active->claimants_n; ++i) {
            const auto& row = active->claimants[i];
            const sim::SuccessionClaimant* calculation = nullptr;
            if (result.dispute && result.dispute->reason == reason) {
                const auto& candidates = result.dispute->claimants;
                const auto match =
                    std::ranges::find(candidates, row.character, &sim::SuccessionClaimant::character);
                if (match != candidates.end() && match->score == row.score) {
                    calculation = &*match;
                }
            }
            add(row.character, row.score, calculation);
        }
    }
    return view;
}

}  // namespace

std::string_view succession_law_key(sim::SuccessionLaw law) {
    const auto index = static_cast<std::size_t>(law);
    return index < law_keys.size() ? std::string_view(law_keys[index]) : std::string_view{};
}

ui::SuccessionView succession_view(const loc::Localizer& loc,
                                   const sim::World& world,
                                   const sim::SuccessionRules& rules,
                                   sim::DynastyId dynasty,
                                   const SuccessionSelection& selection) {
    ui::SuccessionView view;
    auto& appoint = view.set_heir;
    appoint.heir = family_id(world, selection.heir);
    appoint.guardian = family_id(world, selection.guardian);
    if (!world.exists(dynasty) || !world.dynasty_mode()) {
        const auto denial = !world.exists(dynasty) ? Denial::NotYourHouse : Denial::DynastyModeRequired;
        appoint.denials = reasons(loc, {denial});
        view.reform.denials = appoint.denials;
        return view;
    }

    const auto& houses = world.dynasties();
    view.extinct = world.dynasty_extinct(dynasty);
    view.standing = house_standing(loc, world, dynasty, selection.marriage);
    const auto law = houses.succession_law[dynasty.index()];
    if (static_cast<std::size_t>(law) >= law_keys.size()) {
        appoint.denials = reasons(loc, {Denial::LawNotSelectable});
        view.reform.denials = appoint.denials;
        return view;
    }
    view.law = static_cast<ui::SuccessionLaw>(law);
    view.law_label = loc.format(succession_law_key(law));
    view.law_note = loc.format(succession_note_key(law));
    if (const auto* state = world.family_succession(dynasty)) {
        view.designated_heir = family_id(world, state->designated_heir);
        view.guardian = family_id(world, state->guardian);
    }
    const auto* active = world.family_dispute(dynasty);
    const auto predecessor = active ? active->predecessor : houses.head[dynasty.index()];
    const auto result = sim::resolve_successor(world, rules, dynasty, predecessor);
    view.predecessor = family_id(world, result.predecessor);
    // A pending dispute uses the saved claimants. A new ranking cannot settle it.
    if (!active) {
        view.winner = family_id(world, result.winner);
    }
    view.lawful_heir = family_id(world, result.lawful_heir);
    view.order.reserve(result.order.size());
    for (const auto& candidate : result.order) {
        auto& heir = view.order.emplace_back();
        heir.rank = view.order.size();
        heir.character = family_id(world, candidate.character);
        heir.name =
            character_display_name(loc, world, candidate.character, selection.names, selection.campaign);
        heir.minor = candidate.minor;
        heir.reason_code = static_cast<std::uint8_t>(candidate.reason);
        heir.reason = loc.format(succession_reason_key(candidate.reason));
        heir.score = candidate.council.total;
        sim::economy::Breakdown explain;
        sim::explain_council_score(candidate.council, explain);
        heir.council = succession_explanation(loc, explain);
    }
    appoint.denials =
        reasons(loc,
                sim::check_succession_command(
                    world, rules, dynasty, sim::cmd::SetHeir{selection.heir, selection.guardian}));
    appoint.available = appoint.denials.empty();
    view.reform = reforms(loc, world, rules, dynasty, selection);
    view.dispute = dispute_view(loc, world, rules, active, result, selection);
    return view;
}

}  // namespace pat::game
