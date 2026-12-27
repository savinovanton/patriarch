#include "pat/game/hud_view.hpp"

#include "pat/core/assert.hpp"
#include "pat/game/house_standing.hpp"
#include "pat/game/marriage_search.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/economy/modifiers.hpp"
#include "pat/sim/economy/production.hpp"
#include "pat/sim/economy/tables.hpp"
#include "pat/sim/game/query.hpp"

#include <algorithm>
#include <cstddef>
#include <ranges>
#include <string_view>
#include <utility>

namespace pat::game {
namespace {

using sim::economy::AccountRef;
using sim::economy::AccountTable;
using sim::economy::Kopecks;

[[nodiscard]] bool ends_with(const std::string& text, std::string_view suffix) {
    return text.size() >= suffix.size() &&
           text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

/// The block of the top bar with `key`; the placeholder snapshot always has treasury and militia.
[[nodiscard]] ui::HudResource& resource_of(ui::HudSnapshot& hud, std::string_view key) {
    const auto it = std::ranges::find(hud.resources, key, &ui::HudResource::key);
    PAT_ASSERT(it != hud.resources.end(), "the placeholder HUD lacks a resource");
    return *it;
}

[[nodiscard]] const char* influence_reason_key(sim::InfluenceReason reason) {
    using Reason = sim::InfluenceReason;
    using Entry = ui::InfluenceEntry;
    switch (reason) {
        case Reason::Start:
            return Entry::kStart;
        case Reason::Monthly:
            return Entry::kMonthly;
        case Reason::MediationSoften:
        case Reason::MediationReconcile:
            return Entry::kMediation;
        case Reason::GiftToMember:
            return Entry::kGift;
        case Reason::Scenario:
            return Entry::kScenario;
        case Reason::PetitionPush:
            return Entry::kPetition;
        case Reason::PortfolioOrder:
            return Entry::kOrder;
        case Reason::Event:
            return Entry::kEvent;
    }
    return "ui.explain.unknown_term";
}

[[nodiscard]] std::int64_t rounded_points(std::int32_t hundredths) {
    return core::Fixed32::from_ratio(hundredths, 100).round_int();
}

void prestige_view(ui::HudResource& prestige,
                   const sim::World& world,
                   sim::DynastyId player,
                   const sim::MarriageRules& marriage,
                   const loc::Localizer* loc) {
    const auto& houses = world.dynasties();
    prestige.value = houses.prestige[player.index()].to_int();
    prestige.note = ui::HudNote::Delta;
    core::Fixed32 sum{};
    ui::Explanation changes;
    for (const auto& change : world.standing_changes(player) | std::views::reverse) {
        const auto age = world.today() - change.date;
        if (change.metric != sim::StandingMetric::Prestige || age < 0 || age >= 30) {
            continue;
        }
        sum += change.delta;
        if (loc && changes.terms.size() < 5) {
            changes.terms.emplace_back(
                format_date(*loc, change.date),
                format_breakdown_value(*loc, sim::economy::Unit::Points, change.delta.raw(), true),
                std::string{},
                std::vector<ui::Explanation>{});
        }
    }
    prestige.delta = sum.round_int();
    if (loc) {
        const auto honor = houses.honor[player.index()];
        auto& tip = prestige.tip;
        tip.label = loc->format("ui.res.prestige");
        tip.value = format_decimal(*loc, prestige.value, 0);
        tip.note = loc->format("ui.hud.prestige.honor",
                               {loc::Arg("honor", format_decimal(*loc, honor, 0)),
                                loc::Arg("rank", loc->format(honor_rank_key(marriage, honor)))});
        if (!changes.terms.empty()) {
            changes.label = loc->format("ui.hud.prestige.changes");
            changes.value = format_breakdown_value(*loc, sim::economy::Unit::Points, sum.raw(), true);
            tip.terms.push_back(std::move(changes));
        }
    }
}

void influence_history(ui::HudSnapshot& hud,
                       ui::Explanation& tip,
                       const sim::World& world,
                       sim::DynastyId player,
                       const loc::Localizer* loc) {
    ui::Explanation spending;
    for (const auto& entry : world.influence_state().log | std::views::reverse) {
        if (entry.dynasty != player) {
            continue;
        }
        const bool expense = entry.delta_x100 < 0;
        const auto* key = influence_reason_key(entry.reason);
        const auto amount = loc ? format_decimal(*loc, entry.delta_x100, 2, true) : std::string{};
        if (hud.influence_history.size() < ui::InfluenceEntry::kHistoryLimit) {
            hud.influence_history.push_back({entry.date.ymd().day,
                                             month_localization_key(entry.date),
                                             key,
                                             rounded_points(entry.delta_x100),
                                             amount,
                                             expense});
        }
        if (loc && expense && spending.terms.size() < 5) {
            spending.terms.emplace_back(
                loc->format(key), amount, std::string{}, std::vector<ui::Explanation>{});
        }
        if (hud.influence_history.size() == ui::InfluenceEntry::kHistoryLimit &&
            (!loc || spending.terms.size() == 5)) {
            break;
        }
    }
    if (loc && !spending.terms.empty()) {
        spending.label = loc->format("ui.hud.influence.recent_spending");
        tip.terms.push_back(std::move(spending));
    }
}

void influence_view(ui::HudSnapshot& hud,
                    const sim::World& world,
                    sim::DynastyId player,
                    const sim::MarriageRules& marriage,
                    const HudOptions& options) {
    auto& influence = resource_of(hud, "influence");
    const auto* loc = options.loc;
    const auto balance = world.influence_x100(player);
    const auto& log = world.influence_state().log;
    influence.ready = options.influence || balance > 0 ||
                      std::ranges::find(log, player, &sim::InfluenceLogEntry::dynasty) != log.end();
    influence.value = balance / 100;
    influence.delta = 0;
    influence.note = ui::HudNote::Delta;
    if (!influence.ready) {
        return;
    }
    if (balance == 0) {
        hud.influence_notice = ui::InfluenceNotice::Empty;
    }
    auto& tip = influence.tip;
    if (options.influence) {
        sim::economy::Breakdown breakdown;
        const auto income =
            sim::influence_income(world, *options.influence, marriage, player, loc ? &breakdown : nullptr);
        influence.delta = rounded_points(income.delta_x100);
        if (balance > 0 && income.lost_x100 > 0) {
            hud.influence_notice = ui::InfluenceNotice::NearLimit;
        }
        if (loc) {
            BreakdownTooltip format;
            format.total_label_key = "influence.term.code_15300";
            format.signed_total = true;
            format.wide = true;
            tip = breakdown_explanation(*loc, breakdown, format);
            const auto cap = sim::influence_cap(world, *options.influence, marriage, player);
            tip.lines.push_back(loc->format("ui.hud.influence.cap_loss",
                                            {loc::Arg("cap", format_decimal(*loc, cap, 2)),
                                             loc::Arg("lost", format_decimal(*loc, income.lost_x100, 2))}));
        }
    }
    if (loc) {
        hud.influence_balance = format_decimal(*loc, balance, 2);
        tip.label = loc->format("ui.res.influence") + " " + hud.influence_balance;
        tip.note = loc->format("ui.hud.influence.weight");
        if (world.crisis().realm.enabled) {
            tip.lines.push_back(
                loc->format("ui.hud.influence.suspicion",
                            {loc::Arg("n", format_decimal(*loc, world.crisis_suspicion_x100(player), 2))}));
        }
    }
    influence_history(hud, tip, world, player, loc);
}

void dynasty_view(ui::HudSnapshot& hud,
                  const sim::World& world,
                  sim::DynastyId player,
                  const HudOptions& options) {
    static const auto defaults = sim::MarriageRules::defaults();
    const auto& marriage = options.marriage ? *options.marriage : defaults;
    if (sim::game::player_dynasty(world) == player) {
        if (const auto founder = solitary_founder(world); founder.valid()) {
            hud.founder_risk = {true, founder.value(), can_search_marriage(world, marriage, founder)};
        }
    }
    prestige_view(resource_of(hud, "prestige"), world, player, marriage, options.loc);
    influence_view(hud, world, player, marriage, options);
    auto& piety = resource_of(hud, "piety");
    piety.ready = false;
    piety.note = ui::HudNote::Caption;
    if (options.loc) {
        piety.tip.label = options.loc->format("ui.res.piety");
        piety.tip.note = options.loc->format("ui.hud.piety_hint");
    }
    auto& suspicion = resource_of(hud, "suspicion");
    suspicion.ready = world.crisis().realm.enabled != 0;
    const auto* row = world.crisis_suspicion_row(player);
    suspicion.value = row ? row->value_x100 / 100 : 0;
    if (suspicion.ready && row && row->band >= 1) {
        hud.alerts.push_back({ui::HudAlert::kSuspicion, ui::AlertTone::Attention});
    }
    if (world.dynasties().unity[player.index()] < core::Fixed32::from_int(30)) {
        hud.alerts.push_back({ui::HudAlert::kDiscord, ui::AlertTone::Danger});
    }
}

/// Change of the granaries of the player's provinces over one month at the current rates, in raw Fixed32.
[[nodiscard]] std::int64_t monthly_grain_change_raw(const sim::World& world,
                                                    sim::DynastyId player,
                                                    const sim::economy::EconomyRules& rules) {
    const sim::economy::StaticPriceSource prices(rules.production);
    std::int64_t change = 0;
    for (const sim::ProvinceId province : world.provinces_of(player)) {
        const sim::economy::ProvinceModifiers modifiers =
            sim::economy::province_modifiers(world, rules, nullptr, province);
        const sim::economy::ProvinceProduction month = sim::economy::compute_province_production(
            rules, sim::economy::production_input(world, prices, province, &modifiers));
        change += static_cast<std::int64_t>(month.new_grain_stock.raw()) -
                  static_cast<std::int64_t>(world.economy().provinces.grain_stock[province.index()].raw());
    }
    return change;
}

}  // namespace

std::int64_t kopecks_to_roubles(Kopecks amount) noexcept {
    return amount / sim::economy::kKopecksPerRouble;
}

std::string clan_genitive(const std::string& clan) {
    // A trailing number of a repeated name ("Стрешневы 2") stays as it is.
    std::string head = clan;
    std::string tail;
    const std::size_t space = clan.rfind(' ');
    if (space != std::string::npos) {
        head = clan.substr(0, space);
        tail = clan.substr(space);
    }
    if (ends_with(head, "ие")) {
        head.replace(head.size() - 4, 4, "их");
    } else if (ends_with(head, "ы")) {
        head.replace(head.size() - 2, 2, "ых");
    }
    return head + tail;
}

sim::DynastyId first_owner(const sim::World& world) {
    const sim::ProvinceTable& table = world.provinces();
    for (std::size_t i = 0; i < table.size(); ++i) {
        if (table.owner[i].valid()) {
            return table.owner[i];
        }
    }
    return {};
}

ui::HudSnapshot make_hud(const sim::World& world, sim::DynastyId player, const HudOptions& options) {
    ui::HudSnapshot hud = ui::make_test_hud();
    if (!player.valid() || !world.exists(player)) {
        return hud;
    }
    if (world.dynasty_mode()) {
        hud.house = clan_genitive(dynasty_name(player));
        dynasty_view(hud, world, player, options);
        // Keep unavailable economy fields quiet in scenarios that only simulate a dynasty.
        resource_of(hud, "treasury").ready = false;
        resource_of(hud, "militia").ready = false;
    }
    if (!world.economy_present()) {
        return hud;
    }
    const auto row = world.resolve_account(AccountRef::of(player));
    if (!row) {
        return hud;
    }
    const sim::economy::EconomyState& economy = world.economy();
    hud.house = clan_genitive(dynasty_name(player));

    // Treasury: the balance and the net of the last closed month (the sum of its statement lines).
    ui::HudResource& treasury = resource_of(hud, "treasury");
    const auto balance = economy.accounts.treasury(*row);
    treasury.ready = true;
    treasury.value = kopecks_to_roubles(balance);
    if (balance < 0) {
        hud.alerts.push_back({ui::HudAlert::kDebt, ui::AlertTone::Danger});
    }
    treasury.delta = economy.meta.closed_months > 0
                         ? kopecks_to_roubles(AccountTable::sum(economy.accounts.ring_lines(*row, 0)))
                         : 0;
    treasury.note = ui::HudNote::Delta;

    // Provinces of the house: holdings, granaries and the recruit pools.
    std::int64_t grain_raw = 0;
    std::int64_t pools = 0;
    hud.holdings.clear();
    for (const sim::ProvinceId province : world.provinces_of(player)) {
        const std::size_t p = province.index();
        ui::HudHolding holding;
        holding.id = static_cast<std::uint32_t>(p);
        if (options.province_name) {
            holding.name = options.province_name(province);
        }
        holding.population = world.provinces().population[p].to_int();
        hud.holdings.push_back(std::move(holding));
        grain_raw += economy.provinces.grain_stock[p].raw();
        pools += economy.provinces.recruit_pool[p];
    }
    hud.grain.stock = grain_raw / sim::economy::kQuantityOne;
    hud.grain.delta = options.rules != nullptr ? monthly_grain_change_raw(world, player, *options.rules) /
                                                     sim::economy::kQuantityOne
                                               : 0;

    // "Army" until E16: the reserve of recruits, out of what a full conscription would give.
    ui::HudResource& militia = resource_of(hud, "militia");
    const std::int64_t reserve = economy.dynasties.manpower_reserve[player.index()];
    militia.ready = true;
    militia.value = reserve;
    militia.capacity = reserve + pools;
    militia.note = ui::HudNote::Capacity;
    return hud;
}

}  // namespace pat::game
