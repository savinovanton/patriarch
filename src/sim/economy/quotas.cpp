#include "pat/sim/economy/quotas.hpp"

#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>

namespace pat::sim {

namespace {

constexpr auto kExhaustedSeq = std::numeric_limits<std::uint32_t>::max();

/// Retain the same rows in all columns, in their original order.
template <class... Columns>
void remove_quota_row(std::size_t row, Columns&... columns) {
    (columns.erase(columns.begin() + static_cast<std::ptrdiff_t>(row)), ...);
}

}  // namespace

economy::QuotaStatus economy::check_set_quota(const World& world,
                                              DynastyId dynasty,
                                              QuotaKind kind,
                                              std::int64_t amount,
                                              Date period_start,
                                              Date deadline) noexcept {
    const auto& state = world.economy();
    if (!world.economy_present() || state.meta.next_quota_id == kExhaustedSeq ||
        state.quotas.size() >= kExhaustedSeq - state.meta.next_outcome_seq) {
        return QuotaStatus::Unavailable;
    }
    if (!world.exists(dynasty)) {
        return QuotaStatus::UnknownDynasty;
    }
    if (static_cast<std::uint8_t>(kind) >= kQuotaKindCount || amount <= 0 || !is_sane_date(period_start) ||
        !is_sane_date(deadline) || deadline <= period_start || deadline.day() != 1) {
        return QuotaStatus::InvalidTerms;
    }
    return QuotaStatus::Ok;
}

std::optional<std::uint32_t> World::set_quota(
    DynastyId dynasty, economy::QuotaKind kind, std::int64_t amount, Date period_start, Date deadline) {
    if (economy::check_set_quota(*this, dynasty, kind, amount, period_start, deadline) !=
        economy::QuotaStatus::Ok) {
        return std::nullopt;
    }
    const std::uint32_t id = economy_.meta.next_quota_id++;
    auto& q = economy_.quotas;
    q.quota_id.push_back(id);
    q.dynasty.push_back(dynasty);
    q.kind.push_back(static_cast<std::uint8_t>(kind));
    q.amount.push_back(amount);
    q.period_start.push_back(period_start);
    q.deadline.push_back(deadline);
    return id;
}

economy::Kopecks World::settle_quotas(std::int32_t penalty_honor, Date month_start, bool track_court) {
    using namespace economy;
    if (!economy_present() || !is_sane_date(month_start) || month_start.day() != 1 ||
        month_start <= economy_.meta.open_month_start) {
        return 0;
    }
    auto& q = economy_.quotas;
    auto& outcomes = economy_.outcomes;
    Kopecks refused_kop = 0;
    // E16 is opt-in. The old no-army quota path and its hashes stay unchanged.
    const bool crown_ready = !army_enabled() || receive_army_recruit_quotas();
    for (std::size_t row = 0; row < q.size() && economy_.meta.next_outcome_seq != kExhaustedSeq;) {
        if (q.deadline[row] > month_start) {
            ++row;
            continue;
        }
        const DynastyId dynasty = q.dynasty[row];
        const std::int64_t amount = q.amount[row];
        std::int64_t delivered = 0;
        if (q.kind[row] == static_cast<std::uint8_t>(QuotaKind::Money)) {
            const AccountRef payer = AccountRef::of(dynasty);
            const Kopecks payable = std::min(amount, std::max<Kopecks>(0, treasury(payer)));
            delivered = transfer_in_chunks(
                payer, AccountRef::crown(), LedgerCode::QuotaMoney, LedgerCode::QuotaCollected, payable);
            refused_kop = saturating_add(refused_kop, payable - delivered);
        } else {
            std::uint32_t requested = static_cast<std::uint32_t>(
                std::min<std::int64_t>(amount, std::numeric_limits<std::uint32_t>::max()));
            if (army_enabled()) {
                const auto room = std::numeric_limits<std::uint32_t>::max() - army_.meta.crown_manpower;
                requested = crown_ready ? std::min(requested, room) : 0;
            }
            delivered = spend_manpower(dynasty, requested);
        }

        std::uint8_t flags = 0;
        const bool shortfall = delivered < amount;
        if (shortfall) {
            flags = kQuotaOutcomeShort;
            if (penalty_honor > 0) {
                add_honor(dynasty, -penalty_honor, kStandingReasonQuotaShort);
                flags |= kQuotaOutcomePenalty;
            }
            const auto missing = static_cast<std::int32_t>(
                std::min<std::int64_t>(amount - delivered, std::numeric_limits<std::int32_t>::max()));
            (void)log_incident(IncidentKind::QuotaShort, ProvinceId(), dynasty, missing);
        }
        if (track_court) {
            record_court_quota(dynasty, month_start, shortfall);
        }
        if (outcomes.size() == kQuotaOutcomeRingSize) {
            remove_quota_row(0,
                             outcomes.seq,
                             outcomes.dynasty,
                             outcomes.kind,
                             outcomes.due,
                             outcomes.delivered,
                             outcomes.settled_on,
                             outcomes.flags);
        }
        outcomes.seq.push_back(economy_.meta.next_outcome_seq++);
        outcomes.dynasty.push_back(dynasty);
        outcomes.kind.push_back(q.kind[row]);
        outcomes.due.push_back(amount);
        outcomes.delivered.push_back(delivered);
        outcomes.settled_on.push_back(month_start);
        outcomes.flags.push_back(flags);
        if (army_enabled() && crown_ready)
            (void)receive_army_recruit_quotas();
        remove_quota_row(row, q.quota_id, q.dynasty, q.kind, q.amount, q.period_start, q.deadline);
    }
    return refused_kop;
}

}  // namespace pat::sim
