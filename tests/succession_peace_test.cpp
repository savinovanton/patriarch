#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <string_view>
#include <utility>

#include "family_event_checks.hpp"

namespace {

namespace content = pat::content;
namespace sim = pat::sim;
namespace events = sim::events;

constexpr std::uint64_t kSeed = 7;
constexpr auto kPlayer = content::kSuccessionHouses.front().dynasty;
constexpr auto kAccount = sim::economy::AccountRef::of(kPlayer);
constexpr std::string_view kPeace = "quarrel.peace";
constexpr sim::economy::Kopecks kGiftKop = 1'000;

sim::Simulation start() {
    return content::assemble_session(content::SessionContent::succession_v3(),
                                     content::make_succession_v3_scenario(kSeed, kPlayer));
}

void submit_and_tick(sim::Simulation& game, const sim::Command& order) {
    REQUIRE(game.submit(order));
    const auto& report = game.tick();
    REQUIRE_FALSE(report.systems.empty());
    CHECK(report.systems.back().name == "events.dispatch");
    CHECK(report.external_commands.applied == 1);
    REQUIRE(report.external_commands.rejected == 0);
}

sim::Simulation reload(const sim::Simulation& game) {
    auto saved = sim::deserialize_save(sim::serialize_save(game.world(), game.pending_internal()));
    REQUIRE(saved);
    const auto session = content::SessionContent::succession_v3();
    CHECK(session.save_error(saved.value().world).empty());
    return content::assemble_session(
        session, std::move(saved.value().world), std::move(saved.value().pending_internal));
}

}  // namespace

TEST_CASE("succession peace: real mediation opens one family decision in the player's house") {
    auto game = start();
    REQUIRE(game.event_set());
    REQUIRE(game.event_set()->events.size() == 1);
    const auto* def = game.event_set()->find(kPeace);
    REQUIRE(def);
    CHECK(def->review == events::ReviewStatus::Reviewed);
    CHECK(def->display == events::Display::Modal);
    const auto& world = game.world();
    REQUIRE(world.feud_rows().size() == 1);
    const auto [a, b] = world.feud_rows().front().key();
    const auto head = world.dynasties().head[kPlayer.index()];
    auto mode = sim::FeudMediationMode::Soften;
    std::uint8_t answer = 0;
    sim::economy::Kopecks price = 0;
    auto subject = a;
    auto other = b;
    std::string_view chronicle_key = "chronicle.quarrel_peace_head";

    SUBCASE("The head speaks to the two rivals") {}
    SUBCASE("The head gives a gift to the other participant") {
        answer = 1;
        price = kGiftKop;
        subject = a == head ? b : a;
        other = head;
        chronicle_key = "chronicle.quarrel_peace_gift";
    }
    SUBCASE("The head waits for tempers to cool") {
        answer = 2;
        chronicle_key = "chronicle.quarrel_peace_wait";
    }
    SUBCASE("A completed reconciliation leaves no decision") {
        mode = sim::FeudMediationMode::Reconcile;
    }

    CHECK(world.event_state().queue.empty());
    const auto before_mediation = world.treasury(kAccount);
    submit_and_tick(game, {kPlayer, sim::cmd::MediateFeud{a, b, mode, sim::FeudPayment::Money}});
    const auto before_answer = world.treasury(kAccount);
    CHECK(before_answer < before_mediation);
    if (mode == sim::FeudMediationMode::Reconcile) {
        const auto* pair = world.feud_pair(a, b);
        REQUIRE(pair);
        CHECK(pair->has_truce(world.today()));
        CHECK(world.event_state().queue.empty());
        CHECK(world.game().decisions.empty());
        return;
    }

    const auto& queue = world.event_state().queue;
    REQUIRE(queue.size() == 1);
    const auto instance = queue.front();
    CHECK(instance.event_key == def->key);
    CHECK(instance.recipient == kPlayer);
    CHECK(instance.scope == events::Scope::make(events::ScopeKind::Dynasty, kPlayer.value()));
    CHECK(instance.state == events::InstanceState::Pending);
    CHECK(events::autopause_pending(world));
    REQUIRE((instance.avail_mask & (1U << answer)) != 0);

    const auto from = world.today() + 1;
    submit_and_tick(game, {kPlayer, sim::cmd::ChooseEventOption{instance.instance, answer}});
    REQUIRE(world.game().decisions.size() == 1);
    const auto& choice = world.game().decisions.front();
    CHECK(choice.event == def->key);
    CHECK(choice.option == answer);
    CHECK(choice.date == from);
    CHECK(choice.arg == subject.value());
    CHECK(choice.chronicle_second == other);
    CHECK(choice.chronicle_param == events::chronicle_event_param(events::event_key(chronicle_key)));
    CHECK(choice.before.treasury_rub == before_answer / sim::economy::kKopecksPerRouble);
    (void)game.tick();
    REQUIRE(world.game().decisions.size() == 1);
    CHECK(world.event_state().queue.empty());
    CHECK(world.treasury(kAccount) == before_answer - price);
    const auto ledger = world.resolve_account(kAccount);
    REQUIRE(ledger);
    CHECK(world.economy().accounts.open_line(*ledger, sim::economy::LedgerCode::GiftsBribes) ==
          before_answer - before_mediation - price);
    pat::test::require_decision_note(world, kPlayer, from, chronicle_key, subject, other);
}

TEST_CASE("succession peace: a pending decision and its gift survive save and replay") {
    auto game = start();
    const auto& world = game.world();
    REQUIRE(world.feud_rows().size() == 1);
    const auto [a, b] = world.feud_rows().front().key();
    sim::ReplayRecorder recorder(kSeed, content::kSuccessionV3ScenarioId, world.today(), 1);
    submit_and_tick(
        game,
        {kPlayer, sim::cmd::MediateFeud{a, b, sim::FeudMediationMode::Soften, sim::FeudPayment::Money}});
    recorder.after_tick(game);
    REQUIRE(world.event_state().queue.size() == 1);
    const auto instance = world.event_state().queue.front();
    const auto before_gift = world.treasury(kAccount);

    auto resumed = reload(game);
    CHECK(resumed.world().compute_hash() == world.compute_hash());
    REQUIRE(resumed.world().event_state().queue.size() == 1);
    CHECK(resumed.world().event_state().queue.front() == instance);
    const sim::Command gift{kPlayer, sim::cmd::ChooseEventOption{instance.instance, 1}};
    submit_and_tick(game, gift);
    recorder.after_tick(game);
    submit_and_tick(resumed, gift);
    CHECK(resumed.world().compute_hash() == world.compute_hash());

    auto with_pending_gift = reload(resumed);
    (void)with_pending_gift.tick();
    (void)game.tick();
    recorder.after_tick(game);
    CHECK(with_pending_gift.world().compute_hash() == world.compute_hash());
    CHECK(with_pending_gift.world().treasury(kAccount) == before_gift - kGiftKop);
    CHECK(with_pending_gift.world().event_state().queue.empty());

    auto playback = start();
    const auto played = sim::play_replay(playback, recorder.finish(game));
    CHECK_MESSAGE(played.ok, played.error);
    CHECK(playback.world().compute_hash() == world.compute_hash());
}

TEST_CASE("succession peace: the earlier succession sessions do not install the event") {
    auto v1 = content::assemble_session(content::SessionContent::succession_v1(),
                                        content::make_succession_scenario(kSeed, kPlayer));
    auto v2 = content::assemble_session(content::SessionContent::succession_v2(),
                                        content::make_succession_v2_scenario(kSeed, kPlayer));
    CHECK_FALSE(v1.event_set());
    CHECK_FALSE(v2.event_set());
}
