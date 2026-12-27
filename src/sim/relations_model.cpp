#include "pat/sim/kinship.hpp"
#include "pat/sim/relations_causes.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace pat::sim::relations {
namespace {

using core::Fixed32;
bool can_be_overlooked(const World& world, CharacterId id) {
    const auto* status = world.family_status(id);
    return adulthood_date(world.characters().birth_date[id.index()]) <= world.today() &&
           !world.is_tonsured(id) && (status == nullptr || (status->flags & family::kPersonDisowned) == 0);
}

/// Keep blood relatives in degree order, with stable IDs breaking ties.
std::vector<std::pair<std::uint8_t, CharacterId>>
rank_relatives(const World& world, CharacterId member, std::span<const CharacterId> candidates) {
    std::vector<std::pair<std::uint8_t, CharacterId>> relatives;
    for (const auto relative : candidates) {
        if (const auto degree = kin::blood_degree(world, member, relative); degree != 0) {
            relatives.emplace_back(degree, relative);
        }
    }
    std::ranges::sort(relatives);
    return relatives;
}

}  // namespace

Fixed32 cause_delta(const World& world,
                    CharacterId holder,
                    CharacterId target,
                    OpinionReason reason,
                    Fixed32 step,
                    Fixed32 cap) {
    if (holder == target || !world.is_alive(holder) || !world.is_alive(target)) {
        return {};
    }
    const auto sources = world.opinion_sources(holder, target);
    const auto source = std::ranges::find(sources, reason, &OpinionSource::reason);
    const auto contribution = source == sources.end() ? Fixed32{} : core::abs(source->value);
    const auto magnitude = std::min(core::abs(step), cap - contribution);
    if (magnitude <= Fixed32{}) {
        return {};
    }
    const auto delta = step < Fixed32{} ? -magnitude : magnitude;
    return world.preview_opinion_delta(holder, target, delta);
}

void apply_cause(World& world,
                 CharacterId holder,
                 CharacterId target,
                 OpinionReason reason,
                 Fixed32 step,
                 Fixed32 cap,
                 CauseKind kind) {
    if (kind == CauseKind::Pressure && step < Fixed32{}) {
        if (const auto* pair = world.feud_pair(holder, target);
            pair != nullptr && pair->has_truce(world.today())) {
            return;
        }
    }
    const auto delta = cause_delta(world, holder, target, reason, step, cap);
    if (delta == Fixed32{}) {
        return;
    }
    const auto before = kind == CauseKind::OneOff ? world.get_opinion(holder, target) : Fixed32{};
    if (world.add_opinion(holder, target, delta, reason) && kind == CauseKind::OneOff &&
        world.get_opinion(holder, target) != before) {
        (void)world.mark_feud_dirty(holder, target);
    }
}

void apply_favouritism(World& world,
                       const RelationsRules& rules,
                       CharacterId head,
                       CharacterId recipient,
                       std::span<const CharacterId> prior_recipients,
                       std::int32_t factor_permille) {
    if (!world.feud_pair_ok(head, recipient)) {
        return;
    }
    const auto& people = world.characters();
    if (people.sex[recipient.index()] != Sex::Male) {
        return;
    }
    auto peers = kin::children_of(world, head);
    if (std::ranges::find(peers, recipient) == peers.end()) {
        peers = kin::siblings_of(world, head);
        if (std::ranges::find(peers, recipient) == peers.end()) {
            return;
        }
    }
    std::erase_if(peers, [&](CharacterId peer) {
        return peer == recipient || !world.feud_pair_ok(head, peer) ||
               people.sex[peer.index()] != Sex::Male || !can_be_overlooked(world, peer) ||
               std::ranges::find(prior_recipients, peer) != prior_recipients.end();
    });
    const auto& cause = rules.causes;
    const auto relatives = rank_relatives(world, recipient, peers);
    const auto limit = std::min(relatives.size(), static_cast<std::size_t>(cause.favouritism_max_members));
    for (std::size_t i = 0; i < limit; ++i) {
        const auto peer = relatives[i].second;
        apply_cause(world,
                    peer,
                    head,
                    kFavouritism,
                    -Fixed32::from_int(cause.favouritism_head) * Fixed32::from_ratio(factor_permille, 1000),
                    Fixed32::from_int(cause.favouritism_head_cap));
        apply_cause(world,
                    peer,
                    recipient,
                    kFavouritism,
                    -Fixed32::from_int(cause.favouritism_member) * Fixed32::from_ratio(factor_permille, 1000),
                    Fixed32::from_int(cause.favouritism_member_cap));
    }
}

void apply_shamed_house(
    World& world, const RelationsRules& rules, CharacterId head, CharacterId member, int honor_delta) {
    if (honor_delta > -20) {
        return;
    }
    const auto house = world.characters().dynasty[member.index()];
    const auto& cause = rules.causes;
    const auto cap = Fixed32::from_int(cause.shamed_house_cap);
    apply_cause(world, head, member, kShamedHouse, -Fixed32::from_int(cause.shamed_house_head), cap);
    std::vector<CharacterId> candidates;
    for (const auto relative : world.members_of(house)) {
        if (relative != member && relative != head &&
            adulthood_date(world.characters().birth_date[relative.index()]) <= world.today()) {
            candidates.push_back(relative);
        }
    }
    const auto relatives = rank_relatives(world, member, candidates);
    const auto limit = std::min(relatives.size(), static_cast<std::size_t>(cause.shamed_house_max_members));
    for (std::size_t i = 0; i < limit; ++i) {
        apply_cause(world,
                    relatives[i].second,
                    member,
                    kShamedHouse,
                    -Fixed32::from_int(cause.shamed_house_member),
                    cap);
    }
}

}  // namespace pat::sim::relations
