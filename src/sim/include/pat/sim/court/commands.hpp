#pragma once

#include "pat/sim/command.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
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

/// Installs court content, the court.holders boundary pass and the monthly court systems.
/// If the economy is installed, register it before calling this function.
void install_court_systems(Simulation& simulation,
                           std::shared_ptr<const CourtRules> rules,
                           std::shared_ptr<const EmperorSource> emperor = {},
                           std::shared_ptr<const ServantNames> names = {});

/// Metadata of an applied office command that E11 needs even after the seat has changed again.
/// The index is relative to the beginning of the tick's command journal.
struct OfficeChange {
    std::size_t command_index = 0;
    CharacterId holder;
    DynastyId house;
    CharacterId appointer;
    ProvinceId province;
    DynastyId petitioner;
    court::OfficeTypeId type = 0;
    /// 0 = appointment, 1..5 = resignation, 11..14 = dismissal (court-model section 10.1).
    std::uint8_t end_reason = 0;
};

/// Metadata of an applied hire or release that E11 needs even after the row is gone.
struct ServantChange {
    std::size_t command_index = 0;
    DynastyId dynasty;
    court::ServantRole role;
    /// 0 = hire, 1..5 = release (cmd::ServantFireReason).
    std::uint8_t end_reason = 0;
};

struct FavorChange {
    std::size_t command_index = 0;
    DynastyId dynasty;
    std::int8_t crossed = 0;
};

/// E31 needs the supporting house at the wedding boundary, before later commands can change faith.
struct MixedMarriageChange {
    std::size_t command_index = 0;
    DynastyId recipient;
};

/// Sparse scratch data for the current tick. Reconstructed on replay along with the command journal.
struct CourtJournal {
    std::size_t begin = 0;
    std::vector<OfficeChange> offices = {};
    std::vector<ServantChange> servants = {};
    std::vector<FavorChange> favor = {};
    std::vector<MixedMarriageChange> mixed_marriages = {};
};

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
/// Drop seats that no longer exist and return gifts on petitions cancelled by the court.
void retire_closed_vacancies(World& world, const CourtRules& rules);

/// Scheduled seats in type and locus order, bounded by the remaining capacity of the vacancy table.
[[nodiscard]] std::vector<Command> new_court_vacancies(const World& world, const CourtRules& rules);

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

/// Returns internal releases for extinct houses or retirement, in ServantId order.
[[nodiscard]] std::vector<Command> due_servant_releases(const World& world, const CourtRules& rules);

}  // namespace pat::sim
