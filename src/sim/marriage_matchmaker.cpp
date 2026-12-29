#include "pat/sim/marriage_matchmaker.hpp"

#include "pat/sim/ai/rules.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/marriage_score.hpp"
#include "pat/sim/system.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <variant>

namespace pat::sim {
bool reserved_for_envoy(std::span<const family::Negotiation> offers, CharacterId id) {
    return std::ranges::any_of(offers,
                               [id](const auto& offer) { return offer.groom == id || offer.bride == id; });
}
namespace {

std::uint64_t scan_cost(const ai::BudgetRules& costs, std::size_t rows) {
    const auto block = static_cast<std::uint64_t>(costs.filter_rows);
    return ((rows + block - 1) / block) * static_cast<std::uint64_t>(costs.filter_wu);
}

bool ranks_before(const RankedMatch& left, const RankedMatch& right) {
    return left.match_value != right.match_value ? left.match_value > right.match_value
                                                 : left.person.value() < right.person.value();
}

/// An upper bound includes that candidate. A lower bound resumes strictly after it.
/// Returns false when the work budget or candidate cap interrupts the scan.
template <class Visit>
bool visit_scored_matches(const World& world,
                          const MarriageRules& rules,
                          CharacterId member,
                          const MatchFilter& filter,
                          std::int32_t& remaining,
                          Visit&& visit,
                          CharacterId after = {},
                          CharacterId through = {},
                          CharacterId* last_checked = nullptr) {
    if (!world.dynasty_mode() || !world.is_alive(member) || reserved_for_envoy(filter.reserved, member)) {
        return true;
    }
    const auto& costs = ai::rules_or_default(filter.ai).budget;
    if (filter.budget && filter.budget->remaining() < static_cast<std::uint64_t>(costs.filter_wu)) {
        return false;
    }
    const AdultEnvoyQuery query(world, rules, member, filter.faith, filter.reserved);
    if (!query.ready()) {
        return true;
    }
    EnvoyScoreQuery scores(world, rules, member, filter.public_estimate);
    std::int32_t left_in_block = 0;
    const auto living = world.living();
    // The living index is sorted by ID. Seeking a boundary skips the checked prefix.
    const auto first = after.valid() ? std::upper_bound(living.begin(), living.end(), after) : living.begin();
    const auto last = through.valid() ? std::upper_bound(first, living.end(), through) : living.end();
    for (auto current = first; current != last; ++current) {
        if (remaining <= 0) {
            return false;
        }
        if (filter.budget) {
            if (left_in_block == 0) {
                if (!filter.budget->try_spend(static_cast<std::uint64_t>(costs.filter_wu))) {
                    return false;
                }
                left_in_block = costs.filter_rows;
            }
            --left_in_block;
        }
        const auto person = *current;
        if (!query.may_consider(person) || reserved_for_envoy(filter.reserved, person)) {
            if (filter.scan) {
                filter.scan->cursor = person;
            }
            continue;
        }
        if (filter.budget && !filter.budget->try_spend(static_cast<std::uint64_t>(costs.marriage_wu))) {
            return false;
        }
        --remaining;  // A detailed check consumes a slot even if kinship or terms rule out the pair.
        if (filter.scan) {
            filter.scan->cursor = person;
        }
        if (last_checked != nullptr) {
            *last_checked = person;
        }
        const auto terms = query.offer(person);
        if (!terms) {
            continue;
        }
        const bool predict_response = !game::is_player(world, family::negotiation_responder(*terms));
        if (const auto score = scores.evaluate(*terms, predict_response)) {
            visit(RankedMatch{person, score->match_value, score->would_accept, *terms, score->forecast});
        }
    }
    return true;
}

}  // namespace

std::vector<RankedMatch>
rank_matches(const World& world, const MarriageRules& rules, CharacterId member, const MatchFilter& filter) {
    std::vector<RankedMatch> matches;
    const auto cap = rules.matchmaker.matchmaker_candidate_cap;
    auto remaining = filter.scan ? std::clamp(filter.scan->remaining, 0, cap) : cap;
    const auto after = filter.scan ? filter.scan->cursor : CharacterId{};
    const bool finished = visit_scored_matches(
        world,
        rules,
        member,
        filter,
        remaining,
        [&](const RankedMatch& row) { matches.push_back(row); },
        after);
    if (filter.scan) {
        filter.scan->remaining = remaining;
        filter.scan->complete = finished || remaining == 0;
    }
    std::ranges::sort(matches, ranks_before);
    return matches;
}

void reserve_marriage_envoys(const World& world,
                             const MarriageRules& rules,
                             const FaithPolicy* faith,
                             std::span<const Command> commands,
                             std::vector<family::Negotiation>& reserved) {
    // An earlier planner can already have earmarked someone for the next command boundary.
    for (const auto& command : commands) {
        if (const auto* offer = std::get_if<cmd::SendMarriageEnvoy>(&command.payload)) {
            std::optional<family::Negotiation> terms;
            if (can_send_envoy(world,
                               rules,
                               command.actor,
                               offer->groom,
                               offer->bride,
                               offer->dispensation != 0,
                               faith,
                               &terms,
                               reserved)
                    .empty() &&
                terms) {
                reserved.push_back(*terms);
            }
        }
    }
}

void plan_marriage_envoys(World& world,
                          const MarriageRules& rules,
                          const FaithPolicy* faith,
                          TickContext& tick) {
    if (!world.dynasty_mode() || !world.has_family_negotiation_capacity() || tick.budget.remaining() == 0) {
        return;
    }
    const auto* ai_rules = tick.content ? tick.content->ai : nullptr;
    const auto& costs = ai::rules_or_default(ai_rules).budget;
    const auto emit_cost = static_cast<std::uint64_t>(costs.emit_wu);
    WorkBudget allowance;
    allowance.reset(std::min(tick.budget.remaining(), static_cast<std::uint64_t>(costs.quota_wu)));
    std::vector<DynastyId> senders;
    for (std::uint32_t i = 0; i < world.dynasties().size(); ++i) {
        const DynastyId house(i);
        if (is_monthly_slot(i, tick.date) && !game::is_player(world, house) && !is_ai_managed(world, house) &&
            !world.dynasty_extinct(house) && can_start_marriage_envoy(world, rules, house).empty()) {
            senders.push_back(house);
        }
    }
    if (senders.empty()) {
        return;
    }
    std::vector<family::Negotiation> reserved;
    reserve_marriage_envoys(world, rules, faith, tick.emitted, reserved);
    const auto birth_order = [&](CharacterId id) {
        return std::pair{world.characters().birth_date[id.index()], id.value()};
    };
    std::vector<CharacterId> members;
    std::vector<CharacterId> prefix;
    // Divide the remaining allowance among houses still due. Unused shares remain available.
    for (std::size_t i = 0; i < senders.size(); ++i) {
        const auto house = senders[i];
        const auto share = allowance.remaining() / (senders.size() - i);
        const auto cost = scan_cost(costs, world.members_of(house).size());
        if (share <= cost + emit_cost || !world.has_family_negotiation_capacity(reserved.size()) ||
            std::ranges::find(reserved, house, &family::Negotiation::initiator) != reserved.end()) {
            continue;
        }
        allowance.spend(cost);
        const auto household = world.members_of(house);
        members.assign(household.begin(), household.end());
        std::ranges::make_heap(members, std::ranges::greater{}, birth_order);
        WorkBudget budget;
        budget.reset(share - cost - emit_cost);
        auto remaining = rules.matchmaker.matchmaker_candidate_cap;
        std::optional<RankedMatch> selected;
        const MatchFilter filter{faith, reserved, &budget, ai_rules};

        const auto* cursor =
            rules.matchmaker.resume_capped_searches ? world.marriage_search_cursor(house) : nullptr;
        const auto pop_member = [&] {
            std::ranges::pop_heap(members, std::ranges::greater{}, birth_order);
            members.pop_back();
        };
        prefix.clear();
        if (cursor != nullptr) {
            const auto start = std::pair{cursor->sender_birth_date, cursor->sender.value()};
            // Save the older members in birth order for the wrap. The cursor's member can
            // take part twice, with disjoint candidate ranges.
            while (!members.empty() && birth_order(members.front()) < start) {
                prefix.push_back(members.front());
                pop_member();
            }
            if (!members.empty() && birth_order(members.front()) == start) {
                prefix.push_back(members.front());
            }
        }

        std::optional<family::MarriageSearchCursor> latest;
        const auto scan_member = [&](CharacterId member, CharacterId after, CharacterId through) {
            if (remaining <= 0 ||
                budget.remaining() < static_cast<std::uint64_t>(costs.filter_wu + costs.marriage_wu)) {
                return false;
            }
            CharacterId last_checked;
            const bool finished = visit_scored_matches(
                world,
                rules,
                member,
                filter,
                remaining,
                [&](const RankedMatch& row) {
                    if (row.match_value >= rules.matchmaker.matchmaker_min_value &&
                        row.would_accept.value_or(true) && (!selected || ranks_before(row, *selected))) {
                        selected = row;
                    }
                },
                after,
                through,
                &last_checked);
            if (last_checked.valid()) {
                latest = family::MarriageSearchCursor{birth_order(member).first, member, last_checked};
            }
            return finished;
        };

        // Priority belongs to the first adult with a viable match. Every sibling draws on
        // the same scan budget and the same number of detailed checks for this house.
        bool completed = true;
        while (!members.empty() && !selected) {
            const auto member = members.front();
            const auto after =
                cursor != nullptr && member == cursor->sender ? cursor->candidate : CharacterId{};
            if (!scan_member(member, after, {})) {
                completed = false;
                break;
            }
            pop_member();
        }
        if (cursor != nullptr && completed && !selected) {
            for (const auto member : prefix) {
                const auto through = member == cursor->sender ? cursor->candidate : CharacterId{};
                if (!scan_member(member, {}, through)) {
                    completed = false;
                    break;
                }
                if (selected) {
                    break;
                }
            }
        }
        allowance.spend(budget.used());
        if (!selected) {
            if (completed) {
                (void)world.clear_marriage_search_cursor(house);
            } else if (rules.matchmaker.resume_capped_searches && latest &&
                       (remaining == 0 || cursor != nullptr)) {
                // A capped initial search starts a continuation. A work-budget stop can
                // advance an existing continuation without repeating its checked prefix.
                (void)world.set_marriage_search_cursor(house, *latest);
            }
            continue;
        }
        (void)world.clear_marriage_search_cursor(house);
        const auto& terms = selected->terms;
        allowance.spend(emit_cost);
        reserved.push_back(terms);
        tick.emit(Command{house, cmd::SendMarriageEnvoy{terms.groom, terms.bride, terms.dispensation}});
    }
    tick.budget.spend(allowance.used());
}

}  // namespace pat::sim
