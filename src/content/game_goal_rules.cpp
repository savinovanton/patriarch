#include "game_goal_rules.hpp"

#include "pat/sim/crisis/tables.hpp"
#include "pat/sim/game/goal_rules.hpp"

#include <algorithm>
#include <array>
#include <format>

#include "typed_accessors.hpp"

namespace pat::content {

void read_goal_conditions(const data::ContentObject& object, ErrorSink& errors, sim::game::GoalRules& out) {
    using detail::block_of;
    using detail::date_of;
    using detail::i32_of;
    using detail::value_of;

    const auto* goals = block_of(object.object.body, "goals");
    if (goals == nullptr)
        return;

    const auto& survive = *block_of(*goals, "survive");
    out.survive_deadline = date_of(survive, "deadline");
    const auto phase = *value_of<std::int64_t>(survive, "max_phase");
    if (phase > sim::crisis::kMaxPhase) {
        errors.fail(object,
                    survive.find("max_phase")->pos,
                    std::format("goals.survive.max_phase must be at most {}", sim::crisis::kMaxPhase));
    } else {
        out.max_phase = static_cast<std::uint8_t>(phase);
    }
    out.min_stability = i32_of(survive, "min_stability");
    out.lawful_line = *value_of<bool>(survive, "lawful_line");

    const auto& office = *block_of(*goals, "office");
    out.office_months = static_cast<std::uint16_t>(i32_of(office, "hold_months"));
    const auto& slots = *detail::list_of(office, "slots");
    if (slots.empty()) {
        errors.fail(object, office.find("slots")->pos, "goals.office.slots must contain at least one slot");
    }
    out.offices.clear();
    std::array<bool, sim::court::kMaxOfficeTypeSlot + 1> seen{};
    for (const auto& item : slots) {
        const auto slot = *item.get_if<std::int64_t>();
        if (slot > sim::court::kMaxOfficeTypeSlot) {
            errors.fail(object, item.pos, std::format("invalid office slot {} in goals.office.slots", slot));
            continue;
        }
        const auto id = static_cast<sim::court::OfficeTypeId>(slot);
        if (seen[id]) {
            errors.fail(
                object, item.pos, std::format("duplicate office slot {} in goals.office.slots", slot));
            continue;
        }
        seen[id] = true;
        out.offices.push_back(id);
    }
    std::sort(out.offices.begin(), out.offices.end());

    const auto& score = *block_of(*goals, "score");
    out.score_rank = static_cast<std::uint8_t>(i32_of(score, "rank"));
    out.score_snapshots = static_cast<std::uint8_t>(i32_of(score, "snapshots"));
    out.score_not_before = static_cast<std::int16_t>(i32_of(score, "not_before"));

    out.throne_months = static_cast<std::uint16_t>(i32_of(*block_of(*goals, "throne"), "hold_months"));
    out.change_lock_months = static_cast<std::uint16_t>(i32_of(*goals, "change_lock_months"));
    out.failed_free_change = *value_of<bool>(*goals, "failed_free_change");
    out.end_date = date_of(*goals, "end_date");
    if (out.survive_deadline > out.end_date) {
        errors.fail(object, survive.find("deadline")->pos, "goals.survive.deadline is after goals.end_date");
    }
    if (out.score_not_before > out.end_date.year()) {
        errors.fail(object, score.find("not_before")->pos, "goals.score.not_before is after goals.end_date");
    }
}

}  // namespace pat::content
