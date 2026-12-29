#include "pat/ui/agenda_panel.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <string>

#include "ui_window_fixture.hpp"

namespace {

pat::ui::AgendaItem marriage_reply() {
    pat::ui::AgendaItem item;
    item.title_key = "ui.marriage.agenda.negotiations";
    item.detail_key = "ui.marriage.agenda.outcome";
    item.chip_key = "marriage.negotiation.accepted";
    item.section = "dynasty";
    item.house = "Responding house";
    item.tooltip_key = "agenda.marriage.12";
    item.explanation = pat::ui::Explanation{};
    item.explanation->label = "Stored acceptance";
    item.explanation->value = "42";
    item.explanation->terms.push_back({"Public reason", "+42", {}, {}});
    return item;
}

}  // namespace

TEST_CASE("agenda panel: only a visible current marriage reply supplies its tooltip") {
    const auto icons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";
    pat::test::UiWindowFixture<pat::ui::AgendaPanel> f("agenda.rml", icons);
    const auto item = marriage_reply();
    pat::ui::AgendaSnapshot snapshot;
    snapshot.items.push_back(item);
    f.window->set_snapshot(snapshot);
    f.window->show(false);
    CHECK(f.window->tooltip(item.tooltip_key) == nullptr);
    f.window->show(true);
    f.settle();
    REQUIRE(f.window->tooltip(item.tooltip_key) != nullptr);
    CHECK(*f.window->tooltip(item.tooltip_key) == *item.explanation);
    CHECK(f.el("agenda-card-0")->GetAttribute<Rml::String>("data-tip", "") == item.tooltip_key);
    CHECK(f.window->attention_count() == 0);
    CHECK(f.window->tooltip("marriage.12") == nullptr);
    CHECK(f.window->tooltip("agenda.marriage.999") == nullptr);

    snapshot.items.front().tooltip_key = "agenda.marriage.13";
    snapshot.items.front().explanation->label = "New stored reply";
    f.window->set_snapshot(snapshot);
    f.settle();
    CHECK(f.window->tooltip(item.tooltip_key) == nullptr);
    REQUIRE(f.window->tooltip("agenda.marriage.13") != nullptr);
    CHECK(f.window->tooltip("agenda.marriage.13")->label == "New stored reply");

    f.window->show(false);
    CHECK(f.window->tooltip("agenda.marriage.13") == nullptr);
    f.window->show(true);
    snapshot.items.clear();
    f.window->set_snapshot(snapshot);
    CHECK(f.window->tooltip("agenda.marriage.13") == nullptr);

    // Snapshot rows beyond the panel's three cards must not become an invisible tooltip endpoint.
    snapshot = pat::ui::make_placeholder_agenda();
    REQUIRE(snapshot.items.size() == pat::ui::kMaxAgendaCards);
    snapshot.items.push_back(item);
    f.window->set_snapshot(snapshot);
    f.settle();
    CHECK(f.window->tooltip(item.tooltip_key) == nullptr);
    CHECK(f.el("agenda-card-0")->GetAttribute<Rml::String>("data-tip", "").empty());
}
