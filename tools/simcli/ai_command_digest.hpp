#pragma once

#include "pat/core/hash_stream.hpp"
#include "pat/sim/command_log.hpp"

#include <cstdint>
#include <span>
#include <variant>

namespace pat::simcli {
// Last-day orders have already been applied, but their rejection receipts are one boundary later.
// Count only these receipts without advancing the simulation into the next reporting period.
[[nodiscard]] inline std::uint64_t observed_race_rejections(std::uint32_t committed,
                                                            std::span<const sim::Command> pending) {
    std::uint64_t result = committed;
    for (const auto& order : pending) {
        if (std::holds_alternative<sim::cmd::AgentCommandRejected>(order.payload))
            ++result;
    }
    return result;
}

/// Hash the ordered emissions on their decision dates using the canonical command encoding.
class AiCommandDigest {
public:
    void append(sim::Date day, const sim::Command& order) {
        core::ByteWriter encoded;
        sim::write_command(encoded, order);
        hash_.i32(day.days());
        hash_.bytes(encoded.data());
    }

    [[nodiscard]] std::uint64_t value() const { return hash_.value(); }

private:
    core::HashStream hash_;
};
}  // namespace pat::simcli
