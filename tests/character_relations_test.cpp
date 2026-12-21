#include "pat/ui/character_window.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ui_window_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::ui;

using Fixture = test::UiWindowFixture<CharacterWindow>;
const auto kIcons = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "ui" / "patriarch" / "icons";
constexpr auto kDocument = "character.rml";
constexpr FamilyId kHolder(7);
constexpr FamilyId kEnemy(0);
constexpr FamilyId kFriend(9);

CharacterSnapshot character(FamilyId id) {
    CharacterSnapshot snapshot;
    snapshot.character_id = id;
    snapshot.given_name = "Иван";
    snapshot.surname = "Голицын";
    return snapshot;
}

RelationRowView example(FamilyId id) {
    const bool enemy = id == kEnemy;
    RelationRowView row;
    row.target = id;
    row.name = enemy ? "Пётр Голицын" : "Мария Голицына";
    row.opinion = core::Fixed32::from_int(enemy ? -66 : 22);
    row.reverse_opinion = core::Fixed32::from_int(enemy ? -49 : 35);
    row.effective_level = enemy ? RelationLevel::Feud : RelationLevel::Rivalry;
    row.sources.push_back({1, {}, {}, "Спор за наследство"});
    row.can_mediate = !enemy;
    if (enemy) {
        row.denials.push_back({1, {}, "Враг отказался говорить"});
    }
    return row;
}

std::string markup(Fixture& f, const char* id) {
    return f.el(id)->GetInnerRML();
}

void check_detail_layout(Fixture& f) {
    auto* detail = f.el("relation-detail");
    auto* term = detail->QuerySelector(".relation-term");
    REQUIRE(term != nullptr);
    auto* label = term->QuerySelector(".relation-term-label");
    auto* value = term->QuerySelector(".relation-term-value");
    REQUIRE(label != nullptr);
    REQUIRE(value != nullptr);

    const auto right = [](Rml::Element* element) {
        return element->GetAbsoluteLeft() + element->GetOffsetWidth();
    };
    CHECK(detail->GetClientWidth() >= 0.90f * detail->GetOffsetWidth());
    CHECK(f.el("relation-detail-title")->GetOffsetWidth() >= 0.80f * detail->GetOffsetWidth());
    CHECK(term->GetOffsetWidth() >= 0.80f * detail->GetOffsetWidth());
    CHECK(label->GetOffsetWidth() >= 0.60f * term->GetOffsetWidth());
    CHECK(value->GetOffsetWidth() > 0);
    CHECK(right(label) < value->GetAbsoluteLeft());
    CHECK(right(value) <= right(term) + 1.0f);
    CHECK(detail->GetScrollWidth() <= detail->GetClientWidth() + 1.0f);
    REQUIRE(detail->GetScrollHeight() > detail->GetClientHeight());
    detail->SetScrollTop(detail->GetScrollHeight());
    f.settle();
    CHECK(detail->GetScrollTop() > 0);
}

}  // namespace

TEST_CASE("character relations: the tab is supplied explicitly and long lists remain reachable") {
    Fixture f(engine::PixelSize{1280, 720}, kDocument, kIcons);
    f.window->set_snapshot(character(kHolder));
    f.window->show(true);
    f.window->set_tab("relations");
    f.settle();
    CHECK(f.window->tab() == "overview");
    CHECK_FALSE(f.has("tab-relations"));

    f.window->set_relations({}, {});
    f.window->set_tab("relations");
    f.settle();
    CHECK(f.window->tab() == "relations");
    CHECK(f.has("relation-empty"));

    std::vector<RelationRowView> rows;
    for (FamilyId::value_type i = 20; i < 50; ++i) {
        auto row = example(FamilyId(i));
        row.name += " " + std::to_string(i);
        rows.push_back(std::move(row));
    }
    f.window->set_relation_tip_handler(
        [](FamilyId holder, FamilyId target) -> std::optional<RelationTooltipView> {
            RelationTooltipView tip;
            tip.holder = holder;
            tip.row = example(target);
            tip.explanation.label = tip.row.name + " " + std::to_string(target.value());
            tip.explanation.terms.push_back({"Соперничество за наследство", "−43,0", {}, {}});
            tip.explanation.lines.assign(24, "Воспользоваться возможностью примирения в событии");
            return tip;
        });
    f.window->set_relations(std::move(rows), {});
    f.settle();
    auto* viewport = f.el("relation-rows");
    CHECK(viewport->GetScrollHeight() > viewport->GetClientHeight());
    viewport->SetScrollTop(viewport->GetScrollHeight());
    f.settle();
    CHECK(viewport->GetScrollTop() > 0);
    auto* last = f.el("relation-row-29");
    CHECK(last->GetAbsoluteTop() + last->GetOffsetHeight() <=
          viewport->GetAbsoluteTop() + viewport->GetClientHeight() + 1.0f);
    f.click(last);
    CHECK(markup(f, "relation-detail-title").find("49") != std::string::npos);
    check_detail_layout(f);

    const auto window =
        test::find_layer("review_relations.pd", "Окно · Персонаж", false, "Персонаж · Отношения");
    auto banner =
        test::find_layer("review_relations.pd", "Баннер · Вражда с Петром", false, "Персонаж · Отношения");
    banner.x -= window.x;
    banner.y -= window.y;
    f.check_rect("relation-banner", banner, "window", engine::design_ui_scale(f.pixel_size));

    f.window->clear_relations();
    f.settle();
    CHECK_FALSE(f.has("tab-relations"));
    CHECK(f.window->tab() == "overview");
}

TEST_CASE("character relations: focus and clicks use the real pair and guard mediation and gifts") {
    Fixture f(kDocument, kIcons);
    std::vector<std::pair<FamilyId, FamilyId>> previews;
    std::vector<std::pair<FamilyId, FamilyId>> mediations;
    std::vector<FamilyId> gifts;
    f.window->set_mediation_handler(
        [&](FamilyId holder, FamilyId target) { mediations.emplace_back(holder, target); });
    f.window->set_gift_handler([&](FamilyId recipient) { gifts.push_back(recipient); });
    f.window->set_relation_tip_handler(
        [&](FamilyId holder, FamilyId target) -> std::optional<RelationTooltipView> {
            previews.emplace_back(holder, target);
            RelationTooltipView tip;
            tip.holder = holder;
            tip.row = example(target);
            tip.explanation.label = tip.row.name;
            tip.explanation.terms.push_back({"Причина из текущего снимка", "−30", {}, {}});
            tip.explanation.lines.assign(24, "Воспользоваться возможностью примирения в событии");
            return tip;
        });
    f.window->set_snapshot(character(kHolder));
    GiftPreview gift;
    gift.recipient = kHolder;
    gift.denials.push_back({2, {}, "Казна пуста"});
    f.window->set_relations({example(kEnemy), example(kFriend)}, gift);
    f.window->show(true);
    f.settle();
    REQUIRE(f.el("tab-relations")->Focus());
    f.key(Rml::Input::KI_RETURN);
    CHECK(f.window->tab() == "relations");
    CHECK(markup(f, "relation-row-0").find("−66") != std::string::npos);
    CHECK(markup(f, "relation-row-0").find("−49") != std::string::npos);

    const auto* tooltip = f.window->explanation("relation:0");
    REQUIRE(tooltip != nullptr);
    CHECK(tooltip->label == "Пётр Голицын");
    REQUIRE_FALSE(previews.empty());
    CHECK(previews.back() == std::pair{kHolder, kEnemy});
    CHECK(f.window->explanation("relation:57") == nullptr);

    REQUIRE(f.el("relation-row-0")->Focus());
    f.key(Rml::Input::KI_RETURN);
    CHECK(markup(f, "relation-detail").find("Причина из текущего снимка") != std::string::npos);
    check_detail_layout(f);
    CHECK(markup(f, "relation-mediation-denial") == "Враг отказался говорить");
    CHECK(markup(f, "relation-gift-denial") == "Казна пуста");
    f.click(f.el("relation-mediate"));
    f.click(f.el("relation-gift"));
    CHECK(mediations.empty());
    CHECK(gifts.empty());

    gift.allowed = true;
    gift.denials.clear();
    f.window->set_snapshot(character(kHolder));
    f.window->set_relations({example(kFriend), example(kEnemy)}, gift);
    f.settle();
    CHECK(f.el("relation-row-1")->IsClassSet("relation-selected"));
    f.click(f.el("relation-row-0"));
    f.click(f.el("relation-mediate"));
    f.click(f.el("relation-gift"));
    REQUIRE(mediations.size() == 1);
    CHECK(mediations.front() == std::pair{kHolder, kFriend});
    REQUIRE(gifts.size() == 1);
    CHECK(gifts.front() == kHolder);

    f.window->set_snapshot(character(FamilyId(60)));
    f.window->set_relations({example(kFriend)}, gift);
    f.settle();
    CHECK_FALSE(f.el("relation-row-0")->IsClassSet("relation-selected"));
    CHECK_FALSE(f.has("relation-detail"));
    CHECK(f.el("relation-gift")->IsClassSet("is-disabled"));
    f.click(f.el("relation-gift"));
    CHECK(gifts.size() == 1);
}
