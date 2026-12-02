#pragma once

#include "pat/sim/command.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace pat::sim {

class Simulation;

/// The crown's acting head until the throne system supplies its own source (court-model D12).
class EmperorSource {
public:
    virtual ~EmperorSource() = default;
    [[nodiscard]] virtual CharacterId current(const World& world) const;
};

/// Installs the immutable content and the same-tick court.holders boundary pass (E10-T06).
void install_court_systems(Simulation& simulation,
                           std::shared_ptr<const CourtRules> rules,
                           std::shared_ptr<const EmperorSource> emperor = {});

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

/// Sparse scratch data for the current tick. Reconstructed on replay along with the command journal.
struct OfficeJournal {
    std::size_t begin = 0;
    std::vector<OfficeChange> changes = {};
};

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

/// Returns only the internal office releases due on this boundary, in OfficeId order (D10).
[[nodiscard]] std::vector<Command> due_office_releases(const World& world, const CourtRules& rules);

}  // namespace pat::sim
