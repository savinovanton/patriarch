#include "pat/sim/ai/tier_period.hpp"
#include "pat/sim/ai/view.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/education.hpp"
#include "pat/sim/game/founding.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/marriage_matchmaker.hpp"
#include "pat/sim/marriage_score.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/succession_commands.hpp"
#include "pat/sim/work_budget.hpp"

#include <algorithm>
#include <tuple>

namespace pat::sim::ai {
namespace {
Skill school_preference(Archetype kind) {
    switch (kind) {
        case Archetype::Ambitious:
        case Archetype::Loyalist:
            return Skill::Diplomacy;
        case Archetype::Schemer:
            return Skill::Intrigue;
        case Archetype::Pious:
        case Archetype::Reformer:
            return Skill::Learning;
        case Archetype::Warrior:
            return Skill::Martial;
        case Archetype::Steward:
        case Archetype::Acquisitive:
            return Skill::Stewardship;
    }
    return Skill::Stewardship;
}

std::optional<MatchProspect> prospect(const World& world,
                                      const MarriageRules& rules,
                                      const family::Negotiation& terms,
                                      CharacterId partner,
                                      std::int32_t value,
                                      std::optional<Forecast> forecast) {
    if (value < rules.matchmaker.matchmaker_min_value || !forecast || *forecast == Forecast::Unlikely) {
        return std::nullopt;
    }
    const auto other = family::negotiation_responder(terms);
    const auto* mine = world.find_dynasty_faith(terms.initiator);
    const auto* theirs = world.find_dynasty_faith(other);
    return MatchProspect{partner,
                         terms.groom,
                         terms.bride,
                         value,
                         mine && theirs && mine->faith == theirs->faith,
                         game::is_player(world, other),
                         world.economy_present() ? envoy_cost(rules, false) : 0};
}
}  // namespace

std::optional<cmd::SetHeir> AiView::heir_order() const {
    if (!world_.dynasty_mode() || !world_.exists(viewer_) || game::is_player(world_, viewer_) ||
        world_.dynasties().succession_law[viewer_.index()] != SuccessionLaw::Appointment)
        return std::nullopt;
    const auto* state = world_.family_succession(viewer_);
    if (state && world_.is_alive(state->designated_heir))
        return std::nullopt;
    const auto head = world_.dynasties().head[viewer_.index()];
    if (!world_.is_alive(head))
        return std::nullopt;
    const auto& rules = succession_or_default(content_ ? content_->succession : nullptr);
    const auto heir = resolve_successor(world_, rules, viewer_, head).lawful_heir;
    const cmd::SetHeir order{heir, {}};
    if (!heir.valid() || !validate_succession_command(world_, rules, viewer_, order))
        return std::nullopt;
    return order;
}

std::optional<cmd::SetEducation> AiView::education_order(CharacterId child) const {
    if (!world_.dynasty_mode() || !world_.is_alive(child) || !world_.exists(viewer_) ||
        world_.characters().dynasty[child.index()] != viewer_ || game::is_player(world_, viewer_))
        return std::nullopt;
    const auto row = agent();
    const auto& rules = content_ && content_->founding ? content_->founding->birth.rules : kDefaultDemography;
    return suggest_education(world_,
                             child,
                             row ? std::optional{school_preference(row->archetype)} : std::nullopt,
                             content_ ? content_->traits : nullptr,
                             rules);
}

bool AiView::next_pupil(WorkBudget& budget, CharacterId& cursor, CharacterId& pupil) const {
    pupil = {};
    if (!world_.exists(viewer_))
        return true;
    // House membership uses swap removal. Resume by stable id after deaths or a change of house.
    const auto members = world_.members_of(viewer_);
    std::vector<CharacterId> ordered(members.begin(), members.end());
    std::ranges::sort(ordered);
    for (const auto id : ordered) {
        if (cursor.valid() && id <= cursor)
            continue;
        if (!budget.try_spend(static_cast<std::uint64_t>(rules_.budget.object_wu)))
            return false;
        cursor = id;
        if (education_order(id)) {
            pupil = id;
            break;
        }
    }
    return true;
}

CharacterId AiView::proposer() const {
    if (!marriage_ || !world_.exists(viewer_) || game::is_player(world_, viewer_) ||
        !can_start_marriage_envoy(world_, *marriage_, viewer_).empty()) {
        return {};
    }
    const auto* faith = content_ ? content_->faith : nullptr;
    std::vector<CharacterId> eligible;
    for (auto member : world_.members_of(viewer_)) {
        if (reserved_for_envoy(reserved_envoys_, member)) {
            continue;
        }
        const AdultEnvoyQuery query(world_, *marriage_, member, faith, reserved_envoys_);
        if (query.ready()) {
            eligible.push_back(member);
        }
    }
    if (eligible.empty()) {
        return {};
    }
    std::ranges::sort(eligible, {}, [&](CharacterId id) {
        return std::pair{world_.characters().birth_date[id.index()], id.value()};
    });
    // Share turns across the family. Finishing a suspended scan on a different day keeps its turn.
    const auto* frame = world_.find_ai_frame(viewer_);
    const auto day = frame ? frame->started : today();
    const auto row = agent();
    const auto period = row ? tier_period_days(rules_, row->tier) : 1;
    const auto turn = static_cast<std::uint32_t>(day.days() / std::max(period, 1));
    return eligible[turn % eligible.size()];
}

MatchPage AiView::matches(WorkBudget& budget, CharacterId cursor, std::int32_t examined, bool reduced) const {
    MatchPage result;
    const auto member = proposer();
    if (!member.valid()) {
        return result;
    }
    const auto cap = marriage_->matchmaker.matchmaker_candidate_cap / (reduced ? 2 : 1);
    MatchScan scan{cursor, std::max(0, cap - examined), false};
    const MatchFilter filter{
        content_ ? content_->faith : nullptr, reserved_envoys_, &budget, &rules_, &scan, true};
    for (const auto& candidate : rank_matches(world_, *marriage_, member, filter)) {
        auto row = prospect(
            world_, *marriage_, candidate.terms, candidate.person, candidate.match_value, candidate.forecast);
        if (row) {
            result.rows.push_back(*row);
        }
    }
    result.cursor = scan.cursor;
    result.examined = cap - scan.remaining;
    result.complete = scan.complete;
    return result;
}

std::optional<MatchProspect> AiView::match(CharacterId partner) const {
    const auto member = proposer();
    if (!member.valid()) {
        return std::nullopt;
    }
    const auto* faith = content_ ? content_->faith : nullptr;
    const AdultEnvoyQuery query(world_, *marriage_, member, faith, reserved_envoys_);
    if (!query.may_consider(partner) || reserved_for_envoy(reserved_envoys_, partner)) {
        return std::nullopt;
    }
    const auto terms = query.offer(partner);
    if (!terms) {
        return std::nullopt;
    }
    EnvoyScoreQuery scores(world_, *marriage_, member, true);
    const auto value = scores.evaluate(*terms, false);
    return value ? prospect(world_, *marriage_, *terms, partner, value->match_value, value->forecast)
                 : std::nullopt;
}

std::optional<Date> AiView::proposal_refused(CharacterId partner) const {
    const auto& rows = world_.family().outcomes;
    const auto row = std::find_if(rows.rbegin(), rows.rend(), [&](const auto& outcome) {
        return outcome.initiator == viewer_ && (outcome.groom == partner || outcome.bride == partner);
    });
    return row != rows.rend() && row->result == family::NegotiationResult::Refused
               ? std::optional<Date>{row->answered}
               : std::nullopt;
}

std::optional<std::int32_t> AiView::pending_match_value(CharacterId partner) const {
    if (!marriage_) {
        return std::nullopt;
    }
    const auto& pending = world_.family().negotiations;
    const auto row = std::ranges::find_if(pending, [&](const auto& offer) {
        return offer.initiator == viewer_ && (offer.groom == partner || offer.bride == partner);
    });
    if (row == pending.end()) {
        return std::nullopt;
    }
    const auto member = row->groom == partner ? row->bride : row->groom;
    EnvoyScoreQuery scores(world_, *marriage_, member, true);
    const auto value = scores.evaluate(*row, false);
    return value ? std::optional<std::int32_t>{value->match_value} : std::nullopt;
}
}  // namespace pat::sim::ai
