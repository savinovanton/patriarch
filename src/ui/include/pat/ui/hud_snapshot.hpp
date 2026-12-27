#pragma once

#include "pat/ui/explanation.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Board 01 counters and alert labels use numbers and string-table keys. The bridge localizes detailed
// explanations and exact amounts when it builds the snapshot, including after a locale switch.

namespace pat::ui {

/// What the third line of a resource of the top bar says.
enum class HudNote : std::uint8_t {
    Delta,     // the monthly change with a sign: "+42 / мес." (green when positive, red when negative)
    Capacity,  // the limit: "из 1 600"
    Caption,   // a fixed caption of the resource: "при дворе" (ui.hud.res.<key>.note)
};

/// One resource counter of the top bar.
struct HudResource {
    std::string
        key;  // icon and label: treasury, prestige, influence, piety, militia, suspicion (ui.res.<key>)
    std::int64_t value = 0;     // shown with group separators; the treasury also as roubles (ui.fmt.rouble)
    std::int64_t delta = 0;     // change per month, for HudNote::Delta
    std::int64_t capacity = 0;  // for HudNote::Capacity
    HudNote note = HudNote::Delta;
    bool ready = true;  // false: no number or change to report yet
    Explanation tip{};  // empty label keeps the standard one-line hint
};

/// A province of the player's house (list of holdings).
struct HudHolding {
    std::uint32_t id = 0;         // province number of the simulation; the window names an unnamed one by it
    std::string name;             // as content gives it; empty when the content has no name yet
    std::int64_t population = 0;  // thousands of people, shown as "94 т" (ui.fmt.thousands)
};

/// The grain of the house: the sum of the granaries of its provinces. Not a block of the top bar (its six
/// places are the resources of the board); the economy windows show it.
struct HudGrain {
    std::int64_t stock = 0;  // units
    std::int64_t delta = 0;  // change per month, units (signed)
};

/// The bridge supplies active warnings in priority order (influence-model.md, section 11).
enum class AlertTone : std::uint8_t { Attention, Danger };
struct HudAlert {
    // Shared localization keys for the bridge and snapshot producers.
    static constexpr char kSuspicion[] = "ui.hud.alert.suspicion";
    static constexpr char kDiscord[] = "ui.hud.alert.discord";
    static constexpr char kDebt[] = "ui.hud.alert.debt";

    std::string key;
    AlertTone tone = AlertTone::Attention;
    std::int64_t a = 0;
    std::int64_t b = 0;
};

struct InfluenceEntry {
    static constexpr std::size_t kHistoryLimit = 8;
    // Shared localization keys for the bridge and snapshot producers.
    static constexpr char kStart[] = "ui.hud.influence.start";
    static constexpr char kScenario[] = "ui.hud.influence.scenario";
    static constexpr char kMonthly[] = "ui.hud.influence.monthly";
    static constexpr char kPetition[] = "ui.hud.influence.petition";
    static constexpr char kGift[] = "ui.hud.influence.gift";
    static constexpr char kEvent[] = "ui.hud.influence.event";
    static constexpr char kMediation[] = "ui.hud.influence.mediation";
    static constexpr char kOrder[] = "ui.hud.influence.order";

    int day = 0;
    std::string month_key;  // ui.month.march, etc.
    std::string reason_key;
    std::int64_t delta = 0;
    std::string amount{};  // signed exact amount, empty for snapshots with whole-point changes
    bool expense = false;  // preserves the sign of a cost that rounds to zero
};

/// The host controls the lifetime and thresholds of notifications, including dismissal.
enum class InfluenceNotice : std::uint8_t { None, Empty, NearLimit };

/// Separate from the bounded alert list so the founder prompt never displaces a critical alert.
struct HudFounderRisk {
    bool visible = false;
    std::uint32_t member = 0;
    bool can_search = false;
};

/// Everything the heads-up display shows: plain data, no pointers into the simulation.
struct HudSnapshot {
    std::string
        house;  // the player's house in the genitive, as content gives it: "Голицыных" ("РОД ГОЛИЦЫНЫХ")
    std::vector<HudResource> resources;
    HudGrain grain;
    std::vector<HudHolding> holdings;
    std::vector<HudAlert> alerts;
    HudFounderRisk founder_risk{};
    std::vector<InfluenceEntry> influence_history;  // newest first
    InfluenceNotice influence_notice = InfluenceNotice::None;
    std::string influence_balance;  // localized exact balance; empty uses the whole resource value
};

/// Placeholder content matching the mockup (board 01): six resources (board "HUD · Влияние") with the numbers
/// of the board and the house of the mockup. Used for previews and worlds without a player or systems.
[[nodiscard]] HudSnapshot make_test_hud();

}  // namespace pat::ui
