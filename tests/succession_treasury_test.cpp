#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/sim/kinship.hpp"
#include "pat/sim/relations_commands.hpp"
#include "pat/sim/relations_rules.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <utility>

namespace {

namespace content = pat::content;
namespace sim = pat::sim;
using sim::economy::AccountRef;
using sim::economy::LedgerCode;

constexpr sim::economy::Kopecks kOpeningKop = 100'000;

}  // namespace

TEST_CASE("succession treasury: v3 starts each house with funds and only the player's house with rivals") {
    CHECK_FALSE(content::has_manual_marriages(content::kSuccessionScenarioKey));
    CHECK(content::has_manual_marriages(content::kSuccessionV2ScenarioKey));
    CHECK(content::has_manual_marriages(content::kSuccessionV3ScenarioKey));

    const auto session = content::SessionContent::succession_v3();
    CHECK(session.replay_id == pat::core::fnv1a64("succession.v3"));
    for (const auto& house : content::kSuccessionHouses) {
        CAPTURE(house.key);
        const auto v1 = content::make_succession_scenario(7, house.dynasty);
        const auto v2 = content::make_succession_v2_scenario(7, house.dynasty);
        const auto v3 = content::make_succession_v3_scenario(7, house.dynasty);
        CHECK_FALSE(v1.economy_present());
        CHECK_FALSE(v2.economy_present());
        CHECK(v1.feud_rows().empty());
        CHECK(v2.feud_rows().empty());

        REQUIRE(v3.economy_present());
        CHECK(v3.check_invariants().empty());
        CHECK(v3.game().setup.scenario_key == "succession.v3");
        CHECK(v3.game().setup.player == house.dynasty);
        CHECK(session.save_error(v3).empty());
        CHECK(v3.family().negotiations == v2.family().negotiations);
        for (const auto& funded : content::kSuccessionHouses) {
            CAPTURE(funded.key);
            const auto account = AccountRef::of(funded.dynasty);
            const auto row = v3.resolve_account(account);
            REQUIRE(row);
            CHECK(v3.treasury(account) == kOpeningKop);
            CHECK(v3.economy().accounts.opening(*row) == kOpeningKop);
        }

        REQUIRE(v3.feud_rows().size() == 1);
        const auto& rivalry = v3.feud_rows().front();
        CHECK(rivalry.effective_level() == sim::FeudLevel::Rivalry);
        for (const auto rival : {rivalry.lo, rivalry.hi}) {
            REQUIRE(v3.is_alive(rival));
            CHECK(v3.characters().dynasty[rival.index()] == house.dynasty);
            CHECK(sim::adulthood_date(v3.characters().birth_date[rival.index()]) <= v3.today());
        }
        CHECK(sim::kin::blood_degree(v3, rivalry.lo, rivalry.hi) == 2);
    }
}

TEST_CASE("succession treasury: relation commands post real expenses and reassembly preserves them") {
    const auto player = content::kSuccessionHouses.front().dynasty;
    const auto session = content::SessionContent::succession_v3();
    const auto assembled =
        content::assemble_session(session, content::make_succession_v3_scenario(7, player));
    const auto rules = assembled.installed_rules();
    REQUIRE(rules.relations);
    CHECK(*rules.relations == sim::RelationsRules::defaults());

    auto world = assembled.world();
    const auto account = AccountRef::of(player);
    const auto row = world.resolve_account(account);
    REQUIRE(row);
    REQUIRE(world.treasury(account) == kOpeningKop);
    REQUIRE(world.feud_rows().size() == 1);
    const auto [a, b] = world.feud_rows().front().key();
    const auto head = world.dynasties().head[player.index()];
    const auto recipient = a == head ? b : a;

    const sim::cmd::GiftToMember gift{recipient, sim::FeudPayment::Money, rules.relations->gift.min_kop};
    const auto gift_preview = sim::preview_gift(world, player, gift, rules);
    REQUIRE(gift_preview.allowed);
    REQUIRE(gift_preview.cost_kop > 0);
    REQUIRE(sim::validate(world, {player, gift}, rules));
    sim::apply(world, {player, gift}, rules);
    CHECK(world.treasury(account) == kOpeningKop - gift_preview.cost_kop);
    CHECK(world.economy().accounts.open_line(*row, LedgerCode::GiftsBribes) == -gift_preview.cost_kop);

    const sim::cmd::MediateFeud mediation{a, b, sim::FeudMediationMode::Soften, sim::FeudPayment::Money};
    const auto mediation_preview = sim::preview_mediation(world, player, mediation, rules);
    REQUIRE(mediation_preview.allowed);
    REQUIRE(mediation_preview.cost_kop > 0);
    REQUIRE(sim::validate(world, {player, mediation}, rules));
    sim::apply(world, {player, mediation}, rules);
    const auto total = gift_preview.cost_kop + mediation_preview.cost_kop;
    CHECK(world.treasury(account) == kOpeningKop - total);
    CHECK(world.economy().accounts.open_line(*row, LedgerCode::GiftsBribes) == -total);

    auto summary = sim::summary_from_world(world);
    summary.scenario = world.game().setup.scenario_key;
    auto restored = sim::deserialize_save(sim::serialize_save(world, {}, summary));
    REQUIRE(restored);
    const auto resumed = content::assemble_session(
        session, std::move(restored.value().world), std::move(restored.value().pending_internal));
    CHECK(resumed.world().compute_hash() == world.compute_hash());
    CHECK(resumed.world().treasury(account) == kOpeningKop - total);
    CHECK(resumed.world().economy().accounts.opening(*row) == kOpeningKop);
    CHECK(resumed.world().economy().accounts.open_line(*row, LedgerCode::GiftsBribes) == -total);
}

TEST_CASE("succession treasury: a recorded gift replays with the original rivalry and one ledger entry") {
    const auto actor = content::kSuccessionHouses.back().dynasty;
    const auto session = content::SessionContent::succession_v3();
    const auto make_game = [&] {
        return content::assemble_session(session, content::make_succession_v3_scenario(7, actor));
    };
    auto game = make_game();
    const auto& world = game.world();
    REQUIRE(world.feud_rows().size() == 1);
    const auto [a, b] = world.feud_rows().front().key();
    const auto recipient = world.dynasties().head[actor.index()] == a ? b : a;
    const auto cost = game.installed_rules().relations->gift.min_kop;
    sim::ReplayRecorder recorder(7, session.replay_id, world.today(), 1);
    REQUIRE(
        game.submit(sim::Command{actor, sim::cmd::GiftToMember{recipient, sim::FeudPayment::Money, cost}}));
    (void)game.tick();
    recorder.after_tick(game);
    const auto replay = recorder.finish(game);
    CHECK(replay.scenario_id == content::kSuccessionV3ScenarioId);
    CHECK(game.world().treasury(AccountRef::of(actor)) == kOpeningKop - cost);
    auto fresh = make_game();
    const auto played = sim::play_replay(fresh, replay);
    CHECK_MESSAGE(played.ok, played.error);
    CHECK(fresh.world().compute_hash() == game.world().compute_hash());
}

TEST_CASE("succession treasury: an order snapshot sees a pending feud change before charging mediation") {
    const auto actor = content::kSuccessionHouses.front().dynasty;
    auto world = content::make_succession_v3_scenario(7, actor);
    REQUIRE(world.feud_rows().size() == 1);
    const auto [a, b] = world.feud_rows().front().key();
    REQUIRE(world.set_feud_level(b, a, sim::FeudLevel::Cooling, world.today()));
    const auto recovery = pat::core::Fixed32::from_int(10);
    REQUIRE(world.add_opinion(a, b, recovery, sim::kOpinionReasonHeirRivalry));
    REQUIRE(world.add_opinion(b, a, recovery, sim::kOpinionReasonHeirRivalry));
    const auto date = world.today();
    const sim::Command cooling{
        {}, sim::cmd::SetFeudLevel{a, b, sim::FeudLevel::Cooling, sim::FeudChange::Cooled}};
    auto simulation =
        content::assemble_session(content::SessionContent::succession_v3(), std::move(world), {cooling});
    const auto before = simulation.world().compute_hash();
    const auto rules = simulation.installed_rules();
    const auto account = AccountRef::of(actor);
    const auto ledger = simulation.world().resolve_account(account);
    REQUIRE(ledger);
    const sim::cmd::MediateFeud order{a, b, sim::FeudMediationMode::Soften, sim::FeudPayment::Money};
    const auto original = sim::preview_mediation(simulation.world(), actor, order, rules);
    REQUIRE(original.allowed);
    CHECK(original.cost_kop == 9'000);

    const auto projected = simulation.order_snapshot();
    REQUIRE(projected);
    CHECK(projected->today() == date + 1);
    CHECK(projected->feud_effective_level(a, b) == sim::FeudLevel::Cooling);
    CHECK(projected->treasury(account) == kOpeningKop);
    const auto revised = sim::preview_mediation(*projected, actor, order, rules);
    REQUIRE(revised.allowed);
    CHECK(revised.cost_kop == 4'500);

    CHECK(simulation.world().compute_hash() == before);
    CHECK(simulation.world().today() == date);
    CHECK(simulation.tick_count() == 0);
    CHECK(simulation.command_log().size() == 0);
    CHECK(simulation.last_report().tick_index == 0);
    REQUIRE(simulation.pending_internal().size() == 1);
    CHECK(simulation.pending_internal().front() == cooling);

    REQUIRE(simulation.submit({actor, order}));
    const auto& report = simulation.tick();
    CHECK(report.date == projected->today());
    CHECK(report.internal_commands.applied == 1);
    CHECK(report.external_commands.applied == 1);
    CHECK(report.external_commands.rejected == 0);
    CHECK(simulation.world().treasury(account) == kOpeningKop - 4'500);
    CHECK(simulation.world().economy().accounts.open_line(*ledger, LedgerCode::GiftsBribes) == -4'500);
}
