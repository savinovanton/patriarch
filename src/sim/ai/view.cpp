#include "pat/sim/ai/view.hpp"

#include "pat/sim/ai/budget.hpp"
#include "pat/sim/ai/utility.hpp"
#include "pat/sim/army/province_graph.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/economy/policy.hpp"
#include "pat/sim/marriage_score.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>

namespace pat::sim {
Band wealth_band(std::int64_t kopecks, const ai::AiRules& rules) noexcept {
    return static_cast<Band>(std::upper_bound(rules.wealth_bands.begin(), rules.wealth_bands.end(), kopecks) -
                             rules.wealth_bands.begin());
}
Band skill_band(core::Fixed32 skill) noexcept {
    return static_cast<Band>(std::clamp(skill.raw() / core::Fixed32::from_int(kSkillBandWidth).raw(), 0, 4));
}
bool plot_insider(const World& world, DynastyId viewer, std::uint32_t id) noexcept {
    const auto* plot = world.find_crisis_plot(id);
    return viewer.valid() && plot &&
           (plot->organizer == viewer ||
            std::ranges::any_of(world.crisis_plot_members(id),
                                [viewer](const auto& member) { return member.dynasty == viewer; }));
}
bool plot_visible(const World& world, DynastyId viewer, std::uint32_t id) noexcept {
    const auto* plot = world.find_crisis_plot(id);
    return viewer.valid() && world.exists(viewer) && plot &&
           (plot->exposure_x100 >= kRumourVisibleX100 || (plot->known & crisis::kPlotKnown) != 0 ||
            plot_insider(world, viewer, id));
}
namespace {
bool valid_army_viewer(const World& world, army::Owner viewer) noexcept {
    return (viewer.kind == army::OwnerKind::Dynasty && world.exists(viewer.dynasty)) ||
           (viewer.kind == army::OwnerKind::Crown && !viewer.dynasty.valid());
}
}  // namespace
bool owns_army_province(const World& world, army::Owner viewer, ProvinceId province) noexcept {
    if (!valid_army_viewer(world, viewer) || !world.exists(province)) {
        return false;
    }
    const auto p = province.value();
    if (viewer.kind == army::OwnerKind::Dynasty) {
        return world.provinces().owner[p] == viewer.dynasty;
    }
    return world.economy_present() &&
           world.economy().provinces.owner_kind[p] == static_cast<std::uint8_t>(economy::OwnerKind::Crown);
}
bool army_province_visible(const World& world,
                           army::Owner viewer,
                           ProvinceId province,
                           const army::ProvinceGraph* graph) noexcept {
    if (!valid_army_viewer(world, viewer) || !world.exists(province)) {
        return false;
    }
    if (owns_army_province(world, viewer, province)) {
        return true;
    }
    if (!graph) {
        return false;
    }
    const auto& provinces = world.provinces();
    const auto at = graph->find_node(provinces.name[province.value()]);
    if (at == army::kNoNode) {
        return false;
    }
    const auto adjacent = [&](ProvinceId own) {
        const auto definition = provinces.name[own.index()];
        return std::ranges::any_of(graph->neighbors(at), [&](const auto& neighbor) {
            return graph->node(neighbor.node).definition == definition;
        });
    };
    if (viewer.kind == army::OwnerKind::Dynasty)
        return std::ranges::any_of(world.provinces_of(viewer.dynasty), adjacent);
    for (std::uint32_t p = 0; p < provinces.size(); ++p) {
        const ProvinceId own(p);
        if (owns_army_province(world, viewer, own) && adjacent(own))
            return true;
    }
    return false;
}
bool army_visible(const World& world,
                  army::Owner viewer,
                  const army::Army& row,
                  const army::ProvinceGraph* graph) noexcept {
    if (!valid_army_viewer(world, viewer)) {
        return false;
    }
    if (row.side() == viewer) {
        return true;
    }
    if (row.pos_kind == army::PosKind::OnFront || !world.exists(row.province)) {
        return false;
    }
    if (row.owner_kind == army::OwnerKind::Rebels && owns_army_province(world, viewer, row.province)) {
        return true;
    }
    return graph && army_province_visible(world, viewer, row.province, graph);
}
bool army_visible(const World& world,
                  DynastyId viewer,
                  const army::Army& row,
                  const army::ProvinceGraph* graph) noexcept {
    return army_visible(world, army::Owner{army::OwnerKind::Dynasty, viewer}, row, graph);
}
}  // namespace pat::sim

namespace pat::sim::ai {
Date AiView::today() const noexcept {
    return world_.today();
}
Difficulty AiView::difficulty() const noexcept {
    return world_.ai().meta.difficulty;
}

std::optional<Goal> AiView::prior_goal(GoalKind kind) const {
    if (const auto* row = world_.find_ai_goal(viewer_, kind)) {
        return *row;
    }
    return std::nullopt;
}

bool AiView::cooling_down(GoalKind goal, std::uint64_t object) const {
    const auto* row = world_.find_ai_cooldown(viewer_, goal, object);
    return row && today() < row->until;
}

bool AiView::commitment_active(std::uint64_t object) const {
    if (!object_key_well_formed(object) || !world_.exists(viewer_)) {
        return false;
    }
    const auto id = object_id(object);
    switch (object_kind(object)) {
        case ObjKind::Person:
            return world_.is_alive(CharacterId(id));
        case ObjKind::Vacancy: {
            const auto* vacancy = world_.find_court_vacancy(id);
            return vacancy && vacancy->decide_by > today();
        }
        case ObjKind::Province:
            return world_.exists(ProvinceId(id)) && world_.provinces().owner[id] == viewer_;
        case ObjKind::Army: {
            const auto* army = world_.find_army(id);
            return army && army->owner == viewer_;
        }
        case ObjKind::Plot:
            return std::ranges::any_of(world_.crisis_plot_members(id),
                                       [this](const auto& member) { return member.dynasty == viewer_; });
        case ObjKind::Dynasty:
            return world_.exists(DynastyId(id)) && !world_.dynasty_extinct(DynastyId(id));
        case ObjKind::Claim:
            return world_.find_crisis_claim(CharacterId(id)) != nullptr;
        case ObjKind::Offer: {
            const auto* offer = world_.find_family_negotiation(id);
            return offer && (world_.characters().dynasty[offer->groom.value()] == viewer_ ||
                             world_.characters().dynasty[offer->bride.value()] == viewer_);
        }
        default:
            return false;
    }
}

GoalFacts AiView::goal_facts() const {
    GoalFacts facts;
    const auto own = house(viewer_);
    if (!own) {
        return facts;
    }
    facts.treasury = own->treasury.value_or(0);
    facts.favor_x100 = own->favor.value_or(0);
    facts.suspicion_x100 = own->suspicion.value_or(0);
    if (own->stance) {
        facts.stance = static_cast<crisis::Stance>(*own->stance);
    }
    for (auto id : world_.members_of(viewer_)) {
        const auto row = person(id);
        if (!row || !row->alive) {
            continue;
        }
        const int age = age_years(row->born, today());
        if (row->designated_heir) {
            facts.heir_age = age;
        }
        if (age >= kComingOfAgeYears && !row->spouse.valid() && !row->negotiating_with.valid() &&
            !row->betrothed_to.valid() && !row->tonsured) {
            ++facts.free_adults;
        }
        const auto* disgrace = world_.court_disgrace(id);
        if (disgrace && disgrace->until > today()) {
            ++facts.disgraced;
        }
    }
    for (const auto& seat : world_.court().offices) {
        if (world_.is_alive(seat.holder) && world_.characters().dynasty[seat.holder.value()] == viewer_) {
            ++facts.offices;
        }
    }
    if (const auto account = world_.resolve_account(economy::AccountRef::of(viewer_))) {
        const auto& econ = world_.economy();
        const auto& ledger = econ.accounts;
        auto lines = ledger.open_lines(*account);
        Date latest = kNoDate;
        for (std::size_t month = 0; month < economy::kLedgerRingMonths && econ.meta.closed_months != 0;
             ++month) {
            const auto date = ledger.ring_month_start(month);
            if (date != kNoDate && (latest == kNoDate || date > latest)) {
                latest = date;
                lines = ledger.ring_lines(*account, month);
            }
        }
        facts.monthly_cost = monthly_outflow(lines);
        for (auto province : world_.provinces_of(viewer_)) {
            facts.max_unrest_raw =
                std::max(facts.max_unrest_raw, econ.provinces.unrest[province.value()].raw());
            if (content_ && content_->economy &&
                economy::effective_tax_level(world_, *content_->economy, province) > 0) {
                facts.tax_relief = true;
            }
        }
    }
    if (facts.tax_relief) {
        facts.costs[goal_index(GoalKind::KeepOrder)].ap =
            attention_cost(rules_.command_costs, CommandType::SetTaxPolicy);
    }
    const auto amount = emperor_gift();
    if (amount > 0) {
        facts.gift = true;
        facts.costs[goal_index(GoalKind::GainFavor)] = {
            attention_cost(rules_.command_costs, CommandType::GiftToEmperor), amount};
    }
    const auto& court = world_.crisis();
    facts.phase = court.realm.phase;
    for (const auto& claim : court.claims) {
        facts.own_claim |= claim.house == viewer_;
        if (content_ && content_->crisis) {
            const auto value = crisis::claim_strength(world_,
                                                      claim.claimant,
                                                      crisis::throne_predecessor(world_),
                                                      *content_,
                                                      nullptr,
                                                      nullptr,
                                                      viewer_);
            facts.best_claim = std::max(facts.best_claim, value.strength_x100 / 100);
        }
    }
    for (const auto& report : court.denunciations) {
        if (report.accused == viewer_ && report.filed <= today() &&
            today() - report.filed < rules_.goals.denounced_days) {
            facts.denounced = true;
        }
    }
    for (const auto& army : armies()) {
        if (army.owner_kind == army::OwnerKind::Rebels && world_.exists(army.province) &&
            world_.provinces().owner[army.province.value()] == viewer_) {
            facts.rebels = true;
        }
    }
    return facts;
}

std::optional<HouseView> AiView::house(DynastyId id) const {
    if (!world_.exists(id) || !world_.exists(viewer_)) {
        return std::nullopt;
    }
    HouseView out;
    out.id = id;
    out.head = world_.dynasties().head[id.value()];
    out.honor = world_.dynasties().honor[id.value()];
    out.prestige = world_.dynasties().prestige[id.value()];
    out.name = world_.dynasties().name[id.value()];
    static const MarriageRules defaults = MarriageRules::defaults();
    out.rank = honor_rank(marriage_ ? *marriage_ : defaults, out.honor);
    if (const auto* succession = world_.family_succession(id)) {
        out.designated_heir = succession->designated_heir;
    }
    const auto treasury = world_.treasury(economy::AccountRef::of(id));
    out.wealth = wealth_band(treasury, rules_);
    const auto favor = world_.court_favor_x100(id);
    out.favor_band = static_cast<Band>(std::clamp(favor / 2500, 0, 4));
    if (owns_information(viewer_, id)) {
        out.treasury = treasury;
        out.favor = favor;
        out.suspicion = world_.crisis_suspicion_x100(id);
        if (const auto* stance = world_.find_crisis_stance(id)) {
            out.loyalty = stance->loyalty_x100;
            out.stance = static_cast<std::uint8_t>(stance->stance);
        }
    }
    return out;
}
std::optional<PersonView> AiView::person(CharacterId id) const {
    if (!world_.exists(viewer_) || !world_.exists(id)) {
        return std::nullopt;
    }
    const auto& c = world_.characters();
    const auto i = id.value();
    PersonView out;
    out.id = id;
    out.dynasty = c.dynasty[i];
    out.born = c.birth_date[i];
    out.alive = world_.is_alive(id);
    out.sex = static_cast<std::uint8_t>(c.sex[i]);
    out.spouse = c.spouse[i];
    out.father = c.father[i];
    out.mother = c.mother[i];
    out.name = c.name[i];
    out.marriage_count = c.marriages[i];
    if (const auto* row = world_.family_betrothal_of(id)) {
        out.betrothed_to = row->groom == id ? row->bride : row->groom;
    }
    if (const auto* row = world_.family_negotiation_of(id)) {
        out.negotiating_with = row->groom == id ? row->bride : row->groom;
    }
    if (const auto* status = world_.family_status(id)) {
        out.tonsured = (status->flags & family::kPersonTonsured) != 0;
        out.disowned = (status->flags & family::kPersonDisowned) != 0;
    }
    if (const auto* succession = world_.family_succession(out.dynasty)) {
        out.designated_heir = succession->designated_heir == id;
    }
    for (std::size_t k = 0; k < out.skill_bands.size(); ++k) {
        out.skill_bands[k] = skill_band(c.skills[i][k]);
    }
    if (owns_information(viewer_, out.dynasty)) {
        out.skills = c.skills[i];
        out.loyalty_head = c.loyalty_head[i];
        out.loyalty_emperor = c.loyalty_emperor[i];
        out.health = c.health[i];
        out.fertility = c.fertility[i];
        out.stress = c.stress[i];
        out.piety = c.piety[i];
        out.ambition = c.ambition[i];
        out.education_focus = c.education_focus[i];
        out.education_tutor = c.education_tutor[i];
        out.education_level = c.education_level[i];
        for (auto trait : c.traits[i]) {
            if (trait != 0) {
                out.traits.push_back(trait);
            }
        }
    }
    // TraitDef has no public marker yet. Unknown disclosure is denied, never guessed.
    return out;
}
std::optional<PlotView> AiView::plot(std::uint32_t id) const {
    if (!plot_visible(world_, viewer_, id)) {
        return std::nullopt;
    }
    const auto& plot = *world_.find_crisis_plot(id);
    PlotView out;
    out.id = id;
    out.organizer = plot.organizer;
    out.candidate = plot.candidate;
    const bool own = plot_insider(world_, viewer_, id);
    const auto members = world_.crisis_plot_members(id);
    if (own) {
        out.secrecy = plot.secrecy_x100;
        out.contributions.emplace();
    }
    for (const auto& m : members) {
        out.members.push_back(m.character);
        if (own) {
            out.contributions->push_back(m.contrib);
        }
    }
    out.strength = crisis::plot_strength(world_, id);
    return out;
}
std::optional<core::Fixed32> AiView::opinion(CharacterId from, CharacterId to) const {
    if (!world_.exists(from) || !world_.exists(to) || !world_.exists(viewer_)) {
        return std::nullopt;
    }
    const auto& c = world_.characters();
    if (c.dynasty[from.value()] == viewer_ ||
        (c.dynasty[to.value()] == viewer_ && world_.exists(c.dynasty[from.value()]) &&
         world_.dynasties().head[c.dynasty[from.value()].value()] == from)) {
        return world_.get_opinion(from, to);
    }
    return std::nullopt;
}
std::vector<DynastyId> AiView::houses() const {
    std::vector<DynastyId> out;
    if (!world_.exists(viewer_)) {
        return out;
    }
    for (std::uint32_t i = 0; i < world_.dynasties().size(); ++i) {
        out.emplace_back(i);
    }
    return out;
}
std::vector<CharacterId> AiView::people() const {
    std::vector<CharacterId> out;
    if (!world_.exists(viewer_)) {
        return out;
    }
    for (std::uint32_t i = 0; i < world_.characters().ids.capacity(); ++i) {
        const CharacterId id(i);
        if (world_.exists(id)) {
            out.push_back(id);
        }
    }
    return out;
}
std::optional<ai::Agent> AiView::agent() const {
    if (const auto* row = world_.find_ai_agent(viewer_)) {
        return *row;
    }
    return std::nullopt;
}

std::optional<FinanceView> AiView::finances(DynastyId id) const {
    if (!owns_information(viewer_, id) || !world_.exists(id)) {
        return std::nullopt;
    }
    const auto account = world_.resolve_account(economy::AccountRef::of(id));
    if (!account) {
        return std::nullopt;
    }
    const auto& econ = world_.economy();
    const auto& accounts = econ.accounts;
    FinanceView out;
    out.treasury = accounts.treasury(*account);
    out.opening = accounts.opening(*account);
    const auto lines = accounts.open_lines(*account);
    out.open_lines.assign(lines.begin(), lines.end());
    out.closed_months = econ.meta.closed_months;
    for (std::size_t month = 0; month < economy::kLedgerRingMonths; ++month) {
        const auto closed = accounts.ring_lines(*account, month);
        out.closed_lines[month].assign(closed.begin(), closed.end());
        out.closed_opening[month] = accounts.ring_opening(*account, month);
        out.closed_on[month] = accounts.ring_month_start(month);
    }
    const auto& loans = econ.loans;
    for (std::size_t i = 0; i < loans.size(); ++i) {
        if (loans.borrower[i] == viewer_) {
            out.loans.push_back({loans.loan_id[i],
                                 loans.principal[i],
                                 loans.rate_ppm_year[i],
                                 loans.due[i],
                                 loans.overdue[i] != 0});
        }
    }
    return out;
}
std::vector<ProvinceView> AiView::provinces() const {
    std::vector<ProvinceView> out;
    if (!world_.exists(viewer_)) {
        return out;
    }
    const auto& provinces = world_.provinces();
    const auto& econ = world_.economy();
    for (std::uint32_t i = 0; i < provinces.size(); ++i) {
        ProvinceView row;
        row.id = ProvinceId(i);
        row.owner = provinces.owner[i];
        row.name = provinces.name[i];
        if (econ.meta.present != 0) {
            const auto unrest = econ.provinces.unrest[i];
            row.unrest_band =
                static_cast<Band>(std::clamp(unrest.raw() / core::Fixed32::from_int(25).raw(), 0, 4));
            if (owns_information(viewer_, row.owner)) {
                row.unrest = unrest;
                row.control = econ.provinces.control[i];
                row.mood.emplace();
                for (std::size_t group = 0; group < economy::kGroupCount; ++group) {
                    (*row.mood)[group] = econ.groups.mood[i * economy::kGroupCount + group];
                }
            }
        }
        out.push_back(row);
    }
    return out;
}
std::vector<OfficeView> AiView::offices() const {
    std::vector<OfficeView> out;
    if (!world_.exists(viewer_)) {
        return out;
    }
    for (const auto& office : world_.court().offices) {
        OfficeView row;
        row.id = office.id;
        row.type = office.type;
        row.locus = office.locus;
        row.holder = office.holder;
        row.since = office.since;
        if (world_.exists(office.holder) &&
            owns_information(viewer_, world_.characters().dynasty[office.holder.value()])) {
            row.own_details = office;
        }
        out.push_back(row);
    }
    return out;
}
std::vector<court::Vacancy> AiView::vacancies() const {
    return world_.exists(viewer_) ? world_.court().vacancies : std::vector<court::Vacancy>{};
}
std::vector<PetitionView> AiView::petitions() const {
    std::vector<PetitionView> out;
    if (!world_.exists(viewer_)) {
        return out;
    }
    for (const auto& petition : world_.court().petitions) {
        PetitionView row;
        row.id = petition.id;
        row.vacancy = petition.vacancy;
        row.petitioner = petition.petitioner;
        row.candidate = petition.candidate;
        row.submitted = petition.submitted;
        if (owns_information(viewer_, petition.petitioner)) {
            row.own_details = petition;
        }
        out.push_back(row);
    }
    return out;
}
std::optional<RealmView> AiView::realm() const {
    const auto& row = world_.crisis().realm;
    if (!world_.exists(viewer_) || row.enabled == 0) {
        return std::nullopt;
    }
    return RealmView{row.throne_house,
                     row.line_house,
                     row.emperor,
                     row.phase,
                     row.stability_x100,
                     row.authority_x100,
                     row.illness};
}
std::vector<crisis::Claim> AiView::claims() const {
    return world_.exists(viewer_) ? world_.crisis().claims : std::vector<crisis::Claim>{};
}
std::vector<crisis::ClaimSupport> AiView::claim_support() const {
    return world_.exists(viewer_) ? world_.crisis().support : std::vector<crisis::ClaimSupport>{};
}
std::vector<diplomacy::TreatyRow> AiView::treaties() const {
    std::vector<diplomacy::TreatyRow> out;
    if (!world_.exists(viewer_)) {
        return out;
    }
    for (const auto& row : world_.diplomacy().treaties) {
        if (row.a == viewer_ || row.b == viewer_ || (row.flags & diplomacy::kTreatyPublic) != 0) {
            out.push_back(row);
        }
    }
    return out;
}
std::vector<events::Instance> AiView::event_queue() const {
    std::vector<events::Instance> out;
    if (!world_.exists(viewer_)) {
        return out;
    }
    for (const auto& row : world_.event_state().queue) {
        if (row.recipient == viewer_) {
            out.push_back(row);
        }
    }
    return out;
}
std::vector<army::Army> AiView::armies() const {
    std::vector<army::Army> out;
    if (!world_.exists(viewer_)) {
        return out;
    }
    for (const auto& row : world_.army().armies) {
        if (army_visible(world_, viewer_, row, graph_)) {
            out.push_back(row);
        }
    }
    return out;
}
}  // namespace pat::sim::ai
