#include "pat/game/save_loader.hpp"

#include "pat/content/dynasty_scenario.hpp"
#include "pat/core/log.hpp"
#include "pat/game/save_service.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace pat::game {

namespace {

constexpr int kCodeNoMigration = 21;
constexpr int kCodeDiskFirst = 30;
constexpr int kCodeDiskLast = 39;
constexpr std::uint32_t kGameSetupSchema = 17;

bool native_succession_summary(const sim::SaveSummary& summary) {
    return summary.state_schema >= kGameSetupSchema && summary.content_hash == 0;
}

bool allows_legacy_succession(const content::SessionContent& session,
                              std::string_view saved,
                              bool requested) {
    if (!requested || !session.succession_scenario_systems) {
        return false;
    }
    const auto menu = session.succession_scenario_key;
    const bool later_succession =
        menu == content::kSuccessionV2ScenarioKey || menu == content::kSuccessionV3ScenarioKey;
    return (saved == content::kSuccessionScenarioKey && later_succession) ||
           (saved == content::kSuccessionV2ScenarioKey && menu == content::kSuccessionV3ScenarioKey);
}

class Reporter {
public:
    explicit Reporter(const LoadOptions& options) : options_(options) {}

    void report(LoadStage stage, int percent) {
        percent_ = std::max(percent_, percent);
        if (options_.on_progress) {
            options_.on_progress(LoadProgress{stage, percent_});
        }
    }
    [[nodiscard]] bool cancelled() const { return options_.cancelled && options_.cancelled(); }

private:
    const LoadOptions& options_;
    int percent_ = 0;
};

LoadResult fail(LoadResult base, LoadOutcome outcome, LoadReason reason, std::string message, int code = 0) {
    base.outcome = outcome;
    base.reason = reason;
    base.message = std::move(message);
    base.error_code = code;
    base.simulation.reset();
    if (outcome == LoadOutcome::Corrupt) {
        std::error_code ec;
        base.backup_available = std::filesystem::exists(backup_path_of(base.path), ec) && !ec;
    }
    PAT_LOG_WARN("save", "load of a save failed: {}", base.message);
    return base;
}

LoadResult fail_from_error(LoadResult base, const core::Error& error) {
    if (is_newer_save_error(error.code)) {
        return fail(
            std::move(base), LoadOutcome::NeedsNewerGame, LoadReason::NewerFormat, error.message, error.code);
    }
    if (error.code == kCodeNoMigration) {
        return fail(
            std::move(base), LoadOutcome::Incompatible, LoadReason::NoMigration, error.message, error.code);
    }
    const bool disk = error.code >= kCodeDiskFirst && error.code <= kCodeDiskLast;
    return fail(std::move(base),
                LoadOutcome::Corrupt,
                disk ? LoadReason::UnreadableDisk : LoadReason::Damaged,
                error.message,
                error.code);
}

LoadResult cancelled_result(LoadResult base) {
    base.outcome = LoadOutcome::Cancelled;
    base.reason = LoadReason::None;
    base.message = "cancelled by the caller";
    base.simulation.reset();
    return base;
}

}  // namespace

bool matches_save_scenario(const content::SessionContent& content,
                           const std::optional<sim::SaveSummary>& summary,
                           bool allow_legacy_succession) {
    const std::string_view key = summary ? std::string_view(summary->scenario) : std::string_view{};
    // Older writers could omit the optional scenario label. A native game with a known player
    // can still be selected in the succession menu. load_game verifies its actual GameSetup.
    const bool unlabeled =
        summary && key.empty() && content.succession_scenario_systems &&
        (content.succession_scenario_key == content::kSuccessionScenarioKey ||
         allows_legacy_succession(content, content::kSuccessionScenarioKey, allow_legacy_succession)) &&
        content::succession_house(sim::DynastyId(summary->player_dynasty));
    if (summary && (unlabeled || content::is_succession_scenario(key)) &&
        !native_succession_summary(*summary)) {
        return false;
    }
    return unlabeled || content.matches_succession_scenario(key) ||
           allows_legacy_succession(content, key, allow_legacy_succession);
}

LoadResult load_game(const std::filesystem::path& path,
                     const content::SessionContent& content,
                     const LoadOptions& options) {
    LoadResult result;
    result.path = path;
    Reporter progress(options);

    // Stage 1: the file and the world (docs/dev/save-format.md 2.4, steps 1-7).
    progress.report(LoadStage::ReadingHistory, 0);
    auto bytes = sim::read_file(path);
    if (!bytes.has_value()) {
        return fail_from_error(std::move(result), bytes.error());
    }
    progress.report(LoadStage::ReadingHistory, 10);
    if (progress.cancelled()) {
        return cancelled_result(std::move(result));
    }

    // The summary decides compatibility before anything is decompressed.
    auto info = sim::read_save_summary(bytes.value(), bytes.value().size());
    if (!info.has_value()) {
        return fail_from_error(std::move(result), info.error());
    }
    result.summary = info.value().summary;
    const auto previous_campaign =
        result.summary ? content.previous_campaign_for(result.summary->content_hash) : nullptr;
    const auto& selected_content = previous_campaign ? *previous_campaign : content;
    if (result.summary && !options.ignore_content_hash &&
        !selected_content.matches_crisis_hash(result.summary->crisis_hash)) {
        return fail(std::move(result),
                    LoadOutcome::Incompatible,
                    LoadReason::DifferentCrisisRules,
                    "the save was made with different throne crisis rules");
    }
    if (result.summary && !options.ignore_content_hash &&
        selected_content.army_hash_conflict(result.summary->content_hash, result.summary->army_hash)) {
        return fail(std::move(result),
                    LoadOutcome::Incompatible,
                    LoadReason::DifferentArmyRules,
                    "the save was made with different military rules");
    }
    if (const auto& summary = info.value().summary;
        summary && !options.ignore_content_hash && selected_content.content_hash != 0 &&
        summary->content_hash != 0 && summary->content_hash != selected_content.content_hash) {
        return fail(std::move(result),
                    LoadOutcome::Incompatible,
                    LoadReason::DifferentContent,
                    "the save was made with another content set");
    }

    auto data = sim::deserialize_save(
        bytes.value(), selected_content.religion_rules.get(), selected_content.army_routes());
    if (!data.has_value()) {
        return fail_from_error(std::move(result), data.error());
    }
    std::vector<std::uint8_t>().swap(bytes.value());  // the file image is not needed any more
    progress.report(LoadStage::ReadingHistory, 60);
    if (progress.cancelled()) {
        return cancelled_result(std::move(result));
    }

    // Stage 2: the content check (step 8) and the session assembly (step 9).
    progress.report(LoadStage::BuildingWorld, 60);
    const auto& world = data.value().world;
    const std::string_view world_key = world.game().setup.scenario_key;
    const auto& summary = info.value().summary;
    const bool succession = content::is_succession_scenario(world_key);
    const auto player = world.game().setup.player;
    // Before schema 17 a summary could supply the key itself when migration created GameSetup.
    if (summary && (succession || content::is_succession_scenario(summary->scenario)) &&
        (!native_succession_summary(*summary) ||
         (!summary->scenario.empty() && summary->scenario != world_key) ||
         (summary->player_dynasty != sim::kNoPlayerDynasty && summary->player_dynasty != player.value()))) {
        return fail(std::move(result),
                    LoadOutcome::Incompatible,
                    LoadReason::DifferentContent,
                    "the succession save summary and world disagree on the scenario or player");
    }

    std::optional<content::SessionContent> older_session;
    if (allows_legacy_succession(content, world_key, options.allow_legacy_succession)) {
        older_session = content::SessionContent::for_succession_scenario(world_key);
    }
    const auto& session = older_session ? *older_session : selected_content;
    // The demo systems cannot advance an economy world (simcli refuses it the same way).
    std::string error = session.save_error(world, options.ignore_content_hash);
    if (error.empty() && !session.supports_economy_state() && world.economy_present()) {
        error = "the demo systems cannot advance an economy save";
    }
    if (!error.empty()) {
        return fail(std::move(result), LoadOutcome::Incompatible, LoadReason::DifferentContent, error);
    }
    result.summary = data.value().summary;
    if (succession) {
        result.summary->scenario = world_key;
        result.summary->player_dynasty = player.value();
        if (const auto* house = content::succession_house(player)) {
            result.summary->dynasty_key = house->key;
        }
    }
    const std::uint64_t saved_world_hash = data.value().summary.world_hash;
    sim::Simulation simulation = content::assemble_session(
        session, std::move(data.value().world), std::move(data.value().pending_internal));
    progress.report(LoadStage::BuildingWorld, 90);
    if (progress.cancelled()) {
        return cancelled_result(std::move(result));
    }

    // Stage 3: the restored world must hash to what was written.
    progress.report(LoadStage::CheckingIntegrity, 90);
    if (saved_world_hash != 0 && simulation.world().compute_hash().total != saved_world_hash) {
        return fail(std::move(result),
                    LoadOutcome::Corrupt,
                    LoadReason::Damaged,
                    "the restored world does not match the hash of the save");
    }
    progress.report(LoadStage::CheckingIntegrity, 100);

    result.outcome = LoadOutcome::Ok;
    result.reason = LoadReason::None;
    result.simulation.emplace(std::move(simulation));
    return result;
}

std::vector<SaveEntry> scan_session_saves(const std::filesystem::path& dir,
                                          const content::SessionContent& content,
                                          bool ignore_content_hash) {
    auto entries = scan_saves(dir, ScanOptions{ignore_content_hash ? 0 : content.content_hash});
    if (!ignore_content_hash) {
        for (auto& entry : entries) {
            if (!entry.summary) {
                continue;
            }
            const auto previous_campaign = content.previous_campaign_for(entry.summary->content_hash);
            if (entry.cls == SaveClass::ForeignContent && previous_campaign) {
                entry.cls = SaveClass::Compatible;
            }
            const auto& selected_content = previous_campaign ? *previous_campaign : content;
            if (entry.cls != SaveClass::Compatible && entry.cls != SaveClass::ForeignContent)
                continue;
            if (!selected_content.matches_crisis_hash(entry.summary->crisis_hash)) {
                entry.cls = SaveClass::ForeignCrisisRules;
            } else if (selected_content.army_hash_conflict(entry.summary->content_hash,
                                                           entry.summary->army_hash)) {
                entry.cls = SaveClass::ForeignArmyRules;
            }
        }
    }
    return entries;
}

std::optional<std::filesystem::path> pick_continue_save(std::span<const SaveEntry> entries) {
    // The list is sorted newest first, so the first compatible entry is the newest one.
    for (const SaveEntry& entry : entries) {
        if (entry.cls == SaveClass::Compatible) {
            return entry.path;
        }
    }
    return std::nullopt;
}

LoadResult continue_game(const std::filesystem::path& dir,
                         const content::SessionContent& content,
                         const LoadOptions& options) {
    auto entries = scan_session_saves(dir, content, options.ignore_content_hash);
    for (auto& entry : entries) {
        if (entry.cls == SaveClass::Compatible &&
            !matches_save_scenario(content, entry.summary, options.allow_legacy_succession)) {
            entry.cls = SaveClass::ForeignContent;
        }
    }
    const auto path = pick_continue_save(entries);
    if (!path) {
        LoadResult result;
        result.outcome = LoadOutcome::NothingToLoad;
        result.reason = LoadReason::None;
        result.message = "no compatible save to continue";
        return result;
    }
    return load_game(*path, content, options);
}

}  // namespace pat::game
