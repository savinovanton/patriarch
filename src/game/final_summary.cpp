#include "pat/game/final_summary.hpp"

#include "pat/sim/command.hpp"
#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/kinship.hpp"
#include "pat/sim/marriage_text.hpp"

#include <algorithm>
#include <limits>
#include <set>
#include <string_view>
#include <tuple>
#include <utility>

namespace pat::game {
namespace {

namespace ev = sim::events;
namespace gm = sim::game;
using sim::CharacterId;
using sim::ChronicleEntry;
using sim::ChronicleKind;
using sim::CommandType;
using sim::DynastyId;

sim::Date summary_through(const sim::World& world) {
    const auto& setup = world.game().setup;
    // A resumed sandbox retains the win in GameSetup. Its next report covers the years
    // played after that win, up to the exact snapshot the runner published at the deadline.
    if (setup.status == gm::GameStatus::Sandbox && (setup.flags & gm::kGameSummaryShown) != 0) {
        return world.today();
    }
    return setup.end_date == sim::kNoDate ? world.today() : setup.end_date;
}

std::span<const gm::ScoreRow> score_snapshots_through(const gm::State& game, sim::Date through) {
    const auto end = std::ranges::upper_bound(game.scores, through.year(), {}, &gm::ScoreRow::year);
    return {game.scores.begin(), end};
}

std::string_view family_note_key(const ChronicleEntry& entry) {
    if (entry.kind != ChronicleKind::Note || entry.param < 0 ||
        entry.param > std::numeric_limits<std::uint16_t>::max()) {
        return {};
    }
    return sim::marriage_chronicle_key(static_cast<std::uint16_t>(entry.param), entry.b.valid());
}

bool event_note(const ChronicleEntry& entry, std::string_view key) {
    return entry.kind == ChronicleKind::Note && entry.param == ev::chronicle_event_param(ev::event_key(key));
}

std::optional<std::size_t>
descendant_generation(const sim::World& world, CharacterId first_head, CharacterId head) {
    if (head == first_head) {
        return 1;
    }
    std::size_t previous_count = 0;
    for (std::size_t depth = 1;; ++depth) {
        const auto ancestors = sim::kin::ancestors_of(world, head, depth);
        if (std::ranges::find(ancestors, first_head) != ancestors.end()) {
            return depth + 1;
        }
        if (ancestors.size() == previous_count) {
            return std::nullopt;
        }
        previous_count = ancestors.size();
    }
}

std::vector<FinalHead> build_heads(const sim::World& world,
                                   DynastyId dynasty,
                                   const std::vector<ChronicleEntry>& records,
                                   bool include_current_head) {
    std::vector<FinalHead> heads;
    const auto append = [&](CharacterId person, sim::Date date) {
        const auto first = heads.empty() ? person : heads.front().person;
        heads.push_back({person, date, descendant_generation(world, first, person)});
    };
    for (const auto& entry : records) {
        if (entry.kind != ChronicleKind::HeadChanged) {
            continue;
        }
        if (heads.empty() && entry.a.valid()) {
            append(entry.a, sim::kNoDate);
        }
        if (entry.b.valid() &&
            (heads.empty() || heads.back().person != entry.b || heads.back().accession != entry.date)) {
            append(entry.b, entry.date);
        }
    }
    if (include_current_head) {
        const auto current = world.dynasties().head[dynasty.index()];
        if (current.valid() && (heads.empty() || heads.back().person != current)) {
            append(current, sim::kNoDate);
        }
    }
    return heads;
}

DecisionDelta snapshot_delta(const gm::DecisionSnapshot& before, const gm::DecisionSnapshot& after) {
    std::optional<std::int32_t> favor;
    if (before.favor_x100 != gm::kUnknownDecisionFavor && after.favor_x100 != gm::kUnknownDecisionFavor) {
        favor = std::int32_t{after.favor_x100} - before.favor_x100;
    }
    return {
        .score = std::int64_t{after.score} - before.score,
        .treasury_rub = std::int64_t{after.treasury_rub} - before.treasury_rub,
        .honor = std::int64_t{after.honor} - before.honor,
        .prestige = std::int64_t{after.prestige} - before.prestige,
        .members = std::int32_t{after.members} - before.members,
        .offices = std::int32_t{after.offices} - before.offices,
        .favor_x100 = favor,
    };
}

std::vector<FinalDecision> build_decisions(std::span<const gm::KeyDecision> decisions, sim::Date through) {
    std::vector<FinalDecision> result;
    result.reserve(decisions.size());
    for (auto decision : decisions) {
        if (decision.after_due > through) {
            decision.flags &= static_cast<std::uint8_t>(~gm::kDecisionAfterFilled);
            decision.after = {};
        }
        const auto complete = (decision.flags & gm::kDecisionAfterFilled) != 0;
        result.push_back(
            {decision,
             complete ? std::optional{snapshot_delta(decision.before, decision.after)} : std::nullopt});
    }
    // World already stores decisions in ascending sequence and date order.
    return result;
}

FinalFactKind fact_kind(const ChronicleEntry& entry,
                        std::string_view family_key,
                        const std::set<CharacterId>& heirs,
                        const std::set<CharacterId>& heads) {
    if (entry.kind == ChronicleKind::Extinction || entry.kind == ChronicleKind::HeadChanged) {
        return FinalFactKind::Succession;
    }
    if (entry.kind == ChronicleKind::Death && heads.contains(entry.a)) {
        return FinalFactKind::HeadDeath;
    }
    if (entry.kind == ChronicleKind::Birth && heirs.contains(entry.a)) {
        return FinalFactKind::HeirBirth;
    }
    if (family_key == "chronicle.family.married") {
        return FinalFactKind::Wedding;
    }
    return FinalFactKind::Other;
}

bool same_character(CharacterId person, std::uint32_t arg) {
    return person.valid() && person == CharacterId(arg);
}

bool covered_by_decision(const ChronicleEntry& entry,
                         std::string_view family_key,
                         DynastyId house,
                         const gm::KeyDecision& decision) {
    if (entry.kind != ChronicleKind::Note) {
        return false;
    }
    const auto tag = static_cast<CommandType>(decision.tag);
    if (tag == CommandType::ChooseEventOption) {
        // Event effects queue RecordChronicle for the next command boundary.
        return (decision.chronicle_param & ev::kChronicleEventBit) != 0 && entry.date == decision.date + 1 &&
               entry.param == decision.chronicle_param && entry.a == CharacterId(decision.arg) &&
               entry.b == decision.chronicle_second;
    }
    if (entry.date != decision.date) {
        return false;
    }
    switch (tag) {
        case CommandType::RespondMarriage: {
            if (!same_character(entry.a, decision.arg)) {
                return false;
            }
            const auto response = static_cast<sim::family::NegotiationResult>(decision.option);
            return (response == sim::family::NegotiationResult::Accepted &&
                    (family_key == "chronicle.family.marriage_accepted" ||
                     family_key == "chronicle.family.betrothed")) ||
                   (response == sim::family::NegotiationResult::Refused &&
                    family_key == "chronicle.family.marriage_refused");
        }
        case CommandType::Wed:
            return family_key == "chronicle.family.married" && same_character(entry.a, decision.arg);
        case CommandType::SetHeir:
            return family_key == "chronicle.family.heir_designated" && same_character(entry.a, decision.arg);
        case CommandType::ChangeSuccessionLaw:
            return family_key == "chronicle.family.law_changed" && house == DynastyId(decision.arg);
        case CommandType::Disown:
            return family_key == "chronicle.family.disowned" && same_character(entry.a, decision.arg);
        case CommandType::Tonsure:
            return family_key == "chronicle.family.tonsured" && same_character(entry.a, decision.arg);
        case CommandType::PressClaim:
            return entry.param == sim::crisis::kNoteClaimPressed && same_character(entry.a, decision.arg);
        default:
            return false;
    }
}

std::vector<FinalFact> select_chronicle(const gm::State& game,
                                        const std::vector<ChronicleEntry>& records,
                                        const std::vector<FinalHead>& heads,
                                        std::span<const gm::KeyDecision> decisions) {
    std::set<CharacterId> known_heads;
    for (const auto& head : heads) {
        known_heads.insert(head.person);
    }
    auto heirs = known_heads;
    for (const auto& entry : records) {
        if (entry.a.valid() && (family_note_key(entry) == "chronicle.family.heir_designated" ||
                                event_note(entry, "chronicle.life_heir_birth_court") ||
                                event_note(entry, "chronicle.life_heir_birth_family"))) {
            heirs.insert(entry.a);
        }
    }

    std::vector<FinalFact> facts;
    std::set<std::tuple<sim::Date, ChronicleKind, CharacterId, CharacterId, std::int32_t>> seen;
    for (const auto& entry : records) {
        if (entry.date < game.setup.start_date) {
            continue;
        }
        const auto family_key = family_note_key(entry);
        if (std::ranges::any_of(decisions, [&](const gm::KeyDecision& decision) {
                return covered_by_decision(entry, family_key, game.setup.player, decision);
            })) {
            continue;
        }
        if (seen.emplace(entry.date, entry.kind, entry.a, entry.b, entry.param).second) {
            facts.push_back({entry, fact_kind(entry, family_key, heirs, known_heads)});
        }
    }
    if (game.setup.end_date != sim::kNoDate) {
        // The outcome is persisted separately from the family chronicle.
        facts.push_back({{game.setup.end_date, ChronicleKind::Note, {}, {}, 0}, FinalFactKind::GameEnd});
    }
    std::stable_sort(facts.begin(), facts.end(), [](const FinalFact& a, const FinalFact& b) {
        return std::tie(a.kind, a.entry.date) > std::tie(b.kind, b.entry.date);
    });
    if (facts.size() > kMaxFinalChronicleFacts) {
        facts.resize(kMaxFinalChronicleFacts);
    }
    std::stable_sort(facts.begin(), facts.end(), [](const FinalFact& a, const FinalFact& b) {
        return a.entry.date < b.entry.date;
    });
    return facts;
}

std::vector<gm::ScoreRow> rank_latest_snapshots(std::span<const gm::ScoreRow> snapshots,
                                                std::span<const DynastyId> roster) {
    std::vector<gm::ScoreRow> ranking;
    for (auto row = snapshots.rbegin(); row != snapshots.rend(); ++row) {
        if (!ranking.empty() && row->year != ranking.front().year) {
            break;
        }
        if (std::ranges::find(roster, row->dynasty) != roster.end()) {
            ranking.push_back(*row);
        }
    }
    std::ranges::sort(ranking, gm::score_precedes);
    return ranking;
}

void add_score_history(FinalSummary& summary,
                       const sim::World& world,
                       const gm::GameRules& rules,
                       std::span<const DynastyId> scored,
                       const sim::SuccessionRules& succession,
                       sim::Date through) {
    const auto player = summary.player;
    const auto snapshots = score_snapshots_through(world.game(), through);
    std::vector<DynastyId> roster(scored.begin(), scored.end());
    roster.push_back(player);
    const bool historical = through < world.today();
    const auto ranking =
        historical ? rank_latest_snapshots(snapshots, roster)
                   : gm::dynasty_ranking(
                         world, rules, roster, static_cast<std::int16_t>(through.year()), succession);
    summary.scored_houses = ranking.size();
    const auto player_rank = std::ranges::find(ranking, player, &gm::ScoreRow::dynasty);
    if (player_rank != ranking.end()) {
        summary.rank = static_cast<std::size_t>(player_rank - ranking.begin()) + 1;
    }
    if (!ranking.empty()) {
        summary.ranking_date = historical ? sim::Date::from_ymd(ranking.front().year, 1, 1) : through;
    }

    summary.score_history.push_back({player, {}});
    for (const auto& row : ranking) {
        if (summary.score_history.size() > kMaxFinalRivals) {
            break;
        }
        if (row.dynasty != player) {
            summary.score_history.push_back({row.dynasty, {}});
        }
    }
    for (const auto& row : snapshots) {
        const auto series = std::ranges::find(summary.score_history, row.dynasty, &FinalScoreSeries::dynasty);
        if (series != summary.score_history.end()) {
            series->snapshots.push_back(row);
        }
    }
}

}  // namespace

FinalSummary build_final_summary(const sim::World& world, const gm::GameRules& rules) {
    std::set<DynastyId> scored;
    for (const auto& row : score_snapshots_through(world.game(), summary_through(world))) {
        scored.insert(row.dynasty);
    }
    const std::vector<DynastyId> roster(scored.begin(), scored.end());
    return build_final_summary(world, rules, roster, sim::SuccessionRules::defaults());
}

FinalSummary build_final_summary(const sim::World& world,
                                 const gm::GameRules& rules,
                                 std::span<const DynastyId> scored,
                                 const sim::SuccessionRules& succession) {
    FinalSummary summary;
    if (!gm::has_game(world)) {
        return summary;
    }
    const auto& game = world.game();
    summary.player = gm::player_dynasty(world);
    summary.status = gm::game_status(world);
    summary.reason = game.setup.end_reason;
    summary.start_date = game.setup.start_date;
    summary.end_date = game.setup.end_date;
    const auto through = summary_through(world);
    summary.years_played = sim::age_years(summary.start_date, through);
    summary.house_name = world.dynasties().name[summary.player.index()];
    if (const auto* custom = gm::custom_texts(world)) {
        summary.custom_house = *custom;
    }
    summary.score = gm::dynasty_score(world, rules, summary.player, succession);
    summary.goals = game.goals;
    const auto decision_end = std::ranges::upper_bound(game.decisions, through, {}, &gm::KeyDecision::date);
    const std::span<const gm::KeyDecision> decisions(game.decisions.begin(), decision_end);
    summary.decisions = build_decisions(decisions, through);
    const auto records = world.query_chronicle(summary.player, sim::kNoDate, through);
    summary.heads = build_heads(world, summary.player, records, through == world.today());
    summary.chronicle = select_chronicle(game, records, summary.heads, decisions);
    add_score_history(summary, world, rules, scored, succession, through);
    return summary;
}

}  // namespace pat::game
