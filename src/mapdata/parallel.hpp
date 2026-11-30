#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

// Thread helpers of the map pipeline (PMD2 tiles, map generator). Private to src/mapdata: the
// simulation core never spawns threads outside its scheduler, these are for offline tools and loading.

namespace pat::mapdata::parallel {

/// `requested` workers, or the hardware concurrency (at least 1) when `requested` is 0.
inline unsigned resolve_threads(unsigned requested) {
    if (requested != 0) {
        return requested;
    }
    return std::max(1U, std::thread::hardware_concurrency());
}

/// Runs fn(i) for i in [0, count) on up to `threads` workers (i % workers == worker). The work items
/// must write to disjoint memory; with one worker (or one item) everything runs on the caller.
template <class Fn>
void parallel_for(std::size_t count, unsigned threads, Fn&& fn) {
    const std::size_t workers = std::min<std::size_t>(resolve_threads(threads), count);
    if (workers <= 1) {
        for (std::size_t i = 0; i < count; ++i) {
            fn(i);
        }
        return;
    }
    const auto run = [&](std::size_t first) {
        for (std::size_t i = first; i < count; i += workers) {
            fn(i);
        }
    };
    std::vector<std::thread> pool;
    pool.reserve(workers - 1);
    for (std::size_t w = 1; w < workers; ++w) {
        pool.emplace_back(run, w);
    }
    run(0);
    for (std::thread& t : pool) {
        t.join();
    }
}

/// Runs a() and b() at the same time on two threads when `threads` (resolved) is above 1, else one
/// after the other. They must not write to shared memory.
template <class A, class B>
void run_pair(unsigned threads, A&& a, B&& b) {
    if (threads <= 1) {
        a();
        b();
        return;
    }
    std::thread other([&b] { b(); });
    a();
    other.join();
}

/// Number of bands parallel_bands / parallel_rows use for `rows` rows on `threads` (resolved) workers.
inline unsigned band_count(std::uint32_t rows, unsigned threads) {
    return std::max(1U, std::min<unsigned>(threads, rows));
}

/// Runs fn(band, row_begin, row_end) for band in [0, band_count(rows, threads)) over contiguous row
/// ranges in band order (the ranges partition [0, rows)), one worker per band. Per-band results
/// combined in band order do not depend on the number of threads only if the combination does not.
/// `threads` is used as given: pass resolve_threads() first.
template <class Fn>
void parallel_bands(std::uint32_t rows, unsigned threads, Fn&& fn) {
    threads = band_count(rows, threads);
    if (threads == 1) {
        fn(0U, 0U, rows);
        return;
    }
    std::vector<std::thread> pool;
    pool.reserve(threads);
    for (unsigned t = 0; t < threads; ++t) {
        const std::uint32_t begin =
            static_cast<std::uint32_t>(static_cast<std::uint64_t>(rows) * t / threads);
        const std::uint32_t end =
            static_cast<std::uint32_t>(static_cast<std::uint64_t>(rows) * (t + 1) / threads);
        pool.emplace_back([&fn, t, begin, end] { fn(t, begin, end); });
    }
    for (std::thread& th : pool) {
        th.join();
    }
}

/// Runs fn(row_begin, row_end) over contiguous row ranges on `threads` workers (the ranges partition
/// [0, rows)). `threads` is used as given (at least 1, at most `rows`): pass resolve_threads() first.
template <class Fn>
void parallel_rows(std::uint32_t rows, unsigned threads, Fn&& fn) {
    parallel_bands(
        rows, threads, [&fn](unsigned, std::uint32_t begin, std::uint32_t end) { fn(begin, end); });
}

}  // namespace pat::mapdata::parallel
