#include "pat/sim/save.hpp"
#include "pat/stress/army_bench.hpp"
#include "pat/stress/dataset.hpp"
#include "pat/stress/economy_bench.hpp"
#include "pat/stress/economy_generator.hpp"
#include "pat/stress/events_bench.hpp"

#include <charconv>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "cli_args.hpp"

namespace {

constexpr const char* kUsage = R"(Usage: stressgen --output FILE [options]
  --profile year1|year60|year60x3  Synthetic snapshot (default: year60)
  --seed N                       Reproducible unsigned 64-bit seed (default: 1)
  --provinces N --characters N --dynasties N
  --archived N                   Extra characters who are already dead (dynasty mode, default: 0)
  --armies N --schemes N --contracts N --events N
  --economy                      Fill the economy (E9-T05): population groups, buildings, loans, quotas,
                                 a 12-month statement, incidents. Works with every profile
  --closed-months N              Closed statement months of the economy, 0..12 (default: 12)
  --bench                        Measure the economy state (memory, copy, save, load, checks, the
                                 skeleton of the economy systems) and print a JSON report; implies
                                 --economy. --output is optional: with it the save stays on disk
  --bench-repeats N              Repeats of the cheap operations (default: 30)
  --bench-heavy-repeats N        Repeats of save and load (default: 5)
  --bench-days N                 Days the economy skeleton runs, 1..16000 (default: 400)
  --events-bench                 Measure the event dispatcher (E11-T05) by stage on the generated
                                 world: synthetic sets of 110, 500 and 550 events, a realistic and a
                                 dense stream of commands, the index against the full scan; --bench-days
                                 sets the days (default 365). JSON on stdout.
  --army-bench                   Measure the real daily army systems on a controlled ordinary load;
                                 --armies 30..300 divisible by 3 (default 300), --bench-days 1..14
                                 (default 14), --seed N. No other workload options. JSON on stdout.
  --help                         Show this help

Counts override the profile regardless of argument order. Both --name N and --name=N work.
Writes an E1 PSV1 save and FILE.psl with the synthetic workload, then a JSON summary to stdout.
Timings of benchmarks mean something only in an optimized build.
)";

int fail(const std::string& message) {
    std::fprintf(stderr, "stressgen: %s\n", message.c_str());
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    using namespace pat;
    std::string_view profile = "year60";
    std::filesystem::path output;
    bool economy = false;
    bool bench = false;
    bool events_bench = false;
    bool army_bench = false;
    bool explicit_profile = false;
    std::vector<std::pair<std::string_view, std::string_view>> flags;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--help" || arg == "-h") {
            std::fputs(kUsage, stdout);
            return 0;
        }
        const auto equals = arg.find('=');
        const auto name = arg.substr(0, equals);
        if (name == "--economy" || name == "--bench" || name == "--events-bench" || name == "--army-bench") {
            if (equals != std::string_view::npos) {
                return fail(std::string(name) + " takes no value");
            }
            (name == "--economy"        ? economy
             : name == "--bench"        ? bench
             : name == "--events-bench" ? events_bench
                                        : army_bench) = true;
            continue;
        }
        if (name != "--profile" && name != "--output" && name != "--seed" && name != "--provinces" &&
            name != "--characters" && name != "--dynasties" && name != "--armies" && name != "--schemes" &&
            name != "--contracts" && name != "--events" && name != "--archived" &&
            name != "--closed-months" && name != "--bench-repeats" && name != "--bench-heavy-repeats" &&
            name != "--bench-days") {
            return fail("unknown option: " + std::string(name));
        }
        std::string_view value;
        if (equals != std::string_view::npos) {
            value = arg.substr(equals + 1);
        } else if (i + 1 < argc) {
            value = argv[++i];
        }
        if (value.empty()) {
            return fail("missing value for " + std::string(name));
        }
        if (name == "--profile") {
            profile = value;
            explicit_profile = true;
        } else if (name == "--output") {
            output = value;
        } else {
            flags.emplace_back(name, value);
        }
    }
    auto preset = stress::profile_config(profile);
    if (!preset) {
        return fail(preset.error().message);
    }
    auto config = preset.value();
    config.economy.enabled = economy || bench;
    stress::EconomyBenchOptions bench_options;
    stress::ArmyBenchOptions army_options;
    if (army_bench && (economy || bench || events_bench || explicit_profile || !output.empty())) {
        return fail("--army-bench accepts only --armies, --bench-days and --seed");
    }
    for (const auto& [name, text] : flags) {
        if (army_bench && name != "--armies" && name != "--bench-days" && name != "--seed") {
            return fail("--army-bench accepts only --armies, --bench-days and --seed");
        }
        const auto parsed = pat::tools::parse_u64(text);
        if (!parsed) {
            return fail(std::string(name) + " requires an unsigned integer");
        }
        const std::uint64_t value = *parsed;
        if (name == "--seed") {
            config.world.seed = value;
            army_options.seed = value;
            continue;
        }
        if (value > std::numeric_limits<std::uint32_t>::max()) {
            return fail(std::string(name) + " is too large");
        }
        auto count = static_cast<std::uint32_t>(value);
        if (name == "--provinces") {
            config.world.provinces = count;
        } else if (name == "--characters") {
            config.world.characters = count;
        } else if (name == "--dynasties") {
            config.world.dynasties = count;
        } else if (name == "--archived") {
            config.world.archived = count;
        } else if (name == "--armies") {
            config.armies = count;
            army_options.armies = count;
        } else if (name == "--schemes") {
            config.schemes = count;
        } else if (name == "--contracts") {
            config.contracts = count;
        } else if (name == "--events") {
            config.events = count;
        } else if (name == "--closed-months") {
            config.economy.closed_months = count;
        } else if (name == "--bench-repeats") {
            bench_options.repeats = count;
        } else if (name == "--bench-heavy-repeats") {
            bench_options.heavy_repeats = count;
        } else if (name == "--bench-days") {
            bench_options.days = count;
            army_options.days = count;
        }
    }
    if (army_bench) {
        const auto report = stress::run_army_bench(army_options);
        if (!report) {
            return fail(report.error().message);
        }
        std::printf("%s\n", report.value().c_str());
        return 0;
    }
    if (events_bench) {
        stress::EventsBenchOptions events_options;
        if (bench_options.days != stress::EconomyBenchOptions{}.days) {
            events_options.days = bench_options.days;
        }
        const auto report = stress::run_events_bench(config, events_options);
        if (!report) {
            return fail(report.error().message);
        }
        std::printf("%s\n", report.value().c_str());
        return 0;
    }
    if (bench) {
        if (output.empty()) {  // a temporary file for the disk timings
            std::error_code ignored;
            bench_options.scratch =
                std::filesystem::temp_directory_path(ignored) / "patriarch-stressgen-bench.psv";
            bench_options.remove_scratch = true;
        } else {
            bench_options.scratch = output;
        }
        const auto report = stress::run_economy_bench(config, bench_options);
        if (!report) {
            return fail(report.error().message);
        }
        std::printf("%s\n", report.value().c_str());
        return 0;
    }
    if (output.empty()) {
        return fail("--output FILE is required (see --help)");
    }
    const auto start = std::chrono::steady_clock::now();
    auto generated = stress::generate(config);
    const auto stop = std::chrono::steady_clock::now();
    if (!generated) {
        return fail(generated.error().message);
    }
    const auto& dataset = generated.value();
    const auto save = sim::serialize_save(dataset.world);
    const auto workload = stress::serialize_workload(dataset.world, dataset.workload);
    if (const auto result = sim::write_file_atomic(output, save); !result) {
        return fail(result.error().message);
    }
    auto companion = output;
    companion += ".psl";
    if (const auto result = sim::write_file_atomic(companion, workload); !result) {
        return fail(result.error().message);
    }
    const auto milliseconds = std::chrono::duration<double, std::milli>(stop - start).count();
    const auto world_hash = dataset.world.compute_hash().total;
    const auto hash = stress::compute_hash(dataset);
    std::printf("{\"profile\":\"%.*s\",\"seed\":%llu,\"date\":\"%s\","
                "\"provinces\":%u,\"characters\":%u,\"archived\":%u,\"dynasties\":%u,"
                "\"armies\":%u,\"schemes\":%u,\"contracts\":%u,\"events\":%u,"
                "\"world_hash\":\"%016llx\",\"dataset_hash\":\"%016llx\","
                "\"generation_ms\":%.3f,\"save_bytes\":%zu,\"workload_bytes\":%zu",
                static_cast<int>(profile.size()),
                profile.data(),
                static_cast<unsigned long long>(config.world.seed),
                sim::to_string(dataset.world.today()).c_str(),
                config.world.provinces,
                config.world.characters,
                config.world.archived,
                config.world.dynasties,
                config.armies,
                config.schemes,
                config.contracts,
                config.events,
                static_cast<unsigned long long>(world_hash),
                static_cast<unsigned long long>(hash),
                milliseconds,
                save.size(),
                workload.size());
    if (config.economy.enabled) {
        // E9-T05: the counters of economy-model section 14. Bytes are the elements in use.
        const auto memory = stress::economy_memory(dataset.world);
        const auto economy_hash =
            dataset.world.compute_hash().ext[static_cast<std::size_t>(sim::ExtPart::Economy)];
        std::printf(",\"economy\":true,\"closed_months\":%u,\"economy_hash\":\"%016llx\","
                    "\"economy_bytes\":%zu,\"bytes_per_province\":%.1f,"
                    "\"bytes_per_province_without_ledger\":%.1f,\"ledger_bytes\":%zu",
                    config.economy.closed_months,
                    static_cast<unsigned long long>(economy_hash),
                    memory.used_total(),
                    memory.provinces == 0
                        ? 0.0
                        : static_cast<double>(memory.used_total()) / static_cast<double>(memory.provinces),
                    memory.provinces == 0 ? 0.0
                                          : static_cast<double>(memory.used_without_ledger()) /
                                                static_cast<double>(memory.provinces),
                    memory.ledger_bytes);
    }
    std::printf("}\n");
    return 0;
}
