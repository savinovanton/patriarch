#include "pat/core/hash_stream.hpp"
#include "pat/sim/events/state.hpp"
#include "pat/sim/game/tables.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "sorted_rows.hpp"
#include "state_sections.hpp"

// E30-T03. Sections 84..87 of the game (docs/dev/game-start-model.md sections 6 and 16) and the
// extended hash part 64 `Game`: the FNV hash of the four sub-hashes of the sections, as the economy part.
// A world without a game (the observer) writes none of the sections and its part is 0 (outside `total`), so
// it saves and hashes exactly as before schema 17; with a game the setup is always written and an empty
// table is not. One emitter defines both the little-endian file fields and the FNV byte representation
// (the pattern of world_crisis_io.cpp). Loading writes raw rows; here only the shape of a row, the known
// enumerations, the bounds and the strict order of the keys are checked. References, dates, the counters
// and the rules of the slots are checked by World::check_invariants() (GS-1..GS-8) after the whole load.
//
// Layout (every table is `u32 rows | rows x row`, keys strictly ascending; the setup is one bare row;
// text = u8 bytes | UTF-8 bytes):
//   84 game_setup     u8 present | text scenario_key | i32 start_date | u32 player | u8 status, end_reason |
//                     i32 end_date, won_date | u8 flags, goal_changes | i32 last_goal_change |
//                     u32 next_decision_seq | text surname, house_genitive, motto | u8 coat, look
//      version 2      adds u32 founder, founder_father_name for a known founding patronymic
//   85 goals          {u8 slot, goal, state | i32 chosen, hold_since | u8 streak | u32 progress_ppm |
//                     i32 resolved}                                                    by slot, 20 bytes
//   86 key_decisions  {u32 seq | i32 date | u16 tag | u32 arg, event | u8 option, weight | before | after |
//                     i32 after_due | u8 flags}, snapshot = {i32 score, treasury_rub, honor, prestige |
//                     u16 members | u8 offices}                                         by seq, 63 bytes
//      version 2      after all base rows, one {u16 before_favor, after_favor | u32 event_high |
//                     i32 chronicle_param | u32 chronicle_second} per row in seq order, 16 bytes each
//   87 score_history  {i16 year | u32 dynasty | i32 score}                  by (year, dynasty), 10 bytes

namespace pat::sim {
namespace {

using detail::enum_in;
using detail::read_date;
using detail::read_i16;
using detail::write_i16;

constexpr std::size_t kSetupMinBytes = 1 + 1 + 4 + 4 + 2 + 2 * 4 + 2 + 4 + 4 + 3 + 2;
constexpr std::size_t kGoalRowBytes = 3 + 2 * 4 + 1 + 4 + 4;
constexpr std::size_t kSnapshotBytes = 4 * 4 + 2 + 1;
constexpr std::size_t kDecisionRowBytes = 4 + 4 + 2 + 2 * 4 + 2 + 2 * kSnapshotBytes + 4 + 1;
constexpr std::size_t kDecisionDetailBytes = 2 * 2 + 3 * 4;
constexpr std::size_t kScoreRowBytes = 2 + 4 + 4;

// The widths of the layout above (a change is a new schema).
static_assert(kGoalRowBytes == 20 && kDecisionRowBytes == 63 && kDecisionDetailBytes == 16 &&
              kScoreRowBytes == 10);

constexpr std::uint16_t kFirstSection = detail::kSectionGameSetup;
constexpr std::uint16_t kLastSection = detail::kSectionScoreHistory;
constexpr std::size_t kSectionCount = kLastSection - kFirstSection + 1;

/// The key of the GameSetup that the migration creates when the summary names no valid scenario.
constexpr std::string_view kLegacyScenario = "legacy";

bool has_decision_details(const game::KeyDecision& row) {
    return row.before.favor_x100 != game::kUnknownDecisionFavor ||
           row.after.favor_x100 != game::kUnknownDecisionFavor || (row.event >> 32) != 0 ||
           row.chronicle_param != 0 || row.chronicle_second.valid();
}

// ---- writers (file and hash) --------------------------------------------------------------------------

template <class Sink>
void write_date(Sink& out, Date date) {
    out.i32(date.days());
}

/// Texts are bounded by the writers of World (at most 160 bytes); the length is one byte.
template <class Sink>
void write_text(Sink& out, const std::string& text) {
    out.u8(static_cast<std::uint8_t>(text.size()));
    out.bytes(std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

template <class Sink>
void write_setup(Sink& out, const game::Setup& s) {
    out.u8(s.present);
    write_text(out, s.scenario_key);
    write_date(out, s.start_date);
    out.u32(s.player.value());
    out.u8(static_cast<std::uint8_t>(s.status));
    out.u8(static_cast<std::uint8_t>(s.end_reason));
    write_date(out, s.end_date);
    write_date(out, s.won_date);
    out.u8(s.flags);
    out.u8(s.goal_changes);
    write_date(out, s.last_goal_change);
    out.u32(s.next_decision_seq);
    write_text(out, s.custom.surname);
    write_text(out, s.custom.house_genitive);
    write_text(out, s.custom.motto);
    out.u8(s.custom.coat);
    out.u8(s.custom.look);
}

template <class Sink>
void write_row(Sink& out, const game::GoalRow& row) {
    out.u8(row.slot);
    out.u8(static_cast<std::uint8_t>(row.goal));
    out.u8(static_cast<std::uint8_t>(row.state));
    write_date(out, row.chosen);
    write_date(out, row.hold_since);
    out.u8(row.streak);
    out.u32(row.progress_ppm);
    write_date(out, row.resolved);
}

template <class Sink>
void write_snapshot(Sink& out, const game::DecisionSnapshot& s) {
    out.i32(s.score);
    out.i32(s.treasury_rub);
    out.i32(s.honor);
    out.i32(s.prestige);
    out.u16(s.members);
    out.u8(s.offices);
}

template <class Sink>
void write_row(Sink& out, const game::KeyDecision& row) {
    out.u32(row.seq);
    write_date(out, row.date);
    out.u16(row.tag);
    out.u32(row.arg);
    out.u32(static_cast<std::uint32_t>(row.event));
    out.u8(row.option);
    out.u8(row.weight);
    write_snapshot(out, row.before);
    write_snapshot(out, row.after);
    write_date(out, row.after_due);
    out.u8(row.flags);
}

template <class Sink>
void write_row(Sink& out, const game::ScoreRow& row) {
    write_i16(out, row.year);
    out.u32(row.dynasty.value());
    out.i32(row.score);
}

template <class Sink, class Rows>
void write_rows(Sink& out, const Rows& rows) {
    out.u32(static_cast<std::uint32_t>(rows.size()));
    for (const auto& row : rows) {
        write_row(out, row);
    }
}

// Both sinks use the same body, including the optional details. The return value is the section version.
template <class Sink>
std::uint16_t write_body(Sink& out, std::uint16_t id, const game::State& state) {
    switch (id) {
        case detail::kSectionGameSetup:
            write_setup(out, state.setup);
            if (state.setup.founder.valid()) {
                out.u32(state.setup.founder.value());
                out.u32(state.setup.founder_father_name.value());
                return 2;
            }
            break;
        case detail::kSectionGoals:
            write_rows(out, state.goals);
            break;
        case detail::kSectionKeyDecisions:
            write_rows(out, state.decisions);
            if (std::ranges::any_of(state.decisions, has_decision_details)) {
                for (const game::KeyDecision& row : state.decisions) {
                    out.u16(row.before.favor_x100);
                    out.u16(row.after.favor_x100);
                    out.u32(static_cast<std::uint32_t>(row.event >> 32));
                    out.i32(row.chronicle_param);
                    out.u32(row.chronicle_second.value());
                }
                return 2;
            }
            break;
        case detail::kSectionScoreHistory:
            write_rows(out, state.scores);
            break;
        default:
            break;
    }
    return 1;
}

// ---- readers ------------------------------------------------------------------------------------------

/// Reads a one-byte enumeration; false for a value outside [first, last].
template <class Enum>
bool read_enum(core::ByteReader& in, Enum& value, std::uint8_t first, std::uint8_t last) {
    const std::uint8_t raw = in.u8();
    value = static_cast<Enum>(raw);
    return enum_in(raw, first, last);
}

/// A text of at most `max_bytes`; its content (UTF-8, control characters) is checked by the invariants.
bool read_text(core::ByteReader& in, std::string& text, std::size_t max_bytes) {
    const std::uint8_t size = in.u8();
    const auto bytes = in.bytes(size);
    if (!in.ok() || size > max_bytes) {
        return false;
    }
    text.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return true;
}

bool read_setup(core::ByteReader& in, game::Setup& s) {
    s.present = in.u8();
    bool ok = read_text(in, s.scenario_key, game::kMaxScenarioKeyBytes);
    s.start_date = read_date(in);
    s.player = DynastyId(in.u32());
    ok = read_enum(in, s.status, 1, game::kLastGameStatus) && ok;
    ok = read_enum(in, s.end_reason, 0, game::kLastEndReason) && ok;
    s.end_date = read_date(in);
    s.won_date = read_date(in);
    s.flags = in.u8();
    s.goal_changes = in.u8();
    s.last_goal_change = read_date(in);
    s.next_decision_seq = in.u32();
    ok = ok && read_text(in, s.custom.surname, game::kMaxSurnameBytes) &&
         read_text(in, s.custom.house_genitive, game::kMaxHouseGenitiveBytes) &&
         read_text(in, s.custom.motto, game::kMaxMottoBytes);
    s.custom.coat = in.u8();
    s.custom.look = in.u8();
    return in.ok() && ok && s.present == 1;
}

bool read_row(core::ByteReader& in, game::GoalRow& row) {
    row.slot = in.u8();
    bool known = read_enum(in, row.goal, 1, game::kLastGoal);
    known = read_enum(in, row.state, 0, game::kLastGoalState) && known;
    row.chosen = read_date(in);
    row.hold_since = read_date(in);
    row.streak = in.u8();
    row.progress_ppm = in.u32();
    row.resolved = read_date(in);
    return in.ok() && known && row.slot < game::kGoalSlots;
}

void read_snapshot(core::ByteReader& in, game::DecisionSnapshot& s) {
    s.score = in.i32();
    s.treasury_rub = in.i32();
    s.honor = in.i32();
    s.prestige = in.i32();
    s.members = in.u16();
    s.offices = in.u8();
}

bool read_row(core::ByteReader& in, game::KeyDecision& row) {
    row.seq = in.u32();
    row.date = read_date(in);
    row.tag = in.u16();
    row.arg = in.u32();
    row.event = in.u32();
    row.option = in.u8();
    row.weight = in.u8();
    read_snapshot(in, row.before);
    read_snapshot(in, row.after);
    row.after_due = read_date(in);
    row.flags = in.u8();
    return in.ok() && row.seq != 0;
}

bool read_decision_details(core::ByteReader& in, std::span<game::KeyDecision> rows) {
    if (in.remaining() != rows.size() * kDecisionDetailBytes) {
        return false;
    }
    for (game::KeyDecision& row : rows) {
        row.before.favor_x100 = in.u16();
        row.after.favor_x100 = in.u16();
        row.event |= static_cast<std::uint64_t>(in.u32()) << 32;
        row.chronicle_param = in.i32();
        row.chronicle_second = CharacterId(in.u32());
    }
    return std::ranges::any_of(rows, has_decision_details);
}

bool read_row(core::ByteReader& in, game::ScoreRow& row) {
    row.year = read_i16(in);
    row.dynasty = DynastyId(in.u32());
    row.score = in.i32();
    return in.ok();
}

template <class Rows, class Projection>
bool read_rows(
    core::ByteReader& in, Rows& rows, std::size_t limit, std::size_t row_bytes, Projection projection) {
    return detail::read_ordered_rows(
        in, rows, limit, row_bytes, projection, [](core::ByteReader& reader, auto& row) {
            return read_row(reader, row);
        });
}

std::pair<std::int16_t, DynastyId> score_key(const game::ScoreRow& row) {
    return {row.year, row.dynasty};
}

}  // namespace

bool World::game_section_present(std::uint16_t id) const {
    const game::State& g = game_;
    if (g.setup.present == 0) {
        return false;  // the observer: nothing, also if a broken state had rows (the invariants catch it)
    }
    switch (id) {
        case detail::kSectionGameSetup:
            return true;
        case detail::kSectionGoals:
            return !g.goals.empty();
        case detail::kSectionKeyDecisions:
            return !g.decisions.empty();
        case detail::kSectionScoreHistory:
            return !g.scores.empty();
        default:
            return false;
    }
}

void World::game_write_sections(std::vector<StateSection>& sections) const {
    for (std::uint16_t id = kFirstSection; id <= kLastSection; ++id) {
        if (game_section_present(id)) {
            StateSection section{id, 1, {}};
            section.version = write_body(section.body, id, game_);
            sections.push_back(std::move(section));
        }
    }
}

const char* World::game_read_section(std::uint16_t id, std::uint16_t version, core::ByteReader& in) {
    game::State& g = game_;
    switch (id) {
        case detail::kSectionGameSetup: {
            game::Setup setup;
            if (!in.can_hold(1, kSetupMinBytes) || !read_setup(in, setup)) {
                return "invalid game setup section";
            }
            if (version == 2) {
                setup.founder = CharacterId(in.u32());
                setup.founder_father_name = core::StringId(in.u32());
                if (!in.ok() || !setup.founder.valid() || !setup.founder_father_name.valid() ||
                    (setup.flags & game::kGameFounded) == 0)
                    return "invalid founder reference in game setup";
            }
            g.setup = std::move(setup);
            break;
        }
        case detail::kSectionGoals: {
            std::vector<game::GoalRow> rows;
            if (!read_rows(in, rows, game::kGoalSlots, kGoalRowBytes, &game::GoalRow::slot)) {
                return "invalid goals section";
            }
            g.goals = std::move(rows);
            break;
        }
        case detail::kSectionKeyDecisions: {
            std::vector<game::KeyDecision> rows;
            const std::size_t row_bytes = kDecisionRowBytes + (version == 2 ? kDecisionDetailBytes : 0);
            if (!read_rows(in, rows, game::kMaxKeyDecisions, row_bytes, &game::KeyDecision::seq)) {
                return "invalid key decisions section";
            }
            if (version == 2 && !read_decision_details(in, rows)) {
                return "invalid key decision details";
            }
            g.decisions = std::move(rows);
            break;
        }
        case detail::kSectionScoreHistory: {
            std::vector<game::ScoreRow> rows;
            if (!read_rows(in, rows, game::kMaxScoreRows, kScoreRowBytes, score_key)) {
                return "invalid score history section";
            }
            g.scores = std::move(rows);
            break;
        }
        default:
            return "unknown game section";
    }
    return in.ok() && in.at_end() ? nullptr : "a game section is truncated or has extra bytes";
}

std::uint64_t World::game_hash_part() const {
    // Part 64 (game-start-model.md section 16.2): FNV of the sub-hashes of the sections 84..87 in the
    // order of the ids, a missing section contributing 0. The observer world is 0 (outside `total`).
    if (game_.setup.present == 0) {
        return 0;
    }
    core::HashStream part;
    for (std::uint16_t id = kFirstSection; id <= kLastSection; ++id) {
        std::uint64_t sub = 0;
        if (game_section_present(id)) {
            core::HashStream hash;
            write_body(hash, id, game_);
            sub = hash.value();
        }
        part.u64(sub);
    }
    static_assert(kSectionCount == 4);
    return detail::nonzero(part.value());
}

void World::game_migrate_player_list(std::string_view scenario) {
    // 16 -> 17 (game-start-model.md section 6.5): the E11 list of players of section 48 named who plays
    // before E30; GameSetup is the one source now. The smallest id becomes the player of a running game
    // with the default goal of M1 (survive) that starts today; the other ids are dropped (M1 has one
    // player). The list is emptied either way, so section 48 keeps its layout and is written empty.
    events::Meta& meta = events_.meta;
    const std::size_t count = std::min<std::size_t>(meta.player_count, meta.players.size());
    DynastyId player;
    for (std::size_t i = 0; i < count; ++i) {
        if (meta.players[i].valid() && (!player.valid() || meta.players[i] < player)) {
            player = meta.players[i];
        }
    }
    meta.player_count = 0;
    meta.players = {};
    if (!player.valid() || !dynasty_mode() || game_.setup.present != 0) {
        return;  // nothing listed, or no game possible: a game exists only in dynasty mode
    }
    game::State migrated;
    game::Setup& s = migrated.setup;
    s.present = 1;
    s.scenario_key = game::scenario_key_ok(scenario) ? std::string(scenario) : std::string(kLegacyScenario);
    s.start_date = today();
    s.player = player;
    s.status = game::GameStatus::Running;
    s.last_goal_change = today();
    s.next_decision_seq = 1;
    if (exists(player) && dynasty_extinct(player)) {
        // The house died out before the save: the game is over (GS-3).
        s.status = game::GameStatus::Lost;
        s.end_reason = game::EndReason::Extinction;
        s.end_date = today();
    }
    game::GoalRow goal;
    goal.slot = game::kPrimarySlot;
    goal.goal = game::Goal::Survive;
    goal.chosen = today();
    migrated.goals.push_back(goal);
    game_ = std::move(migrated);
}

}  // namespace pat::sim
