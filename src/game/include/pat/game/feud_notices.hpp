#pragma once

#include "pat/sim/entity_ids.hpp"
#include "pat/ui/relations_snapshot.hpp"

#include <string>
#include <vector>

namespace pat::core {
class StringInterner;
}

namespace pat::sim {
class World;
}

namespace pat::game {

struct FeudNotice {
    ui::RelationLevel level = ui::RelationLevel::None;
    std::string first;
    std::string second;
    sim::CharacterId a;
    sim::CharacterId b;
};

/// Hide a delayed notice if a death, a change of house or a new conflict level made it obsolete.
[[nodiscard]] bool
current_feud_notice(const sim::World& world, sim::DynastyId actor, const FeudNotice& notice);

/// Compare published snapshots from the same running dynasty session. Start or load with a fresh baseline.
[[nodiscard]] std::vector<FeudNotice> feud_notices(const sim::World& before,
                                                   const sim::World& after,
                                                   sim::DynastyId actor,
                                                   const core::StringInterner* names = nullptr);

}  // namespace pat::game
