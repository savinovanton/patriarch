#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include "ai_report.hpp"

namespace pat::simcli {

struct AiOnlyOptions {
    std::filesystem::path data_root;
    std::optional<std::filesystem::path> map;
    std::uint64_t first_seed = 1;
    int seeds = 1;
    int years = 2;
    std::uint8_t difficulty = 2;
    bool rotate = false;
    bool autopilot = false;
    std::optional<std::string> player;
    bool csv = false;
    std::optional<std::filesystem::path> baseline;
    bool check_limits = false;
    std::optional<AiReportFilter> explain;
};

[[nodiscard]] int run_ai_only(const AiOnlyOptions& options);

}  // namespace pat::simcli
