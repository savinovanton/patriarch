#include "pat/game/treasury_orders.hpp"

#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/economy/construction.hpp"
#include "pat/sim/economy/ledger.hpp"
#include "pat/sim/economy/policy.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace pat::game {
namespace {

using loc::Arg;
using namespace sim::economy;
using ui::TreasuryAction;
using ui::TreasuryPage;
using ui::TreasuryRow;
using ui::TreasurySelection;

class Preview {
public:
    Preview(const TreasuryContext& context, TreasurySelection selection) : c(context) {
        out.view.selection = selection;
        out.view.title = text("overview");
        out.view.balance_label = text("balance");
    }

    TreasuryPreview run() {
        if (!c.world.exists(c.actor) || !c.world.economy_present()) {
            out.view.notice = text("unavailable");
            out.view.actions.push_back({text("close"), {TreasuryAction::Close, {}}});
            return std::move(out);
        }
        snapshot = treasury_snapshot(c.loc, c.world, AccountRef::of(c.actor), c.rules, c.options);
        if (!snapshot.available) {
            out.view.notice = text("unavailable");
            return std::move(out);
        }
        out.view.balance = money(snapshot.treasury.value);
        out.view.subtitle = snapshot.owner + " · " + format_date(c.loc, c.world.today());
        switch (out.view.selection.page) {
            case TreasuryPage::Overview:
                overview();
                break;
            case TreasuryPage::Income:
                statement(true);
                break;
            case TreasuryPage::Expenses:
                statement(false);
                break;
            case TreasuryPage::Policy:
                policy(false);
                break;
            case TreasuryPage::TaxPrice:
                policy(true);
                break;
            case TreasuryPage::Projects:
                projects();
                break;
            case TreasuryPage::BuildPrice:
                build_price();
                break;
            case TreasuryPage::CancelPrice:
                cancel_price();
                break;
            default:
                out.view.notice = text("stale");
                back();
                break;
        }
        return std::move(out);
    }

private:
    const TreasuryContext& c;
    TreasuryPreview out;
    ui::TreasurySnapshot snapshot;

    std::string text(std::string_view suffix) const {
        return c.loc.format("ui.treasury.order." + std::string(suffix));
    }
    std::string money(Kopecks value, bool sign = false) const { return format_money(c.loc, value, sign); }
    std::string pair(std::string_view key, std::string value) const {
        return c.loc.format("ui.treasury.order." + std::string(key), {Arg("value", std::move(value))});
    }
    void row(std::size_t section, std::string value) {
        out.view.sections[section].rows.push_back({std::move(value)});
    }
    void heading(std::size_t section, std::string_view key) { out.view.sections[section].title = text(key); }
    TreasuryRow link(std::string label,
                     TreasuryPage page,
                     std::uint32_t province = ui::kNoEstate,
                     std::uint8_t option = 0) const {
        return {std::move(label), {TreasuryAction::Navigate, {page, province, option}}};
    }
    void action(std::string_view key, TreasuryPage page, std::uint32_t province = ui::kNoEstate) {
        out.view.actions.push_back(link(text(key), page, province));
    }
    void back() { action("back", TreasuryPage::Overview); }
    bool owned(sim::ProvinceId province) const { return can_manage_estate(c.world, c.actor, province); }
    std::string province_name(sim::ProvinceId province) const {
        if (c.options.province_name) {
            auto name = c.options.province_name(province);
            if (!name.empty())
                return name;
        }
        return c.loc.format("ui.province.name", {Arg("id", province.index() + 1)});
    }
    std::string building_name(std::uint8_t kind) const {
        const auto* def = find_building(c.rules.buildings, kind);
        return def != nullptr && !def->key.empty()
                   ? c.loc.format(def->key)
                   : c.loc.format("ui.province.building_name", {Arg("id", kind)});
    }
    std::string refusal(ConstructionRefusal reason) const {
        if (reason == ConstructionRefusal::None)
            return {};
        return text("refusal.r" + std::to_string(static_cast<unsigned>(reason)));
    }
    void confirm(sim::Command command) {
        if (!sim::validate(c.world, command, c.options.traits, &c.rules)) {
            out.view.notice = text("stale");
            return;
        }
        out.command = std::move(command);
        out.view.actions.push_back({text("confirm"), {TreasuryAction::Confirm, out.view.selection}});
    }
    bool site() {
        const auto province = sim::ProvinceId(out.view.selection.province);
        if (owned(province))
            return true;
        out.view.notice = text("not_owned");
        action("projects", TreasuryPage::Projects);
        back();
        return false;
    }
    void totals(std::size_t section, const ui::TreasuryMonthSnapshot& month) {
        Kopecks receipts = 0;
        Kopecks payments = 0;
        for (const auto& line : month.lines) {
            if (line.amount.value > 0)
                receipts = saturating_add(receipts, line.amount.value);
            if (line.amount.value < 0)
                payments = saturating_add(payments, line.amount.value);
        }
        row(section, c.loc.format("ui.treasury.opening") + ": " + money(month.opening.value));
        row(section, pair("posted_income", money(receipts, true)));
        row(section, pair("posted_expenses", money(payments, true)));
        row(section, c.loc.format("ui.treasury.net") + ": " + money(month.net.value, true));
        row(section, c.loc.format("ui.treasury.closing") + ": " + money(month.closing.value));
    }
    void forecast(std::size_t section) {
        row(section, pair("monthly", money(snapshot.projected_monthly_net.value, true)));
        row(section, pair("forecast_balance", money(snapshot.projected_balances[0].value)));
        row(section, text("forecast_note"));
    }
    void overview() {
        heading(0, "recorded");
        totals(0, snapshot.current);
        row(0, text("open_note"));
        heading(1, "forecast");
        forecast(1);
        heading(2, "history");
        for (const auto& month : snapshot.history) {
            if (month.available) {
                row(2, month.date + ": " + money(month.net.value, true) + " · " + money(month.closing.value));
            }
        }
        if (out.view.sections[2].rows.empty())
            row(2, text("no_history"));
        row(2, text("statement_note"));
        action("income", TreasuryPage::Income);
        action("expenses", TreasuryPage::Expenses);
        action("policy", TreasuryPage::Policy);
        action("projects", TreasuryPage::Projects);
    }
    void statement(bool income) {
        out.view.title = text(income ? "income_title" : "expenses_title");
        heading(0, income ? "receipts" : "payments");
        for (const auto& line : snapshot.current.lines) {
            if ((income && line.amount.value > 0) || (!income && line.amount.value < 0)) {
                row(0, line.name + ": " + money(line.amount.value, true));
            }
        }
        if (out.view.sections[0].rows.empty())
            row(0, text("no_postings"));
        row(0, text("open_note"));
        heading(1, "reconcile");
        totals(1, snapshot.current);
        heading(2, "forecast");
        for (const auto& line : snapshot.projected_lines) {
            if ((income && line.amount.value > 0) || (!income && line.amount.value < 0)) {
                row(2, line.name + ": " + money(line.amount.value, true));
            }
        }
        row(2, text("forecast_note"));
        back();
        action(income ? "expenses" : "income", income ? TreasuryPage::Expenses : TreasuryPage::Income);
        action("policy", TreasuryPage::Policy);
        action("projects", TreasuryPage::Projects);
    }
    std::string level_name(std::uint8_t level) const {
        if (level < 4)
            return text("level.l" + std::to_string(level));
        return pair("level_number", std::to_string(static_cast<unsigned>(level) + 1));
    }
    void policy(bool price) {
        out.view.title = text(price ? "tax_price" : "policy_title");
        const auto current = dynasty_tax_level(c.world, c.rules, c.actor);
        const auto chosen = out.view.selection.option;
        heading(0, "parameters");
        row(0, pair("current_level", level_name(current)));
        row(0, text("scope"));
        if (!price) {
            const auto count =
                std::clamp(c.rules.tax.level_count, 0, static_cast<int>(c.rules.tax.levels.size()));
            for (int level = 0; level < count; ++level) {
                auto option = static_cast<std::uint8_t>(level);
                auto choice = link(level_name(option), TreasuryPage::TaxPrice, ui::kNoEstate, option);
                if (!sim::validate(c.world,
                                   {c.actor, sim::cmd::SetTaxPolicy{c.actor, option}},
                                   c.options.traits,
                                   &c.rules)) {
                    choice.link = {};
                    choice.denial = text("stale");
                }
                out.view.sections[0].rows.push_back(std::move(choice));
            }
            heading(1, "forecast");
            forecast(1);
            heading(2, "scope_title");
            row(2, text("override"));
            row(2, text("tax_timing"));
            back();
            return;
        }
        if (chosen >= c.rules.tax.level_count || chosen >= c.rules.tax.levels.size() ||
            current >= c.rules.tax.level_count || current >= c.rules.tax.levels.size()) {
            out.view.notice = text("stale");
            action("policy", TreasuryPage::Policy);
            back();
            return;
        }
        const auto& level = c.rules.tax.levels[chosen];
        row(0, pair("chosen_level", level_name(chosen)));
        row(0, pair("tax_factor", format_factor(c.loc, level.tax_permille)));
        heading(1, "population_price");
        for (std::size_t group = 0; group < kGroupCount; ++group) {
            const auto before = c.rules.tax.levels[current].mood_pressure[group];
            const auto after = level.mood_pressure[group];
            row(1,
                c.loc.format("economy.unrest." + std::string(kGroupNames[group])) + ": " +
                    c.loc.format(
                        "ui.treasury.order.pressure",
                        {Arg("before", format_breakdown_value(c.loc, Unit::Points, before.raw(), true)),
                         Arg("after", format_breakdown_value(c.loc, Unit::Points, after.raw(), true))}));
        }
        row(1, text("pressure_note"));
        heading(2, "money_limits");
        row(2, pair("no_tax_charge", money(snapshot.treasury.value)));
        row(2, text("tax_forecast_limit"));
        row(2, text("override"));
        row(2, text("tax_timing"));
        confirm({c.actor, sim::cmd::SetTaxPolicy{c.actor, chosen}});
        action("policy", TreasuryPage::Policy);
        back();
    }
    void projects() {
        out.view.title = text("projects");
        heading(0, "estates");
        for (std::size_t index = 0; index < c.world.provinces().size(); ++index) {
            const auto province = sim::ProvinceId(static_cast<std::uint32_t>(index));
            if (!owned(province))
                continue;
            if (out.view.selection.province == ui::kNoEstate)
                out.view.selection.province = province.value();
            out.view.sections[0].rows.push_back(
                link(province_name(province), TreasuryPage::Projects, province.value()));
        }
        if (out.view.sections[0].rows.empty())
            row(0, text("no_estates"));
        heading(1, "types");
        heading(2, "queue");
        const auto province = sim::ProvinceId(out.view.selection.province);
        if (!owned(province)) {
            out.view.notice = text("not_owned");
            back();
            return;
        }
        out.view.subtitle += " · " + province_name(province);
        const auto count =
            std::clamp(c.rules.buildings.count, 0, static_cast<int>(c.rules.buildings.defs.size()));
        for (int i = 0; i < count; ++i) {
            const auto& def = c.rules.buildings.defs[i];
            const auto check = check_start_construction(c.world, c.rules, c.actor, province, def.slot);
            auto choice = link(building_name(def.slot) + " · " + money(def.cost_kop),
                               TreasuryPage::BuildPrice,
                               province.value(),
                               def.slot);
            if (!check.ok()) {
                choice.link = {};
                choice.denial = refusal(check.refusal);
            }
            out.view.sections[1].rows.push_back(std::move(choice));
        }
        const auto& q = c.world.economy().construction;
        for (std::size_t i = 0; i < q.size(); ++i) {
            if (q.province[i] != province)
                continue;
            auto choice = link(building_name(q.building[i]) + " · " + format_date(c.loc, q.finish_date[i]),
                               TreasuryPage::CancelPrice,
                               province.value(),
                               q.slot[i]);
            const auto denied = check_cancel_construction(c.world, c.actor, province, q.slot[i]);
            if (denied != ConstructionRefusal::None) {
                choice.link = {};
                choice.denial = refusal(denied);
            }
            out.view.sections[2].rows.push_back(std::move(choice));
        }
        if (out.view.sections[2].rows.empty())
            row(2, text("no_queue"));
        row(2, text("queue_note"));
        back();
        action("policy", TreasuryPage::Policy);
    }
    void build_price() {
        out.view.title = text("build_price");
        if (!site())
            return;
        const auto province = sim::ProvinceId(out.view.selection.province);
        const auto kind = out.view.selection.option;
        const auto check = check_start_construction(c.world, c.rules, c.actor, province, kind);
        const auto* def = find_building(c.rules.buildings, kind);
        if (!check.ok() || def == nullptr) {
            out.view.notice = refusal(check.refusal);
            action("projects", TreasuryPage::Projects, province.value());
            back();
            return;
        }
        heading(0, "parameters");
        row(0, province_name(province));
        row(0, building_name(kind));
        row(0, pair("slot", std::to_string(static_cast<unsigned>(check.slot) + 1)));
        row(0, pair("start_date", format_date(c.loc, c.world.today())));
        row(0, pair("finish_date", format_date(c.loc, c.world.today() + def->build_days)));
        row(0, pair("duration", std::to_string(def->build_days)));
        heading(1, "payment");
        const auto applied =
            c.world.preview_money_posting(AccountRef::of(c.actor), LedgerCode::Construction, -check.cost_kop);
        row(1, pair("cost", money(check.cost_kop)));
        row(1, pair("charged", money(-applied)));
        row(1, pair("remainder", money(snapshot.treasury.value + applied)));
        row(1, text("build_charge_note"));
        heading(2, "after_build");
        row(2, pair("upkeep", money(def->upkeep_kop_month)));
        if (!def->desc_key.empty())
            row(2, c.loc.format(def->desc_key));
        row(2, text("upkeep_note"));
        confirm({c.actor, sim::cmd::StartConstruction{province, kind}});
        action("projects", TreasuryPage::Projects, province.value());
        back();
    }
    void cancel_price() {
        out.view.title = text("cancel_price");
        if (!site())
            return;
        const auto province = sim::ProvinceId(out.view.selection.province);
        const auto slot = out.view.selection.option;
        const auto denied = check_cancel_construction(c.world, c.actor, province, slot);
        if (denied != ConstructionRefusal::None) {
            out.view.notice = refusal(denied);
            action("projects", TreasuryPage::Projects, province.value());
            back();
            return;
        }
        const auto& q = c.world.economy().construction;
        for (std::size_t i = 0; i < q.size(); ++i) {
            if (q.province[i] != province || q.slot[i] != slot)
                continue;
            heading(0, "parameters");
            row(0, province_name(province));
            row(0, building_name(q.building[i]));
            row(0, pair("order_number", std::to_string(q.seq[i])));
            row(0, pair("slot", std::to_string(static_cast<unsigned>(slot) + 1)));
            row(0, pair("start_date", format_date(c.loc, q.start_date[i])));
            row(0, pair("finish_date", format_date(c.loc, q.finish_date[i])));
            row(0,
                pair("remaining_days",
                     std::to_string(std::max(0, q.finish_date[i].days() - c.world.today().days()))));
            heading(1, "refund_title");
            const auto refund = cancel_refund(c.rules.buildings, q.paid_kop[i]);
            const auto applied =
                c.world.preview_money_posting(AccountRef::of(c.actor), LedgerCode::Construction, refund);
            row(1, pair("paid", money(q.paid_kop[i])));
            row(1, pair("refund", money(refund)));
            row(1, pair("credited", money(applied)));
            row(1, pair("remainder", money(snapshot.treasury.value + applied)));
            heading(2, "consequences");
            row(2, text("cancel_note"));
            row(2, text("refund_note"));
            confirm({c.actor, sim::cmd::CancelConstruction{province, slot}});
            break;
        }
        action("projects", TreasuryPage::Projects, province.value());
        back();
    }
};
}  // namespace

bool can_manage_estate(const sim::World& world, sim::DynastyId actor, sim::ProvinceId province) noexcept {
    return world.economy_present() && world.exists(actor) && world.exists(province) &&
           world.provinces().owner[province.index()] == actor &&
           world.economy().provinces.owner_kind[province.index()] ==
               static_cast<std::uint8_t>(sim::economy::OwnerKind::Dynasty);
}

TreasuryPreview preview_treasury(const TreasuryContext& context, ui::TreasurySelection selection) {
    return Preview(context, selection).run();
}
}  // namespace pat::game
