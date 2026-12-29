// simcli - headless runner for the simulation core (E1-T11).
//
// Runs the demo and M1 scenarios without graphics. See --help for the options.

#include "pat/content/campaign.hpp"
#include "pat/content/demography_content.hpp"
#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/load_errors.hpp"
#include "pat/content/m1_hot_reload.hpp"
#include "pat/content/m1_scenario.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/core/bytes.hpp"
#include "pat/core/log.hpp"
#include "pat/mapdata/map_format.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/mapdata/map_migrate.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/demo_scenario.hpp"
#include "pat/sim/events/dev_console.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/game/score_system.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/runner.hpp"
#include "pat/sim/save.hpp"
#include "pat/stress/world_generator.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <format>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "ai_only.hpp"
#include "ai_report.hpp"
#include "campaign_statistics.hpp"
#include "cli_args.hpp"
#include "dynasty_statistics.hpp"
#include "event_statistics.hpp"

namespace {

using namespace pat::sim;
using Clock = std::chrono::steady_clock;

enum ExitCode : int {
    kOk = 0,
    kUsageOrIoError = 1,
    kReplayDiverged = 2,
    kDeterminismFailed = 3,
    kBadSave = 4,
};

enum class ScenarioKind { Demo, Dynasty, DynastyLegacy, M1, M1Demo };

bool uses_m1_data(ScenarioKind kind) {
    return kind == ScenarioKind::M1 || kind == ScenarioKind::M1Demo;
}

struct Options {
    demo::Config scenario;
    ScenarioKind scenario_kind = ScenarioKind::Demo;
    bool demo_sizes_set = false;
    std::optional<std::string> data_path;
    std::optional<std::string> map_path;
    std::optional<std::string> player_house;
    std::optional<std::string> founder_path;
    std::optional<std::string> goal;
    std::optional<std::string> secondary_goal;
    std::optional<std::uint8_t> ai_difficulty;
    int days = 365;
    int campaign_years = 0;
    std::optional<std::string> speed;  // "1".."5" or "unlimited": run through the threaded runner
    int checkpoint_interval = 30;
    std::optional<std::string> record_path;
    std::optional<std::string> replay_path;
    std::optional<std::string> save_path;
    std::optional<std::string> load_path;
    bool dynasty_stats = false;
    std::optional<std::string> dynasty_calibration;
    bool verify_determinism = false;
    bool verify_save_resume = false;
    std::vector<int> save_days;
    bool print_state_schema = false;
    bool telemetry = false;
    std::size_t telemetry_window = 1024;
    bool telemetry_window_set = false;
    std::optional<std::string> telemetry_json;
    std::optional<std::string> telemetry_csv;
    pat::simcli::AiReportFilter ai_filter;
    bool ai_explain = false;
    std::optional<std::string> ai_log;

    [[nodiscard]] bool requests_ai_report() const { return ai_explain || ai_log.has_value(); }
    [[nodiscard]] bool csv_stdout() const { return ai_log == "-"; }
    bool hash_only = false;
    bool quiet = false;
    bool help = false;
};

constexpr const char* kUsage = R"(simcli - headless runner for the Patriarch simulation core

Usage: simcli [options]
       simcli --ai-only --scenario m1 --years Y --seeds N [AI-only options]
       simcli events run (--ai-only | --player-house KEY) --years N [--samples N] [--seed N] [--roster KEY]
       simcli events list|lint|fire <id> [scope]|console <command> [--dev] [--data DIR]

Scenario:
  --scenario NAME       demo (default), dynasty (1703 dynasty scenario),
                        dynasty-legacy (synthetic stress world), m1 (alias: boyar_plot)
                        or m1_demo (legacy economy observer without a court)
  --seed N              random seed (default 1)
  --dynasties N         demo: number of dynasties (default 8)
  --provinces N         demo: number of provinces (default 80)
  --characters N        demo: initial characters per dynasty (default 6)
  --data DIR            M1: content directory (default: the project's data directory)
  --map FILE            M1: read PMD1 or either file of a keyed PMD2 map (default: generated M1 map)
  --player KEY          M1: play a named house (--house is an alias)
  --found FILE          M1: found a house from a .pd file instead of selecting a house
  --goal KEY            primary campaign goal (default: scenario goal)
  --secondary KEY       optional second campaign goal
  --ai-difficulty N     campaign AI difficulty, 2 until planners are enabled

AI-only campaign harness:
  --ai-only             run independent M1 AI campaigns (observer by default)
  --years Y             years per campaign (default 2; 1..2732)
  --seeds N             number of consecutive seeds (default 1)
  --difficulty N        AI difficulty, 1..3 (default 2)
  --archetypes rotate   rotate house archetypes by seed
  --house-autopilot     give the first playable house to autopilot
  --player KEY          choose the autopilot house (requires --house-autopilot)
  --format json|csv     report format (default json)
  --baseline FILE       compare with a pre-existing approved report
  --check-limits        fail if report limits are exceeded
  --ai-explain [N]      write final per-seed decisions to stderr; accepts --from and --to
                        accepts --seed, --data, --map; excludes other run modes

Run:
  --days N              number of days to simulate after campaign setup (default 365)
  --speed S             use the threaded runner: unlimited (exactly N days) or 1..5 (paced,
                        runs until at least N days have passed)

Files:
  --record FILE         write a replay (checkpoint every --checkpoint ticks, default 30)
  --replay FILE         verify a replay instead of running a new session
  --save FILE           save the final state
  --load FILE           start from a saved state (cannot be combined with --record)

Checks and output:
  --ai-explain [N]      explain saved decisions for all houses or house ID N (also --house N)
  --ai-log [FILE]       export decisions to CSV (default or -: stdout). On --load these two
                        reports inspect the saved day unless --days is given explicitly
  --from YYYY-MM-DD     first Julian date in AI reports (inclusive)
  --to YYYY-MM-DD       last Julian date in AI reports (inclusive)
  --telemetry           collect/print subsystem timings (off by default, inclusive nanoseconds)
  --telemetry-window N  retain the last N ticks (1..16384, default 1024)
  --telemetry-json FILE write the telemetry summary as JSON (implies --telemetry)
  --telemetry-csv FILE  write the same summary as CSV (implies --telemetry)
  --campaign-years N    report through the Nth anniversary (M1 observer or passive --player/--found)
  --dynasty-stats       report a fresh direct dynasty run over exactly --days days
  --dynasty-calibration DIR  use E8 and demography_rules from DIR for --dynasty-stats only
  --verify-determinism  run the scenario several ways and require identical hashes
  --verify-save-resume  save, load and run to --days, then compare with a continuous run
  --save-day N          save after this many days (repeatable, defaults to half of --days)
  --print-state-schema  print the schema written by this build and exit
  --hash-only           print only the final state hash
  --quiet               print nothing but errors
  --help                show this text

Exit codes: 0 ok, 1 usage or I/O error, 2 replay diverged, 3 determinism check failed, 4 bad save
)";

// Protect existing inputs and other outputs, including aliases and relative paths to new files.
bool same_file(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code ec;
    if (std::filesystem::equivalent(a, b, ec))
        return true;
    const auto normalized = [](const std::filesystem::path& path) {
        std::error_code error;
        const auto absolute = std::filesystem::absolute(path, error);
        if (error)
            return std::filesystem::path{};
        const auto resolved = std::filesystem::weakly_canonical(absolute, error);
        return error ? std::filesystem::path{} : resolved;
    };
    const auto first = normalized(a);
    const auto second = normalized(b);
    if (first.empty() || second.empty())
        return true;
#ifdef _WIN32
    return _wcsicmp(first.c_str(), second.c_str()) == 0;
#else
    return first == second;
#endif
}

bool set_report_house(pat::simcli::AiReportFilter& filter, std::string_view value) {
    const auto id = pat::tools::parse_u64(value);
    if (!id || *id >= std::numeric_limits<std::uint32_t>::max() || filter.house)
        return false;
    filter.house = DynastyId(static_cast<std::uint32_t>(*id));
    return true;
}

bool optional_value(int argc, char** argv, int i) {
    return i + 1 < argc && !std::string_view(argv[i + 1]).starts_with("--") &&
           std::string_view(argv[i + 1]) != "-h";
}

std::string
parse_report_option(int argc, char** argv, int& i, pat::simcli::AiReportFilter& filter, bool& explain) {
    const std::string_view arg = argv[i];
    if (arg == "--ai-explain") {
        if (explain || (optional_value(argc, argv, i) && !set_report_house(filter, argv[++i])))
            return "--ai-explain takes at most one numeric house ID";
        explain = true;
    } else {
        auto& bound = arg == "--from" ? filter.from : filter.to;
        const auto date = events::console_date(i + 1 < argc ? argv[++i] : "");
        if (bound || !date)
            return std::format("{} needs one Julian YYYY-MM-DD date", arg);
        bound = *date;
    }
    return {};
}

std::string check_report_dates(const pat::simcli::AiReportFilter& filter, bool requested) {
    if (!requested && (filter.from || filter.to))
        return "--from and --to require --ai-explain or --ai-log";
    if (filter.from && filter.to && *filter.from > *filter.to)
        return "--from cannot be later than --to";
    return {};
}

/// Returns an error message, or an empty string on success.
std::string parse_args(int argc, char** argv, Options& options) {
    bool explicit_days = false;
    std::optional<std::string> house;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];

        // Options that take a value read it from the next argument.
        const auto takes_value = [&](std::string_view name, std::string& out) -> bool {
            if (arg != name) {
                return false;
            }
            if (i + 1 >= argc) {
                out = "<missing>";
                return true;
            }
            out = argv[++i];
            return true;
        };

        std::string text;
        std::uint64_t n = 0;
        const auto number =
            [&](std::string_view name) -> int {  // 0 = not this option, 1 = ok, -1 = bad value
            if (!takes_value(name, text)) {
                return 0;
            }
            const auto parsed = pat::tools::parse_u64(text);
            if (!parsed) {
                return -1;
            }
            n = *parsed;
            return 1;
        };

        if (arg == "--help" || arg == "-h") {
            options.help = true;
        } else if (arg == "--ai-explain" || arg == "--from" || arg == "--to") {
            if (const auto error = parse_report_option(argc, argv, i, options.ai_filter, options.ai_explain);
                !error.empty())
                return error;
        } else if (arg == "--ai-log") {
            if (options.ai_log)
                return "supply --ai-log once";
            options.ai_log = optional_value(argc, argv, i) ? argv[++i] : "-";
        } else if (arg == "--dynasty-stats") {
            options.dynasty_stats = true;
        } else if (arg == "--verify-determinism") {
            options.verify_determinism = true;
        } else if (arg == "--verify-save-resume") {
            options.verify_save_resume = true;
        } else if (arg == "--print-state-schema") {
            options.print_state_schema = true;
        } else if (arg == "--telemetry") {
            options.telemetry = true;
        } else if (arg == "--hash-only") {
            options.hash_only = true;
        } else if (arg == "--quiet") {
            options.quiet = true;
        } else if (takes_value("--scenario", text)) {
            if (text == "demo") {
                options.scenario_kind = ScenarioKind::Demo;
            } else if (text == "dynasty") {
                options.scenario_kind = ScenarioKind::Dynasty;
            } else if (text == "dynasty-legacy") {
                options.scenario_kind = ScenarioKind::DynastyLegacy;
            } else if (text == "m1" || text == "boyar_plot") {
                options.scenario_kind = ScenarioKind::M1;
            } else if (text == "m1_demo") {
                options.scenario_kind = ScenarioKind::M1Demo;
            } else {
                return "--scenario must be demo, dynasty, dynasty-legacy, m1, boyar_plot or m1_demo";
            }
        } else if (takes_value("--dynasty-calibration", text)) {
            options.dynasty_calibration = text;
        } else if (takes_value("--data", text)) {
            options.data_path = text;
        } else if (takes_value("--map", text)) {
            options.map_path = text;
        } else if (takes_value("--house", text)) {
            if (house)
                return "supply --house once";
            house = text;
        } else if (takes_value("--player", text)) {
            if (options.player_house)
                return "supply --player or --house once";
            options.player_house = text;
        } else if (takes_value("--found", text)) {
            options.founder_path = text;
        } else if (takes_value("--goal", text)) {
            options.goal = text;
        } else if (takes_value("--secondary", text)) {
            options.secondary_goal = text;
        } else if (const int difficulty = number("--ai-difficulty"); difficulty != 0) {
            if (difficulty < 0 || n < 1 || n > 3)
                return "--ai-difficulty must be 1..3";
            options.ai_difficulty = static_cast<std::uint8_t>(n);
        } else if (const int r = number("--seed"); r != 0) {
            if (r < 0)
                return "--seed needs a non-negative integer";
            options.scenario.seed = n;
        } else if (const int years = number("--campaign-years"); years != 0) {
            if (years < 0 || !n || n > 1'000'000 / 366)
                return "--campaign-years needs a positive duration within the simcli day limit";
            options.campaign_years = static_cast<int>(n);
        } else if (const int r2 = number("--days"); r2 != 0) {
            explicit_days = true;
            if (r2 < 0)
                return "--days needs a non-negative integer";
            options.days = static_cast<int>(std::min<std::uint64_t>(n, 1'000'000));
        } else if (const int save_day = number("--save-day"); save_day != 0) {
            if (save_day < 0 || n >= 1'000'000)
                return "--save-day needs an integer in 0..999999";
            options.save_days.push_back(static_cast<int>(n));
        } else if (const int r3 = number("--dynasties"); r3 != 0) {
            if (r3 < 0)
                return "--dynasties needs a non-negative integer";
            options.demo_sizes_set = true;
            options.scenario.dynasties = static_cast<std::uint32_t>(std::min<std::uint64_t>(n, 10'000));
        } else if (const int r4 = number("--provinces"); r4 != 0) {
            if (r4 < 0)
                return "--provinces needs a non-negative integer";
            options.demo_sizes_set = true;
            options.scenario.provinces = static_cast<std::uint32_t>(std::min<std::uint64_t>(n, 100'000));
        } else if (const int r5 = number("--characters"); r5 != 0) {
            if (r5 < 0)
                return "--characters needs a non-negative integer";
            options.demo_sizes_set = true;
            options.scenario.characters_per_dynasty =
                static_cast<std::uint32_t>(std::min<std::uint64_t>(n, 1'000));
        } else if (const int r6 = number("--checkpoint"); r6 != 0) {
            if (r6 < 0)
                return "--checkpoint needs a positive integer";
            options.checkpoint_interval = static_cast<int>(std::clamp<std::uint64_t>(n, 1, 1'000'000));
        } else if (const int telemetry_number = number("--telemetry-window"); telemetry_number != 0) {
            if (telemetry_number < 0 || n < 1 || n > 16384)
                return "--telemetry-window must be 1..16384";
            options.telemetry_window = static_cast<std::size_t>(n);
            options.telemetry_window_set = true;
        } else if (takes_value("--telemetry-json", text)) {
            options.telemetry_json = text;
        } else if (takes_value("--telemetry-csv", text)) {
            options.telemetry_csv = text;
        } else if (takes_value("--speed", text)) {
            options.speed = text;
        } else if (takes_value("--record", text)) {
            options.record_path = text;
        } else if (takes_value("--replay", text)) {
            options.replay_path = text;
        } else if (takes_value("--save", text)) {
            options.save_path = text;
        } else if (takes_value("--load", text)) {
            options.load_path = text;
        } else {
            return std::format("unknown option: {}", arg);
        }
    }

    // Keep --house KEY as the existing alias for --player. Only a numeric report selector is an ID.
    if (house) {
        if (options.requests_ai_report() && pat::tools::parse_u64(*house)) {
            if (!set_report_house(options.ai_filter, *house))
                return "--house needs a single valid house ID";
        } else {
            if (options.player_house)
                return "supply --player or --house once";
            options.player_house = *house;
        }
    }
    if (const auto error = check_report_dates(options.ai_filter, options.requests_ai_report());
        !error.empty())
        return error;
    if (options.requests_ai_report()) {
        if (options.ai_explain && options.csv_stdout())
            return "use --ai-log FILE to combine CSV with --ai-explain";
        if (options.print_state_schema || options.verify_determinism || options.verify_save_resume ||
            options.replay_path || options.campaign_years || options.dynasty_stats)
            return "AI reports require a normal run or --load";
        if (options.load_path && !explicit_days)
            options.days = 0;
        if (options.ai_explain || options.csv_stdout()) {
            if (options.hash_only)
                return "AI reports on stdout cannot be combined with --hash-only";
            options.quiet = true;
        }
    }
    for (const auto* path : {&options.record_path,
                             &options.replay_path,
                             &options.save_path,
                             &options.load_path,
                             &options.data_path,
                             &options.map_path,
                             &options.telemetry_json,
                             &options.telemetry_csv}) {
        if (path->has_value() && *path == std::string("<missing>")) {
            return "an option is missing its argument";
        }
    }
    if (options.scenario_kind != ScenarioKind::Demo && options.demo_sizes_set) {
        return "--dynasties, --provinces and --characters are only available for the demo scenario";
    }
    if (!uses_m1_data(options.scenario_kind) && (options.data_path || options.map_path)) {
        return "--data and --map require --scenario m1 or m1_demo";
    }
    if ((options.data_path && options.data_path->empty()) ||
        (options.map_path && options.map_path->empty())) {
        return "--data and --map need non-empty paths";
    }
    for (const auto* setting :
         {&options.player_house, &options.founder_path, &options.goal, &options.secondary_goal}) {
        if (const auto& value = *setting;
            value && (value->empty() || *value == "<missing>" || value->starts_with("--"))) {
            return "a campaign option is missing its argument";
        }
    }
    const bool start_campaign = options.player_house || options.founder_path;
    if (options.player_house && options.founder_path) {
        return "supply either --player or --found";
    }
    if (!start_campaign && (options.goal || options.secondary_goal || options.ai_difficulty)) {
        return "campaign goals and AI difficulty require --player or --found";
    }
    if (start_campaign &&
        (options.scenario_kind != ScenarioKind::M1 || options.load_path || options.replay_path)) {
        return "--player and --found require a fresh --scenario m1 campaign";
    }
    if (options.speed.has_value()) {
        const std::string& s = *options.speed;
        if (s != "unlimited" && !(s.size() == 1 && s[0] >= '1' && s[0] <= '5')) {
            return "--speed must be 1..5 or unlimited";
        }
    }
    if (options.record_path && options.load_path) {
        return "--record cannot be combined with --load (a replay must start at the scenario start)";
    }
    if (options.dynasty_calibration && (!options.dynasty_stats || options.dynasty_calibration->empty())) {
        return "--dynasty-calibration needs a non-empty rules directory and --dynasty-stats";
    }
    const bool other_run_mode = options.speed || options.load_path || options.record_path ||
                                options.replay_path || options.save_path || options.verify_determinism ||
                                options.verify_save_resume || options.telemetry || options.telemetry_json ||
                                options.telemetry_csv || options.telemetry_window_set || options.hash_only ||
                                options.quiet;
    if (options.campaign_years && (options.scenario_kind != ScenarioKind::M1 || explicit_days ||
                                   other_run_mode || options.dynasty_stats || options.print_state_schema)) {
        return "--campaign-years requires a fresh direct --scenario m1 run without --days or other modes";
    }
    if (options.dynasty_stats && (options.scenario_kind != ScenarioKind::Dynasty || other_run_mode)) {
        return "--dynasty-stats requires a fresh direct --scenario dynasty run without other run modes or "
               "outputs";
    }
    options.telemetry =
        options.telemetry || options.telemetry_json.has_value() || options.telemetry_csv.has_value();
    if (options.telemetry_window_set && !options.telemetry)
        return "--telemetry-window needs --telemetry or a telemetry output";
    if (!options.verify_save_resume && !options.save_days.empty()) {
        return "--save-day requires --verify-save-resume";
    }
    if (options.verify_save_resume) {
        if (options.verify_determinism || options.speed || options.telemetry || options.save_path ||
            options.load_path || options.record_path || options.replay_path) {
            return "--verify-save-resume requires a fresh direct run without other run modes or outputs";
        }
        if (options.save_days.empty()) {
            options.save_days.push_back(options.days / 2);
        }
        std::sort(options.save_days.begin(), options.save_days.end());
        if (options.save_days.back() >= options.days) {
            return "each --save-day must be less than --days";
        }
        if (std::adjacent_find(options.save_days.begin(), options.save_days.end()) !=
            options.save_days.end()) {
            return "--save-day values must be distinct";
        }
    }
    if (options.telemetry || options.requests_ai_report()) {
        // Check every writer before opening any output. An explanation sent to stdout
        // does not make a parallel JSON or CSV export safe to write over its source.
        std::vector<std::filesystem::path> outputs;
        for (const auto* path : {&options.record_path,
                                 &options.save_path,
                                 &options.telemetry_json,
                                 &options.telemetry_csv,
                                 &options.ai_log}) {
            if (!*path || (path == &options.ai_log && options.csv_stdout()))
                continue;
            if (path->value().empty())
                return "an output path is empty";
            const std::filesystem::path output = **path;
            for (const auto* input :
                 {&options.load_path, &options.replay_path, &options.map_path, &options.founder_path}) {
                if (*input && same_file(output, **input))
                    return "output paths must be distinct from input files";
            }
            if (std::ranges::any_of(outputs, [&](const auto& other) { return same_file(output, other); }))
                return "output paths must be distinct";
            outputs.push_back(output);
        }
    }
    return {};
}

// This mode has a deliberately closed option set: campaign/report switches cannot silently
// change an AI-only sample. Keep its parsing separate from ordinary session options.
std::string parse_ai_only_args(int argc, char** argv, pat::simcli::AiOnlyOptions& options) {
    options.data_root = PATRIARCH_M1_DATA_DIR;
    pat::simcli::AiReportFilter filter;
    bool explain = false;
    std::map<std::string_view, std::string_view> supplied;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg = argv[i];
        if (arg == "--ai-explain" || arg == "--from" || arg == "--to") {
            if (const auto error = parse_report_option(argc, argv, i, filter, explain); !error.empty())
                return error;
            continue;
        }
        if (arg == "--house")
            arg = "--player";
        if (arg == "--ai-only" || arg == "--house-autopilot" || arg == "--check-limits") {
            if (arg == "--house-autopilot")
                options.autopilot = true;
            if (arg == "--check-limits")
                options.check_limits = true;
            continue;
        }
        if (arg != "--scenario" && arg != "--years" && arg != "--seeds" && arg != "--seed" &&
            arg != "--difficulty" && arg != "--archetypes" && arg != "--format" && arg != "--data" &&
            arg != "--map" && arg != "--player" && arg != "--baseline")
            return std::format("{} is not available with --ai-only", arg);
        if (i + 1 >= argc || std::string_view(argv[i + 1]).empty() ||
            std::string_view(argv[i + 1]).starts_with("--"))
            return std::format("{} needs an argument", arg);
        const std::string_view value = argv[++i];
        const auto [previous, inserted] = supplied.emplace(arg, value);
        if (!inserted && previous->second != value)
            return std::format("conflicting values for {}", arg);
        if (arg == "--scenario") {
            if (value != "m1" && value != "boyar_plot")
                return "--ai-only requires --scenario m1";
        } else if (arg == "--data") {
            options.data_root = value;
        } else if (arg == "--map") {
            options.map = std::filesystem::path(value);
        } else if (arg == "--baseline") {
            options.baseline = std::filesystem::path(value);
        } else if (arg == "--player") {
            options.player = value;
        } else if (arg == "--archetypes") {
            if (value != "rotate")
                return "--archetypes must be rotate";
            options.rotate = true;
        } else if (arg == "--format") {
            if (value != "json" && value != "csv")
                return "--format must be json or csv";
            options.csv = value == "csv";
        } else {
            const auto number = pat::tools::parse_u64(value);
            if (!number)
                return std::format("{} needs a non-negative integer within uint64 range", arg);
            if (arg == "--seed") {
                options.first_seed = *number;
            } else if (arg == "--seeds") {
                if (*number < 1 || *number > static_cast<std::uint64_t>(std::numeric_limits<int>::max()))
                    return "--seeds needs a positive integer within int range";
                options.seeds = static_cast<int>(*number);
            } else if (arg == "--years") {
                if (*number < 1 || *number > 1'000'000 / 366)
                    return "--years needs a positive duration within the simcli day limit";
                options.years = static_cast<int>(*number);
            } else if (arg == "--difficulty") {
                if (*number < 1 || *number > 3)
                    return "--difficulty must be 1..3";
                options.difficulty = static_cast<std::uint8_t>(*number);
            }
        }
    }
    if (const auto error = check_report_dates(filter, explain); !error.empty())
        return error;
    if (explain)
        options.explain = filter;
    if (options.player && !options.autopilot)
        return "--player requires --house-autopilot with --ai-only";
    if (static_cast<std::uint64_t>(options.seeds - 1) >
        std::numeric_limits<std::uint64_t>::max() - options.first_seed)
        return "--seed and --seeds overflow the seed range";
    return {};
}

std::string hash_line(const WorldHash& h) {
    return std::format(
        "total={:016x} calendar={:016x} rng={:016x} dynasties={:016x} provinces={:016x} characters={:016x}",
        h.total,
        h.calendar,
        h.rng,
        h.dynasties,
        h.provinces,
        h.characters);
}

int fail(int code, const std::string& message) {
    std::fprintf(stderr, "simcli: %s\n", message.c_str());
    return code;
}

struct ScenarioStart {
    demo::Config demo_config;
    std::string save_scenario;
    std::optional<World> world;
    pat::content::SessionContent session = pat::content::SessionContent::demo();
    std::vector<Command> opening_commands;

    [[nodiscard]] Simulation make_replay_simulation() const {
        if (world) {
            return pat::content::assemble_session(session, *world);
        }
        return demo::make_simulation(demo_config);
    }

    [[nodiscard]] Simulation make_simulation() const {
        if (!opening_commands.empty()) {
            return pat::content::launch_campaign(session, *world, opening_commands);
        }
        return make_replay_simulation();
    }

    [[nodiscard]] std::string summary_error(const SaveSummary& summary) const {
        if (session.has_content && !session.matches_crisis_hash(summary.crisis_hash)) {
            return "M1 crisis rules hash mismatch";
        }
        if (session.has_content && session.army_hash_conflict(summary.content_hash, summary.army_hash)) {
            return "M1 army rules hash mismatch";
        }
        return {};
    }

    [[nodiscard]] pat::core::Result<Simulation> resume(SaveData save, bool advance) const {
        using Result = pat::core::Result<Simulation>;
        if (!session.supports_economy_state() && advance && save.world.economy_present()) {
            return Result::err({kBadSave,
                                "this scenario cannot advance an economy save. Use --scenario m1 for an "
                                "M1 save or --days 0 to inspect it"});
        }
        auto content = session;
        const bool dynasty_v1 = session.replay_id == pat::content::kDynastyScenarioId;
        if (dynasty_v1 && save.summary.scenario != pat::content::kDynastyScenarioKey) {
            content = pat::content::SessionContent::dynasty();
        } else if (advance && !dynasty_v1 && save.summary.scenario == pat::content::kDynastyScenarioKey) {
            return Result::err({kBadSave, "this save requires --scenario dynasty"});
        }
        if (std::string error = summary_error(save.summary); !error.empty()) {
            return Result::err({kBadSave, std::move(error)});
        }
        if (std::string error = content.save_error(save.world); !error.empty()) {
            return Result::err({kBadSave, std::move(error)});
        }
        return Result::ok(
            pat::content::assemble_session(content, std::move(save.world), std::move(save.pending_internal)));
    }
};

pat::core::Result<ScenarioStart>
prepare_scenario(const Options& options, std::uint64_t seed, pat::content::CampaignRecord record = {}) {
    using Result = pat::core::Result<ScenarioStart>;
    ScenarioStart start;
    start.demo_config = options.scenario;
    start.demo_config.seed = seed;
    if (options.scenario_kind == ScenarioKind::Demo) {
        return Result::ok(std::move(start));
    }
    if (options.scenario_kind == ScenarioKind::Dynasty) {
        start.world.emplace(pat::content::make_dynasty_scenario(seed));
        if (options.dynasty_calibration) {
            const pat::data::DirectorySource source(*options.dynasty_calibration);
            const auto loaded = pat::content::load_demography_content(source);
            if (!loaded) {
                return Result::err({kUsageOrIoError, pat::content::format_errors(loaded.error())});
            }
            start.session = pat::content::SessionContent::dynasty_calibration(loaded.value().rules);
        } else {
            start.session = pat::content::SessionContent::dynasty_v1();
        }
        start.save_scenario = pat::content::kDynastyScenarioKey;
        return Result::ok(std::move(start));
    }
    if (options.scenario_kind == ScenarioKind::DynastyLegacy) {
        const pat::stress::WorldConfig config{.seed = seed,
                                              .provinces = 80,
                                              .characters = 48,
                                              .dynasties = 8,
                                              .date = Date::from_ymd(1703, 1, 1),
                                              .dynasty_mode = true,
                                              .archived = 8};
        auto world = pat::stress::generate_world(config);
        if (!world) {
            return Result::err(world.error());
        }
        start.world.emplace(std::move(world).value());
        start.session = pat::content::SessionContent::dynasty();
        return Result::ok(std::move(start));
    }

    const std::filesystem::path root = options.data_path.value_or(PATRIARCH_M1_DATA_DIR);
    const bool start_campaign = options.player_house || options.founder_path;
    if (options.scenario_kind == ScenarioKind::M1) {
        pat::content::CampaignChoice choice;
        choice.house = options.player_house.value_or("");
        choice.goal = options.goal.value_or("");
        choice.secondary = options.secondary_goal.value_or("");
        choice.ai_difficulty = options.ai_difficulty.value_or(choice.ai_difficulty);
        if (options.founder_path) {
            auto founder = pat::content::read_campaign_founder(*options.founder_path);
            if (!founder) {
                return Result::err({kUsageOrIoError, founder.error().message});
            }
            choice.founder = std::move(founder).value();
        }
        std::optional<std::filesystem::path> map;
        if (options.map_path) {
            map.emplace(*options.map_path);
        }
        auto campaign = pat::content::prepare_campaign(
            root, seed, map, start_campaign ? &choice : nullptr, {}, {}, record);
        if (!campaign) {
            return Result::err({kUsageOrIoError, campaign.error().message});
        }
        start.world.emplace(std::move(campaign.value().world));
        start.session = std::move(campaign.value().session);
        start.opening_commands = std::move(campaign.value().commands);
        start.save_scenario = "m1";
        return Result::ok(std::move(start));
    }

    pat::mapdata::MapData map;
    std::vector<std::string> map_keys;
    if (options.map_path) {
        auto loaded_map = pat::mapdata::load_map(*options.map_path);
        if (!loaded_map) {
            return Result::err(
                {loaded_map.error().code,
                 std::format("cannot read M1 map {}: {}", *options.map_path, loaded_map.error().message)});
        }
        map = std::move(loaded_map).value();
        auto loaded_keys = pat::mapdata::load_map_province_keys(*options.map_path);
        if (!loaded_keys) {
            return Result::err({loaded_keys.error().code,
                                std::format("cannot read M1 map keys {}: {}",
                                            *options.map_path,
                                            loaded_keys.error().message)});
        }
        // PMD1 has no keys. PMD2 key errors must never fall back to ordinal binding.
        map_keys = std::move(loaded_keys).value();
    } else {
        map = pat::mapdata::generate_map(pat::content::m1_map_params());
    }

    auto loaded = pat::content::load_m1_scenario(root, map, seed, map_keys);
    if (!loaded) {
        return Result::err(
            {loaded.error().code, std::format("cannot load M1 scenario: {}", loaded.error().message)});
    }
    start.world.emplace(std::move(loaded.value().world));
    start.session = pat::content::SessionContent::from_scenario(loaded.value());
    start.save_scenario = "m1_demo";
    return Result::ok(std::move(start));
}

// Select the precise full-campaign profile before trying the old economics-only observer.
// Only the recorded content (save) or scenario (replay) identity can select either safely.
pat::core::Result<ScenarioStart>
prepare_recorded_scenario(const Options& options,
                          std::uint64_t seed,
                          std::uint64_t recorded,
                          std::uint64_t pat::content::SessionContent::* identity) {
    auto current = prepare_scenario(options, seed, {recorded, identity});
    if (options.scenario_kind != ScenarioKind::M1 ||
        (current && current.value().session.*identity == recorded)) {
        return current;
    }
    Options legacy = options;
    legacy.scenario_kind = ScenarioKind::M1Demo;
    auto previous = prepare_scenario(legacy, seed);
    if (previous && previous.value().session.*identity == recorded)
        return previous;
    // Keep the original error or let the caller report the mismatching identity.
    return current;
}

// ---- measurements ----------------------------------------------------------------------------------

struct TickTiming {
    std::vector<double> milliseconds;

    void add(double ms) { milliseconds.push_back(ms); }
    [[nodiscard]] double mean() const {
        double sum = 0;
        for (const double m : milliseconds) {
            sum += m;
        }
        return milliseconds.empty() ? 0.0 : sum / static_cast<double>(milliseconds.size());
    }
    [[nodiscard]] double percentile(double p) const {
        if (milliseconds.empty()) {
            return 0.0;
        }
        std::vector<double> sorted = milliseconds;
        std::sort(sorted.begin(), sorted.end());
        return sorted[static_cast<std::size_t>(std::ceil(p * static_cast<double>(sorted.size()))) - 1];
    }
};

struct SystemTotals {
    std::uint64_t runs = 0;
    std::uint64_t work_units = 0;
};

struct Measurements {
    TickTiming timing;
    std::map<std::string, SystemTotals> systems;
    double wall_seconds = 0;
};

void print_summary(const Options& options, const Simulation& sim, const Measurements& m) {
    if (options.quiet || options.hash_only) {
        return;
    }
    const World& world = sim.world();
    const YearMonthDay gregorian = world.today().gregorian();
    std::printf("date            %s (Julian), Gregorian %04d-%02d-%02d\n",
                to_string(world.today()).c_str(),
                gregorian.year,
                gregorian.month,
                gregorian.day);
    std::printf("ticks           %lld\n", static_cast<long long>(sim.tick_count()));
    std::printf("dynasties       %zu\n", world.dynasties().size());
    std::printf("provinces       %zu\n", world.provinces().size());
    std::printf("characters      %zu alive\n", world.characters().ids.alive_count());
    std::printf("command log     %zu entries\n", sim.command_log().size());
    if (m.wall_seconds > 0 && sim.tick_count() > 0) {
        std::printf("wall time       %.3f s (%.0f days/s)\n",
                    m.wall_seconds,
                    static_cast<double>(sim.tick_count()) / m.wall_seconds);
    }
    if (!m.timing.milliseconds.empty()) {
        std::printf("tick time (ms)  mean %.4f  p50 %.4f  p95 %.4f  p99 %.4f  max %.4f\n",
                    m.timing.mean(),
                    m.timing.percentile(0.5),
                    m.timing.percentile(0.95),
                    m.timing.percentile(0.99),
                    m.timing.percentile(1.0));
    }
    for (const auto& [name, totals] : m.systems) {
        std::printf("system %-16s runs %-6llu work units %llu\n",
                    name.c_str(),
                    static_cast<unsigned long long>(totals.runs),
                    static_cast<unsigned long long>(totals.work_units));
    }
    std::printf("hash            %s\n", hash_line(world.compute_hash()).c_str());
}

// ---- running ---------------------------------------------------------------------------------------

int enable_telemetry(const Options& options, Simulation& sim) {
    if (!options.telemetry)
        return kOk;
    const auto enabled = sim.enable_telemetry(options.telemetry_window);
    return enabled ? kOk : fail(kUsageOrIoError, enabled.error().message);
}

int output_telemetry(const Options& options, const Simulation& sim) {
    if (!options.telemetry)
        return kOk;
    const auto snapshot = sim.telemetry_snapshot();
    if (!snapshot)
        return fail(kUsageOrIoError, "telemetry is not enabled");
    if (!options.quiet && !options.hash_only) {
        std::printf(
            "telemetry       %zu/%zu ticks [%lld..%lld], inclusive times, active-tick quantiles (us)\n",
            snapshot->frames,
            snapshot->window_capacity,
            static_cast<long long>(snapshot->first_frame),
            static_cast<long long>(snapshot->last_frame));
        for (const auto& metric : snapshot->metrics) {
            const auto& d = metric.active;
            std::printf("  %-28s calls %-6llu active %-5llu mean %.3f p50 %.3f p95 %.3f p99 %.3f\n",
                        metric.name.c_str(),
                        static_cast<unsigned long long>(metric.calls),
                        static_cast<unsigned long long>(metric.active_ticks),
                        static_cast<double>(d.mean_ns) / 1000,
                        static_cast<double>(d.p50_ns) / 1000,
                        static_cast<double>(d.p95_ns) / 1000,
                        static_cast<double>(d.p99_ns) / 1000);
        }
    }
    for (const bool csv : {false, true}) {
        const auto& path = csv ? options.telemetry_csv : options.telemetry_json;
        if (!path)
            continue;
        const auto text = csv ? pat::core::telemetry_csv(*snapshot) : pat::core::telemetry_json(*snapshot);
        const std::vector<std::uint8_t> bytes(text.begin(), text.end());
        if (const auto written = write_file_atomic(*path, bytes); !written) {
            return fail(kUsageOrIoError, std::format("cannot write {}: {}", *path, written.error().message));
        }
    }
    return kOk;
}

/// Runs `days` ticks on the calling thread, collecting timings and (optionally) a replay.
void run_direct(Simulation& sim, int days, Measurements& m, ReplayRecorder* recorder) {
    const auto begin = Clock::now();
    for (int i = 0; i < days; ++i) {
        const auto t0 = Clock::now();
        const TickReport& report = sim.tick();
        const auto t1 = Clock::now();
        m.timing.add(std::chrono::duration<double, std::milli>(t1 - t0).count());
        for (const SystemRun& run : report.systems) {
            if (run.ran) {
                SystemTotals& totals = m.systems[std::string(run.name)];
                ++totals.runs;
                totals.work_units += run.wu_used;
            }
        }
        if (recorder != nullptr) {
            recorder->after_tick(sim);
        }
    }
    m.wall_seconds += std::chrono::duration<double>(Clock::now() - begin).count();
}

/// Runs through the threaded runner. Unlimited is exact (step(N)); paced speeds run until at least N days.
Simulation run_threaded(Simulation sim, int days, const std::string& speed_text, Measurements& m) {
    if (days == 0) {
        return sim;
    }
    SimulationRunner runner(std::move(sim));
    // The target must be fixed BEFORE the thread is released, otherwise a fast thread could already
    // have run some of the days and the target would never be reached.
    const std::int64_t target = runner.ticks_done() + days;
    runner.start();
    const auto begin = Clock::now();
    if (speed_text == "unlimited") {
        runner.step(days);
    } else {
        runner.set_speed(static_cast<Speed>(speed_text[0] - '0'));
    }
    while (!runner.wait_for_ticks(target, std::chrono::milliseconds(1000))) {
        // keep waiting; progress is visible through ticks_done()
    }
    runner.set_speed(Speed::Paused);
    runner.stop();
    m.wall_seconds = std::chrono::duration<double>(Clock::now() - begin).count();
    return std::move(runner.simulation_when_stopped());
}

int write_outputs(const Options& options,
                  const Simulation& sim,
                  ReplayRecorder* recorder,
                  const std::string& scenario,
                  std::span<const std::uint8_t> inspected_save) {
    if (options.ai_log) {
        const auto csv = pat::simcli::ai_report(sim.world(), options.ai_filter, true);
        if (options.csv_stdout()) {
            std::cout << csv;
        } else {
            const std::vector<std::uint8_t> bytes(csv.begin(), csv.end());
            if (const auto saved = write_file_atomic(*options.ai_log, bytes); !saved)
                return fail(kUsageOrIoError,
                            std::format("cannot write {}: {}", *options.ai_log, saved.error().message));
        }
    }
    if (options.ai_explain)
        std::cout << pat::simcli::ai_report(sim.world(), options.ai_filter, false);
    if (recorder != nullptr && options.record_path) {
        const Replay replay = recorder->finish(sim);
        const auto bytes = serialize_replay(replay);
        if (const auto r = write_file_atomic(*options.record_path, bytes); !r.has_value()) {
            return fail(kUsageOrIoError,
                        std::format("cannot write {}: {}", *options.record_path, r.error().message));
        }
        if (!options.quiet && !options.hash_only) {
            std::printf("replay written  %s (%zu bytes, %zu commands, %zu checkpoints)\n",
                        options.record_path->c_str(),
                        bytes.size(),
                        replay.commands.size(),
                        replay.checkpoints.size());
        }
    }
    if (options.save_path) {
        std::vector<std::uint8_t> generated;
        if (inspected_save.empty()) {
            auto summary = summary_from_world(sim.world());
            summary.scenario = scenario;
            generated = serialize_save(sim.world(), sim.pending_internal(), summary);
        }
        const auto bytes = inspected_save.empty() ? std::span<const std::uint8_t>(generated) : inspected_save;
        if (const auto r = write_file_atomic(*options.save_path, bytes); !r.has_value()) {
            return fail(kUsageOrIoError,
                        std::format("cannot write {}: {}", *options.save_path, r.error().message));
        }
        if (!options.quiet && !options.hash_only) {
            std::printf("save written    %s (%zu bytes)\n", options.save_path->c_str(), bytes.size());
        }
    }
    return kOk;
}

int play_replay_file(const Options& options) {
    const auto bytes = read_file(*options.replay_path);
    if (!bytes.has_value()) {
        return fail(kUsageOrIoError,
                    std::format("cannot read {}: {}", *options.replay_path, bytes.error().message));
    }
    const auto replay = deserialize_replay(bytes.value());
    if (!replay.has_value()) {
        return fail(kUsageOrIoError, std::format("invalid replay: {}", replay.error().message));
    }
    Options replay_options = options;
    if (options.scenario_kind == ScenarioKind::Dynasty &&
        replay.value().scenario_id == pat::content::SessionContent::dynasty().replay_id) {
        replay_options.scenario_kind = ScenarioKind::DynastyLegacy;
    }
    const auto start = prepare_recorded_scenario(replay_options,
                                                 replay.value().seed,
                                                 replay.value().scenario_id,
                                                 &pat::content::SessionContent::replay_id);
    if (!start) {
        return fail(kUsageOrIoError, start.error().message);
    }
    if (replay.value().scenario_id != start.value().session.replay_id) {
        return fail(kUsageOrIoError,
                    uses_m1_data(options.scenario_kind)
                        ? "the replay was recorded with a different scenario or M1 content"
                        : "the replay was recorded with a different scenario");
    }

    Simulation sim = start.value().make_replay_simulation();
    if (const int error = enable_telemetry(options, sim); error != kOk)
        return error;
    const auto begin = Clock::now();
    const ReplayResult result = play_replay(sim, replay.value());
    const double seconds = std::chrono::duration<double>(Clock::now() - begin).count();

    if (!result.error.empty()) {
        return fail(kUsageOrIoError, result.error);
    }
    if (!result.ok) {
        const ReplayDivergence& d = *result.divergence;
        std::fprintf(stderr,
                     "REPLAY DIVERGED at tick %lld in part '%s'\n  expected %s\n  actual   %s\n",
                     static_cast<long long>(d.tick),
                     d.first_differing_part.c_str(),
                     hash_line(d.expected).c_str(),
                     hash_line(d.actual).c_str());
        return kReplayDiverged;
    }
    if (options.hash_only) {
        std::printf("%016llx\n", static_cast<unsigned long long>(sim.world().compute_hash().total));
    } else if (!options.quiet) {
        std::printf("replay OK: %lld ticks in %.3f s, all %zu checkpoints match\n",
                    static_cast<long long>(result.ticks_run),
                    seconds,
                    replay.value().checkpoints.size());
    }
    return output_telemetry(options, sim);
}

pat::core::Result<Simulation>
resume_from_checkpoint(const ScenarioStart& start, const Simulation& checkpoint, int days_left) {
    using Result = pat::core::Result<Simulation>;
    auto summary = summary_from_world(checkpoint.world());
    summary.scenario = start.save_scenario;
    const auto bytes = serialize_save(checkpoint.world(), checkpoint.pending_internal(), summary);
    auto loaded = deserialize_save(bytes, start.session.religion_rules.get(), start.session.army_routes());
    if (!loaded) {
        return Result::err(loaded.error());
    }
    if (loaded.value().world.compute_hash() != checkpoint.world().compute_hash()) {
        return Result::err({kDeterminismFailed, "world hash changed during save and load"});
    }
    if (!std::ranges::equal(loaded.value().pending_internal, checkpoint.pending_internal())) {
        return Result::err({kDeterminismFailed, "pending commands changed during save and load"});
    }
    auto resumed = start.resume(std::move(loaded).value(), days_left > 0);
    if (!resumed) {
        return Result::err(resumed.error());
    }
    resumed.value().run_days(days_left);
    return resumed;
}

struct ResumeState {
    WorldHash hash;
    std::vector<std::uint8_t> pending;
};

ResumeState resume_state(const Simulation& simulation) {
    pat::core::ByteWriter commands;
    for (const Command& command : simulation.pending_internal()) {
        write_command(commands, command);
    }
    return {simulation.world().compute_hash(), commands.take()};
}

int verify_save_resume(const Options& options, const ScenarioStart& start) {
    Simulation continuous = start.make_simulation();
    std::vector<ResumeState> resumed_states;
    int day = 0;
    for (const int save_day : options.save_days) {
        continuous.run_days(save_day - day);
        day = save_day;
        const auto resumed = resume_from_checkpoint(start, continuous, options.days - save_day);
        if (!resumed) {
            return fail(kDeterminismFailed,
                        std::format("save day {}: {}", save_day, resumed.error().message));
        }
        resumed_states.push_back(resume_state(resumed.value()));
    }
    continuous.run_days(options.days - day);
    const ResumeState expected = resume_state(continuous);
    for (std::size_t i = 0; i < resumed_states.size(); ++i) {
        if (resumed_states[i].hash != expected.hash) {
            return fail(kDeterminismFailed,
                        std::format("save day {}, final day {}: resume differs from continuous run\n"
                                    "  continuous {}\n  resumed    {}",
                                    options.save_days[i],
                                    options.days,
                                    hash_line(expected.hash),
                                    hash_line(resumed_states[i].hash)));
        }
        if (resumed_states[i].pending != expected.pending) {
            return fail(kDeterminismFailed,
                        std::format("save day {}, final day {}: pending commands differ from continuous run",
                                    options.save_days[i],
                                    options.days));
        }
        if (!options.quiet && !options.hash_only) {
            std::printf("save day %d to final day %d: resume OK\n", options.save_days[i], options.days);
        }
    }
    if (options.hash_only) {
        std::printf("%016llx\n", static_cast<unsigned long long>(expected.hash.total));
    }
    return kOk;
}

/// Several independent ways of producing the same simulated history must agree.
int verify_determinism(const Options& options, const ScenarioStart& start) {
    const int days = options.days;
    bool all_ok = true;
    const auto report = [&](const char* what, bool ok) {
        if (!options.quiet) {
            std::printf("%-48s %s\n", what, ok ? "OK" : "MISMATCH");
        }
        all_ok = all_ok && ok;
    };

    // A: the reference run, recorded as a replay.
    Measurements m;
    Simulation a = start.make_simulation();
    if (const int error = enable_telemetry(options, a); error != kOk)
        return error;
    ReplayRecorder recorder(
        options.scenario.seed, start.session.replay_id, a.world().today(), options.checkpoint_interval);
    if (!start.opening_commands.empty()) {
        recorder.after_tick(a);
    }
    run_direct(a, days, m, &recorder);
    const WorldHash hash_a = a.world().compute_hash();
    const Replay replay = recorder.finish(a);

    // B: the same run again.
    Simulation b = start.make_simulation();
    Measurements ignored;
    run_direct(b, days, ignored, nullptr);
    report("second direct run gives the same hash", b.world().compute_hash() == hash_a);

    // C: through the simulation thread.
    Simulation c = run_threaded(start.make_simulation(), days, "unlimited", ignored);
    report("threaded run gives the same hash", c.world().compute_hash() == hash_a);

    // D: save in the middle, load into a fresh simulation, continue.
    {
        Simulation first_half = start.make_simulation();
        first_half.run_days(days / 2);
        const auto resumed = resume_from_checkpoint(start, first_half, days - days / 2);
        report("save at half time + load + continue gives the same hash",
               resumed && resumed.value().world().compute_hash() == hash_a);
    }

    // E: replaying the recording.
    {
        Simulation fresh = start.make_replay_simulation();
        const ReplayResult result = play_replay(fresh, replay);
        report("replay reproduces every checkpoint", result.ok);
    }

    if (options.hash_only) {
        std::printf("%016llx\n", static_cast<unsigned long long>(hash_a.total));
    } else if (!options.quiet) {
        std::printf("final hash      %s\n", hash_line(hash_a).c_str());
        std::printf("%s\n", all_ok ? "determinism OK" : "determinism FAILED");
    }
    if (!all_ok)
        return kDeterminismFailed;
    return output_telemetry(options, a);
}

int run_session(const Options& options,
                const ScenarioStart& start,
                Simulation sim,
                const std::string& save_scenario,
                std::span<const std::uint8_t> inspected_save = {}) {
    if (options.ai_filter.house && !sim.world().exists(*options.ai_filter.house))
        return fail(kUsageOrIoError, "the requested house is absent from this world");
    if (options.campaign_years) {
        if (!start.session.campaign || !start.world ||
            !pat::tools::report_campaign_statistics(sim,
                                                    start.world->today(),
                                                    options.campaign_years,
                                                    options.scenario.seed,
                                                    start.session.content_hash,
                                                    std::cout))
            return fail(kUsageOrIoError, "incomplete campaign, calendar or crisis records");
        return kOk;
    }
    if (options.dynasty_stats) {
        if (start.session.marriage_rules) {
            std::cout << "dynasty_settings matchmaking=monthly succession=enabled\n";
        }
        pat::tools::report_dynasty_statistics(sim, options.days, std::cout, start.session.demography);
        return kOk;
    }
    if (const int error = enable_telemetry(options, sim); error != kOk)
        return error;
    std::optional<ReplayRecorder> recorder;
    if (options.record_path) {
        recorder.emplace(
            options.scenario.seed, start.session.replay_id, sim.world().today(), options.checkpoint_interval);
        if (!start.opening_commands.empty()) {
            recorder->after_tick(sim);
        }
    }

    Measurements m;
    if (options.speed) {
        if (recorder) {
            return fail(kUsageOrIoError, "--record needs the direct run (omit --speed)");
        }
        sim = run_threaded(std::move(sim), options.days, *options.speed, m);
    } else {
        run_direct(sim, options.days, m, recorder ? &*recorder : nullptr);
    }

    print_summary(options, sim, m);
    if (options.hash_only) {
        std::printf("%016llx\n", static_cast<unsigned long long>(sim.world().compute_hash().total));
    }
    if (const int error =
            write_outputs(options, sim, recorder ? &*recorder : nullptr, save_scenario, inspected_save);
        error != kOk)
        return error;
    return output_telemetry(options, sim);
}

int run_saved_session(const Options& options) {
    const auto bytes = read_file(*options.load_path);
    if (!bytes) {
        return fail(kUsageOrIoError,
                    std::format("cannot read {}: {}", *options.load_path, bytes.error().message));
    }
    std::uint64_t recorded = 0;
    std::optional<SaveSummary> recorded_summary;
    Options load_options = options;
    if (options.scenario_kind == ScenarioKind::M1) {
        const auto info = read_save_summary(bytes.value());
        if (!info) {
            return fail(kBadSave, std::format("invalid save: {}", info.error().message));
        }
        if (const auto& summary = info.value().summary) {
            recorded = summary->content_hash;
            recorded_summary = *summary;
        } else {
            // Headerless economy saves predate the populated campaign.
            load_options.scenario_kind = ScenarioKind::M1Demo;
        }
    }
    const auto start = prepare_recorded_scenario(
        load_options, options.scenario.seed, recorded, &pat::content::SessionContent::content_hash);
    if (!start) {
        return fail(kUsageOrIoError, start.error().message);
    }
    if (recorded_summary) {
        if (std::string error = start.value().summary_error(*recorded_summary); !error.empty()) {
            return fail(kBadSave, error);
        }
    }
    auto loaded = deserialize_save(
        bytes.value(), start.value().session.religion_rules.get(), start.value().session.army_routes());
    if (!loaded) {
        return fail(kBadSave, std::format("invalid save: {}", loaded.error().message));
    }
    const std::string save_scenario = loaded.value().summary.scenario;
    // A zero-day inspection has no installed military rules. Copy its validated container on save
    // so the inspection session cannot erase rules metadata from the unchanged world.
    const bool preserve_inspected_save =
        options.days == 0 && loaded.value().world.army_enabled() && !start.value().session.army_routes();
    auto resumed = start.value().resume(std::move(loaded).value(), options.days > 0);
    if (!resumed) {
        return fail(resumed.error().code, resumed.error().message);
    }
    return run_session(options,
                       start.value(),
                       std::move(resumed).value(),
                       save_scenario,
                       preserve_inspected_save ? std::span<const std::uint8_t>(bytes.value())
                                               : std::span<const std::uint8_t>{});
}

}  // namespace

namespace {

constexpr const char* kEventUsage =
    "Usage: simcli events run (--ai-only | --player-house KEY) --years N [--samples N] [--seed N] "
    "[--spam-per-century N] [--data DIR] [--map FILE] [--roster KEY]\n"
    "       simcli events list|lint|fire <id> [scope]|console <command> [--dev] [--data DIR] [--seed N]\n";

void install_dev_events(Simulation& simulation,
                        const pat::content::SessionContent& content,
                        const std::shared_ptr<const events::EventSet>& set) {
    events::DispatchConfig event_config;
    event_config.traits = content.traits;
    event_config.economy = content.economy_rules;
    install_event_systems(simulation, set, events::Catalog::standard(), std::move(event_config));
}

int events_main(int argc, char** argv) {
    if (argc < 3) {
        std::fputs(kEventUsage, stderr);
        return kUsageOrIoError;
    }
    const std::string_view action = argv[2];
    Options options;
    // This tool installs the requested event set itself. Do not register campaign events twice.
    options.scenario_kind = ScenarioKind::M1Demo;
    bool developer = false;
    bool ai_only = false;
    int years = 1;
    int samples = 1;
    std::uint64_t spam_per_century = 1200;
    std::string player_house;
    std::string roster_key;
    std::string text;
    for (int i = 3; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--dev")
            developer = true;
        else if (arg == "--ai-only" && action == "run")
            ai_only = true;
        else if (arg == "--data" && i + 1 < argc)
            options.data_path = argv[++i];
        else if (action == "run" && arg == "--map" && i + 1 < argc)
            options.map_path = argv[++i];
        else if (action == "run" && (arg == "--player-house" || arg == "--roster") && i + 1 < argc) {
            const std::string_view key = argv[++i];
            if (key.empty() || key.starts_with("--")) {
                return fail(kUsageOrIoError, "missing player house or roster key");
            }
            (arg == "--roster" ? roster_key : player_house) = key;
        } else if (action == "run" && (arg == "--samples" || arg == "--spam-per-century") && i + 1 < argc) {
            const auto value = pat::tools::parse_u64(argv[++i]);
            if (!value || *value == 0 || (arg == "--samples" && *value > 32)) {
                return fail(kUsageOrIoError, "invalid samples (1..32) or spam threshold (>0)");
            }
            if (arg == "--samples") {
                samples = static_cast<int>(*value);
            } else {
                spam_per_century = *value;
            }
        } else if ((arg == "--seed" || (action == "run" && arg == "--years")) && i + 1 < argc) {
            const auto value = pat::tools::parse_u64(argv[++i]);
            if (!value || (arg == "--years" && (*value == 0 || *value > 1000))) {
                return fail(kUsageOrIoError, "invalid seed or years (1..1000)");
            }
            if (arg == "--seed")
                options.scenario.seed = *value;
            else
                years = static_cast<int>(*value);
        } else if (arg.starts_with("--"))
            return fail(kUsageOrIoError, "unknown or incomplete events option");
        else {
            if (!text.empty())
                text += ' ';
            text += arg;
        }
    }
    if (action != "list" && action != "lint" && action != "fire" && action != "run" && action != "console") {
        return fail(kUsageOrIoError, "unknown events action");
    }
    if ((action == "fire" || action == "console") && !developer) {
        return fail(kUsageOrIoError, "event console requires --dev");
    }
    if (action == "run" && (ai_only != player_house.empty() || !text.empty())) {
        return fail(kUsageOrIoError, "events run requires exactly one of --ai-only and --player-house KEY");
    }
    if (action == "run" && roster_key.empty() && !player_house.empty()) {
        return fail(kUsageOrIoError, "player pacing needs --roster KEY; the legacy M1 world has no people");
    }
    if (options.scenario.seed >
        std::numeric_limits<std::uint64_t>::max() - static_cast<std::uint64_t>(samples - 1)) {
        return fail(kUsageOrIoError, "run seeds would overflow");
    }
    pat::mapdata::MapData map;
    if (options.map_path) {
        auto loaded = pat::mapdata::read_map_file(*options.map_path);
        if (!loaded) {
            return fail(kUsageOrIoError, std::format("cannot read M1 map: {}", loaded.error().message));
        }
        map = std::move(loaded).value();
    } else {
        map = pat::mapdata::generate_map(pat::content::m1_map_params());
    }
    const auto root = options.data_path.value_or(PATRIARCH_M1_DATA_DIR);
    pat::data::DirectorySource source(root);
    const auto definitions = pat::content::load_m1_definitions(source, map);
    if (!definitions)
        return fail(kUsageOrIoError, definitions.error().message);
    auto built = pat::content::build_dev_event_set(definitions.value());
    if (!built)
        return fail(kUsageOrIoError, built.error().message);
    auto set = built.value();
    if (action == "lint") {
        std::printf("Events valid: %zu, hash=%016llx\n",
                    set->events.size(),
                    static_cast<unsigned long long>(set->hash()));
        return kOk;
    }
    if (action == "list") {
        for (const auto& event : set->events)
            std::printf("%s\n", event.id.c_str());
        return kOk;
    }
    if (action == "run") {
        std::optional<pat::content::ScenarioDefinition> roster;
        if (!roster_key.empty()) {
            auto loaded = pat::content::load_scenario(source, roster_key);
            if (!loaded) {
                return fail(kUsageOrIoError, pat::content::format_errors(loaded.error()));
            }
            if (loaded.value().legacy_demo || !loaded.value().people_rules) {
                return fail(kUsageOrIoError,
                            "the selected roster must contain people, not a legacy scenario");
            }
            roster = std::move(loaded).value();
        }

        std::vector<pat::tools::EventSample> results;
        for (int i = 0; i < samples; ++i) {
            const auto seed = options.scenario.seed + static_cast<std::uint64_t>(i);
            std::optional<Simulation> simulation;
            auto content = pat::content::SessionContent::dynasty();
            DynastyId player;
            if (roster) {
                auto people = pat::content::build_scenario_world(*roster, seed);
                if (!people) {
                    return fail(kUsageOrIoError, pat::content::format_errors(people.error()));
                }
                content = pat::content::SessionContent::from_roster(*roster, people.value());
                content.game_rules = definitions.value().game_rules;
                auto& world = people.value().world;
                if (!player_house.empty()) {
                    const auto found = people.value().dynasties.find(player_house);
                    if (found != people.value().dynasties.end() &&
                        std::ranges::find(roster->playable, player_house) != roster->playable.end()) {
                        player = found->second;
                    }
                    game::Setup setup;
                    setup.scenario_key = roster->key;
                    setup.start_date = world.today();
                    setup.player = player;
                    if (!world.create_game(setup, game::Goal::Survive)) {
                        return fail(kUsageOrIoError,
                                    std::format("no living playable house '{}'", player_house));
                    }
                    if (!content.bind_score_roster(*roster, people.value())) {
                        return fail(kUsageOrIoError, "cannot resolve the scenario score roster");
                    }
                    // This is a new game. Loading a save must never regenerate historical scores.
                    const auto date = world.today().ymd();
                    if (date.month == 1 && date.day == 1 &&
                        !game::record_annual_scores(
                            world, content.game_rules, content.scored, content.succession)) {
                        return fail(kUsageOrIoError, "cannot initialize the scenario score history");
                    }
                }
                simulation.emplace(pat::content::assemble_session(content, std::move(world)));
            } else {
                // Definitions and localization are unchanged across samples. Build only the fresh,
                // seed-specific state; the ordinary loader uses this same builder.
                auto scenario = pat::content::build_m1_world(definitions.value(), map, seed);
                if (!scenario) {
                    return fail(kUsageOrIoError, scenario.error().message);
                }
                content = pat::content::SessionContent::from_m1_world(definitions.value(), scenario.value());
                simulation.emplace(
                    pat::content::assemble_session(content, std::move(scenario.value().world)));
            }
            install_dev_events(*simulation, content, set);
            auto result = pat::tools::observe_events(*simulation, years, seed, player);
            if (!result) {
                return fail(kUsageOrIoError, result.error().message);
            }
            results.push_back(std::move(result).value());
        }
        pat::tools::print_event_statistics(*set, results, years, spam_per_century, player_house, roster_key);
        return kOk;
    }
    auto start = prepare_scenario(options, options.scenario.seed);
    if (!start)
        return fail(kUsageOrIoError, start.error().message);
    auto simulation = start.value().make_simulation();
    simulation.set_developer_mode(developer);
    install_dev_events(simulation, start.value().session, set);
    const auto request = pat::sim::events::console_request(
        action == "fire" ? "fire_event " + text : text, simulation.world(), *set, developer);
    if (!request.error.empty())
        return fail(kUsageOrIoError, request.error);
    if (request.reload) {
        pat::content::M1HotReload reload(source, map);
        auto result = reload.poll();
        if (!result)
            return fail(kUsageOrIoError, result.error().message);
        if (!simulation.reload_events(reload.current()->event_set))
            return fail(kUsageOrIoError, "reload rejected");
    }
    if (request.command) {
        if (!simulation.submit(*request.command))
            return fail(kUsageOrIoError, "command queue full");
        simulation.run_days(1);
        for (const auto& entry : simulation.command_log().entries()) {
            if (entry.command.actor == kDeveloperActor && !entry.accepted())
                return fail(kUsageOrIoError, "event command rejected");
        }
    }
    if (request.ticks != 0)
        simulation.run_days(request.ticks);
    std::fputs(request.output.c_str(), stdout);
    const auto stats =
        pat::sim::events::console_request("events_stats", simulation.world(), *simulation.event_set(), true);
    std::fputs(stats.output.c_str(), stdout);
    return kOk;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::string_view(argv[1]) == "events")
        return events_main(argc, argv);
    const auto has_arg = [&](std::string_view option) {
        return std::any_of(argv + 1, argv + argc, [&](const char* arg) { return arg == option; });
    };
    if (has_arg("--ai-only")) {
        if (has_arg("--help") || has_arg("-h")) {
            std::fputs(kUsage, stdout);
            return kOk;
        }
        pat::simcli::AiOnlyOptions ai_options;
        if (const auto error = parse_ai_only_args(argc, argv, ai_options); !error.empty()) {
            std::fprintf(stderr, "simcli: %s\n\n%s", error.c_str(), kUsage);
            return kUsageOrIoError;
        }
        pat::core::Logger::instance().set_min_level(pat::core::LogLevel::Error);
        return pat::simcli::run_ai_only(ai_options);
    }
    Options options;
    if (const std::string error = parse_args(argc, argv, options); !error.empty()) {
        std::fprintf(stderr, "simcli: %s\n\n%s", error.c_str(), kUsage);
        return kUsageOrIoError;
    }
    if (options.help) {
        std::fputs(kUsage, stdout);
        return kOk;
    }
    if (options.print_state_schema) {
        std::printf("%u\n", World::kStateSchema);
        return kOk;
    }
    if (uses_m1_data(options.scenario_kind) &&
        (options.quiet || options.hash_only || options.campaign_years)) {
        pat::core::Logger::instance().set_min_level(pat::core::LogLevel::Error);
    }
    if (options.replay_path) {
        return play_replay_file(options);
    }
    if (options.load_path && !options.verify_determinism) {
        return run_saved_session(options);
    }
    const auto start = prepare_scenario(options, options.scenario.seed);
    if (!start) {
        return fail(kUsageOrIoError, start.error().message);
    }
    if (options.verify_determinism) {
        return verify_determinism(options, start.value());
    }
    if (options.verify_save_resume) {
        return verify_save_resume(options, start.value());
    }
    return run_session(options, start.value(), start.value().make_simulation(), start.value().save_scenario);
}
