#pragma once

#include "pat/sim/army/tables.hpp"
#include "pat/sim/command.hpp"

#include <variant>

namespace pat::test::army {

/// Zero means the command does not address an existing regiment.
[[nodiscard]] inline sim::army::ArmyId ordered_army(const sim::Command& command) {
    return std::visit(
        [](const auto& order) -> sim::army::ArmyId {
            if constexpr (requires { order.army; })
                return order.army;
            else
                return 0;
        },
        command.payload);
}

}  // namespace pat::test::army
