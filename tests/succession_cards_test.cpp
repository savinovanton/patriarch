#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/game/family_tree.hpp"
#include "pat/game/house_succession.hpp"
#include "pat/game/hud_view.hpp"
#include "pat/game/succession_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/relations_commands.hpp"
#include "pat/sim/runner.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <chrono>
#include <cstddef>
#include <future>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "succession_cards.hpp"
#include "ui_loc_fixture.hpp"

namespace {

namespace content = pat::content;
namespace sim = pat::sim;
namespace spike = pat::spike;

spike::SuccessionCard card(const sim::World& world, spike::SuccessionBeat beat, std::string_view id) {
    auto result = spike::succession_card(pat::test::ui_localizer(), world, beat);
    const auto& event = result.snapshot.event;
    CAPTURE(id);
    CHECK(event.id == id);
    CHECK_FALSE(result.story);
    CHECK(event.autopause);
    CHECK_FALSE(result.snapshot.placeholder);
    REQUIRE_FALSE(event.options.empty());
    REQUIRE(event.options.size() == result.commands.size());
    CHECK(event.options.size() <= pat::ui::EventWindow::kMaxOptions);
    CHECK(event.default_option < event.options.size());
    CHECK_FALSE(event.title.empty());
    CHECK_FALSE(event.text.empty());
    CHECK(event.title.find("[[") == std::string::npos);
    CHECK(event.text.find("[[") == std::string::npos);
    for (std::size_t i = 0; i < event.options.size(); ++i) {
        CAPTURE(i);
        const auto& option = event.options[i];
        CHECK(option.available);
        CHECK_FALSE(option.title.empty());
        CHECK(option.title.find("[[") == std::string::npos);
        CHECK_FALSE(option.detail.empty());
        CHECK(option.detail.find("[[") == std::string::npos);
        if (result.commands[i]) {
            CHECK(result.commands[i]->actor == world.game().setup.player);
            CHECK(sim::validate(world, *result.commands[i]).has_value());
        }
    }
    return result;
}

template <typename Payload>
const Payload& choice(const spike::SuccessionCard& card, std::size_t index) {
    REQUIRE(index < card.commands.size());
    REQUIRE(card.commands[index].has_value());
    REQUIRE(std::holds_alternative<Payload>(card.commands[index]->payload));
    return std::get<Payload>(card.commands[index]->payload);
}

}  // namespace

TEST_CASE("succession cards: cross each council date once even after a save or a skipped frame") {
    using Beat = spike::SuccessionBeat;
    CHECK(spike::council_due(-1, 0) == Beat::Council);
    CHECK_FALSE(spike::council_due(0, 0));
    CHECK(spike::council_due(180, 183) == Beat::Education);
    CHECK_FALSE(spike::council_due(183, 184));
    CHECK(spike::council_due(484, 485) == Beat::Review);
    CHECK_FALSE(spike::council_due(485, content::kSuccessionDays));
    CHECK(spike::council_due(content::kSuccessionDays, content::kSuccessionDays + 1) == Beat::Outcome);
    CHECK_FALSE(spike::council_due(content::kSuccessionDays + 1, content::kSuccessionDays + 5));
}

TEST_CASE("succession cards: council offers the minor son, adult brother and inspection") {
    const auto world = content::make_succession_scenario(7);
    const auto house = world.game().setup.player;
    const auto head = world.dynasties().head[house.index()];
    const auto council = card(world, spike::SuccessionBeat::Council, "alpha.council");
    REQUIRE(council.commands.size() == 3);
    const auto son = choice<sim::cmd::SetHeir>(council, 0).heir;
    const auto brother = choice<sim::cmd::SetHeir>(council, 1).heir;
    const auto& people = world.characters();
    CHECK(people.father[son.index()] == head);
    CHECK(sim::age_years(people.birth_date[son.index()], world.today()) == 12);
    CHECK(people.father[brother.index()] == people.father[head.index()]);
    CHECK(sim::age_years(people.birth_date[brother.index()], world.today()) == 37);
    CHECK_FALSE(council.commands[2].has_value());
    CHECK(spike::appointment(world, son) == council.commands[0]);
    CHECK(spike::appointment(world, brother) == council.commands[1]);
    CHECK_FALSE(spike::appointment(world, sim::CharacterId{}).has_value());
}

TEST_CASE("succession cards: changed law replaces manual appointment while lessons remain available") {
    auto session = content::assemble_session(content::SessionContent::succession_v1(),
                                             content::make_succession_scenario(7));
    const auto house = session.world().game().setup.player;
    const sim::Command reform{house, sim::cmd::ChangeSuccessionLaw{sim::SuccessionLaw::Majorat, {}}};
    REQUIRE(sim::validate(session.world(), reform).has_value());
    REQUIRE(session.submit(reform));
    REQUIRE(session.tick().external_commands.applied == 1);
    const auto& loc = pat::test::ui_localizer();
    const auto law = session.world().dynasties().succession_law[house.index()];
    CHECK(law == sim::SuccessionLaw::Majorat);
    for (const auto beat : {spike::SuccessionBeat::Council, spike::SuccessionBeat::Review}) {
        const auto result = card(
            session.world(), beat, beat == spike::SuccessionBeat::Council ? "alpha.council" : "alpha.review");
        CHECK(result.snapshot.event.text.find(loc.format(pat::game::succession_law_key(law))) !=
              std::string::npos);
        REQUIRE(result.commands.size() == 1);
        CHECK_FALSE(result.commands.front().has_value());
    }
    const auto education = card(session.world(), spike::SuccessionBeat::Education, "alpha.education");
    CHECK(choice<sim::cmd::SetEducation>(education, 0).focus ==
          static_cast<int>(sim::Skill::Stewardship) + 1);
    CHECK(choice<sim::cmd::SetEducation>(education, 1).focus == static_cast<int>(sim::Skill::Diplomacy) + 1);
}

TEST_CASE("succession cards: an alternate house trains its heir and enters regency") {
    const auto* selected = content::succession_house("apraksin");
    REQUIRE(selected != nullptr);
    auto session = content::assemble_session(content::SessionContent::succession_v1(),
                                             content::make_succession_scenario(1, selected->dynasty));
    const auto& loc = pat::test::ui_localizer();
    const auto house = session.world().game().setup.player;
    REQUIRE(house == selected->dynasty);
    const auto start = session.world().today();
    const auto head = session.world().dynasties().head[house.index()];
    CHECK(session.world().dynasties().succession_law[house.index()] == sim::SuccessionLaw::Appointment);
    CHECK(session.world().characters().planned_death[head.index()] == start + content::kSuccessionDays);
    const auto other_head = session.world().dynasties().head[0];
    CHECK(session.world().characters().planned_death[other_head.index()] == sim::kNoDate);
    const auto house_name = pat::game::succession_house_name(loc, house);
    const auto house_gen = pat::game::clan_genitive(house_name);
    CHECK(pat::game::family_tree_snapshot(loc, session.world()).head.value() == head.value());
    const auto council = card(session.world(), spike::SuccessionBeat::Council, "alpha.council");
    CHECK(council.snapshot.event.text.find(house_name) != std::string::npos);
    CHECK(council.snapshot.event.speaker_role.find(house_gen) != std::string::npos);
    const auto son = choice<sim::cmd::SetHeir>(council, 0).heir;
    const auto brother = choice<sim::cmd::SetHeir>(council, 1).heir;
    REQUIRE(session.submit(*council.commands[0]));
    REQUIRE(session.tick().external_commands.applied == 1);

    session.run_days(181 - (session.world().today() - start));
    const auto education = card(session.world(), spike::SuccessionBeat::Education, "alpha.education");
    REQUIRE(education.commands.size() == 3);
    const auto& stewardship = choice<sim::cmd::SetEducation>(education, 0);
    const auto& diplomacy = choice<sim::cmd::SetEducation>(education, 1);
    CHECK(stewardship.child == son);
    CHECK(diplomacy.child == son);
    CHECK(stewardship.focus == static_cast<int>(sim::Skill::Stewardship) + 1);
    CHECK(diplomacy.focus == static_cast<int>(sim::Skill::Diplomacy) + 1);
    CHECK_FALSE(education.commands[2].has_value());
    REQUIRE(session.submit(*education.commands[1]));
    REQUIRE(session.tick().external_commands.applied == 1);
    CHECK(session.world().characters().education_focus[son.index()] == diplomacy.focus);

    session.run_days(485 - (session.world().today() - start));
    const auto review = card(session.world(), spike::SuccessionBeat::Review, "alpha.review");
    REQUIRE(review.commands.size() == 2);
    CHECK(choice<sim::cmd::SetHeir>(review, 0).heir == son);
    CHECK(choice<sim::cmd::SetHeir>(review, 1).heir == brother);
    REQUIRE(session.submit(*review.commands[0]));
    REQUIRE(session.tick().external_commands.applied == 1);

    session.run_days(content::kSuccessionDays + 1 - (session.world().today() - start));
    CHECK(session.world().dynasties().head[house.index()] == son);
    const auto* regency = session.world().family_regency(house);
    REQUIRE(regency != nullptr);
    CHECK(regency->ward == son);
    const auto outcome = card(session.world(), spike::SuccessionBeat::Outcome, "alpha.outcome");
    REQUIRE(outcome.commands.size() == 1);
    CHECK_FALSE(outcome.commands.front().has_value());
    CHECK(outcome.snapshot.event.title == pat::test::ui_localizer().format("ui.alpha.outcome.regency.title"));
    CHECK_FALSE(session.world().is_alive(head));
    CHECK(outcome.snapshot.event.text.find(house_gen) != std::string::npos);
    const auto heir_name = pat::game::character_display_name(session.world(), son);
    REQUIRE_FALSE(heir_name.empty());
    CHECK(outcome.snapshot.event.text.find(heir_name) != std::string::npos);
}

TEST_CASE("succession cards: only the v3 council points to opening mediation") {
    const auto v1 = content::assemble_session(content::SessionContent::succession_v1(),
                                              content::make_succession_scenario(7));
    const auto v2 = content::assemble_session(content::SessionContent::succession_v2(),
                                              content::make_succession_v2_scenario(7));
    const auto v3 = content::assemble_session(content::SessionContent::succession_v3(),
                                              content::make_succession_v3_scenario(7));
    auto loc = pat::test::load_alpha_localizer();
    constexpr std::string_view kPeaceHint = "ui.alpha.council.peace.text";
    const auto house = v3.world().game().setup.player;
    for (const std::string_view language : {"ru", "en"}) {
        CAPTURE(language);
        const std::string_view chain[] = {language};
        (void)loc.set_chain(chain);
        REQUIRE(loc.contains(language, kPeaceHint));
        const auto house_name = pat::game::succession_house_name(loc, house);
        const auto previous_text = loc.format("ui.alpha.council.text", {pat::loc::Arg("house", house_name)});
        for (const auto* earlier : {&v1, &v2}) {
            CHECK_FALSE(spike::pending_succession_event(loc, earlier->world(), earlier->event_set().get()));
            const auto council =
                spike::succession_card(loc, earlier->world(), spike::SuccessionBeat::Council);
            CHECK_FALSE(council.story);
            CHECK(council.snapshot.event.text == previous_text);
        }
        CHECK_FALSE(spike::pending_succession_event(loc, v3.world(), v3.event_set().get()));
        const auto council = spike::succession_card(loc, v3.world(), spike::SuccessionBeat::Council);
        CHECK_FALSE(council.story);
        CHECK(council.snapshot.event.text == loc.format(kPeaceHint, {pat::loc::Arg("house", house_name)}));
        CHECK(council.snapshot.event.text != previous_text);
    }
}

TEST_CASE("succession cards: the restored peace event maps localized options to the saved decision") {
    auto world = content::make_succession_v3_scenario(7);
    REQUIRE(world.feud_rows().size() == 1);
    const auto [a, b] = world.feud_rows().front().key();
    const auto house = world.game().setup.player;
    const sim::cmd::MediateFeud soften{a, b, sim::FeudMediationMode::Soften, sim::FeudPayment::Money};
    bool can_give = true;
    SUBCASE("The house can pay for a gift") {}
    SUBCASE("The treasury only covers the cost of mediation") {
        can_give = false;
        const auto account = sim::economy::AccountRef::of(house);
        const auto price = sim::preview_mediation(world, house, soften);
        REQUIRE(price.allowed);
        const auto posting = price.cost_kop - world.treasury(account);
        REQUIRE(world.post_money(account, sim::economy::LedgerCode::GiftsBribes, posting) == posting);
    }

    const auto content_set = content::SessionContent::succession_v3();
    auto game = content::assemble_session(content_set, std::move(world));
    REQUIRE(game.submit({house, soften}));
    REQUIRE(game.tick().external_commands.applied == 1);
    auto saved = sim::deserialize_save(sim::serialize_save(game.world(), game.pending_internal()));
    REQUIRE(saved);
    auto restored = content::assemble_session(
        content_set, std::move(saved.value().world), std::move(saved.value().pending_internal));
    REQUIRE(restored.world().event_state().queue.size() == 1);
    const auto instance = restored.world().event_state().queue.front().instance;
    const auto events = restored.event_set();
    REQUIRE(events);
    {
        auto two_pending = restored.world();
        const auto requested = two_pending.enqueue_event_instance(two_pending.event_state().queue.front());
        REQUIRE(requested);
        REQUIRE(*requested != instance);
        const auto strings = pat::test::load_alpha_localizer();
        const auto first = spike::pending_succession_event(strings, two_pending, events.get());
        REQUIRE(first);
        CHECK(first->snapshot.event.id == std::to_string(instance));
        const auto selected =
            spike::pending_succession_event(strings, two_pending, events.get(), nullptr, *requested);
        REQUIRE(selected);
        CHECK(selected->snapshot.event.id == std::to_string(*requested));
        CHECK(choice<sim::cmd::ChooseEventOption>(*selected, 2).instance == *requested);
        for (std::size_t i = 0; i < selected->commands.size(); ++i) {
            if (selected->commands[i]) {
                CHECK(selected->commands[i]->actor == house);
                CHECK(choice<sim::cmd::ChooseEventOption>(*selected, i).instance == *requested);
            }
        }
    }
    sim::RunnerConfig config;
    config.pause_on_events = true;
    sim::SimulationRunner runner(std::move(restored), config);
    runner.start();
    const auto before = runner.latest_snapshot();

    auto loc = pat::test::load_alpha_localizer();
    constexpr std::string_view kTitle = "evt.quarrel.peace.title";
    constexpr std::string_view kText = "evt.quarrel.peace.desc";
    constexpr std::string_view kOptions[] = {
        "evt.quarrel.peace.opt.head", "evt.quarrel.peace.opt.gift", "evt.quarrel.peace.opt.wait"};
    std::optional<sim::Command> answer;
    for (const std::string_view language : {"ru", "en"}) {
        CAPTURE(language);
        const std::string_view chain[] = {language};
        (void)loc.set_chain(chain);
        loc.reset_missing_log();
        REQUIRE(loc.contains(language, kTitle));
        REQUIRE(loc.contains(language, kText));
        const auto decision = spike::pending_succession_event(loc, *before, events.get());
        REQUIRE(decision);
        CHECK(decision->story);
        CHECK(spike::pending_succession_event(loc, *before, events.get(), nullptr, instance).has_value());
        CHECK_FALSE(spike::pending_succession_event(loc, *before, events.get(), nullptr, instance + 1U));
        CHECK_FALSE(decision->snapshot.placeholder);
        const auto& event = decision->snapshot.event;
        CHECK(event.id == std::to_string(instance));
        CHECK_FALSE(event.portrait.empty());
        CHECK_FALSE(event.speaker.empty());
        CHECK(event.speaker.find("[[") == std::string::npos);
        CHECK(event.autopause);
        CHECK(event.title == loc.format(kTitle));
        CHECK(event.text == loc.format(kText));
        CHECK(event.default_option == 2);
        REQUIRE(event.options.size() == 3);
        REQUIRE(decision->commands.size() == event.options.size());
        for (std::size_t i = 0; i < event.options.size(); ++i) {
            CAPTURE(i);
            REQUIRE(loc.contains(language, kOptions[i]));
            CHECK(event.options[i].title == loc.format(kOptions[i]));
            if (i == 1 && !can_give) {
                CHECK_FALSE(event.options[i].available);
                CHECK_FALSE(decision->commands[i]);
            } else {
                CHECK(event.options[i].available);
                const auto& command = choice<sim::cmd::ChooseEventOption>(*decision, i);
                CHECK(decision->commands[i]->actor == house);
                CHECK(command.instance == instance);
                CHECK(command.option == i);
            }
        }
        for (const auto& key : loc.requested_missing_keys()) {
            FAIL_CHECK("Missing text for the peace event: " << key);
        }
        answer = decision->commands[can_give ? 1 : 2];
    }

    REQUIRE(answer);
    auto pending = runner.submit_decision(*answer);
    REQUIRE(pending.valid());
    REQUIRE(pending.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
    const auto result = pending.get();
    REQUIRE(result.world);
    REQUIRE(result.outcome == sim::Rejection::None);
    const auto tick = result.world->calendar().tick_count();
    CHECK(tick == before->calendar().tick_count() + 1);
    runner.step(1);
    REQUIRE(runner.wait_for_ticks(tick + 1, std::chrono::seconds(5)));
    runner.stop();
    const auto after = runner.latest_snapshot();
    CHECK(after->calendar().tick_count() == tick + 1);
    CHECK(runner.speed() == sim::Speed::Paused);
    CHECK_FALSE(spike::pending_succession_event(loc, *after, events.get()));
    const auto treasury = sim::economy::AccountRef::of(house);
    CHECK(after->treasury(treasury) == before->treasury(treasury) - (can_give ? 1'000 : 0));
}
