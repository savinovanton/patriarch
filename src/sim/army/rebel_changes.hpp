#pragma once

#include "pat/sim/army/commands.hpp"
#include "pat/sim/command_changes.hpp"
#include "pat/sim/world.hpp"

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>

namespace pat::sim::army {

/// A battle or shortage applies disbandment inline, without a second command in the log.
/// Keep just the affected rebel ids and their home districts until the receipt has been applied.
class RebelLosses {
public:
    void capture(const World& world, const cmd::ResolveBattle& battle) {
        const auto& report = *battle.report;
        for (std::size_t i = 0; i < report.sides.size(); ++i) {
            const auto& side = report.sides[i];
            if (side.owner_kind != OwnerKind::Rebels)
                continue;
            const auto& enemy = report.sides[1 - i];
            remember(world,
                     side.army,
                     army_size(side.losses),
                     enemy.owner_kind == OwnerKind::Dynasty ? enemy.owner : DynastyId{},
                     true);
        }
    }

    void capture(const World& world, const cmd::ApplyArmyAttrition& batch) {
        for (const auto& entry : batch.entries) {
            const auto losses = army_size(entry.loss);
            if (losses)
                remember(world, entry.army, losses, {}, false);
        }
    }

    void capture(const World& world, const cmd::DisbandArmy& order) {
        const bool suppressed = order.reason == cmd::ArmyDisbandReason::Defeated;
        if (suppressed || order.reason == cmd::ArmyDisbandReason::Dissolved)
            remember(world, order.army, 0, {}, suppressed);
    }

    void publish(const World& world, CommandChanges& changes, std::size_t index) const {
        for (std::size_t i = 0; i < count_; ++i) {
            const auto& row = rows_[i];
            if (!world.find_army(row.id))
                changes.rebel_ends.push_back(
                    {index - changes.begin, row.home, row.by_house, row.lost_pm, row.suppressed});
        }
    }

private:
    struct Row {
        ArmyId id;
        ProvinceId home;
        DynastyId by_house;
        std::uint16_t lost_pm;
        bool suppressed;
    };

    void remember(const World& world, ArmyId id, std::uint64_t loss, DynastyId by_house, bool suppressed) {
        const auto* unit = world.find_army(id);
        if (!unit || unit->owner_kind != OwnerKind::Rebels)
            return;
        const auto lost_pm = static_cast<std::uint16_t>(loss * kPermille / unit->size());
        rows_[count_++] = {id, unit->home, by_house, lost_pm, suppressed};
    }
    static_assert(cmd::kMaxAttritionEntries >= 2);
    std::array<Row, cmd::kMaxAttritionEntries> rows_;
    std::size_t count_ = 0;
};

}  // namespace pat::sim::army
