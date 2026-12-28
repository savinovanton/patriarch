#include "pat/core/assert.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/favor.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/economy/settlement.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <numeric>
#include <utility>
#include <vector>

namespace pat::sim {
namespace {

using economy::AccountRef;
using economy::Breakdown;
using economy::Kopecks;
using economy::LedgerCode;

constexpr std::int64_t kGiftUnitKop = 100 * economy::kKopecksPerRouble;
constexpr std::uint16_t kGiftTotal = 14100;
constexpr std::uint16_t kGiftGross = 14101;
constexpr std::uint16_t kGiftCapped = 14102;
constexpr std::uint16_t kMonthlyTotal = 14200;
constexpr std::uint16_t kMonthlyCapped = 14209;  // 14208 belongs to the portfolios.
constexpr std::uint16_t kCandidateAttitude = 14002;
constexpr std::uint16_t kCandidateFavor = 14010;
constexpr std::uint16_t kCandidateSuspicion = 14011;

bool is_crown(const World& world, DynastyId dynasty) {
    return dynasty.valid() && world.economy().meta.crown_dynasty == dynasty;
}

std::int32_t adjusted_favor(std::int32_t before, std::int32_t delta) {
    return static_cast<std::int32_t>(std::clamp(std::int64_t{before} + delta,
                                                std::int64_t{court::kMinFavorX100},
                                                std::int64_t{court::kMaxFavorX100}));
}

DynastyId favourite_house(const World& world, const CourtRules& rules) {
    const auto type = std::ranges::find(rules.offices, OfficeGroup::Favourite, &OfficeDef::group);
    if (type == rules.offices.end()) {
        return {};
    }
    const auto* seat = world.court_office_at(type->slot, 0);
    if (seat == nullptr || !world.is_alive(seat->holder) || world.is_tonsured(seat->holder)) {
        return {};
    }
    return world.characters().dynasty[seat->holder.index()];
}

enum class GiftDirection { ToCrown = 1, ToHouse = -1 };

Kopecks gift_payment(const World& world, DynastyId dynasty, Kopecks amount, GiftDirection direction) {
    if (!world.exists(dynasty) || is_crown(world, dynasty) || amount <= 0) {
        return 0;
    }
    if (!world.economy_present()) {
        return direction == GiftDirection::ToCrown ? amount : 0;
    }
    // Both treasury and ledger-line limits apply to the same amount, in either direction.
    const auto sign = static_cast<Kopecks>(direction);
    const auto house =
        world.preview_money_posting(AccountRef::of(dynasty), LedgerCode::GiftsBribes, -sign * amount, true);
    const auto crown =
        world.preview_money_posting(AccountRef::crown(), LedgerCode::GrantsIn, sign * amount, true);
    return std::min(-sign * house, sign * crown);
}

void post_gift(World& world, DynastyId dynasty, Kopecks payment, GiftDirection direction) {
    if (!world.economy_present())
        return;

    const auto sign = static_cast<Kopecks>(direction);
    for (auto remaining = payment; remaining > 0;) {
        const auto chunk = std::min(remaining, economy::kMaxPostingKop);
        const auto to_crown = sign * chunk;
        PAT_VERIFY(world.post_money(AccountRef::of(dynasty), LedgerCode::GiftsBribes, -to_crown) ==
                   -to_crown);
        PAT_VERIFY(world.post_money(AccountRef::crown(), LedgerCode::GrantsIn, to_crown) == to_crown);
        remaining -= chunk;
    }
}

struct GiftFavor {
    Kopecks payment;
    std::int64_t gross;
    std::int32_t delta;
};

GiftFavor
calculate_gift(const World& world, const CourtBalance& balance, const court::Favor& row, Kopecks amount) {
    const Kopecks payment = gift_payment(world, row.dynasty, amount, GiftDirection::ToCrown);
    const auto gross = economy::checked_mul_div(payment, balance.gift_per_100_rub_x100, kGiftUnitKop)
                           .value_or(std::numeric_limits<std::int64_t>::max());
    const auto month = court_month(world.today());
    const auto already = month == row.gift_month ? row.gift_points_x100 : 0;
    const auto remaining = month < 0 ? 0 : std::max(0, balance.gift_month_cap_x100 - already);
    const auto delta = static_cast<std::int32_t>(std::min(gross, std::int64_t{remaining}));
    return {payment, gross, adjusted_favor(row.favor_x100, delta) - row.favor_x100};
}

using court::Household;

template <typename FindHouse>
void collect_households(const World& world, FindHouse find_house) {
    const auto& state = world.court();
    for (const auto& office : state.offices) {
        const auto dynasty = world.characters().dynasty[office.holder.index()];
        if (auto* house = find_house(dynasty)) {
            ++house->offices;
            house->active = true;
        }
    }
    for (const auto& disgrace : state.disgraces) {
        const auto dynasty = world.characters().dynasty[disgrace.character.index()];
        if (disgrace.until > world.today()) {
            if (auto* house = find_house(dynasty)) {
                ++house->disgraced;
            }
        }
    }
    const auto& servants = state.servants;
    for (std::size_t index = 0; index < servants.size(); ++index) {
        if (auto* house = find_house(servants.dynasty[index])) {
            house->active = true;
            house->arrears |= servants.arrears[index] != 0;
        }
    }
}

struct MonthlyFavor {
    std::array<std::int32_t, 7> terms = {};
    std::int32_t delta = 0;
    std::int32_t effective = 0;
    std::int8_t services = 0;
};

MonthlyFavor calculate_monthly(const World& world,
                               const CourtBalance& balance,
                               DynastyId dynasty,
                               const Household& house,
                               CharacterId emperor,
                               DynastyId favourite) {
    if (!world.exists(dynasty) || is_crown(world, dynasty)) {
        return {};
    }
    const auto row = world.court_favor_or_default(dynasty);
    const CharacterId head = family_acting_head(world, dynasty);
    const auto opinion = world.get_opinion(emperor, head);
    const auto base = balance.favor_base_x100 +
                      static_cast<std::int32_t>(std::int64_t{opinion.raw()} * balance.opinion_to_favor_x100 /
                                                core::Fixed32::one_raw);
    const auto month = court_month(world.today());
    const bool settled = row.settled_in(month);
    const auto quota = !settled              ? 0
                       : row.short_in(month) ? -balance.quota_short_x100
                                             : balance.quota_met_x100;
    const auto suspicion = static_cast<std::int32_t>(std::int64_t{world.crisis_suspicion_x100(dynasty)} *
                                                     balance.suspicion_to_favor_x100 / 100);
    MonthlyFavor result;
    result.terms = {(base - row.favor_x100) * balance.pull_permille / 1000,
                    std::min(house.offices * balance.service_per_office_x100, balance.service_cap_x100),
                    quota,
                    dynasty == favourite ? balance.favourite_monthly_x100 : 0,
                    house.arrears ? -balance.arrears_favor_x100 : 0,
                    -house.disgraced * balance.disgrace_favor_x100,
                    -suspicion};
    const auto gross = std::accumulate(result.terms.begin(), result.terms.end(), 0);
    result.delta = std::clamp(gross, -balance.favor_month_cap_x100, balance.favor_month_cap_x100);
    result.effective = adjusted_favor(row.favor_x100, result.delta) - row.favor_x100;
    result.services = settled && row.quota_met_streak == court::kQuotaMonthsPerService &&
                              row.services < balance.services_max
                          ? 1
                          : 0;
    return result;
}

class FavorSystem final : public System {
public:
    FavorSystem(std::shared_ptr<const CourtRules> rules, std::shared_ptr<const EmperorSource> emperor)
        : rules_(std::move(rules)), emperor_(std::move(emperor)) {}

    [[nodiscard]] std::string_view name() const override { return court::kFavorSystemName; }
    [[nodiscard]] Cadence cadence() const override { return Cadence::Monthly; }

    void run(World& world, TickContext& context) override {
        if (!world.dynasty_mode()) {
            return;
        }
        std::vector<Household> households(world.dynasties().size());
        collect_households(world, [&](DynastyId dynasty) -> Household* {
            return world.exists(dynasty) ? &households[dynasty.index()] : nullptr;
        });
        for (const auto& row : world.court().favor) {
            households[row.dynasty.index()].active = true;
        }
        const auto emperor = court_emperor(world, emperor_.get());
        const auto favourite = favourite_house(world, *rules_);
        for (std::size_t index = 0; index < households.size(); ++index) {
            const auto& house = households[index];
            if (!house.active) {
                continue;
            }
            const DynastyId dynasty(static_cast<std::uint32_t>(index));
            const auto result = calculate_monthly(world, rules_->balance, dynasty, house, emperor, favourite);
            if (result.delta != 0 || result.services != 0) {
                context.emit({{},
                              cmd::AdjustFavor{
                                  .dynasty = dynasty,
                                  .delta_x100 = result.delta,
                                  .service_delta = result.services,
                                  .crossed = court::favor_crossing(world, *rules_, dynasty, result.delta)}});
            }
        }
    }

private:
    std::shared_ptr<const CourtRules> rules_;
    std::shared_ptr<const EmperorSource> emperor_;
};

}  // namespace

namespace court {

Breakdown gift_preview(const World& world, const CourtRules& rules, DynastyId dynasty, Kopecks amount_kop) {
    const auto result =
        calculate_gift(world, rules.balance, world.court_favor_or_default(dynasty), amount_kop);
    Breakdown explanation;
    explanation.begin(kGiftTotal, economy::Unit::Hundredths, result.delta);
    explanation.add_term(economy::kRootNode, kGiftGross, result.gross);
    explanation.add_step(economy::kRootNode, kGiftCapped, result.gross, result.delta);
    return explanation;
}

bool can_pay_petition_gift(const World& world, DynastyId dynasty, std::int64_t amount_kop) {
    return amount_kop == 0 ||
           (world.economy_present() && economy::can_afford(world, AccountRef::of(dynasty), amount_kop) &&
            gift_payment(world, dynasty, amount_kop, GiftDirection::ToCrown) == amount_kop);
}

void pay_petition_gift(World& world, DynastyId dynasty, std::int64_t amount_kop) {
    post_gift(world, dynasty, amount_kop, GiftDirection::ToCrown);
}

std::int64_t refund_petition_gift(World& world, DynastyId dynasty, std::int64_t amount_kop) {
    constexpr auto direction = GiftDirection::ToHouse;
    const auto payment = gift_payment(world, dynasty, amount_kop, direction);
    post_gift(world, dynasty, payment, direction);
    return payment;
}

std::int64_t confiscate_to_crown(World& world, DynastyId dynasty, std::int32_t share_pm) {
    if (!world.economy_present() || !world.exists(dynasty) || is_crown(world, dynasty) || share_pm < 1 ||
        share_pm > economy::kPermilleOne) {
        return 0;
    }
    const auto balance = world.treasury(AccountRef::of(dynasty));
    if (balance <= 0) {
        return 0;
    }
    const auto amount = economy::checked_mul_permille(balance, share_pm).value_or(0);
    constexpr auto direction = GiftDirection::ToCrown;
    const auto payment = gift_payment(world, dynasty, amount, direction);
    post_gift(world, dynasty, payment, direction);
    return payment;
}
Household household(const World& world, DynastyId dynasty) {
    Household house;
    collect_households(world, [&](DynastyId candidate) { return candidate == dynasty ? &house : nullptr; });
    return house;
}

Breakdown
monthly_favor(const World& world, const CourtRules& rules, DynastyId dynasty, const EmperorSource* emperor) {
    const auto house = household(world, dynasty);
    const auto result = calculate_monthly(
        world, rules.balance, dynasty, house, court_emperor(world, emperor), favourite_house(world, rules));
    Breakdown explanation;
    explanation.begin(kMonthlyTotal, economy::Unit::Hundredths, result.effective);
    for (std::size_t index = 0; index < result.terms.size(); ++index) {
        explanation.add_term(
            economy::kRootNode, static_cast<std::uint16_t>(kMonthlyTotal + 1 + index), result.terms[index]);
    }
    explanation.add_remainder(economy::kRootNode, kMonthlyCapped);
    return explanation;
}

std::int32_t favourite_candidate_bonus(const World& world, const CourtRules& rules, DynastyId petitioner) {
    return petitioner.valid() && petitioner == favourite_house(world, rules) ? rules.balance.favourite_points
                                                                             : 0;
}

Breakdown candidate_attitude(const World& world, const CourtRules& rules, DynastyId candidate_house) {
    const auto& balance = rules.balance;
    const auto favor = world.exists(candidate_house) ? world.court_favor_x100(candidate_house) / 100 *
                                                           balance.favor_weight_permille / 1000
                                                     : 0;
    const auto suspicion =
        -world.crisis_suspicion_x100(candidate_house) / 100 * balance.suspicion_weight_permille / 1000;
    Breakdown explanation;
    explanation.begin(
        kCandidateAttitude, economy::Unit::Points, core::Fixed32::from_int(favor + suspicion).raw());
    explanation.add_term(economy::kRootNode, kCandidateFavor, core::Fixed32::from_int(favor).raw());
    explanation.add_term(economy::kRootNode, kCandidateSuspicion, core::Fixed32::from_int(suspicion).raw());
    return explanation;
}

std::int8_t
favor_crossing(const World& world, const CourtRules& rules, DynastyId dynasty, std::int32_t delta_x100) {
    if (is_crown(world, dynasty)) {
        return 0;
    }
    const auto before = world.court_favor_x100(dynasty);
    const auto after = adjusted_favor(before, delta_x100);
    if (before >= rules.balance.favor_low_x100 && after < rules.balance.favor_low_x100) {
        return -1;
    }
    if (before <= rules.balance.favor_high_x100 && after > rules.balance.favor_high_x100) {
        return 1;
    }
    return 0;
}

void install_favor_system(Simulation& simulation,
                          std::shared_ptr<const CourtRules> rules,
                          std::shared_ptr<const EmperorSource> emperor) {
    simulation.add_system(std::make_unique<FavorSystem>(std::move(rules), std::move(emperor)));
}

}  // namespace court

std::int8_t apply_favor_command(World& world, const cmd::GiftToEmperor& command, const CourtRules& rules) {
    auto row = world.court_favor_or_default(command.dynasty);
    const auto result = calculate_gift(world, rules.balance, row, command.amount_kop);
    post_gift(world, command.dynasty, result.payment, GiftDirection::ToCrown);
    const auto crossed = court::favor_crossing(world, rules, command.dynasty, result.delta);
    if (result.delta != 0) {
        const auto month = court_month(world.today());
        if (row.gift_month != month) {
            row.gift_month = month;
            row.gift_points_x100 = 0;
        }
        row.gift_points_x100 += result.delta;
        row.favor_x100 += result.delta;
        PAT_VERIFY(world.set_court_favor(row));
    }
    return crossed;
}

std::int8_t apply_favor_command(World& world, const cmd::AdjustFavor& command, const CourtRules& rules) {
    if (is_crown(world, command.dynasty)) {
        return 0;
    }
    auto row = world.court_favor_or_default(command.dynasty);
    const auto crossed = court::favor_crossing(world, rules, command.dynasty, command.delta_x100);
    row.favor_x100 = adjusted_favor(row.favor_x100, command.delta_x100);
    row.services = static_cast<std::uint8_t>(
        std::clamp(row.services + command.service_delta, 0, rules.balance.services_max));
    PAT_VERIFY(world.set_court_favor(row));
    return crossed;
}

}  // namespace pat::sim
