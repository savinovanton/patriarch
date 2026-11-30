#include "pat/sim/succession_disputes.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/succession_regency.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <span>
#include <utility>

namespace pat::sim {
namespace {

using Verdict = core::Result<void, CommandError>;

Verdict invalid(const char* message) {
    return Verdict::err({Rejection::InvalidState, message});
}

bool vacant(const World& world, DynastyId dynasty) {
    return world.dynasty_mode() && world.exists(dynasty) && !world.dynasties().head[dynasty.index()].valid();
}

bool eligible(const World& world,
              const SuccessionRules& rules,
              const family::Dispute& dispute,
              CharacterId candidate) {
    return succession_candidate_eligible(world, rules, dispute.dynasty, dispute.predecessor, candidate);
}

HeirReason reason_for(const SuccessionResult& result, CharacterId successor) {
    const auto found = std::ranges::find(result.order, successor, &SuccessionCandidate::character);
    return found == result.order.end() ? HeirReason::Kin : found->reason;
}

void appoint(World& world,
             const SuccessionRules& rules,
             DynastyId dynasty,
             CharacterId successor,
             HeirReason reason,
             CharacterId predecessor) {
    PAT_VERIFY(world.set_dynasty_head(dynasty, successor, static_cast<std::uint16_t>(reason), predecessor));
    if (world.characters().sex[successor.index()] == Sex::Female) {
        world.add_honor(dynasty, rules.female_head_honor, kStandingReasonFemaleHead);
    }
}

family::Dispute
snapshot(Date today, const SuccessionRules& rules, const cmd::OpenSuccessionDispute& command) {
    family::Dispute dispute;
    dispute.dynasty = command.dynasty;
    dispute.predecessor = command.predecessor;
    dispute.reason = command.reason;
    dispute.opened = today;
    dispute.resolve_by = today + rules.dispute_days;
    dispute.claimants_n = static_cast<std::uint8_t>(command.claimants.size());
    std::ranges::copy(command.claimants, dispute.claimants.begin());
    return dispute;
}

cmd::ResolveSuccessionDispute
draw_resolution(World& world, const SuccessionRules& rules, const family::Dispute& dispute) {
    std::array<family::DisputeClaimant, family::kMaxDisputeClaimants> living{};
    std::size_t count = 0;
    std::int64_t lowest = 1;
    for (std::size_t i = 0; i < dispute.claimants_n; ++i) {
        const auto& row = dispute.claimants[i];
        if (eligible(world, rules, dispute, row.character)) {
            living[count++] = row;
            lowest = std::min(lowest, static_cast<std::int64_t>(row.score));
        }
    }

    auto& rng = world.rng().stream("dynasty.dispute");
    const bool intervention = rng.bounded(1000) < rules.imperial_intervention_permille;
    const auto offset = 1 - lowest;
    std::array<std::uint64_t, family::kMaxDisputeClaimants> weights{};
    std::uint64_t sum = 0;
    for (std::size_t i = 0; i < count; ++i) {
        weights[i] = static_cast<std::uint64_t>(living[i].score + offset);
        sum += weights[i];
    }

    // An extreme signed score spread can exceed the bound of one PCG draw. Scale all
    // weights by the same divisor, reserving space to keep every survivor selectable.
    constexpr auto kBound = std::numeric_limits<std::uint32_t>::max() - family::kMaxDisputeClaimants;
    const auto divisor = sum > kBound ? (sum + kBound - 1) / kBound : 1;
    std::uint32_t total = 0;
    for (std::size_t i = 0; i < count; ++i) {
        weights[i] = std::max<std::uint64_t>(weights[i] / divisor, 1);
        total += static_cast<std::uint32_t>(weights[i]);
    }
    auto roll = rng.bounded(std::max(total, std::uint32_t{1}));
    CharacterId winner;
    for (std::size_t i = 0; i < count; ++i) {
        const auto weight = static_cast<std::uint32_t>(weights[i]);
        if (roll < weight) {
            winner = living[i].character;
            break;
        }
        roll -= weight;
    }
    return {dispute.dynasty, winner, static_cast<std::uint8_t>(intervention)};
}

class SuccessionDisputeSystem final : public System {
public:
    SuccessionDisputeSystem(std::shared_ptr<const SuccessionRules> rules,
                            std::shared_ptr<const SuccessionPolicy> policy)
        : rules_(std::move(rules)), policy_(std::move(policy)) {}

    std::string_view name() const override { return "succession.dispute"; }
    Cadence cadence() const override { return Cadence::Monthly; }

    void run(World& world, TickContext& context) override {
        if (!world.dynasty_mode()) {
            return;
        }
        for (const auto& dispute : world.family().disputes) {
            context.emit({{},
                          cmd::AdjustUnity{dispute.dynasty,
                                           -core::Fixed32::from_int(rules_->dispute_monthly_unity),
                                           kStandingReasonDisputeMonthly}});
            if (dispute.resolve_by <= world.today()) {
                context.emit({{}, draw_resolution(world, *rules_, dispute)});
            }
        }
        for (std::size_t i = 0; i < world.dynasties().size(); ++i) {
            const DynastyId dynasty(static_cast<std::uint32_t>(i));
            if (!vacant(world, dynasty) || world.family_dispute(dynasty) != nullptr ||
                world.family_regency(dynasty) != nullptr || world.dynasty_extinct(dynasty)) {
                continue;
            }
            if (auto command = succession_step(world, dynasty, policy_->resolve(world, dynasty, {}))) {
                context.emit(std::move(*command));
            }
        }
    }

private:
    std::shared_ptr<const SuccessionRules> rules_;
    std::shared_ptr<const SuccessionPolicy> policy_;
};

}  // namespace

std::optional<Command>
succession_step(const World& world, DynastyId dynasty, const SuccessionResult& result) {
    if (result.kind == SuccessionKind::Successor && result.winner.valid()) {
        return Command{{}, cmd::Succeed{dynasty, result.winner, reason_for(result, result.winner)}};
    }
    if (result.kind != SuccessionKind::Dispute || !result.dispute || result.dispute->claimants.empty()) {
        return std::nullopt;
    }

    const auto& claimants = result.dispute->claimants;
    if (claimants.size() == 1 || !world.is_archived(result.predecessor)) {
        // A sole claimant succeeds directly. A previously unheaded house has no archived
        // predecessor to attach a dispute to, so the policy's first claimant takes office.
        const auto successor = claimants.front().character;
        return Command{{}, cmd::Succeed{dynasty, successor, reason_for(result, successor)}};
    }
    cmd::OpenSuccessionDispute command{dynasty, result.predecessor, result.dispute->reason, {}};
    command.claimants.reserve(claimants.size());
    for (const auto& claimant : claimants) {
        command.claimants.push_back({claimant.character, claimant.score});
    }
    return Command{{}, std::move(command)};
}

Verdict
validate_succession_step(const World& world, const SuccessionRules& rules, const cmd::Succeed& command) {
    if (!vacant(world, command.dynasty) || world.family_dispute(command.dynasty) != nullptr ||
        world.family_regency(command.dynasty) != nullptr) {
        return invalid("succession needs a vacancy without a dispute or regency");
    }
    if (!is_heir_reason(command.reason) ||
        !succession_candidate_eligible(world, rules, command.dynasty, {}, command.successor)) {
        return invalid("successor is not eligible");
    }
    return Verdict::ok();
}

Verdict validate_succession_step(const World& world,
                                 const SuccessionRules& rules,
                                 const cmd::OpenSuccessionDispute& command) {
    if (command.claimants.size() > family::kMaxDisputeClaimants || rules.dispute_days < 0 ||
        static_cast<std::int64_t>(world.today().days()) + rules.dispute_days > kSaneDateLimit ||
        !world.can_open_family_dispute(snapshot(world.today(), rules, command))) {
        return invalid("invalid dispute snapshot");
    }
    for (const auto& row : command.claimants) {
        if (!succession_candidate_eligible(
                world, rules, command.dynasty, command.predecessor, row.character)) {
            return invalid("dispute claimant is not eligible");
        }
    }
    return Verdict::ok();
}

Verdict validate_succession_step(const World& world,
                                 const SuccessionRules& rules,
                                 const cmd::ResolveSuccessionDispute& command) {
    const auto* dispute = world.family_dispute(command.dynasty);
    if (!vacant(world, command.dynasty) || dispute == nullptr || dispute->resolve_by > world.today() ||
        command.intervention > 1) {
        return invalid("dispute is not ready for resolution");
    }
    const auto claimants = std::span(dispute->claimants).first(dispute->claimants_n);
    const bool valid_choice = std::ranges::any_of(claimants, [&](const auto& row) {
        return (!command.winner.valid() || command.winner == row.character) &&
               eligible(world, rules, *dispute, row.character);
    });
    if (valid_choice != command.winner.valid()) {
        return invalid("winner is not a living saved claimant");
    }
    return Verdict::ok();
}

void apply_succession_step(World& world, const SuccessionRules& rules, const cmd::Succeed& command) {
    appoint(world,
            rules,
            command.dynasty,
            command.successor,
            command.reason,
            succession_predecessor(world, command.dynasty));
}

void apply_succession_step(World& world,
                           const SuccessionRules& rules,
                           const cmd::OpenSuccessionDispute& command) {
    PAT_VERIFY(world.set_family_dispute(snapshot(world.today(), rules, command)));
    PAT_VERIFY(world.record_chronicle_note(command.dynasty, command.predecessor, {}, 220));
}

void apply_succession_step(World& world,
                           const SuccessionRules& rules,
                           const cmd::ResolveSuccessionDispute& command) {
    const auto dispute = *world.family_dispute(command.dynasty);
    if (const auto* row = world.family_regency(command.dynasty)) {
        end_regency(world, *row);
    }
    PAT_VERIFY(world.clear_family_dispute(command.dynasty));
    if (command.winner.valid()) {
        const auto result = resolve_successor(world, rules, command.dynasty, dispute.predecessor);
        appoint(world,
                rules,
                command.dynasty,
                command.winner,
                reason_for(result, command.winner),
                dispute.predecessor);
        for (std::size_t i = 0; i < dispute.claimants_n; ++i) {
            const auto loser = dispute.claimants[i].character;
            if (loser == command.winner || !eligible(world, rules, dispute, loser)) {
                continue;
            }
            PAT_VERIFY(world.add_opinion(loser,
                                         command.winner,
                                         -core::Fixed32::from_int(rules.dispute_loser_opinion),
                                         kOpinionReasonDisputeLoser));
            world.set_character_loyalty_head(loser,
                                             world.characters().loyalty_head[loser.index()] -
                                                 core::Fixed32::from_int(rules.dispute_loser_loyalty));
        }
    }
    world.add_unity(command.dynasty,
                    -core::Fixed32::from_int(rules.dispute_resolution_unity),
                    kStandingReasonDisputeResolved);
    PAT_VERIFY(world.record_chronicle_note(command.dynasty, dispute.predecessor, command.winner, 221));
}

void install_succession_systems(Simulation& simulation, std::shared_ptr<const SuccessionRules> rules) {
    if (!rules) {
        rules = std::make_shared<const SuccessionRules>(SuccessionRules::defaults());
    }
    auto policy = std::make_shared<const LawSuccessionPolicy>(*rules);
    simulation.set_succession_content(rules, policy);
    simulation.add_system(make_regency_system(rules, simulation.trait_catalog()));
    simulation.add_system(std::make_unique<SuccessionDisputeSystem>(std::move(rules), std::move(policy)));
}

}  // namespace pat::sim
