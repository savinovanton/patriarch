#include "pat/sim/ai/commands.hpp"
#include "pat/sim/ai/row_io.hpp"

namespace pat::sim::ai {
namespace {
void write(core::ByteWriter& out, const cmd::ConfigureAgent& c) {
    out.u32(c.dynasty.value());
    out.u8(static_cast<std::uint8_t>(c.kind));
    out.u8(static_cast<std::uint8_t>(c.mode));
    out.u8(c.base_tier);
    out.u8(static_cast<std::uint8_t>(c.archetype));
    out.u8(c.flags);
}
void write(core::ByteWriter& out, const cmd::SetAiOptions& c) {
    out.u8(c.enabled);
    out.u8(static_cast<std::uint8_t>(c.difficulty));
    out.u8(c.flags);
}
void write(core::ByteWriter& out, const cmd::AdjustAgentGoal& c) {
    out.u32(c.dynasty.value());
    out.u8(c.goal);
    out.i32(c.bias_pm);
    out.i32(c.until.days());
}
void write(core::ByteWriter& out, const cmd::SetAgentTier& c) {
    out.u32(c.dynasty.value());
    out.u8(c.tier);
    out.i32(c.until.days());
    out.u16(c.reason);
}
void write(core::ByteWriter& out, const cmd::AgentCommandRejected& c) {
    out.u32(c.dynasty.value());
    out.u16(c.tag);
    out.u16(c.denial);
    out.u64(c.object);
    out.u8(c.goal);
}
void write(core::ByteWriter& out, const cmd::AgentDeliberated& c) {
    out.u32(c.dynasty.value());
    out.u8(static_cast<std::uint8_t>(c.outcome));
    out.i32(c.next_due.days());
    out.u16(c.ap);
    out.i32(c.ap_month.days());
    out.u32(c.wu);
    out.u8(c.issued);
    if (c.outcome == cmd::AgentPassOutcome::Partial) {
        write_frame_fields(out, c.frame);
    }
    out.u8(static_cast<std::uint8_t>(c.goals.size()));
    for (const Goal& g : c.goals) {
        out.u8(static_cast<std::uint8_t>(g.goal));
        out.i32(g.utility);
        out.u8(g.flags);
        out.i32(g.held_since.days());
    }
    out.u8(c.commit_goal);
    out.u64(c.commit_object);
    out.i32(c.commit_since.days());
    out.i32(c.commit_utility);
    out.u8(static_cast<std::uint8_t>(c.log.size()));
    for (const LogEntry& e : c.log) {
        write_log_fields(out, e);
    }
    out.u8(static_cast<std::uint8_t>(c.cooldowns.size()));
    for (const Cooldown& cd : c.cooldowns) {
        out.u8(static_cast<std::uint8_t>(cd.goal));
        out.u64(cd.object);
        out.i32(cd.until.days());
    }
}
}  // namespace
void write_command(core::ByteWriter& out, const FrameworkCommand auto& c) {
    write(out, c);
}

bool read_command(core::ByteReader& in, CommandType type, CommandPayload& payload) {
    switch (type) {
        case CommandType::ConfigureAgent: {
            cmd::ConfigureAgent c;
            c.dynasty = DynastyId(in.u32());
            c.kind = static_cast<AgentKind>(in.u8());
            c.mode = static_cast<HouseAiMode>(in.u8());
            c.base_tier = in.u8();
            c.archetype = static_cast<Archetype>(in.u8());
            c.flags = in.u8();
            payload = c;
            break;
        }
        case CommandType::SetAiOptions: {
            cmd::SetAiOptions c;
            c.enabled = in.u8();
            c.difficulty = static_cast<Difficulty>(in.u8());
            c.flags = in.u8();
            payload = c;
            break;
        }
        case CommandType::AdjustAgentGoal: {
            cmd::AdjustAgentGoal c;
            c.dynasty = DynastyId(in.u32());
            c.goal = in.u8();
            c.bias_pm = in.i32();
            c.until = Date::from_days(in.i32());
            payload = c;
            break;
        }
        case CommandType::SetAgentTier: {
            cmd::SetAgentTier c;
            c.dynasty = DynastyId(in.u32());
            c.tier = in.u8();
            c.until = Date::from_days(in.i32());
            c.reason = in.u16();
            payload = c;
            break;
        }
        case CommandType::AgentCommandRejected: {
            cmd::AgentCommandRejected c;
            c.dynasty = DynastyId(in.u32());
            c.tag = in.u16();
            c.denial = in.u16();
            c.object = in.u64();
            c.goal = in.u8();
            payload = c;
            break;
        }
        case CommandType::AgentDeliberated: {
            cmd::AgentDeliberated c;
            c.dynasty = DynastyId(in.u32());
            c.outcome = static_cast<cmd::AgentPassOutcome>(in.u8());
            c.next_due = Date::from_days(in.i32());
            c.ap = in.u16();
            c.ap_month = Date::from_days(in.i32());
            c.wu = in.u32();
            c.issued = in.u8();
            if (c.outcome == cmd::AgentPassOutcome::Partial) {
                c.frame.dynasty = c.dynasty;
                if (!read_frame_fields(in, c.frame)) {
                    return false;
                }
            } else if (c.outcome != cmd::AgentPassOutcome::Complete) {
                return false;
            }
            const auto goals_n = in.u8();
            if (!in.ok() || goals_n > kLastGoalKind || !in.can_hold(goals_n, 10)) {
                return false;
            }
            for (std::uint8_t i = 0; i < goals_n; ++i) {
                Goal g;
                g.dynasty = c.dynasty;
                g.goal = static_cast<GoalKind>(in.u8());
                g.utility = in.i32();
                g.flags = in.u8();
                g.held_since = Date::from_days(in.i32());
                c.goals.push_back(g);
            }
            c.commit_goal = in.u8();
            c.commit_object = in.u64();
            c.commit_since = Date::from_days(in.i32());
            c.commit_utility = in.i32();
            const auto log_n = in.u8();
            if (!in.ok() || log_n > 8 || !in.can_hold(log_n, 43)) {
                return false;
            }
            for (std::uint8_t i = 0; i < log_n; ++i) {
                LogEntry e;
                e.dynasty = c.dynasty;
                if (!read_log_fields(in, e)) {
                    return false;
                }
                c.log.push_back(e);
            }
            const auto cd_n = in.u8();
            if (!in.ok() || cd_n > 8 || !in.can_hold(cd_n, 13)) {
                return false;
            }
            for (std::uint8_t i = 0; i < cd_n; ++i) {
                Cooldown cd;
                cd.dynasty = c.dynasty;
                cd.goal = static_cast<GoalKind>(in.u8());
                cd.object = in.u64();
                cd.until = Date::from_days(in.i32());
                c.cooldowns.push_back(cd);
            }
            payload = std::move(c);
            break;
        }
        default:
            return false;
    }
    return in.ok();
}
#define PAT_AI_INSTANTIATE(C) template void write_command(core::ByteWriter&, const cmd::C&);
PAT_AI_INSTANTIATE(ConfigureAgent)
PAT_AI_INSTANTIATE(AgentDeliberated)
PAT_AI_INSTANTIATE(AgentCommandRejected)
PAT_AI_INSTANTIATE(SetAgentTier)
PAT_AI_INSTANTIATE(SetAiOptions)
PAT_AI_INSTANTIATE(AdjustAgentGoal)
#undef PAT_AI_INSTANTIATE
}  // namespace pat::sim::ai
