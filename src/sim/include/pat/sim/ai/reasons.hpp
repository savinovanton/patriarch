#pragma once

#include "pat/core/detail/wide_math.hpp"
#include "pat/sim/ai/tables.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace pat::sim::ai {
/// Up to three nonzero terms, strongest absolute value first. Equal values retain the tree's
/// canonical node order. The root is excluded; direct_only also excludes its grandchildren.
/// Empty slots contain kNoNode. include_zero fills them with canonical zero-valued terms.
/// Selection uses the original int64 values before log narrowing.
[[nodiscard]] inline std::array<economy::NodeIndex, 3> strongest_terms(const economy::Breakdown& breakdown,
                                                                       bool direct_only = false,
                                                                       bool include_zero = false) noexcept {
    std::array<economy::NodeIndex, 3> top{economy::kNoNode, economy::kNoNode, economy::kNoNode};
    for (economy::NodeIndex index = 1; index < breakdown.size(); ++index) {
        const auto& row = breakdown.node(index);
        if ((!include_zero && row.value == 0) || (direct_only && row.parent != economy::kRootNode)) {
            continue;
        }
        const auto magnitude = core::detail::abs_u64(row.value);
        std::size_t position = 0;
        while (position < top.size() && top[position] != economy::kNoNode &&
               core::detail::abs_u64(breakdown.node(top[position]).value) >= magnitude) {
            ++position;
        }
        if (position == top.size()) {
            continue;
        }
        for (auto next = top.size() - 1; next > position; --next) {
            top[next] = top[next - 1];
        }
        top[position] = index;
    }
    return top;
}

/// Compact journal form of strongest_terms; out-of-range values saturate before narrowing.
[[nodiscard]] inline std::array<TopTerm, 3> top_terms(const economy::Breakdown& breakdown) noexcept {
    std::array<TopTerm, 3> top{};
    const auto selected = strongest_terms(breakdown);
    for (std::size_t i = 0; i < selected.size(); ++i) {
        if (selected[i] == economy::kNoNode) {
            continue;
        }
        const auto& row = breakdown.node(selected[i]);
        top[i] = {
            row.code,
            static_cast<std::int32_t>(std::clamp<std::int64_t>(row.value,
                                                               std::numeric_limits<std::int32_t>::min(),
                                                               std::numeric_limits<std::int32_t>::max()))};
    }
    return top;
}
}  // namespace pat::sim::ai
