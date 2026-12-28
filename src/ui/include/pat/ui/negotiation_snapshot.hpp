#pragma once

#include "pat/ui/explanation.hpp"
#include "pat/ui/family_id.hpp"
#include "pat/ui/marriage_snapshot.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pat::ui {

struct NegotiationHouse {
    std::string id;
    std::string name;
};

struct NegotiationPerson {
    FamilyId id;
    std::string name;
};

struct NegotiationReplyOptions {
    std::string accept_disabled_reason;
    std::string refuse_disabled_reason;
};

struct PendingNegotiationView {
    std::uint32_t negotiation = 0;
    NegotiationPerson groom;
    NegotiationPerson bride;
    NegotiationHouse groom_house;
    NegotiationHouse bride_house;
    NegotiationHouse initiator;
    NegotiationHouse responder;
    std::string state;
    std::string sent;
    std::string answer_due;
    std::int64_t days_left = 0;
    std::int64_t cost_kop = 0;
    std::string cost;
    std::optional<NegotiationReplyOptions> reply;  ///< Present for the player house receiving the offer.
};

struct NegotiationScoreTerm {
    std::uint16_t code = 0;
    std::string label;
    std::int32_t points = 0;
};

enum class NegotiationResult : std::uint8_t { Accepted, Refused, Withdrawn, Void };

struct NegotiationOutcomeView {
    std::uint32_t sequence = 0;
    std::uint32_t negotiation = 0;
    NegotiationPerson groom;
    NegotiationPerson bride;
    NegotiationHouse initiator;
    NegotiationHouse responder;
    std::string sent;
    std::string answered;
    NegotiationResult result = NegotiationResult::Accepted;
    std::string label;
    std::uint16_t reason_code = 0;
    std::string reason;
    std::optional<std::int32_t> score;
    std::optional<std::int32_t> threshold;
    std::vector<NegotiationScoreTerm> terms;
    /// Public summary of an actual NPC reply to this player's proposal; never a prediction.
    std::optional<Explanation> answer_explanation;
};

struct NegotiationStateView {
    std::vector<PendingNegotiationView> pending;
    std::vector<NegotiationOutcomeView> last_outcomes;  ///< Newest first.
    bool can_start_new = false;
    std::vector<MarriageReason> denials;
};

}  // namespace pat::ui
