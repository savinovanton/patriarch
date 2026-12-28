#pragma once

#include "pat/sim/ai/rules.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/events/dispatch.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace pat::sim::ai {
inline constexpr std::uint16_t kFirstEventAnswerReason = 350;

/// Only these historical rows store a full E11 EventKey in LogEntry::object.
/// Earlier saves may have a zero object even on a recorded answer.
[[nodiscard]] constexpr bool is_event_answer(const LogEntry& row) noexcept {
    return row.outcome == Outcome::Issued &&
           row.tag == static_cast<std::uint16_t>(CommandType::ChooseEventOption) &&
           row.reason >= kFirstEventAnswerReason &&
           row.reason < kFirstEventAnswerReason + events::kMaxEventOptions;
}

/// E17 changes only the weights of E11's already available options. Compiling retains no pointers
/// into a scenario or catalog. A dispatcher replacing the event set builds a matching chooser.
class AiEventChooser {
public:
    AiEventChooser(const events::EventSet& set, const events::Catalog& catalog, const AiRules& rules);

    [[nodiscard]] events::OptionSelection operator()(const World& world,
                                                     const events::EventDef& event,
                                                     events::Scope scope,
                                                     DynastyId recipient,
                                                     const events::OptionChoice& choice,
                                                     core::Pcg32& rng) const;

private:
    struct Signal {
        GoalKind goal;
        std::int32_t weight_pm;
    };
    struct Binding {
        std::uint64_t key;
        std::array<std::vector<Signal>, events::kMaxEventOptions> signals{};
    };
    std::vector<Binding> bindings_;
    std::int32_t bonus_cap_pm_ = 0;
};
}  // namespace pat::sim::ai
