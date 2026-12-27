#include "pat/game/menu_save.hpp"

#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/data/content_registry.hpp"
#include "pat/game/campaign_menu.hpp"
#include "pat/game/hud_view.hpp"
#include "pat/game/menu_save_view.hpp"
#include "pat/game/save_catalog.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/economy/tables.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/ui/pause_menu.hpp"

#include <chrono>
#include <cstdint>
#include <span>
#include <system_error>
#include <utility>

namespace pat::game {

sim::SaveSummary menu_save_summary(const sim::World& world,
                                   const data::ContentRegistry* registry,
                                   const content::ScenarioDefinition* campaign,
                                   const loc::Localizer* loc) {
    if (campaign && campaign->registry) {
        registry = campaign->registry.get();
    }
    sim::SaveSummary summary;
    summary.date = world.today().days();
    summary.scenario = sim::game::has_game(world) ? world.game().setup.scenario_key
                                                  : (world.economy_present() ? "m1" : "demo");
    sim::set_custom_house_summary(summary, world);
    const auto dynasty = viewpoint_dynasty(world);
    if (!world.exists(dynasty)) {
        return summary;
    }
    const auto& houses = world.dynasties();
    if (content::is_succession_scenario(summary.scenario)) {
        if (const auto* house = content::succession_house(dynasty)) {
            summary.dynasty_key = house->key;
        }
    } else if (const auto* table = registry ? registry->table("dynasty") : nullptr) {
        if (const auto* house = table->find(houses.name[dynasty.index()], registry->ids())) {
            summary.dynasty_key = house->object.id;
        }
    }
    const auto head = houses.head[dynasty.index()];
    if (head.valid() && world.is_alive(head)) {
        if (campaign) {
            if (loc) {
                summary.head_name = campaign_person_name(*campaign, world, head, *loc);
            }
        } else {
            summary.head_name = character_display_name(world, head);
        }
        const int age = age_in_years(world.characters().birth_date[head.index()], world.today());
        if (age <= 255) {
            summary.head_age = static_cast<std::uint8_t>(age);
        }
    }
    if (world.economy_present()) {
        summary.treasury = world.treasury(sim::economy::AccountRef::of(dynasty));
    }
    return summary;
}

namespace {

bool matches_manual(const SaveEntry& entry, std::string_view name, const sim::World& world) {
    const auto content_hash = world.economy().meta.rules_hash;
    if (!matches_manual_save_scenario(entry, world)) {
        return false;
    }
    if (entry.cls != SaveClass::Compatible || entry.file_stem.starts_with('_')) {
        return false;
    }
    if (entry.summary &&
        (entry.summary->kind != sim::SaveKind::Manual || entry.summary->content_hash != content_hash ||
         entry.summary->scenario == content::kDynastyScenarioKey)) {
        return false;
    }
    const auto& display =
        entry.summary && !entry.summary->name.empty() ? entry.summary->name : entry.file_stem;
    return display == name;
}

}  // namespace

bool matches_manual_save_scenario(const SaveEntry& entry, const sim::World& world) {
    // The alpha and demo have no economy hash. Their manual slots must still remain separate.
    const std::string_view key = world.game().setup.scenario_key;
    const std::string_view saved =
        entry.summary ? std::string_view(entry.summary->scenario) : std::string_view{};
    return key == saved || (!content::is_succession_scenario(key) && !content::is_succession_scenario(saved));
}

sim::DynastyId viewpoint_dynasty(const sim::World& world) {
    return sim::game::has_game(world) ? sim::game::player_dynasty(world) : first_owner(world);
}

ui::MenuSave current_menu_save(const sim::World& world,
                               const loc::Localizer& loc,
                               const data::ContentRegistry* registry,
                               const content::ScenarioDefinition* campaign) {
    SaveEntry entry;
    entry.cls = SaveClass::Compatible;
    entry.summary = menu_save_summary(world, registry, campaign, &loc);
    auto snapshot = menu_snapshot_from_catalog(std::span(&entry, 1), loc);
    auto& save = snapshot.saves.front();

    save.name = save.date;
    if (!save.house.empty() && save.house != loc.format("ui.menu.load.unknown")) {
        const auto suggested =
            loc.format("ui.menu.load.row", {loc::Arg("house", save.house), loc::Arg("date", save.date)});
        if (ui::valid_save_name(suggested)) {
            save.name = suggested;
        }
    }
    return std::move(save);
}

MenuSave::MenuSave(SaveServiceOptions options) : service_(std::move(options)) {}

bool MenuSave::busy() const {
    return status_.state == SaveState::Queued || status_.state == SaveState::Writing;
}

MenuSaveResult MenuSave::begin_menu_save(sim::SimulationRunner* runner,
                                         const std::filesystem::path& directory,
                                         std::string_view name,
                                         std::string_view overwrite_id,
                                         const data::ContentRegistry* registry,
                                         const SaveEntry* confirmed,
                                         const content::ScenarioDefinition* campaign,
                                         const loc::Localizer* loc) {
    if (busy()) {
        return MenuSaveResult::Busy;
    }
    status_ = {};
    if (!runner || !runner->running() || directory.empty()) {
        return MenuSaveResult::Unavailable;
    }
    if (!ui::valid_save_name(name)) {
        return MenuSaveResult::InvalidName;
    }

    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) {
        status_.state = SaveState::Failed;
        status_.error = classify_save_error(ec);
        status_.os_error = ec.value();
        return MenuSaveResult::Failed;
    }

    // Re-read the directory on submission. Never treat a UI identifier as a path or a blanket permission.
    const bool overwrite = !overwrite_id.empty();
    expected_.reset();
    const auto world = runner->latest_snapshot();
    for (const SaveEntry& entry : scan_saves(directory)) {
        if (!matches_manual(entry, name, *world)) {
            continue;
        }
        if (!overwrite) {
            return MenuSaveResult::ConfirmOverwrite;
        }
        if (entry.file_stem == overwrite_id) {
            if (confirmed && !same_save_revision(*confirmed, entry)) {
                return MenuSaveResult::ConfirmOverwrite;
            }
            status_.path = entry.path;
            expected_ = entry;
            break;
        }
    }
    if (overwrite) {
        if (status_.path.empty()) {
            return MenuSaveResult::Unavailable;
        }
    } else {
        // Keep system slot names reserved even when sanitizing an initial forbidden character.
        std::string stem = sanitize_save_name(name);
        if (stem.starts_with('_')) {
            stem.insert(0, "save");
        }
        auto next = unique_save_path(directory, stem);
        if (!next) {
            status_.state = SaveState::Failed;
            status_.error = SaveErrorClass::PathTooLong;
            return MenuSaveResult::Failed;
        }
        status_.path = std::move(next).value();
    }

    checkpoint_ = runner->request_checkpoint();
    if (!checkpoint_.valid()) {
        return MenuSaveResult::Unavailable;
    }
    name_ = name;
    registry_ = registry;
    campaign_ = campaign;
    loc_ = loc;
    status_.state = SaveState::Queued;
    return MenuSaveResult::Started;
}

SaveStatus MenuSave::poll() {
    if (checkpoint_.valid()) {
        if (checkpoint_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            return status_;
        }
        auto point = checkpoint_.get();
        auto summary = menu_save_summary(*point.world, registry_, campaign_, loc_);
        registry_ = nullptr;
        campaign_ = nullptr;
        loc_ = nullptr;
        summary.name = std::move(name_);

        SaveRequest request;
        request.path = status_.path;
        request.summary = std::move(summary);
        request.create_only = !expected_;
        request.confirmed = std::move(expected_);
        const auto result = service_.request(std::move(request));
        if (result == RequestOutcome::Queued) {
            service_.capture(std::move(point.world), point.pending_internal);
        }
    }
    if (busy()) {
        status_ = service_.status();
    }
    return status_;
}

}  // namespace pat::game
