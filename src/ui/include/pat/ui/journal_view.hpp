#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pat::ui {

enum class JournalKind { Decision, Notice, Rumour, Official, Demoted };
enum class JournalPriority { Critical, Important, Info };
enum class JournalTopic { Other, Crisis, Court, Economy };

/// A pending decision is identified by its instance. A notification uses the journal sequence,
/// which is a separate counter and may be zero. No rule definitions or unseen facts enter the UI.
struct JournalItem {
    JournalKind kind = JournalKind::Notice;
    JournalPriority priority = JournalPriority::Info;
    JournalTopic topic = JournalTopic::Other;
    std::uint32_t id = 0;
    int age_days = 0;
    bool unread = false;
    std::string date;
    std::string title;
    std::string body;
};

struct JournalFilter {
    std::optional<JournalKind> kind;
    std::optional<JournalPriority> priority;
    std::optional<JournalTopic> topic;
    int days = 0;  // zero keeps the full retained journal
    std::string search;
};

/// Presentation of optional notices only. Required choices and urgent bulletins always use
/// their own reviews. Values 0/1/2 mean journal, window, or window with a pause.
struct JournalChannels {
    int crisis = 2;
    int court = 1;
    int economy = 0;
    bool operator==(const JournalChannels&) const = default;
};

struct JournalRules {
    std::uint16_t frequency_permille = 1000;
    bool anchors = true;
    bool operator==(const JournalRules&) const = default;
};

struct JournalSnapshot {
    std::vector<JournalItem> items;
    JournalRules rules;
    std::vector<std::uint16_t> frequencies;
    std::size_t deferred = 0;
    std::size_t chosen = 0;
    std::size_t unread = 0;
    std::size_t pending = 0;
    std::uint16_t month_used = 0;
    std::uint16_t month_limit = 0;
};

/// Match the current, already-authorized snapshot. Preserve the order supplied by the game.
[[nodiscard]] std::vector<std::size_t> filter_journal(const JournalSnapshot& view,
                                                      const JournalFilter& filter);

}  // namespace pat::ui
