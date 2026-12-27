#include "pat/game/regency_view.hpp"

#include "pat/game/campaign_labels.hpp"
#include "pat/game/house_succession.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/succession_commands.hpp"
#include "pat/sim/succession_regency.hpp"

#include <string_view>

namespace pat::game {
namespace {

std::string_view kind_key(ui::RegencyKind kind) {
    switch (kind) {
        case ui::RegencyKind::Mother:
            return "succession.regency.kind.mother";
        case ui::RegencyKind::Guardian:
            return "succession.regency.kind.guardian";
        case ui::RegencyKind::Uncle:
            return "succession.regency.kind.uncle";
        case ui::RegencyKind::Council:
            return "succession.regency.kind.council";
        case ui::RegencyKind::Imperial:
            return "succession.regency.kind.imperial";
        case ui::RegencyKind::None:
            break;
    }
    return {};
}

ui::RegencyMemberView member_view(const loc::Localizer& loc,
                                  const sim::World& world,
                                  sim::CharacterId id,
                                  const core::StringInterner* names,
                                  const content::ScenarioDefinition* campaign) {
    const auto member = family_id(world, id);
    if (!member.valid()) {
        return {};
    }
    const auto& people = world.characters();
    const auto as_of = world.is_archived(id) ? people.death_date[id.index()] : world.today();
    return {member,
            character_display_name(loc, world, id, names, campaign),
            sim::age_years(people.birth_date[id.index()], as_of)};
}

}  // namespace

ui::RegencyView regency_view(const loc::Localizer& loc,
                             const sim::World& world,
                             const sim::SuccessionRules& rules,
                             sim::DynastyId dynasty,
                             const sim::TraitCatalog* traits,
                             const core::StringInterner* names,
                             const content::ScenarioDefinition* campaign) {
    ui::RegencyView view;
    const auto verdict =
        sim::validate_regency_command(world, rules, dynasty, sim::cmd::DismissRegent{dynasty});
    view.can_dismiss = verdict.has_value();
    if (!view.can_dismiss) {
        const auto code = verdict.error().code;
        const auto key = sim::succession_denial_key(static_cast<sim::SuccessionDenial>(code));
        view.dismiss_denials.push_back({code, loc.format(key)});
    }

    const auto* row = world.family_regency(dynasty);
    if (row == nullptr) {
        return view;
    }
    view.active = true;
    view.kind = static_cast<ui::RegencyKind>(row->kind);
    view.kind_label = loc.format(kind_key(view.kind));
    view.ward = member_view(loc, world, row->ward, names, campaign);
    view.regent = member_view(loc, world, row->regent, names, campaign);
    view.started = format_date(loc, row->started);
    const auto ends = sim::adulthood_date(world.characters().birth_date[row->ward.index()]);
    view.ends = format_date(loc, ends);
    view.years_left = sim::age_years(world.today(), ends);
    view.checks_done = row->checks_done;
    view.last_risk_permille = row->last_risk_permille;
    view.loyalty = sim::regent_loyalty(world, *row);

    sim::economy::Breakdown risk;
    view.risk_permille = sim::regent_risk(world, rules, *row, traits, &risk);
    view.risk = succession_explanation(loc, risk);

    sim::economy::Breakdown support;
    const auto dismissal = sim::regent_dismissal_support(world, rules, *row, &support);
    view.support_points_raw = dismissal.points;
    view.meets_risk_threshold = dismissal.meets_risk_threshold;
    view.dismiss_support_threshold = rules.dismiss_support_threshold;
    view.dismiss_risk_threshold_permille = rules.dismiss_risk_threshold;
    view.support = succession_explanation(loc, support, true);
    return view;
}

}  // namespace pat::game
