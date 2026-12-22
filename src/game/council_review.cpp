#include "pat/game/council_review.hpp"

#include "pat/game/house_succession.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/game/query.hpp"

#include <algorithm>
#include <cstddef>
#include <tuple>
#include <utility>

namespace pat::game {
namespace {

using sim::CharacterId;
using sim::DynastyId;
using sim::SuccessionDenial;
using sim::SuccessionLaw;
using sim::World;
using ui::CouncilAction;
using ui::CouncilReview;

std::string denial(const loc::Localizer& loc, SuccessionDenial reason) {
    return loc.format(sim::succession_denial_key(reason));
}

void add_consequence(CouncilReview& review, std::string text) {
    if (!review.consequence.empty())
        review.consequence += '\n';
    review.consequence += text;
}

void set_cost(CouncilReview& review,
              const loc::Localizer& loc,
              const World& world,
              DynastyId dynasty,
              const sim::ReformCost& cost) {
    using core::Fixed32;
    const auto& houses = world.dynasties();
    const std::int64_t honor = houses.honor[dynasty.index()];
    const Fixed32 unity = houses.unity[dynasty.index()];
    const auto honor_after =
        std::clamp<std::int64_t>(honor + cost.honor_delta, sim::kMinHonor, sim::kMaxHonor);
    const auto unity_after =
        std::clamp(unity + Fixed32::from_int(cost.unity_delta), Fixed32{}, Fixed32::from_int(100));
    review.money = format_money(loc, -cost.money_kop, true);
    review.honor = format_decimal(loc, honor_after - honor, 0, true);
    review.unity = format_breakdown_value(loc, sim::economy::Unit::Points, (unity_after - unity).raw(), true);
}

bool set_command(CouncilDecision& result,
                 const loc::Localizer& loc,
                 DynastyId dynasty,
                 const sim::SuccessionDenials& denials,
                 sim::CommandPayload payload,
                 std::string_view allowed) {
    if (!denials.empty()) {
        result.review.reason = denial(loc, denials.front());
        return false;
    }
    result.review.available = true;
    result.review.reason = loc.format(allowed);
    result.command.emplace(sim::Command{dynasty, std::move(payload)});
    return true;
}

void add_members(CouncilReview& review,
                 const loc::Localizer& loc,
                 const World& world,
                 DynastyId dynasty,
                 const core::StringInterner* names) {
    const auto members = world.members_of(dynasty);
    std::vector<CharacterId> sorted(members.begin(), members.end());
    const auto& births = world.characters().birth_date;
    std::ranges::sort(sorted, {}, [&](CharacterId id) { return std::tuple{births[id.index()], id}; });
    const auto head = world.dynasties().head[dynasty.index()];
    const auto* state = world.family_succession(dynasty);
    for (const auto id : sorted) {
        if (id == head)
            continue;
        const auto age = sim::age_years(births[id.index()], world.today());
        auto note = loc.format("ui.age.years", {loc::Arg("n", age)});
        if (state != nullptr && state->designated_heir == id)
            note = loc.format("ui.council_review.designated", {loc::Arg("age", std::move(note))});
        review.members.push_back(
            {family_id(world, id), character_display_name(world, id, names), std::move(note)});
    }
}

void review_reform(CouncilDecision& result,
                   const loc::Localizer& loc,
                   const World& world,
                   const sim::SuccessionRules& rules,
                   DynastyId dynasty,
                   CharacterId member,
                   const core::StringInterner* names) {
    auto& review = result.review;
    for (std::size_t i = 0; i < rules.reform_selectable.size(); ++i) {
        if (rules.reform_selectable[i]) {
            const auto law = static_cast<SuccessionLaw>(i);
            review.laws.push_back({static_cast<ui::SuccessionLaw>(law),
                                   loc.format(succession_law_key(law)),
                                   loc.format(succession_note_key(law))});
        }
    }

    const auto law = static_cast<SuccessionLaw>(review.choice.law);
    const auto heir = law == SuccessionLaw::Appointment ? member : CharacterId{};
    const auto preview = sim::preview_law_change(world, rules, dynasty, law, heir);
    const auto selected = std::ranges::find(review.laws, review.choice.law, &ui::CouncilLaw::id);
    if (selected != review.laws.end()) {
        review.subject = loc.format("ui.council_review.law_change",
                                    {loc::Arg("from", loc.format(succession_law_key(preview.from))),
                                     loc::Arg("to", selected->label)});
        if (law != preview.from)
            set_cost(review, loc, world, dynasty, preview.cost);
    }
    if (!set_command(result,
                     loc,
                     dynasty,
                     preview.denials,
                     sim::cmd::ChangeSuccessionLaw{law, heir},
                     "ui.council_review.reform_allowed"))
        return;

    if (heir.valid())
        add_consequence(review,
                        loc.format("ui.council_review.heir",
                                   {loc::Arg("name", character_display_name(world, heir, names))}));
    if (preview.after.dispute) {
        add_consequence(review, loc.format("ui.council_review.projected_dispute"));
    } else if (preview.after.winner.valid()) {
        if (preview.after.winner != heir) {
            const auto winner = character_display_name(world, preview.after.winner, names);
            add_consequence(review, loc.format("ui.council_review.successor", {loc::Arg("name", winner)}));
        }
    } else {
        add_consequence(review, loc.format("ui.council_review.no_successor"));
    }
    const auto passed_over_loses_rank = std::ranges::any_of(
        preview.losers, [&](const auto& loser) { return loser.character == preview.passed_over; });
    if (preview.passed_over.valid() && !passed_over_loses_rank) {
        const auto name = character_display_name(world, preview.passed_over, names);
        add_consequence(review, loc.format("ui.council_review.passed_over", {loc::Arg("name", name)}));
    }
    for (const auto& loser : preview.losers) {
        const auto name = character_display_name(world, loser.character, names);
        const auto opinion = format_decimal(loc, loser.opinion_delta, 0, true);
        const auto key = loser.character == preview.passed_over ? "ui.council_review.appoint_passed_over"
                                                                : "ui.council_review.reform_loser";
        add_consequence(review, loc.format(key, {loc::Arg("name", name), loc::Arg("opinion", opinion)}));
    }
}

}  // namespace

CouncilDecision council_decision(const loc::Localizer& loc,
                                 const World& world,
                                 const sim::SuccessionRules& rules,
                                 DynastyId dynasty,
                                 ui::CouncilChoice choice,
                                 const core::StringInterner* names) {
    CouncilDecision result;
    auto& review = result.review;
    review.choice = choice;
    if (!world.dynasty_mode() || !world.exists(dynasty) || !sim::game::is_player(world, dynasty)) {
        review.reason = denial(loc,
                               world.dynasty_mode() ? SuccessionDenial::NotYourHouse
                                                    : SuccessionDenial::DynastyModeRequired);
        return result;
    }

    set_cost(review, loc, world, dynasty, {});
    const CharacterId member{choice.member.value()};
    if (choice.action != CouncilAction::Reform || choice.law == ui::SuccessionLaw::Appointment)
        add_members(review, loc, world, dynasty, names);
    if (choice.action == CouncilAction::Reform) {
        review_reform(result, loc, world, rules, dynasty, member, names);
        return result;
    }

    if (world.is_alive(member) && world.characters().dynasty[member.index()] == dynasty)
        review.subject = character_display_name(world, member, names);
    if (choice.action == CouncilAction::Appoint) {
        const sim::cmd::SetHeir command{member, {}};
        const auto denials = sim::check_succession_command(world, rules, dynasty, command);
        if (set_command(result, loc, dynasty, denials, command, "ui.council_review.appoint_allowed")) {
            const auto effects = sim::preview_heir_appointment(world, rules, dynasty, member);
            set_cost(review, loc, world, dynasty, {.unity_delta = effects.unity_delta});
            add_consequence(review, loc.format("ui.council_review.heir", {loc::Arg("name", review.subject)}));
            if (effects.passed_over.valid()) {
                const auto name = character_display_name(world, effects.passed_over, names);
                const auto opinion = format_decimal(loc, effects.opinion_delta, 0, true);
                add_consequence(review,
                                loc.format("ui.council_review.appoint_passed_over",
                                           {loc::Arg("name", name), loc::Arg("opinion", opinion)}));
            }
        }
    } else if (choice.action == CouncilAction::Disown) {
        const sim::cmd::Disown command{member};
        const auto denials = sim::check_succession_command(world, rules, dynasty, command);
        if (set_command(result, loc, dynasty, denials, command, "ui.council_review.disown_allowed")) {
            const auto effects = sim::preview_disown(rules);
            set_cost(review, loc, world, dynasty, {.unity_delta = effects.unity_delta});
            const auto opinion = format_decimal(loc, effects.opinion_delta, 0, true);
            const auto loyalty = format_decimal(loc, effects.loyalty_delta, 0, true);
            add_consequence(review,
                            loc.format("ui.council_review.disowned",
                                       {loc::Arg("name", review.subject),
                                        loc::Arg("opinion", opinion),
                                        loc::Arg("loyalty", loyalty)}));
            const auto& grants = world.family().land_grants;
            if (std::ranges::find(grants, member, &sim::family::LandGrant::holder) != grants.end())
                add_consequence(review, loc.format("ui.council_review.revoked_grants"));
        } else if (!member.valid() && denials.front() == SuccessionDenial::NotAlive) {
            review.reason = loc.format("ui.council_review.choose_member");
        }
    } else {
        review.reason = loc.format("succession.denial.unknown");
    }
    return result;
}

}  // namespace pat::game
