#include "pat/sim/crisis/coup.hpp"
#include "pat/sim/crisis/phase.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/ui/character_window.hpp"

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "crisis_plot_fixture.hpp"
#include "crisis_windows.hpp"
#include "ui_window_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat;
using spike::CrisisWindows;
using Page = CrisisWindows::Page;
using Exit = CrisisWindows::Exit;
namespace plot = test::crisis_plot;
namespace ev = sim::events;

const auto kUi = std::filesystem::path(PATRIARCH_SPIKE_UI_DIR);
const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";

struct Fixture {
    plot::Fixture campaign;
    ev::EventSet events;
    test::UiWindowFixture<ui::CharacterWindow> surface{"character.rml", kIcons};
    sim::DynastyId viewer = plot::kPlayer;
    CrisisWindows::Snapshot latest;
    std::vector<Exit> exits;
    std::optional<sim::Command> posted;
    spike::DecisionComplete completion;
    std::size_t submissions = 0;
    int days = 0;
    int journals = 0;
    std::unique_ptr<CrisisWindows> windows;

    explicit Fixture(sim::DynastyId player = plot::kPlayer) : viewer(player) {
        test::start_game(campaign.world, player);
        publish_snapshot();
        surface.window->show(false);
        const auto& loc = test::ui_localizer();
        auto created =
            CrisisWindows::create(*surface.ui,
                                  kUi,
                                  kIcons,
                                  loc,
                                  {.context =
                                       [this](const sim::World& world) {
                                           return game::CrisisContext{test::ui_localizer(),
                                                                      world,
                                                                      viewer,
                                                                      campaign.content(),
                                                                      nullptr,
                                                                      {.events = &events, .house = {}},
                                                                      "Москва"};
                                       },
                                   .latest = [this] { return latest; },
                                   .submit =
                                       [this](const sim::Command& order, spike::DecisionComplete receive) {
                                           REQUIRE_FALSE(posted.has_value());
                                           ++submissions;
                                           posted = order;
                                           completion = std::move(receive);
                                           return true;
                                       },
                                   .leave = [this](Exit exit) { exits.push_back(exit); },
                                   .journal = [this] { ++journals; },
                                   .advance =
                                       [this] {
                                           ++days;
                                           return true;
                                       }});
        REQUIRE(created.has_value());
        windows = std::move(created).value();
    }

    void publish_snapshot() { latest = std::make_shared<const sim::World>(campaign.world); }

    void open(Page page) {
        REQUIRE(windows->open(page, latest));
        surface.settle();
    }

    Rml::ElementDocument* document(const char* name) const {
        auto* context = surface.ui->context();
        if (auto* found = context->GetDocument(name))
            return found;
        for (int i = 0; i < context->GetNumDocuments(); ++i) {
            auto* doc = context->GetDocument(i);
            if (std::filesystem::path(doc->GetSourceURL()).filename() == name)
                return doc;
        }
        return nullptr;
    }

    bool visible(const char* name) const {
        const auto* doc = document(name);
        return doc && doc->IsVisible();
    }

    Rml::Element* element(const char* name, const char* id) const {
        auto* doc = document(name);
        REQUIRE(doc != nullptr);
        auto* item = doc->GetElementById(id);
        REQUIRE_MESSAGE(item != nullptr, "no element #" << id);
        REQUIRE_MESSAGE(item->IsVisible(true), "hidden element #" << id);
        return item;
    }

    void click(const char* document, const char* id) { surface.click(element(document, id)); }

    void advance_phase(std::uint8_t phase) {
        using sim::crisis::PhaseReason;
        const sim::Command order{{},
                                 sim::cmd::SetCrisisPhase{phase,
                                                          campaign.world.crisis().realm.phase,
                                                          static_cast<std::uint16_t>(PhaseReason::Event)}};
        const auto stats = sim::process_commands(
            campaign.world, {&order, 1}, sim::CommandSource::Internal, campaign.log, campaign.content());
        REQUIRE(stats.applied == 1);
    }

    void apply_order() {
        REQUIRE(posted.has_value());
        REQUIRE(campaign.execute({*posted}).applied == 1);
    }

    void deliver(sim::Rejection result = sim::Rejection::None) {
        REQUIRE(completion);
        auto notify = std::move(completion);
        posted.reset();
        publish_snapshot();
        notify({latest, result});
        surface.settle();
    }

    void check_acknowledgement(std::uint32_t through) const {
        REQUIRE(posted.has_value());
        CHECK(posted->actor == plot::kPlayer);
        const auto* ack = std::get_if<sim::cmd::AcknowledgeJournal>(&posted->payload);
        REQUIRE(ack != nullptr);
        CHECK(ack->up_to_seq == through);
    }
};

constexpr auto kThrone = "throne_window";
constexpr auto kRealm = "realm_window";
constexpr auto kBulletin = "crisis_notice_window";
constexpr auto kPlots = "plots_window";
constexpr auto kCoup = "coup_window";
constexpr auto kCourt = "court";
constexpr auto kServants = "servants";
constexpr auto kCourtDialogs = "court_dialogs.rml";

}  // namespace

TEST_CASE("CrisisWindows routes Throne and Realm for the current player without releasing the modal pause") {
    Fixture f;
    for (const auto viewer : {sim::DynastyId{}, plot::kOrganizer}) {
        f.viewer = viewer;
        CHECK_FALSE(f.windows->open(Page::Throne, f.latest));
        CHECK_FALSE(f.windows->open(Page::Realm, f.latest));
        CHECK_FALSE(f.windows->open(Page::Bulletin, f.latest));
        CHECK_FALSE(f.windows->open(Page::Plots, f.latest));
        CHECK_FALSE(f.windows->open(Page::Court, f.latest));
    }
    CHECK_FALSE(f.windows->visible());
    CHECK(f.exits.empty());

    f.viewer = plot::kPlayer;
    f.open(Page::Throne);
    REQUIRE(f.visible(kThrone));
    CHECK_FALSE(f.visible(kRealm));
    CHECK_FALSE(f.windows->open(Page::Realm, f.latest));
    f.click(kThrone, "throne-realm");
    CHECK(f.windows->page() == Page::Realm);
    CHECK(f.visible(kRealm));
    CHECK_FALSE(f.visible(kThrone));
    f.click(kRealm, "realm-plots");
    CHECK_FALSE(f.visible(kRealm));
    REQUIRE(f.visible(kPlots));
    CHECK(f.windows->active_nav() == "intrigue");
    f.click(kPlots, "plots-realm");
    REQUIRE(f.visible(kRealm));
    CHECK(f.windows->active_nav() == "court");
    f.click(kRealm, "realm-throne");
    CHECK(f.windows->page() == Page::Throne);
    CHECK(f.visible(kThrone));
    CHECK_FALSE(f.visible(kRealm));
    CHECK(f.exits.empty());

    f.surface.key(Rml::Input::KI_ESCAPE);
    CHECK(f.windows->page() == Page::Closed);
    CHECK_FALSE(f.visible(kThrone));
    REQUIRE(f.exits.size() == 1);
    CHECK(f.exits.back() == Exit::RestoreSpeed);
    CHECK(f.submissions == 0);
}

TEST_CASE("CrisisWindows routes the live Court to Throne, Plots and Realm and restores pause on close") {
    Fixture f;
    struct Destination {
        const char* button;
        Page page;
        const char* document;
    };
    for (const auto destination : {Destination{"court-throne", Page::Throne, kThrone},
                                   Destination{"court-plots", Page::Plots, kPlots},
                                   Destination{"court-realm", Page::Realm, kRealm},
                                   Destination{"court-servants", Page::Servants, kServants}}) {
        f.open(Page::Court);
        REQUIRE(f.visible(kCourt));
        CHECK(f.windows->active_nav() == "court");
        f.click(kCourt, destination.button);
        CHECK(f.windows->page() == destination.page);
        CHECK_FALSE(f.visible(kCourt));
        CHECK(f.visible(destination.document));
        if (destination.page == Page::Servants) {
            f.click(kServants, "staff-back");
            CHECK(f.windows->page() == Page::Court);
            CHECK(f.visible(kCourt));
        }
        CHECK(f.exits.empty());
        f.windows->reset();
    }
    f.open(Page::Court);
    f.click(kCourt, "court-close");
    CHECK_FALSE(f.windows->visible());
    CHECK_FALSE(f.visible(kCourt));
    REQUIRE(f.exits.size() == 1);
    CHECK(f.exits.back() == Exit::RestoreSpeed);
    CHECK(f.submissions == 0);
}

TEST_CASE("CrisisWindows submits a live court gift once and rejects stale or reloaded reviews") {
    Fixture f;
    const auto account = sim::economy::AccountRef::of(plot::kPlayer);
    REQUIRE(f.campaign.world.set_initial_treasury(account, 200'000));
    f.publish_snapshot();
    f.open(Page::Court);
    f.click(kCourt, "court-gift");
    REQUIRE(f.visible(kCourtDialogs));
    CHECK(f.element(kCourtDialogs, "court-gift-amount")->GetInnerRML() == "100 ₽");

    // The host has a newer published world, while the dialog still reviews the previous one.
    REQUIRE(f.campaign.world.post_money(account, sim::economy::LedgerCode::Adjustment, 1000) == 1000);
    f.publish_snapshot();
    f.click(kCourtDialogs, "court-gift-send");
    CHECK(f.submissions == 0);
    f.windows->publish(f.latest);
    f.surface.settle();
    f.click(kCourtDialogs, "court-gift-send");
    REQUIRE(f.submissions == 1);
    REQUIRE(f.posted);
    const auto* gift = std::get_if<sim::cmd::GiftToEmperor>(&f.posted->payload);
    REQUIRE(gift);
    CHECK(f.posted->actor == plot::kPlayer);
    CHECK(gift->amount_kop == 10'000);
    CHECK(f.latest->treasury(account) == 201'000);
    f.click(kCourtDialogs, "court-gift-send");
    f.click(kCourtDialogs, "court-gift-plus");
    f.click(kCourtDialogs, "court-gift-close");
    f.surface.key(Rml::Input::KI_ESCAPE);
    CHECK(f.submissions == 1);
    CHECK(f.windows->page() == Page::Court);
    CHECK(f.exits.empty());
    CHECK(f.element(kCourtDialogs, "court-gift-amount")->GetInnerRML() == "100 ₽");

    f.deliver(sim::Rejection::InvalidState);
    CHECK(f.visible(kCourtDialogs));
    CHECK(f.latest->treasury(account) == 201'000);
    f.click(kCourtDialogs, "court-gift-send");
    REQUIRE(f.submissions == 2);
    f.apply_order();
    f.deliver();
    CHECK(f.latest->treasury(account) == 191'000);
    CHECK(f.element(kCourtDialogs, "court-sent-title")->GetInnerRML() ==
          test::ui_localizer().format("ui.court.sent.title"));
    f.click(kCourtDialogs, "court-sent-court");
    f.click(kCourt, "court-gift");
    f.click(kCourtDialogs, "court-gift-send");
    REQUIRE(f.submissions == 3);
    auto old_receipt = std::move(f.completion);
    f.posted.reset();
    f.windows->reset();
    CHECK_FALSE(f.visible(kCourtDialogs));
    f.open(Page::Court);
    f.click(kCourt, "court-gift");
    f.click(kCourtDialogs, "court-gift-send");
    REQUIRE(f.submissions == 4);
    old_receipt({f.latest, sim::Rejection::InvalidState});
    f.surface.settle();
    f.click(kCourtDialogs, "court-gift-send");
    f.click(kCourtDialogs, "court-gift-close");
    CHECK(f.submissions == 4);
    CHECK(f.visible(kCourtDialogs));
    f.deliver(sim::Rejection::InvalidState);
}

TEST_CASE("CrisisWindows reviews one plot before execution and opens the chronicle after resolution") {
    Fixture f{plot::kOrganizer};
    auto& world = f.campaign.world;
    const auto id = f.campaign.start();
    auto ready = *world.find_crisis_plot(id);
    ready.state = sim::crisis::PlotState::Ready;
    ready.readiness_x100 = sim::crisis::kMaxPointsX100;
    REQUIRE(world.update_crisis_plot(ready));
    auto realm = world.crisis().realm;
    realm.phase = realm.max_phase = sim::crisis::kCoupWindowPhase;
    realm.phase_since = plot::kStart;
    REQUIRE(world.set_crisis_realm(realm));
    f.publish_snapshot();
    CHECK_FALSE(f.windows->open(Page::Coup, f.latest));
    f.open(Page::Throne);
    f.click(kThrone, "throne-plots");
    REQUIRE(f.visible(kPlots));
    f.click(kPlots, "plots-review");
    REQUIRE(f.visible(kCoup));
    CHECK_FALSE(f.visible(kPlots));
    CHECK(f.windows->active_nav() == "intrigue");
    CHECK(f.submissions == 0);
    f.click(kCoup, "coup-return");
    REQUIRE(f.visible(kPlots));
    f.click(kPlots, "plots-review");
    f.click(kCoup, "coup-execute");
    REQUIRE(f.posted.has_value());
    CHECK(f.posted->actor == plot::kOrganizer);
    const auto* coup = std::get_if<sim::cmd::ExecuteCoup>(&f.posted->payload);
    REQUIRE(coup != nullptr);
    CHECK(coup->plot == id);
    f.click(kCoup, "coup-execute");
    CHECK(f.submissions == 1);
    f.apply_order();
    f.deliver();
    CHECK(f.days == 0);
    f.click(kCoup, "coup-advance");
    f.click(kCoup, "coup-advance");
    CHECK(f.days == 1);
    CHECK(f.exits.empty());

    const auto odds = sim::crisis::preview_coup(world, *world.find_crisis_plot(id), f.campaign.content());
    REQUIRE(world
                .append_crisis_coup_log({.plot = id,
                                         .date = plot::kStart,
                                         .organizer = plot::kOrganizer,
                                         .candidate = f.campaign.candidate,
                                         .target = f.campaign.head(plot::kCrown),
                                         .outcome = sim::crisis::CoupOutcome::Success,
                                         .roll = 0,
                                         .p_success = odds.p_success,
                                         .p_partial = odds.p_partial,
                                         .terms = odds.terms})
                .has_value());
    REQUIRE(world.remove_crisis_plot(id));
    f.publish_snapshot();
    f.windows->publish(f.latest);
    f.surface.settle();
    f.click(kCoup, "coup-journal");
    CHECK_FALSE(f.windows->visible());
    CHECK(f.journals == 1);
    CHECK(f.windows->active_nav().empty());
    REQUIRE(f.exits.size() == 1);
    CHECK(f.exits.front() == Exit::StayPaused);
    CHECK(f.submissions == 1);
}

TEST_CASE("CrisisWindows ignores a critical rumor and dismisses a real bulletin without acknowledging it") {
    Fixture f;
    REQUIRE(
        f.campaign.world.append_event_journal({.date = f.campaign.world.today(),
                                               .recipient = plot::kPlayer,
                                               .kind = ev::JournalKind::Rumor,
                                               .urgency = static_cast<std::uint8_t>(ev::Urgency::Critical),
                                               .key = ev::event_key("chronicle.crisis.plots")}));
    f.publish_snapshot();
    CHECK_FALSE(ev::autopause_pending(*f.latest));
    CHECK_FALSE(f.windows->attention_needed(f.latest));

    f.advance_phase(2);
    f.publish_snapshot();
    REQUIRE(ev::autopause_pending(*f.latest));
    REQUIRE(f.windows->attention_needed(f.latest));
    f.open(Page::Bulletin);
    f.surface.key(Rml::Input::KI_ESCAPE);
    CHECK_FALSE(f.windows->visible());
    CHECK_FALSE(f.visible(kBulletin));
    REQUIRE(f.exits.size() == 1);
    CHECK(f.exits.back() == Exit::StayPaused);
    CHECK(f.submissions == 0);
    CHECK(ev::autopause_pending(*f.latest));
    CHECK_FALSE(f.windows->attention_needed(f.latest));
    f.publish_snapshot();
    CHECK_FALSE(f.windows->attention_needed(f.latest));

    REQUIRE(f.windows->attention_needed(f.latest, true));
    f.open(Page::Bulletin);
    CHECK(f.submissions == 0);
    const auto reviewed = ev::player_journal(*f.latest, plot::kPlayer).back().seq;
    f.click(kBulletin, "bulletin-resume");
    REQUIRE(f.submissions == 1);
    f.check_acknowledgement(reviewed);
    CHECK(f.windows->page() == Page::Bulletin);
    CHECK(ev::autopause_pending(*f.latest));
    CHECK(f.exits.size() == 1);

    f.apply_order();
    f.deliver();
    CHECK_FALSE(f.windows->visible());
    CHECK_FALSE(ev::autopause_pending(*f.latest));
    REQUIRE(f.exits.size() == 2);
    CHECK(f.exits.back() == Exit::Continue);
}

TEST_CASE("CrisisWindows keeps time stopped when a receipt publishes a newer critical bulletin") {
    Fixture f;
    f.advance_phase(2);
    f.publish_snapshot();
    REQUIRE(f.windows->attention_needed(f.latest));
    f.open(Page::Bulletin);
    const auto first = ev::player_journal(*f.latest, plot::kPlayer).back().seq;
    f.click(kBulletin, "bulletin-resume");
    f.check_acknowledgement(first);

    f.apply_order();
    f.advance_phase(3);
    f.deliver();
    REQUIRE(f.exits.size() == 1);
    CHECK(f.exits.back() == Exit::StayPaused);
    const auto messages = ev::player_journal(*f.latest, plot::kPlayer);
    REQUIRE(messages.size() == 2);
    CHECK(messages[0].seq == first);
    CHECK(messages[0].read());
    CHECK_FALSE(messages[1].read());
    CHECK(ev::autopause_pending(*f.latest));

    REQUIRE(f.windows->attention_needed(f.latest));
    f.open(Page::Bulletin);
    CHECK(f.submissions == 1);
    f.click(kBulletin, "bulletin-resume");
    f.check_acknowledgement(messages[1].seq);
    f.apply_order();
    f.deliver();
    REQUIRE(f.exits.size() == 2);
    CHECK(f.exits.back() == Exit::Continue);
    CHECK_FALSE(ev::autopause_pending(*f.latest));
}

TEST_CASE("CrisisWindows rejects stale snapshots and waits for a receipt before recording support") {
    Fixture f;
    f.open(Page::Throne);
    f.click(kThrone, "throne-quick");

    auto realm = f.campaign.world.crisis().realm;
    realm.authority_x100 = 6200;
    REQUIRE(f.campaign.world.set_crisis_realm(realm));
    f.publish_snapshot();
    f.click(kThrone, "throne-confirm");
    CHECK(f.submissions == 0);
    CHECK(f.windows->page() == Page::Throne);

    f.windows->publish(f.latest);
    f.surface.settle();
    f.click(kThrone, "throne-confirm");
    REQUIRE(f.submissions == 1);
    REQUIRE(f.posted.has_value());
    CHECK(f.posted->actor == plot::kPlayer);
    const auto* support = std::get_if<sim::cmd::SupportClaim>(&f.posted->payload);
    REQUIRE(support != nullptr);
    CHECK(support->claimant == f.campaign.candidate);
    CHECK(support->support == 1);
    CHECK(f.latest->find_crisis_claim_support(plot::kPlayer) == nullptr);

    f.click(kThrone, "throne-close");
    f.surface.key(Rml::Input::KI_ESCAPE);
    f.click(kThrone, "throne-confirm");
    CHECK(f.windows->page() == Page::Throne);
    CHECK(f.exits.empty());
    CHECK(f.submissions == 1);

    f.deliver(sim::Rejection::InvalidState);
    CHECK(f.latest->find_crisis_claim_support(plot::kPlayer) == nullptr);
    CHECK(f.windows->page() == Page::Throne);
    f.click(kThrone, "throne-confirm");
    REQUIRE(f.submissions == 2);
    f.apply_order();
    f.deliver();
    REQUIRE(f.latest->find_crisis_claim_support(plot::kPlayer) != nullptr);
    CHECK(f.latest->find_crisis_claim_support(plot::kPlayer)->claimant == f.campaign.candidate);
    CHECK(f.windows->page() == Page::Throne);
    CHECK(f.element(kThrone, "throne-notice-title")->GetInnerRML() ==
          test::ui_localizer().format("ui.throne_window.support_announced"));

    f.click(kThrone, "throne-quick");
    f.click(kThrone, "throne-confirm");
    REQUIRE(f.submissions == 3);
    f.windows->reset();
    CHECK_FALSE(f.windows->visible());
    f.open(Page::Throne);
    f.deliver(sim::Rejection::InvalidState);
    f.surface.settle();
    CHECK(f.element(kThrone, "throne-list")->GetOffsetWidth() > 0);
}
