#include "pat/core/hash_stream.hpp"
#include "pat/sim/ai/tables.hpp"
#include "pat/sim/world.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "sorted_rows.hpp"
#include "state_sections.hpp"

// E17-T03. Version-1 sections 104..109 of the dynasty AI (docs/dev/ai-model.md section 15.1) and the extended
// hash parts 58..61. A section whose content is the default is not written and a part without content is 0
// (ADR-0006 D6/D7), so a world without the AI saves and hashes exactly as before schema 19. One emitter
// defines both the little-endian file fields and the FNV byte representation (the pattern of
// world_army_io.cpp). Loading writes raw rows (the public mutators check today's state, whereas a save is a
// snapshot); here only the shape of a row, the known enumerations, the bounds and the strict order of the
// keys are checked. References (the house of a row exists, has not died out and has an agent), dates,
// counters, the modes of the houses and the sequence numbers of the log are the invariants I-1..I-12 of
// World::check_invariants() once every section has been read.
//
// Layout (every table is `u32 rows | rows x row`, keys strictly ascending; the meta is one bare row):
//   104 ai_meta       u8 enabled, difficulty, flags | u32 wu_carry, next_log_seq, emit_rejected,
//                     race_rejected, passes, partial_passes | i32 started_on                            31 B
//   105 ai_agents     {u32 dynasty, u8 kind, u8 mode, u8 base_tier, u8 tier, i32 tier_until, u8 archetype,
//                     u16 ap, i32 ap_month, i32 due, i32 last_pass, i32 last_command, u8 commit_goal,
//                     u64 commit_object, i32 commit_since, i32 commit_utility}                          48 B
//   106 ai_goals      {u32 dynasty, u8 goal, i32 utility, u8 flags, i32 held_since, i32 bias_pm,
//                     i32 bias_until}                                                                   22 B
//   107 ai_frames     {u32 dynasty, i32 started, u64 pass_seed, u8 goal_index, 2 x u8 goals, u8 planner,
//                     u16 step, u64 cursor, u64 best_key, i32 best_score, u16 best_tag, u32 wu_spent,
//                     u16 ap_reserved}                                                                  50 B
//   108 ai_cooldowns  {u32 dynasty, u8 goal, u64 object, i32 until}                                     17 B
//   109 ai_log        `u32 groups`, ascending dynasty, one group per agent with records:
//                     {u32 dynasty, u8 count 1..64, count x record}, ascending seq; a record is {u32 seq,
//                     i32 date, u8 goal, u8 outcome, u16 reason, u16 tag, u64 object, i32 utility,
//                     3 x {u16 code, i32 value}, u16 wu, u8 ap}                                         47 B
//
// Hash parts (ai-model.md section 15.2): 58 covers the sections 104 and 105, 59 the sections 106 and 108,
// 60 the section 107 and 61 the section 109. A part that covers two sections hashes, for each section that
// is present, its id and its body in the order of the ids, so that the same bytes in two different sections
// cannot collide; every column of every table is in the bytes.

namespace pat::sim {
namespace {

using detail::read_date;
using detail::read_enum;
using detail::write_date;

constexpr std::size_t kMetaBytes = 3 + 6 * 4 + 4;
constexpr std::size_t kAgentRowBytes = 4 + 4 + 4 + 1 + 2 + 4 * 4 + 1 + 8 + 2 * 4;
constexpr std::size_t kGoalRowBytes = 4 + 1 + 4 + 1 + 4 + 4 + 4;
constexpr std::size_t kFrameRowBytes = 4 + 4 + 8 + 1 + ai::kFrameGoals + 1 + 2 + 8 + 8 + 4 + 2 + 4 + 2;
constexpr std::size_t kCooldownRowBytes = 4 + 1 + 8 + 4;
constexpr std::size_t kLogRecordBytes = 4 + 4 + 1 + 1 + 2 + 2 + 8 + 4 + 3 * (2 + 4) + 2 + 1;
constexpr std::size_t kLogGroupHeadBytes = 4 + 1;

// The widths of the layout of ai-model.md section 15.1 (a change is a new schema).
static_assert(kMetaBytes == 31 && kAgentRowBytes == 48 && kGoalRowBytes == 22 && kFrameRowBytes == 50 &&
              kCooldownRowBytes == 17 && kLogRecordBytes == 47);

constexpr std::uint16_t kFirstSection = detail::kSectionAiMeta;
constexpr std::uint16_t kLastSection = detail::kSectionAiLog;

/// The sections of each hash part, ascending (part 58 + index).
constexpr std::array<std::array<std::uint16_t, 2>, 4> kPartSections{{
    {detail::kSectionAiMeta, detail::kSectionAiAgents},
    {detail::kSectionAiGoals, detail::kSectionAiCooldowns},
    {detail::kSectionAiFrames, 0},
    {detail::kSectionAiLog, 0},
}};

/// The records of one agent, as the log section groups them.
struct LogGroup {
    DynastyId dynasty;
    std::vector<ai::LogEntry> records;
};

// ---- writers (file and hash) --------------------------------------------------------------------------

template <class Sink>
void write_meta(Sink& out, const ai::Meta& m) {
    out.u8(m.enabled);
    out.u8(static_cast<std::uint8_t>(m.difficulty));
    out.u8(m.flags);
    out.u32(m.wu_carry);
    out.u32(m.next_log_seq);
    out.u32(m.emit_rejected);
    out.u32(m.race_rejected);
    out.u32(m.passes);
    out.u32(m.partial_passes);
    write_date(out, m.started_on);
}

template <class Sink>
void write_row(Sink& out, const ai::Agent& row) {
    out.u32(row.dynasty.value());
    out.u8(static_cast<std::uint8_t>(row.kind));
    out.u8(static_cast<std::uint8_t>(row.mode));
    out.u8(row.base_tier);
    out.u8(row.tier);
    write_date(out, row.tier_until);
    out.u8(static_cast<std::uint8_t>(row.archetype));
    out.u16(row.ap);
    write_date(out, row.ap_month);
    write_date(out, row.due);
    write_date(out, row.last_pass);
    write_date(out, row.last_command);
    out.u8(row.commit_goal);
    out.u64(row.commit_object);
    write_date(out, row.commit_since);
    out.i32(row.commit_utility);
}

template <class Sink>
void write_row(Sink& out, const ai::Goal& row) {
    out.u32(row.dynasty.value());
    out.u8(static_cast<std::uint8_t>(row.goal));
    out.i32(row.utility);
    out.u8(row.flags);
    write_date(out, row.held_since);
    out.i32(row.bias_pm);
    write_date(out, row.bias_until);
}

template <class Sink>
void write_row(Sink& out, const ai::Frame& row) {
    out.u32(row.dynasty.value());
    write_date(out, row.started);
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
void write_row(Sink& out, const ai::Cooldown& row) {
    out.u32(row.dynasty.value());
    out.u8(static_cast<std::uint8_t>(row.goal));
    out.u64(row.object);
    write_date(out, row.until);
}

template <class Sink>
void write_record(Sink& out, const ai::LogEntry& row) {
    out.u32(row.seq);
    write_date(out, row.date);
    out.u8(row.goal);
    out.u8(static_cast<std::uint8_t>(row.outcome));
    out.u16(row.reason);
    out.u16(row.tag);
    out.u64(row.object);
    out.i32(row.utility);
    for (const ai::TopTerm& term : row.top) {
        out.u16(term.code);
        out.i32(term.value);
    }
    out.u16(row.wu);
    out.u8(row.ap);
}

template <class Sink, class Rows>
void write_rows(Sink& out, const Rows& rows) {
    out.u32(static_cast<std::uint32_t>(rows.size()));
    for (const auto& row : rows) {
        write_row(out, row);
    }
}

/// The flat log (ascending (dynasty, seq)) as groups: `u32 groups | { u32 dynasty, u8 count, records }`.
template <class Sink>
void write_log(Sink& out, const std::vector<ai::LogEntry>& log) {
    std::uint32_t groups = 0;
    for (std::size_t i = 0; i < log.size(); ++i) {
        groups += (i == 0 || log[i].dynasty != log[i - 1].dynasty) ? 1U : 0U;
    }
    out.u32(groups);
    for (std::size_t first = 0; first < log.size();) {
        std::size_t last = first;
        while (last < log.size() && log[last].dynasty == log[first].dynasty) {
            ++last;
        }
        out.u32(log[first].dynasty.value());
        out.u8(static_cast<std::uint8_t>(last - first));  // at most kLogRing: a longer ring is an invariant
        for (std::size_t i = first; i < last; ++i) {
            write_record(out, log[i]);
        }
        first = last;
    }
}

template <class Sink>
void write_body(Sink& out, std::uint16_t id, const ai::State& state) {
    switch (id) {
        case detail::kSectionAiMeta:
            write_meta(out, state.meta);
            break;
        case detail::kSectionAiAgents:
            write_rows(out, state.agents);
            break;
        case detail::kSectionAiGoals:
            write_rows(out, state.goals);
            break;
        case detail::kSectionAiFrames:
            write_rows(out, state.frames);
            break;
        case detail::kSectionAiCooldowns:
            write_rows(out, state.cooldowns);
            break;
        case detail::kSectionAiLog:
            write_log(out, state.log);
            break;
        default:
            break;
    }
}

// ---- readers ------------------------------------------------------------------------------------------

bool read_meta(core::ByteReader& in, ai::Meta& m) {
    m.enabled = in.u8();
    bool known = read_enum(in, m.difficulty, 1, ai::kLastDifficulty);
    m.flags = in.u8();
    m.wu_carry = in.u32();
    m.next_log_seq = in.u32();
    m.emit_rejected = in.u32();
    m.race_rejected = in.u32();
    m.passes = in.u32();
    m.partial_passes = in.u32();
    m.started_on = read_date(in);
    known = known && m.enabled <= 1 && (m.flags & ~ai::kMetaFlagMask) == 0 && m.next_log_seq != 0 &&
            m.partial_passes <= m.passes;
    return in.ok() && known;
}

bool read_row(core::ByteReader& in, ai::Agent& row) {
    row.dynasty = DynastyId(in.u32());
    bool known = read_enum(in, row.kind, 1, ai::kLastAgentKind);
    known = read_enum(in, row.mode, 1, kLastHouseAiMode) && known;
    row.base_tier = in.u8();
    row.tier = in.u8();
    row.tier_until = read_date(in);
    known = read_enum(in, row.archetype, 1, ai::kLastArchetype) && known;
    row.ap = in.u16();
    row.ap_month = read_date(in);
    row.due = read_date(in);
    row.last_pass = read_date(in);
    row.last_command = read_date(in);
    row.commit_goal = in.u8();
    row.commit_object = in.u64();
    row.commit_since = read_date(in);
    row.commit_utility = in.i32();
    return in.ok() && known && row.dynasty.valid();
}

bool read_row(core::ByteReader& in, ai::Goal& row) {
    row.dynasty = DynastyId(in.u32());
    const bool known = read_enum(in, row.goal, 1, ai::kLastGoalKind);
    row.utility = in.i32();
    row.flags = in.u8();
    row.held_since = read_date(in);
    row.bias_pm = in.i32();
    row.bias_until = read_date(in);
    return in.ok() && known && row.dynasty.valid();
}

bool read_row(core::ByteReader& in, ai::Frame& row) {
    row.dynasty = DynastyId(in.u32());
    row.started = read_date(in);
    row.pass_seed = in.u64();
    row.goal_index = in.u8();
    for (std::uint8_t& goal : row.goals) {
        goal = in.u8();
    }
    const bool known = read_enum(in, row.planner, 0, ai::kLastPlannerId);
    row.step = in.u16();
    row.cursor = in.u64();
    row.best_key = in.u64();
    row.best_score = in.i32();
    row.best_tag = in.u16();
    row.wu_spent = in.u32();
    row.ap_reserved = in.u16();
    return in.ok() && known && row.dynasty.valid();
}

bool read_row(core::ByteReader& in, ai::Cooldown& row) {
    row.dynasty = DynastyId(in.u32());
    const bool known = read_enum(in, row.goal, 1, ai::kLastGoalKind);
    row.object = in.u64();
    row.until = read_date(in);
    return in.ok() && known && row.dynasty.valid();
}

bool read_record(core::ByteReader& in, ai::LogEntry& row) {
    row.seq = in.u32();
    row.date = read_date(in);
    row.goal = in.u8();
    bool known = read_enum(in, row.outcome, 1, ai::kLastOutcome) && row.goal <= ai::kLastGoalKind;
    row.reason = in.u16();
    row.tag = in.u16();
    row.object = in.u64();
    row.utility = in.i32();
    for (ai::TopTerm& term : row.top) {
        term.code = in.u16();
        term.value = in.i32();
    }
    row.wu = in.u16();
    row.ap = in.u8();
    return in.ok() && known && row.seq != 0;
}

/// One group of the log: the agent, the number of records (1..kLogRing) and the records, ascending seq.
bool read_row(core::ByteReader& in, LogGroup& group) {
    group.dynasty = DynastyId(in.u32());
    const std::uint8_t count = in.u8();
    if (!in.ok() || !group.dynasty.valid() || count < 1 || count > ai::kLogRing ||
        !in.can_hold(count, kLogRecordBytes)) {
        return false;
    }
    group.records.resize(count);
    for (ai::LogEntry& record : group.records) {
        record.dynasty = group.dynasty;
        if (!read_record(in, record)) {
            return false;
        }
    }
    for (std::size_t i = 1; i < group.records.size(); ++i) {
        if (group.records[i].seq <= group.records[i - 1].seq) {
            return false;
        }
    }
    return true;
}

template <class Rows, class Projection>
bool read_rows(
    core::ByteReader& in, Rows& rows, std::size_t limit, std::size_t row_bytes, Projection projection) {
    return detail::read_ordered_rows(
        in, rows, limit, row_bytes, projection, [](core::ByteReader& reader, auto& row) {
            return read_row(reader, row);
        });
}

}  // namespace

bool World::ai_section_present(std::uint16_t id) const {
    const ai::State& a = ai_;
    switch (id) {
        case detail::kSectionAiMeta:
            return !(a.meta == ai::Meta{});
        case detail::kSectionAiAgents:
            return !a.agents.empty();
        case detail::kSectionAiGoals:
            return !a.goals.empty();
        case detail::kSectionAiFrames:
            return !a.frames.empty();
        case detail::kSectionAiCooldowns:
            return !a.cooldowns.empty();
        case detail::kSectionAiLog:
            return !a.log.empty();
        default:
            return false;
    }
}

void World::ai_write_sections(std::vector<StateSection>& sections) const {
    for (std::uint16_t id = kFirstSection; id <= kLastSection; ++id) {
        if (ai_section_present(id)) {
            StateSection section{id, 1, {}};
            write_body(section.body, id, ai_);
            sections.push_back(std::move(section));
        }
    }
}

const char* World::ai_read_section(std::uint16_t id, core::ByteReader& in) {
    ai::State& a = ai_;
    switch (id) {
        case detail::kSectionAiMeta: {
            ai::Meta meta;
            if (!read_meta(in, meta)) {
                return "invalid ai_meta section";
            }
            a.meta = meta;
            break;
        }
        case detail::kSectionAiAgents: {
            std::vector<ai::Agent> rows;
            if (!read_rows(in, rows, ai::kMaxAgents, kAgentRowBytes, &ai::Agent::dynasty)) {
                return "invalid ai_agents section";
            }
            a.agents = std::move(rows);
            break;
        }
        case detail::kSectionAiGoals: {
            std::vector<ai::Goal> rows;
            // At most every goal of every agent (the goals of M1 are 1..kLastGoalKind).
            if (!read_rows(in, rows, ai::kMaxAgents * ai::kLastGoalKind, kGoalRowBytes, &ai::Goal::key)) {
                return "invalid ai_goals section";
            }
            a.goals = std::move(rows);
            break;
        }
        case detail::kSectionAiFrames: {
            std::vector<ai::Frame> rows;
            if (!read_rows(in, rows, ai::kMaxAgents, kFrameRowBytes, &ai::Frame::dynasty)) {
                return "invalid ai_frames section";
            }
            a.frames = std::move(rows);
            break;
        }
        case detail::kSectionAiCooldowns: {
            std::vector<ai::Cooldown> rows;
            if (!read_rows(in,
                           rows,
                           ai::kMaxAgents * ai::kMaxCooldownsPerAgent,
                           kCooldownRowBytes,
                           &ai::Cooldown::key)) {
                return "invalid ai_cooldowns section";
            }
            a.cooldowns = std::move(rows);
            break;
        }
        case detail::kSectionAiLog: {
            std::vector<LogGroup> groups;
            if (!read_rows(
                    in, groups, ai::kMaxAgents, kLogGroupHeadBytes + kLogRecordBytes, &LogGroup::dynasty)) {
                return "invalid ai_log section";
            }
            std::vector<ai::LogEntry> log;
            for (LogGroup& group : groups) {
                log.insert(log.end(), group.records.begin(), group.records.end());
            }
            a.log = std::move(log);
            break;
        }
        default:
            return "unknown AI section";
    }
    return in.ok() && in.at_end() ? nullptr : "an AI section is truncated or has extra bytes";
}

std::array<std::uint64_t, 4> World::ai_hash_parts() const {
    // Parts 58..61 (ai-model.md section 15.2). A part without content is 0 (outside `total`).
    std::array<std::uint64_t, 4> parts{};
    for (std::size_t part = 0; part < parts.size(); ++part) {
        core::HashStream hash;
        bool any = false;
        for (const std::uint16_t id : kPartSections[part]) {
            if (id != 0 && ai_section_present(id)) {
                hash.u16(id);
                write_body(hash, id, ai_);
                any = true;
            }
        }
        if (any) {
            parts[part] = detail::nonzero(hash.value());
        }
    }
    return parts;
}

}  // namespace pat::sim
