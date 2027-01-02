#include "succession_cards.hpp"

#include "pat/content/dynasty_scenario.hpp"
#include "pat/game/campaign_menu.hpp"
#include "pat/game/character_portraits.hpp"
#include "pat/game/event_view.hpp"
#include "pat/game/house_succession.hpp"
#include "pat/game/hud_view.hpp"
#include "pat/game/succession_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/kinship.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace pat::spike {
namespace {

std::optional<sim::Command> validated(const sim::World& world, sim::Command command) {
    // The scenario uses the default command and succession rules.
    if (sim::validate(world, command)) {
        return command;
    }
    return std::nullopt;
}

void add_option(SuccessionCard& card,
                std::string title,
                std::string detail,
                std::optional<sim::Command> command = std::nullopt) {
    ui::EventOptionView option;
    option.title = std::move(title);
    option.detail = std::move(detail);
    card.snapshot.event.options.push_back(std::move(option));
    card.commands.push_back(std::move(command));
}

bool is_minor(const sim::World& world, sim::CharacterId person) {
    return sim::age_years(world.characters().birth_date[person.index()], world.today()) <
           sim::kComingOfAgeYears;
}

sim::CharacterId
eligible_relative(const sim::World& world, const std::vector<sim::CharacterId>& relatives, bool minor) {
    for (const auto relative : relatives) {
        if (world.is_alive(relative) && world.characters().sex[relative.index()] == sim::Sex::Male &&
            is_minor(world, relative) == minor && appointment(world, relative)) {
            return relative;
        }
    }
    return {};
}

void add_appointment(SuccessionCard& card,
                     const loc::Localizer& loc,
                     const sim::World& world,
                     sim::CharacterId heir,
                     std::string_view title_key) {
    if (auto command = appointment(world, heir)) {
        const auto name = game::character_display_name(world, heir);
        const char* detail = is_minor(world, heir) ? "ui.alpha.heir.minor" : "ui.alpha.heir.adult";
        add_option(
            card, loc.format(title_key), loc.format(detail, {loc::Arg("name", name)}), std::move(command));
    }
}

bool add_education_options(SuccessionCard& card,
                           const loc::Localizer& loc,
                           const sim::World& world,
                           sim::CharacterId pupil) {
    if (!world.is_alive(pupil) || !is_minor(world, pupil)) {
        return false;
    }
    auto tutor = world.characters().education_tutor[pupil.index()];
    if (!world.is_alive(tutor)) {
        tutor = {};
    }
    const auto actor = world.game().setup.player;
    auto educate = [&](sim::Skill skill) {
        const auto focus = static_cast<std::uint8_t>(static_cast<unsigned>(skill) + 1U);
        return validated(world, {actor, sim::cmd::SetEducation{pupil, focus, tutor}});
    };
    auto stewardship = educate(sim::Skill::Stewardship);
    auto diplomacy = educate(sim::Skill::Diplomacy);
    if (!stewardship || !diplomacy) {
        return false;
    }
    const auto name = game::character_display_name(world, pupil);
    card.snapshot.event.text = loc.format("ui.alpha.education.text", {loc::Arg("name", name)});
    add_option(card,
               loc.format("ui.alpha.education.estate"),
               loc.format("ui.alpha.education.estate.detail"),
               std::move(stewardship));
    add_option(card,
               loc.format("ui.alpha.education.court"),
               loc.format("ui.alpha.education.court.detail"),
               std::move(diplomacy));
    add_option(card, loc.format("ui.alpha.education.leave"), loc.format("ui.alpha.education.leave.detail"));
    return true;
}

void fill_outcome(SuccessionCard& card,
                  const loc::Localizer& loc,
                  const sim::World& world,
                  sim::DynastyId house,
                  sim::CharacterId head,
                  std::string_view house_gen) {
    auto& event = card.snapshot.event;
    if (world.is_alive(head)) {
        const auto heir = game::character_display_name(world, head);
        if (const auto* regency = world.family_regency(house)) {
            event.title = loc.format("ui.alpha.outcome.regency.title");
            if (world.is_alive(regency->regent)) {
                const auto regent = game::character_display_name(world, regency->regent);
                event.text = loc.format(
                    "ui.alpha.outcome.regency.named",
                    {loc::Arg("heir", heir), loc::Arg("regent", regent), loc::Arg("house", house_gen)});
            } else {
                event.text = loc.format("ui.alpha.outcome.regency.imperial",
                                        {loc::Arg("heir", heir), loc::Arg("house", house_gen)});
            }
        } else {
            event.title = loc.format("ui.alpha.outcome.title");
            event.text =
                loc.format("ui.alpha.outcome.direct", {loc::Arg("heir", heir), loc::Arg("house", house_gen)});
        }
    } else if (world.family_dispute(house)) {
        event.title = loc.format("ui.alpha.outcome.dispute.title");
        event.text = loc.format("ui.alpha.outcome.dispute.text");
    } else {
        event.title = loc.format("ui.alpha.outcome.vacant.title");
        event.text = loc.format("ui.alpha.outcome.vacant.text", {loc::Arg("house", house_gen)});
    }
    add_option(card, loc.format("ui.alpha.outcome.continue"), loc.format("ui.alpha.outcome.continue.detail"));
}

}  // namespace

std::optional<SuccessionBeat> council_due(std::int32_t previous, std::int32_t day) {
    // Mortality queues the succession on the scheduled day. It takes effect on the following tick.
    constexpr std::pair<int, SuccessionBeat> kSchedule[] = {
        {content::kSuccessionDays + 1, SuccessionBeat::Outcome},
        {485, SuccessionBeat::Review},
        {181, SuccessionBeat::Education},
        {0, SuccessionBeat::Council},
    };
    for (const auto& [when, beat] : kSchedule) {
        if (previous < when && day >= when) {
            return beat;
        }
    }
    return std::nullopt;
}

std::optional<sim::Command> appointment(const sim::World& world, sim::CharacterId heir) {
    if (!heir.valid()) {
        return std::nullopt;
    }
    return validated(world, {world.game().setup.player, sim::cmd::SetHeir{heir, {}}});
}

SuccessionCard succession_card(const loc::Localizer& loc, const sim::World& world, SuccessionBeat beat) {
    SuccessionCard card;
    card.beat = beat;
    auto& event = card.snapshot.event;
    event.kind = "family";
    event.category = "house";
    event.date = game::format_date(loc, world.today());
    event.portrait = "chapter_archive.jpg";
    const auto house = world.game().setup.player;
    const auto house_name = game::succession_house_name(loc, house);
    const auto house_gen = game::clan_genitive(house_name);
    event.speaker = loc.format("ui.alpha.house", {loc::Arg("house", house_gen)});
    const auto head = world.exists(house) ? world.dynasties().head[house.index()] : sim::CharacterId{};
    if (beat == SuccessionBeat::Outcome) {
        event.id = "alpha.outcome";
        event.subtitle = loc.format("ui.alpha.outcome.subtitle", {loc::Arg("house", house_gen)});
        fill_outcome(card, loc, world, house, head, house_gen);
        return card;
    }

    const auto* succession = world.family_succession(house);
    const auto law = world.exists(house) ? world.dynasties().succession_law[house.index()]
                                         : sim::SuccessionLaw::Appointment;
    const bool appointment_law = law == sim::SuccessionLaw::Appointment;
    const auto law_label = [&] { return loc.format(game::succession_law_key(law)); };
    const auto appointed = succession ? succession->designated_heir : sim::CharacterId{};
    const auto son = eligible_relative(world, sim::kin::children_of(world, head), true);
    const auto brother = eligible_relative(world, sim::kin::siblings_of(world, head), false);

    switch (beat) {
        case SuccessionBeat::Council: {
            event.id = "alpha.council";
            if (!appointment_law) {
                event.title = loc.format("ui.alpha.law.title");
                event.subtitle = loc.format("ui.alpha.council.subtitle", {loc::Arg("house", house_gen)});
                event.text = loc.format("ui.alpha.law.text", {loc::Arg("law", law_label())});
                add_option(card, loc.format("ui.alpha.leave"), loc.format("ui.alpha.leave.detail"));
                break;
            }
            event.title = loc.format("ui.alpha.council.title");
            event.subtitle = loc.format("ui.alpha.council.subtitle", {loc::Arg("house", house_gen)});
            constexpr std::string_view kPeaceHint = "ui.alpha.council.peace.text";
            const auto* rivalry = world.game().setup.scenario_key == content::kSuccessionV3ScenarioKey
                                      ? world.feud_pair(head, brother)
                                      : nullptr;
            const bool peace_hint = rivalry &&
                                    rivalry->consequence_level(world.today()) >= sim::FeudLevel::Rivalry &&
                                    loc.resolves(kPeaceHint);
            event.text = loc.format(peace_hint ? kPeaceHint : "ui.alpha.council.text",
                                    {loc::Arg("house", house_name)});
            if (const auto name = game::character_display_name(world, head); !name.empty()) {
                event.portrait = game::CharacterPortraitIndex(world).file(head);
                if (event.portrait.empty())
                    event.portrait = "portrait_head_of_dynasty.jpg";
                event.speaker = name.substr(0, name.find(' '));
                event.speaker_role = loc.format("ui.alpha.council.speaker", {loc::Arg("house", house_gen)});
                event.quote = loc.format("ui.alpha.council.quote");
            }
            add_appointment(card, loc, world, son, "ui.alpha.heir.son");
            add_appointment(card, loc, world, brother, "ui.alpha.heir.brother");
            const auto button = loc.format("ui.character.cmd.heir");
            add_option(card,
                       loc.format("ui.alpha.council.inspect"),
                       loc.format("ui.alpha.council.inspect.detail", {loc::Arg("button", button)}));
            break;
        }
        case SuccessionBeat::Education: {
            event.id = "alpha.education";
            event.title = loc.format("ui.alpha.education.title", {loc::Arg("house", house_gen)});
            event.subtitle = loc.format("ui.alpha.education.subtitle");
            const auto pupil = world.is_alive(appointed) && is_minor(world, appointed) ? appointed : son;
            bool education_added = false;
            if (appointment_law) {
                education_added = add_education_options(card, loc, world, pupil);
            } else if (world.is_alive(head)) {
                for (const auto child : sim::kin::children_of(world, head)) {
                    if (add_education_options(card, loc, world, child)) {
                        education_added = true;
                        break;
                    }
                }
            }
            if (!education_added && !appointment_law) {
                event.title = loc.format("ui.alpha.law.title");
                event.text = loc.format("ui.alpha.law.text", {loc::Arg("law", law_label())});
                add_option(card, loc.format("ui.alpha.leave"), loc.format("ui.alpha.leave.detail"));
            } else if (!education_added) {
                event.title = loc.format("ui.alpha.education.fallback.title");
                event.text = loc.format("ui.alpha.education.fallback.text");
                add_appointment(card, loc, world, appointed, "ui.alpha.heir.confirm");
                if (brother != appointed) {
                    add_appointment(card, loc, world, brother, "ui.alpha.heir.brother");
                }
                add_option(card, loc.format("ui.alpha.leave"), loc.format("ui.alpha.leave.detail"));
            }
            break;
        }
        case SuccessionBeat::Review:
            event.id = "alpha.review";
            if (!appointment_law) {
                event.title = loc.format("ui.alpha.law.title");
                event.subtitle = loc.format("ui.alpha.council.subtitle", {loc::Arg("house", house_gen)});
                event.text = loc.format("ui.alpha.law.text", {loc::Arg("law", law_label())});
                add_option(card, loc.format("ui.alpha.leave"), loc.format("ui.alpha.leave.detail"));
                break;
            }
            event.title = loc.format("ui.alpha.review.title");
            event.subtitle = loc.format("ui.alpha.review.subtitle");
            event.text = loc.format("ui.alpha.review.text");
            add_appointment(card, loc, world, appointed, "ui.alpha.heir.confirm");
            if (son != appointed) {
                add_appointment(card, loc, world, son, "ui.alpha.heir.son");
            }
            if (brother != appointed) {
                add_appointment(card, loc, world, brother, "ui.alpha.heir.brother");
            }
            if (card.commands.empty()) {
                add_option(card, loc.format("ui.alpha.leave"), loc.format("ui.alpha.leave.detail"));
            }
            break;
        case SuccessionBeat::Outcome:
            break;
    }
    return card;
}

game::EventOptionNames
story_names(const loc::Localizer& loc, const sim::World& world, const content::ScenarioDefinition* campaign) {
    namespace events = sim::events;
    game::EventOptionNames names;
    names.campaign = campaign;
    names.scope_name = [&loc, &world, campaign](events::Scope scope) -> std::string {
        if (scope.kind == events::ScopeKind::Character) {
            return campaign ? game::campaign_person_name(*campaign, world, sim::CharacterId(scope.id), loc)
                            : game::character_display_name(world, sim::CharacterId(scope.id));
        }
        if (scope.kind == events::ScopeKind::Dynasty && world.exists(sim::DynastyId(scope.id))) {
            return campaign ? game::campaign_house_name(*campaign, world, sim::DynastyId(scope.id), loc)
                            : game::succession_house_name(loc, sim::DynastyId(scope.id));
        }
        return {};
    };
    return names;
}

std::optional<SuccessionCard> pending_succession_event(const loc::Localizer& loc,
                                                       const sim::World& world,
                                                       const sim::events::EventSet* set,
                                                       const content::ScenarioDefinition* campaign,
                                                       std::optional<std::uint32_t> requested,
                                                       const sim::MarriageRules* marriage,
                                                       bool developer_mode) {
    namespace events = sim::events;
    const auto player = world.game().setup.player;
    if (set == nullptr || !player.valid()) {
        return std::nullopt;
    }
    const auto pending_for_player = [player](const events::Instance& row) {
        return row.recipient == player && row.state == events::InstanceState::Pending;
    };
    if (!std::ranges::any_of(world.event_state().queue, pending_for_player)) {
        return std::nullopt;
    }

    static const auto catalog = events::Catalog::standard();
    auto env = events::DispatchConfig{}.trigger_env(world);
    env.marriage = marriage;
    auto names = story_names(loc, world, campaign);
    names.developer_mode = developer_mode;
    auto queue = game::build_event_queue(loc, env, catalog, *set, player, {}, names);
    const auto pos = requested ? std::ranges::find(queue.modal, *requested, &game::EventView::instance)
                               : queue.modal.begin();
    if (pos == queue.modal.end()) {
        return std::nullopt;
    }
    auto& view = *pos;
    SuccessionCard card;
    card.story = true;
    card.commands.reserve(view.window.options.size());
    for (std::size_t i = 0; i < view.window.options.size(); ++i) {
        card.commands.push_back(game::choose_command(view, i));
    }
    if (view.window.portrait.empty()) {
        view.window.portrait = "chapter_estate.jpg";
    }
    if (view.window.speaker.empty()) {
        const auto house = campaign ? game::campaign_house_name(*campaign, world, player, loc, true)
                                    : game::clan_genitive(game::succession_house_name(loc, player));
        view.window.speaker = loc.format("ui.alpha.house", {loc::Arg("house", house)});
    }
    card.snapshot.event = std::move(view.window);
    return card;
}

}  // namespace pat::spike
