#include "pat/sim/court/party_weight.hpp"
#include "pat/sim/crisis/agenda.hpp"
#include "pat/sim/crisis/agenda_economy.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>

namespace pat::sim::crisis {
namespace {

std::optional<std::int8_t> agenda_level(const World& world, ProjectKind project) noexcept {
    if (!world.economy_present())
        return std::nullopt;
    const auto* item = agenda_item(world, project);
    return item ? std::optional{item->level} : std::nullopt;
}

class AgendaExpenses final : public economy::ExpenseSource {
public:
    explicit AgendaExpenses(std::shared_ptr<const CrisisRules> rules) : rules_(std::move(rules)) {}

    void collect(const World& world,
                 economy::AccountRef account,
                 Date,
                 std::vector<economy::ExpenseLine>& out) const override {
        if (account.kind != economy::AccountKind::Crown) {
            return;
        }
        const auto append = [&](ProjectKind project, economy::LedgerCode code) {
            if (const auto level = agenda_level(world, project)) {
                const auto amount = project_upkeep(*rules_, project, *level);
                if (amount > 0) {
                    out.push_back({code, amount});
                }
            }
        };
        append(ProjectKind::Purges, economy::LedgerCode::CourtUpkeep);
        append(ProjectKind::War, economy::LedgerCode::ArmyUpkeep);
    }

private:
    std::shared_ptr<const CrisisRules> rules_;
};

}  // namespace

std::shared_ptr<const economy::ExpenseSource>
make_agenda_expense_source(std::shared_ptr<const CrisisRules> rules) {
    return std::make_shared<const AgendaExpenses>(std::move(rules));
}

std::int32_t agenda_crown_tax_shift(const World& world) noexcept {
    return agenda_level(world, ProjectKind::Taxes).value_or(0);
}

void append_annual_agenda_quotas(const World& world,
                                 const CrisisRules& rules,
                                 const CourtRules& court_rules,
                                 std::int8_t tax_level,
                                 std::int8_t war_level,
                                 std::vector<Command>& out) {
    const auto date = world.today();
    const auto& realm = world.crisis().realm;
    if (!realm.enabled || !world.economy_present() || date.month() != 1 || date.day() != 1) {
        return;
    }
    const auto deadline = Date::from_ymd(date.year() + 1, 1, 1);
    if (!is_sane_date(deadline)) {
        return;
    }
    const auto money = project_effect(rules, ProjectKind::Taxes, tax_level, "per_weight_kop");
    const auto recruits = war_level >= 1 && date.year() >= rules.balance.projects_recruit_quota_from_year
                              ? project_effect(rules, ProjectKind::War, war_level, "recruit_quota_mult")
                              : 0;
    const auto& houses = world.dynasties();
    for (std::size_t i = 0; i < houses.size(); ++i) {
        const DynastyId house(static_cast<std::uint32_t>(i));
        if (house == realm.throne_house || !world.exists(house) || world.dynasty_extinct(house)) {
            continue;
        }
        const auto weight = court::party_weight(houses.honor[i], court_rules.balance);
        if (weight <= 0) {
            continue;
        }
        if (money > 0) {
            out.push_back(
                {{}, cmd::SetQuota{house, economy::QuotaKind::Money, weight * money, date, deadline}});
        }
        if (recruits > 0) {
            out.push_back(
                {{}, cmd::SetQuota{house, economy::QuotaKind::Recruits, weight * recruits, date, deadline}});
        }
    }
}

}  // namespace pat::sim::crisis
