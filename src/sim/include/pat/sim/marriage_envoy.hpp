#pragma once

#include "pat/sim/family/tables.hpp"
#include "pat/sim/marriage_check.hpp"

#include <optional>
#include <span>

namespace pat::sim {

/// The living regent (or Imperial ward), dispute caretaker, or formal head, in that order.
/// The dynasty remains the command actor even when its regent belongs to another house.
[[nodiscard]] CharacterId family_acting_head(const World& world, DynastyId house);

/// House-wide checks before a pair has been chosen, for a dynasty acting in its own name.
[[nodiscard]] MarriageDenials
can_start_marriage_envoy(const World& world, const MarriageRules& rules, DynastyId actor);

/// Pure, complete, sorted eligibility and negotiation checks.
/// Rules must pass validate(), including the mandatory M1 structural restrictions.
/// Participants are checked for betrothal age; their sexes determine the stored groom and bride.
/// An invalid actor is the system: the groom's house initiates and pays, while both participants'
/// disownment is checked. Without economy the cost is zero and funds are never a refusal.
/// When requested, preview receives the unposted terms, including any widow's dowry, even if sending
/// is denied. It is empty if the houses are unknown or the dates are unrepresentable.
/// During a single planning pass, reserved holds earlier offers not yet applied to World.
[[nodiscard]] MarriageDenials can_send_envoy(const World& world,
                                             const MarriageRules& rules,
                                             DynastyId actor,
                                             CharacterId groom,
                                             CharacterId bride,
                                             bool dispensation,
                                             const FaithPolicy* faith = nullptr,
                                             std::optional<family::Negotiation>* preview = nullptr,
                                             std::span<const family::Negotiation> reserved = {});

/// The planner considers only adults, without dispensation. Validation, inbox limits and quoted
/// terms are shared with can_send_envoy. Caller holds the world and reservations fixed during a query.
class AdultEnvoyQuery {
public:
    AdultEnvoyQuery(const World& world,
                    const MarriageRules& rules,
                    CharacterId member,
                    const FaithPolicy* faith,
                    std::span<const family::Negotiation> reserved);
    [[nodiscard]] bool ready() const;
    [[nodiscard]] bool may_consider(CharacterId other) const;
    [[nodiscard]] std::optional<family::Negotiation> offer(CharacterId other) const;

private:
    const World& world_;
    const MarriageRules& rules_;
    CharacterId member_;
    DynastyId sender_;
    std::span<const family::Negotiation> reserved_;
    AdultMarriageEligibility eligibility_;
};

/// Only the initiator may withdraw a pending negotiation; the system may withdraw any one.
/// Being due for an answer does not close a negotiation: the first applied command wins.
[[nodiscard]] MarriageDenials
can_withdraw_envoy(const World& world, DynastyId actor, family::NegotiationId negotiation);

/// Apply bookkeeping after successful validation against the same World. No repeated eligibility
/// query, random draw or response: snapshots the terms and posts the cost exactly once.
[[nodiscard]] family::NegotiationId send_marriage_envoy(World& world,
                                                        const MarriageRules& rules,
                                                        DynastyId actor,
                                                        CharacterId groom,
                                                        CharacterId bride,
                                                        bool dispensation,
                                                        const FaithPolicy* faith = nullptr);

/// Apply a validated withdrawal: retain a neutral Withdrawn outcome and post the configured refund.
void withdraw_marriage_envoy(World& world, const MarriageRules& rules, family::NegotiationId negotiation);

}  // namespace pat::sim
