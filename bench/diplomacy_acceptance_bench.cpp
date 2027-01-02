#include "pat/sim/diplomacy/acceptance.hpp"
#include "pat/sim/diplomacy/rules.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/world.hpp"

#include <benchmark/benchmark.h>

#include <array>

namespace pat::bench {
namespace {

void treaty_acceptance(benchmark::State& state) {
    using namespace sim;
    using namespace sim::diplomacy;
    const auto today = Date::from_ymd(1703, 5, 20);
    World world(today, 704);
    if (!world.enable_dynasty_mode() || !world.enable_diplomacy(0)) {
        state.SkipWithError("cannot enable DIP-A1 world");
        return;
    }
    std::array<DynastyId, 3> houses;
    std::array<CharacterId, 3> heads;
    for (std::size_t i = 0; i < houses.size(); ++i) {
        houses[i] = world.create_dynasty({});
        CharacterInit init;
        init.dynasty = houses[i];
        init.birth_date = Date::from_ymd(1670, 1, 1);
        heads[i] = world.create_character(init);
        if (!world.set_dynasty_head(houses[i], heads[i])) {
            state.SkipWithError("cannot create DIP-A1 heads");
            return;
        }
    }
    crisis::Realm realm;
    realm.enabled = 1;
    realm.emperor = heads[2];
    realm.line_house = realm.throne_house = houses[2];
    realm.reign_start = today - 365;
    RelationRow relation;
    relation.a = houses[1];
    relation.b = houses[0];
    relation.trust = 60;
    relation.created = today;
    RelationMod opinion;
    opinion.a = houses[1];
    opinion.b = houses[0];
    opinion.reason = static_cast<std::uint16_t>(RelationReason::Scenario);
    opinion.initial = 40;
    opinion.months_total = opinion.months_left = 12;
    opinion.since = today;
    if (!world.set_crisis_realm(realm) || !world.set_relation(relation) || !world.set_relation_mod(opinion) ||
        !world.set_crisis_suspicion({houses[0], 3000, 1, today})) {
        state.SkipWithError("cannot prepare DIP-A1 terms");
        return;
    }
    const auto rules = DiplomacyRules::defaults();
    TreatyQuery query;
    query.terms.months = 60;
    economy::Breakdown out;
    const auto check =
        evaluate_treaty(world, rules, houses[1], houses[0], OfferKind::Alliance, query, 0, &out);
    if (check.score != 28 || check.threshold != 20 || check.answer != Answer::Accept ||
        check.top[0].code != 20201 || check.top[1].code != 20206 || check.top[2].code != 20203) {
        state.SkipWithError("DIP-A1 acceptance fixture changed");
        return;
    }
    for (auto _ : state) {
        auto result =
            evaluate_treaty(world, rules, houses[1], houses[0], OfferKind::Alliance, query, 0, &out);
        benchmark::DoNotOptimize(result);
        benchmark::DoNotOptimize(out);
    }
    state.SetItemsProcessed(state.iterations());
    state.SetLabel("DIP-A1: seven factors, explanation, threshold and top three; budget <= 10 us");
}

BENCHMARK(treaty_acceptance)->Name("sim.treaty_acceptance")->UseRealTime()->Unit(benchmark::kMicrosecond);

}  // namespace
}  // namespace pat::bench
