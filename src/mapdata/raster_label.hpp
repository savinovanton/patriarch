#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

#include "parallel.hpp"

// Private helper of the map layers: labelling and counting of 4-connected regions in a raster.

namespace pat::mapdata::raster {

/// Labels the 4-connected components of pixels with equal non-zero `klass` (pixels of different
/// classes never join) in raster order of their first pixel: label[i] = 1..N, 0 where klass is 0.
/// Returns N; `overflow` is set (and labelling stops) if there are more than a u16 can number.
/// `K` is std::uint8_t (masks) or std::uint16_t (zone ids of the historical layer, Geo-7).
template <class K>
std::size_t label_components_of(std::size_t width,
                                std::span<const K> klass,
                                std::vector<std::uint16_t>& label,
                                bool& overflow) {
    const std::size_t n = klass.size();
    label.assign(n, 0);
    overflow = false;
    std::size_t count = 0;
    std::vector<std::size_t> stack;
    for (std::size_t start = 0; start < n; ++start) {
        const K k = klass[start];
        if (k == 0 || label[start] != 0) {
            continue;
        }
        if (count == std::numeric_limits<std::uint16_t>::max()) {
            overflow = true;
            return count;
        }
        const auto id = static_cast<std::uint16_t>(++count);
        label[start] = id;
        stack.push_back(start);
        while (!stack.empty()) {
            const std::size_t i = stack.back();
            stack.pop_back();
            const auto visit = [&](std::size_t j) {
                if (klass[j] == k && label[j] == 0) {
                    label[j] = id;
                    stack.push_back(j);
                }
            };
            const std::size_t x = i % width;
            if (x > 0) {
                visit(i - 1);
            }
            if (x + 1 < width) {
                visit(i + 1);
            }
            if (i >= width) {
                visit(i - width);
            }
            if (i + width < n) {
                visit(i + width);
            }
        }
    }
    return count;
}

inline std::size_t label_components(std::size_t width,
                                    std::span<const std::uint8_t> klass,
                                    std::vector<std::uint16_t>& label,
                                    bool& overflow) {
    return label_components_of(width, klass, label, overflow);
}

inline std::size_t label_components(std::size_t width,
                                    std::span<const std::uint16_t> klass,
                                    std::vector<std::uint16_t>& label,
                                    bool& overflow) {
    return label_components_of(width, klass, label, overflow);
}

namespace detail {

/// A horizontal run [x0, x1) of equal non-zero values in one row.
struct Run {
    std::uint32_t x0 = 0;
    std::uint32_t x1 = 0;
    std::uint16_t value = 0;
};

inline std::uint32_t find_root(std::vector<std::uint32_t>& parent, std::uint32_t i) {
    while (parent[i] != i) {
        parent[i] = parent[parent[i]];
        i = parent[i];
    }
    return i;
}

inline void unite(std::vector<std::uint32_t>& parent, std::uint32_t a, std::uint32_t b) {
    a = find_root(parent, a);
    b = find_root(parent, b);
    if (a < b) {
        parent[b] = a;
    } else if (b < a) {
        parent[a] = b;
    }
}

/// Joins the runs [a0, a1) of one row with the runs [b0, b1) of the row below where they share an
/// edge (overlapping x ranges) and a value.
inline void join_rows(const std::vector<Run>& runs,
                      std::vector<std::uint32_t>& parent,
                      std::size_t a0,
                      std::size_t a1,
                      std::size_t b0,
                      std::size_t b1) {
    std::size_t i = a0;
    std::size_t j = b0;
    while (i < a1 && j < b1) {
        const Run& up = runs[i];
        const Run& down = runs[j];
        if (up.x1 <= down.x0) {
            ++i;
            continue;
        }
        if (down.x1 <= up.x0) {
            ++j;
            continue;
        }
        if (up.value == down.value) {
            unite(parent, static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(j));
        }
        if (up.x1 < down.x1) {
            ++i;
        } else {
            ++j;
        }
    }
}

}  // namespace detail

/// Counts the 4-connected regions of every non-zero value of a width x height raster: result[v] for
/// v in [0, max_value] (result[0] stays 0; values above max_value are ignored, callers reject them
/// first). Row bands are labelled on `threads` workers (already resolved) with union-find over
/// horizontal runs and then joined across the band seams. The counts are a property of the raster,
/// so they do not depend on `threads`.
inline std::vector<std::uint32_t> count_regions(std::uint32_t width,
                                                std::uint32_t height,
                                                std::span<const std::uint16_t> values,
                                                std::size_t max_value,
                                                unsigned threads) {
    using detail::Run;
    std::vector<std::uint32_t> count(max_value + 1, 0);
    if (width == 0 || height == 0) {
        return count;
    }
    struct Band {
        std::vector<Run> runs;
        std::vector<std::uint32_t> parent;
        std::size_t first_row_end = 0;   ///< runs of the band's first row: [0, first_row_end)
        std::size_t last_row_begin = 0;  ///< runs of its last row: [last_row_begin, runs.size())
    };
    std::vector<Band> bands(parallel::band_count(height, threads));
    parallel::parallel_bands(height, threads, [&](unsigned b, std::uint32_t y0, std::uint32_t y1) {
        Band& band = bands[b];
        std::size_t prev_begin = 0;
        std::size_t prev_end = 0;
        for (std::uint32_t y = y0; y < y1; ++y) {
            const std::size_t row_begin = band.runs.size();
            const std::uint16_t* row = values.data() + (static_cast<std::size_t>(y) * width);
            std::uint32_t x = 0;
            while (x < width) {
                const std::uint16_t v = row[x];
                const std::uint32_t start = x;
                while (x < width && row[x] == v) {
                    ++x;
                }
                if (v != 0 && v <= max_value) {
                    band.runs.push_back(Run{start, x, v});
                    band.parent.push_back(static_cast<std::uint32_t>(band.parent.size()));
                }
            }
            const std::size_t row_end = band.runs.size();
            if (y == y0) {
                band.first_row_end = row_end;
            } else {
                detail::join_rows(band.runs, band.parent, prev_begin, prev_end, row_begin, row_end);
            }
            prev_begin = row_begin;
            prev_end = row_end;
        }
        band.last_row_begin = prev_begin;
    });

    // One run list with global indices, then the seams between neighbouring bands.
    std::size_t total = 0;
    for (const Band& band : bands) {
        total += band.runs.size();
    }
    std::vector<Run> runs;
    std::vector<std::uint32_t> parent;
    runs.reserve(total);
    parent.reserve(total);
    std::vector<std::size_t> offset(bands.size(), 0);
    for (std::size_t b = 0; b < bands.size(); ++b) {
        offset[b] = runs.size();
        const auto base = static_cast<std::uint32_t>(runs.size());
        runs.insert(runs.end(), bands[b].runs.begin(), bands[b].runs.end());
        for (const std::uint32_t p : bands[b].parent) {
            parent.push_back(base + p);
        }
        bands[b].runs = {};
        bands[b].parent = {};
    }
    for (std::size_t b = 1; b < bands.size(); ++b) {
        detail::join_rows(runs,
                          parent,
                          offset[b - 1] + bands[b - 1].last_row_begin,
                          offset[b],
                          offset[b],
                          offset[b] + bands[b].first_row_end);
    }
    for (std::size_t i = 0; i < runs.size(); ++i) {
        if (detail::find_root(parent, static_cast<std::uint32_t>(i)) == i) {
            ++count[runs[i].value];
        }
    }
    return count;
}

}  // namespace pat::mapdata::raster
