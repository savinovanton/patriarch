#include "pat/ui/journal_view.hpp"

#include "pat/ui/text.hpp"

#include <string_view>

namespace pat::ui {

std::vector<std::size_t> filter_journal(const JournalSnapshot& view, const JournalFilter& filter) {
    std::vector<std::size_t> result;
    result.reserve(view.items.size());
    const auto query = upper_text(filter.search);
    const auto matches = [&](std::string_view text) {
        return upper_text(text).find(query) != std::string::npos;
    };
    for (std::size_t i = 0; i < view.items.size(); ++i) {
        const auto& item = view.items[i];
        if ((filter.kind && *filter.kind != item.kind) ||
            (filter.priority && *filter.priority != item.priority) ||
            (filter.topic && *filter.topic != item.topic) ||
            (filter.days > 0 && item.age_days >= filter.days))
            continue;
        if (query.empty() || matches(item.title) || matches(item.body) || matches(item.date))
            result.push_back(i);
    }
    return result;
}

}  // namespace pat::ui
