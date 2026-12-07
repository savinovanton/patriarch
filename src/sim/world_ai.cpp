// World-owned tables of the dynasty AI (E17-T02, docs/dev/ai-model.md sections 4, 5.2 and 14): the storage
// API, the clean-up of the references at a death and an extinction, and the structural invariants. No rules
// here: the parts of I-3, I-5, I-8 and I-11 that need the balance (the cap of the attention points, the age
// of a frame, the length of a commitment, the carried quota) are ai::check_ai_invariants (ai/invariants.cpp).
// Persistence and hashing are E17-T03; the commands and systems E17-T04 and later.
//
// A cooldown that ended may stand for one day (the command that cleans them is applied at the start of the
// next tick, ai-model.md section 7), like the one-day tolerance of a dead commander of an army.

#include "pat/sim/ai/tables.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "sorted_rows.hpp"

namespace pat::sim {
namespace {

using detail::enum_in;
using detail::erase_row;
using detail::find_row;
using detail::kMaxCounter;
using detail::ordered_unique;
using detail::replace_row;

/// A goal of M1 as the raw number the tables store.
bool goal_number_ok(std::uint8_t goal) {
    return goal >= 1 && goal <= ai::kLastGoalKind;
}

bool utility_ok(std::int32_t value) {
    return value >= -ai::kMaxUtility && value <= ai::kMaxUtility;
}

/// The rows of one house in a table sorted by (house, ...): a contiguous range.
template <class Rows>
auto rows_of(Rows& rows, DynastyId house) {
    return std::ranges::equal_range(rows, house, {}, &Rows::value_type::dynasty);
}

template <class Rows>
std::span<const typename Rows::value_type> span_of(const Rows& rows, DynastyId house) {
    const auto range = rows_of(rows, house);
    return {range.begin(), range.end()};
}

template <class Rows>
void erase_rows_of(Rows& rows, DynastyId house) {
    const auto range = rows_of(rows, house);
    rows.erase(range.begin(), range.end());
}

}  // namespace

// ---- the mode of a house (pat/sim/house_ai_mode.hpp) -----------------------------------------------------

HouseAiMode house_ai_mode(const World& world, DynastyId house) noexcept {
    if (!world.ai_enabled()) {
        return HouseAiMode::None;
    }
    const ai::Agent* agent = world.find_ai_agent(house);
    return agent == nullptr ? HouseAiMode::None : agent->mode;
}

bool is_ai_managed(const World& world, DynastyId house) noexcept {
    const HouseAiMode mode = house_ai_mode(world, house);
    return mode == HouseAiMode::Autopilot || mode == HouseAiMode::Agent;
}

// ---- shapes shared by the writers and the invariants -----------------------------------------------------

bool World::ai_tables_writable() const noexcept {
    return dynasty_mode() && ai_.meta.enabled == 1 && is_sane_date(today());
}

bool World::ai_object_ok(std::uint64_t key) const {
    if (!ai::object_key_well_formed(key)) {
        return false;
    }
    const std::uint32_t id = ai::object_id(key);
    switch (ai::object_kind(key)) {
        case ai::ObjKind::Person:
            return is_alive(CharacterId(id));
        case ai::ObjKind::Province:
            return exists(ProvinceId(id));
        case ai::ObjKind::Dynasty:
            return exists(DynastyId(id));
        default:
            return true;  // the lifetime belongs to the table of that kind (the planners drop what went)
    }
}

const char* World::ai_agent_problem(const ai::Agent& r) const {
    if (!exists(r.dynasty) || dynasty_extinct(r.dynasty)) {
        return "I-1: the agent of an unknown or extinct house";
    }
    if (!enum_in(r.kind, 1, ai::kLastAgentKindM1)) {
        return "I-1: the kind of the agent is not allowed in M1";
    }
    if (!enum_in(r.mode, 1, kLastHouseAiMode)) {
        return "I-2: unknown mode of a house";
    }
    const bool player = game::is_player(*this, r.dynasty);
    const bool flagged = (ai_.meta.flags & ai::kAllowPlayerAutopilot) != 0;
    switch (r.mode) {
        case HouseAiMode::Player:
            if (!player) {
                return "I-2: the Player mode of a house that is not the player's";
            }
            break;
        case HouseAiMode::Autopilot:
            if (!flagged) {
                return "I-2: autopilot without allow_player_autopilot";
            }
            break;
        default:  // Agent, Background
            if (player) {
                return "I-2: the house of the player has no agent";
            }
            break;
    }
    if (!enum_in(r.base_tier, 1, ai::kMaxTier) || !enum_in(r.tier, 1, ai::kMaxTier) || r.tier > r.base_tier ||
        (r.tier < r.base_tier) != (r.tier_until != kNoDate) || !is_sane_date_or_none(r.tier_until)) {
        return "I-4: bad tier";
    }
    if (!enum_in(r.archetype, 1, ai::kLastArchetype)) {
        return "I-4: unknown archetype";
    }
    if (r.ap > ai::kMaxAp || !is_sane_date_or_none(r.ap_month) ||
        (r.ap_month != kNoDate && r.ap_month > today())) {
        return "I-3: bad attention points";
    }
    if (!is_sane_date(r.due) || !is_sane_date_or_none(r.last_pass) || !is_sane_date_or_none(r.last_command) ||
        (r.last_pass != kNoDate && r.last_pass > today()) ||
        (r.last_command != kNoDate && r.last_command > today())) {
        return "I-12: bad dates of an agent";
    }
    if ((r.commit_goal == 0) != (r.commit_object == 0)) {
        return "I-8: a commitment without a goal or an object";
    }
    if (r.commit_goal != 0) {
        if (!goal_number_ok(r.commit_goal) || !ai_object_ok(r.commit_object) ||
            !is_sane_date(r.commit_since) || r.commit_since > today() || !utility_ok(r.commit_utility)) {
            return "I-8: bad commitment";
        }
    } else if (r.commit_since != kNoDate || r.commit_utility != 0) {
        return "I-8: the leftovers of a commitment";
    }
    return nullptr;
}

const char* World::ai_goal_problem(const ai::Goal& r) const {
    if (find_ai_agent(r.dynasty) == nullptr) {
        return "I-1: a goal of a house without an agent";
    }
    if (!goal_number_ok(static_cast<std::uint8_t>(r.goal)) || !utility_ok(r.utility)) {
        return "I-4: bad goal or utility";
    }
    if ((r.flags & ~ai::kGoalFlagMask) != 0 || !is_sane_date_or_none(r.held_since) ||
        (r.held_since != kNoDate && r.held_since > today()) ||
        ((r.flags & ai::kGoalCurrent) != 0 && r.held_since == kNoDate)) {
        return "I-4: bad goal flags or date";
    }
    if (r.bias_pm < -ai::kMaxBiasPm || r.bias_pm > ai::kMaxBiasPm || !is_sane_date_or_none(r.bias_until) ||
        (r.bias_pm != 0) != (r.bias_until != kNoDate)) {
        return "I-4: bad goal bias";
    }
    return nullptr;
}

const char* World::ai_frame_problem(const ai::Frame& r) const {
    if (find_ai_agent(r.dynasty) == nullptr) {
        return "I-5: a frame of a house without an agent";
    }
    if (!is_sane_date(r.started) || r.started > today()) {
        return "I-5: bad frame date";
    }
    const bool second = r.goals[1] != 0;
    if (!goal_number_ok(r.goals[0]) || (second && !goal_number_ok(r.goals[1])) ||
        r.goal_index >= (second ? ai::kFrameGoals : 1)) {
        return "I-5: bad goals of a frame";
    }
    if (!enum_in(r.planner, 0, ai::kLastPlannerId) ||
        (r.cursor != 0 && !ai::object_key_well_formed(r.cursor))) {
        return "I-5: bad planner or cursor of a frame";
    }
    if (r.best_key == 0 ? (r.best_score != 0 || r.best_tag != 0)
                        : !(ai_object_ok(r.best_key) && utility_ok(r.best_score))) {
        return "I-5: bad best candidate of a frame";
    }
    if (r.ap_reserved > ai::kMaxAp) {
        return "I-5: bad reserved points of a frame";
    }
    return nullptr;
}

const char* World::ai_cooldown_problem(const ai::Cooldown& r) const {
    if (find_ai_agent(r.dynasty) == nullptr) {
        return "I-7: a cooldown of a house without an agent";
    }
    if (!goal_number_ok(static_cast<std::uint8_t>(r.goal)) || !ai_object_ok(r.object)) {
        return "I-7: bad goal or object of a cooldown";
    }
    if (!is_sane_date(r.until) || r.until < today() - 1) {
        return "I-7: a cooldown that ended long ago";
    }
    return nullptr;
}

const char* World::ai_log_problem(const ai::LogEntry& r) const {
    if (find_ai_agent(r.dynasty) == nullptr) {
        return "I-6: a record of a house without an agent";
    }
    if (r.seq == 0) {
        return "I-6: bad sequence of a record";
    }
    if (!is_sane_date(r.date) || r.date > today() || r.goal > ai::kLastGoalKind ||
        !enum_in(r.outcome, 1, ai::kLastOutcome) ||
        (r.object != 0 && !ai::object_key_well_formed(r.object)) || !utility_ok(r.utility)) {
        return "I-6: bad record";
    }
    return nullptr;
}

// ---- meta ------------------------------------------------------------------------------------------------

bool World::enable_ai(ai::Difficulty difficulty, std::uint8_t flags) {
    if (!dynasty_mode() || ai_.meta.enabled != 0 || !is_sane_date(today()) ||
        !enum_in(difficulty, 1, ai::kLastDifficulty) || (flags & ~ai::kMetaFlagMask) != 0) {
        return false;
    }
    ai_.meta.enabled = 1;
    ai_.meta.difficulty = difficulty;
    ai_.meta.flags = flags;
    ai_.meta.started_on = today();
    return true;
}

bool World::set_ai_options(ai::Difficulty difficulty, std::uint8_t flags) {
    if (!ai_tables_writable() || !enum_in(difficulty, 1, ai::kLastDifficulty) ||
        (flags & ~ai::kMetaFlagMask) != 0) {
        return false;
    }
    if ((flags & ai::kAllowPlayerAutopilot) == 0 && std::ranges::any_of(ai_.agents, [](const ai::Agent& a) {
            return a.mode == HouseAiMode::Autopilot;
        })) {
        return false;
    }
    ai_.meta.difficulty = difficulty;
    ai_.meta.flags = flags;
    return true;
}

bool World::set_ai_wu_carry(std::uint32_t wu_carry) {
    if (!ai_tables_writable()) {
        return false;
    }
    ai_.meta.wu_carry = wu_carry;
    return true;
}

bool World::set_ai_counters(std::uint32_t emit_rejected,
                            std::uint32_t race_rejected,
                            std::uint32_t passes,
                            std::uint32_t partial_passes) {
    ai::Meta& meta = ai_.meta;
    if (!ai_tables_writable() || emit_rejected < meta.emit_rejected || race_rejected < meta.race_rejected ||
        passes < meta.passes || partial_passes < meta.partial_passes || partial_passes > passes) {
        return false;
    }
    meta.emit_rejected = emit_rejected;
    meta.race_rejected = race_rejected;
    meta.passes = passes;
    meta.partial_passes = partial_passes;
    return true;
}

// ---- agents ----------------------------------------------------------------------------------------------

bool World::set_ai_agent(const ai::Agent& row) {
    if (!ai_tables_writable() || ai_agent_problem(row) != nullptr) {
        return false;
    }
    if (find_ai_agent(row.dynasty) == nullptr && ai_.agents.size() >= ai::kMaxAgents) {
        return false;
    }
    replace_row(ai_.agents, row, &ai::Agent::dynasty);
    return true;
}

bool World::remove_ai_agent(DynastyId house) {
    if (!ai_tables_writable() || find_ai_agent(house) == nullptr) {
        return false;
    }
    ai_drop_house(house);
    return true;
}

const ai::Agent* World::find_ai_agent(DynastyId house) const {
    return find_row(ai_.agents, house, &ai::Agent::dynasty);
}

void World::ai_drop_house(DynastyId house) {
    (void)erase_row(ai_.agents, house, &ai::Agent::dynasty);
    erase_rows_of(ai_.goals, house);
    erase_rows_of(ai_.frames, house);
    erase_rows_of(ai_.cooldowns, house);
    erase_rows_of(ai_.log, house);
}

// ---- goals, frames
// -----------------------------------------------------------------------------------------

bool World::set_ai_goal(const ai::Goal& row) {
    if (!ai_tables_writable() || ai_goal_problem(row) != nullptr) {
        return false;
    }
    replace_row(ai_.goals, row, &ai::Goal::key);
    return true;
}

bool World::remove_ai_goal(DynastyId house, ai::GoalKind goal) {
    return ai_tables_writable() &&
           erase_row(ai_.goals, std::pair{house, static_cast<std::uint8_t>(goal)}, &ai::Goal::key);
}

const ai::Goal* World::find_ai_goal(DynastyId house, ai::GoalKind goal) const {
    return find_row(ai_.goals, std::pair{house, static_cast<std::uint8_t>(goal)}, &ai::Goal::key);
}

std::span<const ai::Goal> World::ai_goals_of(DynastyId house) const {
    return span_of(ai_.goals, house);
}

bool World::set_ai_frame(const ai::Frame& row) {
    if (!ai_tables_writable() || ai_frame_problem(row) != nullptr) {
        return false;
    }
    replace_row(ai_.frames, row, &ai::Frame::dynasty);
    return true;
}

bool World::clear_ai_frame(DynastyId house) {
    return ai_tables_writable() && erase_row(ai_.frames, house, &ai::Frame::dynasty);
}

const ai::Frame* World::find_ai_frame(DynastyId house) const {
    return find_row(ai_.frames, house, &ai::Frame::dynasty);
}

// ---- cooldowns -------------------------------------------------------------------------------------------

bool World::set_ai_cooldown(const ai::Cooldown& row) {
    if (!ai_tables_writable() || ai_cooldown_problem(row) != nullptr || row.until < today()) {
        return false;
    }
    if (find_ai_cooldown(row.dynasty, row.goal, row.object) == nullptr) {
        const auto range = rows_of(ai_.cooldowns, row.dynasty);
        if (static_cast<std::size_t>(range.size()) >= ai::kMaxCooldownsPerAgent) {
            // The nearest to its end leaves (the first in key order on a tie); a newcomer that ends
            // even earlier is not worth the room.
            const auto victim = std::ranges::min_element(range, {}, &ai::Cooldown::until);
            if (row.until < victim->until) {
                return false;
            }
            ai_.cooldowns.erase(ai_.cooldowns.begin() + (victim - ai_.cooldowns.begin()));
        }
    }
    replace_row(ai_.cooldowns, row, &ai::Cooldown::key);
    return true;
}

bool World::remove_ai_cooldown(DynastyId house, ai::GoalKind goal, std::uint64_t object) {
    return ai_tables_writable() && erase_row(ai_.cooldowns,
                                             std::tuple{house, static_cast<std::uint8_t>(goal), object},
                                             &ai::Cooldown::key);
}

std::size_t World::drop_expired_ai_cooldowns() {
    if (!ai_tables_writable()) {
        return 0;
    }
    return std::erase_if(ai_.cooldowns, [this](const ai::Cooldown& c) { return c.until < today(); });
}

const ai::Cooldown* World::find_ai_cooldown(DynastyId house, ai::GoalKind goal, std::uint64_t object) const {
    return find_row(
        ai_.cooldowns, std::tuple{house, static_cast<std::uint8_t>(goal), object}, &ai::Cooldown::key);
}

std::span<const ai::Cooldown> World::ai_cooldowns_of(DynastyId house) const {
    return span_of(ai_.cooldowns, house);
}

// ---- decision log ----------------------------------------------------------------------------------------

std::optional<std::uint32_t> World::append_ai_log(ai::LogEntry row) {
    ai::Meta& meta = ai_.meta;
    row.seq = 1;  // a placeholder for the check of the rest of the row; the real one is issued below
    if (!ai_tables_writable() || meta.next_log_seq == kMaxCounter || ai_log_problem(row) != nullptr) {
        return std::nullopt;
    }
    row.seq = meta.next_log_seq++;
    if (rows_of(ai_.log, row.dynasty).size() >= static_cast<std::ptrdiff_t>(ai::kLogRing)) {
        ai_.log.erase(rows_of(ai_.log, row.dynasty).begin());  // the oldest of the ring leaves
    }
    ai_.log.insert(rows_of(ai_.log, row.dynasty).end(), row);
    return row.seq;
}

std::span<const ai::LogEntry> World::ai_log_of(DynastyId house) const {
    return span_of(ai_.log, house);
}

// ---- clean-up --------------------------------------------------------------------------------------------

void World::ai_on_death(CharacterId person) {
    if (ai_.meta.enabled == 0) {
        return;
    }
    const std::uint64_t key = ai::object_key(ai::ObjKind::Person, person.value());
    for (ai::Agent& agent : ai_.agents) {
        if (agent.commit_object != key) {
            continue;
        }
        const auto committed = std::pair{agent.dynasty, agent.commit_goal};
        agent.commit_goal = 0;
        agent.commit_object = 0;
        agent.commit_since = kNoDate;
        agent.commit_utility = 0;
        if (const ai::Goal* goal = find_row(ai_.goals, committed, &ai::Goal::key)) {
            ai::Goal changed = *goal;
            changed.flags &= static_cast<std::uint8_t>(~ai::kGoalCommitted);
            replace_row(ai_.goals, changed, &ai::Goal::key);
        }
    }
    for (ai::Frame& frame : ai_.frames) {
        if (frame.best_key == key) {
            frame.best_key = 0;
            frame.best_score = 0;
            frame.best_tag = 0;
        }
    }
    std::erase_if(ai_.cooldowns, [key](const ai::Cooldown& c) { return c.object == key; });
}

// ---- structural invariants -------------------------------------------------------------------------------

void World::check_ai_tables(std::vector<std::string>& bad) const {
    const auto fail = [&bad](std::string message) { bad.push_back(std::move(message)); };
    const ai::State& s = ai_;
    const ai::Meta& meta = s.meta;

    // I-10: a disabled AI is the default state (nothing saved or hashed).
    if (s == ai::State{}) {
        return;
    }
    if (!dynasty_mode()) {
        fail("I-10: AI tables outside dynasty mode");
    }
    if (meta.enabled != 1) {
        fail("I-10: a disabled AI has state");
    }
    if (!enum_in(meta.difficulty, 1, ai::kLastDifficulty) || (meta.flags & ~ai::kMetaFlagMask) != 0 ||
        meta.next_log_seq == 0 || !is_sane_date(meta.started_on) || meta.started_on > today() ||
        meta.partial_passes > meta.passes) {
        fail("I-6: bad AiMeta");
    }

    // The bounds of the tables; the order of the keys.
    if (s.agents.size() > ai::kMaxAgents || s.frames.size() > s.agents.size()) {
        fail("I-1: an AI table exceeds its bound");
    }
    if (!ordered_unique(s.agents, &ai::Agent::dynasty) || !ordered_unique(s.goals, &ai::Goal::key) ||
        !ordered_unique(s.frames, &ai::Frame::dynasty) || !ordered_unique(s.cooldowns, &ai::Cooldown::key) ||
        !ordered_unique(s.log, &ai::LogEntry::key)) {
        fail("I-1: AI table keys are not unique and ordered");
        return;  // the lookups below require ordered tables
    }

    // I-1...I-4, I-8: agents; I-12: the next pass lies after the last one unless a frame is open.
    for (const ai::Agent& a : s.agents) {
        if (const char* problem = ai_agent_problem(a)) {
            fail(problem);
        }
        if (find_ai_frame(a.dynasty) == nullptr && a.last_pass != kNoDate && a.due <= a.last_pass) {
            fail("I-12: the next pass is not after the last one");
        }
        if (ai_cooldowns_of(a.dynasty).size() > ai::kMaxCooldownsPerAgent) {
            fail("I-7: too many cooldowns of an agent");
        }
        if (ai_log_of(a.dynasty).size() > ai::kLogRing) {
            fail("I-6: the ring of the log exceeds its bound");
        }
    }
    for (const ai::Goal& g : s.goals) {
        if (const char* problem = ai_goal_problem(g)) {
            fail(problem);
        }
    }
    for (const ai::Frame& f : s.frames) {
        if (const char* problem = ai_frame_problem(f)) {
            fail(problem);
        }
    }
    for (const ai::Cooldown& c : s.cooldowns) {
        if (const char* problem = ai_cooldown_problem(c)) {
            fail(problem);
        }
    }

    // I-6: the sequence numbers of the rings never repeat and lie below the counter.
    std::vector<std::uint32_t> seqs;
    seqs.reserve(s.log.size());
    for (const ai::LogEntry& e : s.log) {
        if (const char* problem = ai_log_problem(e)) {
            fail(problem);
        }
        if (e.seq >= meta.next_log_seq) {
            fail("I-6: a record is not below the counter of the log");
        }
        seqs.push_back(e.seq);
    }
    std::ranges::sort(seqs);
    if (std::ranges::adjacent_find(seqs) != seqs.end()) {
        fail("I-6: a sequence number of the log repeats");
    }
}

}  // namespace pat::sim
