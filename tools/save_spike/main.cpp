#include "pat/content/session_assembly.hpp"
#include "pat/game/save_loader.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/stress/economy_generator.hpp"
#include "pat/stress/world_generator.hpp"

#include <chrono>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

#include "codec.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// PSAPI uses the Windows SDK types declared above.
#include <psapi.h>
#endif

namespace {
using namespace pat;
using Clock = std::chrono::steady_clock;
using Time = Clock::time_point;
namespace fs = std::filesystem;

double us(Time begin, Time end) {
    return std::chrono::duration<double, std::micro>(end - begin).count();
}

void memory_at(const char* stage) {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (!GetProcessMemoryInfo(
            GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), counters.cb))
        throw std::runtime_error("GetProcessMemoryInfo failed");
    std::cout << "memory stage=" << stage << " working_set=" << counters.WorkingSetSize
              << " peak_working_set=" << counters.PeakWorkingSetSize << " private=" << counters.PrivateUsage
              << " peak_pagefile=" << counters.PeakPagefileUsage << '\n';
#else
    std::cout << "memory stage=" << stage << " unavailable\n";
#endif
}

void load_variant(const fs::path& directory,
                  const save_spike::CodecVariant& variant,
                  const content::SessionContent& session,
                  std::uint64_t expected_hash) {
    const auto path = save_spike::level_path(directory, variant.level);
    Time read{}, decoded{}, assembled{};
    game::LoadOptions options;
    options.on_progress = [&](const game::LoadProgress& progress) {
        if (progress.stage == game::LoadStage::ReadingHistory) {
            if (progress.percent == 10)
                read = Clock::now();
            if (progress.percent == 60)
                decoded = Clock::now();
        } else if (progress.stage == game::LoadStage::BuildingWorld && progress.percent == 90) {
            assembled = Clock::now();
        }
    };
    const auto begin = Clock::now();
    const auto loaded = game::load_game(path, session, options);
    const auto end = Clock::now();
    if (loaded.outcome != game::LoadOutcome::Ok || !loaded.simulation || !loaded.summary ||
        loaded.summary->world_hash != expected_hash || !loaded.simulation->pending_internal().empty())
        throw std::runtime_error("restoring level " + std::to_string(variant.level) +
                                 " failed: " + loaded.message);
    if (read < begin || decoded < read || assembled < decoded || assembled > end)
        throw std::runtime_error("missing or out-of-order load milestones");
    std::cout << "load level=" << variant.level << " read_us=" << us(begin, read)
              << " decode_us=" << us(read, decoded) << " assemble_us=" << us(decoded, assembled)
              << " verify_us=" << us(assembled, end) << " load_us=" << us(begin, end) << " hash_ok=1\n";
}

void run(const fs::path& directory) {
    stress::WorldConfig config;
    config.seed = 7;
    config.archived = 20'000;
    config.characters = 5'000;
    config.dynasties = 100;
    config.provinces = 400;
    auto generated = stress::generate_world(config);
    if (!generated)
        throw std::runtime_error(generated.error().message);
    auto& world = generated.value();
    stress::EconomyConfig economy;
    economy.enabled = true;
    if (const auto populated = stress::populate_economy(world, economy); !populated)
        throw std::runtime_error(populated.error().message);
    const auto archived = world.characters().ids.retired_count();
    if (world.living().size() != config.characters || archived != config.archived ||
        world.dynasties().size() != config.dynasties || world.provinces().size() != config.provinces ||
        !world.economy_present())
        throw std::runtime_error("generator did not produce the requested world");

    std::cout << std::fixed << std::setprecision(3) << "world seed=" << config.seed
              << " alive=" << world.living().size() << " archived=" << archived
              << " houses=" << world.dynasties().size() << " provinces=" << world.provinces().size()
              << " closed_months=" << economy.closed_months << " schema=" << sim::World::kStateSchema << '\n';
    memory_at("before_copy");
    const auto begin = Clock::now();
    auto snapshot = world.snapshot();
    const auto copied = Clock::now();
    memory_at("with_copy");
    const auto summary_start = Clock::now();
    const auto summary = sim::summary_from_world(*snapshot);
    const auto summary_end = Clock::now();
    if (!summary.world_hash || summary.content_hash != stress::kStressRulesHash)
        throw std::runtime_error("stress content identity missing from summary");
    std::cout << "snapshot copy_us=" << us(begin, copied) << " summary_us=" << us(summary_start, summary_end)
              << " world_hash=" << std::hex << summary.world_hash << std::dec << '\n';

    const auto encoded = save_spike::measure_codec(*snapshot, {}, summary, directory);
    if (!encoded)
        throw std::runtime_error(encoded.error().message);
    memory_at("after_encoding");
    snapshot.reset();
    const auto& report = encoded.value();
    std::cout << "payload raw=" << report.raw_payload_bytes << " core=" << report.world_core_bytes
              << " extension=" << report.world_extension_header_bytes << " pending=" << report.pending_bytes
              << " serialize_us=" << report.serialize_us << '\n';
    for (const auto& section : report.sections)
        std::cout << "section id=" << section.id << " version=" << section.version
                  << " header=" << section.header_bytes << " body=" << section.body_bytes << '\n';

    auto session = content::SessionContent::dynasty();
    session.has_content = true;
    session.content_hash = stress::kStressRulesHash;
    session.economy_rules =
        std::make_shared<const sim::economy::EconomyRules>(sim::economy::EconomyRules::defaults());
    for (const auto& variant : report.variants) {
        std::cout << "save level=" << variant.level << " zstd=" << variant.zstd_bytes
                  << " file=" << variant.file_bytes << " compress_us=" << variant.compress_us
                  << " pack_us=" << variant.pack_us << " atomic_write_us=" << variant.atomic_write_us << '\n';
        load_variant(directory, variant, session, summary.world_hash);
    }
    memory_at("after_loads");
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: save_spike NEW_OUTPUT_DIRECTORY\n";
        return 2;
    }
    try {
        const fs::path directory(argv[1]);
        if (!fs::create_directories(directory))
            throw std::runtime_error("output directory already exists");
        run(directory);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "save_spike: " << e.what() << '\n';
        return 1;
    }
}
