// Timeline of a teaser scene (E5-A14, docs/dev/capture-howto.md section 7): the cue grammar, the sampled
// state of windows, cursor, counters, date and selection, and the `capture_ui_scene` objects of data/capture.

#include "pat/content/capture_content.hpp"
#include "pat/content/capture_ui_script.hpp"
#include "pat/data/content_source.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <string>
#include <utility>
#include <vector>

using namespace pat;
using pat::content::UiAnim;
using pat::content::UiCueKind;
using pat::content::UiScript;

namespace {

UiScript parse_ok(const std::vector<std::string>& lines) {
    auto script = UiScript::parse(lines);
    INFO((script.has_value() ? std::string() : script.error()));
    REQUIRE(script.has_value());
    return std::move(script).value();
}

std::string parse_error(const std::string& line) {
    const auto cue = UiScript::parse_cue(line);
    REQUIRE_FALSE(cue.has_value());
    return cue.error();
}

bool has(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

}  // namespace

TEST_CASE("UiScript: every verb parses with its keys") {
    const auto show = UiScript::parse_cue("1.5 show hud/#topbar anim=slide_down dur=0.7 variant=x");
    REQUIRE(show.has_value());
    CHECK(show.value().at == doctest::Approx(1.5));
    CHECK(show.value().kind == UiCueKind::Show);
    CHECK(show.value().target == "hud/#topbar");
    CHECK(show.value().anim == UiAnim::SlideDown);
    CHECK(show.value().duration == doctest::Approx(0.7));
    CHECK(show.value().variant == "x");
    CHECK(content::ui_target_window("hud/#topbar") == "hud");
    CHECK(content::ui_target_part("hud/#topbar") == "#topbar");
    CHECK(content::ui_target_part("hud").empty());

    CHECK(UiScript::parse_cue("0 hide character").value().kind == UiCueKind::Hide);
    CHECK(UiScript::parse_cue("2 pointer 960,540 dur=0.4").value().target == "960,540");
    CHECK(UiScript::parse_cue("2 pointer character:#tab-family").value().target == "character:#tab-family");
    CHECK(UiScript::parse_cue("2 pointer off").value().target == "off");
    CHECK(UiScript::parse_cue("3 click hold=0.2").value().duration == doctest::Approx(0.2));
    const auto count = UiScript::parse_cue("0.3 count treasury from=10 to=1250 dur=1.4");
    REQUIRE(count.has_value());
    CHECK(count.value().from == 10);
    CHECK(count.value().to == 1250);
    const auto date = UiScript::parse_cue("0 date start=1703.01.12 days=21 dur=5.5");
    REQUIRE(date.has_value());
    CHECK(date.value().start.month == 1);
    CHECK(date.value().days == 21);
    CHECK(UiScript::parse_cue("2.5 select 7").value().province == 7);
    CHECK(UiScript::parse_cue("2.5 select ru_moskva").value().target == "ru_moskva");
}

TEST_CASE("UiScript: bad cues are named") {
    CHECK(has(parse_error("show hud"), "bad time"));
    CHECK(has(parse_error("1 shove hud"), "unknown verb"));
    CHECK(has(parse_error("1 show x y"), "needs one target"));
    CHECK(has(parse_error("1 show hud anim=spin"), "unknown anim"));
    CHECK(has(parse_error("1 show hud speed=2"), "unknown key"));
    CHECK(has(parse_error("1 pointer nowhere"), "bad pointer target"));
    CHECK(has(parse_error("1 click hud"), "no target"));
    CHECK(has(parse_error("1 date start=1703.02.30 days=3"), "Julian date"));
    CHECK(has(parse_error("1 select 70000"), "province number"));
    const auto list = UiScript::parse({"0 show hud", "1 jump"});
    REQUIRE_FALSE(list.has_value());
    CHECK(has(list.error(), "cue 2"));
}

TEST_CASE("UiScript: a window fades and slides in, and out") {
    const UiScript script =
        parse_ok({"1 show character anim=slide_left dur=1", "4 hide character anim=fade dur=0.5"});
    CHECK(script.windows() == std::vector<std::string>{"character"});

    CHECK_FALSE(script.sample(0.5).targets.at("character").visible);  // no cue has started
    const auto early = script.sample(1.0).targets.at("character");
    CHECK(early.visible);
    CHECK(early.opacity == doctest::Approx(0.0f));
    CHECK(early.dx == doctest::Approx(-content::kUiSlidePx));
    const auto mid = script.sample(1.5).targets.at("character");
    CHECK(mid.opacity > 0.5f);  // out-cubic: most of the move is done at the half of the time
    CHECK(mid.dx < 0.0f);
    CHECK(mid.dx > -content::kUiSlidePx * 0.5f);
    const auto full = script.sample(3.0).targets.at("character");
    CHECK(full.opacity == doctest::Approx(1.0f));
    CHECK(full.dx == doctest::Approx(0.0f));
    const auto fading = script.sample(4.25).targets.at("character");
    CHECK(fading.visible);
    CHECK(fading.opacity < 1.0f);
    CHECK(fading.opacity > 0.0f);
    const auto gone = script.sample(5.0).targets.at("character");
    CHECK_FALSE(gone.visible);
    CHECK(gone.opacity == doctest::Approx(0.0f));
}

TEST_CASE("UiScript: a show on a visible window only changes its variant") {
    const UiScript script =
        parse_ok({"0 show court variant=gift dur=0.5", "3 show court variant=sent dur=0.5"});
    const auto before = script.sample(2.9).targets.at("court");
    CHECK(before.variant == "gift");
    CHECK(before.opacity == doctest::Approx(1.0f));
    const auto after = script.sample(3.0).targets.at("court");
    CHECK(after.variant == "sent");
    CHECK(after.opacity == doctest::Approx(1.0f));  // no blink to zero and back
    CHECK(script.sample(3.1).targets.at("court").opacity == doctest::Approx(1.0f));
}

TEST_CASE("UiScript: parts of a window have their own state") {
    const UiScript script =
        parse_ok({"0.2 show hud/#top anim=slide_down dur=0.6", "0.5 show hud/#nav anim=slide_left dur=0.6"});
    const auto at = script.sample(0.4);
    CHECK(at.targets.at("hud/#top").visible);
    CHECK_FALSE(at.targets.at("hud/#nav").visible);
    CHECK(script.windows() == std::vector<std::string>{"hud"});
}

TEST_CASE("UiScript: the cursor moves eased, clicks, and fades") {
    const UiScript script = parse_ok(
        {"1 pointer 100,100 dur=0", "2 pointer 300,100 dur=1", "3.5 click hold=0.2", "5 pointer off"});
    CHECK_FALSE(script.sample(0.5).pointer.shown);
    const auto first = script.sample(1.0).pointer;
    CHECK(first.shown);
    CHECK(first.opacity == doctest::Approx(0.0f));  // fading in
    CHECK(script.sample(1.4).pointer.opacity == doctest::Approx(1.0f));
    CHECK(script.sample(1.4).pointer.to == "100,100");

    const auto moving = script.sample(2.5).pointer;
    CHECK(moving.from == "100,100");
    CHECK(moving.to == "300,100");
    CHECK(moving.u == doctest::Approx(0.5f));  // smoothstep is symmetric
    CHECK(script.sample(3.2).pointer.u == doctest::Approx(1.0f));

    CHECK_FALSE(script.sample(3.4).pointer.down);
    CHECK(script.sample(3.6).pointer.down);
    CHECK_FALSE(script.sample(3.8).pointer.down);

    CHECK(script.sample(5.15).pointer.opacity < 1.0f);
    CHECK(script.sample(6.0).pointer.opacity == doctest::Approx(0.0f));

    // The arc leaves both ends exactly where they are and bulges between them.
    const auto a = std::make_pair(0.0f, 0.0f);
    const auto b = std::make_pair(100.0f, 0.0f);
    CHECK(content::ui_pointer_arc(a, b, 0.0f).first == doctest::Approx(0.0f));
    CHECK(content::ui_pointer_arc(a, b, 1.0f).first == doctest::Approx(100.0f));
    CHECK(std::abs(content::ui_pointer_arc(a, b, 1.0f).second) < 0.001f);
    CHECK(std::abs(content::ui_pointer_arc(a, b, 0.5f).second) > 1.0f);
}

TEST_CASE("UiScript: numbers count up, the date runs, the selection stays") {
    const UiScript script = parse_ok({"1 count treasury from=0 to=1000 dur=2",
                                      "0 date start=1703.01.12 days=20 dur=10",
                                      "2 select 7",
                                      "4 select 0"});
    CHECK(script.sample(0.0).counts.at(0).second == 0);  // before the cue it shows `from`
    CHECK(script.sample(3.0).counts.at(0).second == 1000);
    const auto mid = script.sample(2.0).counts.at(0).second;
    CHECK(mid > 500);  // out-cubic
    CHECK(mid < 1000);
    CHECK(script.sample(0.0).date->second == 0);
    CHECK(script.sample(5.0).date->second == 10);
    CHECK(script.sample(99.0).date->second == 20);
    CHECK(script.sample(5.0).date->first.day == 12);
    CHECK_FALSE(script.sample(1.0).selection.has_value());
    CHECK(script.sample(3.0).selection == 7);
    CHECK(script.sample(4.0).selection == 0);
    CHECK(parse_ok({"1 select ru_moskva"}).sample(2.0).selection_key == "ru_moskva");
}

TEST_CASE("UiScript: sampling is a pure function of the time") {
    const UiScript script =
        parse_ok({"0 show hud dur=1", "1 pointer 5,5", "2 count influence from=1 to=9 dur=2"});
    const auto a = script.sample(2.7);
    const auto b = script.sample(2.7);
    CHECK(a.targets == b.targets);
    CHECK(a.counts == b.counts);
    CHECK(a.pointer.u == b.pointer.u);
}

TEST_CASE("capture_ui_scene: a scene loads, and mistakes are reported with the scene's name") {
    const auto load = [](const std::string& text) {
        pat::data::MemorySource source("capture");
        source.add("capture/test.pd", "format_version = 1\n" + text);
        return content::load_capture_content(source);
    };
    const std::string preset = "capture_preset \"a\" {}\ncapture_preset \"b\" {}\n";
    const auto ok = load(
        preset + "capture_ui_scene \"s\" { preset = a  preset_to = b  seconds = 6  cues = [ \"0 show hud\", "
                 "\"2 select 3\" ] }\n");
    INFO((ok.has_value() ? std::string() : content::format_errors(ok.error())));
    REQUIRE(ok.has_value());
    REQUIRE(ok.value().ui_scenes.size() == 1);
    const auto* scene = ok.value().find_ui_scene("s");
    REQUIRE(scene != nullptr);
    CHECK(scene->preset == "a");
    CHECK(scene->preset_to == "b");
    CHECK(scene->script.cues().size() == 2);
    CHECK(ok.value().find_ui_scene("nope") == nullptr);

    const auto bad = load(preset + "capture_ui_scene \"s\" { preset = a  cues = [ \"0 dance\" ] }\n");
    REQUIRE_FALSE(bad.has_value());
    CHECK(has(content::format_errors(bad.error()), "scene 's': cue 1"));
    const auto late =
        load(preset + "capture_ui_scene \"s\" { preset = a  seconds = 3  cues = [ \"4 show hud\" ] }\n");
    REQUIRE_FALSE(late.has_value());
    CHECK(has(content::format_errors(late.error()), "after the end"));
    CHECK_FALSE(load(preset + "capture_ui_scene \"s\" { preset = nowhere  cues = [] }\n").has_value());
}
