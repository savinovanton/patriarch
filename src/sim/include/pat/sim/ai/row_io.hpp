#pragma once
#include "pat/core/bytes.hpp"
#include "pat/sim/ai/tables.hpp"
namespace pat::sim::ai {
template <class Sink>
void write_frame_fields(Sink& out, const Frame& row) {
    out.i32(row.started.days());
    out.u64(row.pass_seed);
    out.u8(row.goal_index);
    for (const std::uint8_t goal : row.goals) {
        out.u8(goal);
    }
    out.u8(static_cast<std::uint8_t>(row.planner));
    out.u16(row.step);
    out.u64(row.cursor);
    out.u64(row.best_key);
    out.i32(row.best_score);
    out.u16(row.best_tag);
    out.u32(row.wu_spent);
    out.u16(row.ap_reserved);
}

template <class Sink>
void write_log_fields(Sink& out, const LogEntry& row) {
    out.i32(row.date.days());
    out.u8(row.goal);
    out.u8(static_cast<std::uint8_t>(row.outcome));
    out.u16(row.reason);
    out.u16(row.tag);
    out.u64(row.object);
    out.i32(row.utility);
    for (const TopTerm& term : row.top) {
        out.u16(term.code);
        out.i32(term.value);
    }
    out.u16(row.wu);
    out.u8(row.ap);
}

inline bool read_frame_fields(core::ByteReader& in, Frame& row) {
    row.started = Date::from_days(in.i32());
    row.pass_seed = in.u64();
    row.goal_index = in.u8();
    for (std::uint8_t& goal : row.goals) {
        goal = in.u8();
    }
    row.planner = static_cast<PlannerId>(in.u8());
    const bool known = static_cast<unsigned>(row.planner) <= kLastPlannerId;
    row.step = in.u16();
    row.cursor = in.u64();
    row.best_key = in.u64();
    row.best_score = in.i32();
    row.best_tag = in.u16();
    row.wu_spent = in.u32();
    row.ap_reserved = in.u16();
    return in.ok() && known;
}

inline bool read_log_fields(core::ByteReader& in, LogEntry& row) {
    row.date = Date::from_days(in.i32());
    row.goal = in.u8();
    row.outcome = static_cast<Outcome>(in.u8());
    const bool known = static_cast<unsigned>(row.outcome) >= 1 &&
                       static_cast<unsigned>(row.outcome) <= kLastOutcome && row.goal <= kLastGoalKind;
    row.reason = in.u16();
    row.tag = in.u16();
    row.object = in.u64();
    row.utility = in.i32();
    for (TopTerm& term : row.top) {
        term.code = in.u16();
        term.value = in.i32();
    }
    row.wu = in.u16();
    row.ap = in.u8();
    return in.ok() && known;
}

}  // namespace pat::sim::ai
