#include "pat/core/assert.hpp"
#include "pat/sim/court/ai.hpp"
#include "pat/sim/court/appointment.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/eligibility.hpp"
#include "pat/sim/court/favor.hpp"
#include "pat/sim/court/office_honor.hpp"
#include "pat/sim/court/parties.hpp"
#include "pat/sim/court/payroll.hpp"
#include "pat/sim/court/petition.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/court/servants.hpp"
#include "pat/sim/court_text.hpp"
#include "pat/sim/economy/settlement.hpp"
#include "pat/sim/influence_rules.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/relations_causes.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/traits.hpp"

#include <algorithm>
#include <limits>
#include <optional>
#include <utility>

namespace pat::sim {
namespace {

using OfficeResult = core::Result<void, CommandError>;
using cmd::OfficeResignReason;
using cmd::ServantFireReason;

constexpr std::int32_t kOfficeResignedNote = 3200;
constexpr std::int32_t kOfficeDismissedNote = 3300;
constexpr OpinionReason kDismissed = 303;
constexpr std::int32_t kServantHiredNote = 3900;
constexpr std::int32_t kServantLeftNote = 4000;

/// Wage status and the monthly drift are settled together with the ledger. Only
/// the departure crosses the command boundary, exactly like a voluntary dismissal.
class ServantSystem final : public System {
public:
    [[nodiscard]] std::string_view name() const override { return "court.servants"; }
    [[nodiscard]] Cadence cadence() const override { return Cadence::Monthly; }
    void run(World& world, TickContext& context) override {
        const auto* rules = context.content ? context.content->court : nullptr;
        if (!rules || !world.dynasty_mode() || !world.economy_present() ||
            world.economy().meta.open_month_start !=
                Date::from_ymd(context.date.year(), context.date.month(), 1))
            return;
        const auto& servants = world.court().servants;
        for (std::size_t row = 0; row < servants.size(); ++row) {
            if (servants.arrears[row] >= rules->balance.quit_after_months)
                context.emit({{}, cmd::FireServant{servants.id[row], ServantFireReason::Quit}});
        }
    }
};

class ServantMarketSystem final : public System {
public:
    [[nodiscard]] std::string_view name() const override { return kServantMarketStream; }
    [[nodiscard]] Cadence cadence() const override { return Cadence::Monthly; }
    void run(World& world, TickContext& context) override {
        const auto month = court_month(world.today());
        if (world.dynasty_mode() && month >= 0 && month > world.court().meta.market_month) {
            context.emit(
                {{}, cmd::SetServantMarket{month, world.rng().stream(kServantMarketStream).next_u64()}});
        }
    }
};

OfficeResult reject(Rejection rejection, const char* detail) {
    return OfficeResult::err({rejection, detail});
}

OfficeResult deny(CourtDenial code, Rejection rejection = Rejection::InvalidState) {
    return OfficeResult::err({rejection, court_denial_key(code).data(), static_cast<std::uint16_t>(code)});
}

OfficeResult court_available(const World& world, const CommandContent& content) {
    if (!world.dynasty_mode()) {
        return deny(CourtDenial::NotInDynastyMode);
    }
    if (content.court == nullptr) {
        return deny(CourtDenial::NoCourtRules);
    }
    return OfficeResult::ok();
}

OfficeResult internal_favor_command(const World& world,
                                    DynastyId actor,
                                    DynastyId dynasty,
                                    const CommandContent& content) {
    const auto available = court_available(world, content);
    if (!available) {
        return available;
    }
    if (actor.valid()) {
        return deny(CourtDenial::InternalOnly, Rejection::NotAuthorized);
    }
    if (!world.exists(dynasty)) {
        return deny(CourtDenial::NotInHouse, Rejection::UnknownEntity);
    }
    return OfficeResult::ok();
}

CharacterId emperor_of(const World& world, const CommandContent& content) {
    return court_emperor(world, content.emperor);
}

bool regional(const OfficeDef& def) {
    return def.seats.rule != SeatRule::Fixed;
}

bool is_seat_denial(const OfficeDenial& denial) {
    return denial.code == CourtDenial::NoSuchSeat || denial.code == CourtDenial::SeatOccupied ||
           denial.code == CourtDenial::DateWindowClosed;
}

DynastyId house_of(const World& world, CharacterId person) {
    return world.exists(person) ? world.characters().dynasty[person.index()] : DynastyId{};
}

CharacterId provincial_holder(const World& world, const CourtRules& rules, ProvinceId province) {
    const OfficeDef* preferred = nullptr;
    CharacterId holder;
    for (const court::OfficeId id : world.court_offices_in(province)) {
        const auto& row = *world.find_court_office(id);
        const OfficeDef* def = rules.find_office(row.type);
        if (def != nullptr &&
            (preferred == nullptr || def->administrator_priority > preferred->administrator_priority) &&
            court_seat_open(world, *def, row.locus) && world.is_alive(row.holder) &&
            !world.is_tonsured(row.holder)) {
            preferred = def;
            holder = row.holder;
        }
    }
    return holder;
}

void update_administrator(World& world, const CourtRules& rules, ProvinceId province, CharacterId removed) {
    if (!world.economy_present() || !world.exists(province)) {
        return;
    }
    const CharacterId current = world.economy().provinces.administrator[province.index()];
    if (removed.valid() && current.valid() && current != removed) {
        return;  // A different office or a separate E9 appointment already administers the province.
    }
    const CharacterId preferred = provincial_holder(world, rules, province);
    if (current != preferred) {
        PAT_VERIFY(world.set_province_administrator(province, preferred));
    }
}

court::VacancyReason vacancy_reason(OfficeResignReason reason) {
    switch (reason) {
        case OfficeResignReason::Voluntary:
            return court::VacancyReason::Resigned;
        case OfficeResignReason::Died:
            return court::VacancyReason::HolderDied;
        case OfficeResignReason::Tonsured:
            return court::VacancyReason::Tonsured;
        case OfficeResignReason::Ineligible:
            return court::VacancyReason::Ineligible;
        case OfficeResignReason::SeatClosed:
            return court::VacancyReason::Reform;
    }
    return court::VacancyReason::Reform;
}

court::Vacancy opened_vacancy(const World& world, const OfficeDef& def, const cmd::OpenVacancy& request) {
    return {.type = request.type,
            .locus = request.locus,
            .opened = world.today(),
            .decide_by = std::min(world.today() + def.decision_delay_days, Date::from_days(kSaneDateLimit)),
            .reason = request.reason,
            .previous_holder = request.previous_holder};
}

bool loses_office_trait(const World& world,
                        const CourtRules& rules,
                        const court::Office& row,
                        const OfficeDef& def) {
    return def.grants_trait != 0 &&
           std::ranges::none_of(world.court_offices_of(row.holder), [&](court::OfficeId other) {
               if (other == row.id)
                   return false;
               const OfficeDef* granting = rules.find_office(world.find_court_office(other)->type);
               return granting != nullptr && granting->grants_trait == def.grants_trait;
           });
}

std::uint16_t disgrace_trait(const TraitCatalog* catalog) {
    if (catalog == nullptr)
        return 0;
    if (const auto* trait = catalog->find(kTraitDisgraced);
        trait != nullptr && (trait->key.empty() || trait->key == "disgraced"))
        return trait->id;
    const auto found = std::ranges::find(catalog->definitions, "disgraced", &TraitDef::key);
    return found == catalog->definitions.end() ? 0 : found->id;
}

// Project the removal first. A full trait set can still exchange the last favourite grant
// for disgrace, but a second office granting the same trait keeps it in its slot.
bool can_take_disgrace_trait(const World& world,
                             const CommandContent& content,
                             const court::Office& row,
                             const OfficeDef& def) {
    const auto trait = disgrace_trait(content.traits);
    if (trait == 0)
        return true;
    const auto& catalog = *content.traits;
    if (!loses_office_trait(world, *content.court, row, def)) {
        const auto status = check_grant_trait(world, catalog, row.holder, trait);
        return status == TraitStatus::Ok || status == TraitStatus::AlreadyPresent;
    }
    auto projected = world.characters().traits[row.holder.index()];
    if (check_trait_set(catalog, projected) != TraitStatus::Ok)
        return false;
    std::ranges::replace(projected, def.grants_trait, std::uint16_t{0});
    if (std::ranges::find(projected, trait) == projected.end()) {
        auto slot = std::ranges::find(projected, std::uint16_t{0});
        if (slot == projected.end())
            return false;
        *slot = trait;
    }
    return check_trait_set(catalog, projected) == TraitStatus::Ok;
}

court::DisgraceReason disgrace_reason(cmd::OfficeDismissReason reason) {
    switch (reason) {
        case cmd::OfficeDismissReason::Sovereign:
            return court::DisgraceReason::Sovereign;
        case cmd::OfficeDismissReason::Investigation:
        case cmd::OfficeDismissReason::Purge:
            return court::DisgraceReason::Investigation;
        case cmd::OfficeDismissReason::Event:
            return court::DisgraceReason::Event;
    }
    return court::DisgraceReason::Sovereign;
}

bool disgrace_due(const World& world, const court::Disgrace& row) {
    return row.until <= world.today() || !world.is_alive(row.character);
}

OfficeResult can_disgrace(const World& world, CharacterId person, std::uint16_t days) {
    if (!world.is_alive(person))
        return deny(CourtDenial::NotAlive, Rejection::UnknownEntity);
    if (!world.exists(house_of(world, person)))
        return deny(CourtDenial::NotInHouse);
    if (!is_sane_date(world.today()) || !is_sane_date(world.today() + days))
        return reject(Rejection::InvalidArgument, "invalid disgrace interval");
    const auto* current = world.court_disgrace(person);
    if (current != nullptr && !disgrace_due(world, *current))
        return deny(CourtDenial::Disgraced);
    if (current == nullptr && world.court().disgraces.size() >= court::kMaxDisgraces)
        return reject(Rejection::InvalidState, "court disgrace table full");
    return OfficeResult::ok();
}

void begin_disgrace(World& world,
                    CharacterId person,
                    std::uint16_t days,
                    cmd::OfficeDismissReason reason,
                    const CommandContent& content) {
    const auto until = world.today() + days;
    PAT_VERIFY(world.set_court_disgrace({person, until, disgrace_reason(reason)}));
    if (const auto trait = disgrace_trait(content.traits); trait != 0) {
        const auto status = grant_trait(world, *content.traits, person, trait);
        PAT_ASSERT(status == TraitStatus::Ok || status == TraitStatus::AlreadyPresent,
                   "validated disgrace trait changed before application");
    }
}

std::vector<Command>
penalties_of_disgrace(const World& world, CharacterId person, const CommandContent& content) {
    std::vector<Command> effects;
    const auto emperor = emperor_of(world, content);
    const auto house = house_of(world, person);
    const auto& balance = content.court->balance;
    if (emperor.valid() && emperor != person && balance.dismiss_opinion != 0)
        effects.push_back(
            {{},
             cmd::AdjustOpinion{
                 person, emperor, core::Fixed32::from_int(-balance.dismiss_opinion), kDismissed}});
    if (balance.disgrace_one_off_x100 != 0 && house != world.economy().meta.crown_dynasty)
        effects.push_back({{}, cmd::AdjustFavor{house, -balance.disgrace_one_off_x100, 0, kDismissed}});
    return effects;
}

OfficeChange remove_office(World& world,
                           court::OfficeId id,
                           const CommandContent& content,
                           court::VacancyReason cause,
                           std::uint8_t end_reason,
                           std::int32_t note) {
    const court::Office row = *world.find_court_office(id);
    const auto& rules = *content.court;
    const OfficeDef* def = rules.find_office(row.type);
    OfficeChange change;
    change.holder = row.holder;
    change.house = house_of(world, row.holder);
    change.appointer = emperor_of(world, content);
    change.type = row.type;
    change.end_reason = end_reason;
    if ((row.flags & court::kOfficeProvinceSeat) != 0) {
        change.province = ProvinceId(row.locus);
    }

    PAT_VERIFY(world.remove_court_office(id));
    if (def != nullptr && court_seat_open(world, *def, row.locus)) {
        // A full vacancy table cannot keep an invalid holder. The monthly scan fills the gap later.
        (void)world.add_court_vacancy(opened_vacancy(world, *def, {row.type, row.locus, cause, row.holder}));
    }
    if (def != nullptr && content.traits != nullptr && world.is_alive(row.holder) &&
        loses_office_trait(world, rules, row, *def)) {
        (void)revoke_trait(world, *content.traits, row.holder, def->grants_trait);
    }
    update_administrator(world, rules, change.province, row.holder);
    PAT_VERIFY(world.record_chronicle_note(change.house, row.holder, change.appointer, note + row.type));
    return change;
}

std::optional<OfficeResignReason>
release_reason(const World& world, const CourtRules& rules, const court::Office& row) {
    if (!world.is_alive(row.holder)) {
        return OfficeResignReason::Died;
    }
    if (world.is_tonsured(row.holder)) {
        return OfficeResignReason::Tonsured;
    }
    OfficeEligibilityContext context;
    context.recheck_office = row.id;
    const auto denials = check_office_eligibility(world, rules, row.type, row.locus, row.holder, context);
    if (std::ranges::any_of(denials, [](const OfficeDenial& denial) {
            return is_seat_denial(denial) || denial.code == CourtDenial::NoSuchOfficeType;
        })) {
        return OfficeResignReason::SeatClosed;
    }
    if (office_denials_block(denials, true)) {
        return OfficeResignReason::Ineligible;
    }
    return std::nullopt;
}

}  // namespace

CharacterId EmperorSource::current(const World& world) const {
    return family_acting_head(world, world.economy().meta.crown_dynasty);
}

CharacterId court_emperor(const World& world, const EmperorSource* source) {
    static const EmperorSource crown;
    const CharacterId emperor = (source == nullptr ? crown : *source).current(world);
    return world.is_alive(emperor) ? emperor : CharacterId{};
}

void install_court_systems(Simulation& simulation,
                           std::shared_ptr<const CourtRules> rules,
                           std::shared_ptr<const EmperorSource> emperor,
                           std::shared_ptr<const ServantNames> names,
                           CourtPetitions petitions) {
    if (rules != nullptr) {
        simulation.add_system(std::make_unique<ServantMarketSystem>());
        simulation.add_system(std::make_unique<ServantSystem>());
        court::install_favor_system(simulation, rules, emperor);
        simulation.add_system(court::make_office_honor_system(rules));
        if (petitions == CourtPetitions::Monthly)
            simulation.add_system(court::make_petition_ai_system());
    }
    simulation.set_court_content(std::move(rules), std::move(emperor), std::move(names));
}

OfficeResult validate_favor_command(const World& world,
                                    DynastyId actor,
                                    const cmd::GiftToEmperor& command,
                                    const CommandContent& content) {
    const auto available = court_available(world, content);
    if (!available) {
        return available;
    }
    if (actor != command.dynasty || !world.exists(actor)) {
        return deny(CourtDenial::NotInHouse, Rejection::NotAuthorized);
    }
    if (command.amount_kop <= 0) {
        return deny(CourtDenial::GiftNonPositive, Rejection::InvalidArgument);
    }
    if (world.economy_present() &&
        !economy::can_afford(world, economy::AccountRef::of(actor), command.amount_kop)) {
        return deny(CourtDenial::CannotAfford);
    }
    if (!emperor_of(world, content).valid()) {
        return deny(CourtDenial::NoEmperor);
    }
    return OfficeResult::ok();
}

OfficeResult validate_favor_command(const World& world,
                                    DynastyId actor,
                                    const cmd::AdjustFavor& command,
                                    const CommandContent& content) {
    const auto allowed = internal_favor_command(world, actor, command.dynasty, content);
    if (!allowed) {
        return allowed;
    }
    if (command.crossed < -1 || command.crossed > 1) {
        return reject(Rejection::InvalidArgument, "invalid favor threshold crossing");
    }
    return OfficeResult::ok();
}

OfficeResult validate_party_command(const World& world,
                                    DynastyId actor,
                                    const cmd::AssignParty& command,
                                    const CommandContent& content) {
    const auto allowed = internal_favor_command(world, actor, command.dynasty, content);
    if (!allowed) {
        return allowed;
    }
    if (static_cast<std::uint8_t>(command.party) > court::kLastParty) {
        return reject(Rejection::InvalidArgument, "unknown court party");
    }
    return OfficeResult::ok();
}

namespace {

OfficeResult validate_assignment(const World& world,
                                 DynastyId actor,
                                 const cmd::AssignOffice& command,
                                 const CommandContent& content,
                                 bool resolves_petitions) {
    const auto available = court_available(world, content);
    if (!available) {
        return available;
    }
    const auto& rules = *content.court;
    const OfficeDef* def = rules.find_office(command.type);
    if (def == nullptr) {
        return deny(CourtDenial::NoSuchOfficeType, Rejection::InvalidArgument);
    }
    const auto denials =
        check_office_eligibility(world, rules, command.type, command.locus, command.character);
    if (const auto seat = std::ranges::find_if(denials, is_seat_denial); seat != denials.end()) {
        return deny(seat->code,
                    seat->code == CourtDenial::NoSuchSeat ? Rejection::UnknownEntity
                                                          : Rejection::InvalidState);
    }
    if (def->appointer != OfficeAppointer::Emperor) {
        return deny(CourtDenial::WrongAppointerKind);
    }
    if (actor.valid()) {
        const CharacterId emperor = emperor_of(world, content);
        if (!emperor.valid()) {
            return deny(CourtDenial::NoEmperor);
        }
        if (actor != house_of(world, emperor)) {
            return deny(CourtDenial::NotAppointer, Rejection::NotAuthorized);
        }
    }
    if ((command.flags & ~court::kOfficeExceptional) != 0) {
        return reject(Rejection::InvalidArgument, "unknown appointment flags");
    }
    if (command.patron.valid() && !world.exists(command.patron)) {
        return reject(Rejection::UnknownEntity, "unknown patron");
    }
    const bool exceptional = (command.flags & court::kOfficeExceptional) != 0;
    if (const auto denied = std::ranges::find_if(denials,
                                                 [exceptional](const OfficeDenial& denial) {
                                                     return !exceptional ||
                                                            !is_soft_office_denial(denial.code);
                                                 });
        denied != denials.end()) {
        return deny(denied->code,
                    denied->code == CourtDenial::NotAlive ? Rejection::UnknownEntity
                                                          : Rejection::InvalidState);
    }
    if (!world.exists(house_of(world, command.character))) {
        return deny(CourtDenial::NotInHouse);
    }
    const auto& state = world.court();
    if (state.offices.size() >= court::kMaxOffices ||
        state.meta.next_office_id == std::numeric_limits<court::OfficeId>::max()) {
        return reject(Rejection::InvalidState, "the court office table cannot add a holder");
    }
    const auto* vacancy = world.court_vacancy_at(command.type, command.locus);
    // Filling the reserved seat is allowed. A different province cannot take its last free slot.
    if (regional(*def) &&
        (std::ranges::count(state.offices, command.type, &court::Office::type) >= def->seats.max ||
         (vacancy == nullptr && free_office_seat_count(world, *def) == 0))) {
        return deny(CourtDenial::NoSuchSeat, Rejection::UnknownEntity);
    }
    if (!resolves_petitions && vacancy != nullptr &&
        std::ranges::find(state.petitions, vacancy->id, &court::Petition::vacancy) != state.petitions.end()) {
        return reject(Rejection::InvalidState, "the vacancy has petitions awaiting a decision");
    }
    if (def->grants_trait != 0) {
        if (content.traits == nullptr) {
            return reject(Rejection::InvalidState, "the office requires a trait catalogue");
        }
        if (!office_trait_available(world, *def, command.character, content.traits)) {
            return deny(CourtDenial::ForbiddenTrait);
        }
    }
    return OfficeResult::ok();
}

}  // namespace

OfficeResult validate_office_command(const World& world,
                                     DynastyId actor,
                                     const cmd::AssignOffice& command,
                                     const CommandContent& content) {
    return validate_assignment(world, actor, command, content, false);
}

OfficeResult validate_office_command(const World& world,
                                     DynastyId actor,
                                     const cmd::OpenVacancy& command,
                                     const CommandContent& content) {
    if (const auto available = court_available(world, content); !available)
        return available;
    if (actor.valid())
        return deny(CourtDenial::InternalOnly, Rejection::NotAuthorized);
    const auto* def = content.court->find_office(command.type);
    if (!def)
        return deny(CourtDenial::NoSuchOfficeType, Rejection::InvalidArgument);
    if (!court_seat_open(world, *def, command.locus))
        return deny(CourtDenial::NoSuchSeat);
    if (world.court_office_at(command.type, command.locus) ||
        world.court_vacancy_at(command.type, command.locus))
        return deny(CourtDenial::SeatOccupied);
    const auto reason = static_cast<std::uint8_t>(command.reason);
    if (!reason || reason > court::kLastVacancyReason ||
        (command.previous_holder.valid() && !world.exists(command.previous_holder)))
        return reject(Rejection::InvalidArgument, "invalid vacancy cause");
    const auto& state = world.court();
    if (state.vacancies.size() >= court::kMaxVacancies ||
        state.meta.next_vacancy_id == std::numeric_limits<court::VacancyId>::max())
        return reject(Rejection::InvalidState, "the vacancy table is full");
    if (free_office_seat_count(world, *def) == 0)
        return deny(CourtDenial::NoSuchSeat);
    return OfficeResult::ok();
}

OfficeDenials court::petition_denials(const World& world,
                                      DynastyId actor,
                                      const cmd::PetitionForOffice& command,
                                      const CommandContent& content) {
    if (const auto available = court_available(world, content); !available)
        return {{static_cast<CourtDenial>(available.error().code)}};
    if (!world.exists(actor))
        return {{CourtDenial::NotInHouse}};
    const auto* vacancy = world.find_court_vacancy(command.vacancy);
    if (!vacancy || vacancy->opened > world.today())
        return {{CourtDenial::SeatNotVacant}};
    const auto& rules = *content.court;
    const auto* office = rules.find_office(vacancy->type);
    if (!office)
        return {{CourtDenial::NoSuchOfficeType}};
    if (office->appointer != OfficeAppointer::Emperor)
        return {{CourtDenial::WrongAppointerKind}};
    if (!emperor_of(world, content).valid())
        return {{CourtDenial::NoEmperor}};

    // Relaxed requirements only apply to the emperor's fallback search.
    OfficeDenials reasons;
    if (appointment_eligibility(world,
                                rules,
                                *office,
                                vacancy->locus,
                                command.candidate,
                                false,
                                content.traits,
                                actor,
                                &reasons) != AppointmentEligibility::Regular)
        return reasons;
    const auto& balance = rules.balance;
    const auto capacity = petition_capacity(world,
                                            actor,
                                            command.vacancy,
                                            command.candidate,
                                            static_cast<std::size_t>(balance.max_petitions_per_dynasty));
    if (capacity != CourtDenial::None)
        return {{capacity}};
    if (command.gift_kop < 0 || command.gift_kop > balance.gift_max_kop)
        return {{CourtDenial::GiftInvalid}};
    if (command.gift_kop > 0 && !world.economy_present())
        return {{CourtDenial::NoEconomy}};
    if (!can_pay_petition_gift(world, actor, command.gift_kop))
        return {{CourtDenial::CannotAfford}};
    if (command.flags & ~kPetitionParty)
        return {{CourtDenial::NoServiceCredit}};
    if (command.flags & kPetitionParty) {
        const auto party = party_support_denial(world, rules, actor);
        if (party != CourtDenial::None)
            return {{party}};
    }
    const auto limit = petition_limit_x100(influence_rules(content));
    if (command.influence_x100 > limit)
        return {{CourtDenial::InfluenceAmountInvalid, command.influence_x100, limit}};
    if (const auto missing = influence_shortfall(world, actor, command.influence_x100); missing > 0)
        return {{CourtDenial::InfluenceTooLow, command.influence_x100, missing}};
    return {};
}

OfficeResult validate_office_command(const World& world,
                                     DynastyId actor,
                                     const cmd::PetitionForOffice& command,
                                     const CommandContent& content) {
    const auto reasons = court::petition_denials(world, actor, command, content);
    if (reasons.empty())
        return OfficeResult::ok();
    const auto first = reasons.front().code;
    switch (first) {
        case CourtDenial::GiftInvalid:
        case CourtDenial::NoServiceCredit:
        case CourtDenial::InfluenceAmountInvalid:
            return deny(first, Rejection::InvalidArgument);
        case CourtDenial::NotInHouse:
            return deny(first, Rejection::NotAuthorized);
        case CourtDenial::NoSuchOfficeType:
        case CourtDenial::NoSuchSeat:
            return deny(first, Rejection::UnknownEntity);
        default:
            return deny(first);
    }
}

OfficeResult validate_office_command(const World& world,
                                     DynastyId actor,
                                     const cmd::WithdrawPetition& command,
                                     const CommandContent& content) {
    if (const auto available = court_available(world, content); !available)
        return available;
    const auto* row = world.find_court_petition(command.petition);
    if (!row)
        return deny(CourtDenial::PetitionNotFound, Rejection::UnknownEntity);
    if (command.reason < cmd::WithdrawPetition::kVoluntary ||
        command.reason > cmd::WithdrawPetition::kVacancyClosed)
        return reject(Rejection::InvalidArgument, "unknown petition withdrawal reason");
    if (command.reason == cmd::WithdrawPetition::kVoluntary && row->petitioner != actor)
        return deny(CourtDenial::NotPetitioner, Rejection::NotAuthorized);
    return OfficeResult::ok();
}

OfficeResult validate_office_command(const World& world,
                                     DynastyId actor,
                                     const cmd::DecideAppointment& command,
                                     const CommandContent& content) {
    if (const auto available = court_available(world, content); !available)
        return available;
    if (actor.valid())
        return deny(CourtDenial::InternalOnly, Rejection::NotAuthorized);
    const auto* vacancy = world.find_court_vacancy(command.vacancy);
    if (!vacancy || vacancy->decide_by > world.today())
        return deny(CourtDenial::SeatNotVacant);
    const auto* office = content.court->find_office(vacancy->type);
    if (!office || !court_seat_open(world, *office, vacancy->locus))
        return deny(CourtDenial::NoSuchSeat);
    if (office->appointer != OfficeAppointer::Emperor)
        return deny(CourtDenial::WrongAppointerKind);
    const auto emperor = emperor_of(world, content);
    if (!emperor.valid())
        return deny(CourtDenial::NoEmperor);
    if (world.court().meta.next_decision_seq == std::numeric_limits<court::DecisionSeq>::max())
        return reject(Rejection::InvalidState, "the court decision counter is exhausted");
    if (command.contenders.size() > court::kDecisionContenders ||
        court::appointment_decision(world, *content.court, *vacancy, emperor, content.traits) != command)
        return reject(Rejection::InvalidState, "the appointment does not match the current shortlist");
    if (command.result != court::DecisionResult::Appointed)
        return OfficeResult::ok();
    return validate_assignment(world, {}, court::decided_assignment(world, *vacancy, command), content, true);
}

void apply_vacancy_command(World& world, const cmd::OpenVacancy& command, const CourtRules& rules) {
    PAT_VERIFY(world.add_court_vacancy(opened_vacancy(world, *rules.find_office(command.type), command))
                   .has_value());
}

OfficeResult validate_office_command(const World& world,
                                     DynastyId actor,
                                     const cmd::ResignOffice& command,
                                     const CommandContent& content) {
    const auto available = court_available(world, content);
    if (!available) {
        return available;
    }
    const court::Office* office = world.find_court_office(command.office);
    if (office == nullptr) {
        return deny(CourtDenial::NoSuchSeat, Rejection::UnknownEntity);
    }
    if (command.reason < OfficeResignReason::Voluntary || command.reason > OfficeResignReason::SeatClosed) {
        return reject(Rejection::InvalidArgument, "unknown resignation reason");
    }
    if (command.reason == OfficeResignReason::Voluntary) {
        if (!actor.valid() || actor != house_of(world, office->holder)) {
            return deny(CourtDenial::NotInHouse, Rejection::NotAuthorized);
        }
    } else if (actor.valid()) {
        return deny(CourtDenial::InternalOnly, Rejection::NotAuthorized);
    }
    return OfficeResult::ok();
}

OfficeResult validate_office_command(const World& world,
                                     DynastyId actor,
                                     const cmd::DismissOffice& command,
                                     const CommandContent& content) {
    const auto available = court_available(world, content);
    if (!available) {
        return available;
    }
    const court::Office* office = world.find_court_office(command.office);
    if (office == nullptr) {
        return deny(CourtDenial::NoSuchSeat, Rejection::UnknownEntity);
    }
    if (actor.valid() && actor != office->appointer) {
        return deny(CourtDenial::NotAppointer, Rejection::NotAuthorized);
    }
    if (command.reason < cmd::OfficeDismissReason::Sovereign ||
        command.reason > cmd::OfficeDismissReason::Event) {
        return reject(Rejection::InvalidArgument, "unknown dismissal reason");
    }
    if (command.disgrace_days > content.court->balance.disgrace_max_days) {
        return reject(Rejection::InvalidArgument, "disgrace exceeds the configured maximum");
    }
    if (command.disgrace_days == 0)
        return OfficeResult::ok();

    const auto* def = content.court->find_office(office->type);
    if (def == nullptr)
        return deny(CourtDenial::NoSuchOfficeType, Rejection::UnknownEntity);
    if (auto verdict = can_disgrace(world, office->holder, command.disgrace_days); !verdict)
        return verdict;
    if (!can_take_disgrace_trait(world, content, *office, *def))
        return deny(CourtDenial::ForbiddenTrait);
    return OfficeResult::ok();
}

OfficeResult validate_office_command(const World& world,
                                     DynastyId actor,
                                     const cmd::EndDisgrace& command,
                                     const CommandContent& content) {
    const auto available = court_available(world, content);
    if (!available)
        return available;
    if (actor.valid())
        return deny(CourtDenial::InternalOnly, Rejection::NotAuthorized);
    const auto* row = world.court_disgrace(command.character);
    if (row == nullptr || !disgrace_due(world, *row))
        return reject(Rejection::InvalidState, "no expired disgrace");
    return OfficeResult::ok();
}

std::vector<Command>
disgrace_followups(const World& world, const cmd::DismissOffice& command, const CommandContent& content) {
    const auto* row = world.find_court_office(command.office);
    if (row == nullptr || command.disgrace_days == 0 || !content.court)
        return {};
    return penalties_of_disgrace(world, row->holder, content);
}

std::vector<Command> disgrace_without_office(World& world,
                                             CharacterId person,
                                             std::uint16_t days,
                                             cmd::OfficeDismissReason reason,
                                             const CommandContent& content) {
    if (!days || !court_available(world, content) || days > content.court->balance.disgrace_max_days ||
        !can_disgrace(world, person, days) || !world.court_offices_of(person).empty())
        return {};
    if (const auto trait = disgrace_trait(content.traits); trait != 0) {
        const auto status = check_grant_trait(world, *content.traits, person, trait);
        if (status != TraitStatus::Ok && status != TraitStatus::AlreadyPresent)
            return {};
    }
    begin_disgrace(world, person, days, reason, content);
    PAT_VERIFY(world.record_chronicle_note(
        house_of(world, person), person, emperor_of(world, content), kDisgracedNote));
    return penalties_of_disgrace(world, person, content);
}

OfficeChange apply_office_command(World& world,
                                  DynastyId actor,
                                  const cmd::AssignOffice& command,
                                  const CommandContent& content) {
    const OfficeDef& def = *content.court->find_office(command.type);
    const bool province_seat = regional(def);
    OfficeChange change;
    change.holder = command.character;
    change.house = house_of(world, command.character);
    change.appointer = emperor_of(world, content);
    change.province = province_seat ? ProvinceId(command.locus) : ProvinceId{};
    change.petitioner = house_of(world, command.patron);
    change.type = command.type;
    relations::apply_office_causes(world, content, command, change.appointer);
    if (const auto* vacancy = world.court_vacancy_at(command.type, command.locus)) {
        // Direct grants reject pending petitions. Imperial decisions resolve them after scoring.
        std::vector<court::PetitionId> petitions;
        for (const auto& petition : world.court().petitions)
            if (petition.vacancy == vacancy->id)
                petitions.push_back(petition.id);
        for (const auto id : petitions)
            PAT_VERIFY(world.remove_court_petition(id));
        PAT_VERIFY(world.remove_court_vacancy(vacancy->id));
    }
    std::uint8_t flags = command.flags;
    if (!actor.valid()) {
        flags |= court::kOfficeBySystem;
    }
    if (province_seat) {
        flags |= court::kOfficeProvinceSeat;
    }
    PAT_VERIFY(world
                   .add_court_office({.type = command.type,
                                      .locus = command.locus,
                                      .holder = command.character,
                                      .appointer = actor,
                                      .since = world.today(),
                                      .patron = command.patron,
                                      .flags = flags})
                   .has_value());
    if (def.grants_trait != 0) {
        const auto status = grant_trait(world, *content.traits, command.character, def.grants_trait);
        PAT_ASSERT(status == TraitStatus::Ok || status == TraitStatus::AlreadyPresent,
                   "validated office trait changed before application");
    }
    update_administrator(world, *content.court, change.province, {});
    if (def.honor_on_assign != 0) {
        world.add_honor(change.house, def.honor_on_assign, court::kOfficeAssignedHonorReason);
    }
    PAT_VERIFY(world.record_chronicle_note(
        change.house, command.character, change.appointer, kOfficeAssignedNote + command.type));
    return change;
}

OfficeChange apply_office_command(World& world,
                                  DynastyId,
                                  const cmd::ResignOffice& command,
                                  const CommandContent& content) {
    return remove_office(world,
                         command.office,
                         content,
                         vacancy_reason(command.reason),
                         static_cast<std::uint8_t>(command.reason),
                         kOfficeResignedNote);
}

OfficeChange apply_office_command(World& world,
                                  DynastyId,
                                  const cmd::DismissOffice& command,
                                  const CommandContent& content) {
    constexpr std::uint8_t kDismissalReasonOffset = 10;
    const auto change = remove_office(
        world,
        command.office,
        content,
        court::VacancyReason::Dismissed,
        static_cast<std::uint8_t>(kDismissalReasonOffset + static_cast<std::uint8_t>(command.reason)),
        kOfficeDismissedNote);
    if (command.disgrace_days != 0) {
        begin_disgrace(world, change.holder, command.disgrace_days, command.reason, content);
        const auto honor = content.court->find_office(change.type)->honor_on_assign;
        if (honor != 0)
            world.add_honor(change.house, -honor, court::kOfficeDismissedHonorReason);
        PAT_VERIFY(world.record_chronicle_note(
            change.house, change.holder, change.appointer, kDisgracedNote + change.type));
    }
    return change;
}

std::vector<Command> due_disgrace_releases(const World& world) {
    std::vector<Command> commands;
    for (const auto& row : world.court().disgraces)
        if (disgrace_due(world, row))
            commands.push_back({{}, cmd::EndDisgrace{row.character}});
    return commands;
}

void apply_end_disgrace(World& world, const cmd::EndDisgrace& command, const CommandContent& content) {
    PAT_VERIFY(world.clear_court_disgrace(command.character));
    if (!world.is_alive(command.character))
        return;
    if (const auto trait = disgrace_trait(content.traits); trait != 0)
        (void)revoke_trait(world, *content.traits, command.character, trait);
    const auto house = house_of(world, command.character);
    if (world.exists(house))
        PAT_VERIFY(world.record_chronicle_note(house, command.character, {}, kDisgraceEndedNote));
}

std::vector<Command> due_office_releases(const World& world, const CourtRules& rules) {
    std::vector<Command> commands;
    if (world.dynasty_mode()) {
        for (const court::Office& row : world.court().offices) {
            if (const auto reason = release_reason(world, rules, row)) {
                commands.push_back({{}, cmd::ResignOffice{row.id, *reason}});
            }
        }
    }
    return commands;
}

OfficeResult validate_servant_command(const World& world,
                                      DynastyId actor,
                                      const cmd::HireServant& command,
                                      const CommandContent& content) {
    const auto available = court_available(world, content);
    if (!available) {
        return available;
    }
    if (!world.exists(actor) || world.dynasty_extinct(actor)) {
        return reject(Rejection::NotAuthorized, "hiring requires a living dynasty");
    }
    const auto check =
        check_hire(world, *content.court, content.servant_names, actor, command.role, command.index);
    if (!check.denials.empty()) {
        const auto reason = check.denials.front().code;
        return deny(reason,
                    (reason == CourtDenial::NoSuchRole || reason == CourtDenial::MarketIndexInvalid)
                        ? Rejection::InvalidArgument
                        : Rejection::InvalidState);
    }
    const auto months = court_month(world.today());
    if (!check.candidate || months < 0 || months > std::numeric_limits<std::uint16_t>::max()) {
        return reject(Rejection::InvalidState, "the servant market is unavailable");
    }
    return OfficeResult::ok();
}

OfficeResult validate_servant_command(const World& world,
                                      DynastyId actor,
                                      const cmd::FireServant& command,
                                      const CommandContent& content) {
    const auto available = court_available(world, content);
    if (!available) {
        return available;
    }
    const auto servant = world.find_court_servant(command.servant);
    if (!servant) {
        return deny(CourtDenial::ServantNotFound, Rejection::UnknownEntity);
    }
    if (command.reason < ServantFireReason::Dismissed || command.reason > ServantFireReason::Retired) {
        return reject(Rejection::InvalidArgument, "unknown servant release reason");
    }
    if (command.reason == ServantFireReason::Dismissed) {
        if (actor != servant->dynasty) {
            return deny(CourtDenial::NotYourServant, Rejection::NotAuthorized);
        }
    } else if (actor.valid()) {
        return deny(CourtDenial::InternalOnly, Rejection::NotAuthorized);
    }
    return OfficeResult::ok();
}

OfficeResult validate_servant_command(const World& world,
                                      DynastyId actor,
                                      const cmd::SetServantMarket& command,
                                      const CommandContent& content) {
    const auto available = court_available(world, content);
    if (!available) {
        return available;
    }
    if (actor.valid()) {
        return deny(CourtDenial::InternalOnly, Rejection::NotAuthorized);
    }
    if (command.month < 0 || command.month < world.court().meta.market_month) {
        return reject(Rejection::InvalidArgument, "the servant market cannot move to an earlier month");
    }
    return OfficeResult::ok();
}

ServantChange apply_servant_command(World& world,
                                    DynastyId actor,
                                    const cmd::HireServant& command,
                                    const CommandContent& content) {
    const auto role = static_cast<std::uint8_t>(command.role);
    const auto& definition = *content.court->find_servant_role(role);
    const auto candidate =
        *market_candidate(world.court().meta, actor, definition, command.index, *content.servant_names);
    PAT_VERIFY(world
                   .add_court_servant({.dynasty = actor,
                                       .name = candidate.name,
                                       .birth_year = candidate.birth_year,
                                       .hired_month = static_cast<std::uint16_t>(court_month(world.today())),
                                       .role = command.role,
                                       .sex = static_cast<std::uint8_t>(candidate.sex),
                                       .skill = candidate.skill,
                                       .loyalty = candidate.loyalty,
                                       .wage_kop = candidate.wage_kop,
                                       .portrait = candidate.portrait})
                   .has_value());
    PAT_VERIFY(world.post_money(economy::AccountRef::of(actor),
                                economy::LedgerCode::CourtUpkeep,
                                -candidate.fee_kop) == -candidate.fee_kop);
    PAT_VERIFY(world.record_chronicle_note(actor, {}, {}, kServantHiredNote + role));
    return {.dynasty = actor, .role = command.role};
}

ServantChange apply_servant_command(World& world, const cmd::FireServant& command) {
    const auto servant = *world.find_court_servant(command.servant);
    PAT_VERIFY(world.remove_court_servant(command.servant));
    PAT_VERIFY(world.record_chronicle_note(
        servant.dynasty, {}, {}, kServantLeftNote + static_cast<std::uint8_t>(servant.role)));
    return {.dynasty = servant.dynasty,
            .role = servant.role,
            .end_reason = static_cast<std::uint8_t>(command.reason)};
}

OfficeResult validate_servant_command(const World& world,
                                      DynastyId actor,
                                      const cmd::AdjustServantLoyalty& command,
                                      const CommandContent& content) {
    if (actor.valid())
        return deny(CourtDenial::InternalOnly, Rejection::NotAuthorized);
    if (const auto available = court_available(world, content); !available)
        return available;
    if (!world.find_court_servant(command.servant))
        return deny(CourtDenial::ServantNotFound, Rejection::UnknownEntity);
    return OfficeResult::ok();
}

void apply_servant_command(World& world, const cmd::AdjustServantLoyalty& command) {
    auto servant = *world.find_court_servant(command.servant);
    const auto change = court::servant_loyalty_adjustment(servant, command.delta);
    servant.loyalty = static_cast<std::uint8_t>(servant.loyalty + change.total() / core::Fixed32::one_raw);
    PAT_VERIFY(world.update_court_servant(servant));
}

std::vector<Command> due_servant_releases(const World& world, const CourtRules& rules) {
    std::vector<Command> commands;
    if (!world.dynasty_mode()) {
        return commands;
    }
    const int year = world.today().year();
    const auto& servants = world.court().servants;
    for (std::size_t row = 0; row < servants.size(); ++row) {
        if (world.dynasty_extinct(servants.dynasty[row])) {
            commands.push_back({{}, cmd::FireServant{servants.id[row], ServantFireReason::DynastyExtinct}});
        } else if (court::servant_retired(rules, servants.birth_year[row], year)) {
            commands.push_back({{}, cmd::FireServant{servants.id[row], ServantFireReason::Retired}});
        }
    }
    return commands;
}

}  // namespace pat::sim
