#pragma once

#include "pat/sim/save.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace pat::sim::save_encoding {

struct Payload {
    std::vector<std::uint8_t> bytes;
    std::size_t world_bytes;
};

[[nodiscard]] Payload serialize_payload(const World& world, std::span<const Command> pending_internal);

/// Pack a zstd frame of payload into the current container format.
[[nodiscard]] std::vector<std::uint8_t> encode_container(std::span<const std::uint8_t> payload,
                                                         std::span<const std::uint8_t> compressed,
                                                         const SaveSummary& summary);

}  // namespace pat::sim::save_encoding
