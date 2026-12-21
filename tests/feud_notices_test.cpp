#include "pat/core/string_interner.hpp"
#include "pat/game/feud_notices.hpp"

#include <doctest/doctest.h>

#include <string_view>

#include "feud_toasts.hpp"
#include "ui_window_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::sim;

const auto kToday = Date::from_ymd(1703, 5, 20);

CharacterId member(World& world, DynastyId house, core::StringId name) {
    CharacterInit init;
    init.dynasty = house;
    init.name = name;
    init.birth_date = Date::from_ymd(1670, 1, 1);
    const auto id = world.create_character(init);
    REQUIRE(id.valid());
    return id;
}

void level(World& world, CharacterId from, CharacterId to, FeudLevel after) {
    REQUIRE(world.set_feud_level(from, to, after, world.today()));
}

void check_notice(const pat::game::FeudNotice& notice,
                  ui::RelationLevel expected,
                  std::string_view first,
                  std::string_view second) {
    CHECK(notice.level == expected);
    CHECK(notice.first == first);
    CHECK(notice.second == second);
}

}  // namespace

TEST_CASE("feud notices: the player's effective increases are reported once per pair in ID order") {
    core::StringInterner names;
    World before(kToday, 765);
    REQUIRE(before.enable_dynasty_mode());
    const auto house = before.create_dynasty({});
    const auto rival_house = before.create_dynasty({});
    const auto a = member(before, house, names.intern("Иван Голицын"));
    const auto b = member(before, house, names.intern("Пётр Голицын"));
    const auto c = member(before, house, names.intern("Анна Голицына"));
    const auto d = member(before, house, names.intern("Мария Голицына"));
    const auto e = member(before, rival_house, names.intern("Борис Шереметев"));
    const auto f = member(before, rival_house, names.intern("Михаил Шереметев"));
    REQUIRE(before.set_dynasty_head(house, a));
    test::start_game(before, house);
    level(before, a, b, FeudLevel::Cooling);
    level(before, a, c, FeudLevel::Rivalry);
    level(before, b, c, FeudLevel::Feud);

    auto after = before;
    level(after, d, b, FeudLevel::Rivalry);
    level(after, a, d, FeudLevel::Cooling);
    level(after, c, a, FeudLevel::Feud);
    level(after, b, d, FeudLevel::Cooling);  // A second directed increase gives no second notice.
    level(after, b, c, FeudLevel::Rivalry);  // Lower than the previous effective level.
    level(after, b, a, FeudLevel::Cooling);
    level(after, a, b, FeudLevel::None);  // Only the direction holding the effective level changed.
    level(after, e, f, FeudLevel::Feud);

    const auto notices = pat::game::feud_notices(before, after, house, &names);
    REQUIRE(notices.size() == 3);
    check_notice(notices[0], ui::RelationLevel::Feud, "Иван Голицын", "Анна Голицына");
    check_notice(notices[1], ui::RelationLevel::Cooling, "Иван Голицын", "Мария Голицына");
    check_notice(notices[2], ui::RelationLevel::Rivalry, "Пётр Голицын", "Мария Голицына");
    CHECK(pat::game::feud_notices(after, after, house, &names).empty());
    CHECK(pat::game::feud_notices(before, after, rival_house, &names).empty());

    CHECK(pat::game::current_feud_notice(after, house, notices[1]));
    CHECK_FALSE(pat::game::current_feud_notice(before, house, notices[1]));
    REQUIRE(after.die(d, CauseOfDeath::Illness));
    CHECK_FALSE(pat::game::current_feud_notice(after, house, notices[1]));
    const auto surviving = pat::game::feud_notices(before, after, house, &names);
    REQUIRE(surviving.size() == 1);
    check_notice(surviving.front(), ui::RelationLevel::Feud, "Иван Голицын", "Анна Голицына");
}

TEST_CASE("feud notices: a modal hides toasts and a changed conflict cannot reappear after it") {
    test::UiWindowFixture<ui::FeudWindow> fixture("feud_window.rml");
    auto* window = fixture.window.get();
    spike::FeudToasts toasts(std::move(fixture.window));
    using Mode = ui::FeudWindow::Mode;

    World before(kToday, 765);
    REQUIRE(before.enable_dynasty_mode());
    const auto house = before.create_dynasty({});
    const auto a = member(before, house, {});
    const auto b = member(before, house, {});
    const auto c = member(before, house, {});
    REQUIRE(before.set_dynasty_head(house, a));
    test::start_game(before, house);

    auto after = before;
    level(after, a, b, FeudLevel::Cooling);
    level(after, a, c, FeudLevel::Rivalry);
    toasts.publish(before, after);
    toasts.update(1.0f, false);
    CHECK(window->mode() == Mode::Hidden);
    toasts.update(0.0f, true);
    CHECK(window->mode() == Mode::Toast);
    toasts.update(1.0f, false);
    CHECK(window->mode() == Mode::Hidden);

    auto settled = after;
    level(settled, a, b, FeudLevel::None);
    toasts.publish(after, settled);
    toasts.update(0.0f, true);
    fixture.settle();
    auto* heading = window->document()->GetElementById("toast-name");
    REQUIRE(heading);
    CHECK(heading->GetInnerRML() == test::ui_localizer().format("ui.feud.rivalry.name"));
    toasts.update(5.0f, true);
    CHECK(window->mode() == Mode::Hidden);
    toasts.publish(before, after);
    toasts.reset();
    toasts.update(0.0f, true);
    CHECK(window->mode() == Mode::Hidden);
}

TEST_CASE("feud notices: an ID recycled before dynasty mode cannot stand for an old opponent") {
    core::StringInterner names;
    World before(kToday, 766);
    const auto holder = member(before, {}, names.intern("Иван"));
    const auto former = member(before, {}, names.intern("Семён"));
    auto after = before;
    REQUIRE(after.destroy_character(former));
    const auto replacement = member(after, {}, names.intern("Пётр"));
    REQUIRE(replacement == former);

    REQUIRE(after.enable_dynasty_mode());
    const auto house = after.create_dynasty({});
    after.set_character_dynasty(holder, house);
    after.set_character_dynasty(replacement, house);
    REQUIRE(after.set_dynasty_head(house, holder));
    test::start_game(after, house);
    level(after, holder, replacement, FeudLevel::Feud);

    CHECK(pat::game::feud_notices(before, after, house, &names).empty());
}
