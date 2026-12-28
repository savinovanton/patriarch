#pragma once

#include "pat/sim/crisis/denunciation.hpp"

#include <array>
#include <cstdint>
#include <string_view>

namespace pat::game::detail {

struct ReportText {
    std::int32_t note;
    std::string_view chronicle;
    std::string_view title;
    std::string_view description;
};

/// The diary and plot inspector decode the same saved note, including older campaigns.
[[nodiscard]] inline const ReportText* report_text(std::int32_t note) noexcept {
    using Report = sim::cmd::ResolveDenunciation;
    static constexpr std::array<ReportText, 3> messages{{
        {sim::crisis::kReportNoteBase + Report::kConfirmed,
         "chronicle.report.confirmed",
         "ui.crisis.verdict.confirmed",
         "ui.crisis.verdict.confirmed.description"},
        {sim::crisis::kReportNoteBase + Report::kFalse,
         "chronicle.report.false",
         "ui.crisis.verdict.false",
         "ui.crisis.verdict.false.description"},
        {sim::crisis::kReportNoteBase + Report::kInconclusive,
         "chronicle.report.inconclusive",
         "ui.crisis.verdict.inconclusive",
         "ui.crisis.verdict.inconclusive.description"},
    }};
    for (const auto& message : messages)
        if (note == message.note)
            return &message;
    return nullptr;
}

}  // namespace pat::game::detail
