#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/command_changes.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace pat::sim {

class Simulation;
struct OfficeDef;

/// The crown's acting head until the throne system supplies its own source (court-model D12).
class EmperorSource {
public:
    virtual ~EmperorSource() = default;
    [[nodiscard]] virtual CharacterId current(const World& world) const;
};

/// The M1 campaign opts in. Isolated court scenarios can still supply all petitions themselves.
enum class CourtPetitions { Manual, Monthly };

/// Installs court content, the court.holders boundary pass and the monthly court systems.
/// If the economy is installed, register it before calling this function.
void install_court_systems(Simulation& simulation,
                           std::shared_ptr<const CourtRules> rules,
                           std::shared_ptr<const EmperorSource> emperor = {},
                           std::shared_ptr<const ServantNames> names = {},
                           CourtPetitions petitions = CourtPetitions::Manual);

[[nodiscard]] core::Result<void, CommandError> validate_favor_command(const World& world,
                                                                      DynastyId actor,
                                                                      const cmd::GiftToEmperor& command,
                                                                      const CommandContent& content);
[[nodiscard]] core::Result<void, CommandError> validate_favor_command(const World& world,
                                                                      DynastyId actor,
                                                                      const cmd::AdjustFavor& command,
                                                                      const CommandContent& content);
[[nodiscard]] std::int8_t
apply_favor_command(World& world, const cmd::GiftToEmperor& command, const CourtRules& rules);
[[nodiscard]] std::int8_t
apply_favor_command(World& world, const cmd::AdjustFavor& command, const CourtRules& rules);

[[nodiscard]] core::Result<void, CommandError> validate_party_command(const World& world,
                                                                      DynastyId actor,
                                                                      const cmd::AssignParty& command,
                                                                      const CommandContent& content);
void apply_party_command(World& world, const cmd::AssignParty& command);

[[nodiscard]] CharacterId court_emperor(const World& world, const EmperorSource* source);

[[nodiscard]] core::Result<void, CommandError> validate_office_command(const World& world,
                                                                       DynastyId actor,
                                                                       const cmd::AssignOffice& command,
                                                                       const CommandContent& content);
[[nodiscard]] core::Result<void, CommandError> validate_office_command(const World& world,
                                                                       DynastyId actor,
                                                                       const cmd::ResignOffice& command,
                                                                       const CommandContent& content);
[[nodiscard]] core::Result<void, CommandError> validate_office_command(const World& world,
                                                                       DynastyId actor,
                                                                       const cmd::DismissOffice& command,
                                                                       const CommandContent& content);
[[nodiscard]] core::Result<void, CommandError> validate_office_command(const World& world,
                                                                       DynastyId actor,
                                                                       const cmd::EndDisgrace& command,
                                                                       const CommandContent& content);
/// Prepared before removal, while the seat still identifies the holder and house.
[[nodiscard]] std::vector<Command>
disgrace_followups(const World& world, const cmd::DismissOffice& command, const CommandContent& content);

/// Political sanctions can also reach an organizer or deposed ruler who has no office to dismiss.
/// Returns the ordinary one-time court effects, without reversing a non-existent appointment.
[[nodiscard]] std::vector<Command> disgrace_without_office(World& world,
                                                           CharacterId person,
                                                           std::uint16_t days,
                                                           cmd::OfficeDismissReason reason,
                                                           const CommandContent& content);
[[nodiscard]] std::vector<Command> due_disgrace_releases(const World& world);
void apply_end_disgrace(World& world, const cmd::EndDisgrace& command, const CommandContent& content);

[[nodiscard]] OfficeChange apply_office_command(World& world,
                                                DynastyId actor,
                                                const cmd::AssignOffice& command,
                                                const CommandContent& content);
[[nodiscard]] OfficeChange apply_office_command(World& world,
                                                DynastyId actor,
                                                const cmd::ResignOffice& command,
                                                const CommandContent& content);
[[nodiscard]] OfficeChange apply_office_command(World& world,
                                                DynastyId actor,
                                                const cmd::DismissOffice& command,
                                                const CommandContent& content);

[[nodiscard]] core::Result<void, CommandError> validate_office_command(const World& world,
                                                                       DynastyId actor,
                                                                       const cmd::OpenVacancy& command,
                                                                       const CommandContent& content);
[[nodiscard]] core::Result<void, CommandError> validate_office_command(const World& world,
                                                                       DynastyId actor,
                                                                       const cmd::PetitionForOffice& command,
                                                                       const CommandContent& content);
[[nodiscard]] core::Result<void, CommandError> validate_office_command(const World& world,
                                                                       DynastyId actor,
                                                                       const cmd::WithdrawPetition& command,
                                                                       const CommandContent& content);

void apply_petition_command(World& world,
                            DynastyId actor,
                            const cmd::PetitionForOffice& command,
                            const CommandContent& content);
void apply_petition_command(World& world,
                            DynastyId actor,
                            const cmd::WithdrawPetition& command,
                            const CommandContent& content);
[[nodiscard]] core::Result<void, CommandError> validate_office_command(const World& world,
                                                                       DynastyId actor,
                                                                       const cmd::DecideAppointment& command,
                                                                       const CommandContent& content);
void apply_vacancy_command(World& world, const cmd::OpenVacancy& command, const CourtRules& rules);
[[nodiscard]] std::optional<OfficeChange>
apply_appointment_command(World& world, const cmd::DecideAppointment& command, const CommandContent& content);
/// Must run before application consumes the petitions.
[[nodiscard]] std::vector<Command> appointment_followups(const World& world,
                                                         const cmd::DecideAppointment& command,
                                                         const CommandContent& content);
/// Counts regional seats under the same cap as already assigned offices.
[[nodiscard]] std::size_t free_office_seat_count(const World& world, const OfficeDef& definition);
/// Withdraw through the normal command boundary before erasing the seats they name.
struct CourtRetirements {
    std::vector<Command> withdrawals;
    std::vector<court::VacancyId> closed;
};
[[nodiscard]] CourtRetirements due_court_retirements(const World& world, const CourtRules& rules);

/// Scheduled seats in type and locus order, bounded by the remaining capacity of the vacancy table.
[[nodiscard]] std::vector<Command>
new_court_vacancies(const World& world, const CourtRules& rules, std::span<const ProvinceId> region = {});

/// Returns only the internal office releases due on this boundary, in OfficeId order (D10).
[[nodiscard]] std::vector<Command> due_office_releases(const World& world, const CourtRules& rules);

[[nodiscard]] core::Result<void, CommandError> validate_servant_command(const World& world,
                                                                        DynastyId actor,
                                                                        const cmd::HireServant& command,
                                                                        const CommandContent& content);
[[nodiscard]] core::Result<void, CommandError> validate_servant_command(const World& world,
                                                                        DynastyId actor,
                                                                        const cmd::FireServant& command,
                                                                        const CommandContent& content);
[[nodiscard]] core::Result<void, CommandError> validate_servant_command(const World& world,
                                                                        DynastyId actor,
                                                                        const cmd::SetServantMarket& command,
                                                                        const CommandContent& content);
[[nodiscard]] ServantChange apply_servant_command(World& world,
                                                  DynastyId actor,
                                                  const cmd::HireServant& command,
                                                  const CommandContent& content);
[[nodiscard]] ServantChange apply_servant_command(World& world, const cmd::FireServant& command);
[[nodiscard]] core::Result<void, CommandError>
validate_servant_command(const World& world,
                         DynastyId actor,
                         const cmd::AdjustServantLoyalty& command,
                         const CommandContent& content);
/// Applies the single validated event adjustment, without any wage or ledger side effect.
void apply_servant_command(World& world, const cmd::AdjustServantLoyalty& command);

/// Returns internal releases for extinct houses or retirement, in ServantId order.
[[nodiscard]] std::vector<Command> due_servant_releases(const World& world, const CourtRules& rules);

}  // namespace pat::sim
