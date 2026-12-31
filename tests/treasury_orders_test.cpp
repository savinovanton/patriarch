#include "pat/game/province_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/treasury_orders.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/economy/construction.hpp"
#include "pat/sim/economy/ledger.hpp"
#include "pat/sim/economy/policy.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <variant>

#include "economy_fixture.hpp"
#include "ui_loc_fixture.hpp"

namespace {
using namespace pat;
using namespace sim;
using namespace sim::economy;
using ui::TreasuryAction;
using ui::TreasuryPage;

struct TreasuryFixture {
    EconomyRules rules = test::default_rules();
    World world{Date::from_ymd(1703, 1, 15), 5};
    pat::game::EconomyViewOptions options;
    const loc::Localizer& strings = test::ui_localizer();
    DynastyId actor{0};

    TreasuryFixture() {
        (void)world.create_dynasty(core::StringId(1));
        (void)world.create_dynasty(core::StringId(2));
        for (std::uint32_t p = 0; p < 4; ++p) {
            (void)world.create_province(
                core::StringId(100 + p), DynastyId(p == 2 ? 1 : 0), core::Fixed32::from_int(1));
        }
        REQUIRE(world.enable_economy());
        bind_policy_levels(world, rules);
        for (std::uint32_t p = 0; p < 4; ++p) {
            world.economy_columns_mut().slots_total[p] = 3;
            world.set_province_development(ProvinceId(p), 4);
            (void)world.set_group_size(ProvinceId(p), Group::Peasants, 8000);
        }
        REQUIRE(world.set_initial_treasury(AccountRef::of(actor), 100'000'000));
        options.province_name = [](ProvinceId province) {
            return "Estate " + std::to_string(province.index());
        };
        options.dynasty_name = [](DynastyId dynasty) { return "House " + std::to_string(dynasty.index()); };
    }

    pat::game::TreasuryPreview
    preview(TreasuryPage page, std::uint32_t province = ui::kNoEstate, std::uint8_t option = 0) const {
        return pat::game::preview_treasury({strings, world, actor, rules, options}, {page, province, option});
    }
    Kopecks balance() const { return world.treasury(AccountRef::of(DynastyId(0))); }
    void execute(const Command& command) {
        CommandLog log;
        REQUIRE(process_commands(world, {&command, 1}, CommandSource::External, log, nullptr, nullptr, &rules)
                    .applied == 1);
        REQUIRE(log.size() == 1);
        CHECK(log.entries().front().accepted());
    }
    void execute(const pat::game::TreasuryPreview& quote) {
        REQUIRE(quote.command.has_value());
        CHECK(std::ranges::any_of(quote.view.actions, [](const auto& action) {
            return action.link.action == TreasuryAction::Confirm && action.denial.empty();
        }));
        execute(*quote.command);
    }
};

bool contains(const ui::TreasurySection& section, std::string_view text) {
    return std::ranges::any_of(section.rows, [text](const auto& row) { return row.text == text; });
}

std::string value(const loc::Localizer& strings, std::string_view suffix, std::string amount) {
    return strings.format("ui.treasury.order." + std::string(suffix), {loc::Arg("value", std::move(amount))});
}

void no_confirmation(const pat::game::TreasuryPreview& quote) {
    CHECK_FALSE(quote.command.has_value());
    CHECK_FALSE(std::ranges::any_of(quote.view.actions, [](const auto& action) {
        return action.link.action == TreasuryAction::Confirm;
    }));
}

void localized(const ui::TreasuryView& view) {
    const auto check = [](const std::string& text) { CHECK(text.find("[[") == std::string::npos); };
    check(view.title);
    check(view.subtitle);
    check(view.balance_label);
    check(view.balance);
    check(view.notice);
    for (const auto& section : view.sections) {
        check(section.title);
        for (const auto& row : section.rows) {
            check(row.text);
            check(row.denial);
        }
    }
    for (const auto& action : view.actions)
        check(action.text);
}
}  // namespace

TEST_CASE_FIXTURE(TreasuryFixture,
                  "treasury orders: recorded income and expense stay separate from forecast") {
    REQUIRE(world.post_money(AccountRef::of(actor), LedgerCode::GrantsIn, 12345) == 12345);
    REQUIRE(world.post_money(AccountRef::of(actor), LedgerCode::CourtUpkeep, -2345) == -2345);
    const auto hash = world.compute_hash();
    const auto snapshot = pat::game::treasury_snapshot(strings, world, AccountRef::of(actor), rules, options);
    const auto overview = preview(TreasuryPage::Overview);
    no_confirmation(overview);
    CHECK(overview.view.balance == pat::game::format_money(strings, balance()));
    CHECK(contains(overview.view.sections[0],
                   value(strings, "posted_income", pat::game::format_money(strings, 12345, true))));
    CHECK(contains(overview.view.sections[0],
                   value(strings, "posted_expenses", pat::game::format_money(strings, -2345, true))));
    CHECK(contains(overview.view.sections[1],
                   value(strings,
                         "monthly",
                         pat::game::format_money(strings, snapshot.projected_monthly_net.value, true))));
    CHECK(contains(overview.view.sections[1], strings.format("ui.treasury.order.forecast_note")));
    CHECK(contains(overview.view.sections[2], strings.format("ui.treasury.order.no_history")));
    for (const bool income : {true, false}) {
        const auto quote = preview(income ? TreasuryPage::Income : TreasuryPage::Expenses);
        no_confirmation(quote);
        for (const auto& line : snapshot.current.lines) {
            const auto rendered =
                line.name + ": " + pat::game::format_money(strings, line.amount.value, true);
            CHECK(contains(quote.view.sections[0], rendered) ==
                  (income ? line.amount.value > 0 : line.amount.value < 0));
        }
        CHECK(quote.view.sections[2].title == strings.format("ui.treasury.order.forecast"));
    }
    CHECK(world.compute_hash() == hash);
}

TEST_CASE_FIXTURE(TreasuryFixture,
                  "treasury orders: tax command changes the house and preserves provincial overrides") {
    world.economy_columns_mut().tax_policy[1] = 0;
    const auto foreign = effective_tax_level(world, rules, ProvinceId(2));
    const auto before = balance();
    const auto hash = world.compute_hash();
    const auto policy = preview(TreasuryPage::Policy);
    REQUIRE(policy.view.sections[0].rows.size() == static_cast<std::size_t>(rules.tax.level_count) + 2);
    const auto quote = preview(TreasuryPage::TaxPrice, ui::kNoEstate, 2);
    REQUIRE(quote.command.has_value());
    CHECK(quote.command->actor == actor);
    CHECK(std::get<cmd::SetTaxPolicy>(quote.command->payload) == cmd::SetTaxPolicy{actor, 2});
    CHECK(contains(quote.view.sections[0], strings.format("ui.treasury.order.scope")));
    CHECK(contains(quote.view.sections[2], strings.format("ui.treasury.order.override")));
    CHECK(world.compute_hash() == hash);
    execute(quote);
    CHECK(dynasty_tax_level(world, rules, actor) == 2);
    CHECK(effective_tax_level(world, rules, ProvinceId(0)) == 2);
    CHECK(effective_tax_level(world, rules, ProvinceId(3)) == 2);
    CHECK(effective_tax_level(world, rules, ProvinceId(1)) == 0);
    CHECK(effective_tax_level(world, rules, ProvinceId(2)) == foreign);
    CHECK(balance() == before);
    Command forged = *quote.command;
    forged.actor = DynastyId(1);
    CHECK_FALSE(validate(world, forged, nullptr, &rules));
}

TEST_CASE_FIXTURE(
    TreasuryFixture,
    "treasury orders: projects offer only owned estates even when foreign construction is allowed") {
    rules.build_foreign_allowed = true;
    const auto inspector = [&](ProvinceId province, DynastyId manager) {
        return pat::game::province_snapshot(strings, world, province, rules, options, manager);
    };
    const auto own = inspector(ProvinceId(0), actor);
    CHECK(own.manage_available);
    REQUIRE_FALSE(own.manage_explanation.lines.empty());
    CHECK(own.manage_explanation.lines.front() == strings.format("ui.treasury.order.manage"));
    CHECK_FALSE(inspector(ProvinceId(0), {}).manage_available);
    CHECK_FALSE(inspector(ProvinceId(2), actor).manage_available);
    CHECK_FALSE(inspector(ProvinceId{}, actor).manage_available);
    const auto projects = preview(TreasuryPage::Projects);
    REQUIRE(projects.view.sections[0].rows.size() == 3);
    CHECK(projects.view.selection.province == 0);
    for (const auto& row : projects.view.sections[0].rows) {
        CHECK(row.link.action == TreasuryAction::Navigate);
        CHECK(row.link.destination.province != 2);
        CHECK(row.link.destination.province < 4);
    }
    for (const auto page : {TreasuryPage::Projects, TreasuryPage::BuildPrice, TreasuryPage::CancelPrice}) {
        const auto foreign = preview(page, 2, 1);
        no_confirmation(foreign);
        CHECK(foreign.view.notice == strings.format("ui.treasury.order.not_owned"));
    }
    REQUIRE(world.set_province_owner_kind(ProvinceId(0), OwnerKind::Church));
    no_confirmation(preview(TreasuryPage::BuildPrice, 0, 1));
}

TEST_CASE_FIXTURE(
    TreasuryFixture,
    "treasury orders: approved construction charges quoted cost and reserves the offered slot") {
    const auto check = check_start_construction(world, rules, actor, ProvinceId(0), 1);
    REQUIRE(check.ok());
    const auto opening = balance();
    const auto quote = preview(TreasuryPage::BuildPrice, 0, 1);
    REQUIRE(quote.command.has_value());
    CHECK(std::get<cmd::StartConstruction>(quote.command->payload) ==
          cmd::StartConstruction{ProvinceId(0), 1});
    CHECK(contains(quote.view.sections[1],
                   value(strings, "charged", pat::game::format_money(strings, check.cost_kop))));
    CHECK(contains(quote.view.sections[1],
                   value(strings, "remainder", pat::game::format_money(strings, opening - check.cost_kop))));
    execute(quote);
    REQUIRE(world.economy().construction.size() == 1);
    CHECK(world.economy().construction.slot[0] == check.slot);
    CHECK(world.economy().construction.paid_kop[0] == check.cost_kop);
    CHECK(balance() == opening - check.cost_kop);
    CHECK(free_slot(world, ProvinceId(0)) != check.slot);
}

TEST_CASE_FIXTURE(
    TreasuryFixture,
    "treasury orders: cancellation refunds paid cost and changes identity after same-slot replacement") {
    execute(preview(TreasuryPage::BuildPrice, 0, 1));
    const auto paid = world.economy().construction.paid_kop[0];
    const auto slot = world.economy().construction.slot[0];
    const auto sequence = world.economy().construction.seq[0];
    // Current catalogue prices must never replace the cost actually paid for this order.
    rules.buildings.defs[0].cost_kop += 12345;
    const auto expected = cancel_refund(rules.buildings, paid);
    const auto before = balance();
    const auto quote = preview(TreasuryPage::CancelPrice, 0, slot);
    REQUIRE(quote.command.has_value());
    CHECK(contains(quote.view.sections[0], value(strings, "order_number", std::to_string(sequence))));
    CHECK(contains(quote.view.sections[1], value(strings, "paid", pat::game::format_money(strings, paid))));
    CHECK(contains(quote.view.sections[1],
                   value(strings, "credited", pat::game::format_money(strings, expected))));
    Command forged = *quote.command;
    forged.actor = DynastyId(1);
    CHECK_FALSE(validate(world, forged, nullptr, &rules));
    execute(quote);
    CHECK(world.economy().construction.size() == 0);
    CHECK(balance() == before + expected);
    CHECK(free_slot(world, ProvinceId(0)) == slot);
    no_confirmation(preview(TreasuryPage::CancelPrice, 0, slot));
    CHECK_FALSE(validate(world, *quote.command, nullptr, &rules));
    execute(preview(TreasuryPage::BuildPrice, 0, 1));
    REQUIRE(world.economy().construction.slot[0] == slot);
    CHECK(world.economy().construction.seq[0] != sequence);
    const auto replacement = preview(TreasuryPage::CancelPrice, 0, slot);
    REQUIRE(replacement.command.has_value());
    CHECK(replacement.view != quote.view);
    CHECK(replacement.view.sections[0] != quote.view.sections[0]);
    CHECK(contains(
        replacement.view.sections[1],
        value(strings, "paid", pat::game::format_money(strings, world.economy().construction.paid_kop[0]))));
}

TEST_CASE_FIXTURE(TreasuryFixture,
                  "treasury orders: insufficient funds and stale ownership remove confirmation") {
    const auto quote = preview(TreasuryPage::BuildPrice, 0, 1);
    REQUIRE(quote.command.has_value());
    REQUIRE(world.post_money(AccountRef::of(actor), LedgerCode::Adjustment, -balance()) < 0);
    const auto denied = preview(TreasuryPage::BuildPrice, 0, 1);
    no_confirmation(denied);
    CHECK(denied.view.notice == strings.format("ui.treasury.order.refusal.r11"));
    CHECK_FALSE(validate(world, *quote.command, nullptr, &rules));
    const auto projects = preview(TreasuryPage::Projects, 0);
    REQUIRE_FALSE(projects.view.sections[1].rows.empty());
    CHECK(projects.view.sections[1].rows.front().link.action == TreasuryAction::None);
    CHECK_FALSE(projects.view.sections[1].rows.front().denial.empty());
    world.set_province_owner(ProvinceId(0), DynastyId(1));
    no_confirmation(preview(TreasuryPage::BuildPrice, 0, 1));
}

TEST_CASE_FIXTURE(TreasuryFixture,
                  "treasury orders: invalid actors and selection bounds cannot emit commands") {
    for (const auto page : {TreasuryPage::Overview,
                            TreasuryPage::TaxPrice,
                            TreasuryPage::BuildPrice,
                            TreasuryPage::CancelPrice}) {
        for (const auto invalid : {DynastyId{}, DynastyId(900)}) {
            actor = invalid;
            const auto quote = preview(page, 0, 1);
            no_confirmation(quote);
            CHECK(quote.view.notice == strings.format("ui.treasury.order.unavailable"));
        }
    }
    actor = DynastyId(0);
    no_confirmation(preview(TreasuryPage::TaxPrice, ui::kNoEstate, 255));
    no_confirmation(preview(TreasuryPage::BuildPrice, 0, 255));
    no_confirmation(preview(TreasuryPage::BuildPrice, 900, 1));
    no_confirmation(preview(TreasuryPage::CancelPrice, 0, 255));
    no_confirmation(preview(static_cast<TreasuryPage>(255)));
    World plain{Date::from_ymd(1703, 1, 15), 5};
    (void)plain.create_dynasty(core::StringId(1));
    no_confirmation(
        pat::game::preview_treasury({strings, plain, actor, rules, options}, {TreasuryPage::TaxPrice}));
}

TEST_CASE_FIXTURE(TreasuryFixture, "treasury orders: all pages and refusals resolve in Russian and English") {
    auto both = test::load_alpha_localizer();
    execute(preview(TreasuryPage::BuildPrice, 0, 1));
    for (const auto* language : {"ru", "en"}) {
        const std::string_view chain[]{language};
        both.set_chain(chain);
        for (const auto page : {TreasuryPage::Overview,
                                TreasuryPage::Income,
                                TreasuryPage::Expenses,
                                TreasuryPage::Policy,
                                TreasuryPage::TaxPrice,
                                TreasuryPage::Projects,
                                TreasuryPage::BuildPrice,
                                TreasuryPage::CancelPrice}) {
            const auto option = static_cast<std::uint8_t>(page == TreasuryPage::CancelPrice ? 0 : 1);
            localized(
                pat::game::preview_treasury({both, world, actor, rules, options}, {page, 0, option}).view);
        }
        for (unsigned reason = 1; reason <= static_cast<unsigned>(ConstructionRefusal::NotPayer); ++reason) {
            const auto text = both.format("ui.treasury.order.refusal.r" + std::to_string(reason));
            CHECK_FALSE(text.empty());
            CHECK(text.find("[[") == std::string::npos);
        }
    }
}
