#include "pat/game/army_view.hpp"
#include "pat/game/house_standing.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/army/battle.hpp"
#include "pat/sim/world.hpp"
#include "pat/ui/text.hpp"

namespace pat::game {

std::optional<ui::CommanderView> build_commander_view(const ArmyContext& ctx, sim::army::ArmyId id) {
    const auto* unit = own_army(ctx, id);
    if (!unit || !ctx.world.exists(unit->commander))
        return std::nullopt;

    const auto person = character_snapshot(ctx.loc,
                                           ctx.world,
                                           unit->commander,
                                           ctx.rules.traits,
                                           sim::kDefaultDemography,
                                           ctx.rules.marriage,
                                           ctx.rules.succession,
                                           &ctx.rules,
                                           ctx.names.campaign);
    ui::CommanderView view;
    view.name = ctx.names.campaign ? person.full_name() : army_person(ctx, unit->commander);
    view.initials = ui::monogram(view.name);
    view.portrait = person.portrait_file;
    view.subtitle =
        ctx.loc.format("ui.army.commander.subtitle",
                       {loc::Arg("role", ctx.loc.format(person.role)),
                        loc::Arg("age", ctx.loc.format("ui.age.years", {loc::Arg("n", person.age)}))});
    view.military = sim::army::battle::commander_martial(ctx.world, unit->commander);
    const auto separator = ctx.loc.format("ui.army.commander.separator");
    for (std::size_t i = 0; i < ui::kSkillCount; ++i) {
        if (i == static_cast<std::size_t>(sim::Skill::Martial))
            continue;
        if (!view.other_skills.empty())
            view.other_skills += separator;
        view.other_skills += ctx.loc.format(
            "ui.army.commander.skill",
            {loc::Arg("name", ctx.loc.format(ui::kSkillKeys[i])), loc::Arg("value", person.skills[i])});
    }
    for (const auto& trait : person.traits) {
        if (!view.traits.empty())
            view.traits += separator;
        view.traits += trait;
    }
    if (view.traits.empty())
        view.traits = ctx.loc.format("ui.army.commander.no_traits");
    const auto house = ctx.world.characters().dynasty[unit->commander.index()];
    if (ctx.world.exists(house)) {
        const auto standing = house_standing(ctx.loc, ctx.world, house, ctx.rules.marriage);
        view.honor =
            ctx.loc.format("ui.army.commander.honor",
                           {loc::Arg("value", standing.honor), loc::Arg("rank", standing.honor_rank)});
    }
    view.office = person.office.empty() ? ctx.loc.format("ui.character.office.none") : person.office;
    const auto denials = sim::army::check_commander(ctx.world,
                                                    military_rules(ctx),
                                                    ctx.rules.court,
                                                    {unit->owner_kind, unit->owner},
                                                    unit->commander,
                                                    unit->id,
                                                    unit->tag);
    view.eligibility =
        denials.empty() ? ctx.loc.format("ui.army.commander.eligible") : army_denial(ctx, denials);
    return view;
}

}  // namespace pat::game
