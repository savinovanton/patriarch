#include "pat/core/assert.hpp"
#include "pat/sim/court/appointment.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/eligibility.hpp"
#include "pat/sim/court/favor.hpp"
#include "pat/sim/court/invariants.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <limits>
#include <vector>

namespace pat::sim {
namespace {
constexpr OpinionReason kRejected = 301;
constexpr OpinionReason kGranted = 302;
}  // namespace

std::size_t free_office_seat_count(const World& world, const OfficeDef& definition) {
    const auto& state = world.court();
    const auto limit =
        definition.seats.rule == SeatRule::Fixed ? definition.seats.slots : definition.seats.max;
    const auto used = std::ranges::count(state.offices, definition.slot, &court::Office::type) +
                      std::ranges::count(state.vacancies, definition.slot, &court::Vacancy::type);
    return used < limit ? static_cast<std::size_t>(limit - used) : 0U;
}

void retire_closed_vacancies(World& world, const CourtRules& rules) {
    const auto& state = world.court();
    if (state.vacancies.empty())
        return;
    std::vector<court::VacancyId> closed;
    for (const auto& vacancy : state.vacancies) {
        const auto* def = rules.find_office(vacancy.type);
        if (def == nullptr || court_seat_problem(world, *def, vacancy.locus, nullptr)) {
            closed.push_back(vacancy.id);
            continue;
        }
        // A saved vacancy can precede its opening date. Only a permanent closure cancels it.
        const auto window = office_date_denial(*def, world.today());
        if (window.code == CourtDenial::DateWindowClosed && window.a == 0)
            closed.push_back(vacancy.id);
    }
    // Both tables are sorted by ID. Erasing a vacancy while a petition still refers to it is invalid.
    std::vector<court::PetitionId> cancelled;
    for (const auto& petition : state.petitions) {
        if (std::ranges::binary_search(closed, petition.vacancy) || !world.is_alive(petition.candidate) ||
            world.characters().dynasty[petition.candidate.index()] != petition.petitioner) {
            (void)court::refund_petition_gift(world, petition.petitioner, petition.gift_kop);
            cancelled.push_back(petition.id);
        }
    }
    for (const auto id : cancelled)
        PAT_VERIFY(world.remove_court_petition(id));
    for (const auto id : closed)
        PAT_VERIFY(world.remove_court_vacancy(id));
}

std::vector<Command> new_court_vacancies(const World& world, const CourtRules& rules) {
    std::vector<Command> opened;
    if (!world.dynasty_mode())
        return opened;
    const auto& state = world.court();
    const auto available =
        std::min<std::size_t>(court::kMaxVacancies - state.vacancies.size(),
                              std::numeric_limits<court::VacancyId>::max() - state.meta.next_vacancy_id);
    for (const auto& def : rules.offices) {
        if (opened.size() >= available)
            break;
        // Listed regional seats come from the scenario. An unlisted province is never a governorship.
        if (def.appointer != OfficeAppointer::Emperor || def.seats.rule == SeatRule::Listed ||
            office_date_denial(def, world.today()).code != CourtDenial::None)
            continue;
        auto slots = free_office_seat_count(world, def);
        const auto limit = def.seats.rule == SeatRule::Fixed ? static_cast<std::size_t>(def.seats.slots)
                                                             : world.provinces().size();
        for (std::size_t index = 0; index < limit && slots && opened.size() < available; ++index) {
            const auto locus = static_cast<std::uint32_t>(index);
            if (court_seat_problem(world, def, locus, nullptr) || world.court_office_at(def.slot, locus) ||
                world.court_vacancy_at(def.slot, locus))
                continue;
            opened.push_back({{}, cmd::OpenVacancy{def.slot, locus, court::VacancyReason::NewSeat, {}}});
            --slots;
        }
    }
    return opened;
}

cmd::AssignOffice
court::decided_assignment(const World& world, const Vacancy& vacancy, const cmd::DecideAppointment& command) {
    const auto& winner = command.contenders.front();
    CharacterId patron;
    if (const auto* petition = world.find_court_petition(winner.petition)) {
        const auto head = world.dynasties().head[petition->petitioner.index()];
        if (world.is_alive(head))
            patron = head;
    }
    const auto flags = command.exceptional ? court::kOfficeExceptional : std::uint8_t{0};
    return {vacancy.type, vacancy.locus, winner.candidate, flags, patron};
}

std::vector<Command> appointment_followups(const World& world,
                                           const cmd::DecideAppointment& command,
                                           const CommandContent& content) {
    std::vector<Command> effects;
    if (command.result != court::DecisionResult::Appointed)
        return effects;
    const auto& winner = command.contenders.front();
    const auto emperor = court_emperor(world, content.emperor);
    const auto& balance = content.court->balance;
    const auto opinion = [&](CharacterId candidate, std::int32_t points, OpinionReason reason) {
        if (points != 0 && candidate != emperor && world.is_alive(candidate))
            effects.push_back(
                {{}, cmd::AdjustOpinion{candidate, emperor, core::Fixed32::from_int(points), reason}});
    };
    // Only petitioners can be turned down. A nominee missing from the four-row history still gets
    // the same consequence, but an uninvited imperial candidate never does.
    for (const auto& petition : world.court().petitions) {
        if (petition.vacancy == command.vacancy && petition.candidate != winner.candidate)
            opinion(petition.candidate, -balance.reject_opinion, kRejected);
    }
    opinion(winner.candidate, balance.grant_opinion, kGranted);
    if (balance.favor_on_grant_x100)
        effects.push_back({{}, cmd::AdjustFavor{winner.dynasty, balance.favor_on_grant_x100, 0, kGranted}});
    return effects;
}

std::optional<OfficeChange> apply_appointment_command(World& world,
                                                      const cmd::DecideAppointment& command,
                                                      const CommandContent& content) {
    // Removing the winning vacancy invalidates its row and the petition references.
    auto vacancy = *world.find_court_vacancy(command.vacancy);
    court::Decision row;
    row.vacancy = vacancy.id;
    row.type = vacancy.type;
    row.locus = vacancy.locus;
    row.decided = world.today();
    row.result = command.result;
    row.n = static_cast<std::uint8_t>(command.contenders.size());
    std::ranges::copy(command.contenders, row.contenders.begin());
    PAT_VERIFY(world.append_court_decision(row).has_value());
    if (command.result != court::DecisionResult::Appointed) {
        const auto& balance = content.court->balance;
        if (vacancy.postponed < balance.max_postponements)
            ++vacancy.postponed;
        vacancy.decide_by =
            std::min(vacancy.decide_by + balance.postpone_days, Date::from_days(kSaneDateLimit));
        PAT_VERIFY(world.update_court_vacancy(vacancy));
        return std::nullopt;
    }
    auto assignment = court::decided_assignment(world, vacancy, command);
    // The internal origin is independent of the right of the sovereign's house to dismiss its appointee.
    assignment.flags |= court::kOfficeBySystem;
    const auto emperor = court_emperor(world, content.emperor);
    const auto appointer = world.characters().dynasty[emperor.index()];
    std::vector<court::PetitionId> petitions;
    for (const auto& petition : world.court().petitions) {
        if (petition.vacancy == command.vacancy)
            petitions.push_back(petition.id);
    }
    for (auto id : petitions)
        PAT_VERIFY(world.remove_court_petition(id));
    return apply_office_command(world, appointer, assignment, content);
}

}  // namespace pat::sim
