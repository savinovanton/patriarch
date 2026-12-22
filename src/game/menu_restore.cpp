#include "pat/game/menu_restore.hpp"

#include "pat/content/dynasty_scenario.hpp"
#include "pat/core/log.hpp"
#include "pat/core/path_utf8.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

namespace pat::game {
namespace {

bool matches_menu_scenario(const content::SessionContent& session,
                           const std::optional<sim::SaveSummary>& summary) {
    const std::string_view key = summary ? std::string_view(summary->scenario) : std::string_view{};
    return matches_save_scenario(session, summary, true) && key != content::kDynastyScenarioKey &&
           (!summary || (summary->content_hash != 0) == session.has_content);
}

}  // namespace

MenuRestore::MenuRestore(const std::filesystem::path& directory,
                         content::SessionContent content,
                         std::size_t province_count,
                         bool ignore_content_hash)
    : content_(std::move(content)), province_count_(province_count),
      ignore_content_hash_(ignore_content_hash) {
    refresh(directory);
}

void MenuRestore::refresh(const std::filesystem::path& directory) {
    if (directory.empty()) {
        entries_.clear();
        return;
    }
    entries_ = scan_saves(directory, ScanOptions{ignore_content_hash_ ? 0 : content_.content_hash});
    // A zero content hash is a wildcard for the generic catalog. The spike already has a
    // specific map and cannot interchange demo, dynasty-only and economy sessions.
    for (SaveEntry& entry : entries_) {
        if (entry.cls == SaveClass::Compatible && !matches_menu_scenario(content_, entry.summary)) {
            entry.cls = SaveClass::ForeignContent;
        }
    }
}

MenuRestore::~MenuRestore() {
    cancel();
    if (worker_.valid()) {
        worker_.wait();
    }
}

void MenuRestore::request(std::optional<std::string_view> id) {
    cancel();
    if (!id) {
        next_ = pick_continue_save(entries_).value_or(std::filesystem::path{});
        return;
    }
    const auto row = std::ranges::find(entries_, *id, &SaveEntry::file_stem);
    next_ = row != entries_.end() && row->cls == SaveClass::Compatible ? row->path : std::filesystem::path{};
}

void MenuRestore::cancel() {
    next_.reset();
    cancelled_.store(true);
}

std::optional<LoadProgress> MenuRestore::progress() const {
    if (next_) {
        return LoadProgress{};
    }
    if (!worker_.valid() || cancelled_.load()) {
        return std::nullopt;
    }
    return progress_.load();
}

std::unique_ptr<LoadResult> MenuRestore::poll() {
    if (worker_.valid()) {
        if (worker_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            return {};
        }
        auto result = std::make_unique<LoadResult>(worker_.get());
        if (!cancelled_.load()) {
            return result;
        }
    }
    // A new selection made during cancellation starts only after the previous worker leaves.
    if (!next_) {
        return {};
    }
    auto path = std::move(*next_);
    next_.reset();
    if (path.empty()) {
        auto result = std::make_unique<LoadResult>();
        result->outcome = LoadOutcome::NothingToLoad;
        return result;
    }
    cancelled_.store(false);
    progress_.store(LoadProgress{});
    worker_ = std::async(std::launch::async, [this, path = std::move(path)] {
        LoadOptions options;
        options.ignore_content_hash = ignore_content_hash_;
        options.allow_legacy_succession = true;
        if (options.ignore_content_hash) {
            PAT_LOG_WARN("save", "--dev: skipping content hash comparison for {}", core::path_to_utf8(path));
        }
        options.cancelled = [this] { return cancelled_.load(); };
        options.on_progress = [this](LoadProgress p) {
            // The enter button must not be enabled until the host owns a verified simulation.
            p.percent = std::min(p.percent, 99);
            progress_.store(p);
        };
        auto result = load_game(path, content_, options);
        if (result.simulation) {
            const auto& world = result.simulation->world();
            if (world.provinces().size() != province_count_ ||
                (!content_.has_content && !content_.succession_scenario_systems && world.dynasty_mode()) ||
                !matches_menu_scenario(content_, result.summary)) {
                result.simulation.reset();
                result.outcome = LoadOutcome::Incompatible;
                result.reason = LoadReason::DifferentContent;
                result.message = "save does not match the active map or scenario";
            }
        }
        return result;
    });
    return {};
}

}  // namespace pat::game
