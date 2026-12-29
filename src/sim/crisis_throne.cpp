#include "pat/core/assert.hpp"
#include "pat/sim/crisis/denunciation.hpp"
#include "pat/sim/crisis/phase.hpp"
#include "pat/sim/crisis/plot.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/succession.hpp"

#include <algorithm>
#include <limits>
#include <tuple>

#include "throne_vacancy.hpp"

namespace pat::sim::crisis {
namespace {

constexpr std::uint8_t kLaw = 1;
constexpr std::uint8_t kInterregnum = 2;
constexpr std::int32_t kWinnerFavorX100 = 1'000;  // E12-T08, owner decision #1029.

bool adult(const World& world, CharacterId id, const CommandContent& content) {
    return age_years(world.characters().birth_date[id.index()], world.today()) >=
           succession_or_default(content.succession).adult_age;
}

cmd::TransferThrone after_death(const World& world, const CommandContent& content) {
    const auto& realm = world.crisis().realm;
    const auto& balance = content.crisis->balance;
    const auto vacancy = [&](InterregnumReason reason) {
        return cmd::TransferThrone{
            {}, kVacancy, static_cast<std::uint16_t>(balance.emperor_interregnum_days), reason};
    };
    const auto heirs = resolve_successor(
        world, succession_or_default(content.succession), realm.throne_house, realm.emperor);
    if (heirs.kind == SuccessionKind::Dispute || world.family_dispute(realm.throne_house))
        return vacancy(InterregnumReason::HouseDispute);
    if (!eligible_claimant(world, heirs.winner))
        return vacancy(InterregnumReason::NoHeir);
    if (realm.stability_x100 < balance.emperor_calm_min_stability * 100)
        return vacancy(InterregnumReason::LowStability);
    if (rival_count(world, heirs.winner, content, -balance.emperor_challenge_margin) > 0)
        return vacancy(InterregnumReason::Contested);
    return {heirs.winner, kLaw};
}

CharacterId fallback_claimant(const World& world, const CommandContent& content) {
    const auto& houses = world.dynasties();
    CharacterId best;
    std::int32_t honor = 0;
    for (std::size_t i = 0; i < houses.size(); ++i) {
        const auto head = houses.head[i];
        if (!eligible_claimant(world, head) || !adult(world, head, content))
            continue;
        if (!best.valid() || houses.honor[i] > honor || (houses.honor[i] == honor && head < best)) {
            honor = houses.honor[i];
            best = head;
        }
    }
    return best;
}

CharacterId winner(const World& world, const CommandContent& content) {
    const auto best = leading_claimant(world, content);
    return best.valid() ? best : fallback_claimant(world, content);
}

class ClaimsSystem final : public System {
public:
    std::string_view name() const override { return "crisis.claims"; }
    Cadence cadence() const override { return Cadence::Daily; }
    void run(World& world, TickContext& tick) override {
        const auto& state = world.crisis();
        const auto& realm = state.realm;
        if (!realm.enabled || (realm.emperor.valid() && !world.is_alive(realm.emperor)))
            return;  // Holders has already queued the handoff.
        const auto& content = *tick.content;
        for (const auto& claim : state.claims) {
            tick.budget.spend(1);
            if (!world.is_alive(claim.claimant))
                tick.emit({{}, cmd::WithdrawClaim{claim.claimant, 2}});
        }
        if (realm.emperor.valid())
            return;

        // A system's commands apply tomorrow. The new sovereign enters office on the due date.
        if (tick.date + 1 >= realm.interregnum_until) {
            const auto next = winner(world, content);
            if (next.valid())
                tick.emit({{}, cmd::TransferThrone{next, kInterregnum}});
            return;
        }
        const auto& rules = *content.crisis;
        const auto order = resolve_successor(
            world, succession_or_default(content.succession), realm.throne_house, throne_predecessor(world));
        const auto count =
            std::min(order.order.size(), static_cast<std::size_t>(rules.balance.emperor_auto_claimants));
        std::size_t pending = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (!claim_slot_available(world, realm.throne_house, rules, pending))
                break;
            const auto id = order.order[i].character;
            if (world.find_crisis_claim(id) || !eligible_claimant(world, id))
                continue;
            tick.emit({{}, cmd::PressClaim{id, automatic_basis(world, id), kClaimBySystem}});
            ++pending;
        }
    }
};

}  // namespace

bool active_claim(const World& world, const Claim& claim) {
    return eligible_claimant(world, claim.claimant) &&
           world.characters().dynasty[claim.claimant.index()] == claim.house;
}

CharacterId leading_claimant(const World& world, const CommandContent& content, DynastyId viewer) {
    const auto predecessor = throne_predecessor(world);
    CharacterId best;
    std::tuple<std::int32_t, std::uint32_t, CharacterId> key{};
    for (const auto& claim : world.crisis().claims) {
        if (!active_claim(world, claim))
            continue;
        const auto value =
            claim_strength(world, claim.claimant, predecessor, content, nullptr, nullptr, viewer);
        const auto rank = value.rank == 0 ? (std::numeric_limits<std::uint32_t>::max)() : value.rank;
        const auto candidate = std::tuple{-value.strength_x100, rank, claim.claimant};
        if (!best.valid() || candidate < key) {
            key = candidate;
            best = claim.claimant;
        }
    }
    return best;
}

CharacterId throne_predecessor(const World& world) {
    const auto& realm = world.crisis().realm;
    if (!realm.enabled || realm.emperor.valid())
        return realm.emperor;
    if (const auto* note = vacancy_note(world))
        return note->a;
    return succession_predecessor(world, realm.throne_house);
}

std::int32_t
rival_count(const World& world, CharacterId heir, const CommandContent& content, std::int32_t margin) {
    if (world.crisis().claims.empty() || !eligible_claimant(world, heir))
        return 0;
    const auto predecessor = throne_predecessor(world);
    const auto minimum = claim_strength(world, heir, predecessor, content).strength_x100 + margin * 100;
    std::int32_t count = 0;
    for (const auto& claim : world.crisis().claims) {
        if (claim.claimant == heir || !active_claim(world, claim))
            continue;
        if (claim_strength(world, claim.claimant, predecessor, content).strength_x100 >= minimum)
            ++count;
    }
    return count;
}

ClaimBasis automatic_basis(const World& world, CharacterId claimant) {
    const auto* row = world.family_succession(world.crisis().realm.throne_house);
    return row && row->designated_heir == claimant ? ClaimBasis::Appointed : ClaimBasis::Blood;
}

core::Result<void, CommandError> validate_transfer(const World& world,
                                                   DynastyId actor,
                                                   const cmd::TransferThrone& command,
                                                   const CommandContent& content,
                                                   cmd::TransferThrone* settled) {
    using Result = core::Result<void, CommandError>;
    if (actor.valid())
        return Result::err({Rejection::NotAuthorized, "throne transfer is internal only"});
    const auto& realm = world.crisis().realm;
    if (!realm.enabled || !content.crisis)
        return Result::err({Rejection::InvalidState, "no pending succession", 34});
    if (command.reason == kAnchorTransfer) {
        if (!world.event_state().meta.anchors_enabled || command.interregnum_days != 0 ||
            command.interregnum_reason != InterregnumReason::None || command.to == realm.emperor ||
            !eligible_claimant(world, command.to))
            return Result::err({Rejection::InvalidArgument, "invalid historical succession"});
        if (settled)
            *settled = command;
        return Result::ok();
    }
    if (command.reason == kCoupTransfer) {
        const auto& log = world.crisis().coup_log;
        if (actor.valid() || command.interregnum_days != 0 ||
            command.interregnum_reason != InterregnumReason::None || log.empty() ||
            log.back().date != world.today() || log.back().outcome != CoupOutcome::Success ||
            log.back().candidate != command.to || log.back().target != realm.emperor ||
            command.to == realm.emperor || !eligible_claimant(world, command.to))
            return Result::err({Rejection::InvalidArgument, "no matching successful coup"});
        if (settled)
            *settled = command;
        return Result::ok();
    }
    if (world.is_alive(realm.emperor))
        return Result::err({Rejection::InvalidState, "no pending succession", 34});
    // Only the system queue may settle a proposal again. Another command in this boundary
    // can kill an heir, change the legal order, or invalidate the leading claim.
    const bool accession = world.exists(command.to) && command.interregnum_days == 0 &&
                           command.interregnum_reason == InterregnumReason::None;
    cmd::TransferThrone actual;
    if (realm.emperor.valid()) {
        const auto reason = static_cast<std::uint8_t>(command.interregnum_reason);
        const bool vacancy = command.reason == kVacancy && !command.to.valid() &&
                             command.interregnum_days == content.crisis->balance.emperor_interregnum_days &&
                             reason > 0 && reason <= kLastInterregnumReason;
        if (!vacancy && !(command.reason == kLaw && accession))
            return Result::err({Rejection::InvalidArgument, "invalid succession"});
        actual = after_death(world, content);
        if (actual.reason == kVacancy && !is_sane_date(world.today() + actual.interregnum_days))
            return Result::err({Rejection::InvalidArgument, "invalid interregnum duration"});
    } else {
        if (command.reason != kInterregnum || !accession || world.today() < realm.interregnum_until)
            return Result::err({Rejection::InvalidState, "interregnum is not due"});
        actual = {winner(world, content), kInterregnum};
        if (!actual.to.valid())
            return Result::err({Rejection::InvalidState, "no eligible claimant"});
    }
    if (settled)
        *settled = actual;
    else if (command != actual)
        return Result::err({Rejection::InvalidArgument, "succession proposal has changed"});
    return Result::ok();
}

std::vector<Command>
throne_followups(const World& world, const cmd::TransferThrone& command, const CommandContent& content) {
    std::vector<Command> effects;
    if (command.reason != kInterregnum)
        return effects;
    for (const auto& support : world.crisis().support) {
        const auto* claim = world.find_crisis_claim(support.claimant);
        if (!claim || !active_claim(world, *claim) || world.dynasty_extinct(support.house))
            continue;
        const auto head = world.dynasties().head[support.house.index()];
        if (support.claimant == command.to) {
            if (content.court)
                effects.push_back({{}, cmd::AdjustFavor{support.house, kWinnerFavorX100, 0, 401}});
        } else if (head != command.to && world.is_alive(head)) {
            effects.push_back(
                {{},
                 cmd::AdjustOpinion{
                     head,
                     command.to,
                     core::Fixed32::from_int(content.crisis->balance.emperor_interregnum_loser_opinion),
                     401}});
        }
    }
    return effects;
}

void apply_transfer(World& world, const cmd::TransferThrone& command, const CommandContent& content) {
    auto realm = world.crisis().realm;
    const auto predecessor = throne_predecessor(world);
    const auto& balance = content.crisis->balance;
    const auto& state = world.crisis();
    const auto old = realm.emperor;
    realm.emperor = command.to;
    realm.illness = Illness::Healthy;
    realm.illness_since = kNoDate;
    realm.flags &= static_cast<std::uint8_t>(~kRealmSovereignAway);
    if (!command.to.valid()) {
        realm.reign_start = kNoDate;
        realm.interregnum_since = world.today();
        realm.interregnum_until = world.today() + command.interregnum_days;
        realm.interregnum_reason = command.interregnum_reason;
    } else {
        realm.throne_house = world.characters().dynasty[command.to.index()];
        realm.reign_start = world.today();
        realm.interregnum_since = realm.interregnum_until = kNoDate;
        realm.interregnum_reason = InterregnumReason::None;
        realm.authority_x100 = (adult(world, command.to, content) ? balance.emperor_authority_base
                                                                  : balance.emperor_authority_minor) *
                               100;
        if (command.reason == kInterregnum)
            realm.target_x100[kLegacySlot] = std::max(
                -kMaxPointsX100, realm.target_x100[kLegacySlot] + balance.emperor_interregnum_legacy_x100);
        if (command.reason == kCoupTransfer) {
            realm.authority_x100 = balance.consequences_ok_authority * 100;
            realm.target_x100[kLegacySlot] =
                std::clamp(realm.target_x100[kLegacySlot] + balance.consequences_ok_legacy_x100,
                           -kMaxPointsX100,
                           kMaxPointsX100);
            realm.protect_until = kNoDate;
        }
    }
    const auto phase =
        command.to.valid() ? static_cast<std::uint8_t>(balance.phases_after_throne) : kCoupWindowPhase;
    const auto previous_phase = realm.phase;
    set_phase(realm, phase, world.today());
    PAT_VERIFY(world.set_crisis_realm(realm));
    record_phase_change(world, previous_phase);
    PAT_VERIFY(world.record_chronicle_note(
        realm.throne_house, predecessor, command.to, throne_note(command.reason)));

    // Remove from the back: the underlying rows are sorted vectors.
    for (std::size_t i = state.plots.size(); i > 0; --i) {
        const auto& plot = state.plots[i - 1];
        if (plot.target == old) {
            PAT_VERIFY(world.record_chronicle_note(
                plot.organizer, plot.organizer_char, plot.candidate, kNotePlotClosed));
            clear_rumour(world, plot.id);
            PAT_VERIFY(world.remove_crisis_plot(plot.id));
        }
    }
    if (command.to.valid()) {
        while (!state.support.empty())
            PAT_VERIFY(world.remove_crisis_claim_support(state.support.back().house));
        while (!state.claims.empty())
            PAT_VERIFY(world.remove_crisis_claim(state.claims.back().claimant));
    }
}

void install_throne_system(Simulation& simulation, std::shared_ptr<const CrisisRules> rules) {
    install_emperor_system(
        simulation, std::move(rules), [](const World& world, TickContext& tick, CharacterId) {
            tick.emit({{}, after_death(world, *tick.content)});
        });
    simulation.add_system(std::make_unique<ClaimsSystem>());
}

}  // namespace pat::sim::crisis
