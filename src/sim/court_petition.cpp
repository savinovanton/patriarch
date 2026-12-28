#include "pat/core/assert.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/favor.hpp"
#include "pat/sim/court/petition.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/influence_rules.hpp"
#include "pat/sim/world.hpp"

namespace pat::sim {

court::Petition court::proposed_petition(const World& world,
                                         DynastyId actor,
                                         const cmd::PetitionForOffice& command,
                                         const CommandContent& content) {
    const auto& rules = influence_rules(content);
    return {.id = world.court().meta.next_petition_id,
            .vacancy = command.vacancy,
            .petitioner = actor,
            .candidate = command.candidate,
            .submitted = world.today(),
            .gift_kop = command.gift_kop,
            .flags = command.flags,
            .push_points =
                static_cast<std::uint8_t>(command.influence_x100 / rules.petition_x100_per_utility)};
}

void apply_petition_command(World& world,
                            DynastyId actor,
                            const cmd::PetitionForOffice& command,
                            const CommandContent& content) {
    const auto row = court::proposed_petition(world, actor, command, content);
    PAT_VERIFY(world.add_court_petition(row) == row.id);
    // A petition buys weight in this contest, not additional favor at court.
    court::pay_petition_gift(world, actor, row.gift_kop);
    if (command.influence_x100 != 0) {
        const auto debit = -static_cast<std::int32_t>(command.influence_x100);
        PAT_VERIFY(world.add_influence(actor, debit, InfluenceReason::PetitionPush) == debit);
    }
    if (row.flags & court::kPetitionParty) {
        auto favor = *world.court_favor_row(actor);
        favor.party_support_on = world.today();
        PAT_VERIFY(world.set_court_favor(favor));
    }
}

void apply_petition_command(World& world,
                            DynastyId,
                            const cmd::WithdrawPetition& command,
                            const CommandContent& content) {
    const auto& row = *world.find_court_petition(command.petition);
    const auto& balance = content.court->balance;
    const auto fraction = command.reason == cmd::WithdrawPetition::kVoluntary
                              ? balance.refund_withdraw_permille
                              : balance.refund_void_permille;
    const auto refund = economy::mul_permille(row.gift_kop, fraction);
    if (refund > 0)
        (void)court::refund_petition_gift(world, row.petitioner, refund);
    PAT_VERIFY(world.remove_court_petition(row.id));
}

}  // namespace pat::sim
