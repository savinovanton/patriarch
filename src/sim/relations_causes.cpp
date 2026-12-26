#include "pat/sim/relations_causes.hpp"

#include "pat/sim/court/appointment.hpp"
#include "pat/sim/court/parties.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/court_text.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/kinship.hpp"
#include "pat/sim/marriage_envoy.hpp"

#include <algorithm>
#include <array>
#include <tuple>
#include <vector>

#include "relations_trait_slots.hpp"

namespace pat::sim::relations {
namespace {

using core::Fixed32;
using enum TraitSlot;

constexpr std::array kReasonKeys{
    economy::TermKey{kHeirPassedOver, "relations.reason.code_41"},
    economy::TermKey{kOpinionReasonHeirRivalry, "relations.reason.code_42"},
    economy::TermKey{kOfficePassedOver, "relations.reason.code_43"},
    economy::TermKey{kFavouritism, "relations.reason.code_44"},
    economy::TermKey{kUnwantedMatch, "relations.reason.code_45"},
    economy::TermKey{kDefiedHead, "relations.reason.code_46"},
    economy::TermKey{kShamedHouse, "relations.reason.code_47"},
    economy::TermKey{50, "relations.reason.code_50"},
    economy::TermKey{51, "relations.reason.code_51"},
    economy::TermKey{52, "relations.reason.code_52"},
    economy::TermKey{kCompensated, "relations.reason.code_53"},
    // Event opinion reasons include the event offset (500). Keep the card and the relations tab in sync.
    economy::TermKey{554, "relations.reason.code_554"},
    economy::TermKey{555, "relations.reason.code_555"},
};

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

CharacterId strongest_enemy(const World& world, CharacterId member) {
    CharacterId enemy;
    Fixed32 lowest;
    for (const auto& entry : world.opinions_from(member)) {
        if (!world.feud_pair_ok(member, entry.target) ||
            world.feud_level(member, entry.target) < FeudLevel::Cooling) {
            continue;
        }
        const auto opinion = entry.total();
        if (!enemy.valid() || std::tuple{opinion, entry.target} < std::tuple{lowest, enemy}) {
            enemy = entry.target;
            lowest = opinion;
        }
    }
    return enemy;
}

namespace {

int unwanted_match_signs(const World& world, CharacterId member, CharacterId spouse, int spouse_rank_delta) {
    const auto& people = world.characters();
    const auto a = people.birth_date[member.index()];
    const auto b = people.birth_date[spouse.index()];
    const auto has_trait = [&](CharacterId character, TraitSlot trait) {
        return std::ranges::find(people.traits[character.index()], trait) !=
               people.traits[character.index()].end();
    };
    return static_cast<int>(spouse_rank_delta <= -2) +
           static_cast<int>(age_years(std::min(a, b), std::max(a, b)) >= 20) +
           static_cast<int>(spouse_rank_delta < 0 && has_trait(member, Proud)) +
           static_cast<int>(world.get_opinion(member, spouse) <= Fixed32::from_int(-10)) +
           static_cast<int>((has_trait(member, Freethinker) && has_trait(spouse, Devout)) ||
                            (has_trait(member, Devout) && has_trait(spouse, Freethinker)));
}

}  // namespace

std::string_view reason_key(OpinionReason reason) noexcept {
    return economy::find_term_key(kReasonKeys, reason);
}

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

void apply_office_causes(World& world,
                         const CommandContent& content,
                         const cmd::AssignOffice& grant,
                         CharacterId emperor) {
    if (content.relations == nullptr)
        return;

    constexpr auto kAmbitionThreshold = Fixed32::from_int(40);
    const auto& people = world.characters();
    const auto house = people.dynasty[grant.character.index()];
    const auto head = family_acting_head(world, house);
    const auto& office = *content.court->find_office(grant.type);
    // Finish comparisons before changing opinions. The sovereign may belong to the same house.
    struct Contender {
        CharacterId id;
        bool exceptional;
    };
    const bool exceptional_grant = (grant.flags & court::kOfficeExceptional) != 0;
    std::vector<Contender> overlooked;
    for (const auto member : world.members_of(house)) {
        if (!world.feud_pair_ok(member, grant.character))
            continue;
        const auto& traits = people.traits[member.index()];
        if (people.ambition[member.index()] < kAmbitionThreshold &&
            std::ranges::find(traits, Ambitious) == traits.end())
            continue;
        const auto eligible = court::appointment_eligibility(
            world, *content.court, office, grant.locus, member, exceptional_grant, content.traits);
        if (eligible != court::AppointmentEligibility::Ineligible)
            overlooked.push_back({member, eligible == court::AppointmentEligibility::Exceptional});
    }
    if (!overlooked.empty()) {
        // Each house may have only one petition for the vacancy. Its backing belongs to that nominee.
        const auto parties = court::party_standing(world, *content.court, emperor);
        const auto* vacancy = world.court_vacancy_at(grant.type, grant.locus);
        const auto& petitions = world.court().petitions;
        const auto petition =
            vacancy == nullptr
                ? petitions.end()
                : std::ranges::find_if(petitions, [house, vacancy](const court::Petition& row) {
                      return row.vacancy == vacancy->id && row.petitioner == house;
                  });
        const auto utility = [&](CharacterId candidate, bool exceptional) {
            const auto* support =
                petition != petitions.end() && petition->candidate == candidate ? &*petition : nullptr;
            return court::office_score(
                       world, *content.court, office, candidate, emperor, parties, exceptional, support)
                .score;
        };
        const auto winner_score = utility(grant.character, exceptional_grant);
        std::erase_if(overlooked,
                      [&](Contender other) { return utility(other.id, other.exceptional) < winner_score; });
    }

    const auto& cause = content.relations->causes;
    const auto cap = Fixed32::from_int(cause.office_passed_over_cap);
    for (const auto& other : overlooked) {
        const auto member = other.id;
        apply_cause(world,
                    member,
                    grant.character,
                    kOfficePassedOver,
                    -Fixed32::from_int(cause.office_passed_over),
                    cap);
        if (head != grant.character && world.feud_pair_ok(member, head))
            apply_cause(world,
                        member,
                        head,
                        kOfficePassedOver,
                        -Fixed32::from_int(cause.office_passed_over_head),
                        cap);
    }

    std::vector<CharacterId> prior;
    for (const auto& seat : world.court().offices)
        if (world.feud_pair_ok(grant.character, seat.holder))
            prior.push_back(seat.holder);
    // A resignation ends a holding but does not erase the house's memory of the grant.
    for (const auto& entry : world.chronicle(house)) {
        if (entry.kind == ChronicleKind::Note && entry.param > kOfficeAssignedNote &&
            entry.param <= kOfficeAssignedNote + court::kMaxOfficeTypeSlot &&
            world.feud_pair_ok(grant.character, entry.a))
            prior.push_back(entry.a);
    }
    apply_favouritism(world, *content.relations, head, grant.character, prior);
}

void apply_wedding_causes(World& world,
                          const RelationsRules& rules,
                          CharacterId member,
                          CharacterId spouse,
                          CharacterId head,
                          int spouse_rank_delta) {
    const auto& cause = rules.causes;
    if (head.valid()) {
        apply_cause(world,
                    member,
                    head,
                    kUnwantedMatch,
                    -Fixed32::from_int(unwanted_match_signs(world, member, spouse, spouse_rank_delta) *
                                       cause.unwanted_match_per_sign),
                    Fixed32::from_int(cause.unwanted_match_cap));
    }
    if (spouse_rank_delta <= 0) {
        return;
    }
    const auto enemy = strongest_enemy(world, member);
    if (!enemy.valid()) {
        return;
    }
    const auto cap = Fixed32::from_int(cause.compensated_cap);
    apply_cause(world, member, head, kCompensated, Fixed32::from_int(cause.compensated_head), cap);
    apply_cause(world, member, enemy, kCompensated, Fixed32::from_int(cause.compensated_enemy), cap);
}

void apply_defied_head(
    World& world, const RelationsRules& rules, CharacterId head, CharacterId member, Fixed32 delta) {
    if (delta < Fixed32{} && world.is_alive(member) && world.is_alive(head) &&
        head == family_acting_head(world, world.characters().dynasty[member.index()])) {
        apply_cause(world, head, member, kDefiedHead, delta, Fixed32::from_int(rules.causes.defied_head_cap));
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
