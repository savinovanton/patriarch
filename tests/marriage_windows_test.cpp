#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/game/marriage_flow.hpp"
#include "pat/game/marriage_search.hpp"
#include "pat/game/negotiation_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/ui/agenda_panel.hpp"
#include "pat/ui/character_window.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "marriage_windows.hpp"
#include "ui_window_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat;
using spike::MarriageWindows;
using Page = MarriageWindows::Page;
using namespace std::chrono_literals;

const auto kUi = std::filesystem::path(PATRIARCH_SPIKE_UI_DIR);
const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";

Rml::Element* visible_element(Rml::Context& context, const char* id) {
    for (int i = 0; i < context.GetNumDocuments(); ++i) {
        auto* document = context.GetDocument(i);
        if (document->IsVisible()) {
            auto* element = document->GetElementById(id);
            if (element && element->IsVisible(true))
                return element;
        }
    }
    return nullptr;
}

sim::CharacterId groom_for_search(const sim::World& world, sim::DynastyId actor) {
    const auto members = world.members_of(actor);
    const auto& people = world.characters();
    const auto groom = std::ranges::find_if(members, [&](sim::CharacterId id) {
        return world.is_alive(id) && people.sex[id.index()] == sim::Sex::Male &&
               game::age_in_years(people.birth_date[id.index()], world.today()) == 22;
    });
    REQUIRE(groom != members.end());
    return *groom;
}

}  // namespace

TEST_CASE("MarriageWindows: the paused succession session answers and sends real marriage proposals") {
    const auto actor = content::kSuccessionHouses.front().dynasty;
    bool treasury = false;
    SUBCASE("manual marriage session") {}
    SUBCASE("house treasuries and rivalry") {
        treasury = true;
    }
    const auto session =
        treasury ? content::SessionContent::succession_v3() : content::SessionContent::succession_v2();
    REQUIRE(session.marriage_rules);
    const auto& rules = *session.marriage_rules;
    sim::SimulationRunner runner(
        content::assemble_session(session,
                                  treasury ? content::make_succession_v3_scenario(7, actor)
                                           : content::make_succession_v2_scenario(7, actor)));
    runner.start();
    auto world = runner.latest_snapshot();
    REQUIRE(world != nullptr);
    REQUIRE(world->family().negotiations.size() == 1);
    const auto incoming = world->family().negotiations.front();
    const auto bride = game::family_id(*world, incoming.bride);
    const auto groom = groom_for_search(*world, actor);
    const auto member = game::family_id(*world, groom);

    test::UiWindowFixture<ui::CharacterWindow> card("character.rml", kIcons);
    const auto& loc = test::ui_localizer();
    auto agenda = ui::AgendaPanel::create(*card.ui, kUi / "agenda.rml", kIcons, loc);
    REQUIRE(agenda.has_value());
    auto affairs = std::move(agenda).value();
    const auto show_agenda = [&] {
        affairs->set_snapshot(game::marriage_agenda(game::negotiation_state_view(loc, *world, rules, actor)));
        affairs->show(true);
    };
    const auto find = [&](const char* id) { return visible_element(*card.ui->context(), id); };
    const auto click = [&](const char* id) {
        auto* element = find(id);
        REQUIRE_MESSAGE(element != nullptr, "no visible element #" << id);
        card.click(element);
    };

    std::future<sim::RunnerDecision> pending;
    MarriageWindows::Complete complete;
    std::size_t submitted = 0;
    std::vector<std::pair<Page, ui::FamilyId>> exits;
    auto created = MarriageWindows::create(
        *card.ui,
        kUi,
        kIcons,
        loc,
        rules,
        [&](const sim::Command& order, MarriageWindows::Complete on_complete) {
            ++submitted;
            auto decision = runner.submit_decision(order);
            if (!decision.valid())
                return false;
            pending = std::move(decision);
            complete = std::move(on_complete);
            return true;
        },
        [&](Page page, ui::FamilyId selected) {
            exits.emplace_back(page, selected);
            if (page == Page::Agenda)
                show_agenda();
        });
    REQUIRE(created.has_value());
    auto windows = std::move(created).value();
    const auto process_decision = [&] {
        REQUIRE(pending.valid());
        REQUIRE(pending.wait_for(5s) == std::future_status::ready);
        const auto result = pending.get();
        REQUIRE(result.world != nullptr);
        REQUIRE(result.outcome == sim::Rejection::None);
        CHECK(result.world->today() == world->today() + 1);
        CHECK(runner.speed() == sim::Speed::Paused);
        world = result.world;
        auto notify = std::exchange(complete, {});
        REQUIRE(static_cast<bool>(notify));
        notify(result);
        windows->publish(world);
        card.settle();
    };

    const auto legacy = std::make_shared<const sim::World>(content::make_succession_scenario(7, actor));
    CHECK_FALSE(windows->open(legacy, member, Page::Character));
    CHECK_FALSE(windows->open(legacy, member, Page::Agenda));
    CHECK_FALSE(windows->visible());

    card.window->show(false);
    affairs->set_member_handler([&](ui::FamilyId selected) {
        REQUIRE(selected == bride);
        REQUIRE(windows->open(world, selected, Page::Agenda));
        affairs->show(false);
    });
    show_agenda();
    card.settle();
    click("agenda-card-0");
    REQUIRE(windows->visible());
    click("agree");
    REQUIRE(submitted == 1);
    CHECK(find("result-title") == nullptr);
    process_decision();
    CHECK(world->find_family_negotiation(incoming.id) == nullptr);
    CHECK(world->family_betrothal_of(incoming.bride) != nullptr);
    auto* response = find("result-title");
    REQUIRE(response != nullptr);
    CHECK(response->GetInnerRML() == loc.format("ui.marriage_inbox.betrothed"));
    click("confirm");
    REQUIRE(exits.size() == 1);
    CHECK(exits.front().first == Page::Agenda);
    CHECK(exits.front().second == bride);
    CHECK(affairs->document()->IsVisible());
    CHECK_FALSE(windows->visible());

    affairs->show(false);
    card.window->set_snapshot(game::character_snapshot(
        loc, *world, groom, session.traits.get(), session.demography, &rules, &session.succession));
    card.window->set_command_handler([&](const std::string& command) {
        REQUIRE(command == "marry");
        REQUIRE(windows->open(world, member, Page::Character));
        card.window->show(false);
    });
    card.window->show(true);
    card.settle();
    click("btn-marry");
    click("match-availability");
    click("match-row-0");
    click("match-discuss");
    click("action-confirm");
    REQUIRE(submitted == 2);
    CHECK(find("action-receipt") == nullptr);
    process_decision();
    const auto* offer = world->family_negotiation_of(groom);
    REQUIRE(offer != nullptr);
    CHECK(offer->initiator == actor);
    click("action-continue");
    REQUIRE(exits.size() == 2);
    CHECK(exits.back().first == Page::Agenda);
    CHECK(exits.back().second == member);
    CHECK_FALSE(windows->visible());
    auto* waiting = find("agenda-card-0");
    REQUIRE(waiting != nullptr);
    CHECK(waiting->GetInnerRML().find(loc.format("marriage.negotiation.pending")) != std::string::npos);
    runner.stop();
    CHECK(runner.ticks_done() == 2);
}

TEST_CASE("MarriageWindows: replacing a session discards its pending request and switches rules") {
    const auto actor = content::kSuccessionHouses.front().dynasty;
    const auto current = content::SessionContent::succession_v3();
    const auto legacy = content::SessionContent::succession_v2();
    REQUIRE(current.marriage_rules);
    REQUIRE(legacy.marriage_rules);
    const auto first = std::make_shared<const sim::World>(content::make_succession_v3_scenario(7, actor));
    const auto second = std::make_shared<const sim::World>(content::make_succession_v2_scenario(8, actor));
    const auto& loc = test::ui_localizer();

    Page page = Page::Character;
    SUBCASE("outgoing envoy") {
        page = Page::Character;
    }
    SUBCASE("incoming offer") {
        page = Page::Agenda;
    }

    test::UiWindowFixture<ui::CharacterWindow> card("character.rml", kIcons);
    card.window->show(false);
    const auto find = [&](const char* id) { return visible_element(*card.ui->context(), id); };
    const auto click = [&](const char* id) {
        auto* element = find(id);
        REQUIRE_MESSAGE(element != nullptr, "no visible element #" << id);
        card.click(element);
    };
    std::vector<MarriageWindows::Complete> completions;
    int exits = 0;
    auto created = MarriageWindows::create(
        *card.ui,
        kUi,
        kIcons,
        loc,
        *current.marriage_rules,
        [&](const sim::Command&, MarriageWindows::Complete complete) {
            completions.push_back(std::move(complete));
            return true;
        },
        [&](Page, ui::FamilyId) { ++exits; });
    REQUIRE(created.has_value());
    auto windows = std::move(created).value();
    const auto open = [&](const std::shared_ptr<const sim::World>& world) {
        sim::CharacterId selected;
        if (page == Page::Agenda) {
            REQUIRE(world->family().negotiations.size() == 1);
            selected = world->family().negotiations.front().bride;
        } else {
            selected = groom_for_search(*world, actor);
        }
        REQUIRE(windows->open(world, game::family_id(*world, selected), page));
        card.settle();
    };
    const auto submit = [&](const sim::World& world, const sim::MarriageRules& rules) {
        if (page == Page::Agenda) {
            click("agree");
        } else {
            click("match-availability");
            const auto member = game::family_id(world, groom_for_search(world, actor));
            ui::MarriageFilters filters;
            filters.availability = ui::MarriageAvailability::Available;
            const auto candidates = game::marriage_search(loc, world, rules, member, filters);
            REQUIRE_FALSE(candidates.rows.empty());
            const auto& match = candidates.rows.front();
            const auto* tooltip =
                windows->tooltip("marriage.match." + std::to_string(match.person.id.value()));
            REQUIRE(tooltip != nullptr);
            CHECK(*tooltip == match.match);

            click("match-row-0");
            click("match-discuss");
            const auto review = game::marriage_review(loc, world, rules, member, match.person.id, false, 0);
            REQUIRE(review.has_value());
            const auto* cost = find("action-cost-total");
            REQUIRE(cost != nullptr);
            CHECK(cost->GetInnerRML() == review->cost.value);
            click("action-confirm");
        }
    };
    const auto check_reset = [&] {
        card.settle();
        CHECK_FALSE(windows->visible());
        CHECK(find("agree") == nullptr);
        CHECK(find("match-availability") == nullptr);
        CHECK(find("action-confirm") == nullptr);
        CHECK(exits == 0);
    };

    open(first);
    submit(*first, *current.marriage_rules);
    REQUIRE(completions.size() == 1);
    windows->reset(legacy.marriage_rules.get());
    windows->publish(second);
    check_reset();

    open(second);
    submit(*second, *legacy.marriage_rules);
    REQUIRE(completions.size() == 2);
    completions.front()({});  // Cancellation from the replaced session must not close this one.
    CHECK(windows->visible());
    completions.back()({});
    check_reset();

    windows->reset(current.marriage_rules.get());
    open(first);
    submit(*first, *current.marriage_rules);
    CHECK(completions.size() == 3);
}

TEST_CASE("MarriageWindows: campaign names reach the window, search and proposal") {
    const auto loaded = content::load_scenario(std::filesystem::path(PATRIARCH_DATA_DIR), "m1");
    REQUIRE(loaded.has_value());
    const auto& campaign = loaded.value();
    REQUIRE(campaign.registry != nullptr);
    REQUIRE(campaign.people_rules.has_value());
    auto built = content::build_scenario_world(campaign, 7);
    REQUIRE(built.has_value());
    auto& setup = built.value();
    const auto player = setup.dynasties.at("golitsyn");
    test::start_game(setup.world, player);

    const auto* ivan = campaign.registry->find("given_name", "ivan");
    REQUIRE(ivan != nullptr);
    sim::CharacterInit member;
    member.dynasty = player;
    member.name = ivan->id;
    member.birth_date = sim::Date::from_ymd(1680, 1, 1);
    const auto person = setup.world.create_character(member);
    REQUIRE(person.valid());
    const auto id = ui::FamilyId(person.value());
    const auto& rules = campaign.people_rules->marriage;
    const auto& loc = test::ui_localizer();
    const game::MarriageDisplayNames names(loc, setup.world, nullptr, &campaign);
    ui::MarriageFilters filters;
    filters.search = "меншиковы";
    filters.order = ui::MarriageOrder::Age;
    const auto list = game::marriage_search(loc, setup.world, rules, id, filters, nullptr, &names);
    CHECK(list.member.name == "Иван Голицын");
    REQUIRE_FALSE(list.rows.empty());
    CHECK(std::ranges::is_sorted(list.rows, {}, [](const auto& row) { return row.person.age; }));
    CHECK(std::ranges::all_of(list.rows, [](const auto& row) { return row.person.house == "Меншиковы"; }));
    const auto review = game::marriage_review(
        loc, setup.world, rules, id, list.rows.front().person.id, false, 1, nullptr, &names);
    REQUIRE(review.has_value());
    CHECK(review->subtitle.find(list.member.name) != std::string::npos);
    CHECK(review->subject == list.rows.front().person.name);
    CHECK(review->subject_house == "Меншиковы");

    test::UiWindowFixture<ui::CharacterWindow> card("character.rml", kIcons);
    auto created = MarriageWindows::create(
        *card.ui,
        kUi,
        kIcons,
        loc,
        rules,
        [](const auto&, auto) { return false; },
        [](Page, ui::FamilyId) {},
        &campaign);
    REQUIRE(created.has_value());
    REQUIRE(created.value()->open(setup.world.snapshot(), id, Page::Character));
    card.settle();
    const auto* sheet = visible_element(*card.ui->context(), "match-sheet");
    REQUIRE(sheet != nullptr);
    CHECK(sheet->GetInnerRML().find("Иван Голицын") != std::string::npos);
}
