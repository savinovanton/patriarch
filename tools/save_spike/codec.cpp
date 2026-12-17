#include "codec.hpp"

#include "pat/core/compress.hpp"
#include "pat/core/file_io.hpp"

#include <array>
#include <chrono>
#include <ratio>
#include <string>
#include <system_error>
#include <utility>

#include "save_encoding.hpp"
#include "save_sections.hpp"

namespace pat::save_spike {
namespace {

using Clock = std::chrono::steady_clock;

double elapsed_us(Clock::time_point start) {
    return std::chrono::duration<double, std::micro>(Clock::now() - start).count();
}

bool path_is_absent(const std::filesystem::path& path) {
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    return status.type() == std::filesystem::file_type::not_found &&
           (!ec || ec == std::errc::no_such_file_or_directory);
}

}  // namespace

std::filesystem::path level_path(const std::filesystem::path& directory, int level) {
    return directory / ("level-" + std::to_string(level) + ".psv");
}

core::Result<CodecMetrics> measure_codec(const sim::World& world,
                                         std::span<const sim::Command> pending,
                                         const sim::SaveSummary& summary,
                                         const std::filesystem::path& output_directory) {
    using R = core::Result<CodecMetrics>;
    constexpr std::array levels{1, 3, 6};
    std::array<std::filesystem::path, levels.size()> paths;
    for (std::size_t i = 0; i < levels.size(); ++i) {
        paths[i] = level_path(output_directory, levels[i]);
        auto temp = paths[i];
        temp += ".tmp";
        if (!path_is_absent(paths[i]) || !path_is_absent(temp)) {
            return R::err(
                {1, "codec output or its temporary path is unavailable: " + paths[i].filename().string()});
        }
    }

    CodecMetrics metrics;
    const auto serialize_start = Clock::now();
    const auto payload = sim::save_encoding::serialize_payload(world, pending);
    metrics.serialize_us = elapsed_us(serialize_start);
    metrics.raw_payload_bytes = payload.bytes.size();
    if (payload.world_bytes > metrics.raw_payload_bytes ||
        metrics.raw_payload_bytes - payload.world_bytes < sizeof(std::uint32_t)) {
        return R::err({2, "save payload is missing the pending command count"});
    }
    const auto world_bytes = std::span<const std::uint8_t>(payload.bytes).first(payload.world_bytes);
    const auto layout = save_tools::locate_sections(world_bytes);
    if (!layout || layout->end != world_bytes.size()) {
        return R::err({2, "world section framing does not match the serialized world size"});
    }

    metrics.world_core_bytes = layout->core_end;
    metrics.world_extension_header_bytes = layout->count_at + sizeof(std::uint16_t) - layout->core_end;
    metrics.pending_bytes = metrics.raw_payload_bytes - payload.world_bytes;
    metrics.sections.reserve(layout->rows.size());
    std::size_t accounted_bytes =
        metrics.world_core_bytes + metrics.world_extension_header_bytes + metrics.pending_bytes;
    for (const auto& row : layout->rows) {
        metrics.sections.push_back({row.id, row.version, row.body.size(), row.header_bytes});
        accounted_bytes += row.header_bytes + row.body.size();
    }
    if (accounted_bytes != metrics.raw_payload_bytes) {
        return R::err({2, "world core, sections and pending commands do not cover the save payload"});
    }

    core::AtomicWriteOptions write_options;
    write_options.create_only = true;
    metrics.variants.reserve(levels.size());
    for (std::size_t i = 0; i < levels.size(); ++i) {
        const auto compress_start = Clock::now();
        const auto compressed = core::compress(payload.bytes, levels[i]);
        const auto compress_us = elapsed_us(compress_start);
        if (compressed.empty()) {
            return R::err({3, "zstd compression failed at level " + std::to_string(levels[i])});
        }

        const auto pack_start = Clock::now();
        const auto container = sim::save_encoding::encode_container(payload.bytes, compressed, summary);
        const auto pack_us = elapsed_us(pack_start);

        const auto write_start = Clock::now();
        const auto written = core::write_file_atomic(paths[i], container, write_options);
        const auto atomic_write_us = elapsed_us(write_start);
        if (!written) {
            std::string message = "cannot publish codec output " + paths[i].filename().string();
            if (written.error().ec) {
                message += " (" + written.error().ec.message() + ")";
            }
            return R::err({4, std::move(message)});
        }
        metrics.variants.push_back(
            {levels[i], compressed.size(), container.size(), compress_us, pack_us, atomic_write_us});
    }
    return R::ok(std::move(metrics));
}

}  // namespace pat::save_spike
