#include "pat/sim/court/office_effects.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/economy/crown_budget.hpp"
#include "pat/sim/economy/forecast.hpp"
#include "pat/sim/economy/modifiers.hpp"
#include "pat/sim/economy/taxes.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

#include "economy_fixture.hpp"
#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::economy;
using pat::core::Fixed32;

namespace {

TaxInput tax_scene(OwnerKind kind) {
    TaxInput input;
    input.owner_kind = kind;
    input.kind = ProvinceKind::City;
    input.size.fill(101);
    input.wealth.fill(Fixed32::from_int(100));
    input.control = Fixed32::from_int(100);
    input.corruption = Fixed32::from_raw(Fixed32::one_raw / 4);
    return input;
}

class Expenses final : public ExpenseSource {
public:
    void collect(const World&, AccountRef, Date, std::vector<ExpenseLine>& out) const override {
        out.push_back({LedgerCode::CourtUpkeep, 101});
        out.push_back({LedgerCode::ArmyUpkeep, 103});
        out.push_back({LedgerCode::GiftsBribes, 109});
        out.push_back({LedgerCode::ChurchDonations, 113});
    }
};

}  // namespace

TEST_CASE("court treasury: income shifts preserve private income and the tax split") {
    const auto& rules = pat::test::default_rules();
    for (const OwnerKind kind : {OwnerKind::Crown, OwnerKind::Dynasty, OwnerKind::Church}) {
        const TaxInput input = tax_scene(kind);
        const auto base = compute_province_income(rules, input, 101);
        CHECK(compute_province_income(rules, input, 101, 0) == base);
        for (const std::int32_t shift : {-1000, -137, 137, 1000}) {
            INFO(static_cast<int>(kind), shift);
            const auto income = compute_province_income(rules, input, 101, shift);
            for (std::size_t g = 0; g < kGroupCount; ++g) {
                const GroupTax& tax = income.group[g];
                CHECK(tax.owner() >= 0);
                CHECK(tax.leak == base.group[g].leak);
                CHECK(tax.gross == tax.owner() + tax.leak + tax.crown);
                if (kind == OwnerKind::Crown) {
                    CHECK(tax.owner() == crown_budget_amount(base.group[g].owner(), shift));
                } else {
                    CHECK(tax.owner() == base.group[g].owner());
                    CHECK(tax.crown == crown_budget_amount(base.group[g].crown, shift));
                }
            }
            CHECK(income.holding == (kind == OwnerKind::Crown ? crown_budget_amount(101, shift) : 101));
        }
    }
    auto anarchy = tax_scene(OwnerKind::Crown);
    anarchy.control = Fixed32{};
    CHECK(compute_province_income(rules, anarchy, 101, 1000).owner_total() == 0);
}

TEST_CASE("court treasury: shifts clamp without overflow and large taxes retain their bounds") {
    CHECK(crown_budget_amount(101, std::numeric_limits<std::int32_t>::min()) == 0);
    CHECK(crown_budget_amount(101, std::numeric_limits<std::int32_t>::max()) == 202);
    CHECK(crown_budget_amount(101, -137) == 87);
    auto rules = pat::test::default_rules();
    rules.tax.head_tax_kop_year.fill(kMaxPostingKop);
    auto input = tax_scene(OwnerKind::Crown);
    input.size.fill(std::numeric_limits<std::uint32_t>::max());
    const auto income = compute_province_income(rules, input, kMaxPostingKop, 1000);
    for (const GroupTax& tax : income.group) {
        CHECK(tax.gross <= kMaxPostingKop);
        CHECK(tax.owner() >= 0);
    }
    CHECK(income.holding == kMaxPostingKop);
}

TEST_CASE("court treasury: forecast and actual postings agree for separate and united accounts") {
    struct OfficeShift {
        std::int32_t shift;
        bool rivalry = false;
    };
    const std::array<OfficeShift, 6> shifts{{{-1000}, {-137}, {0}, {137}, {1000}, {137, true}}};
    CHECK_FALSE(is_expense_source_code(LedgerCode::DowryOut));
    for (const bool united : {false, true}) {
        for (const auto effect : shifts) {
            const auto shift = effect.shift;
            INFO(united, shift, effect.rivalry);
            World world(Date::from_ymd(1703, 5, 1), 389);
            REQUIRE(world.enable_dynasty_mode());
            const DynastyId house = world.create_dynasty(pat::core::StringId(1));
            CharacterInit init;
            init.dynasty = house;
            init.birth_date = Date::from_ymd(1670, 1, 1);
            const CharacterId person = world.create_character(init);
            REQUIRE(person.valid());
            REQUIRE(world.set_dynasty_head(house, person));
            if (effect.rivalry) {
                const auto head = world.create_character(init);
                REQUIRE(head.valid());
                REQUIRE(world.set_dynasty_head(house, head));
                REQUIRE(world.set_feud_level(head, person, FeudLevel::Rivalry, world.today()));
            }
            for (std::uint32_t p = 0; p < 2; ++p) {
                (void)world.create_province(pat::core::StringId(10 + p), house, Fixed32::from_int(1));
            }
            REQUIRE(world.enable_economy(united ? house : DynastyId{}));
            REQUIRE(world.set_province_owner_kind(ProvinceId(0), OwnerKind::Crown));
            auto rules = pat::test::frozen_admin_rules();
            for (std::uint32_t p = 0; p < 2; ++p) {
                REQUIRE(world.set_group_size(ProvinceId(p), Group::Townsfolk, 101));
                world.economy_columns_mut().kind[p] = static_cast<std::uint8_t>(ProvinceKind::City);
                world.economy_columns_mut().slots_total[p] = 1;
                REQUIRE(world.set_slot_building(ProvinceId(p), 0, 1));
                world.economy_columns_mut().capacity[p * kMaxGoods] = Fixed32::from_int(100);
            }
            CourtRules court_rules = CourtRules::defaults();
            bool found = false;
            for (OfficeDef& def : court_rules.offices) {
                if (def.slot == 11) {
                    def.salary_kop = 107;
                    def.crown_income_permille = shift;
                    def.crown_expense_permille = shift;
                    found = true;
                }
            }
            REQUIRE(found);
            court::Office office;
            office.type = 11;
            office.flags = court::kOfficeBySystem;
            office.holder = person;
            office.since = world.today();
            REQUIRE(world.add_court_office(office).has_value());
            auto unshifted = court_rules;
            for (auto& def : unshifted.offices) {
                if (def.slot == 11) {
                    def.crown_income_permille = 0;
                    def.crown_expense_permille = 0;
                }
            }
            const auto effects = court::office_effects(world, court_rules);
            const auto expected = effect.rivalry ? 102 : shift;
            REQUIRE(effects.crown_income_permille == expected);
            REQUIRE(effects.crown_expense_permille == expected);
            const StaticPriceSource prices(rules.production);
            const ExpenseSources sources{std::make_shared<Expenses>()};
            const std::array<AccountRef, 2> accounts{AccountRef::crown(), AccountRef::of(house)};
            std::array<TreasuryForecast, 2> forecasts;
            for (std::size_t a = 0; a < accounts.size(); ++a) {
                forecasts[a] = forecast_treasury(world, rules, prices, sources, accounts[a], &court_rules);
                const auto base = forecast_treasury(world, rules, prices, sources, accounts[a], &unshifted);
                for (const LedgerCode code :
                     {LedgerCode::SalariesOut, LedgerCode::GiftsBribes, LedgerCode::ChurchDonations}) {
                    const auto line = *ledger_index(code);
                    CHECK(forecasts[a].monthly_lines[line] == base.monthly_lines[line]);
                }
                if (shift == 0) {
                    CHECK(forecasts[a] == base);
                }
            }
            for (std::uint32_t p = 0; p < 2; ++p) {
                const ProvinceId province(p);
                // Use the same completed buildings as step_province_production. Freeze the population
                // and wealth at forecast time, before the next month's production changes them.
                const auto modifiers = province_modifiers(world, rules, nullptr, province);
                const auto production =
                    compute_province_production(rules, production_input(world, prices, province, &modifiers));
                (void)step_province_taxes(world, rules, province, production.holding_income_kop, expected);
            }
            REQUIRE(settle_month(world, rules, sources, Date::from_ymd(1703, 6, 1), &court_rules).closed);
            for (std::size_t a = 0; a < accounts.size(); ++a) {
                const auto row = world.resolve_account(accounts[a]);
                REQUIRE(row.has_value());
                for (std::size_t line = 0; line < kLedgerLineCount; ++line) {
                    CHECK(forecasts[a].monthly_lines[line] ==
                          world.economy().accounts.ring_lines(*row, 0)[line]);
                }
                CHECK(forecasts[a].balance[0] == world.economy().accounts.treasury(*row));
            }
            pat::test::require_valid(world);
        }
    }
}
