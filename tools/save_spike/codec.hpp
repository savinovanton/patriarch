#pragma once

#include "pat/core/result.hpp"
#include "pat/sim/save.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace pat::save_spike {

struct SectionMetrics {
    std::uint16_t id;
    std::uint16_t version;
    std::size_t body_bytes;
    std::size_t header_bytes;
};

struct CodecVariant {
    int level;
    std::size_t zstd_bytes;
    std::size_t file_bytes;
    double compress_us;
    double pack_us;
    double atomic_write_us;
};

struct CodecMetrics {
    std::size_t raw_payload_bytes = 0;
    std::size_t world_core_bytes = 0;
    std::size_t world_extension_header_bytes = 0;
    std::size_t pending_bytes = 0;
    double serialize_us = 0;
    std::vector<SectionMetrics> sections;
    std::vector<CodecVariant> variants;
};

[[nodiscard]] std::filesystem::path level_path(const std::filesystem::path& directory, int level);

/// Serialize once and time compression, container packing and create-only atomic writes separately.
/// The caller provides a dedicated, existing output directory.
[[nodiscard]] core::Result<CodecMetrics> measure_codec(const sim::World& world,
                                                       std::span<const sim::Command> pending,
                                                       const sim::SaveSummary& summary,
                                                       const std::filesystem::path& output_directory);

}  // namespace pat::save_spike
