#include "pat/sim/religion/favor.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/calendar.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/economy/settlement.hpp"
#include "pat/sim/religion/commands.hpp"
#include "pat/sim/religion/text.hpp"

#include <algorithm>
#include <limits>

#include "event_changes.hpp"

namespace pat::sim::religion {
namespace {

using Verdict = core::Result<void, CommandError>;
using economy::AccountRef;
using economy::Kopecks;

constexpr std::int32_t kPoint = 100;
constexpr std::int32_t kPermille = 1000;
constexpr auto kDonationLine = economy::LedgerCode::ChurchDonations;

bool council_donation(const cmd::DonateToChurch& command) {
    return command.purpose == static_cast<std::uint8_t>(DonationPurpose::Council);
}

std::int64_t council_support(Kopecks amount_kop, const ReligionRules& rules) {
    return amount_kop * rules.council_support_x100_per_rub / economy::kKopecksPerRouble;
}

std::int32_t month_gain(const DynastyFaithRow& row, Date today, const ReligionRules& rules) {
    if (row.month_gain_x100 == 0 || row.donate_ready == kNoDate)
        return 0;
    // The cooldown stores the date of the last donation shifted by a fixed number of days.
    const auto last_gift = row.donate_ready - rules.donation_cooldown_days;
    const auto month_start = today - (today.day() - 1);
    return last_gift >= month_start && last_gift <= today ? row.month_gain_x100 : 0;
}

std::int32_t donation_gain(Kopecks amount_kop, std::int32_t gained_x100, const ReligionRules& rules) {
    const auto available = std::max(0, rules.donation_cap * kPoint - gained_x100);
    // Amount is in kopecks, and there are also 100 hundredths in one point.
    const auto gain = amount_kop * rules.donation_per_rub_pm / kPermille;
    return static_cast<std::int32_t>(std::min<std::int64_t>(available, gain));
}

std::int64_t clamped_delta(const DynastyFaithRow& row, std::int64_t delta_x100, const ReligionRules& rules) {
    const auto cap = (row.stance == FaithStance::Schism ? rules.favor_schism_cap : 100) * kPoint;
    return std::clamp<std::int64_t>(delta_x100, -row.favor_x100, cap - row.favor_x100);
}

struct Drift {
    std::int64_t baseline, piety;

    [[nodiscard]] std::int64_t total() const { return baseline + piety; }
};

Drift favor_drift(const World& world, const DynastyFaithRow& row, const ReligionRules& rules) {
    if (row.since == world.today() || row.pending_since == world.today())
        return {0, 0};
    const auto baseline =
        row.stance == FaithStance::Schism ? rules.favor_baseline_schism : rules.favor_baseline_support;
    const auto head = world.dynasties().head[row.dynasty.index()];
    constexpr auto kPietyScale = core::Fixed32::one_raw;
    const auto pivot = rules.favor_piety_pivot * kPietyScale;
    const auto piety = world.is_alive(head) ? world.characters().piety[head.index()].raw() : pivot;
    return {
        static_cast<std::int64_t>(baseline * kPoint - row.favor_x100) * rules.favor_inertia_pm / kPermille,
        static_cast<std::int64_t>(piety - pivot) * rules.favor_piety_k_pm * kPoint /
            (static_cast<std::int64_t>(kPietyScale) * kPermille),
    };
}

}  // namespace

void change_favor(World& world, DynastyFaithRow& row, std::int64_t delta_x100, const ReligionRules& rules) {
    const auto before = row.favor_x100;
    row.favor_x100 += static_cast<std::int32_t>(clamped_delta(row, delta_x100, rules));
    const auto after_band = metric_band(row.favor_x100, rules);
    if (after_band != kMiddleBand && after_band != metric_band(before, rules)) {
        (void)world.append_religion_log(
            {0, kNoDate, LogKind::FavorBand, row.dynasty.value(), row.favor_x100, before});
    }
}

economy::Breakdown favor_breakdown(const World& world,
                                   const ReligionRules& rules,
                                   DynastyId house,
                                   std::int32_t event_delta_x100) {
    economy::Breakdown details;
    if (!world.religion_enabled() || !world.exists(house) || world.dynasty_extinct(house))
        return details;
    const auto row = world.dynasty_faith(house);
    const auto drift = favor_drift(world, row, rules);
    const auto gain = month_gain(row, world.today(), rules);
    const auto delta = drift.total() + event_delta_x100;
    const auto capped = clamped_delta(row, delta, rules);
    details.begin(21000, economy::Unit::Hundredths, gain + capped);
    details.add_term(economy::kRootNode, 21001, drift.baseline);
    details.add_term(economy::kRootNode, 21002, drift.piety);
    details.add_term(economy::kRootNode, 21003, gain);
    details.add_term(economy::kRootNode, 21004, event_delta_x100);
    details.add_step(economy::kRootNode, 21005, delta, capped);
    return details;
}

std::int32_t church_blessing(const World& world,
                             const ReligionRules& rules,
                             DynastyId claimant_house,
                             economy::Breakdown* explain) {
    if (!world.religion_enabled() || !world.exists(claimant_house) || world.dynasty_extinct(claimant_house)) {
        if (explain != nullptr)
            explain->begin(kBlessing, economy::Unit::Points, 0);
        return 0;
    }

    const auto faith = world.dynasty_faith(claimant_house);
    const auto& church = world.religion().church;
    const auto head_index = static_cast<std::size_t>(church.head_form) - 1;
    const auto head_pm = rules.heads[head_index].blessing_pm;
    const auto product = static_cast<std::int64_t>(faith.favor_x100) * church.authority_x100;
    // Both metrics are hundredths. Authority is a percentage and head_pm is per mille.
    constexpr std::int64_t kAuthorityDivisor = static_cast<std::int64_t>(kPoint) * kPoint * 100;
    const auto after_head =
        std::clamp<std::int64_t>(product * head_pm / (kAuthorityDivisor * kPermille), 0, 100);
    const auto result = faith.stance == FaithStance::Schism ? 0 : after_head;

    if (explain != nullptr) {
        constexpr std::int64_t scale = core::Fixed32::one_raw;
        const auto favor_raw = faith.favor_x100 * scale / kPoint;
        const auto authority_raw = product * scale / kAuthorityDivisor;
        const auto head_raw = after_head * scale;
        const auto result_raw = result * scale;
        explain->begin(kBlessing, economy::Unit::Points, result_raw);
        explain->add_term(economy::kRootNode, 21601, favor_raw);
        explain->add_term(economy::kRootNode, 21602, authority_raw - favor_raw);
        explain->add_term(economy::kRootNode, 21603, head_raw - authority_raw);
        explain->add_term(economy::kRootNode, 21604, result_raw - head_raw);
    }
    return static_cast<std::int32_t>(result);
}

std::optional<cmd::AdjustFavor>
donation_favor_cost(const World& world, const cmd::DonateToChurch& command, const CommandContent& content) {
    const auto& church = world.religion().church;
    if (content.court == nullptr || !world.dynasty_mode() || !council_donation(command) ||
        church.council_stage != CouncilStage::Convened || church.council_form != HeadForm::Patriarch)
        return std::nullopt;
    const auto cost = rules_for(content).council_patriarch_favor_cost;
    if (cost == 0)
        return std::nullopt;
    return cmd::AdjustFavor{.dynasty = command.house,
                            .delta_x100 = -cost * kPoint,
                            .reason = static_cast<std::uint16_t>(ReligionReason::Council)};
}

Verdict validate_command(const World& world,
                         DynastyId actor,
                         const cmd::DonateToChurch& command,
                         const CommandContent& content) {
    if (auto result = validate_house(world, actor, command.house, content, false); !result)
        return result;
    if (command.purpose > static_cast<std::uint8_t>(DonationPurpose::Council))
        return deny(Denial::BadValue, Rejection::InvalidArgument);
    const auto& rules = rules_for(content);
    if (command.amount_kop < rules.donation_min_rub * economy::kKopecksPerRouble)
        return deny(Denial::DonationTooSmall, Rejection::InvalidArgument);
    if (command.amount_kop > economy::kMaxPostingKop)
        return deny(Denial::BadValue, Rejection::InvalidArgument);
    const auto account = AccountRef::of(command.house);
    if (!world.economy_present() || !economy::can_afford(world, account, command.amount_kop) ||
        world.preview_money_posting(account, kDonationLine, -command.amount_kop) != -command.amount_kop)
        return deny(Denial::NoMoney, Rejection::InvalidState);

    const auto row = world.dynasty_faith(command.house);
    const auto today = world.today();
    if (row.donate_ready != kNoDate && today < row.donate_ready)
        return deny(Denial::DonationCooldown, Rejection::InvalidState, row.donate_ready);
    const auto& church = world.religion().church;
    const bool council = council_donation(command);
    if (council && (church.council_stage != CouncilStage::Convened || row.council_donated != 0))
        return deny(Denial::NoCouncil, Rejection::InvalidState);
    if (!is_sane_date(today + rules.donation_cooldown_days) ||
        command.amount_kop > std::numeric_limits<Kopecks>::max() - church.wealth_kop ||
        (council && council_support(command.amount_kop, rules) >
                        std::numeric_limits<std::int32_t>::max() - church.council_support_x100))
        return deny(Denial::BadValue, Rejection::InvalidArgument);
    if (const auto cost = donation_favor_cost(world, command, content))
        return validate_favor_command(world, {}, *cost, content);
    return Verdict::ok();
}

void apply_command(World& world, const cmd::DonateToChurch& command, const CommandContent& content) {
    const auto& rules = rules_for(content);
    const auto amount = command.amount_kop;
    auto church = world.religion().church;
    auto row = world.dynasty_faith(command.house);
    const auto gained = month_gain(row, world.today(), rules);
    const auto before = row.favor_x100;
    PAT_VERIFY(world.post_money(AccountRef::of(command.house), kDonationLine, -amount) == -amount);
    church.wealth_kop += amount;
    if (council_donation(command)) {
        church.council_support_x100 += static_cast<std::int32_t>(council_support(amount, rules));
        row.council_donated = 1;
    }
    change_favor(world, row, donation_gain(amount, gained, rules), rules);
    row.month_gain_x100 = gained + (row.favor_x100 - before);
    row.donate_ready = world.today() + rules.donation_cooldown_days;
    PAT_VERIFY(world.set_dynasty_faith(row));
    PAT_VERIFY(world.set_church_state(church));
    (void)world.append_religion_log(
        {0, kNoDate, LogKind::Donation, command.house.value(), row.favor_x100 - before, command.purpose});
}

Verdict validate_command(const World& world,
                         DynastyId actor,
                         const cmd::AdjustChurchFavor& command,
                         const CommandContent& content) {
    if (auto result = validate_house(world, actor, command.house, content, true); !result)
        return result;
    if (text_key(kReasonTexts, command.reason).empty())
        return deny(Denial::BadValue, Rejection::InvalidArgument);
    return Verdict::ok();
}

void apply_command(World& world, const cmd::AdjustChurchFavor& command, const CommandContent& content) {
    auto row = world.dynasty_faith(command.house);
    change_favor(world, row, command.delta_x100, rules_for(content));
    PAT_VERIFY(world.set_dynasty_faith(row));
}

void tick_favor(World& world, const ReligionRules& rules, std::vector<LogEntry>* events) {
    const auto today = world.today();
    const auto day = today.day();
    if (!world.religion_enabled() || day > economy::kStaggerDays)
        return;
    if (day == 1) {
        // The per-house drift slot can fall after that month's first donation.
        for (std::size_t index = 0; index < world.religion().dynasties.size(); ++index) {
            auto row = world.religion().dynasties[index];
            if (row.month_gain_x100 != 0 && month_gain(row, today, rules) == 0) {
                row.month_gain_x100 = 0;
                PAT_VERIFY(world.set_dynasty_faith(row));
            }
        }
    }
    const auto count = static_cast<std::uint32_t>(world.dynasties().size());
    constexpr auto stride = static_cast<std::uint32_t>(economy::kStaggerDays);
    for (auto index = static_cast<std::uint32_t>(day - 1); index < count; index += stride) {
        PAT_ASSERT(is_monthly_slot(index, today), "stride and is_monthly_slot must agree");
        const auto house = DynastyId(index);
        if (world.dynasty_extinct(house))
            continue;
        auto row = world.dynasty_faith(house);
        const auto before = row.favor_x100;
        const auto cursor = world.religion().meta.log_seq;
        change_favor(world, row, favor_drift(world, row, rules).total(), rules);
        if (events && cursor != world.religion().meta.log_seq)
            append_event_rows(*events, world, cursor);
        if (row.favor_x100 != before)
            PAT_VERIFY(world.set_dynasty_faith(row));
    }
}

}  // namespace pat::sim::religion
