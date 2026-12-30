#include "pat/sim/save.hpp"
#include "pat/stress/army_bench.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>

using namespace pat;

TEST_CASE("stressgen army: controlled production load is deterministic without timing") {
    const stress::ArmyBenchOptions options;
    auto first = stress::make_army_bench_simulation(options);
    auto second = stress::make_army_bench_simulation(options);
    REQUIRE(first);
    REQUIRE(second);
    auto& a = first.value();
    auto& b = second.value();
    CHECK(a.world().army().armies.size() == 300);
    CHECK(a.world().provinces().size() == 100);
    CHECK(a.world().dynasties().size() == 60);
    CHECK(a.world().army_index().by_province.size() == 200);
    CHECK(a.world().army_index().moving.size() == 100);
    CHECK(a.world().army().orders.size() == 100);
    CHECK(a.world().today() == sim::Date::from_ymd(1703, 7, 2));

    std::size_t arrivals = 0;
    for (std::uint32_t day = 0; day < options.days; ++day) {
        const auto work = stress::inspect_army_bench_day(a, a.tick(), options);
        const auto other = stress::inspect_army_bench_day(b, b.tick(), options);
        REQUIRE(work);
        REQUIRE(other);
        CHECK(work.value().applied == other.value().applied);
        CHECK(work.value().pending_marches == 100);
        CHECK(work.value().pending_supply_batches == 100);
        CHECK(work.value().pending_supply_rows == 200);
        CHECK(a.world().compute_hash().total == b.world().compute_hash().total);
        arrivals += work.value().arrivals;
    }
    CHECK(arrivals >= 100);  // Every initially marching army arrives and continues on its real route.
    CHECK(a.world().today() == sim::Date::from_ymd(1703, 7, 16));
    const auto saved = sim::serialize_save(a.world(), a.pending_internal());
    const auto restored = sim::deserialize_save(saved, nullptr, a.army_routes().get());
    REQUIRE(restored);
    CHECK(restored.value().world.compute_hash().total == a.world().compute_hash().total);
    CHECK(restored.value().pending_internal.size() == a.pending_internal().size());
}

TEST_CASE("stressgen army: size report reads real military section payloads") {
    auto generated = stress::make_army_bench_simulation({});
    REQUIRE(generated);
    const auto sizes = stress::army_section_sizes(generated.value().world());
    REQUIRE(sizes);
    CHECK(sizes.value().payload[0] > 0);
    CHECK(sizes.value().payload[1] > 0);
    CHECK(sizes.value().payload[2] > 0);
    CHECK(sizes.value().payload[7] == 0);  // Reserved section 103 is included in the report.
    std::size_t total = 0;
    std::size_t present = 0;
    for (const auto bytes : sizes.value().payload) {
        total += bytes;
        present += bytes != 0 ? 1U : 0U;
    }
    CHECK(sizes.value().payload_bytes == total);
    CHECK(sizes.value().framed_bytes == total + present * 8);
    CHECK(sizes.value().framed_bytes <= 40 * 1024);

    sim::World empty(sim::Date::from_ymd(1703, 7, 1), 666);
    const auto empty_sizes = stress::army_section_sizes(empty);
    REQUIRE(empty_sizes);
    CHECK(empty_sizes.value().payload_bytes == 0);
    CHECK(empty_sizes.value().framed_bytes == 0);
}

TEST_CASE("stressgen army: scaled load and option validation do not run timings") {
    stress::ArmyBenchOptions options;
    options.armies = 30;
    options.days = 1;
    auto generated = stress::make_army_bench_simulation(options);
    REQUIRE(generated);
    const auto work = stress::inspect_army_bench_day(generated.value(), generated.value().tick(), options);
    REQUIRE(work);
    CHECK(work.value().pending_marches == 10);
    CHECK(work.value().pending_supply_rows == 20);

    for (const auto count : std::array<std::uint32_t, 5>{0, 29, 31, 301, 0xFFFFFFFFU}) {
        options.armies = count;
        CHECK_FALSE(stress::make_army_bench_simulation(options));
    }
    options.armies = 300;
    for (const auto days : std::array<std::uint32_t, 3>{0, 15, 0xFFFFFFFFU}) {
        options.days = days;
        CHECK_FALSE(stress::make_army_bench_simulation(options));
    }
}
