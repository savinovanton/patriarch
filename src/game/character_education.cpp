#include "pat/game/character_education.hpp"

#include "pat/game/world_view.hpp"
#include "pat/sim/game/query.hpp"

#include <algorithm>
#include <string>

namespace pat::game {

namespace {

static_assert(sim::kEducationFocusCount == ui::kSkillKeys.size());

bool in_tutor_roster(const sim::CharacterTable& people,
                     sim::DynastyId player,
                     sim::CharacterId child,
                     sim::CharacterId tutor) {
    return people.dynasty[tutor.index()] == player || people.education_tutor[child.index()] == tutor;
}

}  // namespace

std::optional<sim::Command>
education_command(const sim::World& world, sim::CharacterId child, std::uint8_t focus, ui::FamilyId tutor) {
    const auto player = sim::game::player_dynasty(world);
    if (!player.valid()) {
        return std::nullopt;
    }
    const auto tutor_id = sim::CharacterId(tutor.value());
    const sim::Command command{player, sim::cmd::SetEducation{child, focus, tutor_id}};
    if (!sim::validate(world, command) ||
        (tutor_id.valid() && !in_tutor_roster(world.characters(), player, child, tutor_id))) {
        return std::nullopt;
    }
    return command;
}

ui::CharacterEducation
character_education(const loc::Localizer& loc, const sim::World& world, sim::CharacterId child) {
    ui::CharacterEducation out;
    out.explanation.label = loc.format("ui.character.education.title");
    const auto& people = world.characters();
    if (world.dynasty_mode() && world.exists(child)) {
        const auto i = child.index();
        const auto tutor = people.education_tutor[i];
        out.focus = people.education_focus[i];
        out.level = people.education_level[i];
        out.tutor = family_id(world, tutor);
        const auto focus =
            loc.format(out.focus == 0 ? "ui.character.education.no_focus" : ui::kSkillKeys[out.focus - 1]);
        out.summary = focus;
        out.explanation.terms.push_back({loc.format("ui.character.education.focus"), focus, "", {}});
        if (out.focus != 0) {
            const auto level = loc.format(
                "ui.character.education.progress",
                {loc::Arg("level", out.level), loc::Arg("max", static_cast<int>(sim::kMaxEducationLevel))});
            out.summary = loc.format("ui.character.education.summary",
                                     {loc::Arg("focus", focus), loc::Arg("progress", level)});
            out.explanation.terms.push_back({loc.format("ui.character.education.level"), level, "", {}});
        }
        const auto tutor_name = out.tutor.valid() ? character_display_name(world, tutor)
                                                  : loc.format("ui.character.education.no_tutor");
        out.explanation.terms.push_back({loc.format("ui.character.education.tutor"), tutor_name, "", {}});
    }

    const char* unavailable = nullptr;
    if (!world.exists(child) || !world.dynasty_mode()) {
        unavailable = "ui.character.education.unavailable";
    } else if (!world.is_alive(child)) {
        unavailable = "ui.character.education.deceased";
    } else if (!sim::game::is_player(world, people.dynasty[child.index()])) {
        unavailable = "ui.character.education.other_house";
    } else if (!education_command(world, child, 1, {})) {
        unavailable = "ui.character.education.adult";
    }
    if (unavailable) {
        out.unavailable = loc.format(unavailable);
        out.explanation.lines.push_back(out.unavailable);
        out.explanation.tone = ui::TipTone::Warning;
        return out;
    }

    out.available = true;
    const auto player = sim::game::player_dynasty(world);
    const auto add_tutor = [&](sim::CharacterId tutor) {
        const auto id = family_id(world, tutor);
        if (id.valid() && education_command(world, child, 1, id)) {
            out.tutors.push_back({id, character_display_name(world, tutor)});
        }
    };
    for (const auto tutor : world.members_of(player)) {
        add_tutor(tutor);
    }
    const auto incumbent = people.education_tutor[child.index()];
    if (world.is_alive(incumbent) && people.dynasty[incumbent.index()] != player) {
        add_tutor(incumbent);
    }
    std::ranges::sort(out.tutors, {}, &ui::EducationTutor::id);
    return out;
}

}  // namespace pat::game
