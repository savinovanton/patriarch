#include "pat/game/tooltip_view.hpp"
#include "pat/sim/influence_rules.hpp"
#include "pat/sim/relations_rules.hpp"
#include "pat/ui/character_window.hpp"
#include "pat/ui/house_council_window.hpp"

#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <utility>
#include <variant>

#include "relation_dialog.hpp"
#include "ui_window_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat;
using namespace std::chrono_literals;
using Fixture = test::UiWindowFixture<ui::RelationReviewWindow>;
const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";
constexpr auto kConfirm = "relation-review-confirm";
constexpr auto kResult = "relation-review-result";

struct ReviewUi : Fixture {
    ReviewUi() : Fixture("relation_review.rml", kIcons), document(window->document()) {}

    Rml::Element* element(const char* id) const {
        auto* e = document->GetElementById(id);
        REQUIRE_MESSAGE(e != nullptr, id);
        return e;
    }

    void press(const char* id) {
        auto* e = element(id);
        REQUIRE_MESSAGE(e->IsVisible(true), id);
        click(e);
    }

    std::string review_text(const char* id) const { return element(id)->GetInnerRML(); }

    Rml::ElementDocument* document;
};

struct House {
    sim::World world{sim::Date::from_ymd(1703, 5, 20), 757};
    sim::DynastyId actor;
    sim::CharacterId head;
    sim::CharacterId first;
    sim::CharacterId second;

    explicit House(bool treasury = true) {
        REQUIRE(world.enable_dynasty_mode());
        actor = world.create_dynasty({});
        sim::CharacterInit member;
        member.dynasty = actor;
        member.birth_date = sim::Date::from_ymd(1670, 1, 1);
        head = world.create_character(member);
        first = world.create_character(member);
        second = world.create_character(member);
        REQUIRE(world.set_dynasty_head(actor, head));
        if (treasury) {
            REQUIRE(world.enable_economy());
            REQUIRE(world.set_initial_treasury(account(), 100'000));
        }
        test::start_game(world, actor);
    }

    sim::economy::AccountRef account() const { return sim::economy::AccountRef::of(actor); }

    void establish_conflict() {
        REQUIRE(world.add_opinion(first, second, core::Fixed32::from_int(-48), 42));
        REQUIRE(world.add_opinion(second, first, core::Fixed32::from_int(-43), 45));
        REQUIRE(world.set_feud_level(first, second, sim::FeudLevel::Rivalry, world.today()));
        REQUIRE(world.set_feud_level(second, first, sim::FeudLevel::Rivalry, world.today()));
    }
};

ui::FamilyId family(sim::CharacterId id) {
    return ui::FamilyId{id.value()};
}

}  // namespace

TEST_CASE("RelationDialog confirms a cash or influence gift only at the last presented price") {
    bool influence = false;
    SUBCASE("Spend the displayed treasury amount") {}
    SUBCASE("Switch to influence without a treasury") {
        influence = true;
    }
    House house(!influence);
    REQUIRE(house.world.add_influence(house.actor, 1000, sim::InfluenceReason::Start) == 1000);
    sim::SimulationRunner runner(sim::Simulation(std::move(house.world)));
    runner.start();
    auto latest = runner.latest_snapshot();
    const auto opened_on = latest->today();
    const auto& loc = test::ui_localizer();
    const auto money_amount = sim::RelationsRules::defaults().gift.min_kop * 2;
    const auto chosen_amount = influence ? sim::InfluenceRules::defaults().gift_min_x100 * 2 : money_amount;
    const auto payment = influence ? sim::FeudPayment::Influence : sim::FeudPayment::Money;
    const auto selected = influence ? ui::RelationPayment::Influence : ui::RelationPayment::Money;
    ReviewUi form;
    std::promise<sim::RunnerCheckpoint> pause;
    std::future<sim::RunnerDecision> pending;
    spike::DecisionComplete complete;
    int submissions = 0;
    int closes = 0;
    spike::RelationDialog dialog(
        std::move(form.window),
        loc,
        [&] { return runner.installed_rules(); },
        [&] { return latest; },
        [&] { return pause.get_future(); },
        [&](const sim::Command& order,
            spike::DecisionComplete done,
            const spike::DecisionReview::Snapshot& before_orders) {
            ++submissions;
            CHECK(order.actor == house.actor);
            const auto* gift = std::get_if<sim::cmd::GiftToMember>(&order.payload);
            REQUIRE(gift != nullptr);
            CHECK(*gift == sim::cmd::GiftToMember{house.first, payment, chosen_amount});
            REQUIRE(before_orders != nullptr);
            pending = runner.submit_reviewed_decision(order, before_orders);
            complete = std::move(done);
            return pending.valid();
        },
        [&] { ++closes; });

    REQUIRE(dialog.open(family(house.first)));
    form.settle();
    form.press("relation-review-increase");
    const auto displayed_amount = game::format_money(loc, money_amount);
    CHECK(form.review_text("relation-review-amount") == displayed_amount);
    dialog.frame_presented();
    form.press(kConfirm);
    CHECK(submissions == 0);

    runner.step(1);
    REQUIRE(runner.wait_for_ticks(1, 5s));
    auto checkpoint = runner.request_checkpoint(sim::CheckpointKind::OrderReview);
    REQUIRE(checkpoint.valid());
    REQUIRE(checkpoint.wait_for(5s) == std::future_status::ready);
    auto frozen = checkpoint.get();
    REQUIRE(frozen.world != nullptr);
    REQUIRE(frozen.before_orders != nullptr);
    CHECK(frozen.before_orders->today() == opened_on + 2);
    latest = frozen.world;
    CHECK(latest->today() == opened_on + 1);
    const auto frozen_influence = latest->influence_x100(house.actor);
    const auto frozen_treasury = influence ? 0 : latest->treasury(house.account());
    const auto name = form.review_text("relation-review-subject");
    const auto expected = game::relation_decision(loc,
                                                  *frozen.before_orders,
                                                  house.actor,
                                                  family(house.first),
                                                  {},
                                                  {ui::RelationAction::Gift, selected, chosen_amount},
                                                  runner.installed_rules());
    REQUIRE(expected.command.has_value());
    pause.set_value(std::move(frozen));
    dialog.update();
    form.settle();
    CHECK(form.review_text("relation-review-amount") == displayed_amount);
    if (influence) {
        CHECK(form.review_text("relation-review-money-funds") ==
              loc.format("ui.relation_review.treasury_unavailable"));
    }
    form.press(kConfirm);
    CHECK(submissions == 0);

    dialog.frame_presented();
    form.settle();
    if (influence) {
        form.press("relation-review-influence");
        CHECK(form.review_text("relation-review-amount") ==
              form.review_text("relation-review-influence-cost"));
        form.press(kConfirm);
        CHECK(submissions == 0);
        dialog.frame_presented();
        form.settle();
    }
    form.press(kConfirm);
    REQUIRE(submissions == 1);
    REQUIRE(pending.valid());
    form.press(kConfirm);
    form.press("relation-review-cancel");
    form.key(Rml::Input::KI_ESCAPE);
    CHECK(submissions == 1);
    CHECK(closes == 0);
    CHECK(dialog.visible());

    REQUIRE(pending.wait_for(5s) == std::future_status::ready);
    const auto applied = pending.get();
    REQUIRE(applied.outcome == sim::Rejection::None);
    REQUIRE(applied.world != nullptr);
    CHECK(applied.world->today() == opened_on + 2);
    CHECK(applied.world->influence_x100(house.actor) == frozen_influence - (influence ? chosen_amount : 0));
    if (influence) {
        CHECK_FALSE(applied.world->economy_present());
    } else {
        CHECK(applied.world->treasury(house.account()) == frozen_treasury - chosen_amount);
    }
    CHECK(applied.world->get_opinion(house.first, house.head) -
              latest->get_opinion(house.first, house.head) ==
          expected.review.gift.delta_head);
    CHECK(runner.speed() == sim::Speed::Paused);
    latest = applied.world;
    complete(applied);
    form.settle();
    REQUIRE(dialog.visible());
    CHECK(form.review_text(kResult) == game::relation_receipt(loc, expected.review));
    CHECK(form.review_text(kResult).find(name) != std::string::npos);
    form.press("relation-review-cancel");
    CHECK_FALSE(dialog.visible());
    CHECK(closes == 1);
}

TEST_CASE("RelationDialog offers gift and mediation entry points when only influence is available") {
    House house(false);
    house.establish_conflict();
    REQUIRE(house.world.add_influence(house.actor, 1000, sim::InfluenceReason::Start) == 1000);
    const auto world = std::make_shared<const sim::World>(std::move(house.world));
    const auto& loc = test::ui_localizer();
    const std::filesystem::path assets(PATRIARCH_SPIKE_UI_DIR);
    ReviewUi form;
    auto card = ui::CharacterWindow::create(*form.ui, assets / "character.rml", kIcons, loc);
    auto book = ui::HouseCouncilWindow::create(*form.ui, assets / "house_council.rml", kIcons, loc);
    REQUIRE(card.has_value());
    REQUIRE(book.has_value());
    spike::RelationDialog dialog(
        std::move(form.window),
        loc,
        [] { return sim::CommandContent{}; },
        [&] { return world; },
        [] { return std::future<sim::RunnerCheckpoint>{}; },
        [](const sim::Command&, spike::DecisionComplete, const spike::DecisionReview::Snapshot&) {
            return false;
        },
        [] {});
    int entries = 0;
    dialog.connect(*card.value(), *book.value(), [&](ui::FamilyId a, ui::FamilyId b, bool from_book) {
        ++entries;
        CHECK(a == family(house.first));
        if (entries == 1) {
            CHECK_FALSE(b.valid());
        } else {
            CHECK(b == family(house.second));
        }
        CHECK(from_book == (entries == 3));
    });
    const auto click = [&](Rml::ElementDocument* document, const char* id) {
        auto* button = document->GetElementById(id);
        REQUIRE_MESSAGE(button != nullptr, id);
        REQUIRE_MESSAGE(button->IsVisible(true), id);
        form.click(button);
    };

    ui::CharacterSnapshot character;
    character.character_id = family(house.first);
    card.value()->set_snapshot(character);
    dialog.update_card(*card.value(), world, house.first);
    card.value()->show(true);
    card.value()->set_tab("relations");
    form.settle();
    click(card.value()->document(), "relation-gift");
    CHECK(entries == 1);
    click(card.value()->document(), "relation-row-0");
    click(card.value()->document(), "relation-mediate");
    CHECK(entries == 2);

    card.value()->show(false);
    dialog.update_book(*book.value(), world, house.actor);
    book.value()->open(ui::HouseCouncilWindow::Page::Conflicts);
    form.settle();
    click(book.value()->document(), "house-conflict-mediate-0");
    CHECK(entries == 3);
}

TEST_CASE("RelationDialog requires another presented frame after changed terms and rejects stale replies") {
    House house;
    house.establish_conflict();
    std::shared_ptr<const sim::World> latest = std::make_shared<sim::World>(std::move(house.world));
    const auto& loc = test::ui_localizer();
    ReviewUi form;
    std::promise<sim::RunnerCheckpoint> pause;
    spike::DecisionComplete complete;
    bool accept_submission = false;
    int submissions = 0;
    int closes = 0;
    spike::RelationDialog dialog(
        std::move(form.window),
        loc,
        [] { return sim::CommandContent{}; },
        [&] { return latest; },
        [&] {
            pause = std::promise<sim::RunnerCheckpoint>{};
            return pause.get_future();
        },
        [&](const sim::Command& order, spike::DecisionComplete done, const spike::DecisionReview::Snapshot&) {
            ++submissions;
            const auto* mediation = std::get_if<sim::cmd::MediateFeud>(&order.payload);
            REQUIRE(mediation != nullptr);
            CHECK(*mediation ==
                  sim::cmd::MediateFeud{house.second, house.first, sim::FeudMediationMode::Reconcile});
            if (accept_submission) {
                complete = std::move(done);
            }
            return accept_submission;
        },
        [&] { ++closes; });
    const auto present = [&] {
        dialog.frame_presented();
        form.settle();
    };
    const auto open = [&] {
        REQUIRE(dialog.open(family(house.second), family(house.first)));
        pause.set_value({latest, {}});
        dialog.update();
        form.settle();
        form.press("relation-review-reconcile");
    };

    open();
    form.press(kConfirm);
    CHECK(submissions == 0);
    present();
    auto next = std::make_shared<sim::World>(*latest);
    next->advance_day();
    latest = std::move(next);
    form.press(kConfirm);
    CHECK(submissions == 0);
    CHECK(form.review_text(kResult) == loc.format("house.council.changed"));
    form.press(kConfirm);
    CHECK(submissions == 0);

    present();
    form.press(kConfirm);
    CHECK(submissions == 1);
    CHECK(form.review_text(kResult) == loc.format("house.council.not_sent"));
    accept_submission = true;
    present();
    form.press(kConfirm);
    REQUIRE(submissions == 2);
    REQUIRE(static_cast<bool>(complete));
    complete({latest, sim::Rejection::InvalidState});
    form.settle();
    CHECK(form.review_text(kResult) == loc.format("house.council.rejected"));
    form.press(kConfirm);
    CHECK(submissions == 2);

    present();
    form.press(kConfirm);
    REQUIRE(submissions == 3);
    auto previous = std::move(complete);
    dialog.reset();
    CHECK_FALSE(dialog.visible());
    CHECK(closes == 0);
    open();
    present();
    previous({latest, sim::Rejection::None});
    form.settle();
    CHECK(dialog.visible());
    CHECK(closes == 0);
    form.press(kConfirm);
    REQUIRE(submissions == 4);
    complete({latest, sim::Rejection::InvalidState});
    form.settle();
    form.key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(dialog.visible());
    CHECK(closes == 1);
}
