#include "pat/game/feud_notices.hpp"

#include "pat/game/world_view.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/world.hpp"

namespace pat::game {
namespace {

ui::RelationLevel notice_level(sim::FeudLevel level) {
    switch (level) {
        case sim::FeudLevel::Cooling:
            return ui::RelationLevel::Cooling;
        case sim::FeudLevel::Rivalry:
            return ui::RelationLevel::Rivalry;
        case sim::FeudLevel::Feud:
            return ui::RelationLevel::Feud;
        case sim::FeudLevel::None:
            break;
    }
    return ui::RelationLevel::None;
}

}  // namespace

bool current_feud_notice(const sim::World& world, sim::DynastyId actor, const FeudNotice& notice) {
    return world.dynasty_mode() && sim::game::is_player(world, actor) &&
           world.feud_pair_ok(notice.a, notice.b) && world.characters().dynasty[notice.a.index()] == actor &&
           notice_level(world.feud_effective_level(notice.a, notice.b)) == notice.level;
}

std::vector<FeudNotice> feud_notices(const sim::World& before,
                                     const sim::World& after,
                                     sim::DynastyId actor,
                                     const core::StringInterner* names) {
    // Character slots can be recycled in demo worlds, so a pre-dynasty snapshot is not a valid baseline.
    if (!before.dynasty_mode() || !after.dynasty_mode() || !sim::game::is_player(after, actor)) {
        return {};
    }
    std::vector<FeudNotice> notices;
    const auto& dynasties = after.characters().dynasty;
    for (const auto& pair : after.feud_rows()) {
        const auto level = pair.effective_level();
        const auto display_level = notice_level(level);
        if (display_level == ui::RelationLevel::None || !after.feud_pair_ok(pair.lo, pair.hi) ||
            dynasties[pair.lo.index()] != actor || level <= before.feud_effective_level(pair.lo, pair.hi)) {
            continue;
        }
        notices.push_back({display_level,
                           character_display_name(after, pair.lo, names),
                           character_display_name(after, pair.hi, names),
                           pair.lo,
                           pair.hi});
    }
    return notices;
}

}  // namespace pat::game
