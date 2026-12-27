#include "pat/game/crisis_throne.hpp"

#include "pat/game/house_succession.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/crisis_text.hpp"
#include "pat/sim/religion/text.hpp"
#include "pat/sim/traits.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace pat::game {
namespace {

using sim::crisis::ClaimBasis;

constexpr std::array kPlayerBases{ClaimBasis::Blood, ClaimBasis::Marriage, ClaimBasis::Force};
constexpr std::array<std::string_view, 4> kClaimGroupKeys{
    "ui.crisis.throne.group.basis",
    "ui.crisis.throne.group.recognition",
    "ui.crisis.throne.group.support",
    "ui.crisis.throne.group.faith_legality",
};

std::string_view claim_basis_key(ClaimBasis basis) {
    switch (basis) {
        case ClaimBasis::Blood:
            return "ui.crisis.throne.basis.blood";
        case ClaimBasis::Appointed:
            return "ui.crisis.throne.basis.appointed";
        case ClaimBasis::Marriage:
            return "ui.crisis.throne.basis.marriage";
        case ClaimBasis::Force:
            return "ui.crisis.throne.basis.force";
    }
    return {};
}

std::string_view interregnum_reason_key(sim::crisis::InterregnumReason reason) {
    using enum sim::crisis::InterregnumReason;
    switch (reason) {
        case None:
            return "ui.crisis.throne.vacancy.pending";
        case NoHeir:
            return "ui.crisis.throne.vacancy.no_heir";
        case LowStability:
            return "ui.crisis.throne.vacancy.low_stability";
        case Contested:
            return "ui.crisis.throne.vacancy.contested";
        case HouseDispute:
            return "ui.crisis.throne.vacancy.house_dispute";
    }
    return {};
}

std::int32_t hundredths(std::int64_t raw_points) {
    using BreakdownPoints = core::Fixed<std::int64_t, core::Fixed32::frac_bits>;
    return static_cast<std::int32_t>(BreakdownPoints::from_raw(raw_points * 100).round_int());
}

std::array<ui::ThroneClaimGroup, 4> claim_groups(const loc::Localizer& loc,
                                                 const sim::economy::Breakdown& tree) {
    // The exact claim terms already come from the simulation. The fourth group contains
    // Church support, penalties and the correction, which also absorbs fixed-point rounding.
    constexpr std::array<std::array<std::uint16_t, 3>, 3> other_groups{{
        {16001, 16002, 16004},  // Blood, marriage, succession rank.
        {16003, 16007, 16010},  // Designation, Duma, prestige.
        {16005, 16006, 16008},  // Guard, houses, people.
    }};
    std::array<ui::ThroneClaimGroup, 4> groups;
    for (std::size_t i = 0; i < other_groups.size(); ++i) {
        for (const auto code : other_groups[i]) {
            const auto term = tree.find(code);
            if (term != sim::economy::kNoNode) {
                groups[i].contribution_x100 += hundredths(tree.node(term).value);
            }
        }
    }
    groups.back().contribution_x100 = hundredths(tree.total()) - groups[0].contribution_x100 -
                                      groups[1].contribution_x100 - groups[2].contribution_x100;
    for (std::size_t i = 0; i < groups.size(); ++i) {
        groups[i].label = loc.format(kClaimGroupKeys[i]);
        groups[i].value = format_decimal(loc, groups[i].contribution_x100, 2, true);
    }
    return groups;
}

ui::Explanation explain_claim(const loc::Localizer& loc,
                              const sim::economy::Breakdown& explanation,
                              const sim::economy::Breakdown& blessing) {
    BreakdownTooltip options;
    options.label = [&](const sim::economy::BreakdownNode& node) {
        auto key = sim::religion::text_key(sim::religion::kBreakdownTexts, node.code);
        if (key.empty()) {
            key = sim::crisis::term_key(node.code);
        }
        return loc.format(key.empty() ? std::string_view("ui.explain.unknown_term") : key);
    };
    auto tooltip = breakdown_explanation(loc, explanation, options);
    if (!blessing.empty()) {
        if (auto* term = explanation_term(tooltip, explanation, explanation.find(blessing.root().code))) {
            // The simulation tree stops at three levels. Expand the separate blessing calculation.
            term->terms = breakdown_explanation(loc, blessing, options).terms;
        }
    }
    return tooltip;
}

ui::ThroneVacant vacancy(const CrisisContext& context) {
    const auto& realm = context.world.crisis().realm;
    ui::ThroneVacant result;
    result.reason = context.loc.format(interregnum_reason_key(realm.interregnum_reason));
    // The snapshot may precede the transfer command on the day the sovereign dies.
    if (realm.interregnum_since != sim::kNoDate) {
        result.since = format_date(context.loc, realm.interregnum_since);
        result.days_elapsed = std::max(0, context.world.today() - realm.interregnum_since);
    }
    if (realm.interregnum_until != sim::kNoDate) {
        result.until = format_date(context.loc, realm.interregnum_until);
        result.days_left = std::max(0, realm.interregnum_until - context.world.today());
        const auto loss = -context.rules.crisis->balance.emperor_interregnum_legacy_x100;
        if (loss > 0) {
            result.note = context.loc.format("ui.crisis.throne.vacancy.legacy",
                                             {loc::Arg("loss", format_decimal(context.loc, loss, 2))});
        }
    }
    return result;
}

ui::ThroneClaimant claimant_view(const CrisisContext& context,
                                 const sim::crisis::Claim& claim,
                                 sim::CharacterId predecessor,
                                 sim::CharacterId designated,
                                 bool can_issue_orders) {
    ui::ThroneClaimant claimant;
    claimant.character = crisis_person(context, claim.claimant);
    claimant.basis_key = claim_basis_key(claim.basis);
    claimant.is_designated = claim.claimant == designated;
    sim::economy::Breakdown explanation, blessing;
    claimant.strength_x100 =
        sim::crisis::claim_strength(
            context.world, claim.claimant, predecessor, context.rules, &explanation, &blessing)
            .strength_x100;
    claimant.strength = format_decimal(context.loc, claimant.strength_x100, 2);
    claimant.groups = claim_groups(context.loc, explanation);
    claimant.explanation = explain_claim(context.loc, explanation, blessing);

    const auto id = claimant.character.id;
    for (const auto& support : context.world.crisis().support) {
        if (support.claimant == claim.claimant) {
            claimant.supporters.push_back(
                {ui::CrisisHouseId(support.house.value()), crisis_house(context, support.house)});
            claimant.is_my_support |= can_issue_orders && support.house == context.viewer;
        }
    }
    if (can_issue_orders) {
        claimant.support = crisis_control(context, {ui::CrisisAction::SupportClaim, id});
        if (claimant.is_my_support) {
            claimant.remove_support = crisis_control(context, {ui::CrisisAction::RemoveSupport, id});
            claimant.support_note = context.loc.format("ui.crisis.throne.support_announced");
        }
        if (claim.house == context.viewer) {
            claimant.withdraw = crisis_control(context, {ui::CrisisAction::WithdrawClaim, id});
        }
    }
    return claimant;
}

}  // namespace

ui::Explanation claim_explanation(const loc::Localizer& loc,
                                  const sim::World& world,
                                  sim::CharacterId character,
                                  const sim::CommandContent& content) {
    sim::economy::Breakdown explanation, blessing;
    (void)sim::crisis::claim_strength(
        world, character, sim::crisis::throne_predecessor(world), content, &explanation, &blessing);
    return explain_claim(loc, explanation, blessing);
}

ui::ThroneView build_throne_view(const CrisisContext& context) {
    ui::ThroneView view;
    if (!crisis_available(context)) {
        return view;
    }
    view.available = true;
    const auto& world = context.world;
    const auto& realm = world.crisis().realm;
    if (world.is_alive(realm.emperor)) {
        view.state = ui::ThroneReigning{
            crisis_person(context, realm.emperor),
            context.capital,
            format_date(context.loc, realm.reign_start),
            hundredths(sim::effective_health(world, realm.emperor, context.rules.traits).raw()),
            realm.authority_x100,
        };
    } else {
        view.state = vacancy(context);
    }

    const auto predecessor = sim::crisis::throne_predecessor(world);
    const auto* succession = world.family_succession(realm.throne_house);
    const auto designated = succession ? succession->designated_heir : sim::CharacterId{};
    view.law =
        context.loc.format(succession_law_key(world.dynasties().succession_law[realm.throne_house.index()]));
    const auto heirs = sim::resolve_successor(
        world, sim::succession_or_default(context.rules.succession), realm.throne_house, predecessor);
    const auto heir = std::ranges::find(heirs.order, heirs.winner, &sim::SuccessionCandidate::character);
    if (heir != heirs.order.end() && !world.family_dispute(realm.throne_house)) {
        view.heir = ui::ThroneHeir{crisis_person(context, heir->character),
                                   context.loc.format(succession_reason_key(heir->reason)),
                                   heir->character == designated};
    }

    const bool can_issue_orders = crisis_player_active(context);
    for (const auto& claim : world.crisis().claims) {
        if (sim::crisis::active_claim(world, claim)) {
            view.claimants.push_back(
                claimant_view(context, claim, predecessor, designated, can_issue_orders));
        }
    }
    std::ranges::stable_sort(view.claimants, std::ranges::greater{}, &ui::ThroneClaimant::strength_x100);
    view.detail_hint = context.loc.format("ui.crisis.throne.detail_hint");

    if (can_issue_orders) {
        view.press_label = context.loc.format("ui.crisis.throne.press");
        view.withdraw_label = context.loc.format("ui.crisis.throne.withdraw");
        view.support_label = context.loc.format("ui.crisis.throne.support");
        view.remove_support_label = context.loc.format("ui.crisis.throne.remove_support");
        for (const auto id : world.members_of(context.viewer)) {
            ui::ThronePressClaim press;
            press.character = crisis_person(context, id);
            for (std::size_t i = 0; i < kPlayerBases.size(); ++i) {
                const auto basis = kPlayerBases[i];
                press.options[i] = {std::string(claim_basis_key(basis)),
                                    crisis_control(context,
                                                   {.action = ui::CrisisAction::PressClaim,
                                                    .person = press.character.id,
                                                    .kind = static_cast<std::uint8_t>(basis)})};
            }
            view.press_claims.push_back(std::move(press));
        }
        const auto* support = world.find_crisis_claim_support(context.viewer);
        if (support != nullptr && std::ranges::none_of(view.claimants, &ui::ThroneClaimant::is_my_support)) {
            auto person = crisis_person(context, support->claimant);
            auto remove = crisis_control(context, {ui::CrisisAction::RemoveSupport, person.id});
            view.stale_support = ui::ThroneStaleSupport{std::move(person), std::move(remove)};
        }
    }
    return view;
}

}  // namespace pat::game
