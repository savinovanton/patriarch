#include "pat/game/start_game.hpp"

#include "pat/game/autosave.hpp"
#include "pat/game/menu_save.hpp"
#include "pat/game/save_service.hpp"
#include "pat/sim/save.hpp"
#include "pat/ui/menu.hpp"

#include <limits>
#include <system_error>
#include <utility>

namespace pat::game {
namespace {

using content::StartStage;
using sim::game::GameDenial;

StartResult cancelled(StartStage stage) {
    return StartResult::err({stage, "campaign start cancelled", GameDenial::None, true});
}

std::string initial_autosave(const sim::Simulation& simulation,
                             const std::filesystem::path& directory,
                             const content::ScenarioDefinition& definition,
                             const loc::Localizer* loc) {
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) {
        return "cannot prepare the autosave directory: " + ec.message();
    }

    SaveRequest request;
    request.path = autosave_slot_path(directory, next_autosave_slot(directory));
    request.summary = menu_save_summary(simulation.world(), nullptr, &definition, loc);
    request.summary.kind = sim::SaveKind::Auto;

    SaveService service;
    if (service.request(std::move(request)) != RequestOutcome::Queued) {
        return service.status().message;
    }
    if (!service.capture(simulation.snapshot(), simulation.pending_internal())) {
        return "cannot capture the initial autosave";
    }
    service.wait_idle();
    const auto status = service.status();
    return status.state == SaveState::Done ? std::string{} : status.message;
}

}  // namespace

StartResult start_new_game(const ui::MenuStart& start, std::uint64_t seed, const StartOptions& options) {
    content::CampaignChoice choice;
    choice.house = start.house_id;
    choice.goal = start.goal_id;
    choice.secondary = start.secondary_goal_id;
    choice.ai_difficulty = start.ai_difficulty;
    if (start.custom) {
        const auto& custom = start.custom_house;
        constexpr auto kMaxLook = std::numeric_limits<std::uint8_t>::max();
        if (custom.look < 0 || custom.look > kMaxLook || custom.faith < 0 || custom.faith > 1) {
            return StartResult::err(
                {StartStage::Orders, "invalid founder look or faith", GameDenial::BadName});
        }
        auto& founder = choice.founder.emplace();
        founder.custom.surname = custom.surname;
        founder.custom.house_genitive = custom.house_name;
        founder.custom.motto = custom.motto;
        founder.custom.look = static_cast<std::uint8_t>(custom.look);
        founder.custom.coat = custom.coat;
        founder.name = custom.name;
        founder.father = custom.patronymic;
        founder.province = custom.province;
        founder.family = custom.family;
        founder.faith = static_cast<std::uint8_t>(custom.faith + 1);
    }

    auto prepared = content::prepare_campaign(
        options.data_root, seed, options.map, &choice, options.callbacks, options.loaded_map);
    if (!prepared) {
        return StartResult::err(std::move(prepared.error()));
    }
    auto& candidate = prepared.value();
    if (options.expected_replay_id && *options.expected_replay_id != candidate.session.replay_id) {
        return StartResult::err({StartStage::Session, "the campaign data changed after the menu was opened"});
    }
    if (!options.callbacks.enter(StartStage::OpeningDay, 86)) {
        return cancelled(StartStage::OpeningDay);
    }
    auto simulation =
        content::launch_campaign(candidate.session, std::move(candidate.world), candidate.commands);
    if (!options.callbacks.enter(StartStage::Autosave, 94)) {
        return cancelled(StartStage::Autosave);
    }

    std::string autosave_error;
    if (options.save_dir) {
        autosave_error =
            initial_autosave(simulation, *options.save_dir, *candidate.definition, options.localizer);
    }
    if (options.callbacks.on_progress) {
        options.callbacks.on_progress({StartStage::Autosave, 100});
    }
    return StartResult::ok({std::move(candidate.session),
                            std::move(simulation),
                            std::move(candidate.map_to_world),
                            std::move(autosave_error)});
}

}  // namespace pat::game
