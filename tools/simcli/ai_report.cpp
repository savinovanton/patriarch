#include "ai_report.hpp"

#include "pat/sim/ai/text.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <format>
#include <string_view>
#include <tuple>
#include <vector>

namespace pat::simcli {
namespace {

std::string_view outcome_name(sim::ai::Outcome outcome) {
    switch (outcome) {
        case sim::ai::Outcome::None:
            return "None";
        case sim::ai::Outcome::Issued:
            return "Issued";
        case sim::ai::Outcome::Skipped:
            return "Skipped";
        case sim::ai::Outcome::Deferred:
            return "Deferred";
        case sim::ai::Outcome::Rejected:
            return "Rejected";
        case sim::ai::Outcome::GoalChanged:
            return "GoalChanged";
        case sim::ai::Outcome::Held:
            return "Held";
        case sim::ai::Outcome::Declined:
            return "Declined";
    }
    return "Unknown";
}

std::string_view command_name(std::uint16_t tag) {
    return tag == 0 ? "None" : sim::to_string(static_cast<sim::CommandType>(tag));
}

std::string_view text_key(std::string_view key) {
    return key.empty() ? "-" : key;
}

}  // namespace

std::string ai_report(const sim::World& world, const AiReportFilter& filter, bool csv) {
    std::vector<const sim::ai::LogEntry*> rows;
    for (const auto& entry : world.ai().log) {
        if ((filter.house && entry.dynasty != *filter.house) || (filter.from && entry.date < *filter.from) ||
            (filter.to && entry.date > *filter.to))
            continue;
        rows.push_back(&entry);
    }
    std::stable_sort(rows.begin(), rows.end(), [](const auto* a, const auto* b) {
        return std::tuple(a->date, a->dynasty) < std::tuple(b->date, b->dynasty);
    });

    std::string result;
    if (!csv && world.ai_enabled() && !filter.house && !filter.from && !filter.to) {
        // These are lifetime totals in the save, never counts inferred from a bounded log.
        const auto& meta = world.ai().meta;
        result =
            std::format("global passes={} partial_passes={} emit_rejected={} race_rejected={} wu_carry={}\n",
                        meta.passes,
                        meta.partial_passes,
                        meta.emit_rejected,
                        meta.race_rejected,
                        meta.wu_carry);
    }
    if (csv) {
        result = "date,house,seq,goal,goal_key,outcome,outcome_name,reason,reason_key,command,"
                 "command_name,object,utility,top1_code,top1_value,top2_code,top2_value,top3_code,"
                 "top3_value,ap,wu\n";
    }
    for (const auto* row : rows) {
        const auto goal = sim::ai::goal_key(static_cast<sim::ai::GoalKind>(row->goal));
        const auto reason = sim::ai::reason_key(row->reason);
        const auto outcome = static_cast<unsigned>(row->outcome);
        // Text fields come only from fixed identifier tables and ISO dates: none require CSV quoting.
        if (csv) {
            result += std::format("{},{},{},{},{},{},{},{},{},{},{},{},{},{},{},{},{},{},{},{},{}\n",
                                  sim::to_string(row->date),
                                  row->dynasty.value(),
                                  row->seq,
                                  row->goal,
                                  goal,
                                  outcome,
                                  outcome_name(row->outcome),
                                  row->reason,
                                  reason,
                                  row->tag,
                                  command_name(row->tag),
                                  row->object,
                                  row->utility,
                                  row->top[0].code,
                                  row->top[0].value,
                                  row->top[1].code,
                                  row->top[1].value,
                                  row->top[2].code,
                                  row->top[2].value,
                                  row->ap,
                                  row->wu);
        } else {
            result +=
                std::format("{} house={} seq={} goal={}({}) outcome={}({}) reason={}({}) command={}({}) "
                            "object={} utility={} top=[{}:{},{}:{},{}:{}] AP={} WU={}\n",
                            sim::to_string(row->date),
                            row->dynasty.value(),
                            row->seq,
                            row->goal,
                            text_key(goal),
                            outcome,
                            outcome_name(row->outcome),
                            row->reason,
                            text_key(reason),
                            row->tag,
                            command_name(row->tag),
                            row->object,
                            row->utility,
                            row->top[0].code,
                            row->top[0].value,
                            row->top[1].code,
                            row->top[1].value,
                            row->top[2].code,
                            row->top[2].value,
                            row->ap,
                            row->wu);
        }
    }
    return result;
}

}  // namespace pat::simcli
