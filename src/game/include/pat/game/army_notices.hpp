#pragma once

#include "pat/game/army_context.hpp"
#include "pat/ui/army_dispatch_window.hpp"
#include "pat/ui/army_roster_window.hpp"

#include <vector>

namespace pat::game {

enum class ArmyNoticeKind { Battle, Uprising, Arrears };

struct ArmyNotice {
    ArmyNoticeKind kind = ArmyNoticeKind::Battle;
    ui::ArmyBulletinView bulletin;
    ui::ArmyRosterRequest follow;
    /// Map notices use this province, never interpret Map.target as an army identifier.
    sim::ProvinceId province;
};

/// Compare consecutive publications from the same campaign/viewer. On load, use the loaded world as
/// the baseline. Existing reports, rebels and unchanged debt do not produce notices. No pause policy
/// or mutable cursor lives here; the host advances its baseline after consuming the returned notices.
[[nodiscard]] std::vector<ArmyNotice> army_notices(const sim::World& previous, const ArmyContext&);

/// Recheck a queued notice when following it. Removed or newly hidden targets fall back to the list.
[[nodiscard]] ui::ArmyRosterRequest army_notice_follow(const ArmyContext&, const ArmyNotice&);

}  // namespace pat::game
