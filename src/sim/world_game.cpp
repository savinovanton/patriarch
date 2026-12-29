// World-owned game start and goal tables (E30-T02, docs/dev/game-start-model.md section 6): the writers,
// the transitions of the status and the structural invariants GS-1...GS-8. No rules here: which goal is
// reached, when the game ends and what a decision weighs are the systems and commands of E30-T09 and
// later; persistence and hashing: world_game_io.cpp (E30-T03).

#include "pat/core/utf8.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/game/key_decisions.hpp"
#include "pat/sim/game/tables.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "sorted_rows.hpp"

namespace pat::sim {
namespace {

using detail::enum_in;
using detail::find_row;
using detail::ordered_unique;
using detail::replace_row;

std::uint8_t goal_slot(const game::GoalRow& row) {
    return row.slot;
}

std::uint32_t decision_seq(const game::KeyDecision& row) {
    return row.seq;
}

std::pair<std::int16_t, DynastyId> score_key(const game::ScoreRow& row) {
    return {row.year, row.dynasty};
}

/// Grow only for a new history row, without reserving beyond the table's row limit.
template <class Rows>
void reserve_history_row(Rows& rows, std::size_t limit) {
    if (rows.size() == rows.capacity()) {
        const auto growth = std::max(rows.capacity() / 2, std::size_t{1});
        rows.reserve(std::min(limit, rows.capacity() + growth));
    }
}

/// Valid UTF-8 of at most `max_bytes` without control characters (C0, DEL, C1); empty only if allowed.
bool text_ok(std::string_view text, std::size_t max_bytes, bool allow_empty) {
    if (text.size() > max_bytes || (!allow_empty && text.empty())) {
        return false;
    }
    for (std::size_t i = 0; i < text.size();) {
        const std::size_t length = core::utf8_sequence_length(text.substr(i));
        const auto lead = static_cast<std::uint8_t>(text[i]);
        if (length == 0 || lead < 0x20U || lead == 0x7FU ||
            (lead == 0xC2U && static_cast<std::uint8_t>(text[i + 1]) < 0xA0U)) {
            return false;
        }
        i += length;
    }
    return true;
}

bool custom_ok(const game::CustomTexts& custom) {
    return text_ok(custom.surname, game::kMaxSurnameBytes, false) &&
           text_ok(custom.house_genitive, game::kMaxHouseGenitiveBytes, false) &&
           text_ok(custom.motto, game::kMaxMottoBytes, true);
}

bool founding_field_ok(std::string_view text, std::size_t min_chars, std::size_t max_chars) noexcept {
    std::size_t count = 0;
    bool has_letter = false;
    while (!text.empty()) {
        const auto length = core::utf8_sequence_length(text);
        if (length == 0) {
            return false;
        }
        const auto first = static_cast<unsigned char>(text[0]);
        const bool latin = length == 1 && ((first >= 'A' && first <= 'Z') || (first >= 'a' && first <= 'z'));
        const bool cyrillic =
            length == 2 && ((first == 0xD0U && static_cast<unsigned char>(text[1]) >= 0x90U) ||
                            (first == 0xD1U && static_cast<unsigned char>(text[1]) <= 0x8FU) ||
                            (first == 0xD0U && static_cast<unsigned char>(text[1]) == 0x81U) ||
                            (first == 0xD1U && static_cast<unsigned char>(text[1]) == 0x91U));
        if (!latin && !cyrillic && !(length == 1 && (first == ' ' || first == '-' || first == '\''))) {
            return false;
        }
        has_letter |= latin || cyrillic;
        if (++count > max_chars) {
            return false;
        }
        text.remove_prefix(length);
    }
    return count >= min_chars && (count == 0 || has_letter);
}

bool snapshot_ok(const game::DecisionSnapshot& snapshot) {
    return snapshot.score >= 0 && (snapshot.favor_x100 == game::kUnknownDecisionFavor ||
                                   snapshot.favor_x100 <= court::kMaxFavorX100);
}

}  // namespace

bool game::scenario_key_ok(std::string_view key) noexcept {
    if (key.empty() || key.size() > kMaxScenarioKeyBytes) {
        return false;
    }
    const auto alnum = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    return alnum(key.front()) &&
           std::ranges::all_of(key, [&](char c) { return alnum(c) || c == '_' || c == '.' || c == '-'; });
}

bool game::founding_texts_ok(const CustomTexts& custom, std::span<const std::string> reserved_names) {
    if (!custom_ok(custom) || !founding_field_ok(custom.surname, 2, 24) ||
        !founding_field_ok(custom.house_genitive, 2, 32) || !founding_field_ok(custom.motto, 0, 80)) {
        return false;
    }
    const auto surname = core::to_upper_utf8(custom.surname);
    const auto house = core::to_upper_utf8(custom.house_genitive);
    return std::ranges::none_of(reserved_names, [&](const std::string& name) {
        const auto reserved = core::to_upper_utf8(name);
        return surname == reserved || house == reserved;
    });
}

// ---- shapes shared by the writers and the invariants ------------------------------------------------------

const char* World::game_setup_problem(const game::Setup& s) const {
    if (s.present != 1) {
        return "GS-1: a game without the present flag";
    }
    if (!game::scenario_key_ok(s.scenario_key)) {
        return "GS-2: a bad scenario key";
    }
    if (!is_sane_date(s.start_date) || s.start_date > today()) {
        return "GS-2: the start date is not sane or lies in the future";
    }
    if (!exists(s.player)) {
        return "GS-2: the player is an unknown dynasty";
    }
    if (!enum_in(s.status, 1, game::kLastGameStatus) || !enum_in(s.end_reason, 0, game::kLastEndReason) ||
        (s.flags & ~game::kGameFlagMask) != 0) {
        return "GS-2: an unknown status, end reason or flag";
    }
    if (!is_sane_date(s.last_goal_change) || s.last_goal_change < s.start_date ||
        s.last_goal_change > today() || s.next_decision_seq == 0) {
        return "GS-6: a bad lock of the goal change or counter of decisions";
    }
    // GS-8: the texts of a house belong to a founded house and only to it.
    const bool founded = (s.flags & game::kGameFounded) != 0;
    if (founded ? !custom_ok(s.custom) : !(s.custom == game::CustomTexts{})) {
        return "GS-8: the texts of the house and the founded flag disagree";
    }
    if (s.founder.valid() != s.founder_father_name.valid() ||
        (s.founder.valid() &&
         (!founded || !exists(s.founder) || characters().dynasty[s.founder.index()] != s.player))) {
        return "GS-8: invalid founder or father's given name";
    }
    // GS-3: the end of the game.
    const auto in_game_time = [&](Date d) { return is_sane_date(d) && d >= s.start_date && d <= today(); };
    const bool ended = s.end_date != kNoDate;
    if ((s.end_reason == game::EndReason::None) == ended || (ended && !in_game_time(s.end_date))) {
        return "GS-3: the end reason and the end date disagree";
    }
    const bool won = (s.flags & game::kGameWasWon) != 0;
    if (won != (s.won_date != kNoDate) ||
        (won && (!in_game_time(s.won_date) || !ended || s.won_date > s.end_date))) {
        return "GS-3: the win flag and the win date disagree";
    }
    switch (s.status) {
        case game::GameStatus::Running:
            return s.end_reason == game::EndReason::None ? nullptr : "GS-3: a running game with an end";
        case game::GameStatus::Won:
            return s.end_reason == game::EndReason::GoalReached && won ? nullptr
                                                                       : "GS-3: a won game without the win";
        case game::GameStatus::TimeUp:
            return s.end_reason == game::EndReason::TimeUp ? nullptr
                                                           : "GS-3: the end of time with another reason";
        case game::GameStatus::Lost:
            return s.end_reason == game::EndReason::Extinction && dynasty_extinct(s.player)
                       ? nullptr
                       : "GS-3: a lost game of a dynasty that has not died out";
        default:  // Sandbox keeps the end that came before it
            return s.end_reason == game::EndReason::Extinction ? "GS-3: a sandbox with the extinction"
                                                               : nullptr;
    }
}

const char* World::game_goal_problem(const game::GoalRow& r) const {
    if (r.slot >= game::kGoalSlots || !enum_in(r.goal, 1, game::kLastGoal) ||
        !enum_in(r.state, 0, game::kLastGoalState)) {
        return "GS-4: an unknown slot, goal or goal state";
    }
    const Date start = game_.setup.start_date;
    if (!is_sane_date(r.chosen) || r.chosen < start || r.chosen > today()) {
        return "GS-4: the goal was chosen outside the game";
    }
    if (r.progress_ppm > game::kMaxGoalProgressPpm) {
        return "GS-4: the progress of a goal exceeds a million";
    }
    if (r.goal == game::Goal::Sandbox &&
        (r.slot != game::kPrimarySlot || r.state != game::GoalState::Active || r.progress_ppm != 0)) {
        return "GS-5: the sandbox goal is only an active primary one";
    }
    const bool holds = r.goal == game::Goal::Office || r.goal == game::Goal::Throne;
    if (r.hold_since != kNoDate &&
        (!holds || !is_sane_date(r.hold_since) || r.hold_since < r.chosen || r.hold_since > today())) {
        return "GS-4: a bad holding date";
    }
    if (r.streak != 0 && r.goal != game::Goal::Score) {
        return "GS-4: a streak of a goal that has none";
    }
    if (r.state == game::GoalState::Active
            ? r.resolved != kNoDate
            : (!is_sane_date(r.resolved) || r.resolved < r.chosen || r.resolved > today())) {
        return "GS-4: the resolution date and the goal state disagree";
    }
    return nullptr;
}

const char* World::game_decision_problem(const game::KeyDecision& r) const {
    const Date start = game_.setup.start_date;
    if (r.tag == 0 || !game::valid_decision_priority(r) || (r.flags & ~game::kDecisionAfterFilled) != 0) {
        return "GS-6: a decision without a tag, with a bad weight or an unknown flag";
    }
    if (!is_sane_date(r.date) || r.date < start || r.date > today() || !is_sane_date(r.after_due) ||
        r.after_due < r.date) {
        return "GS-6: a bad decision date";
    }
    if (r.chronicle_param != 0) {
        const auto subject = CharacterId(r.arg);
        if (r.tag != static_cast<std::uint16_t>(CommandType::ChooseEventOption) || r.event == 0 ||
            r.chronicle_param < 0 || (r.chronicle_param & events::kChronicleEventBit) == 0 ||
            (subject.valid() && !exists(subject)) ||
            (r.chronicle_second.valid() && !exists(r.chronicle_second))) {
            return "GS-6: invalid chronicle link on a player choice";
        }
    } else if (r.chronicle_second.valid()) {
        return "GS-6: a chronicle participant without a note";
    }
    const bool filled = (r.flags & game::kDecisionAfterFilled) != 0;
    if (!snapshot_ok(r.before) || !snapshot_ok(r.after) ||
        (!filled && !(r.after == game::DecisionSnapshot{}))) {
        return "GS-6: a bad snapshot of a decision";
    }
    return nullptr;
}

// ---- writers ----------------------------------------------------------------------------------------------

namespace {

/// A game that takes changes: present and not lost.
bool open_game(const game::State& state) {
    return state.setup.present == 1 && state.setup.status != game::GameStatus::Lost;
}

}  // namespace

bool World::create_game(const game::Setup& row, game::Goal primary) {
    if (!dynasty_mode() || game_.setup.present != 0 || !exists(row.player) || dynasty_extinct(row.player) ||
        row.start_date != today()) {
        return false;
    }
    game::Setup expected;  // everything the caller does not choose is the default
    expected.scenario_key = row.scenario_key;
    expected.start_date = row.start_date;
    expected.player = row.player;
    expected.flags = row.flags;
    expected.custom = row.custom;
    expected.founder = row.founder;
    expected.founder_father_name = row.founder_father_name;
    expected.present = row.present;  // ignored: World sets it
    if (!(expected == row) || (row.flags & ~game::kGameFounded) != 0) {
        return false;
    }
    game::State candidate;
    candidate.setup = row;
    candidate.setup.present = 1;
    candidate.setup.status = game::GameStatus::Running;
    candidate.setup.last_goal_change = row.start_date;
    candidate.setup.next_decision_seq = 1;
    game::GoalRow goal;
    goal.slot = game::kPrimarySlot;
    goal.goal = primary;
    goal.chosen = row.start_date;
    candidate.goals.push_back(goal);
    std::swap(game_, candidate);
    if (game_setup_problem(game_.setup) != nullptr || game_goal_problem(game_.goals.front()) != nullptr) {
        std::swap(game_, candidate);  // candidate held the empty state
        return false;
    }
    return true;
}

bool World::end_game(game::GameStatus status, game::EndReason reason, Date date) {
    game::Setup& s = game_.setup;
    if (!open_game(game_) || date > today() || date < s.start_date ||
        (s.end_date != kNoDate && date < s.end_date)) {
        return false;
    }
    using game::EndReason;
    using game::GameStatus;
    const bool from_running = s.status == GameStatus::Running;
    game::Setup next = s;
    next.status = status;
    next.end_reason = reason;
    next.end_date = date;
    if (status == GameStatus::Won && reason == EndReason::GoalReached && from_running) {
        next.won_date = date;
        next.flags = static_cast<std::uint8_t>(next.flags | game::kGameWasWon);
    } else if (!(status == GameStatus::TimeUp && reason == EndReason::TimeUp &&
                 (from_running || s.status == GameStatus::Won)) &&
               !(status == GameStatus::Lost && reason == EndReason::Extinction)) {
        return false;
    }
    if (game_setup_problem(next) != nullptr) {
        return false;
    }
    s = next;
    return true;
}

bool World::enter_sandbox() {
    game::Setup& s = game_.setup;
    const game::GoalRow* primary = find_goal(game::kPrimarySlot);
    if (!open_game(game_) || s.status == game::GameStatus::Sandbox || primary == nullptr ||
        primary->goal != game::Goal::Sandbox || primary->state != game::GoalState::Active) {
        return false;
    }
    s.status = game::GameStatus::Sandbox;
    return true;
}

bool World::set_game_summary_shown(bool shown) {
    if (game_.setup.present != 1) {
        return false;
    }
    game_.setup.flags = shown ? static_cast<std::uint8_t>(game_.setup.flags | game::kGameSummaryShown)
                              : static_cast<std::uint8_t>(game_.setup.flags & ~game::kGameSummaryShown);
    return true;
}

bool World::set_goal(const game::GoalRow& row) {
    if (!open_game(game_) || game_goal_problem(row) != nullptr) {
        return false;
    }
    const std::uint8_t other_slot =
        row.slot == game::kPrimarySlot ? game::kSecondarySlot : game::kPrimarySlot;
    const game::GoalRow* other = find_goal(other_slot);
    if (other != nullptr && other->state == game::GoalState::Active && row.state == game::GoalState::Active &&
        other->goal == row.goal) {
        return false;  // one goal does not stand in both slots
    }
    if (game_.setup.status == game::GameStatus::Sandbox && row.slot == game::kPrimarySlot &&
        row.goal != game::Goal::Sandbox) {
        return false;  // a sandbox game keeps its sandbox goal (GS-5)
    }
    replace_row(game_.goals, row, goal_slot);
    return true;
}

const game::GoalRow* World::find_goal(std::uint8_t slot) const noexcept {
    return find_row(game_.goals, slot, goal_slot);
}

bool World::note_goal_change(Date when, bool paid) {
    game::Setup& s = game_.setup;
    if (!open_game(game_) || when < s.last_goal_change || when > today() ||
        (paid && s.goal_changes == game::kMaxGoalChanges)) {
        return false;
    }
    s.last_goal_change = when;
    if (paid) {
        ++s.goal_changes;
    }
    return true;
}

game::DecisionAppend World::append_key_decision(game::KeyDecision row) {
    return open_game(game_) ? store_key_decision(row) : game::DecisionAppend{};
}

bool World::accepts_decision_receipt(Date date) const noexcept {
    const auto& setup = game_.setup;
    return setup.present == 1 && date == today() && setup.next_decision_seq != game::kMaxDecisionSeq &&
           (setup.status != game::GameStatus::Lost || setup.end_date == date);
}

game::DecisionAppend World::commit_decision_receipt(game::KeyDecision row) {
    return accepts_decision_receipt(row.date) ? store_key_decision(row) : game::DecisionAppend{};
}

game::DecisionAppend World::store_key_decision(game::KeyDecision row) {
    game::Setup& s = game_.setup;
    auto& ring = game_.decisions;
    if (s.next_decision_seq == game::kMaxDecisionSeq || row.flags != 0 ||
        !(row.after == game::DecisionSnapshot{}) || (!ring.empty() && row.date < ring.back().date)) {
        return {};
    }
    row.seq = s.next_decision_seq;
    if (game_decision_problem(row) != nullptr) {
        return {};
    }
    game::DecisionAppend result{game::DecisionOutcome::Stored, row.seq, 0};
    if (ring.size() >= game::kMaxKeyDecisions) {
        // The lightest decision leaves, the oldest among equals (the rows ascend by seq).
        const auto victim = std::ranges::min_element(
            ring, [](const game::KeyDecision& a, const game::KeyDecision& b) { return a.weight < b.weight; });
        if (row.weight < victim->weight) {
            return {game::DecisionOutcome::Dropped, 0, 0};
        }
        result.outcome = game::DecisionOutcome::Evicted;
        result.evicted = victim->seq;
        ring.erase(victim);
    }
    reserve_history_row(ring, game::kMaxKeyDecisions);
    ring.push_back(row);
    ++s.next_decision_seq;
    return result;
}

bool World::complete_key_decision(std::uint32_t seq, const game::DecisionSnapshot& after) {
    const game::KeyDecision* row = find_key_decision(seq);
    if (!open_game(game_) || row == nullptr || (row->flags & game::kDecisionAfterFilled) != 0 ||
        row->after_due > today() || !snapshot_ok(after)) {
        return false;
    }
    game::KeyDecision filled = *row;
    filled.after = after;
    filled.flags = static_cast<std::uint8_t>(filled.flags | game::kDecisionAfterFilled);
    replace_row(game_.decisions, filled, decision_seq);
    return true;
}

const game::KeyDecision* World::find_key_decision(std::uint32_t seq) const noexcept {
    return find_row(game_.decisions, seq, decision_seq);
}

bool World::set_score_snapshot(const game::ScoreRow& row) {
    if (!open_game(game_) || !exists(row.dynasty) || row.score < 0 ||
        row.year < game_.setup.start_date.year() || row.year > today().year()) {
        return false;
    }
    if (find_score_snapshot(row.year, row.dynasty) == nullptr) {
        if (game_.scores.size() >= game::kMaxScoreRows) {
            return false;
        }
        reserve_history_row(game_.scores, game::kMaxScoreRows);
    }
    replace_row(game_.scores, row, score_key);
    return true;
}

const game::ScoreRow* World::find_score_snapshot(std::int16_t year, DynastyId dynasty) const noexcept {
    return find_row(game_.scores, std::pair{year, dynasty}, score_key);
}

// ---- structural invariants --------------------------------------------------------------------------------

void World::check_game_tables(std::vector<std::string>& bad) const {
    const auto fail = [&bad](std::string message) { bad.push_back(std::move(message)); };
    const game::State& s = game_;
    if (s == game::State{}) {
        return;  // the observer world
    }
    if (!dynasty_mode()) {
        fail("GS-1: game tables outside dynasty mode");
    }
    if (s.setup.present == 0) {
        fail("GS-1: state of a world without a game");
        return;
    }
    if (const char* problem = game_setup_problem(s.setup); problem != nullptr) {
        fail(problem);
        return;  // the rows below are read against a sane setup
    }

    // GS-4, GS-5: the goal slots.
    if (s.goals.size() > game::kGoalSlots || !ordered_unique(s.goals, goal_slot)) {
        fail("GS-4: more than one goal in a slot");
    }
    for (const game::GoalRow& row : s.goals) {
        if (const char* problem = game_goal_problem(row); problem != nullptr) {
            fail(problem);
        }
    }
    const game::GoalRow* primary = find_goal(game::kPrimarySlot);
    const game::GoalRow* secondary = find_goal(game::kSecondarySlot);
    if (primary == nullptr) {
        fail("GS-4: a game without a primary goal");
    } else if (secondary != nullptr && primary->state == game::GoalState::Active &&
               secondary->state == game::GoalState::Active && primary->goal == secondary->goal) {
        fail("GS-4: one goal in both slots");
    }
    if (s.setup.status == game::GameStatus::Sandbox &&
        (primary == nullptr || primary->goal != game::Goal::Sandbox ||
         primary->state != game::GoalState::Active)) {
        fail("GS-5: a sandbox game without the sandbox goal");
    }

    // GS-6: the ring of key decisions.
    if (s.decisions.size() > game::kMaxKeyDecisions || !ordered_unique(s.decisions, decision_seq)) {
        fail("GS-6: key decisions beyond the ring or out of order");
    }
    Date previous = s.setup.start_date;
    for (const game::KeyDecision& row : s.decisions) {
        if (row.seq == 0 || row.seq >= s.setup.next_decision_seq) {
            fail("GS-6: a decision seq beyond the counter");
        }
        if (const char* problem = game_decision_problem(row); problem != nullptr) {
            fail(problem);
        }
        if (row.date < previous) {
            fail("GS-6: key decisions are not in the order of time");
        }
        previous = row.date;
    }

    // GS-7: the score snapshots.
    if (s.scores.size() > game::kMaxScoreRows || !ordered_unique(s.scores, score_key)) {
        fail("GS-7: score snapshots beyond the bound or out of order");
    }
    for (const game::ScoreRow& row : s.scores) {
        if (!exists(row.dynasty) || row.score < 0 || row.year < s.setup.start_date.year() ||
            row.year > today().year()) {
            fail("GS-7: a score snapshot of an unknown house, with a negative score or outside the years");
        }
    }
}

}  // namespace pat::sim
