#include "pat/core/assert.hpp"
#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis/throne.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace pat::sim::crisis {
namespace {

using Verdict = core::Result<void, CommandError>;

enum class ClaimDenial : std::uint16_t {
    CrisisOff = 1,
    UnknownClaim = 3,
    CandidateIneligible = 12,
    CandidateIsTarget = 13,
    NoBasis = 27,
    ClaimExists = 28,
    ClaimTableFull = 29,
    ClaimTooEarly = 30,
    AlreadySupporting = 31,
    NoSuchSupport = 32,
    NotSystem = 33,
};

constexpr std::uint8_t kVoluntary = 1;
constexpr std::uint8_t kDied = 2;
constexpr std::uint8_t kThroneTaken = 4;
constexpr std::int32_t kNoteClaimPressed = 4501;
constexpr std::int32_t kNoteClaimWithdrawn = 4502;
constexpr std::int32_t kNoteClaimSupported = 4503;

Verdict reject(Rejection reason, const char* detail, ClaimDenial code = {}) {
    return Verdict::err({reason, detail, static_cast<std::uint16_t>(code)});
}

bool claims_enabled(const World& world, const CommandContent& content) {
    return world.crisis().realm.enabled && content.crisis != nullptr;
}

bool open_claim(const World& world) {
    const auto& realm = world.crisis().realm;
    return realm.illness == Illness::Healthy && world.is_alive(realm.emperor);
}

void add_open_claim_suspicion(World& world, DynastyId house, const CrisisBalance& balance) {
    if (!open_claim(world) || balance.suspicion_open_claim == 0) {
        return;
    }
    const auto* previous = world.crisis_suspicion_row(house);
    Suspicion row = previous == nullptr ? Suspicion{house, 0, 0, world.today()} : *previous;
    row.value_x100 = std::min(kMaxPointsX100, row.value_x100 + balance.suspicion_open_claim * 100);
    const auto old_band = row.band;
    const std::array thresholds{
        balance.suspicion_band_low, balance.suspicion_band_mid, balance.suspicion_band_high};
    while (row.band < thresholds.size() &&
           row.value_x100 >=
               std::min(kMaxPointsX100, (thresholds[row.band] + balance.suspicion_band_hysteresis) * 100)) {
        ++row.band;
    }
    if (row.band != old_band) {
        row.since = world.today();
    }
    PAT_VERIFY(world.set_crisis_suspicion(row));
}

void record_claim_note(World& world, DynastyId house, CharacterId claimant, std::int32_t note) {
    PAT_VERIFY(world.record_chronicle_note(house, claimant, world.crisis().realm.emperor, note));
}

}  // namespace

bool claim_slot_available(const World& world,
                          DynastyId house,
                          const CrisisRules& rules,
                          std::size_t pending) {
    return world.crisis().claims.size() + pending < kMaxClaims &&
           world.crisis_claims_of(house).size() + pending <
               static_cast<std::size_t>(rules.claims.basis_max_per_house);
}

core::Result<void, CommandError> validate_claim(const World& world,
                                                DynastyId actor,
                                                const cmd::PressClaim& command,
                                                const CommandContent& content) {
    if (!claims_enabled(world, content)) {
        return reject(Rejection::InvalidArgument, "the throne crisis is disabled", ClaimDenial::CrisisOff);
    }
    const auto& realm = world.crisis().realm;
    const bool system = !actor.valid();
    if (command.basis < ClaimBasis::Blood || command.basis > ClaimBasis::Force ||
        (command.flags & ~kClaimFlagMask) != 0) {
        return reject(Rejection::InvalidArgument, "invalid claim basis or flags");
    }
    if ((!system && (command.flags != 0 || command.basis == ClaimBasis::Appointed)) ||
        (system && (realm.emperor.valid() || command.flags != kClaimBySystem ||
                    (command.basis != ClaimBasis::Blood && command.basis != ClaimBasis::Appointed)))) {
        return reject(Rejection::NotAuthorized,
                      "only the system may press an automatic interregnum claim",
                      ClaimDenial::NotSystem);
    }
    if (!eligible_claimant(world, command.claimant)) {
        return reject(
            Rejection::InvalidArgument, "the claimant is ineligible", ClaimDenial::CandidateIneligible);
    }
    if (command.claimant == realm.emperor) {
        return reject(Rejection::InvalidArgument,
                      "the emperor already holds the throne",
                      ClaimDenial::CandidateIsTarget);
    }
    const auto house = world.characters().dynasty[command.claimant.index()];
    if (!system && actor != house) {
        return reject(Rejection::NotAuthorized, "the claimant belongs to another dynasty");
    }
    if (world.find_crisis_claim(command.claimant) != nullptr) {
        return reject(Rejection::InvalidState, "the claim already exists", ClaimDenial::ClaimExists);
    }
    if (!claim_slot_available(world, house, *content.crisis)) {
        return reject(
            Rejection::InvalidState, "the claim limit has been reached", ClaimDenial::ClaimTableFull);
    }
    if (realm.emperor.valid() && realm.illness == Illness::Healthy && realm.phase == 0) {
        return reject(
            Rejection::InvalidState, "there is no occasion to press a claim", ClaimDenial::ClaimTooEarly);
    }
    const auto strength = claim_strength(world, command.claimant, throne_predecessor(world), content);
    if (system) {
        const auto auto_basis = automatic_basis(world, command.claimant);
        if (strength.rank == 0 ||
            strength.rank > static_cast<std::uint32_t>(content.crisis->balance.emperor_auto_claimants) ||
            command.basis != auto_basis) {
            return reject(Rejection::InvalidState,
                          "the claimant is outside the automatic succession claims",
                          ClaimDenial::NoBasis);
        }
    } else {
        const bool has_basis = (command.basis == ClaimBasis::Blood && strength.blood) ||
                               (command.basis == ClaimBasis::Marriage && strength.marriage) ||
                               (command.basis == ClaimBasis::Force && strength.force);
        if (!has_basis) {
            return reject(
                Rejection::InvalidState, "the claimant lacks the requested basis", ClaimDenial::NoBasis);
        }
    }
    if (open_claim(world) && content.crisis->balance.suspicion_open_claim != 0 &&
        world.crisis_suspicion_row(house) == nullptr &&
        world.crisis().suspicion.size() >= kMaxSuspicionRows) {
        return reject(Rejection::InvalidState, "the suspicion table is full");
    }
    return Verdict::ok();
}

core::Result<void, CommandError> validate_claim(const World& world,
                                                DynastyId actor,
                                                const cmd::WithdrawClaim& command,
                                                const CommandContent& content) {
    if (!claims_enabled(world, content)) {
        return reject(Rejection::InvalidArgument, "the throne crisis is disabled", ClaimDenial::CrisisOff);
    }
    if (command.reason < kVoluntary || command.reason > kThroneTaken) {
        return reject(Rejection::InvalidArgument, "invalid claim withdrawal reason");
    }
    const bool voluntary = command.reason == kVoluntary;
    if (actor.valid() != voluntary) {
        return reject(
            Rejection::NotAuthorized, "the issuer cannot use this withdrawal reason", ClaimDenial::NotSystem);
    }
    const auto* claim = world.find_crisis_claim(command.claimant);
    if (claim == nullptr) {
        return reject(Rejection::UnknownEntity, "unknown claim", ClaimDenial::UnknownClaim);
    }
    if (actor.valid() && actor != claim->house) {
        return reject(Rejection::NotAuthorized, "the claim belongs to another dynasty");
    }
    if (command.reason == kDied && world.is_alive(command.claimant)) {
        return reject(Rejection::InvalidState, "the claimant is still alive");
    }
    return Verdict::ok();
}

core::Result<void, CommandError> validate_claim(const World& world,
                                                DynastyId actor,
                                                const cmd::SupportClaim& command,
                                                const CommandContent& content) {
    if (!claims_enabled(world, content)) {
        return reject(Rejection::InvalidArgument, "the throne crisis is disabled", ClaimDenial::CrisisOff);
    }
    if (!actor.valid()) {
        return reject(Rejection::NotAuthorized, "a supporting dynasty must issue the command");
    }
    if (!world.exists(actor)) {
        return reject(Rejection::UnknownEntity, "unknown supporting dynasty");
    }
    if (command.support > 1) {
        return reject(Rejection::InvalidArgument, "invalid claim support flag");
    }

    const auto* previous = world.find_crisis_claim_support(actor);
    if (command.support == 0) {
        if (previous == nullptr || previous->claimant != command.claimant) {
            return reject(Rejection::InvalidState,
                          "the dynasty does not support this claimant",
                          ClaimDenial::NoSuchSupport);
        }
        return Verdict::ok();
    }
    if (!eligible_claimant(world, command.claimant)) {
        return reject(
            Rejection::InvalidArgument, "the claimant is ineligible", ClaimDenial::CandidateIneligible);
    }
    if (command.claimant == world.crisis().realm.emperor) {
        return reject(Rejection::InvalidArgument,
                      "the emperor already holds the throne",
                      ClaimDenial::CandidateIsTarget);
    }
    if (world.dynasty_extinct(actor)) {
        return reject(Rejection::InvalidState, "the supporting dynasty is extinct");
    }
    if (previous != nullptr && previous->claimant == command.claimant) {
        return reject(Rejection::InvalidState,
                      "the dynasty already supports this claimant",
                      ClaimDenial::AlreadySupporting);
    }
    if (previous == nullptr && world.crisis().support.size() >= kMaxClaimSupport) {
        return reject(Rejection::InvalidState, "the support table is full");
    }
    return Verdict::ok();
}

void apply_claim(World& world, DynastyId, const cmd::PressClaim& command, const CommandContent& content) {
    const auto house = world.characters().dynasty[command.claimant.index()];
    PAT_VERIFY(
        world.set_crisis_claim({command.claimant, house, command.basis, world.today(), command.flags}));
    add_open_claim_suspicion(world, house, content.crisis->balance);
    record_claim_note(world, house, command.claimant, kNoteClaimPressed);
}

void apply_claim(World& world, DynastyId, const cmd::WithdrawClaim& command, const CommandContent&) {
    const auto house = world.find_crisis_claim(command.claimant)->house;
    PAT_VERIFY(world.remove_crisis_claim(command.claimant));
    // A death leaves obsolete support in place until the supporting house acts again (section 6.3).
    if (command.reason != kDied) {
        const auto& supporters = world.crisis().support;
        for (std::size_t i = supporters.size(); i > 0; --i) {
            if (supporters[i - 1].claimant == command.claimant) {
                PAT_VERIFY(world.remove_crisis_claim_support(supporters[i - 1].house));
            }
        }
    }
    record_claim_note(world, house, command.claimant, kNoteClaimWithdrawn);
}

void apply_claim(World& world, DynastyId actor, const cmd::SupportClaim& command, const CommandContent&) {
    if (command.support == 0) {
        PAT_VERIFY(world.remove_crisis_claim_support(actor));
    } else {
        PAT_VERIFY(world.set_crisis_claim_support({actor, command.claimant, world.today()}, true));
        record_claim_note(world, actor, command.claimant, kNoteClaimSupported);
    }
}

}  // namespace pat::sim::crisis
