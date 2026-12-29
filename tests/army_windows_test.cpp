#include "pat/sim/command_log.hpp"
#include "pat/ui/army_roster_window.hpp"

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "army_battle_fixture.hpp"
#include "army_view_fixture.hpp"
#include "army_windows.hpp"
#include "ui_window_fixture.hpp"

namespace {
using namespace pat;
using spike::ArmyWindows;
using Page = ArmyWindows::Page;
constexpr auto kRoster = "army_roster";
constexpr auto kOrders = "army_window";
constexpr auto kDispatch = "army_dispatch";
constexpr auto kMap = "army_map";

struct Fixture {
    test::army::MovementFixture scene;
    test::UiWindowFixture<ui::ArmyRosterWindow> surface{"army_roster.rml"};
    sim::DynastyId viewer{0};
    ArmyWindows::Snapshot latest, quote, checkpoint_world;
    std::vector<sim::ProvinceId> binding{sim::ProvinceId{},
                                         sim::ProvinceId(0),
                                         sim::ProvinceId(1),
                                         sim::ProvinceId(2),
                                         sim::ProvinceId(3),
                                         sim::ProvinceId(4)};
    std::vector<sim::ProvinceId> focused;
    std::vector<bool> exits;
    std::optional<sim::Command> posted;
    spike::DecisionComplete completion;
    ArmyWindows::Snapshot submitted_quote;
    std::size_t submissions = 0;
    bool checkpoint_available = true, accepts_submission = true;
    std::unique_ptr<ArmyWindows> windows;

    Fixture() {
        surface.window.reset();
        publish_snapshot();
        quote = std::make_shared<const sim::World>(scene.world);
        auto created = ArmyWindows::create(
            *surface.ui,
            std::filesystem::path(PATRIARCH_SPIKE_UI_DIR),
            test::ui_localizer(),
            {.context =
                 [this](const sim::World& world) {
                     return pat::game::ArmyContext{test::ui_localizer(), world, viewer, scene.content()};
                 },
             .latest = [this] { return latest; },
             .checkpoint =
                 [this] {
                     if (!checkpoint_available)
                         return std::future<sim::RunnerCheckpoint>{};
                     std::promise<sim::RunnerCheckpoint> ready;
                     ready.set_value({checkpoint_world ? checkpoint_world : latest, {}, quote});
                     return ready.get_future();
                 },
             .submit =
                 [this](const sim::Command& order,
                        spike::DecisionComplete receive,
                        const ArmyWindows::Snapshot& before_orders) {
                     ++submissions;
                     submitted_quote = before_orders;
                     if (!accepts_submission)
                         return false;
                     REQUIRE_FALSE(posted.has_value());
                     posted = order;
                     completion = std::move(receive);
                     return true;
                 },
             .leave = [this](bool stay_paused) { exits.push_back(stay_paused); },
             .provinces = 5,
             .map_to_world = binding,
             .focus = [this](sim::ProvinceId province) { focused.push_back(province); }});
        REQUIRE(created.has_value());
        windows = std::move(created).value();
    }
    void publish_snapshot() { latest = std::make_shared<const sim::World>(scene.world); }
    Rml::ElementDocument* document(const char* name) const {
        auto* doc = surface.ui->context()->GetDocument(name);
        REQUIRE_MESSAGE(doc != nullptr, "no document " << name);
        return doc;
    }
    Rml::Element* element(const char* doc, const char* id) const {
        auto* item = document(doc)->GetElementById(id);
        REQUIRE_MESSAGE(item != nullptr, "no element #" << id);
        REQUIRE_MESSAGE(item->IsVisible(true), "hidden element #" << id);
        return item;
    }
    void click(const char* doc, const char* id) { surface.click(element(doc, id)); }
    void open(bool urgent = false) {
        REQUIRE(windows->open(latest, urgent));
        surface.settle();
    }
    void inspect() {
        open();
        REQUIRE(windows->page() == Page::Roster);
        click(kRoster, "row-0");
        REQUIRE(windows->page() == Page::Inspector);
    }
    void target(std::uint32_t map_id = 2) {
        inspect();
        click(kRoster, "action-2");
        REQUIRE(windows->map_active());
        windows->pick(map_id);
        surface.settle();
        CHECK(submissions == 0);
    }
    void ready() {
        windows->publish(latest);
        surface.settle();
        windows->frame_presented();
        surface.settle();
    }
    void apply_posted() {
        REQUIRE(posted.has_value());
        sim::CommandLog log;
        REQUIRE(sim::process_commands(
                    scene.world, {&*posted, 1}, sim::CommandSource::External, log, scene.content())
                    .applied == 1);
    }
    void deliver(sim::Rejection result = sim::Rejection::None) {
        REQUIRE(completion);
        auto receive = std::move(completion);
        posted.reset();
        publish_snapshot();
        receive({latest, result});
        surface.settle();
    }
    void debt(std::uint8_t months) {
        auto unit = *scene.world.find_army(scene.id);
        unit.pay_arrears_months = months;
        REQUIRE(scene.world.update_army(unit));
    }
};
}  // namespace

TEST_CASE("ArmyWindows map target becomes a quoted move confirmation and one completed receipt") {
    Fixture f;
    f.target();
    CHECK(f.windows->reviewing());
    CHECK_FALSE(f.windows->map_active());
    CHECK(f.posted == std::nullopt);
    f.windows->publish(f.latest);
    f.surface.settle();
    REQUIRE(f.windows->page() == Page::Orders);
    f.click(kOrders, "confirm");
    CHECK(f.submissions == 0);
    CHECK(f.windows->page() == Page::Orders);
    CHECK(f.windows->reviewing());
    CHECK(f.posted == std::nullopt);
    f.windows->frame_presented();
    f.surface.settle();
    CHECK(f.element(kOrders, "primary-title")->GetInnerRML() ==
          test::ui_localizer().format("ui.army.order.destination"));
    CHECK_FALSE(f.element(kOrders, "confirm")->IsClassSet("is-disabled"));
    f.click(kOrders, "confirm");
    REQUIRE(f.posted.has_value());
    CHECK(f.submissions == 1);
    CHECK(f.submitted_quote == f.quote);
    CHECK(f.posted->actor == sim::DynastyId(0));
    const auto* move = std::get_if<sim::cmd::OrderMove>(&f.posted->payload);
    REQUIRE(move != nullptr);
    CHECK(move->army == f.scene.id);
    CHECK(move->target == sim::ProvinceId(1));
    CHECK(move->append == 0);
    f.click(kOrders, "confirm");
    CHECK(f.submissions == 1);
    CHECK(f.windows->page() != Page::Receipt);
    f.apply_posted();
    f.deliver();
    CHECK(f.windows->page() == Page::Receipt);
    CHECK(f.element(kOrders, "heading")->GetInnerRML() == "Приказ принят");
    f.click(kOrders, "confirm");
    CHECK(f.windows->page() == Page::Inspector);
    CHECK(f.document(kRoster)->IsVisible());
    CHECK(f.submissions == 1);
}

TEST_CASE("ArmyWindows missing or stale checkpoint cannot submit a picked destination") {
    Fixture f;
    SUBCASE("unavailable checkpoint") {
        f.checkpoint_available = false;
        f.target();
        f.ready();
        CHECK(f.submissions == 0);
        CHECK(f.windows->page() != Page::Receipt);
    }
    SUBCASE("stale checkpoint publication") {
        f.checkpoint_world = f.latest;
        f.publish_snapshot();
        f.target();
        f.ready();
        CHECK(f.submissions == 0);
        CHECK(f.windows->page() != Page::Receipt);
    }
    SUBCASE("valid order becomes stale immediately before confirmation") {
        f.target();
        f.ready();
        REQUIRE(f.windows->page() == Page::Orders);
        f.publish_snapshot();
        f.click(kOrders, "confirm");
        CHECK(f.submissions == 0);
        CHECK(f.windows->page() != Page::Receipt);
    }
    CHECK_FALSE(f.posted.has_value());
}

TEST_CASE("ArmyWindows a refused submission or runner rejection never manufactures a receipt") {
    Fixture f;
    f.target();
    f.ready();
    REQUIRE(f.windows->page() == Page::Orders);
    SUBCASE("runner cannot accept submission") {
        f.accepts_submission = false;
        f.click(kOrders, "confirm");
        CHECK(f.submissions == 1);
        CHECK_FALSE(f.posted.has_value());
    }
    SUBCASE("runner rejects the reviewed command") {
        f.click(kOrders, "confirm");
        REQUIRE(f.posted.has_value());
        f.deliver(sim::Rejection::InvalidState);
        CHECK(f.submissions == 1);
    }
    CHECK(f.windows->page() != Page::Receipt);
    f.windows->publish(f.latest);
    f.windows->frame_presented();
    f.surface.settle();
    CHECK(f.submissions == 1);
}

TEST_CASE("ArmyWindows reset drops a pending completion and removes queued notice attention") {
    Fixture f;
    f.target();
    f.ready();
    f.click(kOrders, "confirm");
    REQUIRE(f.completion);
    const auto baseline = f.scene.world;
    f.debt(2);
    f.windows->observe(baseline, f.scene.world);
    CHECK(f.windows->attention_needed());
    auto late = std::move(f.completion);
    f.windows->reset();
    CHECK_FALSE(f.windows->visible());
    CHECK_FALSE(f.windows->reviewing());
    CHECK_FALSE(f.windows->attention_needed());
    f.posted.reset();
    f.open();
    REQUIRE(f.windows->page() == Page::Roster);
    late({f.latest, sim::Rejection::None});
    f.surface.settle();
    CHECK(f.windows->page() == Page::Roster);
    CHECK_FALSE(f.document(kOrders)->IsVisible());
    CHECK(f.submissions == 1);
}

TEST_CASE("ArmyWindows notices follow fresh arrears to the inspector or uprising to its map province") {
    Fixture f;
    const auto previous = f.scene.world;
    SUBCASE("arrears notice opens its own regiment") {
        f.debt(2);
        f.windows->observe(previous, f.scene.world);
        f.publish_snapshot();
        REQUIRE(f.windows->attention_needed());
        f.open(true);
        REQUIRE(f.windows->page() == Page::Bulletin);
        f.click(kDispatch, "confirm");
        CHECK(f.windows->page() == Page::Inspector);
        CHECK(f.document(kRoster)->IsVisible());
    }
    SUBCASE("uprising notice opens its province without issuing an order") {
        (void)test::army::add_rebels(f.scene, sim::ProvinceId(1), 1200);
        f.windows->observe(previous, f.scene.world);
        f.publish_snapshot();
        REQUIRE(f.windows->attention_needed());
        f.open(true);
        REQUIRE(f.windows->page() == Page::Bulletin);
        f.click(kDispatch, "confirm");
        CHECK(f.windows->map_active());
        REQUIRE_FALSE(f.focused.empty());
        CHECK(f.focused.back() == sim::ProvinceId(1));
        CHECK(f.document(kMap)->IsVisible());
    }
    CHECK(f.submissions == 0);
}

TEST_CASE("ArmyWindows dismisses the last bulletin paused and leaves ordinary map navigation available") {
    Fixture f;
    const auto previous = f.scene.world;
    f.debt(2);
    f.windows->observe(previous, f.scene.world);
    f.publish_snapshot();
    f.open(true);
    REQUIRE(f.windows->page() == Page::Bulletin);
    f.click(kDispatch, "close");
    CHECK_FALSE(f.windows->visible());
    CHECK_FALSE(f.windows->attention_needed());
    REQUIRE(f.exits.size() == 1);
    CHECK(f.exits.front());
    f.inspect();
    f.click(kRoster, "action-2");
    REQUIRE(f.windows->map_active());
    f.windows->leave_map();
    f.surface.settle();
    CHECK(f.windows->page() == Page::Inspector);
    CHECK(f.submissions == 0);
}

TEST_CASE("ArmyWindows unavailable observer and invalid map targets cannot create a reviewed command") {
    Fixture f;
    SUBCASE("missing viewer") {
        f.viewer = {};
        CHECK_FALSE(f.windows->open(f.latest));
        CHECK_FALSE(f.windows->visible());
    }
    SUBCASE("zero target") {
        f.target(0);
        f.ready();
        CHECK(f.windows->page() != Page::Orders);
    }
    SUBCASE("outside map binding") {
        f.target(100);
        f.ready();
        CHECK(f.windows->page() != Page::Orders);
    }
    CHECK_FALSE(f.posted.has_value());
    CHECK(f.submissions == 0);
}
