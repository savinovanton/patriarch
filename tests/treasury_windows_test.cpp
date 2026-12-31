#include "pat/game/tooltip_view.hpp"
#include "pat/game/treasury_orders.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/economy/construction.hpp"
#include "pat/sim/economy/ledger.hpp"
#include "pat/sim/economy/policy.hpp"
#include "pat/ui/treasury_window.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "economy_fixture.hpp"
#include "treasury_windows.hpp"
#include "ui_window_fixture.hpp"

namespace {
using namespace pat;
using namespace sim;
using namespace sim::economy;
using spike::TreasuryWindows;
using ui::TreasuryPage;

struct Fixture {
    EconomyRules rules = test::default_rules();
    World world{Date::from_ymd(1703, 1, 15), 5};
    test::UiWindowFixture<ui::TreasuryWindow> surface{engine::PixelSize{1920, 1080}};
    TreasuryWindows::Snapshot latest, quote, checkpoint_world, submitted_quote;
    std::optional<Command> posted;
    spike::DecisionComplete completion;
    std::size_t submissions = 0;
    unsigned exits = 0;
    bool checkpoint_available = true, projection_available = true, accepts_submission = true;
    std::unique_ptr<TreasuryWindows> windows;

    Fixture() {
        (void)world.create_dynasty(core::StringId(1));
        (void)world.create_province(core::StringId(100), DynastyId(0), core::Fixed32::from_int(1));
        REQUIRE(world.enable_economy());
        bind_policy_levels(world, rules);
        world.economy_columns_mut().slots_total[0] = 3;
        world.set_province_development(ProvinceId(0), 4);
        REQUIRE(world.set_initial_treasury(AccountRef::of(DynastyId(0)), 100'000'000));
        publish_snapshot();
        quote = std::make_shared<const World>(world);
        auto created = TreasuryWindows::create(
            *surface.ui,
            std::filesystem::path(PATRIARCH_SPIKE_UI_DIR),
            test::ui_localizer(),
            {.preview =
                 [this](const World& state, ui::TreasurySelection selection) {
                     const pat::game::EconomyViewOptions options;
                     return pat::game::preview_treasury(
                         {test::ui_localizer(), state, DynastyId(0), rules, options}, selection);
                 },
             .latest = [this] { return latest; },
             .checkpoint =
                 [this] {
                     if (!checkpoint_available)
                         return std::future<RunnerCheckpoint>{};
                     std::promise<RunnerCheckpoint> ready;
                     ready.set_value({checkpoint_world ? checkpoint_world : latest,
                                      {},
                                      projection_available ? quote : TreasuryWindows::Snapshot{}});
                     return ready.get_future();
                 },
             .submit =
                 [this](const Command& command,
                        spike::DecisionComplete receive,
                        const TreasuryWindows::Snapshot& before_orders) {
                     ++submissions;
                     submitted_quote = before_orders;
                     if (!accepts_submission)
                         return false;
                     REQUIRE_FALSE(posted.has_value());
                     posted = command;
                     completion = std::move(receive);
                     return true;
                 },
             .leave = [this] { ++exits; }});
        REQUIRE(created.has_value());
        windows = std::move(created).value();
    }
    void publish_snapshot() { latest = std::make_shared<const World>(world); }
    Rml::ElementDocument* document() const {
        auto* doc = surface.ui->context()->GetDocument("treasury");
        REQUIRE(doc != nullptr);
        return doc;
    }
    Rml::Element* element(const char* id) const {
        auto* item = document()->GetElementById(id);
        REQUIRE_MESSAGE(item != nullptr, "no element #" << id);
        REQUIRE_MESSAGE(item->IsVisible(true), "hidden element #" << id);
        return item;
    }
    void click(const char* id) { surface.click(element(id)); }
    void open(ui::TreasurySelection selection = {}) {
        REQUIRE(windows->open(latest, selection));
        surface.settle();
    }
    void ready() {
        windows->publish(latest);
        surface.settle();
        windows->frame_presented();
        surface.settle();
    }
    void apply_posted() {
        REQUIRE(posted.has_value());
        CommandLog log;
        REQUIRE(process_commands(world, {&*posted, 1}, CommandSource::External, log, nullptr, nullptr, &rules)
                    .applied == 1);
    }
    void deliver(Rejection result = Rejection::None) {
        REQUIRE(completion);
        auto receive = std::move(completion);
        posted.reset();
        publish_snapshot();
        receive({latest, result});
        surface.settle();
    }
    std::string text(const char* id) const { return element(id)->GetInnerRML(); }
};
}  // namespace

TEST_CASE("TreasuryWindows navigation opens a price review and ordinary closure leaves") {
    Fixture f;
    f.open();
    CHECK(f.windows->visible());
    CHECK_FALSE(f.windows->reviewing());
    CHECK_FALSE(f.windows->open(f.latest));
    f.click("treasury-action-2");  // Overview -> policy.
    CHECK(f.text("treasury-heading") == test::ui_localizer().format("ui.treasury.order.policy_title"));
    CHECK_FALSE(f.windows->reviewing());
    auto* choice = f.element("treasury-row-0-4");
    choice->ScrollIntoView();
    f.surface.settle();
    auto* rows = f.element("treasury-rows-0");
    CHECK(choice->GetAbsoluteTop() >= rows->GetAbsoluteTop() - 1);
    CHECK(choice->GetAbsoluteTop() + choice->GetOffsetHeight() <=
          rows->GetAbsoluteTop() + rows->GetClientHeight() + 1);
    f.click("treasury-row-0-4");  // Current level, scope, then tax levels 0, 1 and 2.
    CHECK(f.windows->reviewing());
    CHECK(f.submissions == 0);
    f.click("treasury-close");
    CHECK_FALSE(f.windows->visible());
    CHECK_FALSE(f.document()->IsVisible());
    CHECK(f.exits == 1);
}

TEST_CASE("TreasuryWindows requires a projected checkpoint and a presented quote before confirmation") {
    Fixture f;
    SUBCASE("no checkpoint") {
        f.checkpoint_available = false;
    }
    SUBCASE("checkpoint has no before-orders projection") {
        f.projection_available = false;
    }
    SUBCASE("valid quote has not been presented") {}
    f.open({TreasuryPage::BuildPrice, 0, 1});
    f.click("treasury-action-0");
    CHECK(f.submissions == 0);
    CHECK_FALSE(f.posted.has_value());
    f.windows->publish(f.latest);
    f.surface.settle();
    f.click("treasury-action-0");
    CHECK(f.submissions == 0);
    CHECK_FALSE(f.posted.has_value());
    if (!f.checkpoint_available || !f.projection_available) {
        f.windows->frame_presented();
        f.surface.settle();
        f.click("treasury-action-0");
        CHECK(f.submissions == 0);
    }
}

TEST_CASE("TreasuryWindows accepted real orders return to their page with the latest balance") {
    Fixture f;
    auto selection = ui::TreasurySelection{TreasuryPage::BuildPrice, 0, 1};
    const char* heading = "ui.treasury.order.projects";
    const char* success = "ui.treasury.order.applied_build";
    SUBCASE("build") {}
    SUBCASE("tax") {
        selection = {TreasuryPage::TaxPrice, ui::kNoEstate, 2};
        heading = "ui.treasury.order.policy_title";
        success = "ui.treasury.order.applied_tax";
    }
    SUBCASE("cancel") {
        apply(f.world, {DynastyId(0), cmd::StartConstruction{ProvinceId(0), 1}}, nullptr, &f.rules);
        REQUIRE(f.world.economy().construction.size() == 1);
        selection = {TreasuryPage::CancelPrice, 0, f.world.economy().construction.slot[0]};
        success = "ui.treasury.order.applied_cancel";
        f.publish_snapshot();
        f.quote = std::make_shared<const World>(f.world);
    }
    f.open(selection);
    f.ready();
    f.click("treasury-action-0");
    REQUIRE(f.posted.has_value());
    CHECK(f.submissions == 1);
    CHECK(f.submitted_quote == f.quote);
    CHECK(f.posted->actor == DynastyId(0));
    f.click("treasury-action-0");
    CHECK(f.submissions == 1);
    f.apply_posted();
    f.deliver();
    CHECK(f.windows->visible());
    CHECK_FALSE(f.windows->reviewing());
    CHECK(f.text("treasury-heading") == test::ui_localizer().format(heading));
    CHECK(f.text("treasury-notice").find(test::ui_localizer().format(success)) != std::string::npos);
    CHECK(f.text("treasury-balance") ==
          pat::game::format_money(test::ui_localizer(), f.world.treasury(AccountRef::of(DynastyId(0)))));
    if (selection.page == TreasuryPage::TaxPrice)
        CHECK(dynasty_tax_level(f.world, f.rules, DynastyId(0)) == 2);
    else
        CHECK(f.world.economy().construction.size() == (selection.page == TreasuryPage::BuildPrice ? 1 : 0));
}

TEST_CASE("TreasuryWindows invalid price selections expose no confirmation") {
    Fixture f;
    f.open({TreasuryPage::BuildPrice, 0, 255});
    f.ready();
    CHECK(f.document()->QuerySelector(".btn-primary") == nullptr);
    CHECK_FALSE(f.text("treasury-notice").empty());
    f.click("treasury-action-0");  // Return to projects rather than submit an invalid command.
    CHECK(f.submissions == 0);
    CHECK_FALSE(f.posted.has_value());
}

TEST_CASE("TreasuryWindows changed snapshots require a fresh quote and explicit confirmation") {
    Fixture f;
    f.open({TreasuryPage::BuildPrice, 0, 1});
    f.ready();
    const auto old_quote = f.quote;
    REQUIRE(f.world.post_money(AccountRef::of(DynastyId(0)), LedgerCode::Adjustment, 12345) == 12345);
    f.publish_snapshot();
    f.quote = std::make_shared<const World>(f.world);
    f.click("treasury-action-0");
    CHECK(f.submissions == 0);
    CHECK_FALSE(f.posted.has_value());
    f.ready();
    CHECK(f.submissions == 0);
    CHECK(f.windows->reviewing());
    CHECK(f.text("treasury-balance") ==
          pat::game::format_money(test::ui_localizer(), f.world.treasury(AccountRef::of(DynastyId(0)))));
    f.click("treasury-action-0");
    REQUIRE(f.posted.has_value());
    CHECK(f.submissions == 1);
    CHECK(f.submitted_quote == f.quote);
    CHECK(f.submitted_quote != old_quote);
}

TEST_CASE("TreasuryWindows pending closure preserves one command until its completion") {
    Fixture f;
    f.open({TreasuryPage::BuildPrice, 0, 1});
    f.ready();
    f.click("treasury-action-0");
    REQUIRE(f.posted.has_value());
    f.click("treasury-close");
    CHECK(f.windows->visible());
    CHECK(f.document()->IsVisible());
    CHECK(f.exits == 0);
    CHECK(f.submissions == 1);
    f.apply_posted();
    f.deliver();
    CHECK(f.windows->visible());
    CHECK_FALSE(f.windows->reviewing());
    CHECK(f.submissions == 1);
    f.click("treasury-close");
    CHECK_FALSE(f.windows->visible());
    CHECK(f.exits == 1);
}

TEST_CASE("TreasuryWindows reset invalidates a late completion without reopening the sheet") {
    Fixture f;
    f.open({TreasuryPage::BuildPrice, 0, 1});
    f.ready();
    f.click("treasury-action-0");
    REQUIRE(f.completion);
    auto late = std::move(f.completion);
    f.windows->reset();
    CHECK_FALSE(f.windows->visible());
    f.apply_posted();
    f.publish_snapshot();
    late({f.latest, Rejection::None});
    f.surface.settle();
    CHECK_FALSE(f.windows->visible());
    CHECK_FALSE(f.document()->IsVisible());
    CHECK(f.exits == 0);
    CHECK(f.submissions == 1);
}

TEST_CASE("TreasuryWindows refused submission and runner rejection cannot report acceptance") {
    Fixture f;
    f.open({TreasuryPage::BuildPrice, 0, 1});
    f.ready();
    SUBCASE("submission unavailable") {
        f.accepts_submission = false;
        f.click("treasury-action-0");
        CHECK_FALSE(f.posted.has_value());
    }
    SUBCASE("runner rejected") {
        f.click("treasury-action-0");
        REQUIRE(f.posted.has_value());
        f.deliver(Rejection::InvalidState);
    }
    CHECK(f.submissions == 1);
    CHECK(f.world.economy().construction.size() == 0);
    CHECK(f.text("treasury-notice").find(test::ui_localizer().format("ui.treasury.order.applied_build")) ==
          std::string::npos);
    f.windows->publish(f.latest);
    f.windows->frame_presented();
    f.surface.settle();
    CHECK(f.submissions == 1);
}
