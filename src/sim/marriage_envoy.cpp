#include "pat/sim/marriage_envoy.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/economy/settlement.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/marriage_score.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>

namespace pat::sim {
namespace {

family::Negotiation envoy_parties(const World& world, DynastyId actor, CharacterId groom, CharacterId bride) {
    const auto& people = world.characters();
    if (world.exists(groom) && world.exists(bride) && people.sex[groom.index()] == Sex::Female &&
        people.sex[bride.index()] == Sex::Male) {
        std::swap(groom, bride);
    }
    const auto groom_house = world.exists(groom) ? people.dynasty[groom.index()] : DynastyId{};
    const auto bride_house = world.exists(bride) ? people.dynasty[bride.index()] : DynastyId{};
    family::Negotiation row;
    row.initiator = actor.valid() ? actor : groom_house;
    row.groom = groom;
    row.bride = bride;
    row.groom_house = groom_house;
    row.bride_house = bride_house;
    return row;
}

bool same_pair(CharacterId a, CharacterId b, CharacterId groom, CharacterId bride) {
    return (a == groom && b == bride) || (a == bride && b == groom);
}

bool involves_house(const family::Negotiation& row, DynastyId house) {
    return house.valid() && (row.groom_house == house || row.bride_house == house);
}

void sort_denials(MarriageDenials& denials) {
    std::ranges::sort(denials);
    const auto duplicates = std::ranges::unique(denials);
    denials.erase(duplicates.begin(), duplicates.end());
}

struct EnvoyDowry {
    economy::Kopecks amount = 0;
    DynastyId source;
};

EnvoyDowry envoy_dowry(const World& world, const MarriageRules& rules, const family::Negotiation& parties) {
    if (const auto widow = widow_dowry(world, parties.bride, parties.groom_house)) {
        return {widow->amount, widow->source};
    }
    return {standard_dowry(world, rules, parties.bride_house), parties.bride_house};
}

std::optional<Date> envoy_answer_date(const World& world, const MarriageRules& rules) {
    const auto due = static_cast<std::int64_t>(world.today().days()) + rules.negotiation.answer_days;
    if (!is_sane_date(world.today()) || due < world.today().days() || due > kSaneDateLimit) {
        return std::nullopt;
    }
    return Date::from_days(static_cast<std::int32_t>(due));
}

family::Negotiation envoy_terms(const World& world,
                                const MarriageRules& rules,
                                family::Negotiation row,
                                bool dispensation,
                                Date answer_due) {
    const auto dowry = envoy_dowry(world, rules, row);
    row.sent = world.today();
    row.answer_due = answer_due;
    row.dowry_kop = dowry.amount;
    row.dowry_source = dowry.source;
    row.dispensation = static_cast<std::uint8_t>(dispensation);
    return row;
}

void append_start_denials(const World& world,
                          const MarriageRules& rules,
                          DynastyId actor,
                          std::int32_t pending,
                          bool answer_date_available,
                          MarriageDenials& denials) {
    if (actor.valid() && !family_acting_head(world, actor).valid()) {
        denials.push_back(MarriageDenial::NoActingHead);
    }
    if (pending >= rules.negotiation.max_parallel_negotiations) {
        denials.push_back(MarriageDenial::HouseBusy);
    }
    if (!world.has_family_negotiation_capacity() || !answer_date_available) {
        denials.push_back(MarriageDenial::TableFull);
    }
}

}  // namespace

CharacterId family_acting_head(const World& world, DynastyId house) {
    if (!world.exists(house)) {
        return {};
    }
    CharacterId acting;
    if (const auto* regency = world.family_regency(house)) {
        acting = regency->kind == family::RegencyKind::Imperial ? regency->ward : regency->regent;
    } else if (world.family_dispute(house) != nullptr) {
        acting = world.family_caretaker(house);
    } else {
        acting = world.dynasties().head[house.index()];
    }
    return world.is_alive(acting) ? acting : CharacterId{};
}

MarriageDenials can_start_marriage_envoy(const World& world, const MarriageRules& rules, DynastyId actor) {
    if (!actor.valid()) {
        return {MarriageDenial::NoActingHead};
    }
    const auto pending = std::ranges::count_if(
        world.family().negotiations, [actor](const auto& row) { return involves_house(row, actor); });
    MarriageDenials denials;
    append_start_denials(world,
                         rules,
                         actor,
                         static_cast<std::int32_t>(pending),
                         envoy_answer_date(world, rules).has_value(),
                         denials);
    sort_denials(denials);
    return denials;
}

namespace {
bool can_pay_envoy(const World& world,
                   const MarriageRules& rules,
                   DynastyId sender,
                   bool dispensation,
                   std::span<const family::Negotiation> reserved) {
    if (!world.economy_present()) {
        return true;
    }
    // A previous planner may already have committed part of this house's treasury for the next tick.
    auto total = envoy_cost(rules, dispensation);
    for (const auto& offer : reserved) {
        if (offer.initiator == sender) {
            total += envoy_cost(rules, offer.dispensation != 0);
        }
    }
    return economy::can_afford(world, economy::AccountRef::of(sender), total);
}

MarriageDenials check_terms(const World& world,
                            const MarriageRules& rules,
                            DynastyId actor,
                            CharacterId groom,
                            CharacterId bride,
                            bool dispensation,
                            std::optional<family::Negotiation>* preview,
                            std::span<const family::Negotiation> reserved,
                            MarriageDenials denials,
                            bool preview_denied) {
    const auto parties = envoy_parties(world, actor, groom, bride);
    const auto responder = family::negotiation_responder(parties);
    const bool to_player = involves_house(parties, parties.initiator) &&
                           !game::is_player(world, parties.initiator) && game::is_player(world, responder);

    std::int32_t groom_count = 0;
    std::int32_t bride_count = 0;
    std::int32_t inbox_count = 0;
    bool initiator_already_in_inbox = false;
    bool duplicate = false;
    const auto count_offer = [&](const family::Negotiation& row) {
        if (involves_house(row, parties.groom_house)) {
            ++groom_count;
        }
        if (involves_house(row, parties.bride_house)) {
            ++bride_count;
        }
        duplicate = duplicate || same_pair(row.groom, row.bride, groom, bride);
        if (to_player && family::negotiation_responder(row) == responder) {
            ++inbox_count;
            initiator_already_in_inbox = initiator_already_in_inbox || row.initiator == parties.initiator;
        }
    };
    for (const auto& row : world.family().negotiations) {
        count_offer(row);
    }
    for (const auto& row : reserved) {
        count_offer(row);
        if (row.groom == groom || row.groom == bride || row.bride == groom || row.bride == bride) {
            denials.push_back(MarriageDenial::InNegotiation);
        }
    }
    if (!reserved.empty() && !world.has_family_negotiation_capacity(reserved.size())) {
        denials.push_back(MarriageDenial::TableFull);
    }
    if (duplicate) {
        denials.push_back(MarriageDenial::DuplicateNegotiation);
    }
    if (to_player) {
        if (!rules.matchmaker.ai_may_propose_to_player) {
            denials.push_back(MarriageDenial::PlayerInboxClosed);
        } else if (initiator_already_in_inbox || inbox_count >= rules.matchmaker.player_inbox_cap) {
            denials.push_back(MarriageDenial::PlayerInboxFull);
        }
    }
    const auto cooldown =
        to_player ? rules.matchmaker.player_pair_cooldown_days : rules.negotiation.refusal_cooldown_days;
    const bool recently_refused = to_player
                                      ? world.family_recently_refused(parties.initiator, responder, cooldown)
                                      : world.family_recently_refused(groom, bride, cooldown);
    if (recently_refused) {
        denials.push_back(MarriageDenial::RecentlyRefused);
    }

    if (!can_pay_envoy(world, rules, parties.initiator, dispensation, reserved)) {
        denials.push_back(MarriageDenial::InsufficientFunds);
    }
    const auto answer_due = envoy_answer_date(world, rules);
    append_start_denials(
        world, rules, actor, std::max(groom_count, bride_count), answer_due.has_value(), denials);
    if (preview != nullptr) {
        preview->reset();
    }
    const bool preview_requested =
        preview != nullptr && world.exists(parties.groom_house) && world.exists(parties.bride_house);
    if (answer_due && (denials.empty() || (preview_requested && preview_denied))) {
        const auto row = envoy_terms(world, rules, parties, dispensation, *answer_due);
        if (preview_requested) {
            *preview = row;
        }
        if (denials.empty() && !world.can_create_family_negotiation(row)) {
            denials.push_back(MarriageDenial::TableFull);
        }
    }
    sort_denials(denials);
    return denials;
}

}  // namespace

MarriageDenials can_send_envoy(const World& world,
                               const MarriageRules& rules,
                               DynastyId actor,
                               CharacterId groom,
                               CharacterId bride,
                               bool dispensation,
                               const FaithPolicy* faith,
                               std::optional<family::Negotiation>* preview,
                               std::span<const family::Negotiation> reserved) {
    auto denials = check_marriage(world,
                                  rules,
                                  groom,
                                  bride,
                                  {.as_betrothal = true, .dispensation = dispensation, .actor = actor},
                                  faith);
    return check_terms(
        world, rules, actor, groom, bride, dispensation, preview, reserved, std::move(denials), true);
}

AdultEnvoyQuery::AdultEnvoyQuery(const World& world,
                                 const MarriageRules& rules,
                                 CharacterId member,
                                 const FaithPolicy* faith,
                                 std::span<const family::Negotiation> reserved)
    : world_(world), rules_(rules), member_(member),
      sender_(world.is_alive(member) ? world.characters().dynasty[member.index()] : DynastyId{}),
      reserved_(reserved), eligibility_(world, rules, member, sender_, faith) {}

bool AdultEnvoyQuery::ready() const {
    return eligibility_.member_available() && can_start_marriage_envoy(world_, rules_, sender_).empty() &&
           world_.has_family_negotiation_capacity(reserved_.size()) &&
           can_pay_envoy(world_, rules_, sender_, false, reserved_);
}

bool AdultEnvoyQuery::may_consider(CharacterId other) const {
    if (!eligibility_.member_available() || !world_.is_alive(other)) {
        return false;
    }
    const auto& people = world_.characters();
    const auto house = people.dynasty[other.index()];
    return people.sex[member_.index()] != people.sex[other.index()] && world_.exists(house) &&
           house != sender_ &&
           (rules_.matchmaker.ai_may_propose_to_player || !game::is_player(world_, house)) &&
           !people.spouse[other.index()].valid() && eligibility_.candidate_available(other);
}

std::optional<family::Negotiation> AdultEnvoyQuery::offer(CharacterId other) const {
    if (!eligibility_.allows(other)) {
        return std::nullopt;
    }
    std::optional<family::Negotiation> terms;
    if (!check_terms(world_, rules_, sender_, member_, other, false, &terms, reserved_, {}, false).empty()) {
        return std::nullopt;
    }
    return terms;
}

MarriageDenials can_withdraw_envoy(const World& world, DynastyId actor, family::NegotiationId negotiation) {
    MarriageDenials denials;
    const auto* row = world.find_family_negotiation(negotiation);
    if (row == nullptr) {
        denials.push_back(MarriageDenial::NegotiationNotFound);
    } else if (actor.valid() && actor != row->initiator) {
        denials.push_back(MarriageDenial::NotInitiator);
    }
    if (actor.valid() && !family_acting_head(world, actor).valid()) {
        denials.push_back(MarriageDenial::NoActingHead);
    }
    if (!world.dynasty_mode() || !world.has_family_outcome_capacity()) {
        denials.push_back(MarriageDenial::TableFull);
    }
    sort_denials(denials);
    return denials;
}

family::NegotiationId send_marriage_envoy(World& world,
                                          const MarriageRules& rules,
                                          DynastyId actor,
                                          CharacterId groom,
                                          CharacterId bride,
                                          bool dispensation,
                                          const FaithPolicy* /*faith*/) {
    const auto answer_due = envoy_answer_date(world, rules);
    PAT_ASSERT(answer_due.has_value(), "validated marriage envoy must have a representable answer date");
    if (!answer_due) {
        return 0;
    }
    auto row =
        envoy_terms(world, rules, envoy_parties(world, actor, groom, bride), dispensation, *answer_due);
    const auto id = world.create_family_negotiation(row);
    PAT_ASSERT(id.has_value(), "validated marriage envoy must fit family storage");
    if (!id) {
        return 0;
    }
    if (world.economy().meta.present != 0) {
        row.id = *id;
        row.cost_kop = -world.post_money(economy::AccountRef::of(row.initiator),
                                         economy::LedgerCode::MarriageEnvoy,
                                         -envoy_cost(rules, dispensation));
        const bool updated = world.update_family_negotiation(*id, row);
        PAT_ASSERT(updated, "the stored marriage envoy retains its validated terms");
        (void)updated;
    }
    PAT_VERIFY(world.record_chronicle_note(row.initiator, row.groom, row.bride, 201));
    return *id;
}

void withdraw_marriage_envoy(World& world, const MarriageRules& rules, family::NegotiationId negotiation) {
    const auto* row = world.find_family_negotiation(negotiation);
    PAT_ASSERT(row != nullptr, "validated marriage withdrawal has a negotiation");
    if (row == nullptr) {
        return;
    }
    const auto outcome =
        family::negotiation_outcome(*row, world.today(), family::NegotiationResult::Withdrawn);
    const auto refund = economy::mul_permille(row->cost_kop, rules.negotiation.withdraw_refund_permille);
    const auto sequence = world.append_family_outcome(outcome);
    PAT_ASSERT(sequence.has_value(), "validated marriage withdrawal must fit the outcome ring");
    if (!sequence) {
        return;
    }
    if (world.economy().meta.present != 0) {
        (void)world.post_money(
            economy::AccountRef::of(outcome.initiator), economy::LedgerCode::MarriageEnvoy, refund);
    }
    const bool closed = world.close_family_negotiation(negotiation);
    PAT_ASSERT(closed, "the withdrawn marriage negotiation exists until closing");
    (void)closed;
}

}  // namespace pat::sim
