#include "economy.hpp"

#include "pat/sim/economy/ledger.hpp"

#include <doctest/doctest.h>

#include <cstddef>
#include <vector>

#include "../save_corruption_fixture.hpp"
#include "../world_fixture.hpp"

namespace pat::test::economy_fixture {

using namespace sim;
using namespace sim::economy;
using core::Fixed32;
using core::StringId;

/// Tests corrupt the economy on purpose, which the API does not allow: the tables are const.
EconomyState& state(World& world) {
    return const_cast<EconomyState&>(world.economy());
}

/// A dynasty-mode world with a thick economy: every table has rows, every column differs from the
/// default somewhere, the statement has `closed` closed months and a month is open. The date is the
/// 17th of January, i.e. the middle of a month.
World rich_world(bool one_treasury, int closed) {
    World world(Date::from_ymd(1703, 1, 17), 77);
    REQUIRE(world.enable_dynasty_mode());
    for (std::uint32_t d = 0; d < kDynasties; ++d) {
        (void)world.create_dynasty(StringId(10 + d));
    }
    std::vector<CharacterId> people;
    for (std::uint32_t d = 0; d < kDynasties; ++d) {
        for (int k = 0; k < 3; ++k) {
            CharacterInit init;
            init.dynasty = DynastyId(d);
            init.birth_date = Date::from_ymd(1670 - k, 3, 1 + static_cast<int>(d));
            init.sex = k % 2 == 0 ? Sex::Male : Sex::Female;
            const CharacterId id = world.create_character(init);
            REQUIRE(id.valid());
            people.push_back(id);
        }
    }
    for (std::uint32_t p = 0; p < kProvinces; ++p) {
        (void)world.create_province(StringId(100 + p),
                                    p % 5 == 4 ? DynastyId() : DynastyId(p % kDynasties),
                                    Fixed32::from_int(static_cast<int>(5 + 3 * p)));
    }
    REQUIRE(world.enable_economy(one_treasury ? DynastyId(1) : DynastyId()));
    world.set_economy_rules_hash(0x1234567890ABCDEFULL);
    REQUIRE(world.set_province_owner_kind(ProvinceId(4), OwnerKind::Crown));

    const EconomyColumnsMut c = world.economy_columns_mut();
    for (std::uint32_t p = 0; p < kProvinces; ++p) {
        const int i = static_cast<int>(p);
        c.kind[p] = static_cast<std::uint8_t>(p % kProvinceKindCount);
        c.tax_policy[p] = static_cast<std::uint8_t>(p % 4);
        c.recruit_policy[p] = static_cast<std::uint8_t>(p % 3);
        c.slots_total[p] = static_cast<std::uint8_t>(2 + p % 5);
        c.trade_node[p] = static_cast<std::uint16_t>(7 * p);
        c.control[p] = Fixed32::from_int(100 - 3 * i);
        c.corruption[p] = Fixed32::from_ratio(i, 20);
        c.unrest[p] = Fixed32::from_int(2 * i);
        c.labour_base[p] = 1000 * (p + 1);
        c.grain_stock[p] = Fixed32::from_int(50 + i);
        c.recruit_pool[p] = 20 * p;
        c.income_last_month[p] = 12'345 * static_cast<Kopecks>(p);
        c.last_slot_date[p] = Date::from_ymd(1703, 1, 1) + i;
        for (std::size_t good = 0; good < kMaxGoods; ++good) {
            c.capacity[p * kMaxGoods + good] = Fixed32::from_int(i + static_cast<int>(good));
        }
        for (std::size_t g = 0; g < kGroupCount; ++g) {
            const std::size_t row = p * kGroupCount + g;
            (void)world.set_group_size(ProvinceId(p),
                                       static_cast<Group>(g),
                                       g == 5 ? 0 : 400 * static_cast<std::uint32_t>(g + 1) + p);
            c.mood[row] = Fixed32::from_int(static_cast<int>(row % 21) - 10);
            c.wealth[row] = Fixed32::from_int(80 + static_cast<int>(row % 50));
            c.growth_modifier[row] = static_cast<std::int32_t>(row * 1000) - 20'000;
            c.growth_carry[row] = static_cast<std::int32_t>(row * 37) - 900;
        }
        for (std::size_t s = 0; s + 1 < c.slots_total[p]; ++s) {
            REQUIRE(world.set_slot_building(ProvinceId(p), s, static_cast<std::uint8_t>(1 + (p + s) % 5)));
        }
        if (p % 2 == 0) {
            REQUIRE(world.set_province_administrator(ProvinceId(p), people[p % people.size()]));
        }
    }
    for (std::uint32_t d = 0; d < kDynasties; ++d) {
        c.manpower_reserve[d] = 100 * d;
        c.bankrupt[d] = static_cast<std::uint8_t>(d % 2);
    }

    const AccountRef crown = AccountRef::crown();
    const auto month = [&](int k) {
        for (std::uint32_t d = 0; d < kDynasties; ++d) {
            const AccountRef who = AccountRef::of(DynastyId(d));
            const Kopecks scale = static_cast<Kopecks>(d + 1) * (k + 1);
            (void)world.post_money(who, LedgerCode::TaxPeasants, 1000 * scale);
            (void)world.post_money(who, LedgerCode::Embezzlement, -100 * scale);
            (void)world.post_money(who, LedgerCode::HoldingIncome, 333 * scale);
            (void)world.post_money(who, LedgerCode::BuildingUpkeep, -250 * scale);
            (void)world.transfer(crown, who, LedgerCode::LoanIssued, LedgerCode::LoanTaken, 5000 * scale);
            (void)world.transfer(who, crown, LedgerCode::QuotaMoney, LedgerCode::QuotaCollected, 70 * scale);
        }
        (void)world.post_money(crown, LedgerCode::Tribute, 90'000 * (k + 1));
    };
    for (int k = 0; k < closed; ++k) {
        month(k);
        REQUIRE(world.close_ledger_month(Date::from_ymd(1703, 2 + k, 1)));
    }
    month(closed);
    (void)world.post_money(AccountRef::of(DynastyId(3)), LedgerCode::Adjustment, -500'000);  // in debt

    for (int i = 0; i < 6; ++i) {
        REQUIRE(world.log_incident(static_cast<IncidentKind>(1 + i % 8),
                                   ProvinceId(static_cast<std::uint32_t>(i)),
                                   DynastyId(static_cast<std::uint32_t>(i) % kDynasties),
                                   i * 10 - 20));
    }

    EconomyState& e = state(world);
    {  // two buildings under construction, on free slots, ordered by (finish date, seq)
        ConstructionQueue& q = e.construction;
        q.province = {ProvinceId(5), ProvinceId(3)};
        q.slot = {1, 4};
        q.building = {3, 5};
        q.payer = {DynastyId(1), DynastyId(3)};
        q.start_date = {Date::from_ymd(1703, 1, 2), Date::from_ymd(1703, 1, 9)};
        q.finish_date = {Date::from_ymd(1703, 6, 1), Date::from_ymd(1703, 7, 1)};
        q.paid_kop = {400'000, 650'000};
        q.seq = {0, 1};
        e.meta.next_construction_seq = 2;
    }
    {
        LoanTable& l = e.loans;
        l.loan_id = {0, 4};
        l.borrower = {DynastyId(1), DynastyId(3)};
        l.principal = {200'000, 80'000};
        l.rate_ppm_year = {80'000, 100'000};
        l.issued = {Date::from_ymd(1703, 1, 1), Date::from_ymd(1703, 1, 5)};
        l.due = {Date::from_ymd(1704, 1, 1), Date::from_ymd(1704, 2, 1)};
        l.interest_carry = {12'345, 999'999};
        l.overdue = {0, 1};
        l.collateral = {ProvinceId(), ProvinceId(2)};
        e.meta.next_loan_id = 5;
    }
    {
        QuotaTable& q = e.quotas;
        q.quota_id = {0, 3};
        q.dynasty = {DynastyId(0), DynastyId(2)};
        q.kind = {static_cast<std::uint8_t>(QuotaKind::Money),
                  static_cast<std::uint8_t>(QuotaKind::Recruits)};
        q.amount = {150'000, 40};
        q.period_start = {Date::from_ymd(1703, 1, 1), Date::from_ymd(1703, 1, 1)};
        q.deadline = {Date::from_ymd(1703, 3, 1), Date::from_ymd(1703, 9, 1)};
        e.meta.next_quota_id = 4;
        QuotaOutcomeRing& o = e.outcomes;
        o.seq = {3, 5, 9};
        o.dynasty = {DynastyId(0), DynastyId(1), DynastyId(2)};
        o.kind = {0, 1, 0};
        o.due = {1000, 50, 7000};
        o.delivered = {1000, 20, 0};
        o.settled_on = {Date::from_ymd(1702, 12, 1), Date::from_ymd(1702, 12, 1), Date::from_ymd(1703, 1, 1)};
        o.flags = {0, kQuotaOutcomeShort, kQuotaOutcomeShort | kQuotaOutcomePenalty};
        e.meta.next_outcome_seq = 10;
    }
    require_valid(world);
    return world;
}

}  // namespace pat::test::economy_fixture

pat::sim::World pat::test::economy_save_world() {
    return economy_fixture::rich_world();
}
