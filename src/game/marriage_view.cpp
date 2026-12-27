#include "pat/game/marriage_view.hpp"

#include "pat/content/scenario_content.hpp"
#include "pat/game/campaign_menu.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/ui/text.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace pat::game {
namespace {

using Denial = sim::MarriageDenial;
using Availability = ui::MatchAvailability;
using loc::Arg;

ui::MarriageMemberView
member_view(const sim::World& world, const sim::CandidateDisplayNames& names, sim::CharacterId person) {
    ui::MarriageMemberView out;
    out.id = family_id(world, person);
    if (!out.id.valid()) {
        return out;
    }
    const auto& people = world.characters();
    const auto i = person.index();
    out.name = names.person_name(person);
    const auto house = people.dynasty[i];
    if (world.exists(house)) {
        out.house = names.house_name(house);
    }
    out.initials = ui::monogram(out.name);
    out.age = sim::age_years(people.birth_date[i],
                             world.is_archived(person) ? people.death_date[i] : world.today());
    out.female = people.sex[i] == sim::Sex::Female;
    return out;
}

Availability availability_for(Denial reason) {
    switch (reason) {
        case Denial::Betrothed:
            return Availability::Betrothed;
        case Denial::InNegotiation:
            return Availability::InNegotiation;
        case Denial::AlreadyMarried:
            return Availability::Married;
        case Denial::BloodKinship:
        case Denial::BloodKinshipDispensable:
        case Denial::Affinity:
        case Denial::SpiritualKinship:
            return Availability::Related;
        case Denial::TooYoungToBetroth:
        case Denial::GroomTooYoung:
        case Denial::BrideTooYoung:
            return Availability::TooYoung;
        case Denial::Tonsured:
            return Availability::Tonsured;
        case Denial::Mourning:
            return Availability::Mourning;
        default:
            return Availability::Other;
    }
}

ui::Explanation explain(const loc::Localizer& loc, const sim::economy::Breakdown& breakdown) {
    BreakdownTooltip options;
    options.label = [&](const auto& node) { return loc.format(sim::marriage_term_key(node.code)); };
    return breakdown_explanation(loc, breakdown, options);
}

void fill_cost(ui::MarriageProposalView& out,
               const loc::Localizer& loc,
               const sim::World& world,
               const sim::MarriageRules& rules,
               sim::DynastyId actor) {
    if (!world.economy_present()) {
        out.cost.label = loc.format("marriage.envoy.total");
        out.cost.value = loc.format("ui.marriage_inbox.no_fee");
        out.cost.terms.push_back({loc.format("ui.marriage_inbox.reply_within"),
                                  loc.format("marriage.inbox.days_left",
                                             {Arg("n", static_cast<int>(rules.negotiation.answer_days))}),
                                  {},
                                  {}});
        return;
    }
    sim::economy::Breakdown cost;
    out.cost_kop = sim::envoy_cost(rules, out.dispensation, &cost);
    if (world.exists(actor)) {
        out.treasury_kop = world.treasury(sim::economy::AccountRef::of(actor));
    }
    out.cost = explain(loc, cost);
    out.remaining_kop = out.treasury_kop - out.cost_kop;
    out.treasury = format_money(loc, out.treasury_kop);
    out.remaining = format_money(loc, out.remaining_kop);
    if (std::ranges::find(out.denials,
                          static_cast<std::uint16_t>(Denial::InsufficientFunds),
                          &ui::MarriageReason::code) != out.denials.end()) {
        std::vector<CostPart> parts;
        for (std::size_t i = 1; i < cost.size(); ++i) {
            const auto& node = cost.node(static_cast<sim::economy::NodeIndex>(i));
            if (node.parent == sim::economy::kRootNode) {
                parts.push_back({loc.format(sim::marriage_term_key(node.code)), node.value});
            }
        }
        out.shortage = shortage_explanation(loc, parts, out.treasury_kop);
    }
}

}  // namespace

MarriageDisplayNames::MarriageDisplayNames(const loc::Localizer& loc,
                                           const sim::World& world,
                                           const core::StringInterner* names,
                                           const content::ScenarioDefinition* campaign)
    : loc_(loc), world_(world), names_(names),
      campaign_(campaign && (!sim::game::has_game(world) || world.game().setup.scenario_key == campaign->key)
                    ? campaign
                    : nullptr) {}

std::string MarriageDisplayNames::person_name(sim::CharacterId person) const {
    return campaign_ ? campaign_person_name(*campaign_, world_, person, loc_)
                     : character_display_name(world_, person, names_);
}

std::string MarriageDisplayNames::house_name(sim::DynastyId house) const {
    if (campaign_) {
        return campaign_house_name(*campaign_, world_, house, loc_);
    }
    if (names_ && world_.exists(house)) {
        const auto name = sim::candidate_name(*names_, world_.dynasties().name[house.index()]);
        if (!name.empty()) {
            return std::string(name);
        }
    }
    return house_display_name(loc_, world_, house);
}

std::vector<ui::MarriageReason> marriage_denials(const loc::Localizer& loc,
                                                 const sim::MarriageDenials& denials) {
    std::vector<ui::MarriageReason> out;
    out.reserve(denials.size());
    for (const auto reason : denials) {
        out.push_back({static_cast<std::uint16_t>(reason), loc.format(sim::marriage_denial_key(reason))});
    }
    return out;
}

ui::CandidateListView candidate_list_view(const loc::Localizer& loc,
                                          const sim::World& world,
                                          const sim::MarriageRules& rules,
                                          const sim::CandidateQuery& query) {
    constexpr std::array availability_keys{
        "ui.marriage.filter.all", "ui.marriage.filter.available", "ui.marriage.filter.unavailable"};
    constexpr std::array sort_keys{
        "ui.marriage.sort.match", "ui.marriage.sort.relation", "ui.marriage.sort.age"};
    constexpr std::array forecast_keys{
        "ui.marriage.forecast.likely", "ui.marriage.forecast.unclear", "ui.marriage.forecast.unlikely"};

    const MarriageDisplayNames defaults(loc, world, query.names);
    auto search = query;
    if (search.display_names == nullptr) {
        search.display_names = &defaults;
    }
    const auto list = sim::find_candidates(world, rules, search);
    ui::CandidateListView out;
    out.member = member_view(world, *search.display_names, query.member);
    out.search = query.text;
    out.faith = query.faith;
    out.availability_filter = loc.format(availability_keys[static_cast<std::size_t>(query.availability)]);
    out.sort_by = loc.format(sort_keys[static_cast<std::size_t>(query.sort)]);
    out.ascending = query.ascending;
    out.total = list.total;
    out.available_count = list.available_count;
    out.count_label = loc.format("ui.marriage.count",
                                 {Arg("available", static_cast<std::int64_t>(out.available_count)),
                                  Arg("total", static_cast<std::int64_t>(out.total))});
    out.rows.reserve(list.rows.size());
    for (const auto& candidate : list.rows) {
        auto& row = out.rows.emplace_back();
        row.person = member_view(world, *search.display_names, candidate.person);
        row.faith_key = candidate.faith;
        row.availability = candidate.denial ? availability_for(*candidate.denial) : Availability::Free;
        row.availability_label = loc.format(candidate.denial ? sim::marriage_denial_key(*candidate.denial)
                                                             : std::string_view("ui.marriage.free"));
        row.denials = marriage_denials(loc, candidate.denials);
        row.dispensable = candidate.dispensable;
        row.kinship_clear = std::ranges::none_of(candidate.denials, [](Denial reason) {
            return availability_for(reason) == Availability::Related;
        });
        row.relation = candidate.relation;
        row.relation_label = loc.format("ui.marriage.relation",
                                        {Arg("value", format_decimal(loc, candidate.relation, 0, true))});
        row.match_value = candidate.match_value;
        sim::economy::Breakdown score;
        sim::explain_accept_score(candidate.score, score);
        row.match = explain(loc, score);
        row.dowry_kop = candidate.dowry_kop;
        row.dowry = format_money(loc, row.dowry_kop);
        row.forecast = loc.format(forecast_keys[static_cast<std::size_t>(candidate.forecast)]);
    }
    return out;
}

ui::MarriageProposalView marriage_proposal_view(const loc::Localizer& loc,
                                                const sim::World& world,
                                                const sim::MarriageRules& rules,
                                                sim::DynastyId actor,
                                                sim::CharacterId first,
                                                sim::CharacterId second,
                                                bool dispensation,
                                                const sim::FaithPolicy* faith,
                                                const core::StringInterner* names,
                                                const sim::CandidateDisplayNames* display_names) {
    std::optional<sim::family::Negotiation> terms;
    const auto denials = sim::can_send_envoy(world, rules, actor, first, second, dispensation, faith, &terms);
    const MarriageDisplayNames defaults(loc, world, names);
    const auto& display = display_names ? *display_names : defaults;
    ui::MarriageProposalView out;
    out.groom = member_view(world, display, terms ? terms->groom : first);
    out.bride = member_view(world, display, terms ? terms->bride : second);
    out.dispensation = dispensation;
    out.denials = marriage_denials(loc, denials);
    // The invalid actor is reserved for the simulation. A UI request always needs a house.
    if (!actor.valid()) {
        out.denials.push_back({static_cast<std::uint16_t>(Denial::NotYourMember),
                               loc.format(sim::marriage_denial_key(Denial::NotYourMember))});
    }
    out.can_send = out.denials.empty();
    out.free_to_marry = true;
    out.kinship_clear = true;
    for (const auto reason : denials) {
        const auto availability = availability_for(reason);
        if (availability == Availability::Related) {
            out.kinship_clear = false;
        } else if (availability != Availability::Other || reason == Denial::NotAlive ||
                   reason == Denial::SamePerson || reason == Denial::MarriageLimit ||
                   reason == Denial::Pregnant || reason == Denial::Disowned ||
                   reason == Denial::PreviouslyMarried) {
            out.free_to_marry = false;
        }
    }
    out.availability_check =
        loc.format(out.free_to_marry ? "ui.marriage.check.free" : "ui.marriage.check.unavailable");
    out.kinship_check = loc.format(
        out.kinship_clear ? (dispensation ? "ui.marriage.check.dispensation" : "ui.marriage.check.clear")
                          : "ui.marriage.check.related");
    out.dowry_expected_kop = terms ? terms->dowry_kop : 0;
    out.dowry = format_money(loc, out.dowry_expected_kop);
    out.dowry_note = loc.format("ui.marriage.dowry_note");
    fill_cost(out, loc, world, rules, actor);
    return out;
}

}  // namespace pat::game
