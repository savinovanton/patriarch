#include "pat/sim/court/ai.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/eligibility.hpp"
#include "pat/sim/court/favor.hpp"
#include "pat/sim/court/parties.hpp"
#include "pat/sim/court/petition.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/economy/loans.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/influence_rules.hpp"
#include "pat/sim/system.hpp"

#include <algorithm>
#include <bitset>
#include <cstdint>
#include <string_view>

namespace pat::sim::court {
economy::Kopecks
gift_amount(const World& world, DynastyId house, const CourtRules& rules, std::int32_t share_pm) {
    if (share_pm <= 0 || !world.exists(house) || !world.economy_present() ||
        economy::dynasty_debt(world, house) > 0)
        return 0;
    const auto treasury = world.treasury(economy::AccountRef::of(house));
    const auto& limits = rules.balance;
    const auto gift =
        std::min({economy::mul_permille(treasury, share_pm), limits.ai_gift_cap_kop, limits.gift_max_kop});
    return gift > 0 && can_pay_petition_gift(world, house, gift) ? gift : 0;
}

namespace {
void add_backing(const World& world,
                 DynastyId house,
                 const CommandContent& content,
                 const OfficeDef& office,
                 CharacterId emperor,
                 const PartyStandings& parties,
                 cmd::PetitionForOffice& bid,
                 const PetitionPreview& preview,
                 std::int32_t share_pm) {
    // One ordinary preview accounts for rival petitions, self-nominations and the tie-break.
    // Backing can only change our contender's terms, so the shortlist need not be rebuilt.
    if (preview.points_needed <= 0)
        return;
    const auto& rules = *content.court;
    const auto target = preview.rank_among[preview.rank - 1].score + preview.points_needed;
    const auto needed = [&](const cmd::PetitionForOffice& offer) {
        const auto row = proposed_petition(world, house, offer, content);
        return target -
               office_score(world, rules, office, offer.candidate, emperor, parties, false, &row).score;
    };
    bid.gift_kop = gift_amount(world, house, rules, std::min(share_pm, rules.balance.ai_gift_permille));
    const auto gap = needed(bid);
    if (gap <= 0)
        return;

    auto backed = bid;
    auto remaining = gap;
    if (party_support_denial(world, rules, house) == CourtDenial::None) {
        backed.flags = kPetitionParty;
        remaining = needed(backed);
        if (remaining <= 0) {
            bid = backed;
            return;
        }
        if (remaining >= gap) {
            backed = bid;
            remaining = gap;
        }
    }

    // Never use up a party cooldown or spend influence on a bid that still falls short.
    const auto& prices = influence_rules(content);
    if (remaining > prices.petition_max_utility)
        return;
    const auto price = remaining * prices.petition_x100_per_utility;
    if (influence_shortfall(world, house, price + prices.ai_reserve_x100) != 0)
        return;
    backed.influence_x100 = static_cast<std::uint16_t>(price);
    bid = backed;
}

std::optional<PetitionPlan> quote(const World& world,
                                  DynastyId house,
                                  const CommandContent& content,
                                  const Vacancy& seat,
                                  CharacterId emperor,
                                  const PartyStandings& parties,
                                  std::int32_t share_pm,
                                  std::bitset<kMaxOfficeTypeSlot + 1>* no_candidate = nullptr) {
    const auto& rules = *content.court;
    const auto* office = rules.find_office(seat.type);
    if (!office || office->appointer != OfficeAppointer::Emperor || seat.opened > world.today() ||
        seat.decide_by <= world.today() ||
        (no_candidate && seat.type < no_candidate->size() && (*no_candidate)[seat.type]))
        return std::nullopt;
    std::optional<Contender> best;
    for (const auto person : world.members_of(house)) {
        const cmd::PetitionForOffice offer{seat.id, person};
        if (!petition_denials(world, house, offer, content).empty())
            continue;
        const auto row = proposed_petition(world, house, offer, content);
        const auto score = office_score(world, rules, *office, person, emperor, parties, false, &row);
        if (score.score < rules.balance.ai_min_utility)
            continue;
        if (!best || score.score > best->score || (score.score == best->score && person < best->candidate))
            best = score;
    }
    if (!best) {
        // Only the seat and its bids vary across vacancies of one type. A failed
        // search on a free, unbid seat rules out every other seat until this call ends.
        if (no_candidate && seat.type < no_candidate->size() && court_seat_open(world, *office, seat.locus) &&
            !world.court_office_at(seat.type, seat.locus) &&
            std::ranges::none_of(
                world.court().petitions, [&](const Petition& row) { return row.vacancy == seat.id; }))
            no_candidate->set(seat.type);
        return std::nullopt;
    }
    cmd::PetitionForOffice bid{seat.id, best->candidate};
    const auto preview = petition_preview(world, house, bid, content);
    if (!preview.rank)
        return std::nullopt;
    add_backing(world, house, content, *office, emperor, parties, bid, preview, share_pm);
    if (!validate(world, {house, bid}, content, CommandSource::Internal))
        return std::nullopt;
    const auto before = preview.rank_among[preview.rank - 1].score;
    const auto backed = proposed_petition(world, house, bid, content);
    const auto score =
        office_score(world, rules, *office, bid.candidate, emperor, parties, false, &backed).score;
    return PetitionPlan{
        bid, score, preview.points_needed, std::max(0, preview.points_needed - (score - before))};
}

bool active_house(const World& world, DynastyId house, const CommandContent& content) {
    return content.court && world.dynasty_mode() && world.exists(house) && !world.dynasty_extinct(house) &&
           !game::is_player(world, house) && !world.court().vacancies.empty();
}

class PetitionAiSystem final : public System {
public:
    [[nodiscard]] std::string_view name() const override { return "court.ai"; }
    [[nodiscard]] Cadence cadence() const override { return Cadence::Daily; }

    void run(World& world, TickContext& tick) override {
        if (!tick.content || !tick.content->court || world.court().vacancies.empty())
            return;
        for (std::uint32_t i = 0; i < world.dynasties().size(); ++i) {
            if (!is_monthly_slot(i, tick.date))
                continue;
            const DynastyId house(i);
            if (const auto order = plan_office_petition(world, house, *tick.content))
                tick.emit({house, *order});
        }
    }
};

}  // namespace

std::optional<PetitionPlan> suggest_petition(const World& world,
                                             DynastyId house,
                                             const CommandContent& content,
                                             VacancyId vacancy,
                                             std::int32_t share_pm) {
    if (!active_house(world, house, content))
        return std::nullopt;
    const auto* seat = world.find_court_vacancy(vacancy);
    const auto emperor = court_emperor(world, content.emperor);
    if (!seat || !emperor.valid())
        return std::nullopt;
    return quote(
        world, house, content, *seat, emperor, party_standing(world, *content.court, emperor), share_pm);
}

std::optional<cmd::PetitionForOffice>
plan_office_petition(const World& world, DynastyId house, const CommandContent& content) {
    if (!active_house(world, house, content) || is_ai_managed(world, house))
        return std::nullopt;
    const auto emperor = court_emperor(world, content.emperor);
    if (!emperor.valid())
        return std::nullopt;
    const auto& rules = *content.court;
    const auto parties = party_standing(world, rules, emperor);
    // The background house keeps its historical first-suitable-seat policy.
    std::bitset<kMaxOfficeTypeSlot + 1> no_candidate;
    for (const auto& seat : world.court().vacancies) {
        if (const auto plan = quote(
                world, house, content, seat, emperor, parties, rules.balance.ai_gift_permille, &no_candidate))
            return plan->order;
    }
    return std::nullopt;
}

std::unique_ptr<System> make_petition_ai_system() {
    return std::make_unique<PetitionAiSystem>();
}

}  // namespace pat::sim::court
